#include "../../../tools/eemix/mixercontroller.hpp"
#include "../utest.hpp"
#include <backend/audiobackend.hpp>
#include <limits>

namespace EE::SystemAudio::Private {

class ManagerTestAccess {
  public:
	static std::unique_ptr<AudioManager> make( AudioManagerOptions options,
											   std::unique_ptr<Backend> backend,
											   System::MonotonicClock::TimePoint ( *now )() ) {
		return std::unique_ptr<AudioManager>(
			new AudioManager( std::move( options ), std::move( backend ), now ) );
	}
};

} // namespace EE::SystemAudio::Private

using namespace EE;
using namespace EE::System;
using namespace EE::SystemAudio;
using namespace EE::SystemAudio::Private;

namespace {

constexpr ObjectKey Output{ 7, Kind::Output };
constexpr ObjectKey Input{ 7, Kind::Input };
constexpr ObjectKey Playback{ 7, Kind::Playback };
MonotonicClock::TimePoint tick;
MonotonicClock::TimePoint now() {
	return tick;
}

class MockBackend final : public Backend {
  public:
	void start( Mailbox& queue, Uint64 generation ) override {
		++starts;
		this->generation = generation;
		mailbox = &queue;
		emit( State{ Connection::Connecting, {} } );
	}
	void stop() override {
		if ( mailbox )
			++stops;
		mailbox = nullptr;
	}
	void submit( const Command& command ) override { sent.push_back( command ); }
	void cancel( RequestId id ) override { cancelled.push_back( id ); }
	void monitor( AudioObjectId id, bool active ) override { meters.emplace_back( id, active ); }

	void emit( Observation event ) { mailbox->push( std::move( event ) ); }
	void finish( size_t index, Status status = Status::Accepted ) {
		const auto& command = sent.at( index );
		emit( CommandResult{ command.request, command.target, {}, {}, status } );
	}
	void peak( AudioObjectId id, float value ) {
		mailbox->sample( { id, now(), value, MeterState::Active } );
	}

	Mailbox* mailbox{};
	Uint64 generation{};
	unsigned starts{}, stops{};
	std::vector<Command> sent;
	std::vector<RequestId> cancelled;
	std::vector<std::pair<AudioObjectId, bool>> meters;
};

struct Fixture {
	MockBackend* backend{};
	std::unique_ptr<AudioManager> manager;
	std::vector<CommandResult> results;
	std::vector<AudioMeterSample> samples;
	AudioManager::Listener listener;
	unsigned snapshots{};
	ObservedEndpoint output;
	ObservedEndpoint input;
	ObservedStream playback;

	Fixture() {
		tick = {};
		auto mock = std::make_unique<MockBackend>();
		backend = mock.get();
		manager =
			ManagerTestAccess::make( { .operationTimeout = Seconds( 2 ) }, std::move( mock ), now );
		listener = manager->subscribe(
			{ [this]( const AudioManager::Snapshot& ) { ++snapshots; },
			  [this]( const CommandResult& result ) { results.push_back( result ); },
			  [this]( const AudioMeterSample& sample ) { samples.push_back( sample ); } } );
		output.key = Output;
		output.value.id = Identity::allocate();
		output.value.name = "speakers";
		output.value.canSelectDefault = true;
		output.value.control = {
			{ { { "left", .8f }, { "right", .4f } }, -.5f, .8f, 1.5f, Access::Writable },
			false,
			Access::Writable,
			true };
		input = output;
		input.key = Input;
		input.value.id = Identity::allocate();
		input.value.name = "microphone";
		input.value.direction = Direction::Capture;
		playback.key = Playback;
		playback.value.id = Identity::allocate();
		playback.value.name = "Music";
		playback.value.canMove = true;
		playback.endpoint = Output;
	}

	void ready() {
		manager->start();
		backend->emit( State{ Connection::Synchronizing, {} } );
		backend->emit( playback );
		backend->emit( Server{ "mock", "1", "speakers", "microphone" } );
		backend->emit( output );
		backend->emit( input );
		backend->emit( State{ Connection::Ready, {} } );
		manager->dispatchPending();
	}
};

} // namespace

UTEST( SystemAudio, inertStartAndListenerLifetime ) {
	Fixture f;
	ASSERT_EQ( 0u, f.backend->starts );
	ASSERT_EQ( 0u, f.snapshots );
	f.manager->start();
	f.manager->start();
	ASSERT_EQ( 1u, f.backend->starts );

	auto token =
		f.manager->subscribe( { .snapshot = [&]( const auto& ) { ASSERT_TRUE( false ); } } );
	token = {};
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.snapshots );
	f.listener = {};
	f.manager->stop();
	f.manager->stop();
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.snapshots );
	ASSERT_EQ( 1u, f.backend->stops );
	ASSERT_TRUE( f.manager->getSnapshot()->connection == Connection::Stopped );
}

UTEST( SystemAudio, unavailableBackendStaysIdle ) {
	auto manager = ManagerTestAccess::make( {}, nullptr, now );
	std::vector<CommandResult> results;
	auto listener = manager->subscribe(
		{ .command = [&]( const CommandResult& result ) { results.push_back( result ); } } );
	manager->start();
	manager->dispatchPending();
	ASSERT_TRUE( manager->getSnapshot()->connection == Connection::Unavailable );
	ASSERT_FALSE( manager->getSnapshot()->diagnostic.empty() );
	ASSERT_FALSE( manager->nextDeadline().has_value() );
	const auto request = manager->setMuted( Identity::allocate(), true );
	manager->dispatchPending();
	ASSERT_EQ( 1u, results.size() );
	ASSERT_EQ( request, results[0].request );
	ASSERT_TRUE( results[0].status == Status::Disconnected );
	manager->reconnect();
	manager->dispatchPending();
	ASSERT_TRUE( manager->getSnapshot()->connection == Connection::Unavailable );
	ASSERT_FALSE( manager->nextDeadline().has_value() );
}

UTEST( SystemAudio, topologyAndIncarnations ) {
	Fixture f;
	f.ready();
	const auto original = f.manager->getSnapshot();
	ASSERT_TRUE( original->defaultPlayback == f.output.value.id );
	ASSERT_TRUE( original->defaultCapture == f.input.value.id );
	ASSERT_TRUE( original->stream( f.playback.value.id )->endpoint == f.output.value.id );
	const auto badRoute = f.manager->moveStream( f.playback.value.id, f.input.value.id );
	f.backend->emit( Output );
	f.manager->dispatchPending();
	ASSERT_EQ( badRoute, f.results.at( 0 ).request );
	ASSERT_TRUE( f.results[0].status == Status::InvalidArgument );
	ASSERT_TRUE( !f.manager->getSnapshot()->defaultPlayback );
	ASSERT_TRUE( !f.manager->getSnapshot()->stream( f.playback.value.id )->endpoint );

	const auto old = f.output.value.id;
	f.output.value.id = Identity::allocate();
	f.backend->emit( f.output );
	f.manager->dispatchPending();
	ASSERT_TRUE( original->defaultPlayback == old );
	ASSERT_TRUE( f.manager->getSnapshot()->defaultPlayback == f.output.value.id );
	ASSERT_TRUE( f.manager->getSnapshot()->stream( f.playback.value.id )->endpoint ==
				 f.output.value.id );
	f.manager->setMuted( old, true );
	f.manager->dispatchPending();
	ASSERT_TRUE( f.results.back().status == Status::StaleObject );
	ASSERT_TRUE( f.backend->sent.empty() );
}

UTEST( SystemAudio, coalescingOrderingAndTimeout ) {
	Fixture f;
	f.ready();
	const auto id = f.output.value.id;
	const auto first = f.manager->setVolume( id, .2f, AudioManager::VolumeUpdate::Deferred );
	const auto second = f.manager->setVolume( id, .3f, AudioManager::VolumeUpdate::Deferred );
	ASSERT_TRUE( f.backend->sent.empty() );
	const auto final = f.manager->setVolume( id, .5f );
	const auto mute = f.manager->setMuted( id, true );
	ASSERT_EQ( 2u, f.backend->sent.size() );
	ASSERT_EQ( final, f.backend->sent[0].request );
	ASSERT_EQ( mute, f.backend->sent[1].request );
	f.backend->finish( 1 );
	f.backend->finish( 1 ); // Duplicate acknowledgement.
	f.manager->dispatchPending();
	ASSERT_EQ( 3u, f.results.size() );
	ASSERT_EQ( first, f.results[0].request );
	ASSERT_EQ( second, f.results[1].request );
	ASSERT_TRUE( f.results[0].status == Status::Superseded );
	ASSERT_TRUE( f.results[1].status == Status::Superseded );
	ASSERT_EQ( mute, f.results[2].request );
	ASSERT_TRUE( f.results[2].status == Status::Accepted );
	ASSERT_EQ( .8f, f.manager->getSnapshot()->endpoint( id )->control.volume.level );
	tick += Seconds( 3 );
	f.manager->dispatchPending();
	ASSERT_EQ( final, f.backend->cancelled.at( 0 ) );
	ASSERT_EQ( final, f.results.back().request );
	ASSERT_TRUE( f.results.back().status == Status::Timeout );
	f.backend->finish( 0 );
	f.manager->dispatchPending();
	ASSERT_EQ( 4u, f.results.size() );
}

UTEST( SystemAudio, capabilitiesAndVolumeValidation ) {
	Fixture f;
	f.output.value.control.volume.balance.reset();
	f.playback.value.control.volume.access = Access::ReadOnly;
	f.ready();
	const auto id = f.output.value.id;
	f.manager->setBalance( id, .5f );
	f.manager->setVolume( id, std::numeric_limits<float>::infinity() );
	f.manager->setVolume( id, std::numeric_limits<float>::quiet_NaN() );
	f.manager->setVolume( id, -1.f );
	f.manager->setVolume( id, 1.6f );
	f.manager->setChannelVolumes( id, std::array{ .2f } );
	f.manager->setVolume( f.playback.value.id, .5f );
	f.manager->setVolume( id, 1.5f );
	f.manager->setChannelVolumes( id, std::array{ 0.f, 1.f } );
	f.manager->dispatchPending();
	ASSERT_EQ( 2u, f.backend->sent.size() );
	ASSERT_EQ( 7u, f.results.size() );
	ASSERT_TRUE( f.results[0].status == Status::Unsupported );
	for ( size_t i = 1; i < 6; ++i )
		ASSERT_TRUE( f.results[i].status == Status::InvalidArgument );
	ASSERT_TRUE( f.results[6].status == Status::Unsupported );
}

UTEST( SystemAudio, disconnectFinishesAttemptsAndReconnectDoesNotReplay ) {
	Fixture f;
	f.ready();
	const auto original = f.manager->getSnapshot();
	const auto id = original->defaultPlayback;
	const auto sent = f.manager->setMuted( id, true );
	const auto queued = f.manager->setVolume( id, .2f, AudioManager::VolumeUpdate::Deferred );
	f.backend->emit( State{ Connection::Disconnected, "server died", true } );
	f.manager->dispatchPending();
	ASSERT_TRUE( f.manager->getSnapshot()->connection == Connection::RetryScheduled );
	ASSERT_TRUE( f.manager->getSnapshot()->endpoints.empty() );
	ASSERT_EQ( 2u, f.results.size() );
	ASSERT_EQ( sent, f.results[0].request );
	ASSERT_EQ( queued, f.results[1].request );
	ASSERT_TRUE( f.results[0].status == Status::Disconnected );
	ASSERT_TRUE( f.results[1].status == Status::Disconnected );
	tick += Milliseconds( 499 );
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.backend->starts );
	tick += Milliseconds( 1 );
	f.manager->dispatchPending();
	ASSERT_EQ( 2u, f.backend->starts );
	ASSERT_TRUE( f.manager->getSnapshot()->generation > original->generation );
	ASSERT_EQ( 1u, f.backend->sent.size() );
	f.backend->emit( State{ Connection::Disconnected, "failed essential list", true } );
	f.manager->dispatchPending();
	ASSERT_TRUE( f.manager->getSnapshot()->connection == Connection::RetryScheduled );
}

UTEST( SystemAudio, referenceCountedMetersAndBoundedSamples ) {
	Fixture f;
	f.ready();
	const auto id = f.output.value.id;
	auto first = f.manager->monitorPeak( id );
	auto second = f.manager->monitorPeak( id );
	ASSERT_EQ( 1u, f.backend->meters.size() );
	first = {};
	ASSERT_EQ( 1u, f.backend->meters.size() );
	for ( int i = 0; i <= 100; ++i )
		f.backend->peak( id, i / 100.f );
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.samples.size() );
	ASSERT_EQ( 1.f, f.samples.front().peak );
	second = {};
	ASSERT_EQ( 2u, f.backend->meters.size() );
	ASSERT_FALSE( f.backend->meters.back().second );
	f.backend->peak( id, .8f );
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.samples.size() );
	auto removed = f.manager->monitorPeak( id );
	auto removedInput = f.manager->monitorPeak( f.input.value.id );
	f.backend->peak( id, .4f );
	f.backend->emit( Output );
	f.backend->emit( Input );
	f.manager->dispatchPending();
	ASSERT_EQ( 3u, f.samples.size() );
	ASSERT_TRUE( f.samples[1].state == MeterState::Inactive );
	ASSERT_TRUE( f.samples[2].state == MeterState::Inactive );
	ASSERT_TRUE( f.samples[1].target != f.samples[2].target );
	ASSERT_EQ( 6u, f.backend->meters.size() );
	removed = {};
	removedInput = {};
	ASSERT_EQ( 6u, f.backend->meters.size() );
}

UTEST( SystemAudio, hundredConnectionCyclesResolveInFlightWork ) {
	Fixture f;
	for ( unsigned i = 0; i < 100; ++i ) {
		f.output.value.id = Identity::allocate();
		f.ready();
		auto meter = f.manager->monitorPeak( f.output.value.id );
		f.manager->setMuted( f.output.value.id, true );
		f.manager->stop();
		f.manager->dispatchPending();
		ASSERT_TRUE( f.results.back().status == Status::Cancelled );
		ASSERT_TRUE( f.samples.back().state == MeterState::Inactive );
	}
	ASSERT_EQ( 100u, f.backend->starts );
	ASSERT_EQ( 100u, f.backend->stops );
	ASSERT_EQ( 100u, f.results.size() );
}

UTEST( MixerController, shortcutRepeatsAndDefaultChange ) {
	Fixture f;
	f.ready();
	EEMix::MixerController controller( *f.manager );
	controller.adjustDefault( -1 );
	controller.adjustDefault( -1 );
	controller.adjustDefault( -1 );
	const auto& control = f.output.value.control;
	ASSERT_TRUE( std::abs( controller.volume( f.output.value.id, control ) - .65f ) < .001f );
	tick += Milliseconds( 35 );
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.backend->sent.size() );
	ASSERT_TRUE( std::abs( f.backend->sent.back().level - .65f ) < .001f );

	controller.adjustDefault( -1 );
	f.backend->emit( Server{ "mock", "1", "another-output", "microphone" } );
	tick += Milliseconds( 35 );
	f.manager->dispatchPending();
	ASSERT_EQ( 1u, f.backend->sent.size() );
	ASSERT_TRUE( f.results.back().status == Status::StaleObject );
	controller.observe( f.manager->getSnapshot() );
	ASSERT_FALSE( controller.complete( f.results.back() ) );
	ASSERT_FALSE( controller.pending( f.output.value.id ) );
	ASSERT_FALSE( controller.osd().accepted );
}

UTEST( MixerController, volumeFeedbackRequiresCommitAndAcceptance ) {
	Fixture f;
	f.ready();
	EEMix::MixerController controller( *f.manager );
	const auto id = f.output.value.id;

	controller.setVolume( id, .7f, true );
	tick += Milliseconds( 35 );
	f.manager->dispatchPending();
	f.backend->finish( 0 );
	f.manager->dispatchPending();
	ASSERT_FALSE( controller.complete( f.results.back() ) );

	controller.setVolume( id, .7f, false );
	f.backend->finish( 1 );
	f.manager->dispatchPending();
	ASSERT_TRUE( controller.complete( f.results.back() ) );

	controller.adjustDefault( -1 );
	tick += Milliseconds( 35 );
	f.manager->dispatchPending();
	f.backend->finish( 2 );
	f.manager->dispatchPending();
	ASSERT_TRUE( controller.complete( f.results.back() ) );

	controller.toggleMute( id );
	f.backend->finish( 3 );
	f.manager->dispatchPending();
	ASSERT_FALSE( controller.complete( f.results.back() ) );
}
