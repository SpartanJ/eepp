#ifndef EE_SYSTRAY_TRAYBACKEND_HPP
#define EE_SYSTRAY_TRAYBACKEND_HPP

#include "iconlink.hpp"
#include "traysnapshot.hpp"
#include <condition_variable>
#include <eepp/core/small_vector.hpp>
#include <functional>
#include <memory>
#include <mutex>

namespace EE::System::SystemTray::Private {

/** One registration of one icon with a native backend, from show() to hide().
 *
 * The session reports its progress and interactions through the IconLink, tagged with the epoch
 * it was created with. It must not call TrayIcon or application code. Native resources may live
 * on a backend thread or, for main-thread toolkits, on the thread creating the session.
 */
class TrayBackendSession {
  public:
	/** Withdraws the icon and releases its native resources. Runs on the main thread and must
	 * not wait indefinitely for a desktop service. */
	virtual ~TrayBackendSession() = default;

	/** Publishes the latest presentation. Must not block. */
	virtual void update( std::shared_ptr<const IconSnapshot> snapshot ) = 0;
};

/** Admits one worker of a backend at a time into a blocking connection attempt.
 *
 * Connecting to the X server or the session bus can block without a way to cancel it. A session
 * that ends meanwhile leaves its worker behind instead of waiting for it; the gate keeps further
 * workers of that backend waiting here, where stopping them works, so repeated show() and hide()
 * calls cannot pile up stuck threads. */
class ConnectGate {
  public:
	/** Waits for the gate. Returns false, without entering, once cancelled() is true; a stopping
	 * worker calls wake() after the state cancelled() reads changes. */
	bool enter( const std::function<bool()>& cancelled );

	void leave();

	void wake();

  private:
	std::mutex mMutex;
	std::condition_variable mChanged;
	bool mBusy{ false };
};

/** Chooses and creates backend sessions. */
class TrayBackends {
  public:
	using Candidates = SmallVector<TrayBackend, 2>;

	using Factory = std::function<std::unique_ptr<TrayBackendSession>(
		TrayBackend, std::shared_ptr<IconLink>, Uint64, std::shared_ptr<const IconSnapshot> )>;

	/** Backends of this build to try for a preference, in order of preference. */
	static Candidates candidates( TrayBackendPreference preference );

	/** Starts a session that reports with epoch. Returns null for a backend this build lacks. */
	static std::unique_ptr<TrayBackendSession>
	create( TrayBackend backend, std::shared_ptr<IconLink> link, Uint64 epoch,
			std::shared_ptr<const IconSnapshot> snapshot );

	/** Whether a session of backend keeps trying after it reports an error or a missing
	 * runtime. */
	static bool recovers( TrayBackend backend );

	/** Replaces the native backends, for tests. An empty factory restores them. */
	static void setFactory( Factory factory );

  private:
	static Factory sFactory;
};

} // namespace EE::System::SystemTray::Private

#endif
