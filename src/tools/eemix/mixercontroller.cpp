#include "mixercontroller.hpp"

#include <algorithm>
#include <cmath>

namespace EEMix {

using namespace Audio;
using namespace EE::System;

MixerController::MixerController( AudioManager& audio ) :
	mAudio( audio ), mSnapshot( audio.getSnapshot() ) {}

const AudioControl* MixerController::control( AudioObjectId id ) const {
	if ( const auto* endpoint = mSnapshot->endpoint( id ) )
		return &endpoint->control;
	if ( const auto* stream = mSnapshot->stream( id ) )
		return &stream->control;
	return nullptr;
}

float MixerController::volumeLimit( const AudioVolume& volume ) const {
	return std::min( volume.maximum, boost ? 1.5f : 1.f );
}

float MixerController::volume( AudioObjectId id, const AudioControl& control ) const {
	if ( auto it = mIntents.find( id ); it != mIntents.end() && it->second.volume.request )
		return it->second.volume.value;
	return control.volume.level;
}

bool MixerController::muted( AudioObjectId id, const AudioControl& control ) const {
	if ( auto it = mIntents.find( id ); it != mIntents.end() && it->second.mute.request )
		return it->second.mute.value;
	return control.muted.value_or( false );
}

bool MixerController::pending( AudioObjectId id ) const {
	return mIntents.contains( id );
}

void MixerController::submitVolume( AudioObjectId id, float value, bool deferred, bool shortcut ) {
	const auto request = mAudio.setVolume(
		id, value,
		deferred ? AudioManager::VolumeUpdate::Deferred : AudioManager::VolumeUpdate::Immediate,
		shortcut ? AudioManager::Target::CurrentDefault : AudioManager::Target::Explicit );
	if ( !request ) {
		mError = "Audio changes are busy";
		return;
	}
	auto& intent = mIntents[id];
	intent.volume = { request, MonotonicClock::now() + Seconds( 6 ), value };
	intent.volume.playFeedback = !deferred || shortcut;
	if ( shortcut )
		mOsd = { id, request };
}

void MixerController::setVolume( AudioObjectId id, float level, bool dragging ) {
	const auto* value = control( id );
	if ( !value )
		return;
	const float limit = volumeLimit( value->volume );
	if ( level > limit && level > volume( id, *value ) )
		return;
	submitVolume( id, level, dragging, false );
}

void MixerController::toggleMute( AudioObjectId id, bool shortcut ) {
	const auto* value = control( id );
	if ( !value || value->muteAccess != Access::Writable ) {
		mError = "Mute is unavailable for this device";
		return;
	}
	const bool desired = !muted( id, *value );
	const auto request = mAudio.setMuted( id, desired,
										  shortcut ? AudioManager::Target::CurrentDefault
												   : AudioManager::Target::Explicit );
	if ( !request ) {
		mError = "Audio changes are busy";
		return;
	}
	mIntents[id].mute = { request, MonotonicClock::now() + Seconds( 6 ), desired };
	if ( shortcut )
		mOsd = { id, request };
}

void MixerController::adjustDefault( int steps ) {
	const auto id = mSnapshot->defaultPlayback;
	const auto* value = control( id );
	if ( !value || value->volume.access != Access::Writable ) {
		mError = "No controllable default output";
		return;
	}
	const auto current = volume( id, *value );
	const auto limit = volumeLimit( value->volume );
	const auto desired = std::clamp( current + std::clamp( steps, -100, 100 ) * step, 0.f,
									 std::max( limit, current ) );
	if ( steps > 0 && unmuteOnRaise && muted( id, *value ) )
		toggleMute( id, true );
	if ( desired != current )
		submitVolume( id, desired, true, true );
}

void MixerController::muteDefault( Direction direction ) {
	const auto id =
		direction == Direction::Playback ? mSnapshot->defaultPlayback : mSnapshot->defaultCapture;
	if ( !id ) {
		mError = direction == Direction::Playback ? "No default output" : "No default input";
		return;
	}
	toggleMute( id, true );
}

void MixerController::observe( const AudioManager::Snapshot& snapshot ) {
	mSnapshot = snapshot;
	reconcile();
}

void MixerController::reconcile() {
	for ( auto it = mIntents.begin(); it != mIntents.end(); ) {
		const auto* value = control( it->first );
		auto& intent = it->second;
		if ( value ) {
			if ( intent.volume.accepted &&
				 std::abs( intent.volume.value - value->volume.level ) < .001f )
				intent.volume = {};
			if ( intent.mute.accepted && intent.mute.value == value->muted )
				intent.mute = {};
		}
		if ( !value || ( !intent.volume.request && !intent.mute.request ) )
			it = mIntents.erase( it );
		else
			++it;
	}
}

bool MixerController::complete( const CommandResult& result ) {
	const bool accepted = result.status == Status::Accepted;
	bool playFeedback = false;
	bool relevant = true;
	if ( auto it = mIntents.find( result.target ); it != mIntents.end() ) {
		auto& intent = it->second;
		if ( intent.volume.request == result.request ) {
			if ( accepted ) {
				playFeedback = intent.volume.playFeedback;
				intent.volume.accepted = true;
				intent.volume.deadline = MonotonicClock::now() + Milliseconds( 650 );
			} else {
				intent.volume = {};
			}
		} else if ( intent.mute.request == result.request ) {
			if ( accepted ) {
				intent.mute.accepted = true;
				intent.mute.deadline = MonotonicClock::now() + Milliseconds( 650 );
			} else {
				intent.mute = {};
			}
		} else if ( result.request < std::max( intent.volume.request, intent.mute.request ) ) {
			relevant = false;
		}
	}
	if ( result.request == mOsd.request ) {
		if ( accepted )
			mOsd.accepted = true;
		else
			mOsd = {};
	}
	if ( relevant && !accepted && result.status != Status::Superseded &&
		 result.status != Status::Cancelled ) {
		if ( !result.diagnostic.empty() ) {
			mError = result.diagnostic;
		} else {
			switch ( result.status ) {
				case Status::Disconnected:
					mError = "Audio server disconnected";
					break;
				case Status::StaleObject:
					mError = "The audio device or stream changed";
					break;
				case Status::Timeout:
					mError = "Audio server did not respond";
					break;
				case Status::Unsupported:
					mError = "This control is unavailable";
					break;
				case Status::InvalidArgument:
					mError = "The value is outside the supported range";
					break;
				default:
					mError = "The audio change could not be applied";
					break;
			}
		}
	} else if ( relevant && accepted ) {
		clearFeedback();
	}
	reconcile();
	return playFeedback;
}

std::optional<MixerController::Tick> MixerController::nextDeadline() const {
	std::optional<Tick> deadline;
	const auto check = [&]( const auto& pending ) {
		if ( pending.request && ( !deadline || pending.deadline < *deadline ) )
			deadline = pending.deadline;
	};
	for ( const auto& [id, intent] : mIntents ) {
		check( intent.volume );
		check( intent.mute );
	}
	return deadline;
}

bool MixerController::expire( Tick now ) {
	bool changed = false;
	const auto clear = [&]( auto& pending ) {
		if ( pending.request && pending.deadline <= now ) {
			pending = {};
			changed = true;
		}
	};
	for ( auto& [id, intent] : mIntents ) {
		clear( intent.volume );
		clear( intent.mute );
	}
	if ( changed )
		reconcile();
	return changed;
}

} // namespace EEMix
