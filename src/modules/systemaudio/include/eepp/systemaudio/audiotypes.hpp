#ifndef EE_SYSTEMAUDIO_AUDIOTYPES_HPP
#define EE_SYSTEMAUDIO_AUDIOTYPES_HPP

#include <eepp/system/monotonicclock.hpp>
#include <optional>
#include <string>
#include <vector>

namespace EE::SystemAudio {

namespace Private {
struct AudioObjectIdHash;
class Identity;
} // namespace Private

/** A process-local command handle. Names and application IDs are the persistence hints. */
class AudioObjectId {
  public:
	bool operator==( const AudioObjectId& ) const = default;
	auto operator<=>( const AudioObjectId& ) const = default;
	explicit operator bool() const { return mValue != 0; }

  private:
	friend struct Private::AudioObjectIdHash;
	friend class Private::Identity;
	Uint64 mValue{};
};

enum class Direction : Uint8 { Playback, Capture };
enum class Availability : Uint8 { Unknown, Available, Unavailable };
enum class Activity : Uint8 { Unknown, Idle, Running, Suspended };
enum class Connection : Uint8 {
	Stopped,
	Loading,
	Connecting,
	Synchronizing,
	Ready,
	Disconnected,
	RetryScheduled,
	Unavailable
};
enum class Access : Uint8 { Unavailable, ReadOnly, Writable };

enum class Status : Uint8 {
	Accepted,
	Unsupported,
	InvalidArgument,
	StaleObject,
	Disconnected,
	PermissionDenied,
	Timeout,
	Superseded,
	Cancelled,
	BackendFailure,
	Busy
};

struct AudioChoice {
	std::string key;
	std::string description;
	unsigned priority{};
	Availability availability{ Availability::Unknown };
};

struct AudioMetadata {
	std::string applicationName;
	std::string applicationId;
	std::string icon;
	std::string processId;
	std::string processBinary;
	std::string mediaName;
	std::string mediaRole;
};

struct AudioChannel {
	std::string position;
	float level{};
};

/** Levels use the backend's normalized control scale. 1 is nominal gain. The displayed
 * level is the maximum channel level. Levels do not describe signal amplitude. */
struct AudioVolume {
	std::vector<AudioChannel> channels;
	std::optional<float> balance;
	float level{};
	float maximum{ 1.f };
	Access access{ Access::Unavailable };
};

struct AudioControl {
	AudioVolume volume;
	std::optional<bool> muted;
	Access muteAccess{ Access::Unavailable };
	bool canMonitorPeak{};
};

struct AudioCard {
	AudioObjectId id;
	std::string name;
	std::string description;
	std::string icon;
	std::string activeProfile;
	std::vector<AudioChoice> profiles;
};

struct AudioEndpoint {
	AudioObjectId id;
	AudioObjectId card;
	std::string name;
	std::string description;
	std::string icon;
	std::string activePort;
	std::vector<AudioChoice> ports;
	AudioControl control;
	Direction direction{};
	Activity activity{};
	bool monitor{};
	bool canSelectDefault{};
};

struct AudioStream {
	AudioObjectId id;
	AudioObjectId endpoint;
	std::string name;
	AudioMetadata metadata;
	AudioControl control;
	Direction direction{};
	Activity activity{};
	bool canMove{};
};

struct AudioSnapshot {
	std::vector<AudioCard> cards;
	std::vector<AudioEndpoint> endpoints;
	std::vector<AudioStream> streams;
	std::string serverName;
	std::string serverVersion;
	std::string diagnostic;
	AudioObjectId defaultPlayback;
	AudioObjectId defaultCapture;
	Uint64 generation{};
	Uint64 revision{};
	Connection connection{ Connection::Stopped };

	const AudioEndpoint* endpoint( AudioObjectId id ) const;
	const AudioStream* stream( AudioObjectId id ) const;
	const AudioCard* card( AudioObjectId id ) const;
};

using RequestId = Uint64;

/** Acknowledgement of a command. Snapshot events report observed server state independently. */
struct CommandResult {
	RequestId request{};
	AudioObjectId target;
	std::string diagnostic;
	std::optional<int> nativeError;
	Status status{};
};

enum class MeterState : Uint8 { Inactive, Active, Unavailable, Disconnected };

struct AudioMeterSample {
	AudioObjectId target;
	System::MonotonicClock::TimePoint time;
	float peak{};
	MeterState state{ MeterState::Inactive };
};

} // namespace EE::SystemAudio

#endif
