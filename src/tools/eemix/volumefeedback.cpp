#include "volumefeedback.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <eepp/audio/sound.hpp>
#include <eepp/audio/soundbuffer.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>

namespace EEMix {

using namespace EE;
using namespace EE::System;

namespace {
constexpr Uint32 ReleaseTimer = 0x65656d46;
constexpr unsigned SampleRate = 24000;

// Models a recorded mouth pop: opening the lips raises the pitch of the mouth cavity while its
// resonance rings for a few milliseconds. The glide is what makes it a pop instead of a beep.
double mouthPop( double time ) {
	constexpr double startHz = 480, endHz = 1120, glide = .005;
	if ( time <= 0 )
		return 0;
	// Integral of the exponential glide from startHz to endHz, so the phase stays continuous.
	const double cycles =
		endHz * time - ( endHz - startHz ) * glide * ( 1 - std::exp( -time / glide ) );
	const double envelope = std::min( time / .0012, 1.0 ) * std::exp( -std::pow( time / .008, 3 ) );
	return envelope * std::sin( 2 * std::numbers::pi * cycles );
}

void synthesizePop( std::span<Int16> samples ) {
	// Quiet, uneven early reflections stand in for the room. They are too close to hear as echoes.
	struct Reflection {
		double delay;
		double gain;
	};
	constexpr std::array reflections{ Reflection{ .0113, .20 }, Reflection{ .0171, -.15 },
									  Reflection{ .0262, .10 }, Reflection{ .0387, -.05 } };
	for ( size_t i = 0; i < samples.size(); ++i ) {
		const double time = static_cast<double>( i ) / SampleRate;
		double value = mouthPop( time );
		for ( const auto& reflection : reflections )
			value += reflection.gain * mouthPop( time - reflection.delay );
		samples[i] = static_cast<Int16>( 9600 * std::clamp( value, -1.0, 1.0 ) );
	}
}

bool loadCue( Audio::SoundBuffer& buffer, const VolumeCue& cue ) {
	constexpr unsigned maxMs =
		std::ranges::max( VolumeCues, {}, &VolumeCue::durationMs ).durationMs;
	std::array<Int16, SampleRate * maxMs / 1000> samples;
	const unsigned count = SampleRate * cue.durationMs / 1000;
	if ( std::string_view( cue.key ) == "pop" ) {
		synthesizePop( { samples.data(), count } );
		return buffer.loadFromSamples( samples.data(), count, 1, SampleRate );
	}
	for ( unsigned i = 0; i < count; ++i ) {
		const double time = static_cast<double>( i ) / SampleRate;
		const double progress = static_cast<double>( i ) / ( count - 1 );
		// Integrate the frequency sweep so phase stays continuous, then fade both ends.
		const double phase = 2 * std::numbers::pi * time *
							 std::lerp<double>( cue.startHz, cue.endHz, .5 * progress );
		const double envelope = std::min( time / .003, 1.0 ) * std::exp( -cue.decay * progress ) *
								std::min( ( 1 - progress ) * 12, 1.0 );
		const double wave = std::sin( phase ) + cue.overtone * std::sin( 2.73 * phase );
		samples[i] = static_cast<Int16>( 6400 * envelope * wave / ( 1 + cue.overtone ) );
	}
	return buffer.loadFromSamples( samples.data(), count, 1, SampleRate );
}
} // namespace

struct VolumeFeedback::Playback {
	struct Player {
		Audio::SoundBuffer buffer;
		Audio::Sound sound;
		std::optional<unsigned> cue;
	};

	std::optional<Player> player;
	std::atomic<bool> cancelled{};
};

VolumeFeedback::VolumeFeedback( UI::UISceneNode& scene ) :
	mScene( scene ), mWorker( *scene.getThreadPool() ) {}

VolumeFeedback::~VolumeFeedback() {
	stop();
}

void VolumeFeedback::play( unsigned cue, bool preview ) {
	const auto now = MonotonicClock::now();
	if ( !preview && mLastPlay && now - *mLastPlay < Milliseconds( 140 ) )
		return;
	mLastPlay = now;

	if ( !mPlayback )
		mPlayback = std::make_shared<Playback>();
	if ( mQueued )
		mWorker.removeId( mQueued );
	// OpenAL can open the audio device on first use. Keep playback on eemix's scene worker.
	mQueued = mWorker.run( [playback = mPlayback, cue] {
		const auto& sound = VolumeCues[cue];
		if ( playback->cancelled )
			return;
		if ( !playback->player )
			playback->player.emplace();
		auto& player = *playback->player;
		if ( player.cue != cue ) {
			if ( !loadCue( player.buffer, sound ) ) {
				Log::warning( "eemix could not create volume feedback sound: %s", sound.key );
				return;
			}
			if ( !player.sound.getBuffer() )
				player.sound.setBuffer( player.buffer );
			player.cue = cue;
		}
		if ( !playback->cancelled )
			player.sound.play();
	} );
	mScene.removeActionsByTag( ReleaseTimer );
	mScene.setTimeout( [this] { stop(); }, Seconds( 2 ), ReleaseTimer );
}

void VolumeFeedback::stop() {
	mScene.removeActionsByTag( ReleaseTimer );
	if ( mQueued )
		mWorker.removeId( std::exchange( mQueued, 0 ) );
	if ( mPlayback ) {
		mPlayback->cancelled = true;
		mWorker.execute( [playback = std::move( mPlayback )] { playback->player.reset(); } );
	}
}

} // namespace EEMix
