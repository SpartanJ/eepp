#ifndef EEMIX_VOLUMEFEEDBACK_HPP
#define EEMIX_VOLUMEFEEDBACK_HPP

#include <array>
#include <eepp/system/monotonicclock.hpp>
#include <memory>
#include <optional>

namespace EE::System {
class ThreadPool;
}
namespace EE::UI {
class UISceneNode;
}

namespace EEMix {

struct VolumeCue {
	const char* key;
	const char* name;
	unsigned durationMs;
	float startHz{};
	float endHz{};
	float decay{};
	float overtone{};
};

inline constexpr std::array VolumeCues{ VolumeCue{ "pop", "Pop", 60 },
										VolumeCue{ "click", "Click", 44, 1760, 1260, 8, .48f },
										VolumeCue{ "chime", "Chime", 175, 880, 880, 4.2f, .24f } };

class VolumeFeedback {
  public:
	explicit VolumeFeedback( EE::UI::UISceneNode& );
	~VolumeFeedback();

	void play( unsigned cue, bool preview = false );
	void stop();

  private:
	struct Playback;
	EE::UI::UISceneNode& mScene;
	EE::System::ThreadPool& mWorker;
	std::shared_ptr<Playback> mPlayback;
	std::optional<EE::System::MonotonicClock::TimePoint> mLastPlay;
	EE::Uint64 mQueued{};
};

} // namespace EEMix

#endif
