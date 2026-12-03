#ifndef EE_SYSTRAY_ICONLINK_HPP
#define EE_SYSTRAY_ICONLINK_HPP

#include <eepp/core/executor.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/systray/traytypes.hpp>
#include <functional>
#include <memory>
#include <mutex>
#include <variant>
#include <vector>

namespace EE::System::SystemTray {

class TrayIcon;

} // namespace EE::System::SystemTray

namespace EE::System::SystemTray::Private {

/** Carries backend results for one TrayIcon to its executor's thread.
 *
 * Backends report from any thread, including native callbacks, and never call application code:
 * reports are queued and delivered on the executor, where TrayIcon discards those of a withdrawn
 * session by epoch. Sessions keep the link alive; the icon detaches it on destruction, after which
 * reports are dropped and the executor is no longer used.
 */
class IconLink final : public std::enable_shared_from_this<IconLink> {
  public:
	/** Interactions kept while the main thread is busy; later ones are dropped. */
	static constexpr size_t MaxQueuedInteractions = 64;

	IconLink( Executor& executor, TrayIcon& owner );

	void status( Uint64 epoch, TrayBackend backend, TrayState state, TrayCapabilities capabilities,
				 TrayDiagnostic diagnostic = {} );

	void event( Uint64 epoch, TrayEvent event );

	/** A menu selection, with the activation token the host provided for it, if any. */
	void menuAction( Uint64 epoch, TrayMenuItemId id, std::string activationToken = {} );

	/** The pointer entered (with its screen position) or left the icon, for backends whose tray
	 * draws no tooltip. */
	void hover( Uint64 epoch, bool entered, Math::Vector2i position = {} );

	/** Any thread: claims the presentation for a session about to report Registered.
	 *
	 * While a standby backend watches for a host, both of an icon's sessions can find one. The
	 * first claim wins at once, on the backend threads, so the icon is not presented twice while
	 * the main thread is busy. A refused session withdraws and stays silent: the main thread
	 * replaces it when it handles the winner's Registered report. If the winner releases the
	 * claim first, retry runs, on the releasing thread and under the link's lock: it must only
	 * wake the session. */
	bool claim( Uint64 epoch, std::function<void()> retry );

	/** Any thread: the session no longer presents the icon, such as after losing its host.
	 * A session also calls it when destroyed, once its thread stopped: no retry of its own runs
	 * after it returns. */
	void release( Uint64 epoch );

	/** Main thread: publish the icon's state on the next executor turn. */
	void schedulePublish();

	/** Main thread: stops all deliveries. */
	void detach();

	/** Main thread: false once the icon began destruction. */
	bool isAttached() const { return mOwner != nullptr; }

  private:
	struct Status {
		TrayDiagnostic diagnostic;
		Uint64 epoch;
		TrayCapabilities capabilities;
		TrayBackend backend;
		TrayState state;
	};

	struct Interaction {
		enum class Kind : Uint8 { Event, MenuAction, HoverEnter, HoverLeave };

		TrayEvent event;
		Uint64 epoch;
		TrayMenuItemId item;
		Kind kind;
	};

	void schedule();

	void drain();

	std::mutex mMutex;
	Executor& mExecutor;
	/** Written only on the main thread, read there without the lock. */
	TrayIcon* mOwner;
	/** The latest status of each session reporting since the last drain. */
	SmallVector<Status, 2> mStatuses;
	std::vector<Interaction> mInteractions;
	struct Waiter {
		Uint64 epoch;
		std::function<void()> retry;
	};

	bool check( Uint64 epoch, std::function<void()>& retry );

	/** Epoch of the session presenting the icon, or 0. */
	Uint64 mClaim{ 0 };
	/** Sessions refused while another one presents the icon. */
	SmallVector<Waiter, 1> mWaiters;
	bool mPublish{ false };
	bool mScheduled{ false };
};

} // namespace EE::System::SystemTray::Private

#endif
