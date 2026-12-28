#include <eepp/window/backend/SDL2/base.hpp>

#ifdef EE_BACKEND_SDL2

#include <algorithm>
#include <cmath>
#include <cstring>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/shaderprogramregistry.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/window/backend/SDL2/backendsdl2.hpp>
#include <eepp/window/backend/SDL2/clipboardsdl2.hpp>
#include <eepp/window/backend/SDL2/cursormanagersdl2.hpp>
#include <eepp/window/backend/SDL2/dragpreviewsdl2.hpp>
#include <eepp/window/backend/SDL2/inputsdl2.hpp>
#include <eepp/window/backend/SDL2/syswm.hpp>
#include <eepp/window/backend/SDL2/windowsdl2.hpp>
#include <eepp/window/backend/SDL2/wminfo.hpp>
#include <eepp/window/backend/backendhelper.hpp>
#include <eepp/window/draganddrop/dragmanager.hpp>
#include <eepp/window/draganddrop/waylanddraganddrop.hpp>
#include <eepp/window/draganddrop/x11draganddrop.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/platform/x11windowplacement.hpp>
#include <eepp/window/runtime.hpp>
#include <eepp/window/terminal/terminalruntime.hpp>
#include <utility>

#if EE_PLATFORM == EE_PLATFORM_MACOS
#include <eepp/window/draganddrop/cocoadraganddrop.hpp>
#include <eepp/window/platform/macos/windowposition.hpp>
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN || defined( EE_X11_PLATFORM )
#include <eepp/window/backend/SDL2/displaymanagersdl2.hpp>
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN
#include <eepp/window/draganddrop/win32draganddrop.hpp>
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	defined( EE_X11_PLATFORM ) || EE_PLATFORM == EE_PLATFORM_IOS ||       \
	EE_PLATFORM == EE_PLATFORM_ANDROID || EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
#define SDL2_THREADED_GLCONTEXT
#endif

// Desktop platforms give the worker context its own hidden 1x1 window. Mobile and web keep it on
// the main window: they support a single window (or canvas).
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || defined( EE_X11_PLATFORM )
#define SDL2_WORKER_GL_WINDOW
#endif

namespace EE { namespace Window { namespace Backend { namespace SDL2 {

NativeWindowContext WindowSDL::getNativeDragContext() {
	auto context = Window::getNativeDragContext();
	if ( !canUseNativeDrag() || !mSDLWindow )
		return context;
	const char* driver = SDL_GetCurrentVideoDriver();
	if ( !driver )
		return context;
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	defined( EE_HAS_X11_DRAG_SOURCE ) || defined( EE_HAS_WAYLAND_DRAG_SOURCE )
	SDL_SysWMinfo info{};
	SDL_VERSION( &info.version );
	if ( !SDL_GetWindowWMInfo( mSDLWindow, &info ) )
		return context;
	switch ( info.subsystem ) {
#ifdef SDL_VIDEO_DRIVER_X11
		case SDL_SYSWM_X11:
			if ( std::strcmp( driver, "x11" ) == 0 && info.info.x11.display &&
				 info.info.x11.window ) {
				context.handles.x11 = { info.info.x11.display, info.info.x11.window };
				context.kind = NativeWindowContext::Kind::X11;
			}
			break;
#endif
#ifdef SDL_VIDEO_DRIVER_WAYLAND
		case SDL_SYSWM_WAYLAND:
			if ( std::strcmp( driver, "wayland" ) == 0 && info.info.wl.display &&
				 info.info.wl.surface ) {
				context.handles.wayland = { info.info.wl.display, info.info.wl.surface };
				context.kind = NativeWindowContext::Kind::Wayland;
			}
			break;
#endif
#ifdef SDL_VIDEO_DRIVER_WINDOWS
		case SDL_SYSWM_WINDOWS:
			context.handles.window = info.info.win.window;
			context.kind = NativeWindowContext::Kind::Win32;
			break;
#endif
#ifdef SDL_VIDEO_DRIVER_COCOA
		case SDL_SYSWM_COCOA:
			context.handles.window = info.info.cocoa.window;
			context.kind = NativeWindowContext::Kind::Cocoa;
			break;
#endif
		default:
			break;
	}
#endif
	return context;
}

bool WindowSDL::isNativeFileTargetSupported() const {
	if ( !canUseNativeDrag() || !mSDLWindow )
		return false;
	const char* driver = SDL_GetCurrentVideoDriver();
	return driver && ( std::strcmp( driver, "x11" ) == 0 || std::strcmp( driver, "wayland" ) == 0 ||
					   std::strcmp( driver, "windows" ) == 0 ||
					   std::strcmp( driver, "cocoa" ) == 0 || std::strcmp( driver, "haiku" ) == 0 );
}

namespace {
#ifdef EE_HAS_X11_DRAG_SOURCE
// Process-global SDL state; DragManager enforces a single active session and owning window.
bool nativeDragEventsEnabled = false;
Uint8 previousNativeDragEventState = SDL_DISABLE;
#endif
} // namespace

void WindowSDL::initializeNativeDragEvents() {
#ifdef EE_HAS_X11_DRAG_SOURCE
	const char* driver = SDL_GetCurrentVideoDriver();
	if ( nativeDragEventsEnabled || !canUseNativeDrag() || !driver ||
		 std::strcmp( driver, "x11" ) != 0 )
		return;
	nativeDragEventsEnabled = true;
	previousNativeDragEventState = SDL_EventState( SDL_SYSWMEVENT, SDL_ENABLE );
#endif
}

void WindowSDL::shutdownNativeDragEvents() {
#ifdef EE_HAS_X11_DRAG_SOURCE
	if ( !nativeDragEventsEnabled )
		return;
	nativeDragEventsEnabled = false;
	SDL_EventState( SDL_SYSWMEVENT, previousNativeDragEventState );
#endif
}

Private::NativeDragPreview* WindowSDL::createNativeDragPreview( const DragOffer& offer,
																bool manageCursor ) {
	return DragPreviewSDL::create( this, mSDLWindow, offer, manageCursor );
}

WindowSDL::WindowSDL( WindowSettings Settings, ContextSettings Context ) :
	Window( Settings, Context, eeNew( ClipboardSDL, ( this ) ), eeNew( InputSDL, ( this ) ),
			eeNew( CursorManagerSDL, ( this ) ) ),
	mSDLWindow( nullptr ),
	mGLContext( nullptr ),
	mGLContextThread( nullptr )
#ifdef EE_USE_WMINFO
	,
	mWMinfo( nullptr )
#endif
{
	create( Settings, Context );
}

WindowSDL::~WindowSDL() {
	shutdownRuntimeRenderTarget();
	destroySDLResources();
}

void WindowSDL::destroySDLResources() {
	cancelPendingHide();
	Private::DragManager::invalidateWindow( this );
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( mSDLWindow )
		Private::Win32DragAndDrop::detachWindow( getWindowHandler() );
#endif
#ifdef EE_HAS_WAYLAND_DRAG_SOURCE
	Private::WaylandDragAndDrop::detachWindow( *this );
#endif
	if ( nullptr != mGLContext ) {
		SDL_GL_DeleteContext( mGLContext );
		mGLContext = nullptr;
	}

	if ( nullptr != mGLContextThread ) {
		SDL_GL_DeleteContext( mGLContextThread );
		mGLContextThread = nullptr;
	}

#ifdef EE_USE_WMINFO
	eeSAFE_DELETE( mWMinfo );
#endif

	if ( mSDLWindowThread ) {
		SDL_DestroyWindow( mSDLWindowThread );
		mSDLWindowThread = nullptr;
	}

	if ( nullptr != mSDLWindow ) {
		SDL_DestroyWindow( mSDLWindow );
		mSDLWindow = nullptr;
	}

#if defined( EE_X11_PLATFORM )
	Backend::BackendHelper::hideOSK();
#endif
}

bool WindowSDL::create( WindowSettings Settings, ContextSettings Context ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	DisplayManagerSDL2::setDPIAwareness();
#endif

	if ( mWindow.Created )
		return false;

	mWindow.WindowConfig = Settings;
	mWindow.ContextConfig = Context;

#if defined( EE_X11_PLATFORM )
	// Unmapped GLX windows do not provide reliable front-buffer storage. Keep hidden windows
	// double-buffered so rendering and readback use the drawable's back buffer.
	if ( mWindow.WindowConfig.Style & WindowStyle::Hidden )
		mWindow.ContextConfig.DoubleBuffering = true;
#endif

	if ( !WindowBackendSDL2::initVideo() ) {
		Log::error( "Unable to initialize SDL: %s", SDL_GetError() );

		logFailureInit( "WindowSDL", getVersion() );

		return false;
	}

	SDL_DisplayMode dpm;
	SDL_GetDesktopDisplayMode( 0, &dpm );

	mWindow.DesktopResolution = Sizei( dpm.w, dpm.h );

#if EE_PLATFORM == EE_PLATFORM_ANDROID
	mWindow.WindowConfig.Style = WindowStyle::Fullscreen | WindowStyle::UseDesktopResolution;
#endif

	if ( mWindow.WindowConfig.Style & WindowStyle::UseDesktopResolution ) {
		mWindow.WindowConfig.Width = mWindow.DesktopResolution.getWidth();
		mWindow.WindowConfig.Height = mWindow.DesktopResolution.getHeight();
	}

	mWindow.Flags = SDL_WINDOW_OPENGL |
					( ( mWindow.WindowConfig.Style & WindowStyle::Hidden ) ? SDL_WINDOW_HIDDEN
																		   : SDL_WINDOW_SHOWN ) |
					( ( !mWindow.WindowConfig.DisableHiDPI ? SDL_WINDOW_ALLOW_HIGHDPI : 0 ) );

	if ( mWindow.WindowConfig.Style & WindowStyle::Resize ) {
		mWindow.Flags |= SDL_WINDOW_RESIZABLE;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::Borderless ) {
		mWindow.Flags |= SDL_WINDOW_BORDERLESS;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::Utility ) {
		mWindow.Flags |= SDL_WINDOW_UTILITY | SDL_WINDOW_SKIP_TASKBAR | SDL_WINDOW_ALWAYS_ON_TOP;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::NoFocus ) {
		// SDL2 has no focus flag: tooltip windows are the kind window managers never focus.
		mWindow.Flags = ( mWindow.Flags & ~SDL_WINDOW_UTILITY ) | SDL_WINDOW_TOOLTIP |
						SDL_WINDOW_SKIP_TASKBAR | SDL_WINDOW_ALWAYS_ON_TOP;
	}

	// SDL's attributes survive window creation; every window must select its own configuration.
	SDL_GL_ResetAttributes();
	setGLConfig();

	Uint32 tmpFlags = mWindow.Flags;

	if ( mWindow.WindowConfig.Style & WindowStyle::Fullscreen ) {
		tmpFlags |= SDL_WINDOW_FULLSCREEN;
	}

#if EE_PLATFORM != EE_PLATFORM_MACOS && EE_PLATFORM != EE_PLATFORM_IOS && \
	EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	if ( Settings.PixelDensity > 0 ) {
		mWindow.WindowConfig.Width *= mWindow.WindowConfig.PixelDensity;
		mWindow.WindowConfig.Height *= mWindow.WindowConfig.PixelDensity;
	}
#endif

#if EE_PLATFORM == EE_PLATFORM_ANDROID || EE_PLATFORM == EE_PLATFORM_IOS
	Log::notice( "Choosing GL Version from: %d", Context.Version );

	if ( GLv_default != Context.Version ) {
		if ( GLv_ES1 == Context.Version || GLv_2 == Context.Version ) {
			if ( GLv_2 == Context.Version )
				mWindow.ContextConfig.Version = GLv_ES1;

			Log::notice( "Starting GLES1" );

			SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 1 );
			SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 1 );
		} else {
			Log::notice( "Starting GLES2" );

			SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 2 );
			SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 0 );
		}
	} else {
#if defined( EE_GLES2 )
		Log::notice( "Starting GLES2 default" );

		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 2 );
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 0 );
#else
		Log::notice( "Starting GLES1 default" );

		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 1 );
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 1 );
#endif
	}
#else
	if ( GLv_3CP == Context.Version ) {
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE );
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, 3 );
		SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, 2 );
	}
#endif

	if ( Runtime::forceSoftwareRendering() )
		SDL_GL_SetAttribute( SDL_GL_ACCELERATED_VISUAL, 0 );

	// SDL's X11 show call waits for MapNotify. Native tooltip windows map directly, but
	// sdl2-compat ties them to the focused window. Use an independent utility window when
	// the runtime can map it directly. SDL2 added the override-redirect hint in 2.0.16.
	constexpr char overrideRedirect[] = "SDL_X11_FORCE_OVERRIDE_REDIRECT";
	bool setOverrideRedirect = false;
	if ( ( tmpFlags & SDL_WINDOW_TOOLTIP ) &&
		 std::strcmp( SDL_GetCurrentVideoDriver(), "x11" ) == 0 ) {
		SDL_version version;
		SDL_GetVersion( &version );
		if ( SDL_VERSIONNUM( version.major, version.minor, version.patch ) >=
			 SDL_VERSIONNUM( 2, 0, 16 ) ) {
			setOverrideRedirect =
				!SDL_GetHint( overrideRedirect ) && SDL_SetHint( overrideRedirect, "1" );
			if ( SDL_GetHintBoolean( overrideRedirect, SDL_FALSE ) )
				tmpFlags = ( tmpFlags & ~SDL_WINDOW_TOOLTIP ) | SDL_WINDOW_UTILITY;
		}
	}
	mSDLWindow = SDL_CreateWindow( mWindow.WindowConfig.Title.c_str(), SDL_WINDOWPOS_UNDEFINED,
								   SDL_WINDOWPOS_UNDEFINED, mWindow.WindowConfig.Width,
								   mWindow.WindowConfig.Height, tmpFlags );
	// SDL_ResetHint requires SDL 2.24.
	if ( setOverrideRedirect )
		SDL_SetHint( overrideRedirect, nullptr );

	if ( nullptr == mSDLWindow ) {
		Log::error( "Unable to create window: %s", SDL_GetError() );

		logFailureInit( "WindowSDL", getVersion() );

		return false;
	}

#if EE_PLATFORM == EE_PLATFORM_HAIKU
	// Haiku's SDL2 driver shows the window during creation even when SDL_WINDOW_HIDDEN was
	// requested. Transition it through SDL's visible state so SDL_HideWindow can reach the native
	// driver and restore the hidden context-host contract used by terminal mode and tests.
	if ( mWindow.WindowConfig.Style & WindowStyle::Hidden ) {
		SDL_ShowWindow( mSDLWindow );
		SDL_HideWindow( mSDLWindow );
	}
#endif

	// Sharing window contexts is independent from supporting an auxiliary context on a worker
	// thread. Platforms without threaded GL contexts still need shared object namespaces for
	// resources used by multiple native windows.
	SDL_GL_SetAttribute( SDL_GL_SHARE_WITH_CURRENT_CONTEXT,
						 mWindow.ContextConfig.SharedGLContext ? 1 : 0 );
#ifdef SDL2_THREADED_GLCONTEXT
	if ( mWindow.ContextConfig.SharedGLContext ) {
		// The worker gets its own hidden 1x1 drawable where windows are cheap. Bound to the main
		// window instead, the driver keeps the window's buffers alive for that context: Mesa holds
		// the color and depth-stencil buffers the window had when the context was created, through
		// every later resize. EGL also cannot bind one surface on two threads at once, so the
		// offscreen driver always needs it.
		const bool offscreen = std::strcmp( SDL_GetCurrentVideoDriver(), "offscreen" ) == 0;
#ifdef SDL2_WORKER_GL_WINDOW
		const bool ownDrawable = true;
#else
		const bool ownDrawable = offscreen;
#endif
		if ( ownDrawable ) {
			mSDLWindowThread = SDL_CreateWindow( "eepp worker context", SDL_WINDOWPOS_UNDEFINED,
												 SDL_WINDOWPOS_UNDEFINED, 1, 1,
												 SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN );
			if ( !mSDLWindowThread ) {
				Log::error( "Unable to create worker GL surface: %s", SDL_GetError() );
				if ( offscreen )
					return false;
			}
		}
		mGLContextThread = SDL_GL_CreateContext( mSDLWindowThread ? mSDLWindowThread : mSDLWindow );
	}
#endif
	mGLContext = SDL_GL_CreateContext( mSDLWindow );

	if ( nullptr == mGLContext
#ifdef SDL2_THREADED_GLCONTEXT
		 || ( mWindow.ContextConfig.SharedGLContext && nullptr == mGLContextThread )
#endif
	) {
		Log::error( "Unable to create context: %s", SDL_GetError() );

		logFailureInit( "WindowSDL", getVersion() );

		return false;
	}

	// In some platforms it will not create the desired window size, so we query the real window
	// size created
	int w, h;
	SDL_GL_GetDrawableSize( mSDLWindow, &w, &h );

	if ( w > 0 && h > 0 ) {
		// Terminal mode renders into a logical framebuffer of the terminal's pixel size, already
		// in WindowConfig; the hidden window only hosts the GL context. SDL sizes it in points,
		// so its drawable is that size times the display scale (2x on Retina), not the terminal's.
		if ( Runtime::mode() != RuntimeMode::Terminal ) {
			mWindow.WindowConfig.Width = w;
			mWindow.WindowConfig.Height = h;
		}
		mWindow.WindowSize = Sizei( mWindow.WindowConfig.Width, mWindow.WindowConfig.Height );
		mLastWindowedSize = mWindow.WindowSize;
	} else {
		Log::error( "Window failed to create!" );

		if ( nullptr != SDL_GetError() ) {
			Log::error( "SDL Error: %s", SDL_GetError() );
		}

		return false;
	}

	SDL_GL_SetSwapInterval( ( mWindow.ContextConfig.VSync ? 1 : 0 ) ); // VSync

	SDL_GL_MakeCurrent( mSDLWindow, mGLContext );

	queryFramebufferFormat();

	mID = SDL_GetWindowID( mSDLWindow );

#ifdef EE_USE_WMINFO
	mWMinfo = eeNew( WMInfo, ( mSDLWindow ) );
#if EE_PLATFORM == EE_PLATFORM_MACOS
	if ( mWindow.WindowConfig.Style & WindowStyle::Borderless )
		Private::WindowPosition::allowOffscreen( getWindowHandler() );
#endif
#endif

	if ( nullptr == Renderer::existsSingleton() ) {
		Renderer::createSingleton( mWindow.ContextConfig.Version );
		Renderer::instance()->init();
		if ( mWindow.ContextConfig.Multisamples > 0 )
			Renderer::instance()->multisample( true );
	}

	getMainContext();

	setTitle( mWindow.WindowConfig.Title );

	createView();

	setup2D( false );

	if ( !initializeRuntimeRenderTarget() )
		return false;

	mWindow.Created = true;

	if ( "" != mWindow.WindowConfig.Icon ) {
		setIcon( mWindow.WindowConfig.Icon );
	}

	/// Init the clipboard after the window creation
	static_cast<ClipboardSDL*>( mClipboard )->init();

	/// Init the input after the window creation
	static_cast<InputSDL*>( mInput )->init();

	mCursorManager->set( Cursor::SysArrow );

#if EE_PLATFORM == EE_PLATFORM_WIN
	Backend::BackendHelper::setUserTheme( (HWND)getWindowHandler() );
	if ( !Private::Win32DragAndDrop::attachWindow( getWindowHandler() ) )
		Log::warning( "Could not register the OLE file drop target" );
#endif

	if ( mWindow.WindowConfig.Style & WindowStyle::Hidden )
		SDL_HideWindow( mSDLWindow );

#ifdef EE_HAS_WAYLAND_DRAG_SOURCE
	Private::WaylandDragAndDrop::attachWindow( getNativeDragContext() );
#endif

#if EE_PLATFORM == EE_PLATFORM_MACOS
	Private::CocoaDragAndDrop::enableFileCopies( getNativeDragContext().handles.window );
#endif

	logSuccessfulInit( getVersion() );

	return true;
}

Uint32 WindowSDL::getWindowID() const {
	return mID;
}

void WindowSDL::makeCurrent() {
	SDL_GL_MakeCurrent( mSDLWindow, mGLContext );
}

void WindowSDL::close() {
	if ( !getDeferNativeResourceDestructionOnClose() )
		destroySDLResources();
	Window::close();
}

void WindowSDL::setCurrent() {
	makeCurrent();
}

bool WindowSDL::isThreadedGLContext() const {
#ifdef SDL2_THREADED_GLCONTEXT
	return mWindow.ContextConfig.SharedGLContext;
#else
	return false;
#endif
}

void WindowSDL::setGLContextThread() {
	mGLContextMutex.lock();
	if ( SDL_GL_MakeCurrent( mSDLWindowThread ? mSDLWindowThread : mSDLWindow, mGLContextThread ) !=
		 0 ) {
		Log::error( "Unable to bind worker GL context: %s", SDL_GetError() );
	}
}

void WindowSDL::unsetGLContextThread() {
	if ( SDL_GL_MakeCurrent( nullptr, nullptr ) != 0 )
		Log::error( "Unable to release worker GL context: %s", SDL_GetError() );
#if SDL_VERSION_ATLEAST( 2, 0, 16 )
	SDL_TLSCleanup();
#endif
	mGLContextMutex.unlock();
}

int WindowSDL::getCurrentDisplayIndex() const {
	int index = SDL_GetWindowDisplayIndex( mSDLWindow );

	if ( index < 0 ) {
		Log::error( SDL_GetError() );
		return 0;
	}

	return index;
}

std::string WindowSDL::getVersion() {
	SDL_version ver;

	SDL_GetVersion( &ver );

	return String::format( "SDL %d.%d.%d", ver.major, ver.minor, ver.patch );
}

static void setGLAttribute( SDL_GLattr attribute, int value, const char* name ) {
	if ( SDL_GL_SetAttribute( attribute, value ) != 0 )
		Log::warning( "Unable to request GL attribute %s=%d: %s", name, value, SDL_GetError() );
}

void WindowSDL::setGLConfig() {
	// Set every framebuffer attribute, zero included: SDL_GL_ResetAttributes() leaves a 16-bit
	// depth request behind, so skipping a zero size would not request "none".
	const auto& context = mWindow.ContextConfig;
	setGLAttribute( SDL_GL_DEPTH_SIZE, context.DepthBufferSize, "depth" );
	setGLAttribute( SDL_GL_STENCIL_SIZE, context.StencilBufferSize, "stencil" );
	setGLAttribute( SDL_GL_DOUBLEBUFFER, context.DoubleBuffering ? 1 : 0, "double buffer" );
	setGLAttribute( SDL_GL_MULTISAMPLEBUFFERS, context.Multisamples > 0 ? 1 : 0,
					"multisample buffers" );
	setGLAttribute( SDL_GL_MULTISAMPLESAMPLES, context.Multisamples, "multisample samples" );

	const int channelBits = mWindow.WindowConfig.BitsPerPixel == 16 ? 4 : 8;
	setGLAttribute( SDL_GL_RED_SIZE, channelBits, "red" );
	setGLAttribute( SDL_GL_GREEN_SIZE, channelBits, "green" );
	setGLAttribute( SDL_GL_BLUE_SIZE, channelBits, "blue" );
	setGLAttribute( SDL_GL_ALPHA_SIZE, channelBits, "alpha" );
}

void WindowSDL::queryFramebufferFormat() {
	// Requires the main context to be current: SDL answers from the bound default framebuffer.
	FramebufferFormat format;
	bool known = true;
	const auto query = [&known]( SDL_GLattr attribute ) -> Uint8 {
		int value = 0;
		if ( SDL_GL_GetAttribute( attribute, &value ) != 0 ) {
			known = false;
			return 0;
		}
		return static_cast<Uint8>( std::clamp( value, 0, 255 ) );
	};
	format.RedBits = query( SDL_GL_RED_SIZE );
	format.GreenBits = query( SDL_GL_GREEN_SIZE );
	format.BlueBits = query( SDL_GL_BLUE_SIZE );
	format.AlphaBits = query( SDL_GL_ALPHA_SIZE );
	format.DepthBits = query( SDL_GL_DEPTH_SIZE );
	format.StencilBits = query( SDL_GL_STENCIL_SIZE );
	format.Samples = query( SDL_GL_MULTISAMPLEBUFFERS ) ? query( SDL_GL_MULTISAMPLESAMPLES ) : 0;
	format.DoubleBuffered = query( SDL_GL_DOUBLEBUFFER ) != 0;
	format.Known = known;
	mWindow.Framebuffer = format;
}

void WindowSDL::toggleFullscreen() {
	if ( Runtime::forceHiddenWindows() )
		return;
	Log::info( "toggleFullscreen called: %s", isWindowed() ? "is windowed" : "is fullscreen" );

	if ( isWindowed() ) {
		mWinPos = getPosition();
		mWindow.Maximized = isMaximized();
	}

	SDL_SetWindowFullscreen( mSDLWindow, isWindowed() ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0 );

	BitOp::setBitFlagValue( &mWindow.WindowConfig.Style, WindowStyle::Fullscreen,
							isWindowed() ? 1 : 0 );

	getCursorManager()->reload();

	if ( isWindowed() ) {
		setPosition( mWinPos.x, mWinPos.y );

		if ( mWindow.Maximized )
			maximize();
	}
}

void WindowSDL::setTitle( const std::string& title ) {
	if ( mWindow.WindowConfig.Title != title ) {
		mWindow.WindowConfig.Title = title;

		SDL_SetWindowTitle( mSDLWindow, title.c_str() );
	}
}

bool WindowSDL::isActive() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	Uint32 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( ( flags & SDL_WINDOW_INPUT_FOCUS ) && ( flags & SDL_WINDOW_MOUSE_FOCUS ) );
}

bool WindowSDL::isVisible() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return true;
	Uint32 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( ( flags & SDL_WINDOW_SHOWN ) && !( flags & SDL_WINDOW_MINIMIZED ) );
}

bool WindowSDL::hasFocus() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	return 0 != ( SDL_GetWindowFlags( mSDLWindow ) &
				  ( SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS ) );
}

bool WindowSDL::hasInputFocus() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	return 0 != ( SDL_GetWindowFlags( mSDLWindow ) & ( SDL_WINDOW_INPUT_FOCUS ) );
}

bool WindowSDL::hasMouseFocus() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	return 0 != ( SDL_GetWindowFlags( mSDLWindow ) & ( SDL_WINDOW_MOUSE_FOCUS ) );
}

void WindowSDL::onWindowResize( Uint32 width, Uint32 height ) {
	if ( width == mWindow.WindowConfig.Width && height == mWindow.WindowConfig.Height )
		return;

	Log::debug( "onWindowResize: Width %d Height %d.", width, height );

	mWindow.WindowConfig.Width = width;
	mWindow.WindowConfig.Height = height;
	mWindow.WindowSize = Sizei( width, height );

	if ( isWindowed() )
		mLastWindowedSize = Sizei( width, height );

	mDefaultView.reset( Rectf( 0, 0, mWindow.WindowConfig.Width, mWindow.WindowConfig.Height ) );
	resizeRuntimeRenderTarget( width, height );

	setup2D( false );

	SDL_PumpEvents();

	SDL_FlushEvent( SDL_WINDOWEVENT );

	mCursorManager->reload();

	sendVideoResizeCb();
}

void WindowSDL::setSize( Uint32 width, Uint32 height, bool windowed ) {
	if ( Runtime::forceHiddenWindows() )
		windowed = true;
	if ( ( !width || !height ) ) {
		width = mWindow.DesktopResolution.getWidth();
		height = mWindow.DesktopResolution.getHeight();
	}

	int screenWidth = 0, screenHeight = 0;
	SDL_GetWindowSize( mSDLWindow, &screenWidth, &screenHeight );
	if ( this->isWindowed() == windowed && width == static_cast<Uint32>( screenWidth ) &&
		 height == static_cast<Uint32>( screenHeight ) )
		return;

	Log::debug( "Switching from %s to %s. Width: %d Height %d.",
				this->isWindowed() ? "windowed" : "fullscreen",
				windowed ? "windowed" : "fullscreen", width, height );

	Uint32 oldWidth = mWindow.WindowConfig.Width;
	Uint32 oldHeight = mWindow.WindowConfig.Height;

	if ( windowed ) {
		mWindow.WindowSize = Sizei( width, height );
	} else {
		mWindow.WindowSize = Sizei( oldWidth, oldHeight );
	}

	if ( isWindowed() && !windowed ) {
		mWinPos = getPosition();
	} else {
		SDL_SetWindowFullscreen( mSDLWindow, windowed ? 0 : SDL_WINDOW_FULLSCREEN );
	}

	SDL_SetWindowSize( mSDLWindow, width, height );

	if ( isWindowed() && !windowed ) {
		mWinPos = getPosition();

		setGLConfig();

		SDL_SetWindowFullscreen( mSDLWindow, windowed ? 0 : SDL_WINDOW_FULLSCREEN );
	}

	// The style still holds the previous mode: only leaving fullscreen restores the position.
	if ( !isWindowed() && windowed ) {
		setPosition( mWinPos.x, mWinPos.y );
	}

	BitOp::setBitFlagValue( &mWindow.WindowConfig.Style, WindowStyle::Fullscreen, !windowed );

	SDL_PumpEvents();

	// The public size is in screen coordinates; rendering and resize callbacks use backing
	// pixels. Query after pumping native changes, before discarding duplicate resize events.
	int pixelWidth = 0, pixelHeight = 0;
	SDL_GL_GetDrawableSize( mSDLWindow, &pixelWidth, &pixelHeight );
	if ( pixelWidth > 0 && pixelHeight > 0 ) {
		width = pixelWidth;
		height = pixelHeight;
	}
	mWindow.WindowConfig.Width = width;
	mWindow.WindowConfig.Height = height;
	if ( windowed ) {
		mWindow.WindowSize = Sizei( width, height );
		mLastWindowedSize = Sizei( width, height );
	}
	mDefaultView.reset( Rectf( 0, 0, width, height ) );
	resizeRuntimeRenderTarget( width, height );

	setup2D( false );

	SDL_FlushEvent( SDL_WINDOWEVENT );

	mCursorManager->reload();

	sendVideoResizeCb();
}

void WindowSDL::setMinimumSize( Uint32 width, Uint32 height ) {
	SDL_SetWindowMinimumSize( mSDLWindow, static_cast<int>( width ), static_cast<int>( height ) );
}

bool WindowSDL::setModalFor( Window* parent ) {
	auto* parentWindow = dynamic_cast<WindowSDL*>( parent );
	if ( nullptr == parentWindow )
		return false;
	return 0 == SDL_SetWindowModalFor( mSDLWindow, parentWindow->mSDLWindow );
}

void WindowSDL::swapBuffers() {
	SDL_GL_SwapWindow( mSDLWindow );
}

std::vector<DisplayMode> WindowSDL::getDisplayModes() const {
	std::vector<DisplayMode> result;

	int displays = SDL_GetNumVideoDisplays();

	for ( int x = 0; x < displays; x++ ) {
		int displayModes = SDL_GetNumDisplayModes( x );

		for ( int i = 0; i < displayModes; i++ ) {
			SDL_DisplayMode mode;
			SDL_GetDisplayMode( x, i, &mode );

			result.push_back( DisplayMode( mode.w, mode.h, mode.refresh_rate, x ) );
		}
	}

	return result;
}

void WindowSDL::setGamma( Float Red, Float Green, Float Blue ) {
	eeclamp( &Red, (Float)0.1f, (Float)10.0f );
	eeclamp( &Green, (Float)0.1f, (Float)10.0f );
	eeclamp( &Blue, (Float)0.1f, (Float)10.0f );

	Uint16 red_ramp[256];
	Uint16 green_ramp[256];
	Uint16 blue_ramp[256];

	SDL_CalculateGammaRamp( Red, red_ramp );

	if ( Green == Red ) {
		SDL_memcpy( green_ramp, red_ramp, sizeof( red_ramp ) );
	} else {
		SDL_CalculateGammaRamp( Green, green_ramp );
	}

	if ( Blue == Red ) {
		SDL_memcpy( blue_ramp, red_ramp, sizeof( red_ramp ) );
	} else if ( Blue == Green ) {
		SDL_memcpy( blue_ramp, green_ramp, sizeof( green_ramp ) );
	} else {
		SDL_CalculateGammaRamp( Blue, blue_ramp );
	}

	SDL_SetWindowGammaRamp( mSDLWindow, red_ramp, green_ramp, blue_ramp );
}

eeWindowHandle WindowSDL::getWindowHandler() const {
#ifdef EE_USE_WMINFO
	if ( nullptr != mWMinfo ) {
		return mWMinfo->getWindowHandler();
	}
#endif
	return 0;
}

bool WindowSDL::setIcon( const std::string& Path ) {
	int x, y, c;

	if ( !mWindow.Created ) {
		if ( Image::getInfo( Path.c_str(), &x, &y, &c ) ) {
			mWindow.WindowConfig.Icon = Path;

			return true;
		}

		return false;
	}

	Image Img( Path );

	if ( nullptr != Img.getPixelsPtr() ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( Img.getWidth() > 64 || Img.getHeight() > 64 ) {
			Img.resize( 64, 64 );
		}
#endif
		const Uint8* Ptr = Img.getPixelsPtr();
		x = Img.getWidth();
		y = Img.getHeight();
		c = Img.getChannels();

		if ( ( x % 8 ) == 0 && ( y % 8 ) == 0 ) {
			Uint32 rmask, gmask, bmask, amask;
#if SDL_BYTEORDER == SDL_BIG_ENDIAN
			rmask = 0xff000000;
			gmask = 0x00ff0000;
			bmask = 0x0000ff00;
			amask = 0x000000ff;
#else
			rmask = 0x000000ff;
			gmask = 0x0000ff00;
			bmask = 0x00ff0000;
			amask = 0xff000000;
#endif
			SDL_Surface* TempGlyphSheet =
				SDL_CreateRGBSurface( SDL_SWSURFACE, x, y, c * 8, rmask, gmask, bmask, amask );

			SDL_LockSurface( TempGlyphSheet );

			Uint32 ssize = TempGlyphSheet->w * TempGlyphSheet->h * c;

			for ( Uint32 i = 0; i < ssize; i++ ) {
				( static_cast<Uint8*>( TempGlyphSheet->pixels ) )[i + 0] = ( Ptr )[i];
			}

			SDL_UnlockSurface( TempGlyphSheet );

			SDL_SetWindowIcon( mSDLWindow, TempGlyphSheet );

			SDL_FreeSurface( TempGlyphSheet );

			return true;
		}
	}

	return false;
}

void WindowSDL::minimize() {
	SDL_MinimizeWindow( mSDLWindow );
}

void WindowSDL::maximize() {
	if ( Runtime::isOffscreen() || Runtime::forceHiddenWindows() || !isWindowed() || isMaximized() )
		return;
	// SDL2 can fail to maximize a window restored at its previous maximized position.
	// The one-pixel nudge is still needed with SDL 2.32.10. Keep it tied to the native
	// maximize request so applications can restore saved positions without accumulating offsets.
	const Vector2i position = getPosition();
	setPosition( position.x - 1, position.y );
	SDL_MaximizeWindow( mSDLWindow );
}

bool WindowSDL::isMaximized() const {
	return SDL_GetWindowFlags( mSDLWindow ) & SDL_WINDOW_MAXIMIZED;
}

bool WindowSDL::isMinimized() const {
	return SDL_GetWindowFlags( mSDLWindow ) & SDL_WINDOW_MINIMIZED;
}

void WindowSDL::hide() {
	if ( isVisible() )
		mShowPosition = getPosition();
	SDL_HideWindow( mSDLWindow );
}

void WindowSDL::raise() {
	if ( Runtime::forceHiddenWindows() )
		return;
	SDL_RaiseWindow( mSDLWindow );
}

void WindowSDL::restore() {
	if ( Runtime::forceHiddenWindows() )
		return;
	SDL_RestoreWindow( mSDLWindow );
}

void WindowSDL::flash( WindowFlashOperation op ) {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
#if SDL_VERSION_ATLEAST( 2, 0, 16 )
	SDL_FlashOperation sdlOp = SDL_FlashOperation::SDL_FLASH_BRIEFLY;
	if ( op == WindowFlashOperation::Cancel )
		sdlOp = SDL_FlashOperation::SDL_FLASH_CANCEL;
	else if ( op == WindowFlashOperation::UntilFocused )
		sdlOp = SDL_FlashOperation::SDL_FLASH_UNTIL_FOCUSED;
	SDL_FlashWindow( mSDLWindow, sdlOp );
#endif
#endif
}

void WindowSDL::show() {
	Window::show();
	if ( Runtime::forceHiddenWindows() )
		return;
	placeBeforeShow();
	SDL_ShowWindow( mSDLWindow );
}

void WindowSDL::placeBeforeShow() {
	const auto position = std::exchange( mShowPosition, std::nullopt );
#if defined( SDL_VIDEO_DRIVER_X11 ) && defined( EE_X11_PLATFORM )
	const auto flags = SDL_GetWindowFlags( mSDLWindow );
	SDL_SysWMinfo info{};
	SDL_VERSION( &info.version );
	if ( !position || ( flags & SDL_WINDOW_SHOWN ) ||
		 ( flags & ( SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN ) ) ||
		 !SDL_GetWindowWMInfo( mSDLWindow, &info ) || info.subsystem != SDL_SYSWM_X11 )
		return;
	// SDL moves the window to the position it knows after mapping it.
	SDL_SetWindowPosition( mSDLWindow, position->x, position->y );
	Private::setX11InitialPosition( info.info.x11.display, info.info.x11.window, *position );
#endif
}

void WindowSDL::setPosition( int Left, int Top ) {
	if ( !isVisible() )
		mShowPosition = { Left, Top };
	SDL_SetWindowPosition( mSDLWindow, Left, Top );
}

Vector2i WindowSDL::getPosition() const {
	Vector2i p;

	SDL_GetWindowPosition( mSDLWindow, &p.x, &p.y );

	return p;
}

void WindowSDL::updateDesktopResolution() const {
	SDL_DisplayMode dpm;
	SDL_GetDesktopDisplayMode( SDL_GetWindowDisplayIndex( mSDLWindow ), &dpm );

	mWindow.DesktopResolution = Sizei( dpm.w, dpm.h );
}

const Sizei& WindowSDL::getDesktopResolution() const {
	updateDesktopResolution();
	return Window::getDesktopResolution();
}

Rect WindowSDL::getBorderSize() const {
	Rect bordersSize;
	SDL_GetWindowBordersSize( mSDLWindow, &bordersSize.Top, &bordersSize.Left, &bordersSize.Bottom,
							  &bordersSize.Right );
	return bordersSize;
}

Float WindowSDL::getScale() const {
	if ( nullptr == mSDLWindow )
		return PixelDensity::getPixelDensity();

	int realX, realY;
	int scaledX, scaledY;
	SDL_GL_GetDrawableSize( mSDLWindow, &realX, &realY );
	SDL_GetWindowSize( mSDLWindow, &scaledX, &scaledY );
	return (Float)realX / (Float)scaledX;
}

Float WindowSDL::getDisplayScale() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().getPixelDensity();
	if ( !mSDLWindow || Runtime::isOffscreen() )
		return 1.f;
#if EE_PLATFORM == EE_PLATFORM_WIN
	// SDL2 can use pixel coordinates on Windows, so its drawable ratio can stay at 1 even
	// when the desktop requests a different scale. Query the DPI assigned to this window.
	using GetWindowDpi = UINT( WINAPI* )( HWND );
	static const auto getWindowDpi = reinterpret_cast<GetWindowDpi>(
		GetProcAddress( GetModuleHandleW( L"user32.dll" ), "GetDpiForWindow" ) );
	const HWND window = getWindowHandler();
	if ( getWindowDpi && window ) {
		const UINT dpi = getWindowDpi( window );
		if ( dpi > 0 )
			return dpi / 96.f;
	}
#elif defined( EE_X11_PLATFORM )
	if ( usesX11DisplayScaling() ) {
		auto* displays =
			static_cast<DisplayManagerSDL2*>( Engine::instance()->getDisplayManager() );
		const Float desktopScale = displays->getX11DesktopScale( getWindowHandler() );
		if ( desktopScale > 0.f )
			return desktopScale;
	}
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	// SDL's diagonal DPI on Android comes from the configured densityDpi (160 is Android's 1×).
	const int index = SDL_GetWindowDisplayIndex( mSDLWindow );
	Float dpi = 0.f;
	if ( index >= 0 && SDL_GetDisplayDPI( index, &dpi, nullptr, nullptr ) == 0 &&
		 std::isfinite( dpi ) && dpi > 0.f )
		return dpi / 160.f;
#endif
	// Other SDL2 drivers expose the backing ratio. Hardware DPI is a separate policy.
	const Float scale = getScale();
	return std::isfinite( scale ) && scale > 0.f ? scale : 1.f;
}

#ifdef EE_X11_PLATFORM
bool WindowSDL::usesX11DisplayScaling() const {
	const char* driver = SDL_GetCurrentVideoDriver();
	return driver && std::strcmp( driver, "x11" ) == 0;
}
#endif

Float WindowSDL::getPhysicalDisplayDPI() const {
	if ( !mSDLWindow || Runtime::isOffscreen() || Runtime::mode() == RuntimeMode::Terminal )
		return 0.f;
	const int index = SDL_GetWindowDisplayIndex( mSDLWindow );
	// The legacy getCurrentDisplayIndex() maps a failed lookup to the primary display.
	auto* display = Engine::instance()->getDisplayManager()->getDisplayIndex( index );
	return display ? display->getPhysicalDPI() : 0.f;
}

void WindowSDL::refreshDisplayMetrics() {
	if ( !mSDLWindow || Runtime::mode() == RuntimeMode::Terminal )
		return;
	int width = 0, height = 0;
	SDL_GL_GetDrawableSize( mSDLWindow, &width, &height );
	if ( width > 0 && height > 0 )
		onWindowResize( width, height );
}

bool WindowSDL::hasNativeMessageBox() const {
	return true;
}

Uint32 toSDLMsgBoxType( const Window::MessageBoxType& type ) {
	switch ( type ) {
		case Window::MessageBoxType::Error:
			return SDL_MESSAGEBOX_ERROR;
		case Window::MessageBoxType::Warning:
			return SDL_MESSAGEBOX_WARNING;
		case Window::MessageBoxType::Information:
			return SDL_MESSAGEBOX_INFORMATION;
	}
	return SDL_MESSAGEBOX_INFORMATION;
}

bool WindowSDL::showMessageBox( const MessageBoxType& type, const std::string& title,
								const std::string& message ) {
	return 0 == SDL_ShowSimpleMessageBox( toSDLMsgBoxType( type ), title.c_str(), message.c_str(),
										  mSDLWindow );
}

SDL_Window* WindowSDL::getSDLWindow() const {
	return mSDLWindow;
}

void WindowSDL::startOnScreenKeyboard() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	Backend::BackendHelper::showOSK( getWindowHandler() );
#elif defined( EE_X11_PLATFORM )
	Backend::BackendHelper::showOSK();
#endif
}

void WindowSDL::stopOnScreenKeyboard() {
	Backend::BackendHelper::hideOSK();
}

bool WindowSDL::isOnScreenKeyboardActive() const {
	return Backend::BackendHelper::isOSKActive();
}

void WindowSDL::startTextInput() {
	if ( mWindow.WindowConfig.UseScreenKeyboard ) {
		startOnScreenKeyboard();
	} else {
		SDL_StartTextInput();
	}
}

bool WindowSDL::isTextInputActive() const {
	if ( mWindow.WindowConfig.UseScreenKeyboard )
		return isOnScreenKeyboardActive();
	return SDL_TRUE == SDL_IsTextInputActive();
}

void WindowSDL::stopTextInput() {
	if ( mWindow.WindowConfig.UseScreenKeyboard ) {
		stopOnScreenKeyboard();
	} else {
		SDL_StopTextInput();
	}
}

void WindowSDL::setTextInputRect( const Rect& rect ) {
	SDL_Rect r;
	r.x = rect.Left;
	r.y = rect.Top;
	r.w = rect.getSize().getWidth();
	r.h = rect.getSize().getHeight();

	SDL_SetTextInputRect( &r );
}

void WindowSDL::clearComposition() {
#if SDL_VERSION_ATLEAST( 2, 0, 22 )
	SDL_ClearComposition();
#endif
}

bool WindowSDL::hasScreenKeyboardSupport() const {
	return SDL_TRUE == SDL_HasScreenKeyboardSupport();
}

bool WindowSDL::isScreenKeyboardShown() const {
	return SDL_TRUE == SDL_IsScreenKeyboardShown( mSDLWindow );
}

}}}} // namespace EE::Window::Backend::SDL2

#endif
