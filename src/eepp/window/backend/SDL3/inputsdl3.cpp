#include <eepp/window/backend/SDL3/displaymanagersdl3.hpp>
#include <eepp/window/backend/SDL3/inputsdl3.hpp>
#include <eepp/window/backend/SDL3/joystickmanagersdl3.hpp>
#include <eepp/window/backend/SDL3/windowsdl3.hpp>
#include <eepp/window/draganddrop/dragaccess.hpp>
#include <eepp/window/draganddrop/dragmanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idleprivate.hpp>

#ifdef EE_BACKEND_SDL3

namespace EE { namespace Window { namespace Backend { namespace SDL3 {

namespace {
char WakeEventMarker;
}

static Float getEventWindowScale( EE::Window::Window* pollingWindow, Uint32 windowId ) {
	if ( windowId == 0 || windowId == pollingWindow->getWindowID() )
		return pollingWindow->getScale();
	if ( auto* eventWindow = Engine::instance()->getWindowID( windowId ) )
		return eventWindow->getScale();
	return pollingWindow->getScale();
}

InputSDL::InputSDL( Window* window ) :
	Input( window, eeNew( JoystickManagerSDL, () ) ), mDPIScale( 1.f ) {
#if defined( EE_X11_PLATFORM )
	mMouseSpeed = 1.75f;
#endif
}

InputSDL::~InputSDL() {}

void InputSDL::update() {
	beginInputFrame();
	SDL_Event SDLEvent;

	if ( !mQueuedEvents.empty() ) {
		for ( const auto& prevEvent : mQueuedEvents )
			sendEvent( prevEvent );
		mQueuedEvents.clear();
	}
	while ( SDL_PollEvent( &SDLEvent ) )
		sendEvent( SDLEvent );
	endInputFrame();
	Private::DragManager::poll();
}

// SDL_WaitEventTimeout() before SDL 3.4.22 can miss an event pushed from another thread just
// before it blocks (it checks the queue, then registers the window to wake), and sleep with the
// event queued. Waiting in slices bounds the delay: each wait checks the queue first.
static Time lostWakeUpSlice() {
	static const Time slice =
		SDL_GetVersion() < SDL_VERSIONNUM( 3, 4, 22 ) ? Milliseconds( 250 ) : Time::Zero;
	return slice;
}

void InputSDL::waitEvent( const Time& timeout ) {
	const auto waitTimeout = Private::DragManager::hasSession() &&
									 ( timeout == Time::Zero || timeout > Milliseconds( 50 ) )
								 ? Milliseconds( 50 )
								 : timeout;
	const Time slice = lostWakeUpSlice();
	SDL_Event SDLEvent;
	if ( waitTimeout == Time::Zero && slice == Time::Zero ) {
		if ( SDL_WaitEvent( &SDLEvent ) )
			mQueuedEvents.emplace_back( SDLEvent );
		return;
	}
	Clock clock;
	for ( ;; ) {
		Time step = waitTimeout;
		if ( waitTimeout == Time::Zero ) {
			step = slice;
		} else {
			const Time remaining = waitTimeout - clock.getElapsedTime();
			if ( remaining <= Time::Zero )
				return;
			step = slice != Time::Zero && slice < remaining ? slice : remaining;
		}
		const int stepMs = static_cast<int>( ( step.asMicroseconds() + 999 ) / 1000 );
		if ( SDL_WaitEventTimeout( &SDLEvent, stepMs ) ) {
			if ( SDLEvent.type != SDL_EVENT_FIRST )
				mQueuedEvents.emplace_back( SDLEvent );
			return;
		}
		if ( slice == Time::Zero )
			return;
	}
}

bool InputSDL::wakeUpEventLoop() {
	SDL_Event event{};
	event.type = SDL_EVENT_USER;
	event.user.data1 = &WakeEventMarker;
	return SDL_PushEvent( &event );
}

bool InputSDL::grabInput() {
	SDL_Window* win = static_cast<WindowSDL*>( mWindow )->getSDLWindow();
	return SDL_GetWindowMouseGrab( win );
}

void InputSDL::grabInput( const bool& Grab ) {
	SDL_Window* win = static_cast<WindowSDL*>( mWindow )->getSDLWindow();
	SDL_SetWindowMouseGrab( win, Grab );
}

void InputSDL::injectMousePos( const Uint16& x, const Uint16& y ) {
	SDL_Window* win = static_cast<WindowSDL*>( mWindow )->getSDLWindow();
	SDL_WarpMouseInWindow( win, static_cast<float>( x ), static_cast<float>( y ) );
}

Vector2i InputSDL::queryMousePos() {
	Vector2i mousePos;
	float tempMouseX, tempMouseY;
	int tempWinPosX, tempWinPosY;
	SDL_Window* win = static_cast<WindowSDL*>( mWindow )->getSDLWindow();
	SDL_GetGlobalMouseState( &tempMouseX, &tempMouseY );
	SDL_GetWindowPosition( win, &tempWinPosX, &tempWinPosY );
	mousePos.x = static_cast<Int32>( tempMouseX ) - tempWinPosX;
	mousePos.y = static_cast<Int32>( tempMouseY ) - tempWinPosY;
	return mousePos;
}

void InputSDL::captureMouse( const bool& capture ) {
	if ( SDL_CaptureMouse( capture ) )
		mMouseCaptureRequested = capture;
}

bool InputSDL::acquireNativeDragCapture() {
	if ( SDL_GetMouseFocus() != static_cast<WindowSDL*>( mWindow )->getSDLWindow() )
		return false;
	return SDL_CaptureMouse( true );
}

void InputSDL::restoreNativeDragCapture() {
	SDL_CaptureMouse( mMouseCaptureRequested );
}

void InputSDL::resetNativeDragInput() {
	// OLE owns dispatch during its modal loop. Synchronize SDL, then remove only this source's
	// queued mouse gesture events; other windows, keyboard, wheel and drop events are preserved.
	SDL_PumpEvents();
	Uint32 windowId = mWindow->getWindowID();
	SDL_FilterEvents(
		[]( void* id, SDL_Event* event ) -> bool {
			if ( event->type == SDL_EVENT_MOUSE_MOTION )
				return event->motion.windowID != *static_cast<Uint32*>( id );
			if ( event->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
				 event->type == SDL_EVENT_MOUSE_BUTTON_UP ) {
				return event->button.windowID != *static_cast<Uint32*>( id ) ||
					   event->button.button != SDL_BUTTON_LEFT;
			}
			return true;
		},
		&windowId );
	Input::resetNativeDragInput();
}

bool InputSDL::isMouseCaptured() const {
	SDL_Window* win = static_cast<WindowSDL*>( mWindow )->getSDLWindow();
	return SDL_GetWindowFlags( win ) & SDL_WINDOW_MOUSE_CAPTURE;
}

bool InputSDL::pushEvent( const InputEvent& event ) {
	if ( event.Type != InputEvent::MouseWheel )
		return Input::pushEvent( event );

	SDL_Event sdlEvent{};
	sdlEvent.type = SDL_EVENT_MOUSE_WHEEL;
	sdlEvent.wheel.windowID = event.WinID;
	sdlEvent.wheel.x = event.wheel.x;
	sdlEvent.wheel.y = event.wheel.y;
	sdlEvent.wheel.direction = event.wheel.direction == InputEvent::WheelEvent::Normal
								   ? SDL_MOUSEWHEEL_NORMAL
								   : SDL_MOUSEWHEEL_FLIPPED;
#if SDL_VERSION_ATLEAST( 3, 2, 12 )
	sdlEvent.wheel.integer_x = static_cast<Sint32>( event.wheel.x );
	sdlEvent.wheel.integer_y = static_cast<Sint32>( event.wheel.y );
#endif
	sendEvent( sdlEvent );
	return true;
}

std::string InputSDL::getKeyName( const Keycode& keycode ) const {
	return std::string( SDL_GetKeyName( static_cast<SDL_Keycode>( keycode ) ) );
}

Keycode InputSDL::getKeyFromName( const std::string& keycode ) const {
	return static_cast<Keycode>( SDL_GetKeyFromName( keycode.c_str() ) );
}

std::string InputSDL::getScancodeName( const Scancode& scancode ) const {
	return SDL_GetScancodeName( static_cast<SDL_Scancode>( scancode ) );
}

Scancode InputSDL::getScancodeFromName( const std::string& scancode ) const {
	return static_cast<Scancode>( SDL_GetScancodeFromName( scancode.c_str() ) );
}

Keycode InputSDL::getKeyFromScancode( const Scancode& scancode ) const {
	return static_cast<Keycode>(
		SDL_GetKeyFromScancode( static_cast<SDL_Scancode>( scancode ), SDL_KMOD_NONE, 1 ) );
}

Scancode InputSDL::getScancodeFromKey( const Keycode& keycode ) const {
	return static_cast<Scancode>(
		SDL_GetScancodeFromKey( static_cast<SDL_Keycode>( keycode ), nullptr ) );
}

void InputSDL::init() {
	mDPIScale = mWindow->getScale();
	// A hidden window has no pointer position of its own. Its global screen position must not
	// make hover state depend on where the user happens to be moving the desktop cursor.
	mMousePos = mWindow->getWindowInfo()->WindowConfig.Style & WindowStyle::Hidden
					? Vector2i( 0, 0 )
					: queryMousePos();
}

void InputSDL::sendEvent( const SDL_Event& SDLEvent ) {
	if ( SDLEvent.type == SDL_EVENT_USER && SDLEvent.user.data1 == &WakeEventMarker ) {
		Private::wakeEventConsumed();
		return;
	}

	InputEvent event;
	event.Type = InputEvent::NoEvent;
	event.WinID = 0;

	switch ( SDLEvent.type ) {
		case SDL_EVENT_DISPLAY_ADDED:
		case SDL_EVENT_DISPLAY_REMOVED:
		case SDL_EVENT_DISPLAY_MOVED:
		case SDL_EVENT_DISPLAY_ORIENTATION:
		case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
		case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
		case SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED:
			static_cast<DisplayManagerSDL3*>( Engine::instance()->getDisplayManager() )
				->invalidateDisplayList();
			onDisplayTopologyChange();
			return;
		case SDL_EVENT_WINDOW_SHOWN: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowShown;
			break;
		}
		case SDL_EVENT_WINDOW_HIDDEN: {
			event.Type = InputEvent::Window;
			event.window.gain = 0;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowHidden;
			break;
		}
		case SDL_EVENT_WINDOW_EXPOSED: {
			event.Type = InputEvent::VideoExpose;
			event.WinID = SDLEvent.window.windowID;
			event.expose.type = event.Type;
			break;
		}
		case SDL_EVENT_WINDOW_MOVED: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowMoved;
			break;
		}
		case SDL_EVENT_WINDOW_RESIZED: {
			event.Type = InputEvent::VideoResize;
			event.WinID = SDLEvent.window.windowID;
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.window.windowID );
			if ( SDLEvent.window.windowID == mWindow->getWindowID() )
				mDPIScale = eventWindowScale;
			event.resize.w = static_cast<int>( SDLEvent.window.data1 * eventWindowScale );
			event.resize.h = static_cast<int>( SDLEvent.window.data2 * eventWindowScale );
			break;
		}
		case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
		case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowDisplayChanged;
			break;
		}
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowSizeChanged;
			break;
		}
		case SDL_EVENT_WINDOW_MINIMIZED: {
			event.Type = InputEvent::Window;
			event.window.gain = 0;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowMinimized;
			break;
		}
		case SDL_EVENT_WINDOW_MAXIMIZED: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowMaximized;
			break;
		}
		case SDL_EVENT_WINDOW_RESTORED: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowRestored;
			break;
		}
		case SDL_EVENT_WINDOW_MOUSE_ENTER: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowMouseEnter;
			break;
		}
		case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
			event.Type = InputEvent::Window;
			event.window.gain = 0;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowMouseLeave;
			break;
		}
		case SDL_EVENT_WINDOW_FOCUS_GAINED: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowKeyboardFocusGain;
			break;
		}
		case SDL_EVENT_WINDOW_FOCUS_LOST: {
			event.Type = InputEvent::Window;
			event.window.gain = 0;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowKeyboardFocusLost;
			break;
		}
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
			event.Type = InputEvent::Window;
			event.window.gain = 0;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowClose;
			break;
		}
		case SDL_EVENT_WINDOW_HIT_TEST: {
			event.Type = InputEvent::Window;
			event.window.gain = 1;
			event.WinID = SDLEvent.window.windowID;
			event.window.type = InputEvent::WindowHitTest;
			break;
		}
		case SDL_EVENT_TEXT_INPUT: {
			String txt = String::fromUtf8( std::string_view{ SDLEvent.text.text } );
			if ( txt.empty() )
				break;
			event.Type = InputEvent::TextInput;
			// Convert from nanoseconds (SDL3) to milliseconds (EE framework)
			event.text.timestamp = static_cast<Uint32>( SDLEvent.text.timestamp / 1000000ULL );
			event.WinID = SDLEvent.text.windowID;
			for ( const auto& character : txt ) {
				event.text.text = character;
				processEventForWindow( &event );
			}
			event.Type = InputEvent::NoEvent; // Already processed all characters
			break;
		}
		case SDL_EVENT_TEXT_EDITING: {
			event.Type = InputEvent::TextEditing;
			event.textediting.text = SDLEvent.edit.text;
			event.textediting.start = SDLEvent.edit.start;
			event.textediting.length = SDLEvent.edit.length;
			event.WinID = SDLEvent.edit.windowID;
			break;
		}
		case SDL_EVENT_KEY_DOWN: {
			event.Type = InputEvent::KeyDown;
			event.key.state = SDLEvent.key.down ? 1 : 0;
			event.key.repeat = SDLEvent.key.repeat ? 1 : 0;
			event.key.which = SDLEvent.key.windowID;
			event.key.keysym.sym = static_cast<Keycode>( SDLEvent.key.key );
			event.key.keysym.scancode = static_cast<Scancode>( SDLEvent.key.scancode );
			event.key.keysym.mod = SDLEvent.key.mod;
			event.key.keysym.unicode = 0;
			event.WinID = SDLEvent.key.windowID;
			break;
		}
		case SDL_EVENT_KEY_UP: {
			event.Type = InputEvent::KeyUp;
			event.key.state = SDLEvent.key.down ? 1 : 0;
			event.key.repeat = 0;
			event.key.which = SDLEvent.key.windowID;
			event.key.keysym.sym = static_cast<Keycode>( SDLEvent.key.key );
			event.key.keysym.scancode = static_cast<Scancode>( SDLEvent.key.scancode );
			event.key.keysym.mod = SDLEvent.key.mod;
			event.key.keysym.unicode = 0;
			event.WinID = SDLEvent.key.windowID;
			break;
		}
		case SDL_EVENT_MOUSE_MOTION: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.motion.windowID );
			event.Type = InputEvent::MouseMotion;
			event.motion.which = SDLEvent.motion.windowID;
			event.motion.state = SDLEvent.motion.state;
			event.motion.x = static_cast<Int16>( SDLEvent.motion.x * eventWindowScale );
			event.motion.y = static_cast<Int16>( SDLEvent.motion.y * eventWindowScale );
			event.motion.xrel = static_cast<Int16>( SDLEvent.motion.xrel * eventWindowScale );
			event.motion.yrel = static_cast<Int16>( SDLEvent.motion.yrel * eventWindowScale );
			event.WinID = SDLEvent.motion.windowID;
			break;
		}
		case SDL_EVENT_MOUSE_BUTTON_DOWN: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.button.windowID );
			event.Type = InputEvent::MouseButtonDown;
			event.button.button = SDLEvent.button.button;
			event.button.which = SDLEvent.button.windowID;
			event.button.state = SDLEvent.button.down ? 1 : 0;
			event.button.x = static_cast<Int16>( SDLEvent.button.x * eventWindowScale );
			event.button.y = static_cast<Int16>( SDLEvent.button.y * eventWindowScale );
			event.WinID = SDLEvent.button.windowID;
			break;
		}
		case SDL_EVENT_MOUSE_BUTTON_UP: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.button.windowID );
			event.Type = InputEvent::MouseButtonUp;
			event.button.button = SDLEvent.button.button;
			event.button.which = SDLEvent.button.windowID;
			event.button.state = SDLEvent.button.down ? 1 : 0;
			event.button.x = static_cast<Int16>( SDLEvent.button.x * eventWindowScale );
			event.button.y = static_cast<Int16>( SDLEvent.button.y * eventWindowScale );
			event.WinID = SDLEvent.button.windowID;
			break;
		}
		case SDL_EVENT_MOUSE_WHEEL: {
			if ( SDLEvent.wheel.x == 0.f && SDLEvent.wheel.y == 0.f )
				return;
			event.WinID = SDLEvent.wheel.windowID;
			Uint8 button;
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.wheel.windowID );
#if SDL_VERSION_ATLEAST( 3, 2, 12 )
			const Sint32 integerX = SDLEvent.wheel.integer_x;
			const Sint32 integerY = SDLEvent.wheel.integer_y;
#else
			const Sint32 integerX =
				SDLEvent.wheel.x > 0.f ? 1 : ( SDLEvent.wheel.x < 0.f ? -1 : 0 );
			const Sint32 integerY =
				SDLEvent.wheel.y > 0.f ? 1 : ( SDLEvent.wheel.y < 0.f ? -1 : 0 );
#endif

			// Legacy buttons require whole ticks; fractional movement still reaches MouseWheel.
			if ( integerY != 0 || integerX != 0 ) {
				if ( integerY > 0 ) {
					button = EE_BUTTON_WHEELUP;
				} else if ( integerY < 0 ) {
					button = EE_BUTTON_WHEELDOWN;
				} else if ( integerX > 0 ) {
					button = EE_BUTTON_WHEELRIGHT;
				} else if ( integerX < 0 ) {
					button = EE_BUTTON_WHEELLEFT;
				} else {
					return;
				}

				// Get mouse position from the event (mouse_x, mouse_y are in window coordinates)
				event.button.button = button;
				event.button.x = static_cast<Int16>( SDLEvent.wheel.mouse_x * eventWindowScale );
				event.button.y = static_cast<Int16>( SDLEvent.wheel.mouse_y * eventWindowScale );
				event.button.which = SDLEvent.wheel.windowID;

				event.Type = InputEvent::MouseButtonDown;
				event.button.state = 1;
				processEventForWindow( &event );

				event.Type = InputEvent::MouseButtonUp;
				event.button.state = 0;
				processEventForWindow( &event );
			}

			event.Type = InputEvent::MouseWheel;
			event.wheel.which = SDLEvent.wheel.windowID;
			event.wheel.direction = SDLEvent.wheel.direction == SDL_MOUSEWHEEL_NORMAL
										? InputEvent::WheelEvent::Normal
										: InputEvent::WheelEvent::Flipped;
			event.wheel.x = SDLEvent.wheel.x;
			event.wheel.y = SDLEvent.wheel.y;
			break;
		}
		case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
			event.Type = InputEvent::JoyAxisMotion;
			event.jaxis.which = SDLEvent.jaxis.which;
			event.jaxis.axis = SDLEvent.jaxis.axis;
			event.jaxis.value = SDLEvent.jaxis.value;
			break;
		}
		case SDL_EVENT_JOYSTICK_BALL_MOTION: {
			event.Type = InputEvent::JoyBallMotion;
			event.jball.which = SDLEvent.jball.which;
			event.jball.ball = SDLEvent.jball.ball;
			event.jball.xrel = SDLEvent.jball.xrel;
			event.jball.yrel = SDLEvent.jball.yrel;
			break;
		}
		case SDL_EVENT_JOYSTICK_HAT_MOTION: {
			event.Type = InputEvent::JoyHatMotion;
			event.jhat.which = SDLEvent.jhat.which;
			event.jhat.value = SDLEvent.jhat.value;
			event.jhat.hat = SDLEvent.jhat.hat;
			break;
		}
		case SDL_EVENT_JOYSTICK_BUTTON_DOWN: {
			event.Type = InputEvent::JoyButtonDown;
			event.jbutton.which = SDLEvent.jbutton.which;
			event.jbutton.state = SDLEvent.jbutton.down ? 1 : 0;
			event.jbutton.button = SDLEvent.jbutton.button;
			break;
		}
		case SDL_EVENT_JOYSTICK_BUTTON_UP: {
			event.Type = InputEvent::JoyButtonUp;
			event.jbutton.which = SDLEvent.jbutton.which;
			event.jbutton.state = SDLEvent.jbutton.down ? 1 : 0;
			event.jbutton.button = SDLEvent.jbutton.button;
			break;
		}
		case SDL_EVENT_JOYSTICK_ADDED: {
			static_cast<JoystickManagerSDL*>( mJoystickManager )
				->addJoystick( SDLEvent.jdevice.which );
			break;
		}
		case SDL_EVENT_JOYSTICK_REMOVED: {
			static_cast<JoystickManagerSDL*>( mJoystickManager )
				->removeJoystick( SDLEvent.jdevice.which );
			break;
		}
		case SDL_EVENT_QUIT: {
			event.Type = InputEvent::Quit;
			event.quit.type = event.Type;
			break;
		}
		case SDL_EVENT_CLIPBOARD_UPDATE: {
			event.Type = InputEvent::ClipboardChanged;
			event.clipboard.owner = SDLEvent.clipboard.owner ? InputEvent::ClipboardOwner::Self
															 : InputEvent::ClipboardOwner::External;
			event.WinID = 0;
			break;
		}
		case SDL_EVENT_DROP_FILE: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.drop.windowID );
			event.Type = InputEvent::FileDropped;
			event.file.file = SDLEvent.drop.data;
			event.file.hasPosition = true;
			event.file.x = static_cast<Int16>( SDLEvent.drop.x * eventWindowScale );
			event.file.y = static_cast<Int16>( SDLEvent.drop.y * eventWindowScale );
			event.WinID = SDLEvent.drop.windowID;
			break;
		}
		case SDL_EVENT_DROP_TEXT: {
			event.Type = InputEvent::TextDropped;
			event.textdrop.text = SDLEvent.drop.data;
			event.WinID = SDLEvent.drop.windowID;
			break;
		}
		default: {
			if ( SDLEvent.type >= SDL_EVENT_USER && SDLEvent.type < SDL_EVENT_LAST ) {
				event.Type = InputEvent::EventUser + SDLEvent.type - SDL_EVENT_USER;
				event.user.type = event.Type;
				event.user.code = SDLEvent.user.code;
				event.user.data1 = SDLEvent.user.data1;
				event.user.data2 = SDLEvent.user.data2;
				event.WinID = SDLEvent.user.windowID;
			} else {
				event.Type = InputEvent::NoEvent;
			}
		}
	}

	// Convert SDL3 joystick ID (which is a handle) to index for framework compatibility
	if ( event.Type == InputEvent::JoyAxisMotion || event.Type == InputEvent::JoyBallMotion ||
		 event.Type == InputEvent::JoyHatMotion || event.Type == InputEvent::JoyButtonDown ||
		 event.Type == InputEvent::JoyButtonUp ) {
		SDL_JoystickID joyId = 0;
		switch ( event.Type ) {
			case InputEvent::JoyAxisMotion:
				joyId = SDLEvent.jaxis.which;
				break;
			case InputEvent::JoyBallMotion:
				joyId = SDLEvent.jball.which;
				break;
			case InputEvent::JoyHatMotion:
				joyId = SDLEvent.jhat.which;
				break;
			case InputEvent::JoyButtonDown:
			case InputEvent::JoyButtonUp:
				joyId = SDLEvent.jbutton.which;
				break;
			default:
				joyId = 0;
				break;
		}
		auto* mgr = static_cast<JoystickManagerSDL*>( mJoystickManager );
		Uint32 idx = mgr->getIndexFromID( joyId );
		if ( UINT32_MAX == idx ) {
			// Unknown joystick ID, drop event
			return;
		}
		// Overwrite the 'which' field with the correct index
		switch ( event.Type ) {
			case InputEvent::JoyAxisMotion:
				event.jaxis.which = idx;
				break;
			case InputEvent::JoyBallMotion:
				event.jball.which = idx;
				break;
			case InputEvent::JoyHatMotion:
				event.jhat.which = idx;
				break;
			case InputEvent::JoyButtonDown:
			case InputEvent::JoyButtonUp:
				event.jbutton.which = idx;
				break;
			default:
				break;
		}
	}

	if ( event.Type == InputEvent::MouseButtonUp && event.button.button == EE_BUTTON_LEFT ) {
		// A native drag can synthesize a release on focus loss or consume the real release.
		// Suppress only that gesture; a new left press clears the flag in Input.
		auto* eventWindow = event.WinID == mWindow->getWindowID()
								? mWindow
								: Engine::instance()->getWindowID( event.WinID );
		if ( eventWindow &&
			 Private::NativeDragAccess::consumeNativeDragRelease( *eventWindow->getInput() ) )
			return;
	}

	if ( event.Type == InputEvent::MouseMotion )
		Private::DragManager::handleInput( event.WinID, Private::NativeDragInput::Motion );
	else if ( event.Type == InputEvent::MouseButtonUp && event.button.button == EE_BUTTON_LEFT )
		Private::DragManager::handleInput( event.WinID, Private::NativeDragInput::Release );
	else if ( event.Type == InputEvent::KeyDown && event.key.keysym.sym == KEY_ESCAPE )
		Private::DragManager::handleInput( event.WinID, Private::NativeDragInput::Escape );

	if ( InputEvent::NoEvent != event.Type )
		processEventForWindow( &event );

	// In SDL3, drop event data is managed by SDL, do not free
}

}}}} // namespace EE::Window::Backend::SDL3

#endif
