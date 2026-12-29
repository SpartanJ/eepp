#include <eepp/ui/uiapplication.hpp>

#include "../window/windowinitialization.hpp"
#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/fontservice.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/thread.hpp>
#include <eepp/ui/iconmanager.hpp>
#include <eepp/ui/uiiconthememanager.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idleprivate.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/platformhelper.hpp>
#include <eepp/window/runtime.hpp>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
#include <emscripten/emscripten.h>
#endif

using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::Scene;

namespace EE { namespace UI {

/* Font roles are per FontService and every UI scene has its own, so fonts loaded into a scene's
 * scope (an application's terminal or editor font) never fell back to the emoji fonts configured
 * on the default scope, and emoji rendered blank. The scene imports the default catalog, so its
 * service can resolve them. */
static void shareDefaultEmojiFonts( FontService& target ) {
	const FontService& source = defaultResourceScope().getFontService();
	if ( &target == &source )
		return;
	if ( !target.getColorEmojiFont() && source.getColorEmojiFont() )
		target.setColorEmojiFont( source.getColorEmojiFont() );
	if ( !target.getEmojiFont() && source.getEmojiFont() )
		target.setEmojiFont( source.getEmojiFont() );
}

namespace Private {

class UIApplicationSystemFontState {
  public:
	UIApplicationSystemFontState() :
		warmUpThread( [] { SystemFontResolver::instance()->warmUp(); } ) {
		warmUpThread.launch();
	}

	Thread warmUpThread;
};

} // namespace Private

static std::atomic<bool> sSystemFontsEnabledByDefault{ true };

UIApplication::UIApplication( const WindowSettings& windowSettings, const Settings& appSettings,
							  const ContextSettings& contextSettings ) :
	mSettings( appSettings ), mIdleWaiter( appSettings.idle ) {
	const char* verbose = std::getenv( "EEPP_VERBOSE_INITIALIZATION" );
	const bool verboseInitialization = verbose && std::strcmp( verbose, "1" ) == 0;
	const auto started =
		verboseInitialization ? MonotonicClock::now() : MonotonicClock::TimePoint{};
	if ( verboseInitialization )
		Log::instance()->setLogToStdOut( true );
	const bool enableSystemFonts = appSettings.enableSystemFonts.value_or(
		sSystemFontsEnabledByDefault.load( std::memory_order_acquire ) );
	if ( enableSystemFonts ) {
		SystemFontResolver::setEnabled( true );
		mSystemFontState = std::make_unique<Private::UIApplicationSystemFontState>();
	}

	DisplayManager* displayManager = Engine::instance()->getDisplayManager();
	const bool offscreen = Runtime::isOffscreen();
	if ( !offscreen ) {
		displayManager->enableScreenSaver();
		displayManager->enableMouseFocusClickThrough();
		displayManager->disableBypassCompositor();
	}

	if ( !offscreen && displayManager->getDisplayIndex( 0 ) == nullptr ) {
		std::cerr << "Display not found, exiting" << std::endl;
		return;
	}

	mWindow = Engine::instance()->createWindow( windowSettings, contextSettings,
												appSettings.pixelDensity.value_or( 0.f ) );

	if ( nullptr == mWindow && ( windowSettings.Style & WindowStyle::Transparent ) ) {
		Log::warning( "Could not create a transparent window, creating an opaque one" );
		WindowSettings opaqueSettings( windowSettings );
		opaqueSettings.Style &= ~WindowStyle::Transparent;
		mWindow = Engine::instance()->createWindow( opaqueSettings, contextSettings,
													appSettings.pixelDensity.value_or( 0.f ) );
	}

	if ( nullptr == mWindow || !mWindow->isOpen() ) {
		std::cerr << "Could not create window, exiting" << std::endl;
		return;
	}
	auto windowContext = Engine::instance()->makeWindowCurrent( mWindow );
	if ( verboseInitialization )
		WindowInitialization::begin( mWindow, started );
	Engine::instance()->getPlatformHelper()->setNativeScrollMomentumEnabled( true );
	mWindow->setDeferNativeResourceDestructionOnClose( true );
	mWindow->setQuitCallback( [this]( EE::Window::Window* ) { requestQuit(); } );
	mWindow->setCloseRequestCallback(
		[this]( EE::Window::Window* window ) { return handleCloseRequest( window ); } );
	Engine::instance()->getPlatformHelper()->setApplicationReopenCallback(
		[this] { return reopen(); } );

	mDidRun = true;

	if ( !appSettings.basePath || appSettings.basePath->empty() ) {
		FileSystem::changeWorkingDirectory( Sys::getResourcePath() );
	} else {
		std::string path( *appSettings.basePath );
		FileSystem::dirAddSlashAtEnd( path );
		FileSystem::changeWorkingDirectory( path );
	}

	FontService& defaultFontService = defaultResourceScope().getFontService();
	defaultFontService.setHinting( appSettings.fontHinting );
	defaultFontService.setAntialiasing( appSettings.fontAntialiasing );

	mUISceneNode = UISceneNode::New( mWindow, true, appSettings.threadPool );
	mUISceneNode->setAccessibilityPolicy( appSettings.accessibilityPolicy );
	FontService& uiFontService = mUISceneNode->getResourceScope()->getFontService();
	uiFontService.setHinting( appSettings.fontHinting );
	uiFontService.setAntialiasing( appSettings.fontAntialiasing );
	SceneManager::instance()->add( mUISceneNode );
	SceneManager::instance()->setCurrentSceneNode( mUISceneNode );
	mWindows.push_back( { mWindow, mUISceneNode, true, false } );

	if ( !appSettings.loadBaseResources ) {
		if ( verboseInitialization )
			WindowInitialization::baseUIReady( mWindow );
		return;
	}
	FontTrueTypePtr loadedBaseFont;
	if ( !appSettings.baseFont )
		loadedBaseFont =
			FontTrueType::New( "NotoSans-Regular", "assets/fonts/NotoSans-Regular.ttf" );
	Font* font = appSettings.baseFont ? appSettings.baseFont : loadedBaseFont.get();

	if ( font && font->getType() == FontType::TTF )
		FontFamily::loadFromRegular( static_cast<FontTrueType*>( font ) );

	FontTrueTypePtr loadedMonospaceFont;
	if ( !appSettings.monospaceFont )
		loadedMonospaceFont = FontTrueType::New( "monospace", "assets/fonts/DejaVuSansMono.ttf" );
	Font* monospaceFont =
		appSettings.monospaceFont ? appSettings.monospaceFont : loadedMonospaceFont.get();

	if ( monospaceFont && monospaceFont->getType() == FontType::TTF ) {
		static_cast<FontTrueType*>( monospaceFont )->setEnableDynamicMonospace( true );
		// Code editors place styled tokens in regular-width cells, as in ecode's font setup.
		static_cast<FontTrueType*>( monospaceFont )->setBoldAdvanceSameAsRegular( true );
		FontFamily::loadFromRegular( static_cast<FontTrueType*>( monospaceFont ) );
	}

	if ( appSettings.emojiFont == nullptr ) {
		if ( FileSystem::fileExists( "assets/fonts/NotoColorEmoji.ttf" ) )
			FontTrueType::New( "NotoColorEmoji", "assets/fonts/NotoColorEmoji.ttf" );
		else if ( FileSystem::fileExists( "assets/fonts/NotoEmoji-Regular.ttf" ) )
			FontTrueType::New( "NotoEmoji-Regular", "assets/fonts/NotoEmoji-Regular.ttf" );
	}

	if ( appSettings.fallbackFont == nullptr &&
		 FileSystem::fileExists( "assets/fonts/DroidSansFallbackFull.ttf" ) )
		FontTrueType::New( "DroidSansFallbackFull", "assets/fonts/DroidSansFallbackFull.ttf" );
	shareDefaultEmojiFonts( uiFontService );

	mUISceneNode->getUIThemeManager()->setDefaultFont( font );
	mUISceneNode->getRoot()->addClass( "appbackground" );
	mUISceneNode->getUIThemeManager()->setDefaultEffectsEnabled( true )->setDefaultFont( font );

	// Applications may change the working directory later (eterm follows the shell's), so the
	// theme paths are kept absolute.
	std::string resourcesPath( FileSystem::getCurrentWorkingDirectory() );
	FileSystem::dirAddSlashAtEnd( resourcesPath );
	mThemeDirectories[1] = resourcesPath + UITheme::BundledThemesPath;
	mBaseThemePath =
		appSettings.baseStyleSheetPath ? *appSettings.baseStyleSheetPath : UITheme::DefaultThemePath;
	if ( FileSystem::isRelativePath( mBaseThemePath ) )
		mBaseThemePath.insert( 0, resourcesPath );
	mUIThemePath = mBaseThemePath;
	UIThemePtr theme = UITheme::load( "uitheme", "uitheme", "", font, mBaseThemePath );

	mStyleSheetMarker = String::hash( "uitheme" );
	mUISceneNode->setStyleSheet( theme->getStyleSheet() );
	mUISceneNode->getStyleSheet().setMarker( mStyleSheetMarker );
	mUISceneNode->getUIThemeManager()->setDefaultTheme( std::move( theme ) );
	mUISceneNode->updateWindowTitleBarColor();

	if ( appSettings.loadIconResources ) {
		auto loadIconFont = []( const std::string& name,
								const std::string& path ) -> FontTrueType* {
			if ( auto font = defaultResourceScope().findFont( name ) )
				return font->getType() == FontType::TTF ? static_cast<FontTrueType*>( font.get() )
														: nullptr;
			if ( !FileSystem::fileExists( path ) )
				return nullptr;
			return FontTrueType::New( name, path ).get();
		};
		auto* remixIconFont = loadIconFont( "icon", "assets/fonts/remixicon.ttf" );
		auto* noniconsFont = loadIconFont( "nonicons", "assets/fonts/nonicons.ttf" );
		auto* codIconFont = loadIconFont( "codicon", "assets/fonts/codicon.ttf" );
		if ( remixIconFont || noniconsFont || codIconFont )
			mUISceneNode->getUIIconThemeManager()->setCurrentTheme(
				IconManager::init( "uiapplication", remixIconFont, noniconsFont, codIconFont ) );
	}
	if ( verboseInitialization )
		WindowInitialization::baseUIReady( mWindow );
}

UIApplication::~UIApplication() {
	Engine::instance()->getPlatformHelper()->setApplicationReopenCallback( {} );
	mSystemFontState.reset();
	Engine::destroySingleton();
	if ( mShowMemoryManagerResult )
		MemoryManager::showResults();
}

EE::Window::Window* UIApplication::getWindow() const {
	return mWindow;
}

UISceneNode* UIApplication::getUI() const {
	return mUISceneNode;
}

UIApplication::WindowEntry*
UIApplication::createWindowInternal( const WindowSettings& windowSettings,
									 const ContextSettings& contextSettings, bool primary ) {
	auto context = Engine::instance()->makeWindowCurrent( Engine::instance()->getCurrentWindow() );
	auto* window = Engine::instance()->createWindow( windowSettings, contextSettings,
													 mSettings.pixelDensity.value_or( 0.f ) );
	if ( !window || !window->isOpen() )
		return nullptr;
	window->setDeferNativeResourceDestructionOnClose( true );
	window->setQuitCallback( [this]( EE::Window::Window* ) { requestQuit(); } );
	window->setCloseRequestCallback(
		[this]( EE::Window::Window* window ) { return handleCloseRequest( window ); } );

	auto* ui = UISceneNode::New(
		window, true, mUISceneNode ? mUISceneNode->getThreadPool() : mSettings.threadPool );
	auto uiContext = ui->makeCurrent();
	ui->setAccessibilityPolicy( mSettings.accessibilityPolicy );
	SceneManager::instance()->add( ui );
	mWindows.push_back( { window, ui, primary, false } );
	configureUIScene( ui );
	return &mWindows.back();
}

void UIApplication::configureUIScene( UISceneNode* ui ) {
	FontService& uiFontService = ui->getResourceScope()->getFontService();
	uiFontService.setHinting( mSettings.fontHinting );
	uiFontService.setAntialiasing( mSettings.fontAntialiasing );
	shareDefaultEmojiFonts( uiFontService );
	if ( !mUISceneNode || ui == mUISceneNode || !mSettings.loadBaseResources )
		return;

	auto* sourceThemeManager = mUISceneNode->getUIThemeManager();
	ui->getUIThemeManager()->setDefaultFont( sourceThemeManager->getDefaultFont() );
	ui->getUIThemeManager()->setDefaultEffectsEnabled(
		sourceThemeManager->getDefaultEffectsEnabled() );
	ui->getUIThemeManager()->setDefaultTheme( sourceThemeManager->getDefaultThemeHandle() );
	ui->getUIIconThemeManager()->setCurrentTheme(
		mUISceneNode->getUIIconThemeManager()->getCurrentThemeHandle() );
	ui->setColorSchemePreference( mUISceneNode->getColorSchemePreference() );
	ui->setStyleSheet( mUISceneNode->getStyleSheet() );
	ui->getStyleSheet().setMarker( mStyleSheetMarker );
	ui->getRoot()->addClass( "appbackground" );
	ui->updateWindowTitleBarColor();
}

UISceneNode* UIApplication::createWindow( const WindowSettings& windowSettings,
										  const ContextSettings& contextSettings ) {
	auto* entry = createWindowInternal( windowSettings, contextSettings, false );
	return entry ? entry->ui : nullptr;
}

UISceneNode* UIApplication::getUI( EE::Window::Window* window ) const {
	for ( const auto& entry : mWindows ) {
		if ( entry.window == window )
			return entry.ui;
	}
	return nullptr;
}

size_t UIApplication::getWindowCount() const {
	return mWindows.size();
}

void UIApplication::closeWindow( EE::Window::Window* window ) {
	if ( nullptr == window )
		return;

	bool closeAllWindows = false;
	for ( auto& entry : mWindows ) {
		if ( entry.window != window )
			continue;
		entry.window->hide();
		entry.window->close();
		entry.pendingDestroy = true;
		closeAllWindows = entry.primary && mQuitPolicy == QuitPolicy::OnPrimaryWindowClosed;
		break;
	}

	if ( closeAllWindows ) {
		for ( auto& entry : mWindows ) {
			if ( entry.window ) {
				entry.window->hide();
				entry.window->close();
			}
			entry.pendingDestroy = true;
		}
	}
}

void UIApplication::requestQuit() {
	mRunning = false;
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	emscripten_cancel_main_loop();
#endif
}

bool UIApplication::isRunning() const {
	return mRunning;
}

void UIApplication::setQuitPolicy( QuitPolicy policy ) {
	mQuitPolicy = policy;
}

UIApplication::QuitPolicy UIApplication::getQuitPolicy() const {
	return mQuitPolicy;
}

void UIApplication::setExitOnClose( bool exitOnClose ) {
	mSettings.exitOnClose = exitOnClose;
}

bool UIApplication::getExitOnClose() const {
	return mSettings.exitOnClose;
}

bool UIApplication::handleCloseRequest( EE::Window::Window* window ) {
	if ( mSettings.exitOnClose )
		return true;
	for ( auto& entry : mWindows ) {
		if ( entry.window == window && entry.primary && window->isOpen() &&
			 !entry.pendingDestroy ) {
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD || EE_PLATFORM == EE_PLATFORM_HAIKU
			window->minimize();
#else
			entry.hiddenOnClose = true;
			window->hideForReopen();
#endif
			return false;
		}
	}
	return true;
}

bool UIApplication::reopen() {
	bool revealed = false;
	for ( auto& entry : mWindows ) {
		if ( !entry.hiddenOnClose || entry.pendingDestroy || !entry.window->isOpen() )
			continue;
		entry.hiddenOnClose = false;
		entry.window->activate();
		entry.ui->invalidate( nullptr );
		revealed = true;
	}
	return revealed;
}

void UIApplication::start() {
	if ( mStarted )
		return;
	mStarted = true;
	// Offscreen SDL windows do not receive an initial expose event. Ensure the first logical
	// framebuffer is rendered even when the scene was fully laid out before entering the loop.
	if ( Runtime::isOffscreen() ) {
		for ( auto& entry : mWindows )
			entry.ui->invalidate( nullptr );
	}
	mRunning = true;
}

bool UIApplication::runFrame() {
	return runFrame( FrameWait::Frame );
}

bool UIApplication::runFrame( FrameWait wait ) {
	if ( !mDidRun )
		return false;
	start();
	if ( !mRunning )
		return false;
	tick( wait );
	return mRunning;
}

int UIApplication::run() {
	if ( !mDidRun )
		return EXIT_FAILURE;
	start();
	mRunning = true;
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	emscripten_set_main_loop_arg(
		[]( void* application ) { static_cast<UIApplication*>( application )->tick(); }, this,
		mWindow->getFrameRateLimit(), 1 );
#else
	// eepp owns this loop: it waits by the idle settings.
	while ( mRunning )
		tick();
#endif

	return mDidRun ? EXIT_SUCCESS : EXIT_FAILURE;
}

void UIApplication::processClosedWindows() {
	bool primaryClosed = false;
	for ( auto& entry : mWindows ) {
		if ( entry.window && !entry.window->isOpen() ) {
			entry.window->hide();
			entry.pendingDestroy = true;
			primaryClosed |= entry.primary;
		}
	}

	if ( primaryClosed && mQuitPolicy == QuitPolicy::OnPrimaryWindowClosed ) {
		for ( auto& entry : mWindows ) {
			if ( entry.window && entry.window->isOpen() ) {
				entry.window->hide();
				entry.window->close();
			}
			entry.pendingDestroy = true;
		}
	}
}

void UIApplication::processPendingWindowDestruction() {
	for ( auto it = mWindows.begin(); it != mWindows.end(); ) {
		if ( !it->pendingDestroy ) {
			++it;
			continue;
		}
		auto* window = it->window;
		const bool wasPrimary = it->primary;
		const bool retainFinalContext = mWindows.size() == 1;
		Engine::instance()->setCurrentWindow( window );
		const bool wasCurrent =
			SceneManager::instance()->getCurrentSceneNode() &&
			SceneManager::instance()->getCurrentSceneNode()->getWindow() == window;
		SceneManager::instance()->destroyScenes( window );
		it = mWindows.erase( it );
		if ( wasCurrent && !mWindows.empty() )
			SceneManager::instance()->setCurrentSceneNode( mWindows.front().ui );
		// The engine needs one GL context alive while its shared GPU resources are released during
		// shutdown. A closed final window no longer participates in the application loop, but its
		// native resources remain engine-owned until Engine destruction.
		if ( !retainFinalContext )
			Engine::instance()->destroyWindow( window );
		if ( wasPrimary ) {
			mWindow = nullptr;
			mUISceneNode = nullptr;
			if ( mQuitPolicy == QuitPolicy::OnPrimaryWindowClosed )
				mRunning = false;
		}
	}
	if ( mWindows.empty() && mQuitPolicy == QuitPolicy::OnLastWindowClosed )
		mRunning = false;
}

void UIApplication::tick( FrameWait wait ) {
	Engine::instance()->updateInput();
	processClosedWindows();
	SceneManager::instance()->update();

	bool presented = false;
	bool presentedVisible = false;
	for ( auto& entry : mWindows ) {
		// A retained close may still be leaving native fullscreen. Draw until it is hidden,
		// including when AppKit rejects that transition and leaves the window visible.
		if ( entry.pendingDestroy || !entry.window->isOpen() ||
			 ( entry.hiddenOnClose && !entry.window->isVisible() ) || entry.window->isMinimized() ||
			 !entry.ui->invalidated() )
			continue;
		auto context = entry.ui->makeCurrent();
		entry.window->clear();
		SceneManager::instance()->draw( entry.window );
		entry.window->display( false, false );
		presented = true;
		// A frame nobody can see is not activity (a spinner in a hidden window).
		if ( ( mIdleWaiter.getSettings().hiddenWindowsKeepActive ||
			   EE::Window::Private::IdleWindowVisibility::isVisible( *entry.window ) ) &&
			 !entry.window->isMinimized() ) {
			presentedVisible = true;
			mIdleWaiter.markActive();
		}
	}

	// A window closed during the update or the draw (a timer, a callback, a draw() override): the
	// quit policy applies before the loop waits, or it would sleep until the next unrelated wake.
	processClosedWindows();
	processPendingWindowDestruction();
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	if ( !mRunning )
		emscripten_cancel_main_loop();
#endif
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	if ( mRunning ) {
		// Without application windows, the final window is kept as the engine's current window
		// and its event queue still pumps wake-ups.
		auto* window =
			!mWindows.empty() ? mWindows.front().window : Engine::instance()->getCurrentWindow();
		if ( !mWindows.empty() )
			Engine::instance()->setCurrentWindow( window );
		// Without a frame-rate limit only the buffer swap paces the frames, and the swap of a
		// hidden window may not wait: poll as if nothing was presented.
		const bool paced =
			presented && ( presentedVisible || ( window && window->getFrameRateLimit() > 0 ) );
		mIdleWaiter.wait( window, paced, SceneManager::instance()->getNextUpdateTime(),
						  wait == FrameWait::Frame );
	}
#else
	// The browser schedules frames.
	(void)wait;
	(void)presented;
#endif
}

UIApplication::Settings::Settings( std::optional<std::string> basePath,
								   std::optional<Float> pixelDensity, bool loadBaseResources,
								   Font* baseFont, std::optional<std::string> baseStyleSheetPath,
								   Font* emojiFont, Font* fallbackFont,
								   std::shared_ptr<System::ThreadPool> threadPool ) :
	basePath( basePath ),
	pixelDensity( pixelDensity ),
	loadBaseResources( loadBaseResources ),
	baseFont( baseFont ),
	baseStyleSheetPath( baseStyleSheetPath ),
	emojiFont( emojiFont ),
	fallbackFont( fallbackFont ),
	threadPool( std::move( threadPool ) ) {}

IdleWaiter& UIApplication::getIdleWaiter() {
	return mIdleWaiter;
}

void UIApplication::setShowMemoryManagerResult( bool show ) {
	mShowMemoryManagerResult = show;
}

bool UIApplication::showMemoryManagerResult() const {
	return mShowMemoryManagerResult;
}

void UIApplication::setSystemFontsEnabledByDefault( bool enabled ) {
	sSystemFontsEnabledByDefault.store( enabled, std::memory_order_release );
}

bool UIApplication::systemFontsEnabledByDefault() {
	return sSystemFontsEnabledByDefault.load( std::memory_order_acquire );
}

void UIApplication::setUserThemesPath( const std::string& path ) {
	mThemeDirectories[0] = path;
	if ( !path.empty() )
		FileSystem::dirAddSlashAtEnd( mThemeDirectories[0] );
}

std::vector<std::string> UIApplication::getUIThemes() const {
	return UITheme::findThemes( mThemeDirectories );
}

bool UIApplication::setUITheme( const std::string& name ) {
	if ( !mUISceneNode )
		return false;

	std::string path = UITheme::findThemePath( name, mThemeDirectories );
	const bool found = name.empty() || !path.empty();
	if ( path.empty() )
		path = mBaseThemePath;
	const bool isBaseTheme = path == mBaseThemePath;
	if ( path == mUIThemePath ) {
		mUITheme = isBaseTheme ? std::string() : name;
		return found;
	}

	UIThemePtr theme = UITheme::load( "uitheme", "uitheme", "",
									  mUISceneNode->getUIThemeManager()->getDefaultFont(), path );
	// The applied theme, and so its name, stay unchanged when the new one cannot be loaded.
	if ( !theme )
		return false;
	mUITheme = isBaseTheme ? std::string() : name;
	if ( !isBaseTheme )
		UITheme::inheritBaseTheme( *theme, mBaseThemePath, mUISceneNode->getMediaFeatures() );
	theme->getStyleSheet().setMarker( mStyleSheetMarker );
	theme->getStyleSheet().invalidateCache();

	mUIThemePath = path;
	mFixedColorScheme = UITheme::getFixedColorScheme( theme->getStyleSheet() );
	for ( auto& entry : mWindows ) {
		if ( entry.ui && !entry.pendingDestroy )
			applyUITheme( entry.ui, theme );
	}
	return found;
}

void UIApplication::applyUITheme( UISceneNode* ui, const UIThemePtr& theme ) {
	// Styles from layouts carry no marker, so keep everything but the previous theme.
	CSS::StyleSheet kept( ui->getStyleSheet() );
	kept.removeAllWithMarker( mStyleSheetMarker );
	kept.invalidateCache();

	ui->setStyleSheet( theme->getStyleSheet(), false );
	ui->getStyleSheet().combineStyleSheet( kept );
	applyColorScheme( ui );
	ui->getStyleSheet().updateMediaLists( ui->getMediaFeatures() );
	ui->getUIThemeManager()->setDefaultTheme( theme );
	ui->setTheme( theme.get() );
	ui->reloadStyle( true, true, true );
	ui->updateWindowTitleBarColor();
}

void UIApplication::setColorSchemePreference( ColorSchemeExtPreference preference ) {
	mColorSchemePreference = preference;
	for ( auto& entry : mWindows ) {
		if ( entry.ui && !entry.pendingDestroy ) {
			applyColorScheme( entry.ui );
			entry.ui->updateWindowTitleBarColor();
		}
	}
}

void UIApplication::applyColorScheme( UISceneNode* ui ) {
	if ( mFixedColorScheme )
		ui->setColorSchemePreference( *mFixedColorScheme );
	else
		ui->setColorSchemePreference( mColorSchemePreference );
}

}} // namespace EE::UI
