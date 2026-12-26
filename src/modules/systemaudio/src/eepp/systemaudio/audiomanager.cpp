#include <eepp/systemaudio/audiomanager.hpp>

#include "backend/audiobackend.hpp"
#ifdef EE_SYSTEMAUDIO_PULSE
#include "backend/pulseaudio/pulsebackend.hpp"
#endif
#include <algorithm>
#include <cassert>
#include <cmath>
#include <eepp/core/containers.hpp>
#include <map>
#include <thread>
#include <utility>

namespace EE::SystemAudio::Private {

struct AudioObjectIdHash {
	std::size_t operator()( AudioObjectId id ) const noexcept {
		return std::hash<Uint64>{}( id.mValue );
	}
};

} // namespace EE::SystemAudio::Private

namespace EE::SystemAudio {

using namespace Private;
using System::Milliseconds;
using System::MonotonicClock;

template <typename T>
static const T* findObject( const std::vector<T>& objects, AudioObjectId id ) {
	auto it = std::ranges::find( objects, id, &T::id );
	return it == objects.end() ? nullptr : &*it;
}

const AudioEndpoint* AudioSnapshot::endpoint( AudioObjectId id ) const {
	return findObject( endpoints, id );
}
const AudioStream* AudioSnapshot::stream( AudioObjectId id ) const {
	return findObject( streams, id );
}
const AudioCard* AudioSnapshot::card( AudioObjectId id ) const {
	return findObject( cards, id );
}

struct AudioManager::Listener::Slot {
	Observer observer;
	bool active{ true };
};

AudioManager::Listener::Listener( std::shared_ptr<Slot> slot ) : mSlot( std::move( slot ) ) {}
AudioManager::Listener::Listener( Listener&& ) noexcept = default;
AudioManager::Listener::~Listener() {
	if ( mSlot )
		mSlot->active = false;
}

AudioManager::Listener& AudioManager::Listener::operator=( Listener&& other ) noexcept {
	if ( this != &other ) {
		if ( mSlot )
			mSlot->active = false;
		mSlot = std::move( other.mSlot );
	}
	return *this;
}

struct AudioManager::MeterSubscription::Owner {
	Impl* manager;
};

struct AudioManager::Impl {
	struct Pending {
		AudioObjectId target;
		MonotonicClock::TimePoint deadline;
		std::optional<Command> deferred;
	};

	struct ObjectKeyHash {
		std::size_t operator()( ObjectKey key ) const noexcept {
			return hashCombine( key.index, static_cast<Uint8>( key.kind ) );
		}
	};

	AudioManagerOptions options;
	Mailbox mailbox;
	std::unique_ptr<Backend> backend;
	Now now;
	std::thread::id thread{ std::this_thread::get_id() };
	Snapshot snapshot{ std::make_shared<AudioSnapshot>() };
	std::shared_ptr<MeterSubscription::Owner> meterOwner;
	std::vector<std::weak_ptr<Listener::Slot>> listeners;
	std::vector<Observation> observations;
	std::vector<AudioMeterSample> samples;
	std::vector<AudioMeterSample> terminalSamples;
	std::vector<CommandResult> results;
	UnorderedMap<ObjectKey, ObservedCard, ObjectKeyHash> cards;
	// Device menus iterate the published endpoints in this order.
	std::map<ObjectKey, ObservedEndpoint> endpoints;
	UnorderedMap<ObjectKey, ObservedStream, ObjectKeyHash> streams;
	// Process deferred sends, timeouts and cancellations in request order.
	std::map<RequestId, Pending> pending;
	UnorderedMap<AudioObjectId, RequestId, AudioObjectIdHash> deferred;
	UnorderedMap<AudioObjectId, unsigned, AudioObjectIdHash> meters;
	Server server;
	std::optional<MonotonicClock::TimePoint> connectionDeadline;
	std::optional<MonotonicClock::TimePoint> retryAt;
	std::string diagnostic;
	RequestId nextRequest{};
	Uint64 generation{};
	Uint64 revision{};
	Connection connection{ Connection::Stopped };
	unsigned retryCount{};
	bool running{};
	bool changed{};
	bool dispatching{};

	Impl( AudioManagerOptions options, std::unique_ptr<Backend> backend, Now clock ) :
		options( std::move( options ) ),
		mailbox( this->options.wakeup ),
		backend( std::move( backend ) ),
		now( clock ) {
		this->options.operationTimeout =
			std::max( Milliseconds( 1 ), this->options.operationTimeout );
	}

	void assertOwner() const { assert( thread == std::this_thread::get_id() ); }

	void setState( Connection state, std::string message = {} ) {
		connection = state;
		diagnostic = std::move( message );
		changed = true;
	}

	void complete( CommandResult result ) {
		auto it = pending.find( result.request );
		if ( it == pending.end() )
			return;
		if ( it->second.deferred )
			deferred.erase( it->second.target );
		pending.erase( it );
		results.push_back( std::move( result ) );
	}

	void reset( Status status, MeterState meterState ) {
		if ( backend )
			backend->stop();
		mailbox.clear();
		connectionDeadline.reset();
		retryAt.reset();
		for ( const auto& [id, request] : pending )
			results.push_back( { id, request.target, {}, {}, status } );
		pending.clear();
		deferred.clear();
		for ( const auto& [id, count] : meters )
			terminalSamples.push_back( { id, now(), 0, meterState } );
		meters.clear();
		cards.clear();
		endpoints.clear();
		streams.clear();
		server = {};
	}

	void connect() {
		++generation;
		setState( Connection::Loading );
		if ( backend ) {
			connectionDeadline = now() + options.operationTimeout;
			backend->start( mailbox, generation );
		} else {
			setState( Connection::Unavailable, "SystemAudio was built without a native backend" );
		}
		mailbox.wake();
	}

	void disconnected( std::string message, bool retry ) {
		reset( Status::Disconnected, MeterState::Disconnected );
		if ( running && retry && options.autoReconnect ) {
			retryAt =
				now() + Milliseconds( std::min( 30000u, 500u << std::min( retryCount, 6u ) ) );
			retryCount = std::min( retryCount + 1, 7u );
			setState( Connection::RetryScheduled, std::move( message ) );
		} else {
			setState( Connection::Disconnected, std::move( message ) );
		}
	}

	void releaseMeter( AudioObjectId id ) {
		assertOwner();
		auto it = meters.find( id );
		if ( it == meters.end() || --it->second != 0 )
			return;
		meters.erase( it );
		mailbox.track( id, false );
		backend->monitor( id, false );
	}

	void publish() {
		auto next = std::make_shared<AudioSnapshot>();
		next->revision = ++revision;
		next->generation = generation;
		next->connection = connection;
		next->diagnostic = diagnostic;
		if ( connection == Connection::Ready ) {
			next->serverName = server.name;
			next->serverVersion = server.version;
			next->cards.reserve( cards.size() );
			next->endpoints.reserve( endpoints.size() );
			next->streams.reserve( streams.size() );

			for ( const auto& [key, card] : cards )
				next->cards.push_back( card.value );
			for ( const auto& [key, endpoint] : endpoints ) {
				auto& value = next->endpoints.emplace_back( endpoint.value );
				if ( endpoint.card ) {
					if ( auto it = cards.find( *endpoint.card ); it != cards.end() )
						value.card = it->second.value.id;
				}
				if ( value.direction == Direction::Playback && value.name == server.playback )
					next->defaultPlayback = value.id;
				if ( value.direction == Direction::Capture && value.name == server.capture )
					next->defaultCapture = value.id;
			}
			for ( const auto& [key, stream] : streams ) {
				auto& value = next->streams.emplace_back( stream.value );
				if ( stream.endpoint ) {
					if ( auto it = endpoints.find( *stream.endpoint ); it != endpoints.end() )
						value.endpoint = it->second.value.id;
				}
			}
		}
		// Native removal can race a token release and a final sample. Retire the slot first.
		for ( auto it = meters.begin(); it != meters.end(); ) {
			const auto id = it->first;
			if ( next->endpoint( id ) || next->stream( id ) ) {
				++it;
				continue;
			}
			it = meters.erase( it );
			mailbox.track( id, false );
			backend->monitor( id, false );
			terminalSamples.push_back( { id, now(), 0, MeterState::Inactive } );
		}
		snapshot = std::move( next );
		changed = false;
	}

	void apply( State&& state ) {
		switch ( state.connection ) {
			case Connection::Disconnected:
				disconnected( std::move( state.diagnostic ), state.retry );
				break;
			case Connection::Unavailable:
				reset( Status::Disconnected, MeterState::Disconnected );
				setState( state.connection, std::move( state.diagnostic ) );
				break;
			case Connection::Ready:
				connectionDeadline.reset();
				retryCount = 0;
				[[fallthrough]];
			default:
				setState( state.connection, std::move( state.diagnostic ) );
				break;
		}
	}
	void apply( ObservedCard&& item ) {
		cards.insert_or_assign( item.key, std::move( item ) );
		changed = true;
	}
	void apply( ObservedEndpoint&& item ) {
		endpoints.insert_or_assign( item.key, std::move( item ) );
		changed = true;
	}
	void apply( ObservedStream&& item ) {
		streams.insert_or_assign( item.key, std::move( item ) );
		changed = true;
	}
	void apply( ObjectKey key ) {
		switch ( key.kind ) {
			case Kind::Card:
				cards.erase( key );
				break;
			case Kind::Output:
			case Kind::Input:
				endpoints.erase( key );
				break;
			case Kind::Playback:
			case Kind::Recording:
				streams.erase( key );
				break;
			case Kind::Server:
				break;
		}
		changed = true;
	}
	void apply( Server&& value ) {
		server = std::move( value );
		changed = true;
	}
	void apply( CommandResult&& result ) { complete( std::move( result ) ); }

	Status validate( const Command& command ) const {
		if ( connection != Connection::Ready )
			return Status::Disconnected;
		const auto* endpoint = snapshot->endpoint( command.target );
		const auto* stream = snapshot->stream( command.target );
		const auto* card = snapshot->card( command.target );
		if ( !endpoint && !stream && !card )
			return Status::StaleObject;
		if ( command.currentDefault &&
			 ( !endpoint || command.target != ( endpoint->direction == Direction::Playback
													? snapshot->defaultPlayback
													: snapshot->defaultCapture ) ) )
			return Status::StaleObject;
		const AudioControl* control = endpoint ? &endpoint->control
									  : stream ? &stream->control
											   : nullptr;
		const auto validLevel = []( float value, float max ) {
			return std::isfinite( value ) && value >= 0 && value <= max;
		};
		const auto choiceStatus = [&]( const std::vector<AudioChoice>& choices ) {
			auto it = std::ranges::find( choices, command.choice, &AudioChoice::key );
			return it == choices.end()							   ? Status::InvalidArgument
				   : it->availability == Availability::Unavailable ? Status::Unsupported
																   : Status::Accepted;
		};
		switch ( command.type ) {
			case Command::Type::Volume:
			case Command::Type::Balance:
			case Command::Type::Channels: {
				if ( !control || control->volume.access != Access::Writable )
					return Status::Unsupported;
				const auto& volume = control->volume;
				if ( command.type == Command::Type::Volume )
					return validLevel( command.level, volume.maximum ) ? Status::Accepted
																	   : Status::InvalidArgument;
				if ( command.type == Command::Type::Balance ) {
					if ( !volume.balance )
						return Status::Unsupported;
					return validLevel( command.level + 1, 2 ) ? Status::Accepted
															  : Status::InvalidArgument;
				}
				return command.channels.size() == volume.channels.size() &&
							   std::ranges::all_of( command.channels,
													[&]( float level ) {
														return validLevel( level, volume.maximum );
													} )
						   ? Status::Accepted
						   : Status::InvalidArgument;
			}
			case Command::Type::Mute:
				return control && control->muteAccess == Access::Writable ? Status::Accepted
																		  : Status::Unsupported;
			case Command::Type::Default:
				return endpoint && endpoint->canSelectDefault ? Status::Accepted
															  : Status::Unsupported;
			case Command::Type::Move: {
				if ( !stream || !stream->canMove )
					return Status::Unsupported;
				const auto* destination = snapshot->endpoint( command.destination );
				if ( !destination )
					return Status::StaleObject;
				return stream->direction == destination->direction ? Status::Accepted
																   : Status::InvalidArgument;
			}
			case Command::Type::Port:
				return endpoint && !endpoint->ports.empty() ? choiceStatus( endpoint->ports )
															: Status::Unsupported;
			case Command::Type::Profile:
				return card && !card->profiles.empty() ? choiceStatus( card->profiles )
													   : Status::Unsupported;
		}
		return Status::Unsupported;
	}

	void send( Command& command ) {
		const auto status = validate( command );
		if ( status == Status::Accepted )
			backend->submit( command );
		else
			complete( { command.request, command.target, {}, {}, status } );
	}

	void sendDeferred( RequestId id ) {
		auto& entry = pending.at( id );
		auto command = std::move( *entry.deferred );
		entry.deferred.reset();
		deferred.erase( entry.target );
		entry.deadline = now() + options.operationTimeout;
		send( command );
	}

	RequestId submit( Command command, VolumeUpdate update = VolumeUpdate::Immediate ) {
		assertOwner();
		if ( results.size() >= 8192 )
			return 0;
		command.request = ++nextRequest;
		command.generation = generation;
		const auto id = command.request;
		const auto target = command.target;
		const auto status = validate( command );
		if ( status != Status::Accepted || pending.size() >= 512 ) {
			results.push_back(
				{ id, target, {}, {}, status == Status::Accepted ? Status::Busy : status } );
		} else {
			const auto previous = deferred.find( target );
			auto due = now() + Milliseconds( 35 );
			if ( previous != deferred.end() ) {
				const auto queued = previous->second;
				due = pending.at( queued ).deadline;
				if ( command.type == Command::Type::Volume )
					complete( { queued, target, {}, {}, Status::Superseded } );
				else
					sendDeferred( queued );
			}
			auto& entry =
				pending.emplace( id, Pending{ target, now() + options.operationTimeout, {} } )
					.first->second;
			if ( update == VolumeUpdate::Deferred ) {
				entry.deadline = due;
				entry.deferred = std::move( command );
				deferred.emplace( target, id );
			} else {
				send( command );
			}
		}
		mailbox.wake();
		return id;
	}

	void deadlines() {
		const auto time = now();
		if ( connectionDeadline && time >= *connectionDeadline )
			disconnected( "Audio server did not finish connecting or synchronizing", true );
		if ( retryAt && time >= *retryAt ) {
			retryAt.reset();
			connect();
		}
		for ( auto it = pending.begin(); it != pending.end(); ) {
			const auto current = it++;
			if ( current->second.deadline > time )
				continue;
			if ( current->second.deferred ) {
				sendDeferred( current->first );
			} else {
				backend->cancel( current->first );
				complete( { current->first, current->second.target, {}, {}, Status::Timeout } );
			}
		}
	}
};

AudioManager::MeterSubscription::MeterSubscription( std::weak_ptr<Owner> owner, AudioObjectId id ) :
	mOwner( std::move( owner ) ), mTarget( id ) {}
AudioManager::MeterSubscription::MeterSubscription( MeterSubscription&& other ) noexcept :
	mOwner( std::move( other.mOwner ) ), mTarget( std::exchange( other.mTarget, {} ) ) {}
AudioManager::MeterSubscription&
AudioManager::MeterSubscription::operator=( MeterSubscription&& other ) noexcept {
	if ( this != &other ) {
		release();
		mOwner = std::move( other.mOwner );
		mTarget = std::exchange( other.mTarget, {} );
	}
	return *this;
}
AudioManager::MeterSubscription::~MeterSubscription() {
	release();
}
void AudioManager::MeterSubscription::release() {
	if ( mTarget ) {
		if ( auto owner = mOwner.lock() )
			owner->manager->releaseMeter( mTarget );
		mTarget = {};
	}
}

AudioManager::AudioManager( AudioManagerOptions options ) :
	AudioManager( std::move( options ),
#ifdef EE_SYSTEMAUDIO_PULSE
				  std::make_unique<PulseBackend>(),
#else
				  nullptr,
#endif
				  MonotonicClock::now ) {
}

AudioManager::AudioManager( AudioManagerOptions options, std::unique_ptr<Backend> backend,
							Now now ) :
	mImpl( std::make_unique<Impl>( std::move( options ), std::move( backend ), now ) ) {}

AudioManager::~AudioManager() {
	auto& impl = *mImpl;
	impl.assertOwner();
	if ( impl.backend )
		impl.backend->stop();
	impl.meterOwner.reset();
}

bool AudioManager::hasNativeBackend() {
#ifdef EE_SYSTEMAUDIO_PULSE
	return true;
#else
	return false;
#endif
}

void AudioManager::start() {
	auto& impl = *mImpl;
	impl.assertOwner();
	if ( impl.running )
		return;
	impl.running = true;
	impl.connect();
}

void AudioManager::stop() {
	auto& impl = *mImpl;
	impl.assertOwner();
	if ( !impl.running )
		return;
	impl.running = false;
	impl.reset( Status::Cancelled, MeterState::Inactive );
	impl.retryCount = 0;
	impl.setState( Connection::Stopped );
	impl.mailbox.wake();
}

void AudioManager::reconnect() {
	auto& impl = *mImpl;
	impl.assertOwner();
	impl.reset( Status::Disconnected, MeterState::Disconnected );
	impl.running = true;
	impl.retryCount = 0;
	impl.connect();
}

AudioManager::Snapshot AudioManager::getSnapshot() const {
	mImpl->assertOwner();
	return mImpl->snapshot;
}

AudioManager::Listener AudioManager::subscribe( Observer observer ) {
	auto& impl = *mImpl;
	impl.assertOwner();
	auto slot = std::make_shared<Listener::Slot>( Listener::Slot{ std::move( observer ) } );
	if ( !impl.dispatching )
		std::erase_if( impl.listeners, []( const auto& weak ) { return weak.expired(); } );
	impl.listeners.emplace_back( slot );
	return Listener( std::move( slot ) );
}

RequestId AudioManager::setVolume( AudioObjectId id, float level, VolumeUpdate update,
								   Target target ) {
	return mImpl->submit( { .target = id,
							.level = level,
							.type = Command::Type::Volume,
							.currentDefault = target == Target::CurrentDefault },
						  update );
}
RequestId AudioManager::setChannelVolumes( AudioObjectId id, std::span<const float> levels ) {
	return mImpl->submit( { .channels = { levels.begin(), levels.end() },
							.target = id,
							.type = Command::Type::Channels } );
}
RequestId AudioManager::setBalance( AudioObjectId id, float balance ) {
	return mImpl->submit( { .target = id, .level = balance, .type = Command::Type::Balance } );
}
RequestId AudioManager::setMuted( AudioObjectId id, bool muted, Target target ) {
	return mImpl->submit( { .target = id,
							.type = Command::Type::Mute,
							.muted = muted,
							.currentDefault = target == Target::CurrentDefault } );
}
RequestId AudioManager::setDefaultEndpoint( AudioObjectId id ) {
	return mImpl->submit( { .target = id, .type = Command::Type::Default } );
}
RequestId AudioManager::moveStream( AudioObjectId id, AudioObjectId destination ) {
	return mImpl->submit(
		{ .target = id, .destination = destination, .type = Command::Type::Move } );
}
RequestId AudioManager::setActivePort( AudioObjectId id, std::string_view key ) {
	return mImpl->submit(
		{ .choice = std::string( key ), .target = id, .type = Command::Type::Port } );
}
RequestId AudioManager::setCardProfile( AudioObjectId id, std::string_view key ) {
	return mImpl->submit(
		{ .choice = std::string( key ), .target = id, .type = Command::Type::Profile } );
}

AudioManager::MeterSubscription AudioManager::monitorPeak( AudioObjectId id ) {
	auto& impl = *mImpl;
	impl.assertOwner();
	const auto* endpoint = impl.snapshot->endpoint( id );
	const auto* stream = impl.snapshot->stream( id );
	if ( impl.connection != Connection::Ready ||
		 !( endpoint ? endpoint->control.canMonitorPeak
					 : stream && stream->control.canMonitorPeak ) )
		return {};
	if ( !impl.meterOwner )
		impl.meterOwner =
			std::make_shared<MeterSubscription::Owner>( MeterSubscription::Owner{ &impl } );
	if ( ++impl.meters[id] == 1 ) {
		impl.mailbox.track( id, true );
		impl.backend->monitor( id, true );
	}
	return MeterSubscription( impl.meterOwner, id );
}

void AudioManager::dispatchPending() {
	auto& impl = *mImpl;
	impl.assertOwner();
	if ( impl.dispatching )
		return;
	struct DispatchGuard {
		bool& flag;
		~DispatchGuard() { flag = false; }
	} guard{ impl.dispatching };
	impl.dispatching = true;

	if ( impl.mailbox.drain( impl.observations, impl.samples ) ) {
		impl.disconnected( "Audio event queue overflowed. Resynchronizing", true );
	} else {
		for ( auto& observation : impl.observations ) {
			std::visit( [&impl]( auto& value ) { impl.apply( std::move( value ) ); }, observation );
			if ( impl.connection == Connection::Disconnected ||
				 impl.connection == Connection::RetryScheduled ||
				 impl.connection == Connection::Unavailable )
				break;
		}
	}
	impl.observations.clear();
	// Deferred commands validate against the just-published authoritative state.
	bool snapshotEvent = impl.changed;
	if ( impl.changed )
		impl.publish();
	impl.deadlines();
	if ( impl.changed ) {
		impl.publish();
		snapshotEvent = true;
	}

	auto results = std::exchange( impl.results, {} );
	auto terminal = std::exchange( impl.terminalSamples, {} );
	auto published = impl.snapshot;
	const auto count = impl.listeners.size();
	for ( std::size_t i = 0; i < count; ++i ) {
		// Keep slots in place during callbacks, including when a callback subscribes again.
		if ( auto slot = impl.listeners[i].lock(); slot && slot->active ) {
			const auto& observer = slot->observer;
			if ( snapshotEvent && observer.snapshot )
				observer.snapshot( published );
			if ( observer.command ) {
				for ( const auto& result : results ) {
					if ( !slot->active )
						break;
					observer.command( result );
				}
			}
			if ( observer.meter ) {
				for ( const auto& item : terminal ) {
					if ( !slot->active )
						break;
					observer.meter( item );
				}
				for ( const auto& item : impl.samples ) {
					if ( !slot->active )
						break;
					if ( impl.meters.contains( item.target ) )
						observer.meter( item );
				}
			}
		}
	}
	std::erase_if( impl.listeners, []( const auto& weak ) { return weak.expired(); } );
}

std::optional<MonotonicClock::TimePoint> AudioManager::nextDeadline() const {
	const auto& impl = *mImpl;
	impl.assertOwner();
	auto deadline = impl.retryAt ? impl.retryAt : impl.connectionDeadline;
	for ( const auto& [id, entry] : impl.pending ) {
		if ( !deadline || entry.deadline < *deadline )
			deadline = entry.deadline;
	}
	return deadline;
}

} // namespace EE::SystemAudio
