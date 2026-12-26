#include "pulsebackend.hpp"

#include "pulseconversion.hpp"
#include <algorithm>
#include <cmath>
#include <pulse/timeval.h>
#include <set>
#include <utility>

namespace EE::SystemAudio::Private {

namespace {

constexpr ObjectKey ServerKey{ 0, Kind::Server };
constexpr pa_usec_t QueryTimeout = 5 * PA_USEC_PER_SEC;

struct Lock {
	const PulseApi& api;
	pa_threaded_mainloop* loop;
	Lock( const PulseApi& api, pa_threaded_mainloop* loop ) : api( api ), loop( loop ) {
		api.threaded_mainloop_lock( loop );
	}
	~Lock() { api.threaded_mainloop_unlock( loop ); }
};

class Operation {
  public:
	explicit Operation( const PulseApi& api ) : mApi( api ) {}
	Operation( const Operation& ) = delete;
	Operation& operator=( const Operation& ) = delete;
	~Operation() {
		if ( mOperation ) {
			mApi.operation_cancel( mOperation );
			finish();
		}
	}

	void set( pa_operation* operation ) { mOperation = operation; }
	explicit operator bool() const { return mOperation != nullptr; }
	void finish() {
		if ( auto* operation = std::exchange( mOperation, nullptr ) )
			mApi.operation_unref( operation );
	}

  private:
	const PulseApi& mApi;
	pa_operation* mOperation{};
};

bool changesVolume( Command::Type type ) {
	return type == Command::Type::Volume || type == Command::Type::Balance ||
		   type == Command::Type::Channels;
}

Status errorStatus( int error ) {
	switch ( error ) {
		case PA_ERR_ACCESS:
		case PA_ERR_AUTHKEY:
			return Status::PermissionDenied;
		case PA_ERR_NOENTITY:
			return Status::StaleObject;
		case PA_ERR_INVALID:
			return Status::InvalidArgument;
		case PA_ERR_NOTSUPPORTED:
		case PA_ERR_NOTIMPLEMENTED:
			return Status::Unsupported;
		case PA_ERR_TIMEOUT:
			return Status::Timeout;
		case PA_ERR_CONNECTIONTERMINATED:
		case PA_ERR_CONNECTIONREFUSED:
		case PA_ERR_KILLED:
			return Status::Disconnected;
		default:
			return Status::BackendFailure;
	}
}

const char* safe( const char* text ) {
	return text ? text : "";
}

} // namespace

class PulseBackend::Session {
  public:
	Session( Mailbox& mailbox, Uint64 generation ) :
		mMailbox( mailbox ), mGeneration( generation ) {}
	~Session();

	void start();
	void submit( const Command& );
	void cancel( RequestId );
	void monitor( AudioObjectId, bool );

  private:
	struct Lookup {
		ObjectKey key;
		bool baseline{};
		auto operator<=>( const Lookup& ) const = default;
	};

	struct Query {
		Session& session;
		Lookup lookup;
		pa_usec_t deadline;
		Operation operation;
		std::optional<PulseObservation> observation;

		Query( Session& session, Lookup lookup ) :
			session( session ),
			lookup( lookup ),
			deadline( session.mApi.rtclock_now() + QueryTimeout ),
			operation( session.mApi ) {}
	};

	struct Mutation {
		Session& session;
		ObjectKey key;
		RequestId request;
		AudioObjectId id;
		Operation operation;
		bool volumeWrite;

		Mutation( Session& session, ObjectKey key, const Command& command ) :
			session( session ),
			key( key ),
			request( command.request ),
			id( command.target ),
			operation( session.mApi ),
			volumeWrite( changesVolume( command.type ) ) {}
	};

	struct Meter {
		Session& session;
		AudioObjectId id;
		std::string source;
		AudioObjectId routeId;
		pa_stream* stream{};
		System::MonotonicClock::TimePoint nextSample;
		float peak{};
		bool sampled{};

		Meter( Session& session, AudioObjectId id ) : session( session ), id( id ) {}
		~Meter() { close(); }
		void close();
		void refresh();
		void report( MeterState state );
		static void stateChanged( pa_stream*, void* );
		static void read( pa_stream*, size_t, void* );
	};

	// All fields accessed by callbacks are protected by the threaded mainloop lock.
	PulseApi mApi;
	PulseConversion mConversion{ mApi };
	Mailbox& mMailbox;
	const Uint64 mGeneration;
	pa_threaded_mainloop* mLoop{};
	pa_context* mContext{};
	pa_time_event* mDeadlineTimer{};
	Operation mSubscription{ mApi };
	std::map<Lookup, Query> mQueries;
	std::map<RequestId, Mutation> mMutations;
	std::map<RequestId, Command> mWaitingVolumes;
	std::map<ObjectKey, RequestId> mVolumeInFlight;
	std::set<ObjectKey> mVolumeRefresh;
	std::map<ObjectKey, PulseObject> mRegistry;
	std::map<AudioObjectId, ObjectKey> mKeys;
	std::map<AudioObjectId, Meter> mMeters;
	std::map<pa_stream*, pa_usec_t> mRetiringMeters;
	std::set<ObjectKey> mDirty;
	Server mServer;
	unsigned mRemaining{};
	bool mThreadRunning{};
	bool mEnumerating{};
	bool mReady{};
	bool mFailed{};
	bool mStopping{};

	void fail( std::string message, bool retry = true );
	void failContext( const char* action );
	void query( Lookup lookup );
	void queryComplete( Query& query, int error );
	void store( PulseObservation observation );
	void retire( ObjectKey key );
	void changed( ObjectKey key );
	void maybeReady();
	void updateDeadlineTimer();
	void refreshMeters();
	void closeMeter( pa_stream* stream );
	void releaseMeterStream( pa_stream* stream );

	template <typename Info> static void info( pa_context*, const Info*, int, void* );
	static void contextState( pa_context*, void* );
	static void subscribed( pa_context*, int, void* );
	static void subscriptionEvent( pa_context*, pa_subscription_event_type_t, Uint32, void* );
	static void serverInfo( pa_context*, const pa_server_info*, void* );
	static void deadlineReached( pa_mainloop_api*, pa_time_event*, const timeval*, void* );
	static void acknowledged( pa_context*, int, void* );
	static void retiringMeterState( pa_stream*, void* );

	pa_operation* mutate( const Command& command, Mutation& mutation, const PulseObject& object );
	void commandError( const Command& command, Status status );
	void submitLocked( const Command& command );
	void sendNextVolume( ObjectKey key );
};

PulseBackend::Session::~Session() {
	if ( mThreadRunning ) {
		{
			Lock lock( mApi, mLoop );
			mStopping = true;
			mMeters.clear();
			for ( const auto& [stream, time] : mRetiringMeters )
				releaseMeterStream( stream );
			mRetiringMeters.clear();
			mMutations.clear();
			mQueries.clear();
			if ( mDeadlineTimer )
				mApi.threaded_mainloop_get_api( mLoop )->time_free( mDeadlineTimer );
			if ( mContext ) {
				mApi.context_set_subscribe_callback( mContext, nullptr, nullptr );
				mApi.context_set_state_callback( mContext, nullptr, nullptr );
				// Disconnect cancels a subscription still awaiting acknowledgement. The
				// reference is released here while its callback userdata is still alive.
				mApi.context_disconnect( mContext );
				mSubscription.finish();
				mApi.context_unref( mContext );
			}
		}
		mApi.threaded_mainloop_stop( mLoop );
	}
	if ( mLoop )
		mApi.threaded_mainloop_free( mLoop );
}

void PulseBackend::Session::start() {
	auto error = mApi.load();
	if ( !error.empty() ) {
		mMailbox.push( State{ Connection::Unavailable, std::move( error ) } );
		return;
	}
	mLoop = mApi.threaded_mainloop_new();
	if ( !mLoop || mApi.threaded_mainloop_start( mLoop ) < 0 ) {
		fail( "Could not start the PulseAudio mainloop" );
		return;
	}
	mThreadRunning = true;
	Lock lock( mApi, mLoop );
	mMailbox.push( State{ Connection::Connecting, {} } );
	mContext = mApi.context_new( mApi.threaded_mainloop_get_api( mLoop ), "eepp SystemAudio" );
	if ( !mContext ) {
		fail( "Could not create a PulseAudio context" );
		return;
	}
	mApi.context_set_state_callback( mContext, contextState, this );
	if ( mApi.context_connect( mContext, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr ) < 0 )
		failContext( "Could not connect to the audio server" );
}

void PulseBackend::Session::fail( std::string message, bool retry ) {
	if ( !std::exchange( mFailed, true ) )
		mMailbox.push( State{ Connection::Disconnected, std::move( message ), retry } );
}

void PulseBackend::Session::failContext( const char* action ) {
	int error = mApi.context_errno( mContext );
	fail( std::string( action ) + ": " + safe( mApi.strerror( error ) ),
		  error != PA_ERR_ACCESS && error != PA_ERR_AUTHKEY );
}

void PulseBackend::Session::contextState( pa_context* context, void* data ) {
	auto& self = *static_cast<Session*>( data );
	switch ( self.mApi.context_get_state( context ) ) {
		case PA_CONTEXT_READY: {
			self.mMailbox.push( State{ Connection::Synchronizing, {} } );
			self.mEnumerating = true;
			self.mApi.context_set_subscribe_callback( context, subscriptionEvent, &self );
			const auto mask = static_cast<pa_subscription_mask_t>(
				PA_SUBSCRIPTION_MASK_CARD | PA_SUBSCRIPTION_MASK_SINK |
				PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SINK_INPUT |
				PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT | PA_SUBSCRIPTION_MASK_SERVER );
			self.mSubscription.set(
				self.mApi.context_subscribe( context, mask, subscribed, &self ) );
			if ( !self.mSubscription )
				self.failContext( "Could not subscribe to audio events" );
			break;
		}
		case PA_CONTEXT_FAILED:
			self.failContext( "Audio server connection failed" );
			break;
		case PA_CONTEXT_TERMINATED:
			self.fail( "Audio server connection terminated" );
			break;
		default:
			break;
	}
}

void PulseBackend::Session::subscribed( pa_context*, int success, void* data ) {
	auto& self = *static_cast<Session*>( data );
	self.mSubscription.finish();
	if ( !success ) {
		self.failContext( "Audio server rejected the event subscription" );
		return;
	}
	self.mRemaining = 6;
	for ( auto kind :
		  { Kind::Card, Kind::Output, Kind::Input, Kind::Playback, Kind::Recording, Kind::Server } )
		self.query( { { 0, kind }, true } );
}

void PulseBackend::Session::subscriptionEvent( pa_context*, pa_subscription_event_type_t event,
											   Uint32 index, void* data ) {
	auto& self = *static_cast<Session*>( data );
	ObjectKey key{ index, Kind::Card };
	switch ( event & PA_SUBSCRIPTION_EVENT_FACILITY_MASK ) {
		case PA_SUBSCRIPTION_EVENT_CARD:
			break;
		case PA_SUBSCRIPTION_EVENT_SINK:
			key.kind = Kind::Output;
			break;
		case PA_SUBSCRIPTION_EVENT_SOURCE:
			key.kind = Kind::Input;
			break;
		case PA_SUBSCRIPTION_EVENT_SINK_INPUT:
			key.kind = Kind::Playback;
			break;
		case PA_SUBSCRIPTION_EVENT_SOURCE_OUTPUT:
			key.kind = Kind::Recording;
			break;
		case PA_SUBSCRIPTION_EVENT_SERVER:
			key = ServerKey;
			break;
		default:
			return;
	}
	auto type = event & PA_SUBSCRIPTION_EVENT_TYPE_MASK;
	if ( type == PA_SUBSCRIPTION_EVENT_REMOVE || type == PA_SUBSCRIPTION_EVENT_NEW )
		self.retire( key );
	self.changed( key );
}

void PulseBackend::Session::changed( ObjectKey key ) {
	if ( mFailed )
		return;
	if ( mEnumerating || mQueries.contains( { key, false } ) ) {
		mDirty.insert( key );
		if ( mDirty.size() > 4096 )
			fail( "Audio topology changed too quickly to synchronize" );
	} else {
		query( { key, false } );
	}
}

void PulseBackend::Session::query( Lookup lookup ) {
	if ( mFailed )
		return;
	if ( mQueries.size() >= 4096 ) {
		fail( "Too many pending audio lookups" );
		return;
	}
	auto& request = mQueries.try_emplace( lookup, *this, lookup ).first->second;
	const bool all = lookup.baseline;
	const auto index = lookup.key.index;
	pa_operation* operation{};
	switch ( lookup.key.kind ) {
		case Kind::Card:
			operation =
				all ? mApi.context_get_card_info_list( mContext, info<pa_card_info>, &request )
					: mApi.context_get_card_info_by_index( mContext, index, info<pa_card_info>,
														   &request );
			break;
		case Kind::Output:
			operation =
				all ? mApi.context_get_sink_info_list( mContext, info<pa_sink_info>, &request )
					: mApi.context_get_sink_info_by_index( mContext, index, info<pa_sink_info>,
														   &request );
			break;
		case Kind::Input:
			operation =
				all ? mApi.context_get_source_info_list( mContext, info<pa_source_info>, &request )
					: mApi.context_get_source_info_by_index( mContext, index, info<pa_source_info>,
															 &request );
			break;
		case Kind::Playback:
			operation = all ? mApi.context_get_sink_input_info_list(
								  mContext, info<pa_sink_input_info>, &request )
							: mApi.context_get_sink_input_info(
								  mContext, index, info<pa_sink_input_info>, &request );
			break;
		case Kind::Recording:
			operation = all ? mApi.context_get_source_output_info_list(
								  mContext, info<pa_source_output_info>, &request )
							: mApi.context_get_source_output_info(
								  mContext, index, info<pa_source_output_info>, &request );
			break;
		case Kind::Server:
			operation = mApi.context_get_server_info( mContext, serverInfo, &request );
			break;
	}
	request.operation.set( operation );
	if ( !operation ) {
		const int error = mApi.context_errno( mContext );
		queryComplete( request, error == PA_OK ? PA_ERR_INTERNAL : error );
	} else if ( !mDeadlineTimer )
		updateDeadlineTimer();
}

template <typename Info>
void PulseBackend::Session::info( pa_context* context, const Info* value, int eol, void* data ) {
	auto& request = *static_cast<Query*>( data );
	auto& self = request.session;
	if ( self.mFailed )
		return;
	if ( eol ) {
		self.queryComplete( request, eol < 0 ? self.mApi.context_errno( context ) : PA_OK );
		return;
	}
	if ( !value || self.mDirty.contains( { value->index, request.lookup.key.kind } ) )
		return;
	if constexpr ( std::is_same_v<Info, pa_source_output_info> ) {
		// This connection only records for its own meters. Other connections from this
		// process and other applications remain visible.
		if ( value->client == self.mApi.context_get_index( context ) )
			return;
	}
	auto observation = self.mConversion.read( *value );
	if ( request.lookup.baseline )
		self.store( std::move( observation ) );
	else
		request.observation = std::move( observation );
}

void PulseBackend::Session::serverInfo( pa_context* context, const pa_server_info* value,
										void* data ) {
	auto& request = *static_cast<Query*>( data );
	auto& self = request.session;
	if ( self.mFailed )
		return;
	if ( value && !self.mDirty.contains( ServerKey ) ) {
		self.mServer = { safe( value->server_name ), safe( value->server_version ),
						 safe( value->default_sink_name ), safe( value->default_source_name ) };
		self.mMailbox.push( self.mServer );
	}
	const auto error = self.mApi.context_errno( context );
	self.queryComplete( request, value ? PA_OK : error == PA_OK ? PA_ERR_PROTOCOL : error );
}

void PulseBackend::Session::queryComplete( Query& request, int error ) {
	const auto lookup = request.lookup;
	request.operation.finish();
	const bool superseded = !lookup.baseline && mDirty.erase( lookup.key );
	if ( error == PA_OK && !lookup.baseline && lookup.key != ServerKey && !superseded ) {
		if ( request.observation )
			store( std::move( *request.observation ) );
		else
			retire( lookup.key );
	}
	mQueries.erase( lookup );
	if ( error != PA_OK && !superseded ) {
		if ( !lookup.baseline && lookup.key != ServerKey && error == PA_ERR_NOENTITY )
			retire( lookup.key );
		else {
			fail( std::string( "Audio introspection failed: " ) + safe( mApi.strerror( error ) ) );
			return;
		}
	}
	if ( lookup.baseline && --mRemaining == 0 ) {
		// A dirty key is never accepted from a baseline response. Start fresh lookups
		// only after every baseline query has finished, including the server defaults.
		mEnumerating = false;
		auto dirty = std::exchange( mDirty, {} );
		for ( auto key : dirty )
			query( { key, false } );
	} else if ( superseded ) {
		query( lookup );
	} else if ( mVolumeRefresh.erase( lookup.key ) ) {
		sendNextVolume( lookup.key );
	}
	maybeReady();
	if ( mQueries.empty() && mRetiringMeters.empty() )
		updateDeadlineTimer();
}

void PulseBackend::Session::maybeReady() {
	if ( !mReady && !mFailed && !mEnumerating && mQueries.empty() && mDirty.empty() ) {
		mReady = true;
		mMailbox.push( State{ Connection::Ready, {} } );
	}
}

void PulseBackend::Session::updateDeadlineTimer() {
	if ( mStopping || mFailed )
		return;
	pa_usec_t deadline = PA_USEC_INVALID;
	for ( const auto& [lookup, request] : mQueries )
		deadline = std::min( deadline, request.deadline );
	for ( const auto& [stream, time] : mRetiringMeters )
		deadline = std::min( deadline, time );
	if ( deadline == PA_USEC_INVALID ) {
		if ( auto* timer = std::exchange( mDeadlineTimer, nullptr ) )
			mApi.threaded_mainloop_get_api( mLoop )->time_free( timer );
	} else if ( mDeadlineTimer ) {
		mApi.context_rttime_restart( mContext, mDeadlineTimer, deadline );
	} else {
		mDeadlineTimer = mApi.context_rttime_new( mContext, deadline, deadlineReached, this );
	}
}

void PulseBackend::Session::deadlineReached( pa_mainloop_api*, pa_time_event*, const timeval*,
											 void* data ) {
	auto& self = *static_cast<Session*>( data );
	const auto now = self.mApi.rtclock_now();
	if ( std::ranges::any_of(
			 self.mQueries, [now]( const auto& item ) { return item.second.deadline <= now; } ) ) {
		self.fail( "Audio introspection timed out" );
	} else if ( std::ranges::any_of( self.mRetiringMeters,
									 [now]( const auto& item ) { return item.second <= now; } ) ) {
		self.fail( "An audio meter could not finish closing" );
	} else {
		self.updateDeadlineTimer();
	}
}

void PulseBackend::Session::store( PulseObservation item ) {
	std::visit(
		[&]( auto& observation ) {
			const auto key = observation.key;
			auto it = mRegistry.find( key );
			if ( it == mRegistry.end() ) {
				item.object.id = Identity::allocate();
				mKeys.emplace( item.object.id, key );
			} else {
				item.object.id = it->second.id;
			}
			observation.value.id = item.object.id;
			mRegistry.insert_or_assign( key, std::move( item.object ) );
			mMailbox.push( std::move( observation ) );
		},
		item.value );
	refreshMeters();
}

void PulseBackend::Session::retire( ObjectKey key ) {
	const auto it = mRegistry.find( key );
	if ( it == mRegistry.end() )
		return;
	const auto id = it->second.id;
	if ( auto write = mVolumeInFlight.find( key ); write != mVolumeInFlight.end() ) {
		mMutations.erase( write->second );
		mMailbox.push( CommandResult{ write->second, id, {}, {}, Status::StaleObject } );
		mVolumeInFlight.erase( write );
	}
	for ( auto queued = mWaitingVolumes.begin(); queued != mWaitingVolumes.end(); ) {
		if ( queued->second.target == id ) {
			commandError( queued->second, Status::StaleObject );
			queued = mWaitingVolumes.erase( queued );
		} else {
			++queued;
		}
	}
	mVolumeRefresh.erase( key );
	mMeters.erase( id );
	mKeys.erase( id );
	mRegistry.erase( it );
	mMailbox.push( key );
	refreshMeters();
}

void PulseBackend::Session::commandError( const Command& command, Status status ) {
	mMailbox.push( CommandResult{ command.request, command.target, {}, {}, status } );
}

void PulseBackend::Session::submit( const Command& command ) {
	if ( !mThreadRunning ) {
		commandError( command, Status::Disconnected );
		return;
	}
	Lock lock( mApi, mLoop );
	submitLocked( command );
}

void PulseBackend::Session::submitLocked( const Command& command ) {
	if ( mFailed || !mReady || command.generation != mGeneration ) {
		commandError( command, Status::Disconnected );
		return;
	}
	const auto it = mKeys.find( command.target );
	if ( it == mKeys.end() ) {
		commandError( command, Status::StaleObject );
		return;
	}
	const auto key = it->second;
	const auto& object = mRegistry.at( key );
	if ( command.currentDefault &&
		 ( ( key.kind != Kind::Output && key.kind != Kind::Input ) ||
		   object.name != ( key.kind == Kind::Output ? mServer.playback : mServer.capture ) ||
		   mQueries.contains( { ServerKey, false } ) ) ) {
		commandError( command, Status::StaleObject );
		return;
	}
	if ( command.destination && !mKeys.contains( command.destination ) ) {
		commandError( command, Status::StaleObject );
		return;
	}
	const bool volume = changesVolume( command.type );
	if ( volume && ( mVolumeInFlight.contains( key ) || mVolumeRefresh.contains( key ) ) ) {
		mWaitingVolumes.emplace( command.request, command );
		return;
	}
	auto mutation = mMutations.try_emplace( command.request, *this, key, command ).first;
	if ( auto* operation = mutate( command, mutation->second, object ) ) {
		mutation->second.operation.set( operation );
		if ( volume )
			mVolumeInFlight.emplace( key, command.request );
	} else if ( mMutations.contains( command.request ) ) {
		acknowledged( mContext, 0, &mutation->second );
	}
}

void PulseBackend::Session::sendNextVolume( ObjectKey key ) {
	const auto object = mRegistry.find( key );
	if ( object == mRegistry.end() || mFailed )
		return;
	// A successful volume edit is re-read before applying another edit to its channel
	// vector. This keeps a later scalar write from undoing an earlier balance change.
	while ( !mVolumeInFlight.contains( key ) && !mVolumeRefresh.contains( key ) ) {
		auto it = std::ranges::find_if( mWaitingVolumes, [&]( const auto& item ) {
			return item.second.target == object->second.id;
		} );
		if ( it == mWaitingVolumes.end() )
			return;
		auto next = mWaitingVolumes.extract( it );
		submitLocked( next.mapped() );
	}
}

pa_operation* PulseBackend::Session::mutate( const Command& command, Mutation& request,
											 const PulseObject& object ) {
	const auto [index, kind] = request.key;
	switch ( command.type ) {
		case Command::Type::Volume:
		case Command::Type::Channels:
		case Command::Type::Balance: {
			pa_cvolume volume;
			if ( mConversion.writeVolume( object, command, volume ) ) {
				switch ( kind ) {
					case Kind::Output:
						return mApi.context_set_sink_volume_by_index( mContext, index, &volume,
																	  acknowledged, &request );
					case Kind::Input:
						return mApi.context_set_source_volume_by_index( mContext, index, &volume,
																		acknowledged, &request );
					case Kind::Playback:
						return mApi.context_set_sink_input_volume( mContext, index, &volume,
																   acknowledged, &request );
					case Kind::Recording:
						return mApi.context_set_source_output_volume( mContext, index, &volume,
																	  acknowledged, &request );
					default:
						break;
				}
			}
			break;
		}
		case Command::Type::Mute:
			if ( object.writableMute ) {
				switch ( kind ) {
					case Kind::Output:
						return mApi.context_set_sink_mute_by_index( mContext, index, command.muted,
																	acknowledged, &request );
					case Kind::Input:
						return mApi.context_set_source_mute_by_index(
							mContext, index, command.muted, acknowledged, &request );
					case Kind::Playback:
						return mApi.context_set_sink_input_mute( mContext, index, command.muted,
																 acknowledged, &request );
					case Kind::Recording:
						return mApi.context_set_source_output_mute( mContext, index, command.muted,
																	acknowledged, &request );
					default:
						break;
				}
			}
			break;
		case Command::Type::Default:
			request.key = ServerKey;
			if ( kind == Kind::Output )
				return mApi.context_set_default_sink( mContext, object.name.c_str(), acknowledged,
													  &request );
			if ( kind == Kind::Input )
				return mApi.context_set_default_source( mContext, object.name.c_str(), acknowledged,
														&request );
			break;
		case Command::Type::Move: {
			const auto destination = mKeys.at( command.destination );
			if ( kind == Kind::Playback && destination.kind == Kind::Output )
				return mApi.context_move_sink_input_by_index( mContext, index, destination.index,
															  acknowledged, &request );
			if ( kind == Kind::Recording && destination.kind == Kind::Input )
				return mApi.context_move_source_output_by_index( mContext, index, destination.index,
																 acknowledged, &request );
			break;
		}
		case Command::Type::Port:
			if ( kind == Kind::Output )
				return mApi.context_set_sink_port_by_index( mContext, index, command.choice.c_str(),
															acknowledged, &request );
			if ( kind == Kind::Input )
				return mApi.context_set_source_port_by_index(
					mContext, index, command.choice.c_str(), acknowledged, &request );
			break;
		case Command::Type::Profile:
			if ( kind == Kind::Card )
				return mApi.context_set_card_profile_by_index(
					mContext, index, command.choice.c_str(), acknowledged, &request );
			break;
	}
	commandError( command, Status::Unsupported );
	mMutations.erase( command.request );
	return nullptr;
}

void PulseBackend::Session::acknowledged( pa_context* context, int success, void* data ) {
	auto& request = *static_cast<Mutation*>( data );
	auto& self = request.session;
	const auto key = request.key;
	CommandResult result{ request.request, request.id, {}, {}, Status::Accepted };
	if ( !success ) {
		const auto nativeError = self.mApi.context_errno( context );
		const auto error = nativeError == PA_OK ? PA_ERR_INTERNAL : nativeError;
		result.nativeError = error;
		result.status = errorStatus( error );
		result.diagnostic = safe( self.mApi.strerror( error ) );
	}
	const bool volumeFinished = request.volumeWrite && self.mVolumeInFlight.erase( key ) != 0;
	request.operation.finish();
	self.mMutations.erase( request.request );
	self.mMailbox.push( std::move( result ) );
	if ( success ) {
		if ( volumeFinished )
			self.mVolumeRefresh.insert( key );
		self.changed( key );
	} else if ( volumeFinished ) {
		self.sendNextVolume( key );
	}
}

void PulseBackend::Session::cancel( RequestId id ) {
	if ( mThreadRunning ) {
		Lock lock( mApi, mLoop );
		mWaitingVolumes.erase( id );
		auto it = mMutations.find( id );
		if ( it == mMutations.end() )
			return;
		const auto key = it->second.key;
		const bool volume = it->second.volumeWrite;
		mMutations.erase( it );
		if ( volume ) {
			mVolumeInFlight.erase( key );
			mVolumeRefresh.insert( key );
			changed( key );
		}
	}
}

void PulseBackend::Session::monitor( AudioObjectId id, bool enable ) {
	if ( !mThreadRunning || !mApi.canMeter )
		return;
	Lock lock( mApi, mLoop );
	if ( !enable )
		mMeters.erase( id );
	else if ( !mFailed && mKeys.contains( id ) )
		mMeters.try_emplace( id, *this, id ).first->second.refresh();
}

void PulseBackend::Session::refreshMeters() {
	for ( auto& [id, meter] : mMeters )
		meter.refresh();
}

void PulseBackend::Session::closeMeter( pa_stream* stream ) {
	mApi.stream_set_read_callback( stream, nullptr, nullptr );
	// libpulse only disconnects a ready stream. If a view releases a meter while its
	// record stream is still being created, keep only a teardown callback and close it
	// as soon as the server replies. The callback belongs to the session, so the view
	// and meter may disappear immediately.
	if ( !mStopping && !mFailed && mApi.stream_get_state( stream ) == PA_STREAM_CREATING ) {
		if ( mRetiringMeters.size() < 512 ) {
			mRetiringMeters.emplace( stream, mApi.rtclock_now() + QueryTimeout );
			mApi.stream_set_state_callback( stream, retiringMeterState, this );
			if ( !mDeadlineTimer )
				updateDeadlineTimer();
			return;
		}
		fail( "Too many audio meters are waiting to close" );
	}
	releaseMeterStream( stream );
}

void PulseBackend::Session::releaseMeterStream( pa_stream* stream ) {
	mApi.stream_set_state_callback( stream, nullptr, nullptr );
	if ( mApi.stream_get_state( stream ) == PA_STREAM_READY )
		mApi.stream_disconnect( stream );
	mApi.stream_unref( stream );
}

void PulseBackend::Session::retiringMeterState( pa_stream* stream, void* data ) {
	auto& self = *static_cast<Session*>( data );
	if ( self.mApi.stream_get_state( stream ) == PA_STREAM_CREATING )
		return;
	self.mRetiringMeters.erase( stream );
	self.releaseMeterStream( stream );
	if ( self.mRetiringMeters.empty() && self.mQueries.empty() )
		self.updateDeadlineTimer();
}

void PulseBackend::Session::Meter::close() {
	if ( auto* closing = std::exchange( stream, nullptr ) )
		session.closeMeter( closing );
}

void PulseBackend::Session::Meter::refresh() {
	const auto key = session.mKeys.at( id );
	const auto& object = session.mRegistry.at( key );
	const auto route =
		object.route ? session.mRegistry.find( *object.route ) : session.mRegistry.end();
	const auto& device = route != session.mRegistry.end() ? route->second : object;
	if ( sampled && source == device.monitor && routeId == device.id )
		return;
	close();
	session.mMailbox.discardSample( id );
	sampled = true;
	source = device.monitor;
	routeId = device.id;
	peak = 0;
	nextSample = {};
	if ( source.empty() ) {
		report( MeterState::Unavailable );
		return;
	}

	auto& api = session.mApi;
	const pa_sample_spec spec{ PA_SAMPLE_FLOAT32NE, 25, 1 };
	stream = api.stream_new( session.mContext, "eepp SystemAudio peak meter", &spec, nullptr );
	if ( !stream || ( key.kind == Kind::Playback &&
					  api.stream_set_monitor_stream( stream, key.index ) < 0 ) ) {
		close();
		report( MeterState::Unavailable );
		return;
	}
	api.stream_set_state_callback( stream, stateChanged, this );
	api.stream_set_read_callback( stream, read, this );
	const pa_buffer_attr buffer{ Uint32( -1 ), Uint32( -1 ), Uint32( -1 ), Uint32( -1 ),
								 sizeof( float ) };
	const auto flags =
		static_cast<pa_stream_flags_t>( PA_STREAM_PEAK_DETECT | PA_STREAM_ADJUST_LATENCY |
										PA_STREAM_DONT_MOVE | PA_STREAM_DONT_INHIBIT_AUTO_SUSPEND );
	if ( api.stream_connect_record( stream, source.c_str(), &buffer, flags ) < 0 ) {
		close();
		report( MeterState::Unavailable );
	}
}

void PulseBackend::Session::Meter::report( MeterState state ) {
	session.mMailbox.sample( { id, System::MonotonicClock::now(), 0, state } );
}

void PulseBackend::Session::Meter::stateChanged( pa_stream* stream, void* data ) {
	auto& self = *static_cast<Meter*>( data );
	switch ( self.session.mApi.stream_get_state( stream ) ) {
		case PA_STREAM_READY:
			self.report( MeterState::Active );
			break;
		case PA_STREAM_FAILED:
		case PA_STREAM_TERMINATED:
			self.report( MeterState::Unavailable );
			break;
		default:
			break;
	}
}

void PulseBackend::Session::Meter::read( pa_stream* stream, size_t bytes, void* data ) {
	auto& self = *static_cast<Meter*>( data );
	auto& api = self.session.mApi;
	while ( bytes ) {
		const void* block{};
		size_t length{};
		if ( api.stream_peek( stream, &block, &length ) < 0 ) {
			self.report( MeterState::Unavailable );
			return;
		}
		if ( !length )
			break;
		auto* samples = static_cast<const float*>( block );
		if ( samples ) {
			for ( size_t i = 0; i < length / sizeof( float ); ++i ) {
				if ( std::isfinite( samples[i] ) )
					self.peak = std::max( self.peak, std::clamp( samples[i], 0.f, 1.f ) );
			}
		}
		if ( api.stream_drop( stream ) < 0 ) {
			self.report( MeterState::Unavailable );
			return;
		}
		bytes -= std::min( bytes, length );
	}
	const auto now = System::MonotonicClock::now();
	if ( now >= self.nextSample ) {
		self.session.mMailbox.sample(
			{ self.id, now, std::exchange( self.peak, 0.f ), MeterState::Active } );
		self.nextSample = now + System::Milliseconds( 35 );
	}
}

PulseBackend::PulseBackend() = default;
PulseBackend::~PulseBackend() = default;

void PulseBackend::start( Mailbox& mailbox, Uint64 generation ) {
	mSession = std::make_unique<Session>( mailbox, generation );
	mSession->start();
}
void PulseBackend::stop() {
	mSession.reset();
}
void PulseBackend::submit( const Command& command ) {
	mSession->submit( command );
}
void PulseBackend::cancel( RequestId request ) {
	mSession->cancel( request );
}
void PulseBackend::monitor( AudioObjectId target, bool enable ) {
	mSession->monitor( target, enable );
}

} // namespace EE::SystemAudio::Private
