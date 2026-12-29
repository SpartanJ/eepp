#ifndef EE_WINDOW_IDLEWAITER_HPP
#define EE_WINDOW_IDLEWAITER_HPP

#include <eepp/config.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/time.hpp>
#include <eepp/system/updateschedule.hpp>
#include <optional>

using namespace EE::System;

namespace EE { namespace Window {

class Window;

/** Decides how long an application main loop waits for events between frames, and waits.
 *
 * Sleep mode is on by default (Settings::enabled); without it the loop always polls as
 * described below for the active state.
 *
 * While the application is active the loop polls at a bounded rate: at most focusedWait (or the
 * window frame-rate limit after a presented frame) when an application window has focus, at most
 * unfocusedWait otherwise. A window with a zero frame-rate limit proceeds immediately after
 * presenting while active. After idleGrace without activity it enters sleep mode: it waits only
 * for input, an Input::tryWakeUpEventLoop() wake-up and the next deadline the loop reports
 * (SceneManager::getNextUpdateTime()), at most Settings::maxSleep. Any activity leaves sleep
 * mode.
 *
 * Activity is an input event in any window (Input::getElapsedSinceLastEvent()), a held mouse
 * button (see Settings::heldButtonKeepsActive) and markActive(). Loops
 * call markActive() when they present a frame in a visible window. Work posted from other threads
 * (Node::runOnMainThread(), Input::tryWakeUpEventLoop()) and timers firing are not activity: they
 * wake the loop on their own.
 *
 * Like Qt's and GTK's event loops, a sleeping loop runs code only for input, a wake-up or a
 * deadline it knows about. Code that polls on frames (a scheduled update reading a socket or a
 * flag another thread sets) runs only every maxSleep while the loop sleeps. Wake the loop when
 * there is something to do instead: Node::runOnMainThread() or Input::tryWakeUpEventLoop() from
 * the producing thread, or a timer (Node::setTimeout()) for work due later.
 *
 * Finding such code: a sleep that ends only because maxSleep expired had nothing to wake it, so a
 * scheduled update that changes a visible scene in the next frame is polling. The loop logs a
 * warning naming its class, once per class. Invalidating a node of a live scene from another
 * thread logs a warning too.
 *
 * Environment, read once at start-up: EEPP_IDLE_SLEEP=0 disables sleep mode in every loop and
 * EEPP_IDLE_SLEEP=1 enables it, overriding Settings::enabled; EEPP_IDLE_SLEEP=strict enables it
 * with at most 1 s of grace and no cap, so code that polls without waking the loop stops updating
 * (for development and test runs). EEPP_IDLE_LOG=1 logs when loops enter and leave sleep mode, why
 * they leave, and how long each sleep lasted.
 *
 * Main thread only. */
class EE_API IdleWaiter {
  public:
	struct EE_API Settings {
		/** False keeps polling: the loop never enters sleep mode. */
		bool enabled{ true };
		/** Time without activity before sleep mode. */
		Time idleGrace{ Seconds( 10 ) };
		/** Longest wait per frame while active and an application window has focus. */
		Time focusedWait{ Milliseconds( 16 ) };
		/** Longest wait per frame while active and no application window has focus (unfocused,
		 * minimized or hidden). Also the frame interval of work that needs every frame (a running
		 * animation) while asleep. */
		Time unfocusedWait{ Milliseconds( 100 ) };
		/** Whether the loop may sleep while an application window has focus. */
		bool sleepWhenFocused{ true };
		/** Cap on a single wait in sleep mode, a safety net for code that polls on frames without
		 * waking the loop: such code runs late instead of not at all. No value waits indefinitely
		 * for the next deadline. */
		std::optional<Time> maxSleep{ Seconds( 1 ) };
		/** Whether a held mouse button counts as activity (drag autoscroll and resize poll while
		 * the pointer is still). */
		bool heldButtonKeepsActive{ true };
		/** Whether UIApplication treats the frames of a hidden window as those of a visible one:
		 * they keep the loop active and, with a zero frame-rate limit, follow each other without
		 * waiting. For work that renders without showing the window, such as a benchmark. A
		 * minimized window never draws. */
		bool hiddenWindowsKeepActive{ false };
	};

	IdleWaiter();

	explicit IdleWaiter( const Settings& settings );

	const Settings& getSettings() const;

	/** Applies from the next wait(). */
	void setSettings( const Settings& settings );

	/** Records activity now: the loop stays active for at least Settings::idleGrace. */
	void markActive();

	/** @return Whether the last wait() was in sleep mode. */
	bool isSleeping() const;

	/** Waits for the next frame.
	 * @param window The window whose event queue the loop pumps; with none, a bounded sleep that
	 * nothing can interrupt.
	 * @param presented Whether this frame presented: the wait then completes the frame interval of
	 * the window frame-rate limit. A zero frame-rate limit skips this wait while active: pass
	 * false then for a frame of a hidden window, whose buffer swap may not wait for anything.
	 * @param schedule When the loop must update again (SceneManager::getNextUpdateTime()): work
	 * that needs frames gets the frame interval, and a timer due earlier shortens the wait to it.
	 * @param atMostOneFrame Never waits longer than the frame interval of an active loop, in sleep
	 * mode and strict mode too: for a loop hosted by another that must run again within a frame
	 * (UIApplication::runFrame()). Input, wake-ups and earlier timers still end it sooner.
	 * @return How long it was allowed to wait; no value for indefinitely. */
	std::optional<Time> wait( EE::Window::Window* window, bool presented,
							  const UpdateSchedule& schedule, bool atMostOneFrame = false );

  protected:
	Settings mSettings;
	Clock mActivityClock;
	Clock mFrameClock;
	bool mSleeping{ false };
	int mDueNowZeroWaits{ 0 };
};

}} // namespace EE::Window

#endif
