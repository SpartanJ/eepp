#ifndef EE_WINDOWCINPUT_H
#define EE_WINDOWCINPUT_H

#include <eepp/graphics/view.hpp>
#include <eepp/window/base.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/inputfinger.hpp>
#include <eepp/window/joystickmanager.hpp>
#include <eepp/window/window.hpp>

#include <mutex>
#include <vector>

using namespace EE::Graphics;

namespace EE { namespace Window {

/** @brief The basic input class. For mouse and keyboard. */
class EE_API Input {
  public:
	typedef std::function<void( InputEvent* )> InputCallback;

	virtual ~Input();

	static Uint32 sanitizeMod( const Uint32& mod );

	/** Update the Input */
	virtual void update() = 0;

	/** Clears transient input state, advances the event-frame ID, and drains injected events. */
	void beginInputFrame();

	/** Emits the end-of-event-processing notification for this input frame. */
	void endInputFrame();

	/** If timeout is zero waits indefinitely for the next available event otherwise waits until the
	 * specified timeout for the next available event.
	 */
	virtual void waitEvent( const Time& timeout = Time::Zero ) = 0;

	/** Wakes the backend's shared event loop without retaining a window-owned Input object.
	 * Safe from any thread. */
	static void wakeUpEventLoop();

	/** Wakes the backend's shared event loop from any thread. Wakes requested before the loop
	 * processes input are coalesced into one: the next input frame (beginInputFrame()) sees all
	 * work submitted before it. The next IdleWaiter::wait() also returns at once, even when an
	 * input frame consumed the wake before it for work that frame did not see.
	 * @return Whether a wake event is queued, by this call or an earlier coalesced one. Requires a
	 * live event backend. */
	static bool tryWakeUpEventLoop();

	/** @return If the mouse and keyboard are grabbed. */
	virtual bool grabInput() = 0;

	/** Grab or Ungrab the mouse and keyboard. */
	virtual void grabInput( const bool& Grab ) = 0;

	/** Inject the mouse position given */
	virtual void injectMousePos( const Uint16& x, const Uint16& y ) = 0;

	/** Gets the current mouse position relative to the focus window */
	virtual Vector2i queryMousePos() = 0;

	/** Capturing enables your app to obtain mouse events globally, instead of just within your
	 * window. Not all video targets support this function. When capturing is enabled, the current
	 * window will get all mouse events, but unlike relative mode, no change is made to the cursor
	 * and it is not restrained to your window. */
	virtual void captureMouse( const bool& capture ) = 0;

	/** @return If mouse is captured. */
	virtual bool isMouseCaptured() const = 0;

	/** @return Get the key name. */
	virtual std::string getKeyName( const Keycode& keycode ) const = 0;

	/** @return The corresponding keycode from a name. */
	virtual Keycode getKeyFromName( const std::string& keycode ) const = 0;

	/** @return Get the scancode name.  */
	virtual std::string getScancodeName( const Scancode& scancode ) const = 0;

	/** @return The corresponding scancode from a name. */
	virtual Scancode getScancodeFromName( const std::string& scancode ) const = 0;

	/** @return The key from the scancode. */
	virtual Keycode getKeyFromScancode( const Scancode& scancode ) const = 0;

	/** @return The scancode from a key. */
	virtual Scancode getScancodeFromKey( const Keycode& scancode ) const = 0;

	/** @return If keyboard key was released. */
	bool isKeyUp( const Keycode& Key );

	/** @return If keyboard key is pressed. */
	bool isKeyDown( const Keycode& Key );

	/** @return If scancode was released. */
	bool isScancodeUp( const Scancode& scancode );

	/** @return If scancode it's pressed. */
	bool isScancodeDown( const Scancode& scancode );

	/** Inject the key state of a key as key up or released. */
	void injectKeyUp( const Keycode& Key );

	/** Inject the scancode state of a scancode as pressed. */
	void injectScancodeDown( const Scancode& scancode );

	/** Inject the key state of a key as released. */
	void injectScancodeUp( const Scancode& scancode );

	/** Inject the mouse position given */
	void injectMousePos( const Vector2i& Pos );

	/** Inject the mouse button as pressed */
	void injectButtonPress( const Uint32& Button );

	/** Inject the mouse button as released */
	void injectButtonRelease( const Uint32& Button );

	/** End a held button's gesture with a release trigger, without generating a click or
	 * dispatching Input callbacks. Used when native modal interaction consumes input outside the
	 * event loop. */
	void resetButton( const Uint32& Button );

	/** @return If the left Control Key is pressed */
	bool isLeftControlPressed() const;

	/** @return If the right Control Key is pressed */
	bool isRightControlPressed() const;

	/** @return If the Control Key is pressed */
	bool isControlPressed() const;

	/** @return If the default key modifier is pressed */
	bool isKeyModPressed() const;

	/** @return If the left Shift Key is pressed */
	bool isLeftShiftPressed() const;

	/** @return If the right Shift Key is pressed */
	bool isRightShiftPressed() const;

	/** @return If the Shift Key is pressed */
	bool isShiftPressed() const;

	/** @return If any Alt Key is pressed */
	bool isAltPressed() const;

	/** @return If the left Alt Key is pressed */
	bool isLeftAltPressed() const;

	/** @return If the right Alt Key is pressed */
	bool isAltGrPressed() const;

	/** @return If the Meta Key is pressed */
	bool isMetaPressed() const;

	/** @return If mouse left button it's pressed */
	bool isMouseLeftPressed() const;

	/** @return If mouse right button it's pressed */
	bool isMouseRightPressed() const;

	/** @return If mouse middle button it's pressed */
	bool isMouseMiddlePressed() const;

	/** @return If mouse left click was clicked */
	bool mouseLeftClicked() const;

	/** @return If mouse right click was clicked */
	bool mouseRightClicked() const;

	/** @return If mouse middle button (scroll button) was clicked. */
	bool mouseMiddleClicked() const;

	/** @return If mouse left click was double clicked */
	bool mouseLeftDoubleClicked() const;

	/** @return If mouse right click was double clicked */
	bool mouseRightDoubleClicked() const;

	/** @return If mouse middle button (scroll button) was double clicked. */
	bool mouseMiddleDoubleClicked() const;

	/** @return If mouse wheel up scrolled */
	bool mouseWheelScrolledUp() const;

	/** @return If mouse wheel down scrolled */
	bool mouseWheelScrolledDown() const;

	/** Push a new input callback.
	 * @return The Callback Id
	 */
	Uint32 pushCallback( const InputCallback& cb );

	/** Pop the callback id indicated. */
	void popCallback( const Uint32& CallbackId );

	/** @return The Mouse position */
	Vector2i getMousePos() const;

	/** @return The Mouse position with no clamping */
	Vector2i getRelativeMousePos() const;

	/** This will change the value of the mouse pos, will not REALLY move the mouse ( for that is
	 * InjectMousePos ). */
	void setMousePos( const Vector2i& Pos );

	/** @return The mouse position over the current view */
	Vector2f getMousePosFromView( const View& View );

	/** Set the mouse speed ( only affects grabbed windows ) */
	void setMouseSpeed( const Float& Speed );

	/** @return The Mouse Speed */
	const Float& getMouseSpeed() const;

	/** @return The bitflags of the last pressed trigger (before the current state of press trigger)
	 */
	const Uint32& getLastPressTrigger() const;

	/** @return The current state as flags of the mouse press trigger
		@brief 	Triggers are used mostly for the UI components. They are simple to manage.
				The mouse flags are defined in keycodes.hpp
		For Example The usage is simple, to know if the left mouse click is pressed you need to
	   check against the left mouse flag mask if ( myInput->PressTrigger() & EE_BUTTON_LMASK ) ...
	*/
	const Uint32& getPressTrigger() const;

	/** @return The current state as flags of the mouse release trigger */
	const Uint32& getReleaseTrigger() const;

	/** @return The current state as flags of the mouse click trigger */
	const Uint32& getClickTrigger() const;

	/** @return The current state as flags of the mouse double click trigger */
	const Uint32& getDoubleClickTrigger() const;

	/** @return The double click interval in milliseconds ( default 500 ms ) */
	const Time& getDoubleClickInterval() const;

	/** Set the double click interval in milliseconds */
	void setDoubleClickInterval( const Time& Interval );

	/** Clean the keyboard and mouse states */
	void cleanStates();

	/** Send an input event to the window */
	void sendEvent( InputEvent* Event );

	/** Injects an input event through the backend event translation path and routes it according to
	 * InputEvent::WinID. */
	virtual bool pushEvent( const InputEvent& event );

	/** @return The joystick manager */
	JoystickManager* getJoystickManager() const;

	/** @return The maximum number of fingers */
	Uint32 getFingerCount();

	/** @return The input finger from it's index */
	InputFinger* getFingerIndex( const Uint32& Index );

	/** @return The Input Finder from it's id */
	InputFinger* getFinger( const Int64& fingerId );

	/** @return A list of the input finders that are currently down */
	std::vector<InputFinger*> getFingersDown();

	/** @return A list of the input finders that were down in the last update */
	std::vector<InputFinger*> getFingersWasDown();

	/** @return the state of the mod keys. */
	const Uint32& getModState() const;

	/** Process an input event. Called by the input update. */
	void processEvent( InputEvent* Event );

	/** Routes an input event to the Input instance identified by InputEvent::WinID, then processes
	 * it. Events without a window ID are processed by this instance. */
	void processEventForWindow( InputEvent* Event );

	/** Queues an event from any producer thread for processing during the next normal update cycle.
	 * If the bounded queue is full, an older mouse-motion event can be discarded to make room.
	 * @return True if the event was queued.
	 */
	bool enqueueEvent( InputEvent event );

	/** @return An id of the current event update processed ( */
	const Uint64& getEventsSentId() const;

	Uint32 getSanitizedModState() const;

	bool isModState( const Uint32& state ) const;

	/** @return The time since this input last processed an event (user input, window and
	 * system events, injected events); the per-frame InputEvent::EventsSent notification does
	 * not count. */
	Time getElapsedSinceLastEvent() const;

	Time getElapsedSinceLastKeyboardEvent() const;

	Time getElapsedSinceLastMouseEvent() const;

	Time getElapsedSinceLastKeyboardOrMouseEvent() const;

  protected:
	void onDisplayTopologyChange();

	friend class Window;
	friend struct Private::NativeDragAccess;

	Input( EE::Window::Window* window, JoystickManager* joystickmanager );

	virtual void init() = 0;

	/** Temporarily capture the source without changing the application's capture request.
	 * Backends without native source capture return false. */
	virtual bool acquireNativeDragCapture();

	/** Restore the application's capture request after temporary native drag capture. */
	virtual void restoreNativeDragCapture();

	/** Discard stale backend gesture events after a modal drag, then end the left press without
	 * generating a click and restore capture. The default only resets eepp's input state. */
	virtual void resetNativeDragInput();

	/** End the initiating press without a click and suppress its next backend button-up. */
	void suppressNativeDragRelease();

	/** Consume the one synthetic or delayed release left by a native drag. New left presses,
	 * including injected ones, clear this pending release before it can suppress their button-up.
	 */
	bool consumeNativeDragRelease();

	/** Record a native, injected or touch press; a new left press ends any stale native release. */
	void recordButtonPress( const Uint32& Button );

	EE::Window::Window* mWindow;
	JoystickManager* mJoystickManager;
	Uint8 mScancodeDown[SCANCODES_NUM];
	Uint8 mScancodeUp[SCANCODES_NUM];
	Uint32 mPressTrigger;
	Uint32 mReleaseTrigger;
	Uint32 mLastPressTrigger;
	Uint32 mClickTrigger;
	Uint32 mDoubleClickTrigger;
	Uint32 mInputMod;
	Time mDoubleClickInterval; /// Determine the double click interval in milliseconds ( default 400
							   /// ms )
	Uint32 mLastButtonLeftClicked;
	Uint32 mLastButtonRightClicked;
	Uint32 mLastButtonMiddleClicked;
	Uint32 mLastButtonLeftClick;
	Uint32 mLastButtonRightClick;
	Uint32 mLastButtonMiddleClick;
	Uint32 mTClick;
	Vector2i mMousePos;
	Vector2i mRealMousePos;
	Uint32 mNumCallBacks;
	Float mMouseSpeed;
	bool mInputGrabbed;
	bool mNativeDragReleasePending{ false };
	InputFinger mFingers[EE_MAX_FINGERS];
	Uint64 mEventsSentId{ 0 };
	Clock mLastEvent;
	Clock mLastKeyboardEvent;
	Clock mLastMouseEvent;

	std::map<Uint32, InputCallback> mCallbacks;
	std::mutex mInjectedEventsMutex;
	/** Events enqueued by producer threads, guarded by mInjectedEventsMutex. */
	std::vector<InputEvent> mInjectedEvents;
	/** Main thread only: the batch drainQueuedEvents() is processing. It swaps with
	 * mInjectedEvents, so both buffers keep their capacity and draining does not allocate. */
	std::vector<InputEvent> mDrainingEvents;

	InputFinger* getFingerId( const Int64& fingerId );

	void resetFingerWasDown();

	/** Processes all events injected by producer threads. Called by backend update cycles. */
	void drainQueuedEvents();
};

}} // namespace EE::Window

#endif
