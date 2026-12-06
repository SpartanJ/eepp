#include <eepp/window/backend/SDL2/base.hpp>
#include <eepp/window/idleprivate.hpp>

#ifdef EE_BACKEND_SDL2

#include <eepp/window/backend/SDL2/cursormanagersdl2.hpp>
#include <eepp/window/backend/SDL2/displaymanagersdl2.hpp>
#include <eepp/window/backend/SDL2/inputsdl2.hpp>
#include <eepp/window/backend/SDL2/joystickmanagersdl2.hpp>
#include <eepp/window/backend/SDL2/windowsdl2.hpp>
#include <eepp/window/draganddrop/dragaccess.hpp>
#include <eepp/window/draganddrop/dragmanager.hpp>
#include <eepp/window/draganddrop/x11draganddrop.hpp>
#include <eepp/window/engine.hpp>
#include <limits>

#if defined( EE_HAS_X11_DRAG_SOURCE ) && defined( SDL_VIDEO_DRIVER_X11 )
#include <eepp/window/backend/SDL2/syswm.hpp>
#endif

namespace EE { namespace Window { namespace Backend { namespace SDL2 {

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

InputSDL::InputSDL( EE::Window::Window* window ) :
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

// SDL_WaitEventTimeout() in every SDL2 release (the fix in SDL 3.4.22 was not backported) can
// miss an event pushed from another thread just before it blocks (it checks the queue, then
// registers the window to wake), and sleep with the event queued. Waiting in slices bounds the
// delay: each wait checks the queue first.
static Time lostWakeUpSlice() {
	return Milliseconds( 250 );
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
			if ( SDLEvent.type != SDL_FIRSTEVENT )
				mQueuedEvents.emplace_back( SDLEvent );
			return;
		}
		if ( slice == Time::Zero )
			return;
	}
}

bool InputSDL::wakeUpEventLoop() {
	SDL_Event event{};
	event.type = SDL_USEREVENT;
	event.user.data1 = &WakeEventMarker;
	return SDL_PushEvent( &event ) == 1;
}

bool InputSDL::grabInput() {
	return ( SDL_GetWindowGrab( static_cast<WindowSDL*>( mWindow )->getSDLWindow() ) == SDL_TRUE )
			   ? true
			   : false;
}

void InputSDL::grabInput( const bool& Grab ) {
	SDL_SetWindowGrab( static_cast<WindowSDL*>( mWindow )->getSDLWindow(),
					   Grab ? SDL_TRUE : SDL_FALSE );
}

void InputSDL::injectMousePos( const Uint16& x, const Uint16& y ) {
	SDL_WarpMouseInWindow( reinterpret_cast<WindowSDL*>( mWindow )->getSDLWindow(), x, y );
}

Vector2i InputSDL::queryMousePos() {
	Vector2i mousePos;
	Vector2i tempMouse;
	Vector2i tempWinPos;
	Rect bordersSize;
	SDL_Window* sdlw = reinterpret_cast<WindowSDL*>( mWindow )->getSDLWindow();
	SDL_GetGlobalMouseState( &tempMouse.x, &tempMouse.y );
	SDL_GetWindowPosition( sdlw, &tempWinPos.x, &tempWinPos.y );
	// Since an unknown version the window position includes the margin from the border size.
	// So we don't need to compute that manually.
	/*SDL_GetWindowBordersSize( sdlw, &bordersSize.Top, &bordersSize.Left, &bordersSize.Bottom,
							  &bordersSize.Right );*/
	mousePos.x = (int)tempMouse.x - tempWinPos.x /* - bordersSize.Left*/;
	mousePos.y = (int)tempMouse.y - tempWinPos.y /* - bordersSize.Top*/;
	return mousePos;
}

void InputSDL::captureMouse( const bool& capture ) {
	if ( SDL_CaptureMouse( capture ? SDL_TRUE : SDL_FALSE ) == 0 )
		mMouseCaptureRequested = capture;
}

bool InputSDL::acquireNativeDragCapture() {
	if ( SDL_GetMouseFocus() != static_cast<WindowSDL*>( mWindow )->getSDLWindow() )
		return false;
	return SDL_CaptureMouse( SDL_TRUE ) == 0;
}

void InputSDL::restoreNativeDragCapture() {
	SDL_CaptureMouse( mMouseCaptureRequested ? SDL_TRUE : SDL_FALSE );
}

void InputSDL::resetNativeDragInput() {
	// OLE owns dispatch during its modal loop. Synchronize SDL, then remove only this source's
	// queued mouse gesture events; other windows, keyboard, wheel and drop events are preserved.
	SDL_PumpEvents();
	Uint32 windowId = mWindow->getWindowID();
	SDL_FilterEvents(
		[]( void* id, SDL_Event* event ) -> int {
			if ( event->type == SDL_MOUSEMOTION )
				return event->motion.windowID != *static_cast<Uint32*>( id );
			if ( event->type == SDL_MOUSEBUTTONDOWN || event->type == SDL_MOUSEBUTTONUP ) {
				return event->button.windowID != *static_cast<Uint32*>( id ) ||
					   event->button.button != SDL_BUTTON_LEFT;
			}
			return 1;
		},
		&windowId );
	Input::resetNativeDragInput();
}

bool InputSDL::isMouseCaptured() const {
	return SDL_GetWindowFlags( reinterpret_cast<WindowSDL*>( mWindow )->getSDLWindow() ) &
		   SDL_WINDOW_MOUSE_CAPTURE;
}

bool InputSDL::pushEvent( const InputEvent& event ) {
	if ( event.Type != InputEvent::MouseWheel )
		return Input::pushEvent( event );

	SDL_Event sdlEvent{};
	sdlEvent.type = SDL_MOUSEWHEEL;
	sdlEvent.wheel.windowID = event.WinID;
	sdlEvent.wheel.x = static_cast<Sint32>( event.wheel.x );
	sdlEvent.wheel.y = static_cast<Sint32>( event.wheel.y );
	sdlEvent.wheel.direction = event.wheel.direction == InputEvent::WheelEvent::Normal
								   ? SDL_MOUSEWHEEL_NORMAL
								   : SDL_MOUSEWHEEL_FLIPPED;
#if SDL_VERSION_ATLEAST( 2, 0, 18 )
	sdlEvent.wheel.preciseX = event.wheel.x;
	sdlEvent.wheel.preciseY = event.wheel.y;
#endif
	sendEvent( sdlEvent );
	return true;
}

std::string InputSDL::getKeyName( const Keycode& keyCode ) const {
	return std::string( SDL_GetKeyName( keyCode ) );
}

Keycode InputSDL::getKeyFromName( const std::string& keycode ) const {
	return (Keycode)SDL_GetKeyFromName( keycode.c_str() );
}

std::string InputSDL::getScancodeName( const Scancode& scancode ) const {
	return SDL_GetScancodeName( (SDL_Scancode)scancode );
}

Scancode InputSDL::getScancodeFromName( const std::string& scancode ) const {
	return (Scancode)SDL_GetScancodeFromName( scancode.c_str() );
}

Keycode InputSDL::getKeyFromScancode( const Scancode& scancode ) const {
	return (Keycode)SDL_GetKeyFromScancode( (SDL_Scancode)scancode );
}

Scancode InputSDL::getScancodeFromKey( const Keycode& scancode ) const {
	return (Scancode)SDL_GetScancodeFromKey( (SDL_Keycode)scancode );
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
	if ( SDLEvent.type == SDL_USEREVENT && SDLEvent.user.data1 == &WakeEventMarker ) {
		Private::wakeEventConsumed();
		return;
	}

	InputEvent event;
	switch ( SDLEvent.type ) {
#if SDL_VERSION_ATLEAST( 2, 0, 9 )
		case SDL_DISPLAYEVENT:
			static_cast<DisplayManagerSDL2*>( Engine::instance()->getDisplayManager() )
				->invalidateDisplayMetrics();
			onDisplayTopologyChange();
			return;
#endif
		case SDL_WINDOWEVENT: {
			switch ( SDLEvent.window.event ) {
#if SDL_VERSION_ATLEAST( 2, 0, 18 )
				case SDL_WINDOWEVENT_DISPLAY_CHANGED: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowDisplayChanged;
					break;
				}
#endif
				case SDL_WINDOWEVENT_RESIZED: {
					event.Type = InputEvent::VideoResize;
					event.WinID = SDLEvent.window.windowID;
					const Float eventWindowScale =
						getEventWindowScale( mWindow, SDLEvent.window.windowID );
					if ( SDLEvent.window.windowID == mWindow->getWindowID() )
						mDPIScale = eventWindowScale;
					event.resize.w = SDLEvent.window.data1 * eventWindowScale;
					event.resize.h = SDLEvent.window.data2 * eventWindowScale;
					break;
				}
				case SDL_WINDOWEVENT_HIT_TEST: {
					event.Type = InputEvent::Window;
					event.WinID = SDLEvent.window.windowID;
					event.window.gain = 1;
					event.window.type = InputEvent::WindowHitTest;
					break;
				}
				case SDL_WINDOWEVENT_TAKE_FOCUS: {
					event.Type = InputEvent::VideoExpose;
					event.WinID = SDLEvent.window.windowID;
					event.expose.type = event.Type;
					break;
				}
				case SDL_WINDOWEVENT_CLOSE: {
					event.Type = InputEvent::Window;
					event.window.gain = 0;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowClose;
					break;
				}
				case SDL_WINDOWEVENT_SIZE_CHANGED: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowSizeChanged;
					break;
				}
				case SDL_WINDOWEVENT_MAXIMIZED: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowMaximized;
					break;
				}
				case SDL_WINDOWEVENT_EXPOSED: {
					event.Type = InputEvent::VideoExpose;
					event.WinID = SDLEvent.window.windowID;
					event.expose.type = event.Type;
					break;
				}
				case SDL_WINDOWEVENT_MOVED: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowMoved;
					break;
				}
				case SDL_WINDOWEVENT_SHOWN: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowShown;
					break;
				}
				case SDL_WINDOWEVENT_HIDDEN: {
					event.Type = InputEvent::Window;
					event.window.gain = 0;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowHidden;
					break;
				}
				case SDL_WINDOWEVENT_MINIMIZED: {
					event.Type = InputEvent::Window;
					event.window.gain = 0;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowMinimized;
					break;
				}
				case SDL_WINDOWEVENT_RESTORED: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.window.type = InputEvent::WindowRestored;
					break;
				}
				case SDL_WINDOWEVENT_ENTER: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowMouseEnter;
					break;
				}
				case SDL_WINDOWEVENT_LEAVE: {
					event.Type = InputEvent::Window;
					event.window.gain = 0;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowMouseLeave;
					break;
				}
				case SDL_WINDOWEVENT_FOCUS_GAINED: {
					event.Type = InputEvent::Window;
					event.window.gain = 1;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowKeyboardFocusGain;
					break;
				}
				case SDL_WINDOWEVENT_FOCUS_LOST: {
					event.Type = InputEvent::Window;
					event.window.gain = 0;
					event.WinID = SDLEvent.window.windowID;
					event.window.type = InputEvent::WindowKeyboardFocusLost;
					break;
				}
			}

			break;
		}
		case SDL_TEXTINPUT: {
			String txt = String::fromUtf8( std::string_view{ SDLEvent.text.text } );
			if ( txt.empty() )
				break;
			event.Type = InputEvent::TextInput;
			event.text.timestamp = SDLEvent.text.timestamp;
			event.WinID = SDLEvent.text.windowID;
			for ( const auto& character : txt ) {
				event.text.text = character;
				processEventForWindow( &event );
			}
			event.Type = InputEvent::NoEvent;
			break;
		}
		case SDL_TEXTEDITING: {
			event.Type = InputEvent::TextEditing;
			event.textediting.text = SDLEvent.edit.text;
			event.textediting.start = SDLEvent.edit.start;
			event.textediting.length = SDLEvent.edit.length;
			event.WinID = SDLEvent.edit.windowID;
			break;
		}
#if SDL_VERSION_ATLEAST( 2, 0, 22 )
		case SDL_TEXTEDITING_EXT: {
			event.Type = InputEvent::TextEditing;
			event.textediting.text = SDLEvent.editExt.text;
			event.textediting.start = SDLEvent.editExt.start;
			event.textediting.length = SDLEvent.editExt.length;
			event.WinID = SDLEvent.editExt.windowID;
			break;
		}
#endif
		case SDL_KEYDOWN: {
			event.Type = InputEvent::KeyDown;
			event.key.state = SDLEvent.key.state;
			event.key.repeat = SDLEvent.key.repeat;
			event.key.which = SDLEvent.key.windowID;
			event.key.keysym.sym = (Keycode)SDLEvent.key.keysym.sym;
			event.key.keysym.scancode = (Scancode)SDLEvent.key.keysym.scancode;
			event.key.keysym.mod = SDLEvent.key.keysym.mod;
			event.key.keysym.unicode = 0;
			event.WinID = SDLEvent.key.windowID;
			break;
		}
		case SDL_KEYUP: {
			event.Type = InputEvent::KeyUp;
			event.key.state = SDLEvent.key.state;
			event.key.repeat = 0;
			event.key.which = SDLEvent.key.windowID;
			event.key.keysym.sym = (Keycode)SDLEvent.key.keysym.sym;
			event.key.keysym.scancode = (Scancode)SDLEvent.key.keysym.scancode;
			event.key.keysym.mod = SDLEvent.key.keysym.mod;
			event.key.keysym.unicode = 0;
			event.WinID = SDLEvent.key.windowID;
			break;
		}
		case SDL_MOUSEMOTION: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.motion.windowID );
			event.Type = InputEvent::MouseMotion;
			event.motion.which = SDLEvent.motion.windowID;
			event.motion.state = SDLEvent.motion.state;
			event.motion.x = SDLEvent.motion.x * eventWindowScale;
			event.motion.y = SDLEvent.motion.y * eventWindowScale;
			event.motion.xrel = SDLEvent.motion.xrel * eventWindowScale;
			event.motion.yrel = SDLEvent.motion.yrel * eventWindowScale;
			event.WinID = SDLEvent.motion.windowID;
			break;
		}
		case SDL_MOUSEBUTTONDOWN: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.button.windowID );
			event.Type = InputEvent::MouseButtonDown;
			event.button.button = SDLEvent.button.button;
			event.button.which = SDLEvent.button.windowID;
			event.button.state = SDLEvent.button.state;
			event.button.x = static_cast<Int16>( SDLEvent.button.x * eventWindowScale );
			event.button.y = static_cast<Int16>( SDLEvent.button.y * eventWindowScale );
			event.WinID = SDLEvent.button.windowID;
			break;
		}
		case SDL_MOUSEBUTTONUP: {
			const Float eventWindowScale = getEventWindowScale( mWindow, SDLEvent.button.windowID );
			event.Type = InputEvent::MouseButtonUp;
			event.button.button = SDLEvent.button.button;
			event.button.which = SDLEvent.button.windowID;
			event.button.state = SDLEvent.button.state;
			event.button.x = static_cast<Int16>( SDLEvent.button.x * eventWindowScale );
			event.button.y = static_cast<Int16>( SDLEvent.button.y * eventWindowScale );
			event.WinID = SDLEvent.button.windowID;
			break;
		}
		case SDL_MOUSEWHEEL: {
#if SDL_VERSION_ATLEAST( 2, 0, 18 )
			if ( SDLEvent.wheel.preciseX == 0.f && SDLEvent.wheel.preciseY == 0.f )
				return;
#else
			if ( SDLEvent.wheel.x == 0 && SDLEvent.wheel.y == 0 )
				return;
#endif
			event.WinID = SDLEvent.wheel.windowID;
			Uint8 button;
			int x, y;

			// Legacy buttons require whole ticks; fractional movement still reaches MouseWheel.
			if ( SDLEvent.wheel.y != 0 || SDLEvent.wheel.x != 0 ) {
#if SDL_VERSION_ATLEAST( 2, 26, 0 )
				x = SDLEvent.wheel.mouseX;
				y = SDLEvent.wheel.mouseY;
#else
				SDL_GetMouseState( &x, &y );
#endif
				const Float eventWindowScale =
					getEventWindowScale( mWindow, SDLEvent.wheel.windowID );

				if ( SDLEvent.wheel.y > 0 ) {
					button = EE_BUTTON_WHEELUP;
				} else if ( SDLEvent.wheel.y < 0 ) {
					button = EE_BUTTON_WHEELDOWN;
				} else if ( SDLEvent.wheel.x > 0 ) {
					button = EE_BUTTON_WHEELRIGHT;
				} else if ( SDLEvent.wheel.x < 0 ) {
					button = EE_BUTTON_WHEELLEFT;
				} else {
					return;
				}

				event.button.button = button;
				event.button.x = static_cast<Int16>( x * eventWindowScale );
				event.button.y = static_cast<Int16>( y * eventWindowScale );
				event.button.which = SDLEvent.wheel.windowID;

				event.Type = InputEvent::MouseButtonDown;
				event.button.state = 1;
				processEventForWindow( &event );

				event.Type = InputEvent::MouseButtonUp;
				event.button.state = 0;
				processEventForWindow( &event );
			}

			event.Type = InputEvent::MouseWheel;
			event.wheel.which = SDLEvent.wheel.which;
			event.wheel.direction = SDLEvent.wheel.direction == SDL_MOUSEWHEEL_NORMAL
										? InputEvent::WheelEvent::Normal
										: InputEvent::WheelEvent::Flipped;

#if SDL_VERSION_ATLEAST( 2, 0, 18 )
			event.wheel.x = SDLEvent.wheel.preciseX;
			event.wheel.y = SDLEvent.wheel.preciseY;
#else
			event.wheel.x = SDLEvent.wheel.x;
			event.wheel.y = SDLEvent.wheel.y;
#endif
			break;
		}
		case SDL_FINGERMOTION: {
			event.Type = InputEvent::FingerMotion;
			event.finger.timestamp = SDLEvent.tfinger.timestamp;
			event.finger.touchId = SDLEvent.tfinger.touchId;
			event.finger.fingerId = SDLEvent.tfinger.fingerId;
			event.finger.x = SDLEvent.tfinger.x;
			event.finger.y = SDLEvent.tfinger.y;
			event.finger.dx = SDLEvent.tfinger.dx;
			event.finger.dy = SDLEvent.tfinger.dy;
			event.finger.pressure = SDLEvent.tfinger.pressure;
#if SDL_VERSION_ATLEAST( 2, 0, 12 )
			event.WinID = SDLEvent.tfinger.windowID;
#endif
			break;
		}
		case SDL_FINGERDOWN: {
			event.Type = InputEvent::FingerDown;
			event.finger.timestamp = SDLEvent.tfinger.timestamp;
			event.finger.touchId = SDLEvent.tfinger.touchId;
			event.finger.fingerId = SDLEvent.tfinger.fingerId;
			event.finger.x = SDLEvent.tfinger.x;
			event.finger.y = SDLEvent.tfinger.y;
			event.finger.dx = SDLEvent.tfinger.dx;
			event.finger.dy = SDLEvent.tfinger.dy;
			event.finger.pressure = SDLEvent.tfinger.pressure;
#if SDL_VERSION_ATLEAST( 2, 0, 12 )
			event.WinID = SDLEvent.tfinger.windowID;
#endif
			break;
		}
		case SDL_FINGERUP: {
			event.Type = InputEvent::FingerUp;
			event.finger.timestamp = SDLEvent.tfinger.timestamp;
			event.finger.touchId = SDLEvent.tfinger.touchId;
			event.finger.fingerId = SDLEvent.tfinger.fingerId;
			event.finger.x = SDLEvent.tfinger.x;
			event.finger.y = SDLEvent.tfinger.y;
			event.finger.dx = SDLEvent.tfinger.dx;
			event.finger.dy = SDLEvent.tfinger.dy;
			event.finger.pressure = SDLEvent.tfinger.pressure;
#if SDL_VERSION_ATLEAST( 2, 0, 12 )
			event.WinID = SDLEvent.tfinger.windowID;
#endif
			break;
		}
		case SDL_JOYAXISMOTION: {
			event.Type = InputEvent::JoyAxisMotion;
			event.jaxis.which = SDLEvent.jaxis.which;
			event.jaxis.axis = SDLEvent.jaxis.axis;
			event.jaxis.value = SDLEvent.jaxis.value;
			break;
		}
		case SDL_JOYBALLMOTION: {
			event.Type = InputEvent::JoyBallMotion;
			event.jball.which = SDLEvent.jball.which;
			event.jball.ball = SDLEvent.jball.ball;
			event.jball.xrel = SDLEvent.jball.xrel;
			event.jball.yrel = SDLEvent.jball.yrel;
			break;
		}
		case SDL_JOYHATMOTION: {
			event.Type = InputEvent::JoyHatMotion;
			event.jhat.which = SDLEvent.jhat.which;
			event.jhat.value = SDLEvent.jhat.value;
			event.jhat.hat = SDLEvent.jhat.hat;
			break;
		}
		case SDL_JOYBUTTONDOWN: {
			event.Type = InputEvent::JoyButtonDown;
			event.jbutton.which = SDLEvent.jbutton.which;
			event.jbutton.state = SDLEvent.jbutton.state;
			event.jbutton.button = SDLEvent.jbutton.button;
			break;
		}
		case SDL_JOYBUTTONUP: {
			event.Type = InputEvent::JoyButtonUp;
			event.jbutton.which = SDLEvent.jbutton.which;
			event.jbutton.state = SDLEvent.jbutton.state;
			event.jbutton.button = SDLEvent.jbutton.button;
			break;
		}
		case SDL_QUIT: {
			event.Type = InputEvent::Quit;
			event.quit.type = event.Type;
			break;
		}
		case SDL_SYSWMEVENT: {
#if defined( EE_HAS_X11_DRAG_SOURCE ) && defined( SDL_VIDEO_DRIVER_X11 )
			if ( SDLEvent.syswm.msg && SDLEvent.syswm.msg->subsystem == SDL_SYSWM_X11 )
				Private::DragManager::handleEvent( &SDLEvent.syswm.msg->msg.x11.event );
#endif
			event.Type = InputEvent::SysWM;
			event.syswm.msg = (InputEvent::SysWMmsg*)SDLEvent.syswm.msg;
			break;
		}
		case SDL_CLIPBOARDUPDATE: {
			event.Type = InputEvent::ClipboardChanged;
			event.clipboard.owner = InputEvent::ClipboardOwner::Unknown;
			event.WinID = 0;
			break;
		}
		case SDL_DROPFILE: {
			event.Type = InputEvent::FileDropped;
			event.file.file = SDLEvent.drop.file;
			event.file.hasPosition = false;
			event.file.x = event.file.y = 0;
			event.WinID = SDLEvent.drop.windowID;
#if EE_PLATFORM == EE_PLATFORM_MACOS
			// AppKit owns pointer dispatch during a native drag. SDL2 has no drop coordinates,
			// and its cached mouse position can still be at the start of the gesture.
			auto* target = Engine::instance()->getWindowID( event.WinID );
			if ( !target )
				target = mWindow;
			const Vector2f position =
				target->getInput()->queryMousePos().asFloat() * target->getScale();
			event.file.x = position.x;
			event.file.y = position.y;
			event.file.hasPosition = true;
#endif
			break;
		}
		case SDL_DROPTEXT: {
			event.Type = InputEvent::TextDropped;
			event.textdrop.text = SDLEvent.drop.file;
			event.WinID = SDLEvent.drop.windowID;
			break;
		}
		default: {
			if ( SDLEvent.type >= SDL_USEREVENT && SDLEvent.type < SDL_LASTEVENT ) {
				event.Type = InputEvent::EventUser + SDLEvent.type - SDL_USEREVENT;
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

	if ( InputEvent::FileDropped == event.Type || InputEvent::TextDropped == event.Type )
		SDL_free( SDLEvent.drop.file );

#if SDL_VERSION_ATLEAST( 2, 0, 22 )
	if ( InputEvent::TextEditing == event.Type && SDL_TEXTEDITING_EXT == SDLEvent.type )
		SDL_free( SDLEvent.editExt.text );
#endif
}

}}}} // namespace EE::Window::Backend::SDL2

#endif
