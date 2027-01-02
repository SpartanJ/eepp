#include "ecode.hpp"
#include "../appprofileoptions.hpp"
#include "colorschemetranslator.hpp"
#include "customwidgets.hpp"
#include "datetimecontroller.hpp"
#include "featureshealth.hpp"
#include "fontpickercontroller.hpp"
#include "keybindingscontroller.hpp"
#include "pathhelper.hpp"
#include "plugins/debugger/statusdebuggercontroller.hpp"
#include "settingsactions.hpp"
#include "settingsmenu.hpp"
#include "settingspanel.hpp"
#include "uidesignpreviewtab.hpp"
#include "uidownloadwindow.hpp"
#include "uirightpanel.hpp"
#include "uitreeviewfs.hpp"
#include "uiwelcomescreen.hpp"
#include <algorithm>
#include <cctype>
#include <eepp/audio/soundfilefactory.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/network/http.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/appprofile.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/logfilefamily.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uimenu.hpp>
#include <eepp/ui/uimenucheckbox.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uitab.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/cursor.hpp>
#include <eepp/window/cursormanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>

using namespace EE::Audio;

namespace ecode {

App* App::sInstance = nullptr;
Clock App::sClock;

App* App::instance() {
	return sInstance;
}

App* App::create( size_t jobs, const std::vector<std::string>& args ) {
	eeASSERT( sInstance == nullptr );
	sInstance = eeNew( App, ( jobs, args ) );
	return sInstance;
}

void App::destroy() {
	eeSAFE_DELETE( sInstance );
}

std::string App::getKeybind( const std::string& command ) {
	return mKeybindingsController->getKeybind( command );
}

const std::unordered_map<std::string, std::string>& App::getStatusBarKeybindings() const {
	return mKeybindingsController->getStatusBarKeybindings();
}

bool App::onCloseRequestCallback( EE::Window::Window* ) {
	if ( mClosing )
		return true;
	if ( mSplitter->isAnyEditorDirty() &&
		 ( !mConfig.workspace.sessionSnapshot || mCurrentProject.empty() ) ) {
		if ( mCloseMsgBox )
			return false;
		mCloseMsgBox = UIMessageBox::New(
			UIMessageBox::OK_CANCEL,
			i18n( "confirm_ecode_exit",
				  "Do you really want to close the code editor?\nAll changes will be lost." )
				.unescape() );
		mCloseMsgBox->on( Event::OnConfirm, [this]( const Event* ) {
			saveProject();
			saveConfig();
			beginClosing();
			mWindow->close();
		} );
		mCloseMsgBox->on( Event::OnWindowClose, [this]( auto ) { mCloseMsgBox = nullptr; } );
		mCloseMsgBox->setTitle(
			String::format( i18n( "close_title", "Close %s?" ).toUtf8(), mWindowTitle ) );
		mCloseMsgBox->center();
		mCloseMsgBox->showWhenReady();
		return false;
	} else if ( mConfig.term.warnBeforeClosingTab && isAnyTerminalDirty() ) {
		if ( mCloseMsgBox )
			return false;
		mCloseMsgBox = UIMessageBox::New( UIMessageBox::OK_CANCEL,
										  i18n( "confirm_ecode_exit_terminal_close_warn",
												"Do you really want to close the code editor?\nAt "
												"least one terminal is still running a process." )
											  .unescape() );

		mCloseMsgBox->on( Event::OnConfirm, [this]( const Event* ) {
			saveProject();
			saveConfig();
			beginClosing();
			mWindow->close();
		} );
		mCloseMsgBox->on( Event::OnWindowClose, [this]( auto ) { mCloseMsgBox = nullptr; } );
		mCloseMsgBox->setTitle(
			String::format( i18n( "close_title", "Close %s?" ).toUtf8(), mWindowTitle ) );
		mCloseMsgBox->center();
		mCloseMsgBox->showWhenReady();
		return false;
	} else {
		saveProject();
		saveConfig();
		beginClosing();
		return true;
	}
}

void App::beginClosing() {
	if ( mClosing )
		return;
	mClosing = true;
	if ( mPluginManager )
		mPluginManager->beginShutdown();
}

void App::setAppTitle( const std::string& title ) {
	std::string fullTitle( mWindowTitle );
	if ( !mCurrentProjectName.empty() && mCurrentProject != getPlaygroundPath() )
		fullTitle += " - " + mCurrentProjectName;

	if ( !title.empty() )
		fullTitle += " - " + title;

	if ( mBenchmarkMode )
		fullTitle += " - " + String::toString( mWindow->getFPS() ) + " FPS";

	if ( mCurWindowTitle != fullTitle ) {
		mCurWindowTitle = fullTitle;
		if ( Engine::isMainThread() ) {
			mWindow->setTitle( fullTitle );
		} else {
			mLifetime.weakHandle().run(
				[fullTitle]( App* app ) { app->mWindow->setTitle( fullTitle ); } );
		}
	}
}

UIFileDialog* App::openFileDialog( bool registerEvents, const std::string& filePattern ) {
	UIFileDialog* dialog = UIFileDialog::New(
		UIFileDialog::DefaultFlags |
			( mConfig.ui.nativeFileDialogs ? UIFileDialog::UseNativeFileDialog : 0 ),
		filePattern, getDefaultFileDialogFolder() );
	dialog->setWindowFlags( UI_WIN_DEFAULT_FLAGS | UI_WIN_MAXIMIZE_BUTTON | UI_WIN_MODAL );
	dialog->setTitle( i18n( "open_file", "Open File" ) );
	dialog->setCloseShortcut( KEY_ESCAPE );
	dialog->setSingleClickNavigation( mConfig.editor.singleClickNavigation );
	if ( registerEvents ) {
		dialog->setAllowsMultiFileSelect( true );
		dialog->on( Event::OpenFile, [this]( const Event* event ) {
			auto files = event->getNode()->asType<UIFileDialog>()->getFullPaths();
			for ( const auto& file : files ) {
				mLastFileFolder = FileSystem::fileRemoveFileName( file );
				loadFileFromPath( file );
			}
		} );
	}
	dialog->on( Event::OnWindowClose, [this]( const Event* ) {
		if ( App::instance() && mSplitter && mSplitter->getCurWidget() &&
			 !SceneManager::instance()->isShuttingDown() )
			mSplitter->getCurWidget()->setFocus();
	} );
	dialog->center();
	dialog->show();
	return dialog;
}

std::string App::getDefaultFileDialogFolder() const {
	return mLastFileFolder.empty() ? getLastUsedFolder() : mLastFileFolder;
}

std::string App::getDefaultScreenshotPath() const {
	std::string path( mConfigPath );
	FileSystem::dirAddSlashAtEnd( path );
	path += "screenshots";
	FileSystem::dirAddSlashAtEnd( path );
	return path;
}

std::string App::getLastUsedFolder() const {
	if ( !mCurrentProject.empty() && mCurrentProject != getPlaygroundPath() )
		return mCurrentProject;
	if ( !mRecentFolders.empty() )
		return mRecentFolders.front();
	return ".";
}

void App::insertRecentFolder( const std::string& rpath ) {
	if ( mIncognito )
		return;
	auto found = std::find( mRecentFolders.begin(), mRecentFolders.end(), rpath );
	if ( found != mRecentFolders.end() )
		mRecentFolders.erase( found );
	mRecentFolders.insert( mRecentFolders.begin(), rpath );
	if ( mRecentFolders.size() > 10 )
		mRecentFolders.resize( 10 );
}

void App::openFolderDialog() {
	UIFileDialog* dialog = UIFileDialog::New(
		UIFileDialog::DefaultFlags | UIFileDialog::AllowFolderSelect |
			UIFileDialog::ShowOnlyFolders |
			( mConfig.ui.nativeFileDialogs ? UIFileDialog::UseNativeFileDialog : 0 ),
		"*", getLastUsedFolder() );
	dialog->setWindowFlags( UI_WIN_DEFAULT_FLAGS | UI_WIN_MAXIMIZE_BUTTON | UI_WIN_MODAL );
	dialog->setTitle( i18n( "open_folder", "Open Folder" ) );
	dialog->setCloseShortcut( KEY_ESCAPE );
	dialog->setSingleClickNavigation( mConfig.editor.singleClickNavigation );
	dialog->on( Event::OpenFile, [this]( const Event* event ) {
		String path( event->getNode()->asType<UIFileDialog>()->getFullPath() );
		if ( FileSystem::isDirectory( path ) )
			loadFolder( path );
	} );
	dialog->on( Event::OnWindowClose, [this]( const Event* ) {
		if ( App::instance() && mSplitter && mSplitter->getCurWidget() &&
			 !SceneManager::instance()->isShuttingDown() )
			mSplitter->getCurWidget()->setFocus();
	} );
	dialog->center();
	dialog->show();
}

void App::openFontDialog( std::string& fontPath, bool loadingMonoFont, bool terminalFont,
						  std::function<void()> onFinish, bool pickFontSize ) {
	mFontPickerController->openFontDialog( fontPath, loadingMonoFont, terminalFont,
										   std::move( onFinish ), pickFontSize );
}

void App::updateInputFonts() {
	FontTrueType* font = mConfig.ui.editorFontInInputFields ? mFontMono : mFont;

	if ( auto locateFind = mUISceneNode->find<UITextInput>( "locate_find" ) )
		locateFind->setFont( font );

	if ( auto searchFind = mUISceneNode->find<UITextInput>( "search_find" ) )
		searchFind->setFont( font );

	if ( auto searchReplace = mUISceneNode->find<UITextInput>( "search_replace" ) )
		searchReplace->setFont( font );

	if ( auto globalSearchFind = mUISceneNode->find<UITextInput>( "global_search_find" ) )
		globalSearchFind->setFont( font );

	if ( auto globalSearchWhere = mUISceneNode->find<UITextInput>( "global_search_where" ) )
		globalSearchWhere->setFont( font );
}

void App::downloadFileWebDialog() {
	UIMessageBox* msgBox =
		UIMessageBox::New( UIMessageBox::INPUT, i18n( "please_enter_file_url_ellipsis",
													  "Please enter the file URL..." ) );

	msgBox->setTitle( mWindowTitle );
	msgBox->getTextInput()->setHint( i18n( "any_https_or_http_url", "Any https or http URL" ) );
	msgBox->setCloseShortcut( { KEY_ESCAPE, KEYMOD_NONE } );
	msgBox->setMinWindowSize( Sizef( 300, 50 ) );
	msgBox->getLayoutCont()->setLayoutWidthPolicy( SizePolicy::MatchParent );
	msgBox->getLayoutCont()->getFirstWidget()->asType<UIWidget>()->setLayoutWidthPolicy(
		SizePolicy::MatchParent );
	msgBox->center();
	msgBox->showWhenReady();
	msgBox->on( Event::OnConfirm, [this, msgBox]( const Event* ) {
		std::string url( msgBox->getTextInput()->getText().toUtf8() );
		downloadFileWeb( url );
		if ( mSplitter->getCurWidget() )
			mSplitter->getCurWidget()->setFocus();
		msgBox->closeWindow();
	} );
}

void App::resetPanelsPartitions() {
	if ( mProjectSplitter ) {
		mConfig.windowState.panelPartition = "15%";
		mProjectSplitter->setSplitPartition(
			StyleSheetLength( mConfig.windowState.panelPartition ) );
	}
	if ( mMainSplitter ) {
		mConfig.windowState.statusBarPartition = "85%";
		mMainSplitter->setSplitPartition(
			StyleSheetLength( mConfig.windowState.statusBarPartition ) );
	}
}

void App::downloadFileWeb( const std::string& url ) {
	UIDownloadWindow::downloadFileWeb( url );
}

void App::maximizeTabWidget() {
	UITabWidget* curTabWidget = mSplitter->getCurTabWidget();
	if ( !curTabWidget || mUISceneNode->getRoot()->hasChild( "detached_tab_widget_win" ) )
		return;

	UIWindow::StyleConfig winCfg;
	winCfg.WinFlags = UI_WIN_SHADOW | UI_WIN_MODAL | UI_WIN_EPHEMERAL | UI_WIN_NO_DECORATION;
	UIWindow* win = UIWindow::NewOpt( UIWindow::SIMPLE_LAYOUT, winCfg );
	mMaximizedTabWidgetWindow = win;
	mMaximizedTabWidget = curTabWidget;
	win->setPixelsSize( getUISceneNode()->getPixelsSize() - PixelDensity::dpToPx( 64 ) );
	win->setId( "detached_tab_widget_win" );
	win->addClass( "tab_widget_cont" );
	win->getModalWidget()->addClass( "shadowbg" );
	win->getModalWidget()->onClick( [this]( auto ) {
		if ( App::instance() )
			restoreMaximizedTabWidget();
	} );
	win->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_LEFT | UI_ANCHOR_BOTTOM | UI_ANCHOR_RIGHT );
	win->toFront();
	win->center();
	win->setKeyBindingCommand( "close-maximized-tab-widget", [this] {
		if ( App::instance() )
			restoreMaximizedTabWidget();
	} );
	win->getKeyBindings().addKeybind( { KEY_ESCAPE }, "close-maximized-tab-widget" );
	win->setCheckEphemeralCloseFn( []( Node* focusNode ) {
		if ( focusNode->isType( UI_TYPE_POPUPMENU ) && focusNode->getId() != "settings_menu" )
			return false;
		if ( focusNode->getSceneNode()->isUISceneNode() ) {
			UISceneNode* sceneNode = static_cast<UISceneNode*>( focusNode->getSceneNode() );
			auto wtv = sceneNode->getRoot()->hasChild( "widget-tree-view" );
			if ( wtv && ( focusNode == wtv || wtv->inParentTreeOf( focusNode ) ) )
				return false;
		}
		return true;
	} );
	auto tabWidgetParent = curTabWidget->getParent();
	bool wasFirstSplit = tabWidgetParent->isType( UI_TYPE_SPLITTER ) &&
						 tabWidgetParent->asType<UISplitter>()->getFirstWidget() == curTabWidget;
	auto nodeLink = UINodeLink::NewLink( curTabWidget );
	mMaximizedTabWidgetLink = nodeLink;
	if ( wasFirstSplit )
		nodeLink->setClass( "was_first_split" );
	curTabWidget->setParent( win );
	curTabWidget->setId( "detached_tab_widget" );
	curTabWidget->setPixelsPosition( Vector2f::Zero );
	curTabWidget->setPixelsSize( win->getContainer()->getPixelsSize() );
	curTabWidget->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_LEFT | UI_ANCHOR_BOTTOM | UI_ANCHOR_RIGHT );
	if ( !curTabWidget->inParentTreeOf( getUISceneNode()->getEventDispatcher()->getFocusNode() ) )
		curTabWidget->getTabSelected()->getOwnedWidget()->setFocus();
	win->on( Event::OnWindowClose, [this]( auto ) {
		if ( App::instance() )
			restoreMaximizedTabWidget();
	} );
	nodeLink->setParent( tabWidgetParent );
	nodeLink->setId( "nodelink_tab_widget" );
	if ( wasFirstSplit && tabWidgetParent->isType( UI_TYPE_SPLITTER ) )
		tabWidgetParent->asType<UISplitter>()->swap();

	UIImage* fullscreenImg = UIImage::New();
	fullscreenImg->unsetFlags( UI_AUTO_SIZE );
	fullscreenImg->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	fullscreenImg->setParent( win );
	fullscreenImg->setSize( { 24, curTabWidget->getTabBar()->getSize().getHeight() } );
	fullscreenImg->setPosition( { curTabWidget->getSize().getWidth() - 24, 0 } );
	fullscreenImg->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	fullscreenImg->setDrawable( findIcon( "fullscreen", PixelDensity::dpToPx( 16 ) ) );
	fullscreenImg->setVerticalAlign( UI_VALIGN_CENTER );
	fullscreenImg->setHorizontalAlign( UI_HALIGN_CENTER );
	fullscreenImg->addClass( "pseudo_anchor" );
	fullscreenImg->toFront();
	fullscreenImg->onClick( [this]( auto ) {
		restoreMaximizedTabWidget();
		getUISceneNode()->getWindow()->getCursorManager()->set( Cursor::SysType::SysArrow );
	} );
}

void App::restoreMaximizedTabWidget() {
	if ( !App::instance() || !SceneManager::isActive() )
		return;
	if ( !mMaximizedTabWidgetLink || !mMaximizedTabWidget )
		return;
	auto* nodeLink = mMaximizedTabWidgetLink;
	auto* curTabWidget = mMaximizedTabWidget;
	auto* win = mMaximizedTabWidgetWindow;
	auto* splitterParent = nodeLink->getParent();
	nodeLink->setParent( mUISceneNode );
	curTabWidget->setParent( splitterParent );
	curTabWidget->setAnchors( 0 );
	curTabWidget->setId( "" );
	if ( nodeLink->hasClass( "was_first_split" ) && splitterParent->isType( UI_TYPE_SPLITTER ) ) {
		splitterParent->asType<UISplitter>()->swap();
	}
	nodeLink->close();
	mMaximizedTabWidgetLink = nullptr;
	mMaximizedTabWidget = nullptr;
	mMaximizedTabWidgetWindow = nullptr;
	if ( win && !win->isClosing() )
		win->close();
}

std::pair<bool, std::string> App::generateConfigPath() {
	if ( !mProfilePath.empty() ) {
		std::string path = mProfilePath;
		if ( FileSystem::fileExists( path ) && !FileSystem::isDirectory( path ) )
			return { false, Sys::getConfigPath( "ecode" ) };

		if ( !AppProfile::ensureDirectory( path ) ) {
			path = Sys::getTempPath();
			path += "ecode_portable";
			if ( !AppProfile::ensureDirectory( path ) )
				return { false, Sys::getConfigPath( "ecode" ) };
		}

		return { true, path };
	}

	return { true, Sys::getConfigPath( "ecode" ) };
}

bool App::isAnyStatusBarSectionVisible() const {
	return ( mMainSplitter && mMainSplitter->getLastWidget() != nullptr ) ||
		   mStatusBar->querySelector( ".selected" ) != nullptr;
}

bool App::loadConfig( const LogLevel& logLevel, const Sizeu& displaySize, bool sync,
					  bool stdOutLogs, bool disableFileLogs, LogFileFamily& logFileFamily ) {
	auto [ok, configPath] = generateConfigPath();
	mConfigPath = std::move( configPath );
	mPortableModeFailed = !ok;
	bool firstRun = false;
	if ( !FileSystem::fileExists( mConfigPath ) ) {
		FileSystem::makeDir( mConfigPath );
		firstRun = true;
	}
	FileSystem::dirAddSlashAtEnd( mConfigPath );
	mPluginsPath = mConfigPath + "plugins";
	mLanguagesPath = mConfigPath + "languages";
	auto& themesPath = mUIThemeDirectories[0];
	themesPath = mConfigPath + "themes";
	mUIThemeDirectories[1] = mResPath + "ui/themes/";
	mScriptsPath = mConfigPath + "scripts";
	mPlaygroundPath = mConfigPath + "playground";
	mProfileId = MD5::fromString( FileSystem::getRealPath( mConfigPath ) ).toHexString();
	mColorSchemesPath = mConfigPath + "editor" + FileSystem::getOSSlash() + "colorschemes" +
						FileSystem::getOSSlash();
	mTerminalManager = std::make_unique<TerminalManager>( this );
	mTerminalManager->setTerminalColorSchemesPath( mConfigPath + "terminal" +
												   FileSystem::getOSSlash() + "colorschemes" +
												   FileSystem::getOSSlash() );
	mTerminalManager->setUseFrameBuffer( mUseFrameBuffer );

	if ( !FileSystem::fileExists( mPluginsPath ) )
		FileSystem::makeDir( mPluginsPath );
	FileSystem::dirAddSlashAtEnd( mPluginsPath );

	if ( !FileSystem::fileExists( mLanguagesPath ) )
		FileSystem::makeDir( mLanguagesPath );
	FileSystem::dirAddSlashAtEnd( mLanguagesPath );

	if ( !FileSystem::fileExists( themesPath ) )
		FileSystem::makeDir( themesPath );
	FileSystem::dirAddSlashAtEnd( themesPath );

	if ( !FileSystem::fileExists( mScriptsPath ) )
		FileSystem::makeDir( mScriptsPath );
	FileSystem::dirAddSlashAtEnd( mScriptsPath );

	if ( !FileSystem::fileExists( mPlaygroundPath ) )
		FileSystem::makeDir( mPlaygroundPath );
	FileSystem::dirAddSlashAtEnd( mPlaygroundPath );

	mConfig.loadLoggingConfig( mConfigPath );
	mLogsPath =
		disableFileLogs ? std::string{} : logFileFamily.acquire( mConfigPath + "ecode.log" );

	Log::create( mLogsPath, logLevel, stdOutLogs, !mLogsPath.empty(),
				 mLogsPath.empty() ? LogRotationConfig{} : mConfig.logging.rotation() );

	Log::instance()->setKeepLog( true );

	if ( !mArgs.empty() ) {
		std::string strargs( String::join( mArgs ) );
		Log::info( "ecode starting with these command line arguments: %s", strargs );
	}

	initPluginManager();

	std::string keybindingsPath;
	mConfig.load( mConfigPath, keybindingsPath, mInitColorScheme, mRecentFiles, mRecentFolders,
				  mResPath, mPluginManager.get(), displaySize.asInt(), sync );
	mKeybindingsController->setPath( std::move( keybindingsPath ) );
	applyLogRotationConfig();
	defaultResourceScope().getFontService().setHinting( mConfig.ui.fontHinting );
	defaultResourceScope().getFontService().setAntialiasing( mConfig.ui.fontAntialiasing );

	return firstRun;
}

void App::applyLogRotationConfig() {
	if ( !mLogsPath.empty() )
		Log::instance()->setRotationConfig( mConfig.logging.rotation() );
}

void App::saveConfig() {
	if ( !mCurrentProject.empty() )
		saveSidePanelTabsOrder();
	if ( mRightPanel )
		mRightPanel->saveState();

	mConfig.save(
		mRecentFiles, mRecentFolders,
		mProjectSplitter ? mProjectSplitter->getSplitPartition().toString() : "15%",
		mStatusBar ? mStatusBar->getPanelContractedPartition().toString()
				   : ( mMainSplitter ? mMainSplitter->getSplitPartition().toString() : "85%" ),
		mWindow, mSplitter ? mSplitter->getCurrentColorSchemeName() : mConfig.editor.colorScheme,
		mDocSearchController->getSearchBarConfig(),
		mGlobalSearchController->getGlobalSearchBarConfig(), mPluginManager.get(), mTerminalMode );
}

ProjectDirectoryTree* App::getDirTree() const {
	return mDirTree ? mDirTree.get() : nullptr;
}

std::shared_ptr<ThreadPool> App::getThreadPool() const {
	return mThreadPool;
}

void App::closeApp() {
	reopen();
	if ( onCloseRequestCallback( mWindow ) )
		mWindow->close();
}

bool App::reopen() {
	if ( !mHiddenOnClose || !mWindow->isOpen() || mClosing )
		return false;
	mHiddenOnClose = false;
	mWindow->activate();
	mUISceneNode->invalidate( nullptr );
	return true;
}

void App::onReady() {
	// Plugin reload is only available right after we render the first frame and the editor is ready
	// to run.
	mPluginManager->setPluginReloadEnabled( true );
	Log::info( "App Ready" );

	if ( mPortableModeFailed ) {
		const bool profileIsFile = !mProfilePath.empty() &&
								   FileSystem::fileExists( mProfilePath ) &&
								   !FileSystem::isDirectory( mProfilePath );
		UIMessageBox* msg = UIMessageBox::New(
			UIMessageBox::OK,
			profileIsFile
				? String( String::format( i18n( "profile_path_is_file",
												"The profile path is a file, not a directory:\n%s" )
											  .toUtf8()
											  .c_str(),
										  mProfilePath.c_str() ) )
				: i18n( "portable_mode_failed", "Portable Mode failed.\nPlease check that the "
												"application directory has write permissions." ) );
		msg->setTitle( "Error" );
		msg->setCloseShortcut( { KEY_ESCAPE, 0 } );
		msg->showWhenReady();
	}
}

void App::mainLoop() {
	mWindow->getInput()->update();
	SceneManager::instance()->update();

	if ( unlikely( mFirstUpdate ) ) {
		Log::info( "First update took: %.2f ms", sClock.getElapsedTime().asMilliseconds() );
		mFirstUpdate = false;
	}

	// Complete one initialization frame even when launched minimized: onReady() enables plugin
	// reload only after the first draw. Later minimized frames can remain idle.
	if ( ( !mHiddenOnClose || mWindow->isVisible() ) &&
		 ( mFirstFrame || !mWindow->isMinimized() ) &&
		 ( mFirstFrame || SceneManager::instance()->getUISceneNode()->invalidated() ||
		   mBenchmarkMode ) ) {
		mWindow->clear();
		SceneManager::instance()->draw();
		mWindow->display();
		if ( mWindow->isVisible() )
			mIdleWaiter.markActive();
		if ( unlikely( mFirstFrame ) ) {
			Log::info( "First frame took: %.2f ms", sClock.getElapsedTime().asMilliseconds() );
			mFirstFrame = false;
			onReady();
		}
	} else {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
		mIdleWaiter.wait( mWindow, false, SceneManager::instance()->getNextUpdateTime() );
#endif
	}

	if ( mBenchmarkMode && mSecondsCounter.getElapsedTime() >= Seconds( 1 ) ) {
		setAppTitle( mWindowTitle );
		mSecondsCounter.restart();
	}
}

void App::onFileDropped( std::string file, bool openBinaryAsDocument ) {
	Vector2f mousePos( mUISceneNode->getEventDispatcher()->getMousePosf() );
	Node* node = mUISceneNode->overFind( mousePos );
	UIWidget* widget = mSplitter->getCurWidget();
	UITab* tab = mSplitter->isDocumentOpen( file );
	UICodeEditor* codeEditor = nullptr;

	if ( tab && tab->getTabWidget() ) {
		tab->getTabWidget()->setTabSelected( tab );
		return;
	}

	if ( !node )
		node = widget;

	bool doesntNeedEmptyEditor =
		( Image::isImageExtension( file ) &&
		  ( mConfig.ui.openSvgAsImage || FileSystem::fileExtension( file ) != "svg" ) ) ||
		SoundFileFactory::isKnownFileExtension( file );
	// Only reuse document editors. Other code editors (a commit message box, a dialog input) must
	// not receive the dropped file.
	if ( node && node->isType( UI_TYPE_CODEEDITOR ) &&
		 mSplitter->editorExists( node->asType<UICodeEditor>() ) ) {
		codeEditor = node->asType<UICodeEditor>();
		if ( ( codeEditor->getDocument().isLoading() || codeEditor->getDocument().hasFilepath() ||
			   !codeEditor->getDocument().isEmpty() ) &&
			 !doesntNeedEmptyEditor ) {
			auto d = mSplitter->createCodeEditorInTabWidget(
				mConfig.editor.openDocumentsInMainSplit
					? mSplitter->getPreferredTabWidget()
					: mSplitter->tabWidgetFromEditor( codeEditor ) );
			codeEditor = d.second;
			tab = d.first;
		}
	} else if ( widget && widget->isType( UI_TYPE_TERMINAL ) ) {
		if ( !Image::isImageExtension( file ) && !SoundFileFactory::isKnownFileExtension( file ) &&
			 !doesntNeedEmptyEditor ) {
			auto d =
				mSplitter->createCodeEditorInTabWidget( mSplitter->tabWidgetFromWidget( widget ) );
			codeEditor = d.second;
			tab = d.first;
		}
	} else if ( !doesntNeedEmptyEditor ) {
		auto d = mSplitter->createEditorInNewTab();
		codeEditor = d.second;
		tab = d.first;
	}

	loadFileFromPath(
		file, false, codeEditor,
		[this, tab]( UICodeEditor* editor, const std::string& ) {
			if ( tab )
				tab->setTabSelected();
			else {
				UITab* tab = mSplitter->tabFromEditor( editor );
				if ( tab )
					tab->setTabSelected();
			}
		},
		openBinaryAsDocument ? FileOpenMode::BinaryAsDocument : FileOpenMode::Default );
}

void App::onTextDropped( String text ) {
	Vector2f mousePos( mUISceneNode->getEventDispatcher()->getMousePosf() );
	Node* node = mUISceneNode->overFind( mousePos );
	UICodeEditor* codeEditor =
		mSplitter->curEditorExistsAndFocused() ? mSplitter->getCurEditor() : nullptr;
	if ( node && node->isType( UI_TYPE_CODEEDITOR ) )
		codeEditor = node->asType<UICodeEditor>();
	if ( codeEditor && !text.empty() ) {
		if ( text[text.size() - 1] != '\n' )
			text += '\n';
		codeEditor->getDocument().textInput( text );
	}
}

App::App( const size_t& jobs, const std::vector<std::string>& args ) :
	mArgs( args ),
	mLifetime( this, nullptr ),
	mKeybindingsController( std::make_unique<KeybindingsController>( this ) ),
	mThreadPool(
		ThreadPool::createShared( jobs > 0 ? jobs : eemax<int>( 4, Sys::getCPUCount() ) ) ),
	mDateTimeController( std::make_unique<DateTimeController>( this ) ),
	mFontPickerController( std::make_unique<FontPickerController>( this ) ),
	mSettingsActions( std::make_unique<SettingsActions>( this ) ) {
	if ( SystemFontResolver::isEnabled() )
		mThreadPool->run( [] { SystemFontResolver::instance()->warmUp(); } );
}

App::~App() {
	if ( mWindow )
		Engine::instance()->getPlatformHelper()->setApplicationReopenCallback( {} );
	mLifetime.invalidate();
	sInstance = nullptr;
	mDestroyingApp = true;
	mIPC.close();
	// The widgets are destroyed after the application, with their scene.
	forEachDesignPreview( []( auto* preview ) { preview->disconnect(); } );

	if ( mProjectBuildManager )
		mProjectBuildManager.reset();

	Http::setThreadPool( nullptr );
	mThreadPool.reset();

	if ( mFileWatcher ) {
		Lock l( mWatchesLock );
		delete mFileWatcher;
		mFileWatcher = nullptr;
	}
	if ( mDirTree )
		mDirTree->resetPluginManager();
	mPluginManager.reset();
	eeSAFE_DELETE( mSplitter );

	if ( mFileSystemListener ) {
		delete mFileSystemListener;
		mFileSystemListener = nullptr;
	}
	mDirTree.reset();

	if ( mFirstInstance )
		FileSystem::fileRemove( firstInstanceIndicatorPath() );
}

void App::updateRecentButtons() {
	updateOpenRecentFolderBtn();

	if ( mSplitter ) {
		mSplitter->forEachWidgetType(
			static_cast<UINodeType>( CustomWidgets::UI_TYPE_WELCOME_TAB ), []( UIWidget* widget ) {
				UIWelcomeScreen* welcomeTab = static_cast<UIWelcomeScreen*>( widget );
				welcomeTab->refresh();
			} );
	}
}

void App::updateRecentFiles() {
	UINode* node = nullptr;
	if ( mSettings && mSettings->getSettingsMenu() &&
		 ( node = mSettings->getSettingsMenu()->getItemId( "menu-recent-files" ) ) ) {
		UIMenuSubMenu* uiMenuSubMenu = static_cast<UIMenuSubMenu*>( node );
		UIMenu* menu = uiMenuSubMenu->getSubMenu();
		uiMenuSubMenu->setEnabled( !mRecentFiles.empty() );
		menu->removeAll();
		menu->removeEventsOfType( Event::OnItemClicked );
		if ( mRecentFiles.empty() )
			return;
		menu->add( i18n( "reopen_closed_document", "Reopen Closed Document" ), nullptr,
				   getKeybind( "reopen-closed-tab" ) )
			->setId( "reopen-closed-tab" )
			->setEnabled( !mRecentClosedFiles.empty() );
		menu->addSeparator();
		for ( const auto& file : mRecentFiles ) {
			if ( ( FileSystem::fileExists( file ) && !FileSystem::isDirectory( file ) ) ||
				 String::startsWith( file, "https://" ) || String::startsWith( file, "http://" ) )
				menu->add( file );
		}
		menu->addSeparator();
		menu->add( i18n( "clear_menu", "Clear Menu" ) )->setId( "clear-menu" );
		menu->on( Event::OnItemClicked, [this]( const Event* event ) {
			if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
				return;
			const std::string& id = event->getNode()->asType<UIMenuItem>()->getId();
			if ( id == "reopen-closed-tab" ) {
				reopenClosedTab();
			} else if ( id == "clear-menu" ) {
				mRecentFiles.clear();
				updateRecentFiles();
				updateRecentButtons();
			} else {
				const String& txt = event->getNode()->asType<UIMenuItem>()->getText();
				std::string path( txt.toUtf8() );
				if ( ( FileSystem::fileExists( path ) && !FileSystem::isDirectory( path ) ) ||
					 String::startsWith( path, "https://" ) ||
					 String::startsWith( path, "http://" ) ) {
					loadFileFromPathOrFocus( path );
				} else {
					auto msgBox = UIMessageBox::New(
						UIMessageBox::YES_NO,
						i18n( "file_does_not_exists_anymore_recreate",
							  "File does not exists anymore.\nDo you want to recreate it?" ) );
					msgBox->setTitle( i18n( "file_not_found", "File not found" ) );
					msgBox->on( Event::OnConfirm, [path, this]( auto ) {
						FileSystem::fileWrite( path, "" );
						loadFileFromPathOrFocus( path );
					} );
					msgBox->center();
					msgBox->showWhenReady();
					updateRecentFiles();
				}
			}
		} );
	}
}

void App::updateRecentFolders() {
	UINode* node = nullptr;
	updateOpenRecentFolderBtn();
	if ( mSettings && mSettings->getSettingsMenu() &&
		 ( node = mSettings->getSettingsMenu()->getItemId( "recent-folders" ) ) ) {
		UIMenuSubMenu* uiMenuSubMenu = static_cast<UIMenuSubMenu*>( node );
		UIMenu* menu = uiMenuSubMenu->getSubMenu();
		uiMenuSubMenu->setEnabled( !mRecentFolders.empty() );
		menu->removeAll();
		menu->removeEventsOfType( Event::OnItemClicked );
		if ( mRecentFolders.empty() )
			return;
		for ( const auto& file : mRecentFolders ) {
			if ( FileSystem::fileExists( file ) && FileSystem::isDirectory( file ) )
				menu->add( file );
		}
		menu->addSeparator();
		menu->add( i18n( "clear_menu", "Clear Menu" ) )->setId( "clear-menu" );
		menu->addCheckBox(
				i18n( "restore_last_session_at_startup", "Restart last session at startup" ) )
			->setActive( mConfig.workspace.restoreLastSession )
			->setId( "restore-last-session-at-startup" );
		menu->on( Event::OnItemClicked, [this]( const Event* event ) {
			if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
				return;
			const std::string& id = event->getNode()->asType<UIMenuItem>()->getId();
			if ( id == "clear-menu" ) {
				mRecentFolders.clear();
				updateRecentFolders();
				updateRecentButtons();
			} else if ( id == "restore-last-session-at-startup" ) {
				mConfig.workspace.restoreLastSession =
					event->getNode()->asType<UIMenuCheckBox>()->isActive();
			} else {
				UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
				const String& txt = item->getText();
				loadFolder( txt,
							item->getUISceneNode()->getWindow()->getInput()->isShiftPressed() );
			}
		} );
	}
}

void App::showSidePanel( bool show ) {
	show = show && !mZenMode;
	if ( show == mSidePanel->isVisible() )
		return;

	if ( show ) {
		mSidePanel->setVisible( true );
		mSidePanel->setParent( mProjectSplitter );
		mProjectSplitter->swap();
	} else {
		mSidePanel->setVisible( false );
		mSidePanel->setParent( mUISceneNode->getRoot() );
	}
}

void App::showStatusBar( bool show ) {
	show = show && !mZenMode;
	if ( show == mStatusBar->isVisible() )
		return;
	mStatusBar->setVisible( show );
}

ProjectBuildManager* App::getProjectBuildManager() const {
	return mProjectBuildManager ? mProjectBuildManager.get() : nullptr;
}

UITabWidget* App::getSidePanel() const {
	return mSidePanel;
}

const std::string& App::getFileToOpen() const {
	return mFileToOpen;
}

void App::switchSidePanel() {
	mConfig.ui.showSidePanel = !mConfig.ui.showSidePanel;
	mSettings->updateViewMenu();
	showSidePanel( mConfig.ui.showSidePanel );
}

void App::switchStatusBar() {
	mConfig.ui.showStatusBar = !mConfig.ui.showStatusBar;
	mSettings->updateViewMenu();
	updateDocInfoLocation();
	showStatusBar( mConfig.ui.showStatusBar );
}

void App::switchMenuBar() {
	mConfig.ui.showMenuBar = !mConfig.ui.showMenuBar;
	mSettings->updateMenu();
}

void App::setZenMode( bool enabled ) {
	if ( mZenMode == enabled )
		return;
	mZenMode = enabled;
	showSidePanel( mConfig.ui.showSidePanel );
	showStatusBar( mConfig.ui.showStatusBar );
	mSplitter->setHideTabBar( enabled || mConfig.editor.hideTabBar );
	mSettings->updateMenu();
	updateDocInfoLocation();
	if ( mDocInfo )
		mDocInfo->setVisible( !enabled && mConfig.editor.showDocInfo );
	mSettings->updateViewMenu();
}

void App::panelPosition( const PanelPosition& panelPosition ) {
	mConfig.ui.panelPosition = panelPosition;

	if ( !mSidePanel->isVisible() )
		return;

	if ( ( panelPosition == PanelPosition::Right &&
		   mProjectSplitter->getFirstWidget() == mSidePanel ) ||
		 ( panelPosition == PanelPosition::Left &&
		   mProjectSplitter->getFirstWidget() != mSidePanel ) ) {
		mProjectSplitter->swap( true );
	}

	mSettings->updateViewMenu();
}

void App::setUIColorScheme( const ColorSchemeExtPreference& colorScheme ) {
	if ( colorScheme == mUIColorScheme )
		return;
	mUIColorScheme = mConfig.ui.colorScheme = colorScheme;
	updateUIColorScheme( mConfig.ui.theme );
	if ( !mFirstFrame ) {
		tintTitleBar();
		mPluginManager->setUIThemeReloaded();
	}
}

void App::setUIColorSchemeFromUserInteraction( const ColorSchemeExtPreference& colorSchemeExt ) {
	setUIColorScheme( colorSchemeExt );
	ColorSchemePreference colorScheme = ColorSchemePreferences::fromExt( colorSchemeExt );
	if ( colorScheme == ColorSchemePreference::Light &&
		 mSplitter->getCurrentColorSchemeName() == "eepp" ) {
		mSplitter->setColorScheme( "github" );
	} else if ( colorScheme == ColorSchemePreference::Dark &&
				mSplitter->getCurrentColorSchemeName() == "github" ) {
		mSplitter->setColorScheme( "eepp" );
	}
}

ColorSchemeExtPreference App::getUIColorScheme() const {
	return mUIColorScheme;
}

std::optional<ColorSchemePreference>
App::getThemeColorScheme( const std::string& theme, const CSS::StyleSheet& styleSheet ) const {
	if ( theme == "syntax_color_scheme" ) {
		if ( const auto* syntaxTheme = getCurrentColorScheme() )
			return ColorSchemeTranslator::getColorSchemePreference( *syntaxTheme );
	}
	return UITheme::getFixedColorScheme( styleSheet );
}

void App::updateUIColorScheme( const std::string& theme ) {
	// Fixed UI palettes need matching media rules, whether generated or explicitly declared.
	// Keep the configured preference to restore it when returning to a regular UI theme.
	if ( auto fixed = getThemeColorScheme( theme, mUISceneNode->getStyleSheet() ) )
		mUISceneNode->setColorSchemePreference( *fixed );
	else
		mUISceneNode->setColorSchemePreference( mUIColorScheme );
	refreshOfflineManualAppearance();
	forEachDesignPreview( []( auto* preview ) { preview->refreshAppearance(); } );
}

EE::Window::Window* App::getWindow() const {
	return mWindow;
}

UITextView* App::getDocInfo() const {
	return mDocInfo;
}

UITreeViewFS* App::getProjectTreeView() const {
	return mProjectTreeView;
}

PluginManager* App::getPluginManager() const {
	return mPluginManager.get();
}

void App::setFocusEditorOnClose( UIMessageBox* msgBox ) {
	msgBox->on( Event::OnClose, [this]( const Event* ) {
		if ( mSplitter && mSplitter->getCurWidget() )
			mSplitter->getCurWidget()->setFocus();
	} );
}

DrawablePtr App::findIcon( const std::string& name ) {
	if ( name.empty() )
		return {};
	auto context = mUISceneNode->makeCurrent();
	auto* icon = mUISceneNode->findIcon( name );
	return icon ? icon->createDrawableDp( mConfig.ui.fontSize.asDp( 0, Sizef(), mDisplayDPI ),
										  mUISceneNode->getPixelDensity() )
				: DrawablePtr{};
}

DrawablePtr App::findIcon( const std::string& name, const size_t iconSize ) {
	if ( name.empty() )
		return {};
	UIIcon* icon = mUISceneNode->findIcon( name );
	if ( icon )
		return icon->createDrawable( iconSize );
	return {};
}

String App::i18n( const std::string& key, const String& def ) {
	return mUISceneNode->getTranslatorStringFromKey( key, def );
}

std::string App::getCurrentWorkingDir() const {
	if ( !mCurrentProject.empty() && mCurrentProject != mPlaygroundPath )
		return mCurrentProject;

	if ( mSplitter && mSplitter->curEditorIsNotNull() && mSplitter->curEditorExists() &&
		 mSplitter->getCurEditor()->hasDocument() &&
		 mSplitter->getCurEditor()->getDocument().hasFilepath() ) {
		return mSplitter->getCurEditor()->getDocument().getFileInfo().getDirectoryPath();
	}

	return "";
}

std::string App::getCurrentFileDir() const {
	if ( mSplitter && mSplitter->curEditorIsNotNull() && mSplitter->curEditorExists() &&
		 mSplitter->getCurEditor()->hasDocument() &&
		 mSplitter->getCurEditor()->getDocument().hasFilepath() ) {
		return mSplitter->getCurEditor()->getDocument().getFileInfo().getDirectoryPath();
	}

	if ( !mCurrentProject.empty() && mCurrentProject != mPlaygroundPath )
		return mCurrentProject;

	return "";
}

ProjectConfig& App::getProjectConfig() {
	return mProjectDocConfig;
}

const std::string& App::getWindowTitle() const {
	return mWindowTitle;
}

void App::loadFileFromPathOrFocus(
	const std::string& path, bool inNewTab, UICodeEditor* codeEditor,
	std::function<void( UICodeEditor*, const std::string& )> onLoaded, FileOpenMode mode ) {
	UITab* tab = mSplitter->isDocumentOpen( path );
	if ( !tab ) {
		loadFileFromPath( path, inNewTab, codeEditor, std::move( onLoaded ), mode );
	} else {
		tab->getTabWidget()->setTabSelected( tab );
		mSplitter->keepTab( tab );
		if ( onLoaded && tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) )
			onLoaded( tab->getOwnedWidget()->asType<UICodeEditor>(), path );
	}
}

void App::focusOrLoadFile( const std::string& path, const TextRange& range,
						   bool searchInSameContext ) {
	UITab* tab = mSplitter->isDocumentOpen( path, searchInSameContext );
	if ( !tab ) {
		FileInfo fileInfo( path );
		if ( fileInfo.exists() && fileInfo.isRegularFile() ) {
			loadFileFromPath(
				path, true, nullptr,
				[this, range]( UICodeEditor* editor, auto ) {
					if ( range.isValid() ) {
						editor->goToLine( range.start() );
						mSplitter->addEditorPositionToNavigationHistory( editor );
					}
				},
				range.isValid() ? FileOpenMode::SvgAsText : FileOpenMode::Default );
		}
	} else {
		tab->getTabWidget()->setTabSelected( tab );
		mSplitter->keepTab( tab );
		// The tab can show an SVG file as an image.
		if ( range.isValid() && tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			UICodeEditor* editor = tab->getOwnedWidget()->asType<UICodeEditor>();
			editor->goToLine( range.start() );
			mSplitter->addEditorPositionToNavigationHistory( editor );
		}
	}
}

void App::createPluginManagerUI() {
	UIPluginManager::New( mUISceneNode, mPluginManager.get(), [this]( const std::string& path ) {
		loadFileFromPathOrFocus( path );
	} )->showWhenReady();
}

void App::debugDrawHighlightToggle() {
	mUISceneNode->setHighlightFocus( !mUISceneNode->getHighlightFocus() );
	mUISceneNode->setHighlightOver( !mUISceneNode->getHighlightOver() );
}

void App::debugDrawBoxesToggle() {
	mUISceneNode->setDrawBoxes( !mUISceneNode->getDrawBoxes() );
}

void App::debugDrawData() {
	mUISceneNode->setDrawDebugData( !mUISceneNode->getDrawDebugData() );
}

void App::onColorSchemeChanged( const std::string& ) {
	refreshOfflineManualAppearance();
	forEachDesignPreview( []( auto* preview ) { preview->refreshAppearance(); } );
	mSettings->updateColorSchemeMenu();
	mGlobalSearchController->updateColorScheme( mSplitter->getCurrentColorScheme() );

	if ( mStatusBuildOutputController && mStatusBuildOutputController->getContainer() ) {
		mStatusBuildOutputController->getContainer()->setColorScheme(
			mSplitter->getCurrentColorScheme() );
	}

	if ( mStatusAppOutputController && mStatusAppOutputController->getContainer() ) {
		mStatusAppOutputController->getContainer()->setColorScheme(
			mSplitter->getCurrentColorScheme() );
	}

	if ( "syntax_color_scheme" == mConfig.ui.theme )
		setTheme( "syntax_color_scheme" );

	mNotificationCenter->addNotification(
		String::format( i18n( "color_scheme_set", "Color scheme: %s" ).toUtf8(),
						mSplitter->getCurrentColorScheme().getName() ) );
}

void App::cleanUpRecentFiles() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	for ( auto& file : mRecentFiles ) {
		if ( file.size() > 2 && file[1] == ':' )
			file[0] = std::toupper( file[0] );
	}
#endif

	std::vector<std::string> recentFiles;

	for ( const auto& file : mRecentFiles ) {
		if ( std::none_of( recentFiles.begin(), recentFiles.end(),
						   [file]( const auto& other ) { return other == file; } ) )
			recentFiles.emplace_back( file );
	}

	if ( mRecentFolders.size() != recentFiles.size() )
		mRecentFiles = recentFiles;
}

void App::loadFileDelayed() {
	if ( mFileToOpen.empty() )
		return;

	const bool readOnly = mFileToOpenReadOnly;
	auto fileAndPos = getPathAndPosition( mFileToOpen );
	auto tab = mSplitter->isDocumentOpen( fileAndPos.first, false, true );

	if ( tab ) {
		tab->getTabWidget()->setTabSelected( tab );
		if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			UICodeEditor* editor = tab->getOwnedWidget()->asType<UICodeEditor>();
			if ( readOnly )
				editor->setLocked( true );
			if ( editor->getDocument().isLoading() ) {
				Uint32 cb =
					editor->on( Event::OnDocumentLoaded, [this, fileAndPos]( const Event* event ) {
						if ( event->getNode()->isType( UI_TYPE_CODEEDITOR ) ) {
							UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
							editor->runOnMainThread( [this, editor, fileAndPos] {
								editor->goToLine( fileAndPos.second );
								mSplitter->addEditorPositionToNavigationHistory( editor );
							} );
						}
						event->getNode()->removeEventListener( event->getCallbackId() );
					} );
				// Don't listen forever if no event is received
				editor->runOnMainThread( [editor, cb]() { editor->removeEventListener( cb ); },
										 Seconds( 4 ) );
			} else {
				editor->runOnMainThread( [this, editor, fileAndPos] {
					editor->goToLine( fileAndPos.second );
					mSplitter->addEditorPositionToNavigationHistory( editor );
				} );
			}
		}
	} else {
		loadFileFromPath(
			fileAndPos.first, true, nullptr,
			[this, fileAndPos, readOnly]( UICodeEditor* editor, const std::string& ) {
				editor->runOnMainThread( [this, editor, fileAndPos, readOnly] {
					if ( readOnly )
						editor->setLocked( true );
					editor->goToLine( fileAndPos.second );
					mSplitter->addEditorPositionToNavigationHistory( editor );
					UITab* tab = mSplitter->tabFromEditor( editor );
					if ( tab )
						tab->setTabSelected();
					updateEditorTabTitle( editor );
				} );
			},
			readOnly || pathHasPosition( mFileToOpen ) ? FileOpenMode::SvgAsText
													   : FileOpenMode::Default );
	}

	mFileToOpen.clear();
	mFileToOpenReadOnly = false;
}

const std::string& App::getThemesPath() const {
	return mUIThemeDirectories[0];
}

std::vector<std::string> App::getUIThemes() const {
	return UITheme::findThemes( mUIThemeDirectories );
}

const std::string& App::geti18nPath() const {
	return mi18nPath;
}

std::string App::getThemePath() const {
	return getThemePath( mConfig.ui.theme );
}

std::string App::getThemePath( const std::string& theme ) const {
	if ( theme.empty() || "default_theme" == theme )
		return getDefaultThemePath();

	if ( "syntax_color_scheme" == theme )
		return theme;

	auto themePath( UITheme::findThemePath( theme, mUIThemeDirectories ) );
	return themePath.empty() ? getDefaultThemePath() : themePath;
}

std::string App::getDefaultThemePath() const {
	return mResPath + "ui/breeze.css";
}

const SyntaxColorScheme* App::getCurrentColorScheme() const {
	const SyntaxColorScheme* colorScheme = nullptr;
	if ( mSplitter ) {
		colorScheme = &mSplitter->getCurrentColorScheme();
	} else {
		auto found = std::find_if( mColorSchemes.begin(), mColorSchemes.end(),
								   [this]( const SyntaxColorScheme& colorScheme ) {
									   return colorScheme.getName() == mInitColorScheme;
								   } );
		if ( found != mColorSchemes.end() ) {
			colorScheme = &*found;
		}
	}
	return colorScheme;
}

UIThemePtr App::loadTheme( const std::string& path,
						   const CSS::MediaFeatures& mediaFeatures ) const {
	UIThemePtr theme;

	if ( path == "syntax_color_scheme" ) {
		const SyntaxColorScheme* colorScheme = getCurrentColorScheme();
		if ( colorScheme ) {
			std::string themeString( ColorSchemeTranslator::fromSyntaxColorScheme( *colorScheme ) );
			theme = UITheme::loadFromString( "uitheme", "uitheme", "", mFont, themeString );
		} else {
			theme = UITheme::load( "uitheme", "uitheme", "", mFont, getDefaultThemePath() );
		}
	} else {
		theme = UITheme::load( "uitheme", "uitheme", "", mFont, path );
	}
	theme->setDefaultFontSize( mConfig.ui.fontSize.asPixels( 0, Sizef(), mDisplayDPI ),
							   mUISceneNode->getPixelDensity() );

	if ( path != getDefaultThemePath() )
		UITheme::inheritBaseTheme( *theme, getDefaultThemePath(), mediaFeatures );

	theme->getStyleSheet().invalidateCache();
	return theme;
}

void App::setTheme( const std::string& path ) {
	auto context = mUISceneNode->makeCurrent();
	UIThemePtr theme = loadTheme( path, mUISceneNode->getMediaFeatures() );

	auto oldMarkers = mUISceneNode->getStyleSheet().getAllWithMarkers();
	oldMarkers.invalidateCache();

	mUISceneNode->setStyleSheet( theme->getStyleSheet(), false );

	mUISceneNode->getStyleSheet().combineStyleSheet( oldMarkers );
	ProgramStatusUI::installStyles( mUISceneNode );

	updateUIColorScheme( path );

	mUISceneNode->getStyleSheet().updateMediaLists( mUISceneNode->getMediaFeatures() );

	mUISceneNode
		->getUIThemeManager()
		//->setDefaultEffectsEnabled( true )
		->setDefaultTheme( theme )
		->setDefaultFont( mFont )
		->setDefaultFontSize( mConfig.ui.fontSize.asPixels( 0, Sizef(), mDisplayDPI ) )
		->add( theme );

	mUISceneNode->setTheme( theme.get() );
	mUISceneNode->setDefaultTextHints( mConfig.ui.fontFeatures );

	mUISceneNode->getRoot()->addClass( "appbackground" );

	if ( mTheme )
		mUISceneNode->getUIThemeManager()->remove( mTheme.get() );

	mTheme = theme;
	forEachDesignPreview( []( auto* preview ) { preview->refreshAppearance(); } );

	mUISceneNode->reloadStyle( true, true, true );

	if ( !mFirstFrame ) {
		tintTitleBar();
		mPluginManager->setUIThemeReloaded();
	}
}

void App::insertRecentFile( const std::string& path ) {
	if ( mIncognito )
		return;
	auto found = std::find( mRecentFiles.begin(), mRecentFiles.end(), path );
	if ( found != mRecentFiles.end() )
		mRecentFiles.erase( found );
	mRecentFiles.insert( mRecentFiles.begin(), path );
	if ( mRecentFiles.size() > 10 )
		mRecentFiles.resize( 10 );
}

void App::insertRecentFileAndUpdateUI( const std::string& path ) {
	insertRecentFile( path );
	cleanUpRecentFiles();
	auto urfId = String::hash( "updateRecentFiles" );
	mUISceneNode->debounce( [this] { updateRecentFiles(); }, Seconds( 0.5f ), urfId );
}

const CodeEditorConfig& App::getCodeEditorConfig() const {
	return mConfig.editor;
}

AppConfig& App::getConfig() {
	return mConfig;
}

const AppConfig& App::getConfig() const {
	return mConfig;
}

void App::createWelcomeTab() {
	UIWelcomeScreen::createWelcomeScreen( this );
}

void App::hideGlobalSearchBar() {
	mGlobalSearchController->hideGlobalSearchBar();
}

void App::hideSearchBar() {
	mDocSearchController->hideSearchBar();
}

void App::hideLocateBar() {
	mUniversalLocator->hideLocateBar();
}

void App::hideStatusTerminal() {
	mStatusTerminalController->hide();
}

void App::hideStatusBuildOutput() {
	mStatusBuildOutputController->hide();
}

void App::hideStatusAppOutput() {
	mStatusAppOutputController->hide();
}

StatusBuildOutputController* App::getStatusBuildOutputController() const {
	return mStatusBuildOutputController.get();
}

StatusAppOutputController* App::getStatusAppOutputController() const {
	return mStatusAppOutputController.get();
}

bool App::isDirTreeReady() const {
	return mDirTreeReady && mDirTree != nullptr;
}

NotificationCenter* App::getNotificationCenter() const {
	return mNotificationCenter.get();
}

void App::fullscreenToggle() {
	mWindow->toggleFullscreen();
	mSettings->updateViewMenu();
}

void App::takeScreenshot() {
	auto format = Image::extensionToSaveType( mConfig.screenshot.saveFormat );
	if ( format == Image::SaveType::Unknown )
		format = Image::SaveType::PNG;

	std::string filename =
		DateTimeController::formatCurrentDate( mConfig.screenshot.filenamePattern );
	if ( filename.empty() ) {
		errorMsgBox( i18n( "invalid_screenshot_filename_pattern",
						   "The screenshot filename pattern is invalid." ) );
		return;
	}

	const std::string extension = "." + Image::saveTypeToExtension( format );
	const std::string configuredExtension = FileSystem::fileExtension( filename );
	if ( !configuredExtension.empty() )
		filename.resize( filename.size() - configuredExtension.size() - 1 );
	filename += extension;

	std::string savePath = mConfig.screenshot.savePath.empty() ? getDefaultScreenshotPath()
															   : mConfig.screenshot.savePath;
	FileSystem::dirAddSlashAtEnd( savePath );
	if ( !FileSystem::isDirectory( savePath ) && !FileSystem::makeDir( savePath, true ) ) {
		errorMsgBox( i18n( "couldnt_create_screenshot_directory",
						   "Couldn't create the screenshot directory." ) );
		return;
	}

	std::string filepath = savePath + filename;
	if ( FileSystem::fileExists( filepath ) ) {
		const std::string stem = FileSystem::fileRemoveExtension( filename );
		bool availablePathFound = false;
		for ( Uint32 suffix = 2; suffix < 10000; ++suffix ) {
			filepath = savePath + stem + "-" + String::toString( suffix ) + extension;
			if ( !FileSystem::fileExists( filepath ) ) {
				availablePathFound = true;
				break;
			}
		}
		if ( !availablePathFound ) {
			errorMsgBox( i18n( "couldnt_find_available_screenshot_filename",
							   "Couldn't find an available screenshot filename." ) );
			return;
		}
	}

	if ( mWindow->takeScreenshot( filepath, format ) ) {
		std::vector<NotificationCenter::InteractiveAction> actions;
		actions.reserve( 2 );
		actions.emplace_back( NotificationCenter::InteractiveAction{
			i18n( "open", "Open" ), [this, filepath] { openFileFromPath( filepath ); } } );
		actions.emplace_back( NotificationCenter::InteractiveAction{
			i18n( "open_screenshot_folder", "Open Folder" ),
			[savePath] { Engine::instance()->openURI( savePath ); } } );
		mNotificationCenter->addInteractiveNotification(
			i18n( "screenshot_saved", "Screenshot saved:" ) + "\n" + filepath,
			std::move( actions ) );
	} else {
		errorMsgBox( i18n( "couldnt_save_screenshot", "Couldn't save the screenshot." ) );
	}
}

void App::showGlobalSearch( bool searchAndReplace, std::optional<std::string> pathFilters ) {
	mGlobalSearchController->showGlobalSearch( searchAndReplace, pathFilters );
}

void App::showFindView() {
	mDocSearchController->showFindView();
}

void App::createWidgetInspector() {
	UIWidgetInspector::create( mUISceneNode, mMenuIconSize );
}

void App::openInNewWindow( const std::string& params ) {
	std::string processPath = Sys::getProcessFilePath();
	if ( !processPath.empty() ) {
		std::string cmd( processPath + " -x" );
		if ( !params.empty() )
			cmd += " " + params;
		Sys::execute( cmd );
	}
}

GlobalSearchController* App::getGlobalSearchController() const {
	return mGlobalSearchController.get();
}

const std::shared_ptr<FileSystemModel>& App::getFileSystemModel() const {
	return mFileSystemModel;
}

UIMessageBox* App::errorMsgBox( const String& msg ) {
	UIMessageBox* msgBox = UIMessageBox::New( UIMessageBox::OK, msg );
	msgBox->setTitle( i18n( "error", "Error" ) );
	msgBox->showWhenReady();
	return msgBox;
}

UIMessageBox* App::fileAlreadyExistsMsgBox() {
	return errorMsgBox( i18n( "file_already_exists", "File already exists!" ) );
}

void App::toggleSettingsMenu() {
	mSettings->toggleSettingsMenu();
}

void App::openSettings( const std::string& category ) {
	if ( !mSettingsPanel )
		mSettingsPanel = std::make_unique<SettingsPanel>( this );
	mSettingsPanel->show( SettingsPanel::Scope::User, category );
}

void App::openProjectSettings() {
	if ( !projectIsOpen() )
		return;
	if ( !mSettingsPanel )
		mSettingsPanel = std::make_unique<SettingsPanel>( this );
	mSettingsPanel->show( SettingsPanel::Scope::Project );
}

void App::showFolderTreeViewTab() {
	UITab* tab = mSidePanel->find<UITab>( "treeview_tab" );
	if ( tab )
		tab->setTabSelected();
}

void App::showBuildTab() {
	UITab* tab = mSidePanel->find<UITab>( "build_tab" );
	if ( tab )
		tab->setTabSelected();
}

const std::stack<std::string>& App::getRecentClosedFiles() const {
	return mRecentClosedFiles;
}

void App::createAndShowRecentFolderPopUpMenu( Node* recentFolderBut ) {
	UIPopUpMenu* menu = UIPopUpMenu::New();
	if ( mRecentFolders.empty() )
		return;
	for ( const auto& file : mRecentFolders )
		menu->add( file );
	menu->on( Event::OnItemClicked, [this]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
			return;
		UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
		const String& txt = item->getText();
		loadFolder( txt, item->getUISceneNode()->getWindow()->getInput()->isShiftPressed() );
	} );
	auto pos = recentFolderBut->getScreenPos();
	pos.y += recentFolderBut->getPixelsSize().getHeight();
	UIMenu::findBestMenuPos( pos, menu );
	menu->setPixelsPosition( pos );
	menu->show();
}

void App::createAndShowRecentFilesPopUpMenu( Node* recentFilesBut ) {
	UIPopUpMenu* menu = UIPopUpMenu::New();
	if ( mRecentFiles.empty() )
		return;
	for ( const auto& file : mRecentFiles )
		menu->add( file );
	menu->on( Event::OnItemClicked, [this]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
			return;
		const String& txt = event->getNode()->asType<UIMenuItem>()->getText();
		loadFileFromPath( txt );
	} );
	auto pos = recentFilesBut->getScreenPos();
	pos.y += recentFilesBut->getPixelsSize().getHeight();
	UIMenu::findBestMenuPos( pos, menu );
	menu->setPixelsPosition( pos );
	menu->show();
}

UISplitter* App::getMainSplitter() const {
	return mMainSplitter;
}

UIRightPanel* App::getRightPanel() const {
	return mRightPanel.get();
}

StatusDebuggerController* App::getStatusDebuggerController() const {
	if ( !mStatusBar )
		return nullptr;
	auto element = mStatusBar->getStatusBarElement( "status_app_debugger" );
	return static_cast<StatusDebuggerController*>( element.get() );
}

StatusTerminalController* App::getStatusTerminalController() const {
	return mStatusTerminalController.get();
}

void App::updateOpenRecentFolderBtn() {
	if ( mProjectViewEmptyCont ) {
		Node* recentFolderBtn = mProjectViewEmptyCont->find( "open_recent_folder" );
		if ( recentFolderBtn )
			recentFolderBtn->setEnabled( !mRecentFolders.empty() );
	}
}

void App::consoleToggle() {
	mConsole->toggle();
	bool lock = mConsole->isActive();
	mSplitter->forEachEditor( [lock]( UICodeEditor* editor ) { editor->setLocked( lock ); } );
	if ( !lock && mSplitter->getCurWidget() )
		mSplitter->getCurWidget()->setFocus();
}

std::function<void( UICodeEditor* codeEditor, const std::string& path )>
App::getForcePositionFn( TextPosition initialPosition ) {
	std::function<void( UICodeEditor * codeEditor, const std::string& path )> forcePosition;
	if ( initialPosition.isValid() ) {
		forcePosition = [this, initialPosition]( UICodeEditor* editor, const auto& ) {
			editor->runOnMainThread( [this, initialPosition, editor] {
				editor->goToLine( initialPosition );
				mSplitter->addEditorPositionToNavigationHistory( editor );
			} );
		};
	}
	return forcePosition;
}

void App::discardEmptyTab() {
	// If we opened a new tab and the first tab is simply empty, discard it
	if ( mSplitter->getTabWidgets().size() == 1 &&
		 mSplitter->getTabWidgets()[0]->getTabCount() == 2 &&
		 mSplitter->getTabWidgets()[0]->getTab( 0 ) ) {
		auto tab = mSplitter->getTabWidgets()[0]->getTab( 0 );
		if ( tab && tab->getOwnedWidget() && tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			auto editor = tab->getOwnedWidget()->asType<UICodeEditor>();
			if ( editor->hasDocument() && editor->getDocument().isEmpty() ) {
				mSplitter->getTabWidgets()[0]->removeTab( tab );
			}
		}
	}
};

void App::checkLanguagesHealth() {
	FeaturesHealth::displayHealth( mPluginManager.get(), mUISceneNode );
}

void App::cleanUpRecentFolders() {
	for ( auto& folder : mRecentFolders ) {
		FileSystem::dirAddSlashAtEnd( folder );
	}

	std::vector<std::string> recentFolders;

	for ( const auto& folder : mRecentFolders ) {
		if ( std::none_of( recentFolders.begin(), recentFolders.end(),
						   [folder]( const auto& other ) { return other == folder; } ) )
			recentFolders.emplace_back( folder );
	}

	if ( mRecentFolders.size() != recentFolders.size() )
		mRecentFolders = recentFolders;
}

void App::saveSidePanelTabsOrder() {
	if ( !mSidePanel || mDestroyingApp )
		return;

	auto& saved = mConfig.windowState.sidePanelTabsOrder;
	std::vector<std::string> order;
	order.reserve( eemax<size_t>( saved.size(), mSidePanel->getTabCount() ) );
	for ( Uint32 i = 0; i < mSidePanel->getTabCount(); i++ )
		order.emplace_back( mSidePanel->getTab( i )->getId() );

	// Optional plugin tabs can be temporarily absent when the session is saved.
	for ( size_t i = 0; i < saved.size(); ++i ) {
		if ( std::find( order.begin(), order.end(), saved[i] ) == order.end() )
			order.insert( order.begin() + eemin( i, order.size() ), saved[i] );
	}
	saved = std::move( order );
}

void App::restoreSidePanelTabPosition( UITab* tab ) {
	const auto& saved = mConfig.windowState.sidePanelTabsOrder;
	const auto pos = std::find( saved.begin(), saved.end(), tab->getId() );
	if ( pos == saved.end() )
		return;

	const auto index = std::count_if( saved.begin(), pos, [this]( const std::string& id ) {
		return mSidePanel->getTabById( id ) != nullptr;
	} );
	mSidePanel->moveTab( tab, static_cast<Uint32>( index ) );
}

void App::sortSidePanel() {
	Uint32 index = 0;
	for ( const auto& id : mConfig.windowState.sidePanelTabsOrder ) {
		auto* tab = mSidePanel->getTabById( id );
		if ( tab && mSidePanel->getTabIndex( tab ) >= index )
			mSidePanel->moveTab( tab, index++ );
	}
}

void App::tintTitleBar() {
	mUISceneNode->updateWindowTitleBarColor();
}

} // namespace ecode
