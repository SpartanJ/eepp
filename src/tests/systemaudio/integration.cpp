#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <eepp/systemaudio/audiomanager.hpp>
#include <iostream>
#include <map>
#include <mutex>
#include <string_view>

using namespace EE;
using namespace EE::System;
using namespace EE::SystemAudio;

namespace {

class Test {
  public:
	explicit Test( bool retry ) :
		audio( AudioManagerOptions{ [this] {
									   {
										   std::lock_guard lock( mutex );
										   signalled = true;
									   }
									   wakeup.notify_one();
								   },
									Seconds( 4 ), retry } ),
		listener( audio.subscribe(
			{ {},
			  [this]( const CommandResult& result ) { results.emplace( result.request, result ); },
			  [this]( const AudioMeterSample& sample ) {
				  if ( sample.state == MeterState::Active )
					  peaks[sample.target] = std::max( peaks[sample.target], sample.peak );
			  } } ) ) {}

	void require( bool ok, std::string_view message ) {
		if ( ok )
			return;
		const auto snapshot = audio.getSnapshot();
		std::fprintf( stderr, "%.*s (state=%d, revision=%llu, diagnostic=%s)\n",
					  int( message.size() ), message.data(), int( snapshot->connection ),
					  static_cast<unsigned long long>( snapshot->revision ),
					  snapshot->diagnostic.c_str() );
		std::exit( 1 );
	}

	template <typename F> void until( F condition, std::string_view message ) {
		const auto end = MonotonicClock::now() + Seconds( 10 );
		for ( ;; ) {
			{
				std::lock_guard lock( mutex );
				signalled = false;
			}
			audio.dispatchPending();
			if ( condition() )
				return;
			const auto now = MonotonicClock::now();
			require( now < end, message );
			const auto deadline = std::min( end, audio.nextDeadline().value_or( end ) );
			if ( now < deadline ) {
				std::unique_lock lock( mutex );
				wakeup.wait_for( lock,
								 std::chrono::microseconds( ( deadline - now ).asMicroseconds() ),
								 [this] { return signalled; } );
			}
		}
	}

	void accepted( RequestId id ) {
		until( [&] { return results.contains( id ); }, "Command did not complete" );
		const auto& reply = results.at( id );
		require( reply.status == Status::Accepted, reply.diagnostic.empty()
													   ? std::string_view( "Command rejected" )
													   : std::string_view( reply.diagnostic ) );
		results.erase( id );
	}

	AudioObjectId endpoint( std::string_view name ) {
		auto snapshot = audio.getSnapshot();
		for ( const auto& value : snapshot->endpoints ) {
			if ( value.name == name )
				return value.id;
		}
		return {};
	}

	AudioObjectId stream( std::string_view application ) {
		auto snapshot = audio.getSnapshot();
		for ( const auto& value : snapshot->streams ) {
			if ( value.metadata.applicationName == application )
				return value.id;
		}
		return {};
	}

	void phase( const char* text ) { std::cout << text << std::endl; }
	void advance( std::string_view expected ) {
		std::string word;
		std::getline( std::cin, word );
		require( word == expected, "Unexpected harness checkpoint" );
	}

	std::mutex mutex;
	std::condition_variable wakeup;
	bool signalled{};
	std::map<RequestId, CommandResult> results;
	std::map<AudioObjectId, float> peaks;
	AudioManager audio;
	AudioManager::Listener listener;
};

bool near( float actual, float expected ) {
	return std::abs( actual - expected ) < .002f;
}

} // namespace

int main( int argc, char** argv ) {
	if ( argc != 2 ) {
		std::fputs( "Run through the isolated SystemAudio integration harness\n", stderr );
		return 2;
	}
	const std::string_view mode( argv[1] );
	if ( mode != "--isolated" && mode != "--unavailable" && mode != "--disconnected" )
		return 2;
	// Every supported mode uses an explicit disposable socket.
	const char* server = std::getenv( "PULSE_SERVER" );
	if ( !server || !std::string_view( server ).starts_with( "unix:" ) ||
		 !std::getenv( "EEMIX_TEST_PRIVATE" ) )
		return 2;
	Test test( mode == "--isolated" );
	auto& audio = test.audio;
	audio.start();
	if ( mode != "--isolated" ) {
		auto expected =
			mode == "--unavailable" ? Connection::Unavailable : Connection::Disconnected;
		test.until( [&] { return audio.getSnapshot()->connection == expected; },
					"Expected failure state" );
		test.require( !audio.getSnapshot()->diagnostic.empty(), "Missing diagnostic" );
		audio.stop();
		return 0;
	}

	test.until( [&] { return audio.getSnapshot()->connection == Connection::Ready; },
				"Server never became ready" );
	const auto first = test.endpoint( "eemix_first" );
	const auto second = test.endpoint( "eemix_second" );
	const auto mic = test.endpoint( "eemix_first.monitor" );
	const auto secondMic = test.endpoint( "eemix_second.monitor" );
	test.require( first && second && mic && secondMic, "Missing null devices" );
	test.until( [&] { return test.stream( "eemix playback" ) && test.stream( "eemix recording" ); },
				"Playback and recording clients were not discovered" );
	// A stream may still be creating when the view that requested it closes.
	for ( int i = 0; i < 100; ++i ) {
		auto shortLived = audio.monitorPeak( first );
		test.require( bool( shortLived ), "A short-lived meter could not be subscribed" );
	}
	test.phase( "retired" );
	test.advance( "controls" );
	const auto play = test.stream( "eemix playback" );
	const auto record = test.stream( "eemix recording" );

	test.accepted( audio.setVolume( first, 0.f ) );
	test.accepted( audio.setVolume( first, .3f ) );
	test.until(
		[&] {
			const auto& volume = audio.getSnapshot()->endpoint( first )->control.volume;
			return near( volume.channels[0].level, .3f ) && near( volume.channels[1].level, .3f );
		},
		"Scaling up from zero did not initialize both channels" );
	// Submit both edits before any dispatch. The master write must retain the
	// channel balance from the preceding edit even when its observation arrives later.
	const auto channels = audio.setChannelVolumes( first, std::array{ .8f, .4f } );
	const auto gain = audio.setVolume( first, .6f );
	test.accepted( channels );
	test.accepted( gain );
	test.until(
		[&] {
			const auto& volume = audio.getSnapshot()->endpoint( first )->control.volume;
			return near( volume.level, .6f ) && near( volume.channels[1].level, .3f );
		},
		"Master scaling lost balance" );
	test.phase( "scaled" );
	test.advance( "balance" );
	test.accepted( audio.setBalance( first, .5f ) );
	test.until(
		[&] {
			const auto& volume = audio.getSnapshot()->endpoint( first )->control.volume;
			return volume.balance && near( *volume.balance, .5f );
		},
		"Balance was not updated" );
	test.accepted( audio.setMuted( first, true ) );
	test.accepted( audio.setMuted( mic, true ) );
	test.accepted( audio.setVolume( mic, .5f ) );
	test.until(
		[&] {
			const auto state = audio.getSnapshot();
			return state->endpoint( first )->control.muted == true &&
				   state->endpoint( mic )->control.muted == true &&
				   near( state->endpoint( mic )->control.volume.level, .5f );
		},
		"Output and input mute/volume did not propagate" );
	test.accepted( audio.setMuted( first, false ) );
	test.accepted( audio.setMuted( mic, false ) );
	test.accepted( audio.setDefaultEndpoint( second ) );
	test.accepted( audio.setDefaultEndpoint( secondMic ) );
	test.until(
		[&] {
			const auto state = audio.getSnapshot();
			return state->defaultPlayback == second && state->defaultCapture == secondMic;
		},
		"Defaults did not propagate" );
	test.accepted( audio.moveStream( play, first ) );
	test.accepted( audio.moveStream( record, secondMic ) );
	test.until(
		[&] {
			const auto state = audio.getSnapshot();
			return state->stream( play )->endpoint == first &&
				   state->stream( record )->endpoint == secondMic;
		},
		"Stream routing was not observed" );
	test.accepted( audio.setVolume( play, .7f ) );
	test.accepted( audio.setMuted( play, true ) );
	test.accepted( audio.setMuted( play, false ) );
	const auto recordingControl = audio.getSnapshot()->stream( record )->control;
	if ( recordingControl.volume.access == Access::Writable )
		test.accepted( audio.setVolume( record, .7f ) );
	if ( recordingControl.muteAccess == Access::Writable ) {
		test.accepted( audio.setMuted( record, true ) );
		test.accepted( audio.setMuted( record, false ) );
	}
	{
		auto outputMeter = audio.monitorPeak( first );
		auto sourceMeter = audio.monitorPeak( mic );
		auto streamMeter = audio.monitorPeak( play );
		test.require( outputMeter && sourceMeter && streamMeter,
					  "Expected peak meters are unavailable" );
		test.until(
			[&] {
				return test.peaks[first] > .0005f && test.peaks[mic] > .0005f &&
					   test.peaks[play] > .0005f;
			},
			"Expected nonzero signal peaks" );
		test.require( audio.getSnapshot()->streams.size() == 2,
					  "Own peak streams appeared in the mixer" );
		test.phase( "metering" );
		test.advance( "release" );
		test.accepted( audio.moveStream( play, second ) );
		test.peaks[play] = 0;
		test.until(
			[&] {
				return audio.getSnapshot()->stream( play )->endpoint == second &&
					   test.peaks[play] > .0005f;
			},
			"Stream meter did not follow routing" );
	}

	test.phase( "released" );
	test.until( [&] { return audio.getSnapshot()->endpoint( first )->control.muted == true; },
				"External mute did not propagate" );
	test.until(
		[&] { return !test.stream( "eemix playback" ) && !test.stream( "eemix recording" ); },
		"Departed streams were not removed" );
	test.phase( "external" );
	const auto generation = audio.getSnapshot()->generation;
	test.until( [&] { return audio.getSnapshot()->connection == Connection::RetryScheduled; },
				"Server loss was not observed" );
	test.phase( "disconnected" );
	test.until(
		[&] {
			return audio.getSnapshot()->connection == Connection::Ready &&
				   audio.getSnapshot()->generation > generation;
		},
		"Reconnect did not finish" );
	test.require( test.endpoint( "eemix_first" ) && test.endpoint( "eemix_first" ) != first,
				  "Endpoint identity survived a disconnect" );
	const auto stale = audio.setMuted( first, true );
	test.until( [&] { return test.results.contains( stale ); }, "Stale command did not finish" );
	test.require( test.results[stale].status == Status::StaleObject, "Stale command was accepted" );
	audio.stop();
	audio.dispatchPending();
	test.require( audio.getSnapshot()->connection == Connection::Stopped, "Manager did not stop" );
	test.phase( "reconnected" );
}
