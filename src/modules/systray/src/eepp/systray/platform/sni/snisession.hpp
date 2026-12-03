#ifndef EE_SYSTRAY_PLATFORM_SNI_SNISESSION_HPP
#define EE_SYSTRAY_PLATFORM_SNI_SNISESSION_HPP

#include "../../traybackend.hpp"
#include "dbusmenu.hpp"
#include <chrono>
#include <condition_variable>
#include <eepp/system/dbus/dbus.hpp>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace EE::System::SystemTray::Private {

/** A StatusNotifierItem with a com.canonical.dbusmenu menu, registered with the
 * org.kde.StatusNotifierWatcher that panels (KDE Plasma, the GNOME AppIndicator extension,
 * Waybar, snixembed, ...) implement.
 *
 * Each session owns a private session-bus connection serviced by its own worker thread, and
 * registers it by its unique bus name. Watchers drop an item when its connection closes, so
 * closing the connection is the one withdrawal every watcher implements; the protocol has no
 * unregister method. The watcher is observed through NameOwnerChanged, so an icon registers
 * whenever a watcher starts, without polling. Without a session bus, or after losing it, the
 * session connects again with a growing delay. The item registers only while a host exists, after
 * claiming the presentation (IconLink::claim()).
 */
class SniClient final : public std::enable_shared_from_this<SniClient> {
  public:
	SniClient( std::shared_ptr<IconLink> link, Uint64 epoch,
			   std::shared_ptr<const IconSnapshot> snapshot );

	/** The worker thread's body. */
	void run();

	void update( std::shared_ptr<const IconSnapshot> snapshot );

	/** Asks run() to withdraw the item and return. */
	void stop();

	/** Waits up to timeout for run() to return. */
	bool waitFinished( std::chrono::milliseconds timeout );

  private:
	using Writer = System::Dbus::DbusWriter;
	using Message = System::Dbus::DbusMessage;

	/** Connects and registers. Returns false without a usable connection. */
	bool start();

	/** Serves the connection until it fails, the session withdraws for another one, or stops. */
	void serve();

	/** Waits until the session stops, another session releases the presentation, or the delay
	 * passes when there is one. Returns false when stopping. */
	bool pause( std::optional<std::chrono::milliseconds> delay );

	bool stopping();

	void takePending();

	/** Asks the watcher whether a host is registered. */
	void queryHost();

	/** Registers while a host exists, after claiming the presentation, and withdraws a
	 * registration whose host went away. */
	void reconcile();

	/** Releases the presentation, once no registration can remain. */
	void unclaim();

	/** Wakes this worker when another session releases the presentation. */
	std::function<void()> retry();

	void apply( std::shared_ptr<const IconSnapshot> snapshot );

	void handle( Message message );

	void handleItemCall( const Message& call );

	void handleReply( const Message& reply );

	void watcherChanged( std::string owner );

	void report();

	void report( TrayState state, TrayDiagnostic diagnostic );

	Uint32 watcherCall( const char* interface, const char* member, auto append );

	void emit( const char* member );

	bool writeProperty( Writer& writer, std::string_view name );

	bool writePixmaps( Writer& writer );

	void interaction( TrayEventType type, const Message& call );

	std::shared_ptr<IconLink> mLink;
	std::mutex mMutex;
	/** Latest snapshot from the main thread, not yet applied by the worker. */
	std::shared_ptr<const IconSnapshot> mPending;
	std::condition_variable mChanged;
	bool mStop{ false };
	bool mFinished{ false };
	/** Another session released the presentation this one withdrew for. */
	bool mRetry{ false };

	// Worker state.
	System::Dbus::DbusConnection mBus;
	DbusMenu mMenu;
	std::shared_ptr<const IconSnapshot> mIcon;
	/** ARGB32 pixmaps of mIcon's images, converted once per image set. */
	std::vector<std::vector<Uint8>> mPixmaps;
	const void* mPixmapSource{ nullptr };
	std::string mWatcher;
	std::string mActivationToken;
	TrayDiagnostic mReportedDiagnostic;
	Uint64 mEpoch;
	Uint32 mOwnerCall{ 0 };
	Uint32 mRegisterCall{ 0 };
	Uint32 mHostCall{ 0 };
	TrayState mReported{ TrayState::Hidden };
	bool mRegistered{ false };
	bool mHostRegistered{ false };
	/** Withdrawn while another session presents the icon. */
	bool mYielded{ false };
	/** Reconnect at once: the registration must go, the connection with it. */
	bool mRestart{ false };
	/** Reconnect after a delay: a failed registration may have been accepted all the same. */
	bool mWithdraw{ false };
	/** Holds the presentation (IconLink::claim()) for a registration sent. */
	bool mClaimed{ false };
};

/** The session handle: its worker is shared with the thread, which can outlive the session while
 * stuck connecting to a stalled bus. */
class SniSession final : public TrayBackendSession {
  public:
	SniSession( std::shared_ptr<IconLink> link, Uint64 epoch,
				std::shared_ptr<const IconSnapshot> snapshot );

	~SniSession() override;

	void update( std::shared_ptr<const IconSnapshot> snapshot ) override;

  private:
	std::shared_ptr<IconLink> mLink;
	Uint64 mEpoch;
	std::shared_ptr<SniClient> mClient;
	std::thread mThread;
};

} // namespace EE::System::SystemTray::Private

#endif
