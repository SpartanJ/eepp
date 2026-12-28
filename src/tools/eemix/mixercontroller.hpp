#ifndef EEMIX_MIXERCONTROLLER_HPP
#define EEMIX_MIXERCONTROLLER_HPP

#include <eepp/systemaudio/audiomanager.hpp>
#include <map>

namespace EEMix {

using namespace EE;
namespace Audio = EE::SystemAudio;

class MixerController {
  public:
	using Tick = System::MonotonicClock::TimePoint;

	explicit MixerController( Audio::AudioManager& audio );
	Audio::AudioManager& audio() { return mAudio; }
	const Audio::AudioSnapshot& state() const { return *mSnapshot; }

	float volumeLimit( const Audio::AudioVolume& ) const;
	float volume( Audio::AudioObjectId, const Audio::AudioControl& ) const;
	bool muted( Audio::AudioObjectId, const Audio::AudioControl& ) const;
	bool pending( Audio::AudioObjectId ) const;
	void setVolume( Audio::AudioObjectId, float, bool dragging );
	void toggleMute( Audio::AudioObjectId, bool shortcut = false );
	void adjustDefault( int steps );
	void muteDefault( Audio::Direction direction );

	void observe( const Audio::AudioManager::Snapshot& );
	// Returns true when a committed volume change was accepted and can play a cue.
	bool complete( const Audio::CommandResult& );
	std::optional<Tick> nextDeadline() const;
	bool expire( Tick now );
	void clearFeedback() { mError.clear(); }
	const std::string& error() const { return mError; }

	struct Osd {
		Audio::AudioObjectId target;
		Audio::RequestId request{};
		bool accepted{};
	};
	const Osd& osd() const { return mOsd; }
	bool boost{};
	bool unmuteOnRaise{};
	float step{ .05f };

  private:
	template <typename Value> struct Pending {
		Audio::RequestId request{};
		Tick deadline;
		Value value{};
		bool accepted{};
		bool playFeedback{};
	};
	struct Intent {
		Pending<float> volume;
		Pending<bool> mute;
	};

	Audio::AudioManager& mAudio;
	Audio::AudioManager::Snapshot mSnapshot;
	std::map<Audio::AudioObjectId, Intent> mIntents;
	std::string mError;
	Osd mOsd;

	const Audio::AudioControl* control( Audio::AudioObjectId id ) const;
	void submitVolume( Audio::AudioObjectId, float, bool deferred, bool shortcut );
	void reconcile();
};

} // namespace EEMix

#endif
