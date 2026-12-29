#include "ecode.hpp"
#include "keybindingscontroller.hpp"
#include "pathhelper.hpp"
#include "plugins/aiassistant/aiassistantplugin.hpp"
#include "plugins/autocomplete/autocompleteplugin.hpp"
#include "plugins/debugger/debuggerplugin.hpp"
#include "plugins/discordRPC/discordRPCplugin.hpp"
#include "plugins/formatter/formatterplugin.hpp"
#include "plugins/git/gitplugin.hpp"
#include "plugins/linter/linterplugin.hpp"
#include "plugins/lsp/lspclientplugin.hpp"
#include "plugins/spellchecker/spellcheckerplugin.hpp"
#include "plugins/xmltools/xmltoolsplugin.hpp"
#include "settingsactions.hpp"
#include "settingsmenu.hpp"
#include "uirightpanel.hpp"
#include "uitreeviewfs.hpp"
#include "version.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <eepp/audio/soundfilefactory.hpp>
#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/network/http.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/locale.hpp>
#include <eepp/system/logfilefamily.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/system/process.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/doc/languagessyntaxhighlighting.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/iconmanager.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uilayout.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/window.hpp>
#include <iostream>

#if EE_PLATFORM == EE_PLATFORM_LINUX
// For malloc_trim, which is a GNU extension
extern "C" {
#include <malloc.h>
}
#endif

using namespace EE::Audio;

using json = nlohmann::json;

namespace ecode {

static const Uint32 APP_LAYOUT_STYLE_MARKER = String::hash( "app_layout_style" );

struct IPCEndpoint {
	operator std::string_view() const { return { value.data(), size }; }

	std::array<char, 80> value{};
	Uint8 size{ 0 };
};

static_assert( sizeof( IPCEndpoint ) == 81 );

static IPCEndpoint ipcEndpoint( const std::string& profileId, Uint64 pid ) {
	IPCEndpoint endpoint;
	constexpr std::string_view Prefix = "ecode.";
	constexpr std::size_t MaxPidDigits = 20;
	if ( Prefix.size() + profileId.size() + 1 + MaxPidDigits > endpoint.value.size() )
		return endpoint;
	std::memcpy( endpoint.value.data(), Prefix.data(), Prefix.size() );
	endpoint.size = static_cast<Uint8>( Prefix.size() );
	std::memcpy( endpoint.value.data() + endpoint.size, profileId.data(), profileId.size() );
	endpoint.size += profileId.size();
	endpoint.value[endpoint.size++] = '.';
	const auto result = std::to_chars( endpoint.value.data() + endpoint.size,
									   endpoint.value.data() + endpoint.value.size(), pid );
	endpoint.size =
		result.ec == std::errc{} ? static_cast<Uint8>( result.ptr - endpoint.value.data() ) : 0;
	return endpoint;
}

#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD
static std::string getDefaultShell() {
	std::string shell = Sys::getEnv( "SHELL" );
	if ( !shell.empty() )
		return shell;
#if EE_PLATFORM == EE_PLATFORM_WIN
	return "cmd";
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	return "zsh";
#else
	return "bash";
#endif
}

static std::string getShellEnv( const std::string& env, const std::string& defShell = "" ) {
	std::string shell = defShell.empty() ? Sys::which( getDefaultShell() ) : defShell;
	Process process;
	if ( process.create( shell, "-l -c env", Process::getDefaultOptions() ) ) {
		size_t envLen = env.size();
		std::string buf( 32 * 1024, '\0' );
		process.readAllStdOut( buf );
		auto pathPos = buf.find( "\n" + env + "=" );
		bool startsWithPath = false;
		if ( pathPos == std::string::npos && buf.substr( 0, envLen + 1 ) == env + "=" )
			startsWithPath = true;
		if ( pathPos != std::string::npos || startsWithPath ) {
			pathPos += startsWithPath ? envLen + 1 : envLen + 2; // Remove \n + env + "="
			auto endPathPos = buf.find_first_of( "\r\n", pathPos );
			if ( endPathPos != std::string::npos ) {
				size_t len = endPathPos - pathPos;
				return buf.substr( pathPos, len );
			} else {
				return buf.substr( pathPos );
			}
		}
	}
	return "";
}
#endif

static void appLoop() {
	App::instance()->mainLoop();
}

void App::onPluginEnabled( Plugin* plugin ) {
	if ( mSplitter ) {
		mSplitter->forEachEditor(
			[plugin]( UICodeEditor* editor ) { editor->registerPlugin( plugin ); } );
	}

	if ( mFirstFrame && mConfig.isNewVersion() ) {
		plugin->onVersionUpgrade( mConfig.windowState.lastRunVersion,
								  ecode::Version::getVersionNum() );
	}
}

void App::initPluginManager() {
	mPluginManager = std::make_unique<PluginManager>(
		mResPath, mPluginsPath, mConfigPath, mThreadPool,
		[this]( const std::string& path, const auto& cb ) {
			UITab* tab = mSplitter->isDocumentOpen( path );
			if ( !tab ) {
				loadFileFromPath( path, true, nullptr, cb, FileOpenMode::SvgAsText );
			} else {
				tab->getTabWidget()->setTabSelected( tab );
				cb( tab->getOwnedWidget()->asType<UICodeEditor>(), path );
			}
		},
		this );
	mPluginManager->onPluginEnabled = [this]( Plugin* plugin ) {
		if ( nullptr == mUISceneNode || plugin->isReady() ) {
			onPluginEnabled( plugin );
		} else {
			// If plugin loads asynchronously and is not ready, delay the plugin enabled callback
			const std::string pluginId( plugin->getId() );
			plugin->addOnReadyCallback( [lifetime = mLifetime.weakHandle(), pluginId](
											UICodeEditorPlugin* plugin, const Uint32& cbId ) {
				Plugin* readyPlugin = static_cast<Plugin*>( plugin );
				lifetime.run( [pluginId, readyPlugin]( App* app ) {
					Plugin* currentPlugin =
						app->mPluginManager ? app->mPluginManager->get( pluginId ) : nullptr;
					if ( currentPlugin == readyPlugin && !app->mPluginManager->isClosing() &&
						 currentPlugin->isReady() )
						app->onPluginEnabled( currentPlugin );
				} );
				plugin->removeReadyCallback( cbId );
			} );
		}
	};

	mPluginManager->registerPlugin( DebuggerPlugin::Definition() );
	mPluginManager->registerPlugin( LinterPlugin::Definition() );
	mPluginManager->registerPlugin( FormatterPlugin::Definition() );
	mPluginManager->registerPlugin( AutoCompletePlugin::Definition() );
	mPluginManager->registerPlugin( LSPClientPlugin::Definition() );
	mPluginManager->registerPlugin( XMLToolsPlugin::Definition() );
	mPluginManager->registerPlugin( GitPlugin::Definition() );
	mPluginManager->registerPlugin( AIAssistantPlugin::Definition() );
	mPluginManager->registerPlugin( SpellCheckerPlugin::Definition() );
	mPluginManager->registerPlugin( DiscordRPCplugin::Definition() );
	mPluginManager->setPluginsDisabled( mDisablePlugins );
}

FontTrueType* App::loadFont( const std::string& name, std::string fontPath,
							 const std::string& fallback ) {
	bool wasFallback = false;
	if ( FileSystem::isRelativePath( fontPath ) )
		fontPath = mResPath + fontPath;
#if EE_PLATFORM == EE_PLATFORM_ANDROID
	if ( fontPath.empty() || ( !FileSystem::fileExists( fontPath ) &&
							   !PackRegistry::instance()->exists( fontPath ) ) ) {
#else
	if ( fontPath.empty() || !FileSystem::fileExists( fontPath ) ) {
#endif
		fontPath = fallback;
		wasFallback = true;
		if ( !fontPath.empty() && FileSystem::isRelativePath( fontPath ) )
			fontPath = mResPath + fontPath;
	}
	if ( fontPath.empty() )
		return nullptr;
	ResourceScope& resourceScope = defaultResourceScope();
	FontTrueTypePtr font = FontTrueType::New( name, resourceScope );
	if ( font->loadFromFile( fontPath ) ) {
		font->setHinting( mConfig.ui.fontHinting );
		font->setAntialiasing( mConfig.ui.fontAntialiasing );
		return font.get();
	}
	resourceScope.eraseLocalFont( font.get() );
	// Failed to load original font? Try to fallback
	if ( !fallback.empty() && !wasFallback ) {
		if ( !fontPath.empty() && FileSystem::isRelativePath( fontPath ) )
			fontPath = mResPath + fontPath;
		font = FontTrueType::New( name, resourceScope );
		if ( font->loadFromFile( fontPath ) ) {
			font->setHinting( mConfig.ui.fontHinting );
			font->setAntialiasing( mConfig.ui.fontAntialiasing );
			return font.get();
		}
		resourceScope.eraseLocalFont( font.get() );
	}
	return nullptr;
}

std::string App::firstInstanceIndicatorPath() const {
	return mConfigPath + "first-instance";
}

bool App::needsRedirectToRunningProcess( std::string file, bool readOnly ) {
	if ( mConfig.ui.openFilesInNewWindow || file.empty() )
		return false;

	TextPosition position;
	if ( pathHasPosition( file ) && !FileSystem::fileExists( file ) ) {
		auto pathAndPosition = getPathAndPosition( file );
		file = pathAndPosition.first;
		position = pathAndPosition.second;
	}

	std::string rpath( FileSystem::getRealPath( file ) );
	FileInfo finfo( rpath );

	if ( !finfo.exists() || finfo.isDirectory() )
		return false;

	std::string processName( FileSystem::fileNameFromPath( Sys::getProcessFilePath() ) );
	auto pids = Sys::pidof( processName );
	if ( pids.size() <= 1 )
		return false;

	bool useFirstInstance = FileSystem::fileExists( firstInstanceIndicatorPath() );
	Uint64 processPid = Sys::getProcessID();
	SmallVector<std::pair<Uint64, Uint64>, 4> candidates;
	candidates.reserve( pids.size() );
	for ( const auto pid : pids ) {
		if ( pid == processPid )
			continue;
		candidates.emplace_back( Sys::getProcessCreationTime( pid ), pid );
	}
	std::sort( candidates.begin(), candidates.end(),
			   [useFirstInstance]( const auto& left, const auto& right ) {
				   return useFirstInstance ? left.first < right.first : left.first > right.first;
			   } );

	json message{ { "type", "open" }, { "path", finfo.getFilepath() } };
	if ( readOnly )
		message["read_only"] = true;
	if ( position.isValid() ) {
		message["line"] = position.line();
		message["column"] = position.column();
	}
	const std::string payload = message.dump();
	for ( const auto& candidate : candidates ) {
		const auto status = IPC::send( ipcEndpoint( mProfileId, candidate.second ), payload );
		if ( status == IPC::Status::Done )
			return true;
		if ( status != IPC::Status::NotFound ) {
			Log::warning( "Failed to send IPC message to process %llu",
						  static_cast<unsigned long long>( candidate.second ) );
		}
	}
	return false;
}

void App::init( InitParameters& params, LogFileFamily& logFileFamily ) {
	Http::setThreadPool( mThreadPool );
	DisplayManager* displayManager = Engine::instance()->getDisplayManager();
	Display* currentDisplay = displayManager->getDisplayIndex( 0 );

	if ( currentDisplay == nullptr ) {
		std::cerr << "Display not found, exiting" << std::endl;
		return;
	}

	mIncognito = params.incognito;
	mProfilePath = std::move( params.profile );
	mDisplayDPI = currentDisplay->getDPI();
	mUseFrameBuffer = params.frameBuffer;
	mBenchmarkMode = params.benchmarkMode;
	mDisablePlugins = params.disablePlugins;
	mRedirectToFirstInstance = params.redirectToFirstInstance;

#ifdef ECODE_SHAREDIR
	mResPath = ECODE_SHAREDIR;
	FileSystem::dirAddSlashAtEnd( mResPath );
#else
	mResPath = Sys::getResourcePath( "ecode" );
#endif

	mResPath += "assets";
	FileSystem::dirAddSlashAtEnd( mResPath );

	bool firstRun = loadConfig( params.logLevel, currentDisplay->getSize(), params.prematureExit,
								params.stdOutLogs, params.disableFileLogs, logFileFamily );

	if ( params.prematureExit )
		return;

	if ( !params.openClean && params.files.size() == 1 &&
		 needsRedirectToRunningProcess( params.files[0], params.readOnly ) )
		return;

	currentDisplay = displayManager->getDisplayIndex( mConfig.windowState.displayIndex <
															  displayManager->getDisplayCount()
														  ? mConfig.windowState.displayIndex
														  : 0 );
	mDisplayDPI = currentDisplay->getDPI();

	const bool hasCommandLineDensity = params.pidelDensity > 0;
	if ( hasCommandLineDensity ) {
		mConfig.windowState.pixelDensity = params.pidelDensity;
		mConfig.windowState.useLegacyPixelDensity = false;
	}
	const Float environmentDensity = PixelDensity::getEnvironmentPixelDensity();
	Float pixelDensityOverride = mConfig.windowState.pixelDensity;
	if ( environmentDensity > 0.f && !hasCommandLineDensity )
		pixelDensityOverride = environmentDensity;
#if EE_PLATFORM == EE_PLATFORM_ANDROID
	// Use the compact mobile default until an automatic mode or factor is explicitly selected.
	const char* densityMode = std::getenv( "EEPP_PIXEL_DENSITY_MODE" );
	const bool useCompactDefault =
		mConfig.windowState.pixelDensityMode == PixelDensityMode::Default &&
		( !densityMode || EE::Window::Window::pixelDensityModeFromString( densityMode ) ==
							  PixelDensityMode::Default );
	if ( useCompactDefault && pixelDensityOverride <= 0.f ) {
		const Float displayDensity = currentDisplay->getPixelDensity();
		pixelDensityOverride = displayDensity > 2.f ? displayDensity / 2.f : displayDensity;
	}
#endif

	displayManager->enableScreenSaver();
	displayManager->enableMouseFocusClickThrough();
	displayManager->disableBypassCompositor();

	Engine* engine = Engine::instance();

	WindowSettings winSettings = engine->createWindowSettings( &mConfig.iniState, "window" );
	winSettings.Title = "ecode";
	// Saved window dimensions are native pixels. The UI override is passed separately below.
	winSettings.PixelDensity = 0;
	winSettings.DensityMode = mConfig.windowState.pixelDensityMode;
	winSettings.DensityOverrides = mConfig.windowState.displayDensityOverrides;
	winSettings.PixelDensityReferencePPI = mConfig.windowState.pixelDensityReferencePPI;
	winSettings.Width = mConfig.windowState.size.getWidth();
	winSettings.Height = mConfig.windowState.size.getHeight();
	if ( winSettings.Icon.empty() ) {
		winSettings.Icon = mConfig.windowState.winIcon;
		if ( FileSystem::isRelativePath( winSettings.Icon ) )
			winSettings.Icon = mResPath + winSettings.Icon;
	}

#if EE_PLATFORM == EE_PLATFORM_MACOS
	mConfig.context = engine->createContextSettings( &mConfig.ini, "window", true );
#else
	mConfig.context = engine->createContextSettings( &mConfig.ini, "window", false );
#endif
	// A 2D editor needs no depth or stencil buffer; explicit values in the INI still apply.
	mConfig.context.DepthBufferSize = mConfig.ini.getValueI( "window", "depthbuffersize", 0 );
	mConfig.context.StencilBufferSize = mConfig.ini.getValueI( "window", "stencilbuffersize", 0 );

	if ( firstRun )
		mConfig.context.FrameRateLimit = currentDisplay->getRefreshRate();

	mConfig.context.SharedGLContext = true;

	mThreadPool->run( [this] {
		// Load language definitions
		Clock defClock;
		SyntaxDefinitionManager::createSingleton();
		Language::LanguagesSyntaxHighlighting::load();
		SyntaxDefinitionManager::instance()->setLanguageExtensionsPriority(
			getCurrentLanguageExtensionsPriorities() );
		Log::info( "Syntax definitions loaded in %s.",
				   defClock.getElapsedTimeAndReset().toString() );

		// Load user defined languages definitions
		Clock customLangsClock;
		SyntaxDefinitionManager::instance()->loadFromFolder( mLanguagesPath );
		Log::info( "SyntaxDefinitionManager loaded custom languages in: %s.",
				   customLangsClock.getElapsedTime().toString() );

		// Load editor color schemes
		mColorSchemes =
			( SyntaxColorScheme::loadFromFile( mResPath + "colorschemes/colorschemes.conf" ) );
		if ( FileSystem::isDirectory( mColorSchemesPath ) ) {
			auto colorSchemesFiles = FileSystem::filesGetInPath( mColorSchemesPath );
			for ( const auto& curFile : colorSchemesFiles ) {
				auto colorSchemesInFile =
					SyntaxColorScheme::loadFromFile( mColorSchemesPath + curFile );
				for ( auto& colorScheme : colorSchemesInFile )
					mColorSchemes.emplace_back( colorScheme );
			}
		} else {
			FileSystem::makeDir( mColorSchemesPath, true );
		}

		// Load terminal color schemes
		mTerminalManager->loadTerminalColorSchemes();

		// Load fonts
		Clock fontsClock;

		mFont = loadFont( "sans-serif", mConfig.ui.sansSerifFont, "fonts/NotoSans-Regular.ttf" );
		FontFamily::loadFromRegular( mFont );

		mFontMono = loadFont( "monospace", mConfig.ui.monospaceFont, "fonts/DejaVuSansMono.ttf" );
		if ( mFontMono ) {
			mFontMono->setEnableDynamicMonospace( true );
			mFontMono->setBoldAdvanceSameAsRegular( true );
			FontFamily::loadFromRegular( mFontMono );
		}

		loadFont( "NotoEmoji-Regular", "fonts/NotoEmoji-Regular.ttf" );

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
		loadFont( "NotoColorEmoji", "fonts/NotoColorEmoji.ttf" );
#endif

		mRemixIconFont = loadFont( "icon", "fonts/remixicon.ttf" );
		mNoniconsFont = loadFont( "nonicons", "fonts/nonicons.ttf" );
		mCodIconFont = loadFont( "codicon", "fonts/codicon.ttf" );

		mTerminalFont = loadFont( "monospace-nerdfont", mConfig.ui.terminalFont,
								  "fonts/DejaVuSansMonoNerdFontComplete.ttf" );

		if ( ( nullptr != mTerminalFont && mTerminalFont->getInfo().family == "DejaVuSansMono NF" &&
			   mFontMono->getInfo().family == "DejaVu Sans Mono" ) ||
			 ( nullptr != mTerminalFont &&
			   mTerminalFont->getInfo().family == mFontMono->getInfo().family ) ) {
			mTerminalFont->setBoldFont( mFontMono->getBoldFont() );
			mTerminalFont->setItalicFont( mFontMono->getItalicFont() );
			mTerminalFont->setBoldItalicFont( mFontMono->getBoldItalicFont() );
		} else {
			FontFamily::loadFromRegular( mTerminalFont );
		}

		mFallbackFont = loadFont( "fallback-font", "fonts/DroidSansFallbackFull.ttf" );
		if ( mFallbackFont )
			defaultResourceScope().getFontService().addFallbackFont( mFallbackFont );

		if ( mConfig.ui.fallbackFont != "fonts/DroidSansFallbackFull.ttf" ) {
			// Keep the user fallback under a distinct resource key. Publishing it as
			// "fallback-font" would replace the built-in CJK font in the default scope and remove
			// that font from FontService's fallback chain.
			mUserFallbackFont = loadFont( "user-fallback-font", mConfig.ui.fallbackFont );
			if ( mUserFallbackFont )
				defaultResourceScope().getFontService().addFallbackFont( mUserFallbackFont );
		}

		Log::info( "Fonts loaded in: %s", fontsClock.getElapsedTime().toString() );

		mAsyncResourcesLoaded = true;
		mAsyncResourcesLoadCond.notify_all();

		if ( mRedirectToFirstInstance ) {
			std::string processName( FileSystem::fileNameFromPath( Sys::getProcessFilePath() ) );
			mFirstInstance = Sys::pidof( processName ).size() == 1;
			std::string indicatorPath( firstInstanceIndicatorPath() );
			if ( !FileSystem::fileExists( indicatorPath ) )
				FileSystem::fileWrite( indicatorPath, "" );
		}
	} );

	mWindow = engine->createWindow( winSettings, mConfig.context, pixelDensityOverride );
	Log::info( "%s (codename: \"%s\") initializing", ecode::Version::getVersionFullName(),
			   ecode::Version::getCodename() );

	Log::info( "ecode resources path: %s", mResPath );
	Log::info( "ecode config path: %s", mConfigPath );

	if ( mWindow && mWindow->isOpen() ) {
		// Only verify GPU driver availability on Windows.
		// macOS will have at least a fallback renderer
		// Linux will have at least Mesa drivers with LLVM Pipe
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( !GLi->shadersSupported() ) {
			mWindow->showMessageBox(
				EE::Window::Window::MessageBoxType::Error, "ecode",
				"ecode detected that there are no GPU drivers available or that the GPU does not "
				"support shaders.\nThis will prevent ecode to properly function.\nPlease check "
				"that your GPU drivers are installed." );
			return;
		}
#endif
#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD

#if EE_PLATFORM == EE_PLATFORM_MACOS
		engine->getPlatformHelper()->setNativeScrollMomentumEnabled( true );
		engine->getPlatformHelper()->setWindowTitleBarSeparatorVisible( mWindow->getWindowHandler(),
																		false );
#endif

		mThreadPool->run( [this]() {
			// Checks if the default shell path contains more paths
			// than the current environment, and adds them to ensure
			// that the environment is more friendly for any new user
			std::string path( Sys::getEnv( "PATH" ) );
			std::string shellPath( getShellEnv( "PATH", mConfig.term.shell ) );

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
			if ( path == shellPath )
				return;
#endif

			std::vector<std::string> paths;
			auto pathSpl = String::split( path, ':' );

			for ( auto& path : pathSpl )
				paths.emplace_back( std::move( path ) );

			if ( !shellPath.empty() && String::hash( path ) != String::hash( shellPath ) ) {
				auto shellPathSpl = String::split( shellPath, ':' );
				for ( auto& shellPath : shellPathSpl ) {
					if ( std::find( paths.begin(), paths.end(), shellPath ) == paths.end() )
						paths.emplace_back( std::move( shellPath ) );
				}
			}

#if EE_PLATFORM == EE_PLATFORM_MACOS
			// Small hack to also add the xcode binaries path (provides git, lldb-dap and more)
			{
				std::string lldbPath;
				Process p;
				if ( p.create( "xcrun -f lldb" ) ) {
					p.readAllStdOut( lldbPath, Seconds( 5 ) );
					int retCode = -1;
					p.join( &retCode );
					if ( retCode == 0 && !lldbPath.empty() ) {
						String::trimInPlace( lldbPath, '\n' );
						lldbPath = FileSystem::removeLastFolderFromPath( lldbPath );
						if ( std::find( paths.begin(), paths.end(), lldbPath ) == paths.end() )
							paths.emplace_back( lldbPath );
					}
				}
			}
#endif

			if ( paths.size() > pathSpl.size() ) {
				std::string newPath = String::join( paths, ':' );
				setenv( "PATH", newPath.c_str(), 1 );
				Log::info( "New PATH env has been set (inherited+shell PATH env): %s", newPath );
			}
		} );
#endif

		Log::info( "Window creation took: %s", sClock.getElapsedTime().toString() );

		mWindow->setFrameRateLimit( mConfig.context.FrameRateLimit );

		if ( mConfig.windowState.position != Vector2i( -1, -1 ) &&
			 mConfig.windowState.displayIndex < displayManager->getDisplayCount() ) {
			mWindow->setPosition( mConfig.windowState.position.x, mConfig.windowState.position.y );
		}

		if ( mWindow->isWindowed() && mWindow->getSize() >= currentDisplay->getSize().asInt() ) {
			auto borderSize( mWindow->getBorderSize() );
			mWindow->setPosition( borderSize.getWidth(), borderSize.getHeight() );
		}

		// A broken or unwritable configuration must never disable basic editor input.
		// Keep the user's file untouched and start with compiled defaults in memory.
		if ( !mKeybindingsController->load() )
			mKeybindingsController->load( true );

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
		if ( mConfig.windowState.maximized ) {
#if EE_PLATFORM == EE_PLATFORM_LINUX
			mThreadPool->run( [this] { mWindow->maximize(); } );
#elif EE_PLATFORM == EE_PLATFORM_MACOS
			// Do no maximize since the result is not exactly maximized
#else
			mWindow->maximize();
#endif
		}
#endif

		Engine::instance()->getPlatformHelper()->setApplicationReopenCallback(
			[this] { return reopen(); } );
		mWindow->setCloseRequestCallback( [this]( EE::Window::Window* win ) -> bool {
			if ( !mConfig.ui.exitOnClose && !mClosing ) {
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_LINUX || \
	EE_PLATFORM == EE_PLATFORM_BSD || EE_PLATFORM == EE_PLATFORM_HAIKU
				win->minimize();
#else
				mHiddenOnClose = true;
				win->hideForReopen();
#endif
				return false;
			}
			return onCloseRequestCallback( win );
		} );

		mWindow->setQuitCallback( [this]( EE::Window::Window* win ) {
			if ( win->isOpen() )
				closeApp();
		} );

		mWindow->getInput()->pushCallback( [this]( InputEvent* event ) {
			switch ( event->Type ) {
				case InputEvent::Window:
					if ( event->window.type == InputEvent::WindowKeyboardFocusGain ) {
						mTerminalManager->programStatus().refresh(
							mTerminalManager->getCurrentTerminal() );
					}
					break;
				case InputEvent::FileDropped: {
#if EE_PLATFORM == EE_PLATFORM_MACOS
					// Finder sends application-level opens without a destination window. Its
					// earlier activation may have been lost while the application was starting.
					if ( event->WinID == 0 )
						mWindow->activate();
#endif
					reopen();
					std::string file( event->file.file );
					if ( FileSystem::fileExtension( file ) == "lnk" ) {
						auto target = Sys::getShortcutTarget( file );
						if ( !target.empty() ) {
							if ( FileSystem::fileExists( target ) )
								file = target;
							else
								return;
						}
					}
					mPathsToLoad.emplace_back( std::move( file ) );
					break;
				}
				case InputEvent::TextDropped: {
					onTextDropped( event->textdrop.text );
					break;
				}
				case InputEvent::EventsSent: {
					if ( mPathsToLoad.empty() )
						break;

					std::size_t dirCount = 0;
					std::size_t lastDirIdx = std::numeric_limits<std::size_t>::max();
					std::size_t idx = 0;
					for ( const auto& file : mPathsToLoad ) {
						if ( FileSystem::isDirectory( file ) ) {
							dirCount++;
							lastDirIdx = idx;
						}
						idx++;
					}

					bool onlyDirectories = dirCount == mPathsToLoad.size();

					// If only directories has been dropped, just load the last directory dropped
					if ( onlyDirectories ) {
						loadFolder( mPathsToLoad[lastDirIdx] );
					} else {
						int mightBeBinaryCount = 0;
						for ( const auto& file : mPathsToLoad ) {
							if ( !FileSystem::isDirectory( file ) &&
								 !Image::isImageExtension( file ) &&
								 !SoundFileFactory::isKnownFileExtension( file ) &&
								 ( TextDocument::fileMightBeBinary( file ) ||
								   PathHelper::isOpenExternalExtension(
									   FileSystem::fileExtension( file ) ) ) ) {
								mightBeBinaryCount++;
								break;
							}
						}

						if ( mightBeBinaryCount ) {
							UIMessageBox* msgBox = UIMessageBox::New(
								UIMessageBox::OK_CANCEL,
								i18n( "dropped_binary_files_open_warn",
									  "Some of the files seem to be binary.\nDo you want to "
									  "open them as document? Otherwise they will be ignored "
									  "for loading." ) );
							msgBox->getButtonOK()->setText( i18n( "open", "Open" ) );
							msgBox->getButtonOK()->getIcon()->setVisible( false );
							msgBox->getButtonCancel()->setText( i18n( "ignore", "Ignore" ) );
							msgBox->getButtonCancel()->getIcon()->setVisible( false );
							msgBox->on( Event::OnConfirm,
										[this, pathsToLoad = mPathsToLoad]( const Event* ) {
											for ( const auto& file : pathsToLoad ) {
												if ( !FileSystem::isDirectory( file ) )
													onFileDropped( file, true );
											}
										} );
							msgBox->on( Event::OnDiscard,
										[this, pathsToLoad = mPathsToLoad]( const Event* ) {
											for ( const auto& file : pathsToLoad ) {
												if ( !FileSystem::isDirectory( file ) &&
													 !( TextDocument::fileMightBeBinary( file ) ||
														PathHelper::isOpenExternalExtension(
															FileSystem::fileExtension( file ) ) ) )
													onFileDropped( file, true );
											}
										} );
							msgBox->setTitle( i18n( "warning", "Warning" ) );
							msgBox->center();
							msgBox->showWhenReady();
						} else {
							// Load only files even if there are directories
							for ( const auto& file : mPathsToLoad ) {
								if ( !FileSystem::isDirectory( file ) )
									onFileDropped( file, false );
							}
						}
					}

					mPathsToLoad.clear();
					break;
				}
				default:
					break;
			}
		} );

		if ( mConfig.windowState.useLegacyPixelDensity && environmentDensity <= 0.f ) {
			// Older ecode versions used the startup framebuffer scale as a minimum on HiDPI
			// displays.
			const Float backingScale = mWindow->getScale();
			if ( backingScale > pixelDensityOverride ) {
				mWindow->setPixelDensityOverride( backingScale );
				PixelDensity::setPixelDensity( mWindow->getPixelDensity() );
			}
		}
		mUISceneNode = UISceneNode::New( nullptr, true, mThreadPool );
		mLifetime.setDispatcher( mUISceneNode );
		mUISceneNode->setThreadPool( mThreadPool );
		mUISceneNode->setSmoothScrollEnabled( mConfig.ui.smoothScroll );
		mUIColorScheme = mConfig.ui.colorScheme;

		if ( params.language.empty() )
			params.language = mConfig.ui.language;
		if ( !params.language.empty() )
			mUISceneNode->getTranslator().setCurrentLanguage( params.language );
		auto& translator = mUISceneNode->getTranslator();
		mi18nPath = mResPath + "i18n" + FileSystem::getOSSlash();
		for ( LocaleId locale( translator.getCurrentLanguage() ); locale.isValid();
			  locale = locale.fallback() ) {
			if ( locale.getTag() == "en" )
				break;
			const auto langPath = mi18nPath + std::string( locale.getTag() ) + ".xml";
			if ( FileSystem::fileExists( langPath ) )
				translator.loadFromFile( langPath );
		}

		if ( !params.colorScheme.empty() ) {
			mUIColorScheme =
				params.colorScheme == "light"
					? ColorSchemeExtPreference::Light
					: ( params.colorScheme == "dark" ? ColorSchemeExtPreference::Dark
													 : ColorSchemeExtPreference::System );
		}
		mUISceneNode->setColorSchemePreference( mUIColorScheme );

		if ( !mAsyncResourcesLoaded ) {
			std::unique_lock<std::mutex> syntaxLanguagesLock( mAsyncResourcesLoadMutex );
			mAsyncResourcesLoadCond.wait( syntaxLanguagesLock,
										  [this]() { return mAsyncResourcesLoaded; } );
		}
		if ( !mFont || !mFontMono || !mRemixIconFont || !mNoniconsFont || !mCodIconFont ) {
			printf( "Font not found!" );
			Log::error( "Font not found!" );
			return;
		}

		SceneManager::instance()->add( mUISceneNode );

		setTheme( getThemePath() );

		if ( params.css.empty() )
			params.css = mConfigPath + "style.css";

		if ( FileSystem::fileExists( params.css ) ) {
			CSS::StyleSheetParser parser;
			if ( parser.loadFromFile( params.css ) )
				mUISceneNode->combineStyleSheet( parser.getStyleSheet(), false );
		}

		std::string panelUI( String::format( R"css(
		#panel treeview > treeview::row > treeview::cell,
		#panel treeview > treeview::row > table::cell {
			font-size: %s;
		}
		)css",
											 mConfig.ui.panelFontSize.toString() ) );
		mUISceneNode->combineStyleSheet( panelUI, false, APP_LAYOUT_STYLE_MARKER );

		tintTitleBar();

		const auto baseUI = (
#include "applayout.xml.hpp"
		);

		mMenuIconSize = mConfig.ui.fontSize.asPixels( 0, Sizef(), mDisplayDPI );
		mUISceneNode->getUIIconThemeManager()->setCurrentTheme(
			IconManager::init( "ecode", mRemixIconFont, mNoniconsFont, mCodIconFont ) );

		UIWidgetCreator::registerWidget( "searchbar", UISearchBar::New );
		UIWidgetCreator::registerWidget( "locatebar", UILocateBar::New );
		UIWidgetCreator::registerWidget( "globalsearchbar", UIGlobalSearchBar::New );
		UIWidgetCreator::registerWidget( "mainlayout", UIMainLayout::New );
		UIWidgetCreator::registerWidget( "statusbar", UIStatusBar::New );
		UIWidgetCreator::registerWidget( "treeviewfs", UITreeViewFS::New );

		mUISceneNode->loadLayoutFromString( baseUI, nullptr, APP_LAYOUT_STYLE_MARKER );
		mUISceneNode->bind( "main_layout", mMainLayout );
		mUISceneNode->bind( "code_container", mBaseLayout );
		mUISceneNode->bind( "image_container", mImageLayout );
		mUISceneNode->bind( "doc_info", mDocInfo );
		mDocInfoLineAbbr = i18n( "line_abbr", "line" ).toUtf8();
		mDocInfoColAbbr = i18n( "col_abbr", "col" ).toUtf8();
		mUISceneNode->bind( "panel", mSidePanel );
		mUISceneNode->bind( "project_splitter", mProjectSplitter );
		mUISceneNode->bind( "main_menubar", mMenuBar );
		mUISceneNode->on( Event::KeyDown, [this]( const Event* event ) {
			trySendUnlockedCmd( *static_cast<const KeyEvent*>( event ) );
		} );
		if ( params.logLevel == LogLevel::Debug )
			mUISceneNode->setVerbose( true );
		mDocInfo->setVisible( mConfig.editor.showDocInfo );

		mProjectSplitter->setSplitPartition(
			StyleSheetLength( mConfig.windowState.panelPartition ) );
		if ( mConfig.ui.panelPosition == PanelPosition::Right )
			mProjectSplitter->swap();

		if ( !mConfig.ui.showSidePanel )
			showSidePanel( mConfig.ui.showSidePanel );

		updateInputFonts();

		mSplitter = UICodeEditorSplitter::New( this, mUISceneNode, mThreadPool, mColorSchemes,
											   mInitColorScheme );
		mSplitter->setHideTabBarOnSingleTab( mConfig.editor.hideTabBarOnSingleTab );
		mSplitter->setHideTabBar( mConfig.editor.hideTabBar );
		mSplitter->setOpenDocumentsInMainSplit( mConfig.editor.openDocumentsInMainSplit );
		mSplitter->setRestoreEditorSelectionOnFocus( mConfig.editor.restoreEditorSelectionOnFocus );
		mSplitter->setOnTabWidgetCreateCb( [this]( UITabWidget* tabWidget ) {
			tabWidget->setAcceptsDropOfWidgetFn(
				[]( const UIWidget* widget ) { return !widget->hasClass( "debugger-tab" ); } );
			tabWidget->getTabBar()->onDoubleClick(
				[this]( const MouseEvent* ) { mSplitter->createEditorInNewTab(); } );
		} );
		mSplitter->setTabTryCloseCallback( [this]( UIWidget* widget,
												   UITabWidget::FocusTabBehavior focusTabBehavior,
												   std::function<void()> onMsgBoxCloseCb ) -> bool {
			if ( widget == nullptr || widget->getData() == 0 )
				return true;
			if ( auto* detachedTabWidget =
					 mUISceneNode->getRoot()->find<UIWidget>( "detached_tab_widget" );
				 detachedTabWidget && detachedTabWidget->inParentTreeOf( widget ) ) {
				restoreMaximizedTabWidget();
			}
			if ( widget->isType( UI_TYPE_CODEEDITOR ) ) {
				return mSplitter->tryCodeEditorClose( widget->asType<UICodeEditor>(),
													  focusTabBehavior, onMsgBoxCloseCb );
			} else if ( mConfig.term.warnBeforeClosingTab && widget->isType( UI_TYPE_TERMINAL ) ) {
				UITerminal* term = widget->asType<UITerminal>();
				ProcessID pid = term->getTerm()->getProcessId();
				std::string msgBoxId = String::format( "msgbox_%p", this );
				if ( Sys::processHasChildren( pid ) ) {
					if ( nullptr != getUISceneNode()->find( msgBoxId ) )
						return false;

					UIMessageBox* msgBox = UIMessageBox::New(
						UIMessageBox::OK_CANCEL,
						i18n( "terminal_close_warn", "Are you sure you want to close this "
													 "terminal?\nIt's still running a process." ) );
					msgBox->on( Event::OnConfirm, [widget]( auto ) {
						reinterpret_cast<UITab*>( widget->getData() )->removeTab();
					} );

					msgBox->on( Event::OnClose, [this, onMsgBoxCloseCb]( const Event* ) {
						if ( mSplitter->getCurEditor() )
							mSplitter->getCurEditor()->setFocus();
						if ( onMsgBoxCloseCb )
							onMsgBoxCloseCb();
					} );
					msgBox->setTitle( "ecode" );
					msgBox->center();
					msgBox->showWhenReady();
					msgBox->setId( msgBoxId );
					return false;
				}
			}
			return true;
		} );
		mSplitter->setCanCreateSplitFn( [this]( auto, auto ) {
			restoreMaximizedTabWidget();
			return true;
		} );
		mPluginManager->setSplitter( mSplitter );

		Log::info( "Base UI took: %.2f ms", sClock.getElapsedTime().asMilliseconds() );

		mMainSplitter = mUISceneNode->find<UISplitter>( "main_splitter" );
		mMainSplitter->setSplitPartition(
			StyleSheetLength( mConfig.windowState.statusBarPartition ) );
		auto rightPanelSplitter = mUISceneNode->find<UISplitter>( "right_panel_splitter" );
		auto rightPanelContainer = mUISceneNode->find<UILayout>( "right_panel_container" );
		mRightPanel =
			std::make_unique<UIRightPanel>( rightPanelSplitter, rightPanelContainer, &mConfig );
		mStatusBar = mUISceneNode->find<UIStatusBar>( "status_bar" );
		mPluginManager->setMainSplitter( mMainSplitter );

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
		mFileWatcher = new efsw::FileWatcher();
		mFileSystemListener = new FileSystemListener( mSplitter, mFileSystemModel, { mLogsPath } );
		mFileWatcher->addWatch( mPluginsPath, mFileSystemListener );
		mFileWatcher->watch();
		mPluginManager->setFileSystemListener( mFileSystemListener );
		const auto ipcStatus = mIPC.listen(
			ipcEndpoint( mProfileId, Sys::getProcessID() ),
			[this]( const void* data, std::size_t size ) {
				json message = json::parse(
					std::string_view( static_cast<const char*>( data ), size ), nullptr, false );
				if ( message.is_discarded() || message.value( "type", "" ) != "open" ||
					 !message.contains( "path" ) || !message["path"].is_string() )
					return;
				std::string path = message["path"].get<std::string>();
				TextPosition initialPosition;
				bool readOnly = message.value( "read_only", false );
				if ( message.contains( "line" ) && message["line"].is_number_integer() ) {
					initialPosition = TextPosition( message["line"].get<Int64>(),
													message.value<Int64>( "column", 0 ) );
				}
				if ( FileSystem::fileExists( path ) ) {
					mUISceneNode->runOnMainThread(
						[this, path = std::move( path ), initialPosition, readOnly] {
							// Opening through IPC is an explicit activation request, even when
							// the pointer is over this window but another app has keyboard focus.
							if ( !reopen() )
								mWindow->activate();
							loadFileFromPathOrFocus(
								path, true, nullptr,
								[this, initialPosition, readOnly]( UICodeEditor* editor,
																   const std::string& path ) {
									if ( readOnly )
										editor->setLocked( true );
									auto forcePosition = getForcePositionFn( initialPosition );
									if ( forcePosition )
										forcePosition( editor, path );
								},
								readOnly || initialPosition.isValid() ? FileOpenMode::SvgAsText
																	  : FileOpenMode::Default );
						} );
				}
			} );
		if ( ipcStatus != IPC::Status::Done )
			Log::warning( "Failed to initialize IPC listener" );
#endif

		mNotificationCenter = std::make_unique<NotificationCenter>(
			mUISceneNode->find<UILayout>( "notification_center" ), mPluginManager.get() );
		if ( !mKeybindingsController->getError().empty() )
			mNotificationCenter->addNotification( String( mKeybindingsController->getError() ) );

		mDocSearchController = std::make_unique<DocSearchController>( mSplitter, this );
		mDocSearchController->initSearchBar(
			mUISceneNode->find<UISearchBar>( "search_bar" ), mConfig.searchBarConfig,
			mKeybindingsController->getDocumentSearchKeybindings() );

		mGlobalSearchController =
			std::make_unique<GlobalSearchController>( mSplitter, mUISceneNode, this );
		mGlobalSearchController->initGlobalSearchBar(
			mUISceneNode->find<UIGlobalSearchBar>( "global_search_bar" ),
			mConfig.globalSearchBarConfig, mKeybindingsController->getGlobalSearchKeybindings() );

		mUniversalLocator = std::make_unique<UniversalLocator>( mSplitter, mUISceneNode, this );
		mUniversalLocator->initLocateBar( mUISceneNode->find<UILocateBar>( "locate_bar" ),
										  mUISceneNode->find<UITextInput>( "locate_find" ) );

		mStatusTerminalController =
			std::make_unique<StatusTerminalController>( mMainSplitter, mUISceneNode, this );

		mStatusBuildOutputController =
			std::make_unique<StatusBuildOutputController>( mMainSplitter, mUISceneNode, this );

		mStatusAppOutputController =
			std::make_unique<StatusAppOutputController>( mMainSplitter, mUISceneNode, this );

		initImageView();

		mStatusBar->setPluginContextProvider( this );

		mSettings = std::make_unique<SettingsMenu>();
		mSettings->createSettingsMenu( this, mMenuBar );
		if ( mMenuBar->isGlobalMenuBarSupported() )
			mMenuBar->setGlobalMenuBarEnabled( true );

		mSplitter->createEditorWithTabWidget( mBaseLayout );

		mConsole = UIConsole::NewOpt( mFontMono, true, true, 1024 * 10 );
		mConsole->setCommand( "hide", [this]( const auto& ) { consoleToggle(); } );
		mConsole->setQuakeMode( true );
		mConsole->setVisible( false );

		registerUnlockedCommands( *mMainLayout );
		mMainLayout->getKeyBindings().addKeybinds(
			mKeybindingsController->getRealDefaultKeybindings() );

		Log::instance()->setKeepLog( false );
		Log::info( "Complete UI took: %.2f ms", sClock.getElapsedTime().asMilliseconds() );

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
		if ( !params.files.empty() && params.files[0] == "./this.program" ) {
			params.files.erase( params.files.begin() );
		}
#endif

		mFileToOpen = FileSystem::expandTilde( params.fileToOpen );
		mFileToOpenReadOnly = params.readOnly;

		if ( params.terminal && params.files.empty() && params.fileToOpen.empty() ) {
			mTerminalMode = true;
			mTerminalModeSidePanelWasVisible = mConfig.ui.showSidePanel;
			mConfig.ui.showSidePanel = false;
			showSidePanel( false );
			showStatusBar( false );
			if ( mSettings )
				getSettingsMenu()->updateViewMenu();
			initProjectViewEmptyCont();
			mTerminalManager->createNewTerminal();
		} else if ( params.diff ) {
			loadDiffFromPaths( params.files[0], params.files[1] );
			discardEmptyTab();
		} else {
			initProjectTreeView( std::move( params.files ), params.openClean, params.readOnly );
		}
		if ( params.zenMode )
			setZenMode( true );

		Log::info( "Init ProjectTreeView took: %.2f ms", sClock.getElapsedTime().asMilliseconds() );

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
		if ( params.files.empty() || !mFileToOpen.empty() )
			downloadFileWeb(
				mFileToOpen.empty()
					? "https://raw.githubusercontent.com/SpartanJ/eepp/develop/README.md"
					: mFileToOpen );
#else
		// The session restore callback handles the request when saved editors are still loading.
		if ( !mConfig.isRestoringDocuments() )
			loadFileDelayed();
#endif

		if ( mConfig.workspace.checkForUpdatesAtStartup )
			mSettingsActions->checkForUpdates( true );

		mUISceneNode->setInterval(
			[this] {
				if ( mWindow && mThreadPool &&
					 mWindow->getInput()->getElapsedSinceLastKeyboardOrMouseEvent().asSeconds() <
						 60.f ) {
					saveProject( true );
#if EE_PLATFORM == EE_PLATFORM_LINUX && defined( __GLIBC__ )
					mThreadPool->run( [] { malloc_trim( 0 ); } );
#endif
				}
			},
			Seconds( 60.f ) );

		mPluginManager->setUIReady();

		mWindow->runMainLoop( &appLoop, mBenchmarkMode ? 0 : mConfig.context.FrameRateLimit );
	}
}

} // namespace ecode
