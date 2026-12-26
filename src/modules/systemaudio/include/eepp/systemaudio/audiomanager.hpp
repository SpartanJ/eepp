#ifndef EE_SYSTEMAUDIO_AUDIOMANAGER_HPP
#define EE_SYSTEMAUDIO_AUDIOMANAGER_HPP

#include <eepp/systemaudio/audiotypes.hpp>
#include <functional>
#include <memory>
#include <span>
#include <string_view>

namespace EE::SystemAudio {

namespace Private {
class Backend;
class ManagerTestAccess;
} // namespace Private

struct AudioManagerOptions {
	/** Optional thread-safe wakeup. May be called from the backend thread, including under its
	 * native lock. Signal the owner to dispatch, without calling into this manager or waiting. */
	std::function<void()> wakeup;
	System::Time operationTimeout{ System::Seconds( 5 ) };
	bool autoReconnect{ true };
};

/** Construct, use and destroy the manager and its tokens on one owner thread. Construction is
 * inert. Call dispatchPending on wakeup and when nextDeadline expires. Empty deadline means
 * the owner can sleep indefinitely until woken. Calls never wait for audio server replies.
 *
 * Observers run in dispatchPending, outside native and mailbox locks. They may issue commands,
 * add/remove listeners and stop/reconnect. Keep the manager alive until dispatchPending returns.
 * Command methods return zero if the unconsumed result queue is saturated. No command is
 * submitted in that case. Every nonzero request ID receives a completion while dispatch runs.
 * A subscription observes future dispatches. Read getSnapshot() immediately after subscribing
 * for its initial value. Published snapshots can be retained and read from other threads. */
class AudioManager {
  public:
	using Snapshot = std::shared_ptr<const AudioSnapshot>;

	struct Observer {
		std::function<void( const Snapshot& )> snapshot;
		std::function<void( const CommandResult& )> command;
		std::function<void( const AudioMeterSample& )> meter;
	};

	class Listener {
	  public:
		Listener() = default;
		~Listener();
		Listener( Listener&& ) noexcept;
		Listener& operator=( Listener&& ) noexcept;

	  private:
		friend class AudioManager;
		struct Slot;
		explicit Listener( std::shared_ptr<Slot> slot );
		std::shared_ptr<Slot> mSlot;
	};

	class MeterSubscription {
	  public:
		MeterSubscription() = default;
		~MeterSubscription();
		MeterSubscription( MeterSubscription&& ) noexcept;
		MeterSubscription& operator=( MeterSubscription&& ) noexcept;
		explicit operator bool() const { return bool( mTarget ); }

	  private:
		friend class AudioManager;
		struct Owner;
		MeterSubscription( std::weak_ptr<Owner> owner, AudioObjectId target );
		void release();
		std::weak_ptr<Owner> mOwner;
		AudioObjectId mTarget;
	};

	explicit AudioManager( AudioManagerOptions options = {} );
	~AudioManager();

	/** Reports whether this build includes a native backend, without loading it or connecting. */
	static bool hasNativeBackend();

	void start();
	void stop();
	void reconnect();
	Snapshot getSnapshot() const;
	Listener subscribe( Observer observer );

	/** A deferred volume replaces an unsent deferred value for this target. An immediate
	 * request also supersedes any queued deferred volume and flushes the final value. */
	enum class VolumeUpdate : Uint8 { Immediate, Deferred };
	/** CurrentDefault guards a shortcut against a change to the default for its direction. */
	enum class Target : Uint8 { Explicit, CurrentDefault };
	RequestId setVolume( AudioObjectId, float, VolumeUpdate = VolumeUpdate::Immediate,
						 Target = Target::Explicit );
	RequestId setChannelVolumes( AudioObjectId, std::span<const float> );
	RequestId setBalance( AudioObjectId, float );
	RequestId setMuted( AudioObjectId, bool, Target = Target::Explicit );
	RequestId setDefaultEndpoint( AudioObjectId );
	RequestId moveStream( AudioObjectId stream, AudioObjectId endpoint );
	RequestId setActivePort( AudioObjectId, std::string_view key );
	RequestId setCardProfile( AudioObjectId, std::string_view key );

	MeterSubscription monitorPeak( AudioObjectId );
	void dispatchPending();
	std::optional<System::MonotonicClock::TimePoint> nextDeadline() const;

  private:
	friend class Private::ManagerTestAccess;
	using Now = System::MonotonicClock::TimePoint ( * )();
	AudioManager( AudioManagerOptions, std::unique_ptr<Private::Backend>, Now );
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};

} // namespace EE::SystemAudio

#endif
