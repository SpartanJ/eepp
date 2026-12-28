#include <eepp/window/backend/SDL3/base.hpp>

#ifdef EE_BACKEND_SDL3

#include <algorithm>
#include <cstring>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/shaderprogramregistry.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/window/backend/SDL3/backendsdl3.hpp>
#include <eepp/window/backend/SDL3/clipboardsdl3.hpp>
#include <eepp/window/backend/SDL3/cursormanagersdl3.hpp>
#include <eepp/window/backend/SDL3/displaymanagersdl3.hpp>
#include <eepp/window/backend/SDL3/dragpreviewsdl3.hpp>
#include <eepp/window/backend/SDL3/inputsdl3.hpp>
#include <eepp/window/backend/SDL3/windowsdl3.hpp>
#include <eepp/window/backend/SDL3/wminfo.hpp>
#include <eepp/window/backend/SDL3/x11transparency.hpp>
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
#include <eepp/window/platform/macos/windowposition.hpp>
#endif

#ifdef EE_HAS_X11_DRAG_SOURCE
#include <SDL3/SDL_system.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN
#include <eepp/window/backend/SDL3/displaymanagersdl3.hpp>
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	defined( EE_X11_PLATFORM ) || EE_PLATFORM == EE_PLATFORM_IOS ||       \
	EE_PLATFORM == EE_PLATFORM_ANDROID || EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
#define SDL3_THREADED_GLCONTEXT
#endif

// Desktop platforms give the worker context its own hidden 1x1 window. Mobile and web keep it on
// the main window: they support a single window (or canvas).
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || defined( EE_X11_PLATFORM )
#define SDL3_WORKER_GL_WINDOW
#endif

namespace EE { namespace Window { namespace Backend { namespace SDL3 {

NativeWindowContext WindowSDL::getNativeDragContext() {
	auto context = Window::getNativeDragContext();
	if ( !canUseNativeDrag() || !mSDLWindow )
		return context;
	const char* driver = SDL_GetCurrentVideoDriver();
	if ( !driver )
		return context;
	auto props = SDL_GetWindowProperties( mSDLWindow );
	if ( std::strcmp( driver, "x11" ) == 0 ) {
		context.handles.x11 = {
			SDL_GetPointerProperty( props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr ),
			static_cast<unsigned long>(
				SDL_GetNumberProperty( props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0 ) ) };
		if ( context.handles.x11.display && context.handles.x11.window )
			context.kind = NativeWindowContext::Kind::X11;
	} else if ( std::strcmp( driver, "wayland" ) == 0 ) {
		context.handles.wayland = {
			SDL_GetPointerProperty( props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr ),
			SDL_GetPointerProperty( props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr ) };
		if ( context.handles.wayland.display && context.handles.wayland.surface )
			context.kind = NativeWindowContext::Kind::Wayland;
	} else if ( std::strcmp( driver, "windows" ) == 0 ) {
		context.handles.window =
			SDL_GetPointerProperty( props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr );
		if ( context.handles.window )
			context.kind = NativeWindowContext::Kind::Win32;
	} else if ( std::strcmp( driver, "cocoa" ) == 0 ) {
		context.handles.window =
			SDL_GetPointerProperty( props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr );
		if ( context.handles.window )
			context.kind = NativeWindowContext::Kind::Cocoa;
	}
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

bool WindowSDL::isNativeDataTargetSupported() const {
#ifdef EE_HAS_X11_DRAG_SOURCE
	// The X11 event hook lets eepp answer the drags SDL's own XDND support cannot read.
	const char* driver = SDL_GetCurrentVideoDriver();
	return canUseNativeDrag() && mSDLWindow && driver && std::strcmp( driver, "x11" ) == 0;
#else
	return false;
#endif
}

namespace {

#ifdef EE_HAS_X11_DRAG_SOURCE
// Process-global SDL state, enabled while a drag session or a data drop handler needs it.
bool nativeDragEventsEnabled = false;
bool SDLCALL nativeDragX11Hook( void*, XEvent* event ) {
	// Only our own protocol messages are consumed: those of our drag source and of the drags our
	// data drop target accepted. SDL retains input, clipboard and every other incoming XDND; in
	// particular it must not send a second SelectionNotify for our offer.
	return !Private::DragManager::handleEvent( event );
}
#endif
} // namespace

void WindowSDL::initializeNativeDragEvents() {
#ifdef EE_HAS_X11_DRAG_SOURCE
	const char* driver = SDL_GetCurrentVideoDriver();
	if ( nativeDragEventsEnabled || !canUseNativeDrag() || !driver ||
		 std::strcmp( driver, "x11" ) != 0 )
		return;
	nativeDragEventsEnabled = true;
	SDL_SetX11EventHook( nativeDragX11Hook, nullptr );
#endif
}

void WindowSDL::shutdownNativeDragEvents() {
#ifdef EE_HAS_X11_DRAG_SOURCE
	if ( !nativeDragEventsEnabled )
		return;
	nativeDragEventsEnabled = false;
	SDL_SetX11EventHook( nullptr, nullptr );
#endif
}

Private::NativeDragPreview* WindowSDL::createNativeDragPreview( const DragOffer& offer,
																bool manageCursor ) {
	return DragPreviewSDL::create( this, mSDLWindow, offer, manageCursor );
}

WindowSDL::WindowSDL( WindowSettings Settings, ContextSettings Context ) :
	Window( Settings, Context, eeNew( ClipboardSDL, ( this ) ), eeNew( InputSDL, ( this ) ),
			eeNew( CursorManagerSDL, ( this ) ) ) {
	create( Settings, Context );
}

WindowSDL::~WindowSDL() {
	shutdownRuntimeRenderTarget();
	destroySDLResources();
}

void WindowSDL::destroySDLResources() {
	cancelPendingHide();
	Private::DragManager::invalidateWindow( this );
#ifdef EE_HAS_WAYLAND_DRAG_SOURCE
	Private::WaylandDragAndDrop::detachWindow( *this );
#endif
	if ( nullptr != mGLContext ) {
		SDL_GL_DestroyContext( mGLContext );
		mGLContext = nullptr;
	}

	if ( nullptr != mGLContextThread ) {
		SDL_GL_DestroyContext( mGLContextThread );
		mGLContextThread = nullptr;
	}

	eeSAFE_DELETE( mWMinfo );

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
	if ( mWindow.Created )
		return false;

	mWindow.WindowConfig = Settings;
	mWindow.ContextConfig = Context;
	mWindow.ClearColor.a = 255;

#if defined( EE_X11_PLATFORM )
	// Unmapped GLX windows do not provide reliable front-buffer storage. Keep hidden windows
	// double-buffered so rendering and readback use the drawable's back buffer.
	if ( mWindow.WindowConfig.Style & WindowStyle::Hidden )
		mWindow.ContextConfig.DoubleBuffering = true;
#endif

	if ( !WindowBackendSDL3::initVideo() ) {
		Log::error( "Unable to initialize SDL: %s", SDL_GetError() );

		logFailureInit( "WindowSDL", getVersion() );

		return false;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::Transparent ) {
		const char* driver = SDL_GetCurrentVideoDriver();
		// Offscreen is useful for framebuffer tests, but does not provide native compositing.
		if ( !driver ||
			 ( std::strcmp( driver, "x11" ) != 0 && std::strcmp( driver, "wayland" ) != 0 &&
			   std::strcmp( driver, "windows" ) != 0 && std::strcmp( driver, "cocoa" ) != 0 &&
			   std::strcmp( driver, "offscreen" ) != 0 ) ) {
			Log::error( "Transparent windows are not supported by SDL video driver %s",
						driver ? driver : "(unknown)" );
			return false;
		}
	}

	SDL_DisplayID primaryDisplay = SDL_GetPrimaryDisplay();
	const SDL_DisplayMode* dpm = SDL_GetDesktopDisplayMode( primaryDisplay );

	if ( dpm ) {
		mWindow.DesktopResolution = Sizei( dpm->w, dpm->h );
	} else {
		Log::error( "Failed to get desktop display mode" );
		mWindow.DesktopResolution = Sizei( 800, 600 );
	}

#if EE_PLATFORM == EE_PLATFORM_ANDROID
	mWindow.WindowConfig.Style = WindowStyle::Fullscreen | WindowStyle::UseDesktopResolution;
#endif

	if ( mWindow.WindowConfig.Style & WindowStyle::UseDesktopResolution ) {
		mWindow.WindowConfig.Width = mWindow.DesktopResolution.getWidth();
		mWindow.WindowConfig.Height = mWindow.DesktopResolution.getHeight();
	}

	mWindow.Flags =
		SDL_WINDOW_OPENGL |
		( ( mWindow.WindowConfig.Style & WindowStyle::Hidden ) ? SDL_WINDOW_HIDDEN : 0 ) |
		( ( !mWindow.WindowConfig.DisableHiDPI ? SDL_WINDOW_HIGH_PIXEL_DENSITY : 0 ) );

	if ( mWindow.WindowConfig.Style & WindowStyle::Resize ) {
		mWindow.Flags |= SDL_WINDOW_RESIZABLE;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::Borderless ) {
		mWindow.Flags |= SDL_WINDOW_BORDERLESS;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::Utility ) {
		// SDL3 utility windows already skip the taskbar.
		mWindow.Flags |= SDL_WINDOW_UTILITY | SDL_WINDOW_ALWAYS_ON_TOP;
	}

	if ( mWindow.WindowConfig.Style & WindowStyle::NoFocus )
		mWindow.Flags |= SDL_WINDOW_NOT_FOCUSABLE;

	if ( mWindow.WindowConfig.Style & WindowStyle::Transparent ) {
		mWindow.Flags |= SDL_WINDOW_TRANSPARENT;
		mWindow.ClearColor.a = 0;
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
	if ( mWindow.WindowConfig.PixelDensity > 0 ) {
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

	// SDL's X11 show call waits for MapNotify. A window manager can withhold it for a
	// passive popup such as a tray tooltip, blocking the UI thread. Let X11 map these
	// windows directly, while leaving interactive utility windows managed.
	constexpr auto passivePopup =
		WindowStyle::Borderless | WindowStyle::Utility | WindowStyle::NoFocus;
	const char* overrideRedirect = SDL_HINT_X11_FORCE_OVERRIDE_REDIRECT;
	const bool setOverrideRedirect =
		( mWindow.WindowConfig.Style & passivePopup ) == passivePopup &&
		std::strcmp( SDL_GetCurrentVideoDriver(), "x11" ) == 0 &&
		!SDL_GetHint( overrideRedirect ) && SDL_SetHint( overrideRedirect, "1" );
	mSDLWindow = SDL_CreateWindow( mWindow.WindowConfig.Title.c_str(), mWindow.WindowConfig.Width,
								   mWindow.WindowConfig.Height, tmpFlags );
	if ( setOverrideRedirect )
		SDL_ResetHint( overrideRedirect );

	if ( nullptr == mSDLWindow ) {
		Log::error( "Unable to create window: %s", SDL_GetError() );

		logFailureInit( "WindowSDL", getVersion() );

		return false;
	}

	if ( ( mWindow.WindowConfig.Style & WindowStyle::Transparent ) &&
		 std::strcmp( SDL_GetCurrentVideoDriver(), "x11" ) == 0 &&
		 !X11Transparency::configure( mSDLWindow ) )
		return false;

	// Sharing window contexts is independent from supporting an auxiliary context on a worker
	// thread. Platforms without threaded GL contexts still need shared object namespaces for
	// resources used by multiple native windows.
	SDL_GL_SetAttribute( SDL_GL_SHARE_WITH_CURRENT_CONTEXT,
						 mWindow.ContextConfig.SharedGLContext ? 1 : 0 );
#ifdef SDL3_THREADED_GLCONTEXT
	if ( mWindow.ContextConfig.SharedGLContext ) {
		// The worker gets its own hidden 1x1 drawable where windows are cheap. Bound to the main
		// window instead, the driver keeps the window's buffers alive for that context: Mesa holds
		// the color and depth-stencil buffers the window had when the context was created, through
		// every later resize. EGL also cannot bind one surface on two threads at once, so the
		// offscreen driver always needs it.
		const bool offscreen = std::strcmp( SDL_GetCurrentVideoDriver(), "offscreen" ) == 0;
#ifdef SDL3_WORKER_GL_WINDOW
		const bool ownDrawable = true;
#else
		const bool ownDrawable = offscreen;
#endif
		if ( ownDrawable ) {
			mSDLWindowThread = SDL_CreateWindow( "eepp worker context", 1, 1,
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
#ifdef SDL3_THREADED_GLCONTEXT
		 || ( mWindow.ContextConfig.SharedGLContext && nullptr == mGLContextThread )
#endif
	) {
		Log::error( "Unable to create context: %s", SDL_GetError() );

		logFailureInit( "WindowSDL", getVersion() );

		return false;
	}

	int w, h;
	SDL_GetWindowSizeInPixels( mSDLWindow, &w, &h );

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

		if ( nullptr != SDL_GetError() && SDL_GetError()[0] != '\0' ) {
			Log::error( "SDL Error: %s", SDL_GetError() );
		}

		return false;
	}

	SDL_GL_SetSwapInterval( ( mWindow.ContextConfig.VSync ? 1 : 0 ) );

	SDL_GL_MakeCurrent( mSDLWindow, mGLContext );

	queryFramebufferFormat();

	if ( ( mWindow.WindowConfig.Style & WindowStyle::Transparent ) &&
		 ( !mWindow.Framebuffer.AlphaBits ||
		   !( SDL_GetWindowFlags( mSDLWindow ) & SDL_WINDOW_TRANSPARENT ) ) ) {
		Log::error( "SDL failed to provide a transparent window with an alpha framebuffer" );
		return false;
	}

	mID = SDL_GetWindowID( mSDLWindow );

	mWMinfo = eeNew( WMInfo, ( mSDLWindow ) );
#if EE_PLATFORM == EE_PLATFORM_MACOS
	if ( mWindow.WindowConfig.Style & WindowStyle::Borderless )
		Private::WindowPosition::allowOffscreen( getWindowHandler() );
#endif

	if ( nullptr == Renderer::existsSingleton() ) {
		Renderer::createSingleton( mWindow.ContextConfig.Version );
		Renderer::instance()->init();
		if ( mWindow.ContextConfig.Multisamples > 0 )
			Renderer::instance()->multisample( true );
	}

	if ( ( mWindow.WindowConfig.Style & WindowStyle::Transparent ) &&
		 !GLi->isExtension( EEGL_EXT_blend_func_separate ) ) {
		Log::error( "Transparent windows require separate RGB and alpha blend factors" );
		return false;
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

	static_cast<ClipboardSDL*>( mClipboard )->init();

	static_cast<InputSDL*>( mInput )->init();

	mCursorManager->set( Cursor::SysArrow );

#if EE_PLATFORM == EE_PLATFORM_WIN
	Backend::BackendHelper::setUserTheme( (HWND)getWindowHandler() );
#endif

	if ( mWindow.WindowConfig.Style & WindowStyle::Hidden )
		SDL_HideWindow( mSDLWindow );

#ifdef EE_HAS_WAYLAND_DRAG_SOURCE
	Private::WaylandDragAndDrop::attachWindow( getNativeDragContext() );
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
#ifdef SDL3_THREADED_GLCONTEXT
	return mWindow.ContextConfig.SharedGLContext;
#else
	return false;
#endif
}

void WindowSDL::setGLContextThread() {
	mGLContextMutex.lock();
	if ( !SDL_GL_MakeCurrent( mSDLWindowThread ? mSDLWindowThread : mSDLWindow, mGLContextThread ) )
		Log::error( "Unable to bind worker GL context: %s", SDL_GetError() );
}

void WindowSDL::unsetGLContextThread() {
	if ( !SDL_GL_MakeCurrent( nullptr, nullptr ) )
		Log::error( "Unable to release worker GL context: %s", SDL_GetError() );
#if SDL_VERSION_ATLEAST( 3, 2, 0 )
	SDL_CleanupTLS();
#endif
	mGLContextMutex.unlock();
}

int WindowSDL::getCurrentDisplayIndex() const {
	if ( !mSDLWindow )
		return 0;
	SDL_DisplayID displayID = SDL_GetDisplayForWindow( mSDLWindow );
	// Map display ID to index using the display manager
	auto* dispMgr = static_cast<DisplayManagerSDL3*>( Engine::instance()->getDisplayManager() );
	int idx = dispMgr->getDisplayIndexFromID( displayID );
	return idx >= 0 ? idx : 0;
}

std::string WindowSDL::getVersion() {
	int ver = SDL_GetVersion();
	return String::format( "SDL %d.%d.%d", SDL_VERSIONNUM_MAJOR( ver ), SDL_VERSIONNUM_MINOR( ver ),
						   SDL_VERSIONNUM_MICRO( ver ) );
}

static void setGLAttribute( SDL_GLAttr attribute, int value, const char* name ) {
	if ( !SDL_GL_SetAttribute( attribute, value ) )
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
	const auto query = [&known]( SDL_GLAttr attribute ) -> Uint8 {
		int value = 0;
		if ( !SDL_GL_GetAttribute( attribute, &value ) ) {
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

	SDL_SetWindowFullscreen( mSDLWindow, !isWindowed() ? false : true );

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
	Uint64 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( ( flags & SDL_WINDOW_INPUT_FOCUS ) && ( flags & SDL_WINDOW_MOUSE_FOCUS ) );
}

bool WindowSDL::isVisible() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return true;
	Uint64 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( !( flags & SDL_WINDOW_HIDDEN ) && !( flags & SDL_WINDOW_MINIMIZED ) );
}

bool WindowSDL::hasFocus() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	Uint64 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( flags & ( SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS ) );
}

bool WindowSDL::hasInputFocus() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	Uint64 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( flags & SDL_WINDOW_INPUT_FOCUS );
}

bool WindowSDL::hasMouseFocus() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().isFocused();
	Uint64 flags = SDL_GetWindowFlags( mSDLWindow );
	return 0 != ( flags & SDL_WINDOW_MOUSE_FOCUS );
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

	SDL_FlushEvent( SDL_EVENT_WINDOW_RESIZED );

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
		SDL_SetWindowFullscreen( mSDLWindow, !windowed );
	}

	SDL_SetWindowSize( mSDLWindow, width, height );

	if ( isWindowed() && !windowed ) {
		mWinPos = getPosition();

		setGLConfig();

		SDL_SetWindowFullscreen( mSDLWindow, !windowed );
	}

	// The style still holds the previous mode: only leaving fullscreen restores the position.
	if ( !isWindowed() && windowed ) {
		setPosition( mWinPos.x, mWinPos.y );
	}

	BitOp::setBitFlagValue( &mWindow.WindowConfig.Style, WindowStyle::Fullscreen, !windowed );

	// SDL3 can defer native resizes. Complete the request before reading backing pixels
	// and notifying scenes, or they can receive the previous size with no later correction.
	if ( !SDL_SyncWindow( mSDLWindow ) )
		Log::warning( "Could not synchronize window resize: %s", SDL_GetError() );

	SDL_PumpEvents();

	// The public size is in screen coordinates; rendering and resize callbacks use backing
	// pixels. Query after pumping native changes, before discarding duplicate resize events.
	int pixelWidth = 0, pixelHeight = 0;
	SDL_GetWindowSizeInPixels( mSDLWindow, &pixelWidth, &pixelHeight );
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

	SDL_FlushEvent( SDL_EVENT_WINDOW_RESIZED );

	mCursorManager->reload();

	sendVideoResizeCb();
}

void WindowSDL::setMinimumSize( Uint32 width, Uint32 height ) {
	SDL_SetWindowMinimumSize( mSDLWindow, static_cast<int>( width ), static_cast<int>( height ) );
}

bool WindowSDL::setModalFor( Window* parent ) {
	auto* parentWindow = dynamic_cast<WindowSDL*>( parent );
	if ( nullptr == parent ) {
		if ( !SDL_SetWindowModal( mSDLWindow, false ) )
			return false;
		return SDL_SetWindowParent( mSDLWindow, nullptr );
	}
	if ( nullptr == parentWindow || !SDL_SetWindowParent( mSDLWindow, parentWindow->mSDLWindow ) )
		return false;
	return SDL_SetWindowModal( mSDLWindow, true );
}

void WindowSDL::swapBuffers() {
	SDL_GL_SwapWindow( mSDLWindow );
}

std::vector<DisplayMode> WindowSDL::getDisplayModes() const {
	std::vector<DisplayMode> result;

	int displayCount = 0;
	SDL_DisplayID* displays = SDL_GetDisplays( &displayCount );

	if ( displays ) {
		for ( int x = 0; x < displayCount; x++ ) {
			int modeCount = 0;
			SDL_DisplayMode** modesArray = SDL_GetFullscreenDisplayModes( displays[x], &modeCount );

			if ( modesArray ) {
				for ( int i = 0; i < modeCount; i++ ) {
					SDL_DisplayMode* mode = modesArray[i];
					result.push_back( DisplayMode( mode->w, mode->h, (int)mode->refresh_rate, x ) );
				}
				SDL_free( modesArray );
			}
		}
		SDL_free( displays );
	}

	return result;
}

void WindowSDL::setGamma( Float Red, Float Green, Float Blue ) {
	// SDL3 removed gamma ramp functionality
}

eeWindowHandle WindowSDL::getWindowHandler() const {
	if ( nullptr != mWMinfo ) {
		return mWMinfo->getWindowHandler();
	}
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
			SDL_Surface* iconSurface = SDL_CreateSurface( x, y, SDL_PIXELFORMAT_RGBA32 );

			if ( iconSurface ) {
				memcpy( iconSurface->pixels, Ptr, x * y * c );

				SDL_SetWindowIcon( mSDLWindow, iconSurface );

				SDL_DestroySurface( iconSurface );

				return true;
			}
		}
	}

	return false;
}

void WindowSDL::minimize() {
	SDL_MinimizeWindow( mSDLWindow );
}

void WindowSDL::maximize() {
	if ( Runtime::isOffscreen() || Runtime::forceHiddenWindows() )
		return;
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
	SDL_FlashOperation sdlOp = SDL_FLASH_BRIEFLY;
	if ( op == WindowFlashOperation::Cancel )
		sdlOp = SDL_FLASH_CANCEL;
	else if ( op == WindowFlashOperation::UntilFocused )
		sdlOp = SDL_FLASH_UNTIL_FOCUSED;
	SDL_FlashWindow( mSDLWindow, sdlOp );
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
#ifdef EE_X11_PLATFORM
	const auto flags = SDL_GetWindowFlags( mSDLWindow );
	if ( !position || !( flags & SDL_WINDOW_HIDDEN ) ||
		 ( flags & ( SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN ) ) || !usesX11DisplayScaling() )
		return;
	// SDL moves the window to the position it knows after mapping it.
	SDL_SetWindowPosition( mSDLWindow, position->x, position->y );
	const auto props = SDL_GetWindowProperties( mSDLWindow );
	Private::setX11InitialPosition(
		SDL_GetPointerProperty( props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr ),
		static_cast<unsigned long>(
			SDL_GetNumberProperty( props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0 ) ),
		*position );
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
	SDL_DisplayID displayID = SDL_GetDisplayForWindow( mSDLWindow );
	const SDL_DisplayMode* dpm = SDL_GetDesktopDisplayMode( displayID );
	if ( dpm ) {
		mWindow.DesktopResolution = Sizei( dpm->w, dpm->h );
	} else {
		Log::warning( "Failed to get desktop display mode for display %u", displayID );
	}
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
	SDL_GetWindowSizeInPixels( mSDLWindow, &realX, &realY );
	SDL_GetWindowSize( mSDLWindow, &scaledX, &scaledY );
	return (Float)realX / (Float)scaledX;
}

Float WindowSDL::getDisplayScale() const {
	if ( Runtime::mode() == RuntimeMode::Terminal )
		return TerminalRuntime::instance().getPixelDensity();
	if ( !mSDLWindow || Runtime::isOffscreen() )
		return 1.f;
	const Float scale = SDL_GetWindowDisplayScale( mSDLWindow );
	return scale > 0.f ? scale : 1.f;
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
	auto* manager = static_cast<DisplayManagerSDL3*>( Engine::instance()->getDisplayManager() );
	auto* display = manager->getDisplayIndex(
		manager->getDisplayIndexFromID( SDL_GetDisplayForWindow( mSDLWindow ) ) );
	return display ? display->getPhysicalDPI() : 0.f;
}

void WindowSDL::refreshDisplayMetrics() {
	if ( !mSDLWindow || Runtime::mode() == RuntimeMode::Terminal )
		return;
	int width = 0, height = 0;
	if ( SDL_GetWindowSizeInPixels( mSDLWindow, &width, &height ) && width > 0 && height > 0 )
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
	return SDL_ShowSimpleMessageBox( toSDLMsgBoxType( type ), title.c_str(), message.c_str(),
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
		SDL_StartTextInput( mSDLWindow );
	}
}

bool WindowSDL::isTextInputActive() const {
	if ( mWindow.WindowConfig.UseScreenKeyboard )
		return isOnScreenKeyboardActive();
	return SDL_TextInputActive( mSDLWindow );
}

void WindowSDL::stopTextInput() {
	if ( mWindow.WindowConfig.UseScreenKeyboard ) {
		stopOnScreenKeyboard();
	} else {
		SDL_StopTextInput( mSDLWindow );
	}
}

void WindowSDL::setTextInputRect( const Rect& rect ) {
	SDL_Rect r;
	r.x = rect.Left;
	r.y = rect.Top;
	r.w = rect.getSize().getWidth();
	r.h = rect.getSize().getHeight();

	SDL_SetTextInputArea( mSDLWindow, &r, 0 );
}

void WindowSDL::clearComposition() {
	SDL_ClearComposition( mSDLWindow );
}

bool WindowSDL::hasScreenKeyboardSupport() const {
	return SDL_HasScreenKeyboardSupport();
}

bool WindowSDL::isScreenKeyboardShown() const {
	return SDL_ScreenKeyboardShown( mSDLWindow );
}

}}}} // namespace EE::Window::Backend::SDL3

#endif
