#ifndef EE_WINDOWCWINDOW_HPP
#define EE_WINDOWCWINDOW_HPP

#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/view.hpp>
#include <eepp/window/base.hpp>
#include <eepp/window/framepresenter.hpp>
#include <eepp/window/inputmethod.hpp>
#include <eepp/window/nativewindowcontext.hpp>

#include <limits>
#include <map>
#include <string_view>

namespace EE::System {

class IniFile;

}

namespace EE::UI::Tools {

class UISettingsPanel;

} // namespace EE::UI::Tools

namespace EE { namespace Window {

namespace Platform {
class PlatformImpl;
}

class Clipboard;
class Input;
class CursorManager;
struct DragOffer;

namespace Private {
struct NativeDragAccess;
class NativeDragPreview;
} // namespace Private

enum WindowStyle {
	Borderless = ( 1 << 0 ),
	Titlebar = ( 1 << 1 ),
	Resize = ( 1 << 2 ),
	Fullscreen = ( 1 << 3 ),
	UseDesktopResolution = ( 1 << 4 ),
	Hidden = ( 1 << 5 ),
	/** An auxiliary window, such as a detached popup or a tool palette: kept above other
	 * windows and left out of the taskbar and window switchers. Usually combined with
	 * Borderless. */
	Utility = ( 1 << 6 ),
	/** Never takes keyboard focus, not even when shown, such as a tooltip. */
	NoFocus = ( 1 << 7 ),
	/** Request a native per-pixel alpha surface (SDL3). Requires an alpha-capable framebuffer
	 * and compositor; an accepted request does not guarantee desktop compositing. Does not
	 * imply input passthrough. */
	Transparent = ( 1 << 8 ),
#if EE_PLATFORM == EE_PLATFORM_IOS || EE_PLATFORM == EE_PLATFORM_ANDROID
	Default = Borderless
#elif defined( EE_UNIT_TESTS )
	Default = Titlebar | Resize | Hidden
#else
	Default = Titlebar | Resize
#endif
};

enum class WindowFlashOperation {
	Cancel,
	Briefly,
	UntilFocused,
};

enum class WindowBackend : Uint32 { SDL2, SDL3, Default };

/** Automatic UI density source. Explicit density overrides take priority in every mode. */
enum class PixelDensityMode : Uint8 { Default, DisplayScale, PhysicalPPI, BestFit };

/** Fixed densities keyed by native display identity, applied only in automatic modes. */
using DisplayDensityOverrides = std::map<std::string, Float>;

/** Pixel layout requested from Window::readFrameBuffer(). */
enum class FramePixelFormat : Uint8 { RGB24, RGBA32 };

/** Row orientation of framebuffer readback storage. */
enum class FrameOrigin : Uint8 { BottomLeft, TopLeft };

/** Description of caller-owned storage for a framebuffer rectangle readback. */
struct FrameReadback {
	/** Destination pixel storage. */
	Uint8* pixels{ nullptr };
	/** Rectangle size in pixels. */
	Sizei size;
	/** Destination row stride in bytes. */
	size_t stride{ 0 };
	/** Bottom-left framebuffer coordinate of the rectangle. */
	Vector2i position;
	/** Destination pixel layout. */
	FramePixelFormat format{ FramePixelFormat::RGB24 };
	/** Requested destination row orientation. */
	FrameOrigin origin{ FrameOrigin::BottomLeft };
};

#ifndef EE_SCREEN_KEYBOARD_ENABLED
#define EE_SCREEN_KEYBOARD_ENABLED false
#endif

/** @brief WindowSettings A small class that contains the window settings */
class WindowSettings {
  public:
	inline WindowSettings( Uint32 width, Uint32 height, const std::string& title = std::string(),
						   Uint32 style = WindowStyle::Default,
						   WindowBackend backend = WindowBackend::Default, Uint32 bpp = 32,
						   const std::string& icon = std::string(), const Float& pixelDensity = 0,
						   const bool& useScreenKeyboard = EE_SCREEN_KEYBOARD_ENABLED,
						   bool disableHiDPI = false ) :
		Style( style ),
		Width( width ),
		Height( height ),
		BitsPerPixel( bpp ),
		Icon( icon ),
		Title( title ),
		Backend( backend ),
		PixelDensity( pixelDensity ),
		UseScreenKeyboard( useScreenKeyboard ),
		DisableHiDPI( disableHiDPI ) {}

	inline WindowSettings() :
		Style( WindowStyle::Default ),
		Width( 800 ),
		Height( 600 ),
		BitsPerPixel( 32 ),
		Backend( WindowBackend::Default ),
		PixelDensity( 0 ),
		UseScreenKeyboard( EE_SCREEN_KEYBOARD_ENABLED ),
		DisableHiDPI( false ) {}

	Uint32 Style{ WindowStyle::Default };
	Uint32 Width{ 800 };  //! In screen coordinates (pixels * scale)
	Uint32 Height{ 600 }; //! In screen coordinates (pixels * scale)
	Uint32 BitsPerPixel{ 32 };
	std::string Icon;
	std::string Title;
	WindowBackend Backend{ WindowBackend::Default };
	Float PixelDensity{ 0 }; //!< Zero leaves UI density to EEPP_PIXEL_DENSITY or display detection.
	bool UseScreenKeyboard{ EE_SCREEN_KEYBOARD_ENABLED };
	bool DisableHiDPI{ false };
	PixelDensityMode DensityMode{ PixelDensityMode::Default };
	DisplayDensityOverrides DensityOverrides;
	Float PixelDensityReferencePPI{ 0 }; //!< Zero uses the environment reference, then 96 PPI.
};

/** @brief ContextSettings Small class that contains the renderer context information */
class ContextSettings {
  public:
	static constexpr Int32 FrameRateLimitScreenRefreshRate =
		( std::numeric_limits<Int32>::max )() - 1;

	inline ContextSettings( bool vsync, Int32 frameRateLimit = FrameRateLimitScreenRefreshRate,
							Uint32 multisamples = 0, GraphicsLibraryVersion version = GLv_default,
							bool sharedGLContext = true, bool doubleBuffering = true,
							Uint32 depthBufferSize = 24, Uint32 stencilBufferSize = 1 ) :
		Version( version ),
		DepthBufferSize( depthBufferSize ),
		StencilBufferSize( stencilBufferSize ),
		Multisamples( multisamples ),
		FrameRateLimit( frameRateLimit ),
		VSync( vsync ),
		DoubleBuffering( doubleBuffering ),
		SharedGLContext( sharedGLContext ) {}

	ContextSettings() = default;

	/** Context for 2D desktop UI. eepp's 2D renderer never enables depth testing, so no depth
	 * buffer is requested, and the UI clips to rounded corners without a stencil buffer either.
	 * Pass a @p stencilBufferSize for applications drawing ClippingMask stencil masks of their own
	 * (one bit is enough for its binary masks). Drivers usually pair a stencil with a depth
	 * buffer, which costs more video memory than a color buffer of the window. The general
	 * defaults keep a 24-bit depth buffer for games and 3D consumers; UIApplication and its native
	 * windows default to this context. Drivers treat sizes as
	 * minimums: read the format they chose with Window::getWindowInfo()->Framebuffer. */
	static ContextSettings desktop2D( bool vsync,
									  Int32 frameRateLimit = FrameRateLimitScreenRefreshRate,
									  Uint32 multisamples = 0,
									  GraphicsLibraryVersion version = GLv_default,
									  bool sharedGLContext = true, Uint32 stencilBufferSize = 0 ) {
		return ContextSettings( vsync, frameRateLimit, multisamples, version, sharedGLContext, true,
								0, stencilBufferSize );
	}

	GraphicsLibraryVersion Version{ GLv_default };
	Uint32 DepthBufferSize{ 24 };
	Uint32 StencilBufferSize{ 1 };
	Uint32 Multisamples{ 0 };
	Int32 FrameRateLimit{ ContextSettings::FrameRateLimitScreenRefreshRate };
	bool VSync{ false };
	bool DoubleBuffering{ true };
	bool SharedGLContext{ true };
};

/** Default framebuffer format of a created window's main context, as the platform reports it.
 * ContextSettings holds the request; SDL attributes are minimums, so a zero depth request can
 * still produce a packed depth/stencil attachment. */
struct FramebufferFormat {
	Uint8 RedBits{ 0 };
	Uint8 GreenBits{ 0 };
	Uint8 BlueBits{ 0 };
	Uint8 AlphaBits{ 0 };
	Uint8 DepthBits{ 0 };
	Uint8 StencilBits{ 0 };
	Uint8 Samples{ 0 };
	bool DoubleBuffered{ false };
	//! False until the backend has queried the context, or when the query failed.
	bool Known{ false };
};

/** @brief WindowInfo Contains the window state information */
class WindowInfo {
  public:
	inline WindowInfo() :
		Backend( WindowBackend::Default ),
		Flags( 0 ),
		ClearColor( 0, 0, 0 ),
		Created( false ),
		Maximized( false ),
		Context( 0 ) {}

	Sizei getWindowSize() const { return Sizei( WindowConfig.Width, WindowConfig.Height ); }

	WindowSettings WindowConfig;
	ContextSettings ContextConfig;
	WindowBackend Backend;
	Sizei DesktopResolution;
	Sizei WindowSize;
	Uint32 Flags;
	Color ClearColor;
	bool Created;
	bool Maximized;
	FramebufferFormat Framebuffer;
	eeWindowContext Context;
};

/** @brief DisplayMode contains a display mode available to use */
class DisplayMode {
  public:
	inline DisplayMode( int width, int height, int refreshRate, int screenIndex ) :
		Width( width ), Height( height ), RefreshRate( refreshRate ), ScreenIndex( screenIndex ) {}

	Uint32 Width;
	Uint32 Height;
	Uint32 RefreshRate;
	Uint32 ScreenIndex;
};

class EE_API Window {
  public:
	typedef std::function<void( Window* )> WindowResizeCallback;
	typedef std::function<bool( Window* )> WindowRequestCloseCallback;
	typedef std::function<void( Window* )> WindowQuitCallback;

	Window( WindowSettings Settings, ContextSettings Context, Clipboard* Clipboard, Input* Input,
			CursorManager* CursorManager );

	virtual ~Window();

	/** Creates a new window and GL context */
	virtual bool create( WindowSettings Settings, ContextSettings Context ) = 0;

	/** Bind the OpenGL context to the current window */
	virtual void makeCurrent() = 0;

	virtual Uint32 getWindowID() const = 0;

	/** Toggle the screen to Fullscreen, if it's in fullscreen toggle to windowed mode. */
	virtual void toggleFullscreen() = 0;

	/** Set the window title */
	virtual void setTitle( const std::string& title ) = 0;

	/** @return The window title*/
	virtual const std::string& getTitle() const;

	/** Set the Window icon */
	virtual bool setIcon( const std::string& path ) = 0;

	/** This will attempt to iconify/minimize the window. */
	virtual void minimize();

	/** Maximize the Window */
	virtual void maximize();

	/** @return true if the window is maximized */
	virtual bool isMaximized() const;

	/** @return true if the window is minimized */
	virtual bool isMinimized() const;

	/** This will attempt to hide the window */
	virtual void hide();

	/** Hide a retained window, leaving its native macOS fullscreen Space first.
	 * A show() request cancels a hide waiting for the fullscreen transition. */
	void hideForReopen();

	/** This will attempt to raise the window */
	virtual void raise();

	/** This will attempt to restore the window */
	virtual void restore();

	/** Request a window to demand attention from the user. */
	virtual void flash( WindowFlashOperation op );

	/** This will attempt to show the window */
	virtual void show();

	/** Restores a minimized window, shows it, and requests foreground activation.
	 * Maximized windows keep their size. Activation is requested even if the window has mouse
	 * focus, since mouse focus does not imply keyboard focus. */
	void activate();

	/** Activates the window for a user action that happened outside of it, such as a click on
	 * a tray icon or a global shortcut. Wayland compositors only give the focus to a window
	 * presenting the activation token of that action: pass the one the action reported, such as
	 * SystemTray::TrayEvent::activationToken. Without a token, or outside Wayland, this is
	 * activate(). */
	void activate( std::string_view activationToken );

	/** This will attempt to move the window over the desktop to the position */
	virtual void setPosition( int Left, int Top );

	/** @return The Current Window Position */
	virtual Vector2i getPosition() const;

	/** Set as current context the default context ( the context used for the window creation ) */
	virtual void setDefaultContext();

	/** @return If the current window is active. This means that the window hasInputFocus() and
	 * hasMouseFocus(). */
	virtual bool isActive() const = 0;

	/** @return If the current window is visible */
	virtual bool isVisible() const = 0;

	/** @return If the current window has focus (same as hasInputFocus() or(||) hasMouseFocus()) */
	virtual bool hasFocus() const = 0;

	/** @return If the current window has input focus */
	virtual bool hasInputFocus() const = 0;

	/** @return If the current window has input focus */
	virtual bool hasMouseFocus() const = 0;

	/** Set the size of the window for a windowed window */
	virtual void setSize( Uint32 Width, Uint32 Height );

	/** Change the window size or the screen resolution
	 * @param Width New screen width
	 * @param Height New screen height
	 * @param isWindowed Windowed or Fullscreen
	 */
	virtual void setSize( Uint32 Width, Uint32 Height, bool isWindowed ) = 0;

	/** Sets the native minimum client size in screen coordinates. Backends without native support
	 * may leave the default no-op implementation. */
	virtual void setMinimumSize( Uint32 Width, Uint32 Height );

	/** Makes this window modal for @p parent. Passing nullptr clears modality where supported.
	 * @return True when the backend applied the requested relationship. */
	virtual bool setModalFor( Window* parent );

	/** @return The window size in pixels */
	virtual Sizei getSize() const;

	/** @return The window size in screen coordinates (screen coordinates is size in pixels /
	 * scale).
	 */
	virtual Sizei getSizeInScreenCoordinates() const;

	/** @return The window center point */
	Vector2f getCenter() const;

	/** @return The resolutions that support the video card */
	virtual std::vector<DisplayMode> getDisplayModes() const = 0;

	/** Set the Screen Gamma. Default is (1,1,1). Accept values between 0.1 and 10. */
	virtual void setGamma( Float Red, Float Green, Float Blue ) = 0;

	/** The the OpenGL context as the current context */
	virtual void setCurrentContext( eeWindowContext Context );

	/** @return The current OpenGL context */
	virtual eeWindowContext getContext() const;

	/** @return The window handler */
	virtual eeWindowHandle getWindowHandler() const = 0;

	/** @brief Clear the window back buffer
	This function is usually called once every frame, to clear the previous frame content.
	*/
	virtual void clear();

	/** Render the Scene to Screen
	@param clear Clear after swapping buffers? It will not work if the target platform is
	Emscripten. Since there's no swap buffers.
	*/
	virtual void display( bool clear = false );

	/** Presents the rendered frame.
	 * @param clear Whether to clear the back buffer after presentation.
	 * @param limitFrameRate Whether to apply this window's frame-rate limiter. Multi-window loops
	 * disable this per window and throttle once after all windows have been presented. */
	void display( bool clear, bool limitFrameRate );

	/** @return The elapsed time for the last frame rendered */
	virtual const System::Time& getElapsed() const;

	/** @return The current frames per second of the screen */
	virtual Uint32 getFPS() const;

	/** @return If the screen is windowed */
	virtual bool isWindowed() const;

	/** @return If the main window is resizeable */
	virtual bool isResizeable() const;

	/** @return The Window Width */
	virtual const Uint32& getWidth() const;

	/** @return The Window Height */
	virtual const Uint32& getHeight() const;

	/** @return The current desktop resolution */
	virtual const Sizei& getDesktopResolution() const;

	/** Center the window to the desktop ( if windowed ) */
	virtual void centerToDisplay();

	/** @return The window borders size */
	virtual Rect getBorderSize() const;

	/** @return The size of the pixel in screen coordinates. This is the device scale factor. */
	virtual Float getScale() const;

	/** Native monitor/UI content scale. Independent from the framebuffer coordinate ratio
	 * returned by getScale(). Unsupported and offscreen backends return 1. */
	virtual Float getDisplayScale() const;

	/** Physical monitor pixels per inch, or zero when unavailable. */
	virtual Float getPhysicalDisplayDPI() const;

	/** Returns an empty key when the current display has no persistent identity. */
	std::string getDisplayDensityKey() const;

	/** Sets an exact density from 1 to 6 for a display. Zero removes the override. */
	bool setDisplayDensityOverride( const std::string& key, Float density );

	const DisplayDensityOverrides& getDisplayDensityOverrides() const;

	static DisplayDensityOverrides loadDisplayDensityOverrides( System::IniFile& ini );

	static void saveDisplayDensityOverrides( System::IniFile& ini,
											 const DisplayDensityOverrides& overrides );

	PixelDensityMode getPixelDensityMode() const;

	/** Changes the automatic density source; Default honors EEPP_PIXEL_DENSITY_MODE. */
	void setPixelDensityMode( PixelDensityMode mode );

	Float getPixelDensityReferencePPI() const;

	void setPixelDensityReferencePPI( Float reference );

	static PixelDensityMode pixelDensityModeFromString( std::string_view mode );

	static const char* pixelDensityModeToString( PixelDensityMode mode );

	/** First-run preference for eepp apps. An environment mode still takes precedence. */
	static PixelDensityMode getNewProfilePixelDensityMode();

	/** Current effective UI density, including live automatic/override changes. */
	const Float& getPixelDensity() const;

	/** Explicit window/environment density, or zero for native display detection. */
	Float getPixelDensityOverride() const;

	bool hasPixelDensityOverride() const;

	/** Changes this window's UI override. Scenes apply the resulting environment on update. */
	void setPixelDensityOverride( Float density );

	/** Refreshes native scale/display metadata; returns whether effective UI density changed. */
	bool refreshPixelDensity();

	Uint32 getDisplayMetricsVersion() const;

	/** Applies pending native display metrics once after input pumping. Engine and scene updates
	 * call this automatically; custom loops may also call it before density-sensitive work. */
	void updateDisplayMetrics();

	/** @return If the application is running returns true ( If you Init correctly the window and is
	 * running ). */
	bool isRunning() const;

	/** @return If the window was created */
	bool isOpen() const;

	/** Close the window if is running */
	virtual void close();

	/** Defers backend resource destruction until the Engine destroys this Window. Intended for
	 * owners that must release scene resources at a safe point after close(). */
	void setDeferNativeResourceDestructionOnClose( bool defer );

	/** Returns whether close() leaves native resources alive until Engine destruction. */
	bool getDeferNativeResourceDestructionOnClose() const;

	/** Set the current active view
	 * @param view New view to use (pass GetDefaultView() to set the default view)
	 * @param forceRefresh Forces the view refresh even if is the same as the last one.
	 */
	void setView( const View& view, bool forceRefresh = false );

	/** Get the current view */
	const View& getView() const;

	/** Get the default view of the window */
	const View& getDefaultView() const;

	/** This will set the default rendering states and view to render in 2D mode */
	void setup2D( const bool& KeepView = true );

	/** Set a new 2D projection matrix */
	void set2DProjection( const Uint32& Width, const Uint32& Height );

	/** Set a new projection matrix */
	void setProjection( const Transform& transform );

	/** Set the current Viewport ( and creates a new ortho projection if needed ) */
	void setViewport( const Int32& x, const Int32& y, const Uint32& Width, const Uint32& Height );

	/** @return The viewport in pixels of the view */
	Rect getViewport( const View& view ) const;

	/** Set the window background color. The alpha is only used by windows created with
	 * WindowStyle::Transparent, and ignored (always opaque) in any other. The color is not
	 * premultiplied. */
	void setClearColor( const Color& color );

	/** @return The background clear color, not premultiplied. It is opaque unless the window is
	 * transparent. */
	Color getClearColor() const;

	/** Captures the window front buffer and saves it to disk. \n
	 * You have to call it before Display, and after render all the objects. \n
	 * If the file path is empty will save the files like 0001.bmp, and will check if the file
	 * exists, otherwise will create 0002.bmp, and so on... \n You can set only the path to save the
	 * files, like "screenshots/"
	 * @return False if failed, otherwise returns True
	 */
	bool takeScreenshot( std::string filepath = "",
						 const Image::SaveType& Format = Image::SaveType::PNG );

	/** Captures the window front buffer into an Image
	 * You have to call it before Display, and after render all the objects.
	 * @return False if failed, otherwise returns True
	 */
	Image getFrontBufferImage();

	/** Reads a framebuffer rectangle into caller-owned storage without allocating an Image.
	 * The destination must hold at least `stride * size.y` bytes. TopLeft origin is written
	 * directly in that orientation without a separate full-frame flip allocation.
	 * RGBA readback from a transparent native target contains premultiplied RGB; no conversion
	 * to straight alpha is performed here.
	 * @return True if the readback description is valid and the pixels were read.
	 */
	bool readFrameBuffer( FrameReadback& readback );

	/** @return The pointer to the Window Info ( read only ) */
	const WindowInfo* getWindowInfo() const;

	/** Set a frame per second limit. */
	void setFrameRateLimit( Uint32 setFrameRateLimit );

	/** Get a frame per second limit. */
	Uint32 getFrameRateLimit() const;

	/** @return The clipboard manager */
	Clipboard* getClipboard() const;

	/** @return The input manager */
	Input* getInput() const;

	/** @return The cursor manager */
	CursorManager* getCursorManager() const;

	/** Push a new window resize callback.
	 * @return The Callback Id
	 */
	Uint32 pushResizeCallback( const WindowResizeCallback& cb );

	/** Pop the callback id indicated. */
	void popResizeCallback( const Uint32& CallbackId );

	/** @brief Show the on-screen keyboard if supported. */
	virtual void startOnScreenKeyboard();

	/** @brief Hide the on-screen keyboard if supported. */
	virtual void stopOnScreenKeyboard();

	/** @return True if on-screen keyboard is active. */
	virtual bool isOnScreenKeyboardActive() const;

	/**
	 * @brief Start accepting Unicode text input events.
	 *
	 * @sa stopTextInput()
	 * @sa setTextInputRect()
	 * @sa hasScreenKeyboardSupport()
	 */
	virtual void startTextInput();

	/**
	 * @brief Return whether or not Unicode text input events are enabled.
	 *
	 * @sa startTextInput()
	 * @sa stopTextInput()
	 */
	virtual bool isTextInputActive() const;

	/**
	 * @brief Stop receiving any text input events.
	 *
	 * @sa startTextInput()
	 * @sa hasScreenKeyboardSupport()
	 */
	virtual void stopTextInput();

	/**
	 * @brief Set the rectangle used to type Unicode text inputs.
	 *        This is used as a hint for IME and on-screen keyboard placement.
	 *
	 * @sa startTextInput()
	 */
	virtual void setTextInputRect( const Rect& rect );

	/**
	 * Dismiss the composition window/IME without disabling the subsystem.
	 *
	 * @sa startTextInput
	 * @sa stopTextInput
	 */
	virtual void clearComposition();

	/**
	 * @brief Returns whether the platform has some screen keyboard support.
	 * @return true if some keyboard support is available else false.
	 * @note Not all screen keyboard functions are supported on all platforms.
	 *
	 * @sa isScreenKeyboardShown()
	 */
	virtual bool hasScreenKeyboardSupport() const;

	/**
	 * @brief Returns whether the screen keyboard is shown for given window.
	 * @return true if screen keyboard is shown else false.
	 *
	 * @sa hasScreenKeyboardSupport()
	 */
	virtual bool isScreenKeyboardShown() const;

	/** @return True if the current window support a threaded GL Context. This means that supports
	 *OpenGL Shared Contexts ( multithreaded opengl contexts ). *	Only supported with SDL2
	 *backend.*/
	virtual bool isThreadedGLContext() const;

	/** Activates the shared GL context in the current thread. */
	virtual void setGLContextThread();

	/** Deactviates the shared GL context in the current thread. */
	virtual void unsetGLContextThread();

	/** Runs the main loop function passed as parameter
	**	@param func The main loop function
	**	@param fps The desired FPS ( 0 = infinite, < 0 keep current setting ) */
	void runMainLoop( std::function<void()> func, int fps = -1 );

	/** @return The current display index. */
	virtual int getCurrentDisplayIndex() const;

	Vector2f mapPixelToCoords( const Vector2i& point ) const;

	Vector2f mapPixelToCoords( const Vector2i& point, const View& view ) const;

	Vector2i mapCoordsToPixel( const Vector2f& point ) const;

	Vector2i mapCoordsToPixel( const Vector2f& point, const View& view ) const;

	void setCloseRequestCallback( const WindowRequestCloseCallback& closeRequestCallback );

	void setQuitCallback( const WindowQuitCallback& quitCallback );

	/** In case of a frame rate limit is set, this will return the time spent sleeping per second.
	 */
	const System::Time& getSleepTimePerSecond() const;

	/** In case of a frame rate limit is set, this will return the time spent doing work/rendering
	 * per second. */
	const System::Time& getRenderTimePerSecond() const;

	/** @return The last windowed size of the window in pixels */
	const Sizei& getLastWindowedSize() const;

	/** @return The last windowed size of the window in screen coordinates */
	Sizei getLastWindowedSizeInScreenCoordinates() const;

	/** @return True if implements native message boxes */
	virtual bool hasNativeMessageBox() const { return false; };

	/** Native message box types */
	enum class MessageBoxType { Error, Warning, Information };

	/** Shows a native message box.
	 *  @return True if message box was shown
	 */
	virtual bool showMessageBox( const MessageBoxType& type, const std::string& title,
								 const std::string& message );

	InputMethod& getIME();

	const InputMethod& getIME() const;

	const std::function<void()>& getMainLoop() const;

  protected:
	/** Cancel deferred native hiding before showing or destroying the native window. */
	void cancelPendingHide();

	friend class Engine;
	friend class Input;
	friend class UI::Tools::UISettingsPanel;
	friend struct Private::NativeDragAccess;

	mutable WindowInfo mWindow;
	bool mDeferNativeResourceDestructionOnClose{ false };
	Clipboard* mClipboard;
	Input* mInput;
	CursorManager* mCursorManager;
	View mDefaultView;
	const View* mCurrentView;
	Uint32 mNumCallBacks;
	std::map<Uint32, WindowResizeCallback> mCallbacks;
	WindowRequestCloseCallback mCloseRequestCallback;
	WindowQuitCallback mQuitCallback;
	Sizei mLastWindowedSize;
	InputMethod mIME;
	std::function<void()> mMainLoop;
	FrameBufferUniquePtr mLogicalFrameBuffer;
	std::unique_ptr<FramePresenter> mFramePresenter;
	Float mPixelDensity{ 1.f };
	Float mPixelDensityOverride{ 0.f };
	Float mDisplayScale{ 1.f };
	int mDensityDisplayIndex{ -1 };
	mutable int mDisplayDensityKeyIndex{ -1 };
	mutable std::string mDisplayDensityKey;
	Uint32 mDisplayMetricsVersion{ 0 };
	bool mDisplayMetricsDirty{ false };
	bool mDisplayTopologyDirty{ false };
	PixelDensityMode mPixelDensityMode{ PixelDensityMode::DisplayScale };
#ifdef EE_X11_PLATFORM
	mutable struct {
		Float systemScale{ 0.f };
		Float windowScale{ 0.f };
		Float logicalScale{ 0.f };
	} mX11BestFitScale;
#endif

	class FrameData {
	  public:
		class FPSData {
		  public:
			FPSData() :
				LastCheck(), Current( 0 ), Count( 0 ), Limit( 0 ), Error( System::Time::Zero ) {}

			Clock LastCheck;
			Uint32 Current;
			Uint32 Count;
			Float Limit;
			System::Time Error;
			System::Time SleepTime;
			System::Time CurSleepTime;
			System::Time FrameTime;
			System::Time RenderTime;
			System::Time CurRenderTime;
			Clock RenderClock;
		};

		FPSData FPS;
		Clock* FrameElapsed;
		System::Time ElapsedTime;

		FrameData();

		~FrameData();
	};

	FrameData mFrameData;

	/** Resolves the initial UI density after the backend has created the native window. */
	void initializePixelDensity( Float pixelDensityOverride );
	const std::string& getDisplayDensityKey( int displayIndex ) const;

	Float getAutomaticPixelDensity( int displayIndex ) const;

	Float resolveAutomaticPixelDensity( Float displayScale, int displayIndex,
										bool currentDisplay = true ) const;

	Float resolveBestFitPixelDensity( Float displayScale, int displayIndex,
									  bool currentDisplay ) const;

#ifdef EE_X11_PLATFORM
	virtual bool usesX11DisplayScaling() const;
#endif

	static PixelDensityMode resolvePixelDensityMode( PixelDensityMode mode );
	static Float resolvePixelDensityReferencePPI( Float reference );

	virtual void refreshDisplayMetrics();

	/** Set the flag state to be the current window */
	virtual void setCurrent();

	/** Swap Buffers call */
	virtual void swapBuffers() = 0;

	/** Obtain the Main Context, this is called after the OpenGL context creation. */
	virtual void getMainContext();

	virtual void onWindowResize( Uint32 Width, Uint32 Height ) = 0;

	/** Borrow the backend's native handles, for native integrations such as drag sources and
	 * window activation. Unsupported backends return an empty context. The returned context
	 * borrows this window as its owner. */
	virtual NativeWindowContext getNativeDragContext();

	/** Whether this backend delivers native file-drop events to this window. */
	virtual bool isNativeFileTargetSupported() const;

	/** Whether this backend can intercept native drops of application-defined MIME types. */
	virtual bool isNativeDataTargetSupported() const;

	/** Enable native protocol event forwarding for the single active drag session. */
	virtual void initializeNativeDragEvents();

	/** Restore native event forwarding before the source window's backend resources are released.
	 * Called on completion, setup failure or source invalidation. */
	virtual void shutdownNativeDragEvents();

	/** Borrow the backend's preview for the single active gesture; reset it before closing this
	 * window. Unsupported backends return nullptr. */
	virtual Private::NativeDragPreview* createNativeDragPreview( const DragOffer& offer,
																 bool manageCursor );

	void sendVideoResizeCb();

	void createView();

	/** Creates the logical root framebuffer and presenter required by the active runtime. */
	bool initializeRuntimeRenderTarget();

	/** Resizes the logical root framebuffer and notifies its presenter. */
	void resizeRuntimeRenderTarget( Uint32 width, Uint32 height );

	/** Releases runtime presentation and logical framebuffer resources. */
	void shutdownRuntimeRenderTarget();

	void calculateFps();

	void limitFps();

	void updateElapsedTime();

	void logSuccessfulInit( const std::string& BackendName );

	void logFailureInit( const std::string& ClassName, const std::string& BackendName );

	void onCloseRequest();

	void onQuit();

	/** Closed windows and offscreen/terminal runtimes cannot exchange native drags. */
	bool canUseNativeDrag() const;
};

}} // namespace EE::Window

#endif
