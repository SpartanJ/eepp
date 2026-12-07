#ifndef EE_WINDOW_IDLEPRIVATE_HPP
#define EE_WINDOW_IDLEPRIVATE_HPP

#include <eepp/config.hpp>
#include <string>
#include <typeinfo>

namespace EE { namespace Window {

class Input;
class Window;

namespace Backend {
class WindowBackendLibrary;
}

namespace Private {

/** Models a visible window for idle-mode tests while its native window stays hidden.
 * Only the idle loop and its polling diagnostic use this override. Main thread only. */
class EE_API IdleWindowVisibility {
  public:
	explicit IdleWindowVisibility( const Window& window );
	~IdleWindowVisibility();

	IdleWindowVisibility( const IdleWindowVisibility& ) = delete;
	IdleWindowVisibility& operator=( const IdleWindowVisibility& ) = delete;

	static bool isVisible( const Window& window );

  private:
	const Window* mPrevious;
};

/** Internal: while alive, every IdleWaiter stays active and polls as it does without sleep mode.
 * For library code that a remote peer drives by frames (the inspector server). Thread-safe;
 * move-only. Acquiring one wakes a sleeping loop. */
class EE_API IdleKeepAwake {
  public:
	/** Keeps every loop active until the returned handle is released or destroyed. */
	static IdleKeepAwake acquire();

	/** @return Whether any handle is alive. */
	static bool isAnyActive();

	/** Forgets every handle (Engine shutdown): the next engine starts with none, and a handle that
	 * outlives this engine is released without effect. */
	static void clear();

	IdleKeepAwake() = default;

	IdleKeepAwake( IdleKeepAwake&& other ) noexcept;

	IdleKeepAwake& operator=( IdleKeepAwake&& other ) noexcept;

	IdleKeepAwake( const IdleKeepAwake& ) = delete;

	IdleKeepAwake& operator=( const IdleKeepAwake& ) = delete;

	~IdleKeepAwake();

	void release();

	bool isActive() const { return mActive; }

  private:
	/** The clear() epoch the handle was acquired in. */
	Uint32 mEpoch{ 0 };
	bool mActive{ false };
};

/** Internal: finds code that depends on the loop polling.
 *
 * A sleep that ends only because Settings::maxSleep expired had nothing to wake it: no input, no
 * wake-up, no deadline. Whatever the next frame changes was therefore polled from state that
 * changed without waking the loop, and would show up late (or never, without the cap). */
class IdleDiagnostics {
  public:
	/** IdleWaiter::wait(): records how the last wait ended. Main thread. */
	static EE_API void recordWait( bool capExpired );

	/** @return Whether the frame running now follows a sleep that ended only because its cap
	 * expired, and no input reached @p input since. Main thread. */
	static EE_API bool isCapExpiredFrame( Input* input );

	/** Logs, once per type, that a scheduled update changed the scene in a capped-sleep frame. */
	static void reportPolledChange( const std::type_info& type, const std::string& id );

	/** Logs, once per node type and event, that a node in a live scene dispatched an event to its
	 * listeners off the main thread. Any thread. */
	static void reportOffThreadEvent( const std::type_info& type, const std::string& id,
									  unsigned eventType );

	/** Forgets what was reported and the last wait (Engine shutdown). Main thread. */
	static void clear();
};

/** Internal (input.cpp): whether a wake-up is queued and no input frame has begun since. */
bool isWakeUpPending();

/** Internal (input.cpp): the event poll consumed a wake event. Wakes requested after this point
 * queue a new one: until the next input frame began, they would otherwise be coalesced into
 * the consumed event and leave a loop that waits for events (without IdleWaiter) asleep. */
void wakeEventConsumed();

/** Internal (input.cpp): whether a wake-up was requested (any thread) since the last call, which
 * clears it. IdleWaiter::wait() calls it before waiting (a request means work the last input
 * frame may not have seen: do not wait) and after (the next input frame sees all work submitted
 * before it). Main thread. */
bool consumeWakeUpRequest();

/** Internal (input.cpp): the backend Input::tryWakeUpEventLoop() wakes, or none. Engine sets it
 * after creating its backend and clears it before destroying it. Thread-safe. */
void setEventLoopBackend( Backend::WindowBackendLibrary* backend );

/** Internal (input.cpp): drops wake requests and the pending wake event, which the next engine's
 * first waits would otherwise take for work (Engine shutdown, after the backend is gone). */
void clearWakeUpState();

} // namespace Private
}} // namespace EE::Window

#endif
