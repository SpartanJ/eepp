#ifndef EE_SYSTRAY_TRAYLOOP_HPP
#define EE_SYSTRAY_TRAYLOOP_HPP

#include <eepp/core/executor.hpp>
#include <eepp/systray/traytypes.hpp>
#include <functional>
#include <memory>

namespace EE::System::SystemTray {

/** A main loop for applications without an eepp window, such as background utilities that live
 * in the tray.
 *
 * It is the Executor to give TrayIcon: work submitted from any thread runs on the thread calling
 * run(), in submission order, and the loop sleeps while idle. On macOS it also runs the
 * NSApplication event loop that status items need, so run() must be called on the main thread.
 * Applications with an eepp window use Scene::MainThreadExecutor instead.
 *
 *     TrayLoop loop;
 *     auto icon = TrayIcon::create( loop, { "org.example.Agent" } );
 *     icon->getMenu().addItem( "Quit", [&] { loop.quit(); } );
 *     icon->show();
 *     loop.run();
 */
class EE_SYSTRAY_API TrayLoop final : public Executor {
  public:
	TrayLoop();

	/** Drops work that has not run. */
	~TrayLoop() override;

	TrayLoop( const TrayLoop& ) = delete;

	TrayLoop& operator=( const TrayLoop& ) = delete;

	void execute( Function function ) override;

	/** Runs submitted work and native events until quit(). */
	void run();

	/** Makes run() return after the work running now, or makes the next run() return at once
	 * when none is running, such as when a callback quits before the loop starts. Thread-safe. */
	void quit();

	/** Hosts another event loop in this one, such as the UIApplication that UITrayPresenter
	 * creates when it first needs to draw. While set, run() calls frame() between batches of
	 * submitted work instead of sleeping: frame() waits for its own events, and wake() must
	 * interrupt that wait from any thread. Empty arguments remove it. Main thread only. */
	void setFramePump( std::function<void()> frame, void ( *wake )() );

  private:
	struct State;
	std::shared_ptr<State> mState;
};

} // namespace EE::System::SystemTray

#endif
