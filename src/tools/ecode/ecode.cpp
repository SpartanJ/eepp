#include "ecode.hpp"
#include "../appprofileoptions.hpp"
#include "colorschemetranslator.hpp"
#include "customwidgets.hpp"
#include "datetimecontroller.hpp"
#include "featureshealth.hpp"
#include "fontpickercontroller.hpp"
#include "keybindingshelper.hpp"
#include "pathhelper.hpp"
#include "plugins/debugger/statusdebuggercontroller.hpp"
#include "settingsactions.hpp"
#include "settingsmenu.hpp"
#include "settingspanel.hpp"
#include "uibuildsettings.hpp"
#include "uidownloadwindow.hpp"
#include "uimarkdownpreview.hpp"
#include "uirightpanel.hpp"
#include "uitreeviewfs.hpp"
#include "uiwelcomescreen.hpp"
#include "version.hpp"
#include <algorithm>
#include <args/args.hxx>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <eepp/audio/soundfilefactory.hpp>
#include <eepp/core/uri.hpp>
#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/system/iostreammemory.hpp>
#include <eepp/system/locale.hpp>
#include <eepp/system/logfilefamily.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/doc/languagessyntaxhighlighting.hpp>
#include <eepp/ui/iconmanager.hpp>
#include <eepp/ui/tools/keybindingsconfig.hpp>
#include <eepp/ui/tools/uiaudioplayer.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/cursormanager.hpp>
#include <eepp/window/input.hpp>
#include <filesystem>
#include <iostream>

//! Plugins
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

#if EE_PLATFORM == EE_PLATFORM_LINUX
// For malloc_trim, which is a GNU extension
extern "C" {
#include <malloc.h>
}
#endif

using namespace EE::Audio;
using namespace std::literals;

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace ecode {

Clock globalClock;
bool firstFrame = true;
bool firstUpdate = true;
App* appInstance = nullptr;

static const Uint32 APP_LAYOUT_STYLE_MARKER = String::hash( "app_layout_style" );
static const auto NOT_UNIQUE_FILENAME = "not_unique";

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

void appLoop() {
	appInstance->mainLoop();
}

App* App::instance() {
	return appInstance;
}

bool App::isAnyTerminalDirty() const {
	bool dirty = false;
	mSplitter->forEachWidgetTypeStoppable( UI_TYPE_TERMINAL, [&dirty]( UIWidget* widget ) -> bool {
		ProcessID pid = widget->asType<UITerminal>()->getTerm()->getProcessId();
		if ( Sys::processHasChildren( pid ) ) {
			dirty = true;
			return true;
		}
		return false;
	} );
	return dirty;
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

void App::saveDoc() {
	if ( !mSplitter->curEditorExistsAndFocused() )
		return;

	if ( mSplitter->getCurEditor()->getDocument().hasFilepath() ) {
		if ( mSplitter->getCurEditor()->save() ) {
			updateEditorState();
		} else {
			UIMessageBox* msgBox = errorMsgBox(
				i18n( "could_not_write_file",
					  "Could not write file to disk.\nPlease check if the file "
					  "is read-only or if ecode does not have permissions to write to that file.\n"
					  "File path is: " ) +
				mSplitter->getCurEditor()->getDocument().getFilePath() );

			setFocusEditorOnClose( msgBox );
		}
	} else {
		saveFileDialog( mSplitter->getCurEditor() );
	}
}

void App::saveAllProcess() {
	if ( mTmpDocs.empty() )
		return;

	mSplitter->forEachEditorStoppable( [this]( UICodeEditor* editor ) {
		if ( editor->getDocument().isDirty() &&
			 std::find( mTmpDocs.begin(), mTmpDocs.end(), &editor->getDocument() ) !=
				 mTmpDocs.end() ) {
			if ( editor->getDocument().hasFilepath() ) {
				editor->save();
				updateEditorTabTitle( editor );
				if ( mSplitter->getCurEditor() == editor )
					updateEditorTitle( editor );
				mTmpDocs.erase( &editor->getDocument() );
			} else {
				UIFileDialog* dialog = saveFileDialog( editor, false );
				dialog->on( Event::SaveFile, [this, editor]( const Event* ) {
					updateEditorTabTitle( editor );
					if ( mSplitter->getCurEditor() == editor )
						updateEditorTitle( editor );
				} );
				dialog->on( Event::OnWindowClose, [this, editor]( const Event* ) {
					mTmpDocs.erase( &editor->getDocument() );
					if ( App::instance() && !SceneManager::instance()->isShuttingDown() &&
						 !mTmpDocs.empty() )
						saveAllProcess();
				} );
				return true;
			}
		}
		return false;
	} );
}

void App::saveAll( bool includeBuffers ) {
	mTmpDocs.clear();
	mSplitter->forEachEditor( [&]( UICodeEditor* editor ) {
		if ( editor->isDirty() && ( includeBuffers || editor->getDocument().hasFilepath() ) )
			mTmpDocs.insert( &editor->getDocument() );
	} );
	saveAllProcess();
}

std::string App::titleFromEditor( UICodeEditor* editor ) {
	std::string title( editor->getDocument().getFilename() );
	return editor->getDocument().isDirty() ? title + "*" : title;
}

void App::updateNonUniqueTabTitles() {
	if ( mSplitter == nullptr )
		return;
	mSplitter->forEachEditor( [this]( UICodeEditor* editor ) {
		if ( editor->hasClass( NOT_UNIQUE_FILENAME ) )
			updateEditorTabTitle( editor );
	} );
}

void App::updateEditorTabTitle( UICodeEditor* editor ) {
	const auto isUniqueTabTitle = [this]( UITab* tab ) -> bool {
		bool unique = true;
		auto doc = tab->getOwnedWidget()->asType<UICodeEditor>()->getDocumentRef();
		auto fileName = doc->getFilename();
		mSplitter->forEachTabWidgetStoppable( [tab, &unique, &fileName,
											   &doc]( UITabWidget* tabWidget ) {
			for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
				UITab* curTab = tabWidget->getTab( i );
				if ( !curTab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) )
					continue;
				auto curDoc = curTab->getOwnedWidget()->asType<UICodeEditor>()->getDocumentRef();
				if ( curDoc && tab != curTab && fileName == curDoc->getFilename() &&
					 doc->getFilePath() != curDoc->getFilePath() ) {
					unique = false;
					return true;
				}
			}
			return false;
		} );
		return unique;
	};

	const auto getTabWithSameTitle = [this]( UITab* tab ) -> std::vector<UITab*> {
		std::vector<UITab*> tabs{ tab };
		auto doc = tab->getOwnedWidget()->asType<UICodeEditor>()->getDocumentRef();
		const auto& fileName = doc->getFilename();
		mSplitter->forEachTabWidget( [tab, &tabs, &fileName]( UITabWidget* tabWidget ) {
			for ( size_t i = 0; i < tabWidget->getTabCount(); i++ ) {
				UITab* curTab = tabWidget->getTab( i );
				if ( !curTab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) )
					continue;
				auto curDoc = curTab->getOwnedWidget()->asType<UICodeEditor>()->getDocumentRef();
				if ( curDoc && tab != curTab && fileName == curDoc->getFilename() )
					tabs.push_back( curTab );
			}
		} );
		return tabs;
	};

	const auto getUniqueNameForTabs =
		[]( const std::vector<UITab*>& tabs ) -> std::unordered_map<UITab*, String> {
		std::unordered_map<UITab*, String> uniqueTitles;

		size_t subFoldersDisplayed = 1;
		String firstTitle;
		do {
			for ( UITab* tab : tabs ) {
				auto doc = tab->getOwnedWidget()->asType<UICodeEditor>()->getDocumentRef();
				auto path = doc->getFilePath();
				std::string fileName = FileSystem::fileNameFromPath( path );
				std::string containingFolder = FileSystem::fileRemoveFileName( path );
				std::vector<std::string> displayedFolders;

				for ( size_t i = 0; i < subFoldersDisplayed; i++ ) {
					FileSystem::dirRemoveSlashAtEnd( containingFolder );
					displayedFolders.insert( displayedFolders.begin(),
											 FileSystem::fileNameFromPath( containingFolder ) );
					containingFolder = FileSystem::fileRemoveFileName( containingFolder );
				}

				uniqueTitles[tab] = fileName + " - " + String::join( displayedFolders, '/' );
			}

			subFoldersDisplayed++;
			firstTitle = uniqueTitles.begin()->second;
		} while ( std::all_of( ++uniqueTitles.begin(), uniqueTitles.end(),
							   [&firstTitle]( const std::pair<UITab*, String>& title ) {
								   return title.second == firstTitle;
							   } ) );

		return uniqueTitles;
	};

	if ( editor == nullptr )
		return;
	if ( editor->getData() ) {
		UITab* tab = (UITab*)editor->getData();
		tab->ensureMainThread( [editor, isUniqueTabTitle, getTabWithSameTitle, getUniqueNameForTabs,
								tab] {
			auto doc = editor->getDocumentRef();
			std::string fileName( doc->getFilename() );

			if ( fileName != doc->getDefaultFileName() && !isUniqueTabTitle( tab ) ) {
				auto tabsTitles = getUniqueNameForTabs( getTabWithSameTitle( tab ) );
				for ( auto [ntab, title] : tabsTitles ) {
					ntab->setText( title );
					if ( ntab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) )
						ntab->getOwnedWidget()->asType<UICodeEditor>()->addClass(
							NOT_UNIQUE_FILENAME );
				}
			} else if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
				tab->getOwnedWidget()->asType<UICodeEditor>()->removeClass( NOT_UNIQUE_FILENAME );
				tab->setText( fileName );
			}

			bool dirty = doc->isDirty();
			tab->removeClass( dirty ? "tab_clear" : "tab_modified" );
			tab->addClass( dirty ? "tab_modified" : "tab_clear" );
		} );
	}
}

void App::updateEditorTitle( UICodeEditor* editor ) {
	if ( editor == nullptr )
		return;
	updateEditorTabTitle( editor );
	setAppTitle( titleFromEditor( editor ) );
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

void App::onDocumentModified( UICodeEditor* editor, TextDocument& ) {
	bool isDirty = editor->getDocument().isDirty();
	bool wasDirty = !mCurWindowTitle.empty() && mCurWindowTitle[mCurWindowTitle.size() - 1] == '*';

	if ( isDirty != wasDirty )
		setAppTitle( titleFromEditor( editor ) );

	bool tabDirty = ( (UITab*)editor->getData() )->hasClass( "tab_modified" );

	if ( isDirty != tabDirty )
		updateEditorTitle( editor );
}

void App::onDocumentUndoRedo( UICodeEditor* editor, TextDocument& doc ) {
	onDocumentModified( editor, doc );
}

UIFileDialog* App::openFileDialog( bool registerEvents ) {
	UIFileDialog* dialog = UIFileDialog::New(
		UIFileDialog::DefaultFlags |
			( mConfig.ui.nativeFileDialogs ? UIFileDialog::UseNativeFileDialog : 0 ),
		"*", getDefaultFileDialogFolder() );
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

void App::refreshFolderView() {
	if ( !mFileSystemModel )
		return;
	mThreadPool->run( [this]() { mFileSystemModel->refresh(); } );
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

UIFileDialog* App::saveFileDialog( UICodeEditor* editor, bool focusOnClose ) {
	if ( !editor )
		return nullptr;
	std::string filename( editor->getDocument().getFilename() );
	if ( FileSystem::fileExtension( editor->getDocument().getFilename() ).empty() )
		filename += editor->getSyntaxDefinition().getFileExtension();
	std::string folderPath( !mLastFileFolder.empty() ? mLastFileFolder
													 : FileSystem::fileRemoveFileName(
														   editor->getDocument().getFilePath() ) );
	if ( !FileSystem::isDirectory( folderPath ) )
		folderPath = getLastUsedFolder();
	UIFileDialog* dialog = UIFileDialog::New(
		UIFileDialog::DefaultFlags |
			( mConfig.ui.nativeFileDialogs ? UIFileDialog::UseNativeFileDialog : 0 ) |
			UIFileDialog::SaveDialog,
		"*", folderPath );
	dialog->setWindowFlags( UI_WIN_DEFAULT_FLAGS | UI_WIN_MAXIMIZE_BUTTON | UI_WIN_MODAL );
	dialog->setTitle( i18n( "save_file_as", "Save File As" ) );
	dialog->setCloseShortcut( KEY_ESCAPE );
	dialog->setSingleClickNavigation( mConfig.editor.singleClickNavigation );
	dialog->setFileName( filename );
	dialog->on( Event::SaveFile, [this, editor]( const Event* event ) {
		if ( editor ) {
			std::string path( event->getNode()->asType<UIFileDialog>()->getFullPath() );
			if ( !path.empty() && !FileSystem::isDirectory( path ) &&
				 FileSystem::fileWrite( path, "" ) ) {
				if ( editor->getDocument().save( path ) ) {
					mLastFileFolder = FileSystem::fileRemoveFileName( path );
					insertRecentFileAndUpdateUI( path );
					updateEditorState();
				} else {
					UIMessageBox* msg =
						UIMessageBox::New( UIMessageBox::OK, i18n( "couldnt_write_the_file",
																   "Couldn't write the file." ) );
					msg->setTitle( "Error" );
					msg->show();
				}
			} else {
				UIMessageBox* msg = UIMessageBox::New(
					UIMessageBox::OK,
					i18n( "empty_file_name", "You must set a name to the file." ) );
				msg->setTitle( "Error" );
				msg->show();
			}
		}
	} );
	if ( focusOnClose ) {
		dialog->on( Event::OnWindowClose, [editor]( const Event* ) {
			if ( editor && App::instance() && !SceneManager::instance()->isShuttingDown() )
				editor->setFocus();
		} );
	}
	dialog->center();
	dialog->show();
	return dialog;
}

void App::runCommand( const std::string& command ) {
	if ( mSplitter->getCurWidget() && mSplitter->getCurWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
		UICodeEditor* editor = mSplitter->getCurWidget()->asType<UICodeEditor>();
		editor->getDocument().execute( command, editor );
	} else if ( mSplitter->getCurWidget() &&
				mSplitter->getCurWidget()->isType( UI_TYPE_TERMINAL ) ) {
		if ( !mSplitter->getCurWidget()->asType<UITerminal>()->execute( command ) )
			mMainLayout->execute( command );
	} else {
		mMainLayout->execute( command );
	}
}

bool App::commandExists( const std::string& command ) const {
	if ( mSplitter->getCurWidget() && mSplitter->getCurWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
		UICodeEditor* editor = mSplitter->getCurWidget()->asType<UICodeEditor>();
		if ( editor->getDocument().hasCommand( command ) )
			return true;
	}
	return mMainLayout->getKeyBindings().hasCommand( command );
}

void App::onPluginEnabled( Plugin* plugin ) {
	if ( mSplitter ) {
		mSplitter->forEachEditor(
			[plugin]( UICodeEditor* editor ) { editor->registerPlugin( plugin ); } );
	}

	if ( firstFrame && mConfig.isNewVersion() ) {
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

	mConfig.load( mConfigPath, mKeybindingsPath, mInitColorScheme, mRecentFiles, mRecentFolders,
				  mResPath, mPluginManager.get(), displaySize.asInt(), sync );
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

std::string App::getKeybind( const std::string& command ) {
	auto it = mKeybindingsInvert.find( command );
	if ( it != mKeybindingsInvert.end() )
		return KeyBindings::keybindFormat( it->second );
	return mMainLayout->getKeyBindings().getCommandKeybindString( command );
}

ProjectDirectoryTree* App::getDirTree() const {
	return mDirTree ? mDirTree.get() : nullptr;
}

std::shared_ptr<ThreadPool> App::getThreadPool() const {
	return mThreadPool;
}

bool App::trySendUnlockedCmd( const KeyEvent& keyEvent ) {
	if ( mClosing || !mWindow || !mWindow->isRunning() )
		return false;
	if ( mSplitter->curEditorExistsAndFocused() ) {
		std::string cmd = mSplitter->getCurEditor()->getKeyBindings().getCommandFromKeyBind(
			{ keyEvent.getKeyCode(), keyEvent.getMod() } );
		if ( !cmd.empty() && mSplitter->getCurEditor()->isUnlockedCommand( cmd ) ) {
			mSplitter->getCurEditor()->getDocument().execute( cmd, mSplitter->getCurEditor() );
			return true;
		}
	} else if ( mSplitter->getCurWidget() != nullptr &&
				mSplitter->getCurWidget()->isType( UI_TYPE_TERMINAL ) ) {
		UITerminal* terminal = mSplitter->getCurWidget()->asType<UITerminal>();
		std::string cmd = terminal->getKeyBindings().getCommandFromKeyBind(
			{ keyEvent.getKeyCode(), keyEvent.getMod() } );
		if ( !cmd.empty() )
			terminal->execute( cmd );
	} else {
		std::string cmd = mMainLayout->getKeyBindings().getCommandFromKeyBind(
			{ keyEvent.getKeyCode(), keyEvent.getMod() } );
		if ( !cmd.empty() )
			mMainLayout->execute( cmd );
	}
	return false;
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

	if ( unlikely( firstUpdate ) ) {
		Log::info( "First update took: %.2f ms", globalClock.getElapsedTime().asMilliseconds() );
		firstUpdate = false;
	}

	// Complete one initialization frame even when launched minimized: onReady() enables plugin
	// reload only after the first draw. Later minimized frames can remain idle.
	if ( ( !mHiddenOnClose || mWindow->isVisible() ) && ( firstFrame || !mWindow->isMinimized() ) &&
		 ( firstFrame || SceneManager::instance()->getUISceneNode()->invalidated() ||
		   mBenchmarkMode ) ) {
		mWindow->clear();
		SceneManager::instance()->draw();
		mWindow->display();
		if ( mWindow->isVisible() )
			mIdleWaiter.markActive();
		if ( unlikely( firstFrame ) ) {
			Log::info( "First frame took: %.2f ms", globalClock.getElapsedTime().asMilliseconds() );
			firstFrame = false;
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
	appInstance = nullptr;
	mDestroyingApp = true;
	mIPC.close();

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

const KeyBindings::ShortcutMap& App::getRealLocalKeybindings() const {
	return mRealLocalKeybindings;
}

const KeyBindings::ShortcutMap& App::getRealSplitterKeybindings() const {
	return mRealSplitterKeybindings;
}

const KeybindingsConfig::Section& App::getTerminalKeybindings() const {
	return mTerminalKeybindings;
}

const KeyBindings::ShortcutMap& App::getRealTerminalKeybindings() const {
	return mRealTerminalKeybindings;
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
	if ( !firstFrame ) {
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

void App::updateUIColorScheme( const std::string& theme ) {
	auto apply = [this]( auto preference ) {
		mUISceneNode->setColorSchemePreference( preference );
		refreshOfflineManualAppearance();
	};
	// Fixed UI palettes need matching media rules, whether generated or explicitly declared.
	// Keep the configured preference to restore it when returning to a regular UI theme.
	if ( theme == "syntax_color_scheme" ) {
		if ( const auto* syntaxTheme = getCurrentColorScheme() ) {
			apply( ColorSchemeTranslator::getColorSchemePreference( *syntaxTheme ) );
			return;
		}
	}
	if ( auto fixed = UITheme::getFixedColorScheme( mUISceneNode->getStyleSheet() ) ) {
		apply( *fixed );
		return;
	}
	apply( mUIColorScheme );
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

std::vector<std::pair<String::StringBaseType, String::StringBaseType>>
App::makeAutoClosePairs( const std::string& strPairs ) {
	auto curPairs = String::split( strPairs, ',' );
	std::vector<std::pair<String::StringBaseType, String::StringBaseType>> pairs;
	for ( auto pair : curPairs ) {
		if ( pair.size() == 2 )
			pairs.emplace_back( std::make_pair( pair[0], pair[1] ) );
	}
	return pairs;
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
		if ( range.isValid() ) {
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

bool App::loadKeybindings( bool defaultsOnly ) {
	KeyBindings bindings( mWindow->getInput() );
	auto fail = [&]( const std::string& error ) {
		mKeybindingsError = error;
		Log::error( "%s", error.c_str() );
		if ( mNotificationCenter )
			mNotificationCenter->addNotification( String( error ) );
		return false;
	};
	KeybindingsConfig::LoadedFile file;
	std::string configurationError;
	if ( !KeybindingsConfig::loadFile( defaultsOnly ? "" : mKeybindingsPath,
									   KeybindingsHelper::contexts(), mWindow->getInput(), file,
									   configurationError ) )
		return fail( configurationError );
	auto& ini = file.ini;
	// No failure beyond this point discards the currently active configuration. On reload,
	// keep every live map intact until reading and metadata validation succeed.
	mKeybindings.clear();
	mKeybindingsInvert.clear();
	mGlobalSearchKeybindings.clear();
	mDocumentSearchKeybindings.clear();
	mStatusBarKeybindings.clear();
	mRealLocalKeybindings.clear();
	mRealSplitterKeybindings.clear();
	mRealTerminalKeybindings.clear();
	mRealDefaultKeybindings.clear();
	mMousebindings.clear();
	mMousebindingsInvert.clear();

	bool forceRebind = false;
	auto version = ini.getValueU( "version", "version", 0 );
	if ( version != ecode::Version::getVersionNum() ) {
		ini.setValueU( "version", "version", ecode::Version::getVersionNum() );
		// Migrations are recorded as done, so they only run when the file can be saved.
		forceRebind = file.canSave();
	}

	std::optional<IniFile> previousState;
	if ( forceRebind )
		previousState = mConfig.iniState;
	KeybindingsHelper::updateKeybindings( ini, "editor", mWindow->getInput(), mKeybindings,
										  mKeybindingsInvert, getDefaultKeybindings(), forceRebind,
										  getMigrateKeybindings(), mConfig.iniState, false );

	KeybindingsHelper::updateKeybindings(
		ini, "global_search", mWindow->getInput(), mGlobalSearchKeybindings,
		getDefaultSearchKeybindings( "global_search" ), forceRebind, getMigrateKeybindings(),
		mConfig.iniState, false );

	KeybindingsHelper::updateKeybindings(
		ini, "document_search", mWindow->getInput(), mDocumentSearchKeybindings,
		getDefaultSearchKeybindings( "document_search" ), forceRebind, getMigrateKeybindings(),
		mConfig.iniState, false );

	// Resolve the search bar's own shortcuts and unbindings before inheriting editor shortcuts.
	KeybindingsConfig::Section documentSearch;
	KeybindingsConfig::readSection( ini, "document_search", documentSearch );
	UnorderedSet<KeyBindings::Shortcut> searchShortcuts;
	for ( const auto& entry : mDocumentSearchKeybindings ) {
		searchShortcuts.insert(
			KeyBindings::sanitizeShortcut( bindings.getShortcutFromString( entry.first ) ) );
	}
	for ( const auto& [expression, command] : mKeybindings ) {
		if ( ( command != "repeat-find" && command != "find-prev" ) ||
			 documentSearch.isUnbound( command ) )
			continue;
		const auto shortcut =
			KeyBindings::sanitizeShortcut( bindings.getShortcutFromString( expression ) );
		if ( searchShortcuts.insert( shortcut ).second )
			mDocumentSearchKeybindings.emplace( expression, command );
	}

	KeybindingsHelper::updateKeybindings( ini, "editor_mouse_bindings", mWindow->getInput(),
										  mMousebindings, mMousebindingsInvert,
										  UICodeEditor::getDefaultMousebindings(), forceRebind,
										  getMigrateKeybindings(), mConfig.iniState, false );

	KeybindingsHelper::updateKeybindings( ini, "statusbar", mWindow->getInput(),
										  mStatusBarKeybindings,
										  UIStatusBar::getDefaultKeybindings(), forceRebind,
										  getMigrateKeybindings(), mConfig.iniState, false );

	KeybindingsHelper::migrateTerminalKeybindings( ini, TerminalManager::getTerminalKeybindings() );
	std::unordered_map<std::string, std::string> terminalBindings, terminalInverted;
	KeybindingsHelper::updateKeybindings(
		ini, "terminal", mWindow->getInput(), terminalBindings, terminalInverted,
		TerminalManager::getTerminalContextKeybindings(), false, {}, mConfig.iniState, false );
	KeybindingsConfig::readSection( ini, "terminal", mTerminalKeybindings );

	auto route = [&]( const KeyBindings::ShortcutMap& defaults, KeyBindings::ShortcutMap& target ) {
		UnorderedSet<std::string_view> commands;
		commands.reserve( defaults.size() );
		for ( const auto& [shortcut, command] : defaults )
			commands.insert( command );
		// Route every configured alternative, not only the primary shortcut in the reverse map.
		for ( const auto& [expression, command] : mKeybindings ) {
			if ( commands.count( command ) )
				target[bindings.getShortcutFromString( expression )] = command;
		}
	};
	route( getLocalKeybindings(), mRealLocalKeybindings );
	route( UICodeEditorSplitter::getLocalDefaultKeybindings(), mRealSplitterKeybindings );
	route( TerminalManager::getTerminalKeybindings(), mRealTerminalKeybindings );
	// Save every context and the application version together. A failed write must not
	// mark old shortcuts as already migrated or leave half of the contexts updated.
	if ( !file.save() ) {
		if ( previousState )
			mConfig.iniState = std::move( *previousState );
		fail( "Could not save recovered keybindings: " + mKeybindingsPath );
	} else if ( file.canSave() ) {
		if ( forceRebind && !mConfig.iniState.writeFileAtomic() )
			Log::error( "Could not save keybinding version migration state" );
		mKeybindingsError.clear();
	}
	if ( !file.warnings.empty() ) {
		mKeybindingsError = String::join( file.warnings, '\n' );
		if ( mNotificationCenter )
			mNotificationCenter->addNotification( String( mKeybindingsError ) );
	}
	return true;
}

bool App::reloadKeybindings() {
	KeyBindings previous( mWindow->getInput() );
	previous.addKeybindsStringUnordered( mKeybindings );
	auto previousMain = mRealDefaultKeybindings;
	auto previousStatus = mStatusBarKeybindings;
	if ( !loadKeybindings() )
		return false;
	KeyBindings next( mWindow->getInput() );
	next.addKeybindsStringUnordered( mKeybindings );
	mSplitter->forEachEditor( [this, &previous, &next]( UICodeEditor* ed ) {
		KeybindingsConfig::replaceBindings( ed->getKeyBindings(), previous.getShortcutMap(),
											next.getShortcutMap() );
		ed->getMouseBindings().reset();
		ed->getMouseBindings().addMousebindsString( mMousebindings );
	} );
	KeybindingsConfig::replaceBindings( mMainLayout->getKeyBindings(), previousMain,
										getRealDefaultKeybindings() );
	mDocSearchController->reloadKeybindings( mDocumentSearchKeybindings );
	mGlobalSearchController->reloadKeybindings( mGlobalSearchKeybindings );
	mStatusBar->reloadKeybindings( previousStatus );
	mTerminalManager->forEachTerminal(
		[this]( UITerminal* terminal ) { mTerminalManager->setKeybindings( terminal ); } );
	return true;
}

void App::onDocumentStateChanged( UICodeEditor*, TextDocument& ) {
	updateEditorState();
}

void App::onDocumentSelectionChange( UICodeEditor* editor, TextDocument& doc ) {
	onDocumentModified( editor, doc );
}

void App::onDocumentCursorPosChange( UICodeEditor* editor, TextDocument& doc ) {
	if ( mSplitter->curEditorExistsAndFocused() && mSplitter->getCurEditor() == editor )
		updateDocInfo( doc );
}

void App::updateDocInfoLocation() {
	if ( !mDocInfo )
		return;
	if ( mConfig.ui.showStatusBar && !mZenMode ) {
		if ( mStatusBar != mDocInfo->getParent() ) {
			mDocInfo->setParent( mStatusBar );
			mDocInfo->setEnabled( true );
		}
	} else if ( mStatusBar == mDocInfo->getParent() ) {
		mDocInfo->setParent( mMainSplitter->find( "main_splitter_cont" ) );
		mDocInfo->setEnabled( false );
	}
}

void App::updateDocInfo( TextDocument& doc ) {
	if ( !doc.isRunningTransaction() && !doc.isLoading() && mConfig.editor.showDocInfo &&
		 !mZenMode && mDocInfo && mSplitter->curEditorExistsAndFocused() ) {
		mDocInfo->setVisible( true );
		updateDocInfoLocation();
		String::formatTo( mDocInfoUtf8Buffer, "%s: %lld / %zu  %s: %lld    %s    %s%s    %s",
						  mDocInfoLineAbbr, doc.getSelection().start().line() + 1, doc.linesCount(),
						  mDocInfoColAbbr, mSplitter->getCurEditor()->getCurrentColumnCount(),
						  doc.getSyntaxDefinition().getLanguageName(),
						  TextFormat::encodingToString( doc.getEncoding() ),
						  doc.isBOM() ? " (with BOM)"sv : ""sv,
						  TextFormat::lineEndingToString( doc.getLineEnding() ) );
		mDocInfoText.assignUtf8( mDocInfoUtf8Buffer );
		mDocInfo->debounce( [this] { mDocInfo->setText( mDocInfoText ); }, Time::Zero,
							String::hash( "ecode::doc_info::update" ) );
	}
}

void App::syncProjectTreeWithEditor( UICodeEditor* editor ) {
	if ( mProjectTreeView && mConfig.editor.syncProjectTreeWithEditor && editor != nullptr &&
		 ( editor->getDocument().hasFilepath() ||
		   !editor->getDocument().getLoadingFilePath().empty() ) ) {
		std::string loadingPath( editor->getDocument().getLoadingFilePath() );
		std::string path = !loadingPath.empty() ? loadingPath : editor->getDocument().getFilePath();
		mProjectTreeView->setFocusOnSelection( false );
		if ( !mCurrentProject.empty() && String::startsWith( path, mCurrentProject ) ) {
			mProjectTreeView->openRowWithPath( path.substr( mCurrentProject.size() ) );
		} else {
			mProjectTreeView->openRowWithPath( FileSystem::fileNameFromPath( path ) );
		}
		mProjectTreeView->setFocusOnSelection( true );
	}
}

void App::onWidgetFocusChange( UIWidget* widget ) {
	if ( mPluginManager )
		mPluginManager->sendBroadcast( PluginMessageType::ActiveEditorChanged,
									   PluginMessageFormat::Empty, nullptr );

	if ( mConfig.editor.showDocInfo && mDocInfo )
		mDocInfo->setVisible( widget && widget->isType( UI_TYPE_CODEEDITOR ) );

	mSettings->updateDocumentMenu();
	if ( widget && !widget->isType( UI_TYPE_CODEEDITOR ) ) {
		if ( widget->isType( UI_TYPE_TERMINAL ) )
			setAppTitle( widget->asType<UITerminal>()->getTitle() );
		else {
			UITab* tab = nullptr;
			if ( ( tab = mSplitter->getTabFromWidget( widget ) ) ) {
				setAppTitle( tab->getText() );
			} else {
				setAppTitle( "" );
			}
		}
	}
}

void App::onCodeEditorFocusChange( UICodeEditor* editor ) {
	updateDocInfo( editor->getDocument() );
	mDocSearchController->onCodeEditorFocusChange( editor );
	mUniversalLocator->onCodeEditorFocusChange( editor );
	syncProjectTreeWithEditor( editor );
}

void App::onTabCreated( UITab* tab, UIWidget* ) {
	tab->on( Event::OnCreateContextMenu, [this]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_TAB ) )
			return;
		const ContextMenuEvent* menuEvent = static_cast<const ContextMenuEvent*>( event );
		UIPopUpMenu* menu = menuEvent->getMenu();
		if ( nullptr == menu )
			return;
		UITab* tab = event->getNode()->asType<UITab>();
		if ( !tab->getTabWidget() )
			return;
		const auto menuAdd = [menu, this]( const std::string& translateKey,
										   const String& translateString, const std::string& icon,
										   const std::string& cmd ) {
			UIMenuItem* menuItem = menu->add( i18n( translateKey, translateString ),
											  findIcon( icon ), getKeybind( cmd ) );
			menuItem->setId( cmd );
			return menuItem;
		};

		menuAdd( "editor_tab_menu_close_tab", "Close Tab", "document-close", "close-tab" );
		menuAdd( "editor_tab_menu_close_other_tabs", "Close Other Tabs", "", "close-other-tabs" );
		menuAdd( "editor_tab_menu_close_clean_tabs", "Close Clean Tabs", "", "close-clean-tabs" );
		menuAdd( "editor_tab_menu_close_all_tabs", "Close All Tabs", "", "close-all-tabs" );
		menuAdd( "editor_tab_menu_close_tabs_to_the_left", "Close Tabs To The Left", "",
				 "close-tabs-to-the-left" );
		menuAdd( "editor_tab_menu_close_tabs_to_the_right", "Close Tabs To The Right", "",
				 "close-tabs-to-the-right" );

		if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			menu->addSeparator();

			menuAdd( "split_left", "Split Left", "split-horizontal", "split-left" );
			menuAdd( "split_right", "Split Right", "split-horizontal", "split-right" );
			menuAdd( "split_top", "Split Top", "split-vertical", "split-top" );
			menuAdd( "split_bottom", "Split Bottom", "split-vertical", "split-bottom" );

			menu->addSeparator();

			menuAdd( "open_containing_folder_in_fm", "Open Containing Folder in File Manager",
					 "folder-open", "open-containing-folder" );

			menuAdd( "copy_containing_folder_path", "Copy Containing Folder Path", "copy",
					 "copy-containing-folder-path" );

			menuAdd( "copy_file_path", "Copy File Path", "copy", "copy-file-path" );

			menuAdd( "copy_file_path_and_position", "Copy File Path and Position", "copy",
					 "copy-file-path-and-position" );

			menu->addSeparator();

			menuAdd( "open_in_new_window", "Open in New Window", "window", "open-in-new-window" );

			menuAdd( "move_to_new_window", "Move to New Window", "window", "move-to-new-window" );

			if ( !tab->isSelected() ) {
				menu->addSeparator();
				menuAdd( "compare_with_active_tab", "Compare with Active Tab", "diff",
						 "compare-with-active-tab" );
			}
		}

		if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ||
			 tab->getOwnedWidget()->isType( UI_TYPE_TERMINAL ) ) {
			if ( tab->getOwnedWidget()->isType( UI_TYPE_TERMINAL ) ) {
				menu->addSeparator();
				auto* terminal = tab->getOwnedWidget()->asType<UITerminal>();
				menu->addCheckBox( i18n( "enable_exclusive_mode", "Enable Exclusive Mode" ),
								   terminal->getExclusiveMode(),
								   getKeybind( UITerminal::getExclusiveModeToggleCommandName() ) )
					->setId( UITerminal::getExclusiveModeToggleCommandName() );
				menuAdd( "rename_session", "Rename Session", "", "terminal-rename" );
			}

			menu->addSeparator();

			bool enabled = tab->getTabWidget()->getTabCount() > 1;

			menuAdd( "move_tab_to_start", "Move Tab To Start", "window", "move-tab-to-start" )
				->setEnabled( enabled );

			menuAdd( "move_tab_to_end", "Move Tab To End", "window", "move-tab-to-end" )
				->setEnabled( enabled );
		}

		if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			menu->addSeparator();

			menuAdd( "clone_document_buffer", "Clone Document Buffer", "copy",
					 "clone-document-buffer" );
		}

		menu->addSeparator();
		if ( mUISceneNode->getRoot()->hasChild( "detached_tab_widget_win" ) ) {
			menuAdd( "restore_maximized_tab_widget", "Restore Maximized Tab Widget", "fullscreen",
					 "restore-maximized-tab-widget" );
		} else {
			menuAdd( "maximize_tab_widget", "Maximize Tab Widget", "fullscreen",
					 "maximize-tab-widget" );
		}

		menu->on( Event::OnItemClicked, [tab, this]( const Event* event ) {
			if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
				return;
			UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
			UICodeEditor* newCe = nullptr;
			UICodeEditor* ce = nullptr;
			UIWidget* ncw = nullptr;
			UIWidget* cw = nullptr;
			if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
				newCe = tab->getOwnedWidget()->asType<UICodeEditor>();
				ce = mSplitter->getCurEditor();
				if ( newCe != ce )
					mSplitter->setCurrentEditor( newCe );
			} else {
				ncw = tab->getOwnedWidget()->asType<UIWidget>();
				cw = mSplitter->getCurWidget();
				if ( ncw != cw )
					mSplitter->setCurrentWidget( ncw );
			}
			runCommand( item->getId() );
			if ( tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
				if ( newCe != ce && mSplitter->checkEditorExists( ce ) )
					mSplitter->setCurrentEditor( ce );
			} else {
				if ( ncw != cw && mSplitter->checkWidgetExists( cw ) )
					mSplitter->setCurrentWidget( cw );
			}
		} );
	} );

	applyNewTabPosition( tab );
}

void App::applyNewTabPosition( UITab* tab ) {
	UITabWidget* tabWidget = tab->getTabWidget();
	if ( !tabWidget )
		return;
	switch ( mConfig.editor.newTabPosition ) {
		case NewTabPosition::AfterActive: {
			Uint32 selectedIdx = tabWidget->getTabSelectedIndex();
			Uint32 newIdx = eemin<Uint32>( selectedIdx + 1, tabWidget->getTabCount() - 1 );
			tabWidget->moveTab( tab, newIdx );
			break;
		}
		case NewTabPosition::First:
			tabWidget->moveTab( tab, 0 );
			break;
		case NewTabPosition::LeftOfActive: {
			Uint32 selectedIdx = tabWidget->getTabSelectedIndex();
			tabWidget->moveTab( tab, eemin<Uint32>( selectedIdx, tabWidget->getTabCount() - 1 ) );
			break;
		}
		case NewTabPosition::Last:
		default:
			break;
	}
}

void App::onColorSchemeChanged( const std::string& ) {
	refreshOfflineManualAppearance();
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

void App::setTheme( const std::string& path ) {
	auto context = mUISceneNode->makeCurrent();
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
		UITheme::inheritBaseTheme( *theme, getDefaultThemePath(), mUISceneNode->getMediaFeatures() );

	theme->getStyleSheet().invalidateCache();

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

	mUISceneNode->reloadStyle( true, true, true );

	if ( !firstFrame ) {
		tintTitleBar();
		mPluginManager->setUIThemeReloaded();
	}
}

bool App::dirInFolderWatches( const std::string& dir ) {
	Lock l( mWatchesLock );
	for ( const auto& watch : mFolderWatches )
		if ( String::startsWith( dir, watch.first ) )
			return true;
	return false;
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

void App::onRealDocumentLoaded( UICodeEditor* editor, const std::string& path ) {
	updateEditorTitle( editor );
	if ( mSplitter->curEditorExistsAndFocused() && editor == mSplitter->getCurEditor() )
		mSettings->updateCurrentFileType();
	mSplitter->removeUnusedTab( mSplitter->tabWidgetFromEditor( editor ) );
	insertRecentFileAndUpdateUI( path );
	if ( mSplitter->curEditorExistsAndFocused() && mSplitter->getCurEditor() == editor ) {
		mSettings->updateDocumentMenu();
		updateDocInfo( editor->getDocument() );
	}

	if ( !path.empty() ) {
		UITab* tab = reinterpret_cast<UITab*>( editor->getData() );
		tab->setTooltipText( path );
	}

	TextDocument& doc = editor->getDocument();
	std::string filePath =
		doc.hasFilepath() ? doc.getFilePath()
						  : ( !doc.getLoadingFilePath().empty() ? doc.getLoadingFilePath() : "" );

	if ( mFileWatcher && !filePath.empty() &&
		 ( !mDirTree || !mDirTree->isDirInTree( filePath ) ) ) {
		std::string dir( FileSystem::fileRemoveFileName( filePath ) );
		mThreadPool->run( [this, dir] {
			if ( mFileWatcher && !dirInFolderWatches( dir ) ) {
				auto watchId = mFileWatcher->addWatch( dir, mFileSystemListener );
				Lock l( mWatchesLock );
				mFilesFolderWatches[dir] = watchId;
			}
		} );
	}
}

void App::onDocumentLoaded( UICodeEditor* editor, const std::string& path ) {
	if ( editor->getData() == 0 )
		return;

	onRealDocumentLoaded( editor, path );

	// Check if other editor is using the same document and needs to receive the same notification
	const TextDocument* docPtr = &editor->getDocument();
	mSplitter->forEachEditor( [this, &path, docPtr, editor]( UICodeEditor* otherEditor ) {
		if ( otherEditor != editor && docPtr == &otherEditor->getDocument() ) {
			onRealDocumentLoaded( otherEditor, path );
		}
	} );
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

const KeyBindings::ShortcutMap& App::getRealDefaultKeybindings() {
	if ( mRealDefaultKeybindings.empty() ) {
		// Commands without a default shortcut must become routable when assigned in settings.
		for ( const auto& [expression, command] : mKeybindings ) {
			if ( mMainLayout->hasCommand( command ) )
				mRealDefaultKeybindings[KeyBindings::toShortcut( mWindow->getInput(),
																 expression )] = command;
		}
		mRealDefaultKeybindings.insert( mRealLocalKeybindings.begin(),
										mRealLocalKeybindings.end() );
		mRealDefaultKeybindings.insert( mRealSplitterKeybindings.begin(),
										mRealSplitterKeybindings.end() );
		mRealDefaultKeybindings.insert( mRealTerminalKeybindings.begin(),
										mRealTerminalKeybindings.end() );
	}
	return mRealDefaultKeybindings;
}

KeyBindings::ShortcutMap App::getDefaultKeybindings() {
	auto bindings = UICodeEditorSplitter::getDefaultKeybindings();
	auto local = getLocalKeybindings();
	auto app = TerminalManager::getTerminalKeybindings();
	local.insert( bindings.begin(), bindings.end() );
	local.insert( app.begin(), app.end() );
	return local;
}

KeyBindings::ShortcutMap App::getLocalKeybindings() {
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const Uint32 defaultSwitchToStatusPanelModifier = KeyMod::getDefaultModifier();
#else
	const Uint32 defaultSwitchToStatusPanelModifier = KeyMod::getDefaultSecondaryModifier();
#endif
	return {
		{ { KEY_PRINTSCREEN, KEYMOD_NONE }, "take-screenshot" },
		{ { KEY_RETURN, KeyMod::getDefaultSecondaryModifier() | KeyMod::getDefaultModifier() },
		  "fullscreen-toggle" },
		{ { KEY_F3, KEYMOD_NONE }, "repeat-find" },
		{ { KEY_F3, KEYMOD_SHIFT }, "find-prev" },
		{ { KEY_F12, KEYMOD_NONE }, "console-toggle" },
		{ { KEY_Z, KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() },
		  "zen-mode" },
		{ { KEY_F, KeyMod::getDefaultModifier() }, "find-replace" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
		{ { KEY_Q, KeyMod::getDefaultModifier() }, "close-app" },
#else
		{ { KEY_Q, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "close-app" },
#endif
		{ { KEY_O, KeyMod::getDefaultModifier() }, "open-file" },
		{ { KEY_W, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "download-file-web" },
		{ { KEY_O, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-folder" },
		{ { KEY_F11, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "debug-widget-tree-view" },
		{ { KEY_K, KeyMod::getDefaultModifier() }, "open-locatebar" },
		{ { KEY_P, KeyMod::getDefaultModifier() }, "open-command-palette" },
		{ { KEY_COMMA, KeyMod::getDefaultModifier() }, "open-settings" },
		{ { KEY_COMMA, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-project-settings" },
		{ { KEY_F, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-global-search" },
		{ { KEY_L, KeyMod::getDefaultModifier() }, "go-to-line" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
		{ { KEY_M, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "menu-toggle" },
#else
		{ { KEY_M, KeyMod::getDefaultModifier() }, "menu-toggle" },
#endif
		{ { KEY_S, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "save-all" },
		{ { KEY_F9, KeyMod::getDefaultSecondaryModifier() }, "switch-side-panel" },
		{ { KEY_J,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-left" },
		{ { KEY_L,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-right" },
		{ { KEY_I,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-top" },
		{ { KEY_K,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-bottom" },
		{ { KEY_S,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-swap" },
		{ { KEY_T,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "reopen-closed-tab" },
		{ { KEY_1, defaultSwitchToStatusPanelModifier }, "toggle-status-locate-bar" },
		{ { KEY_2, defaultSwitchToStatusPanelModifier }, "toggle-status-global-search-bar" },
		{ { KEY_3, defaultSwitchToStatusPanelModifier }, "toggle-status-terminal" },
		{ { KEY_4, defaultSwitchToStatusPanelModifier }, "toggle-status-build-output" },
		{ { KEY_5, defaultSwitchToStatusPanelModifier }, "toggle-status-app-output" },
		{ { KEY_B, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "project-build-start-cancel" },
		{ { KEY_C, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "project-build-cancel" },
		{ { KEY_R, KeyMod::getDefaultModifier() }, "project-build-and-run" },
		{ { KEY_O, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "show-open-documents" },
		{ { KEY_K, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-workspace-symbol-search" },
		{ { KEY_P, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-document-symbol-search" },
		{ { KEY_N, KEYMOD_SHIFT | KeyMod::getDefaultSecondaryModifier() }, "create-new-window" },
	};
}

// Old keybindings will be rebinded to the new keybindings when they are still set to the old
// keybindind
std::map<std::string, std::string> App::getMigrateKeybindings() {
	return { { "fullscreen-toggle", "alt+return" }, { "switch-to-tab-1", "alt+1" },
			 { "switch-to-tab-2", "alt+2" },		{ "switch-to-tab-3", "alt+3" },
			 { "switch-to-tab-4", "alt+4" },		{ "switch-to-tab-5", "alt+5" },
			 { "switch-to-tab-6", "alt+6" },		{ "switch-to-tab-7", "alt+7" },
			 { "switch-to-tab-8", "alt+8" },		{ "switch-to-tab-9", "alt+9" },
			 { "switch-to-last-tab", "alt+0" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
			 { "close-app", "mod+shift+q" },		{ "menu-toggle", "mod+shift+m" },
#endif
			 { "lock-toggle", "mod+shift+l" },		{ "debug-widget-tree-view", "f11" },
			 { "project-build-and-run", "f5" },		{ "project-build-start", "mod+shift+b" } };
}

std::unordered_map<std::string, std::string>
App::getDefaultSearchKeybindings( const std::string& context ) {
	auto result = context == "document_search" ? DocSearchController::getDefaultKeybindings()
											   : GlobalSearchController::getDefaultKeybindings();
	const std::vector<std::string> inherited =
		context == "document_search"
			? std::vector<std::string>{ "repeat-find", "find-prev", "open-global-search",
										"select-all-results" }
			: std::vector<std::string>{ "find-replace" };
	const auto defaults = getDefaultKeybindings();
	for ( const auto& shortcut : KeyBindings::getOrderedShortcuts( defaults ) ) {
		const auto& command = defaults.at( shortcut );
		if ( std::find( inherited.begin(), inherited.end(), command ) != inherited.end() )
			result.try_emplace( KeyBindings::fromShortcut( mWindow->getInput(), shortcut ),
								command );
	}
	return result;
}

std::vector<std::string> App::getUnlockedCommands() {
	return {
		"take-screenshot",
		"create-new",
		"create-new-terminal",
		"create-new-welcome-tab",
		"fullscreen-toggle",
		"open-file",
		"open-folder",
		"new-folder-in-project",
		"new-folder-in-current-directory",
		"reopen-closed-tab",
		"console-toggle",
		"close-app",
		"open-locatebar",
		"open-locatebar-glob-search",
		"open-command-palette",
		"open-global-search",
		"project-build-start",
		"project-build-start-cancel",
		"project-build-cancel",
		"project-build-clean",
		"project-build-and-run",
		"project-run-executable",
		"toggle-status-locate-bar",
		"toggle-status-global-search-bar",
		"toggle-status-build-output",
		"toggle-status-terminal",
		"toggle-status-app-output",
		"menu-toggle",
		"open-settings",
		"open-project-settings",
		"open-document-settings",
		"open-terminal-settings",
		"switch-side-panel",
		"toggle-status-bar",
		"zen-mode",
		"download-file-web",
		"create-new-terminal",
		"terminal-split-left",
		"terminal-split-right",
		"terminal-split-top",
		"terminal-split-bottom",
		"terminal-split-swap",
		"reopen-closed-tab",
		"plugin-manager-open",
		"debug-widget-tree-view",
		"debug-draw-highlight-toggle",
		"debug-draw-boxes-toggle",
		"debug-draw-debug-data",
		"check-for-updates",
		"keybindings",
		"about-ecode",
		"offline-manual",
		"ecode-source",
		"show-side-panel",
		"sans-serif-font",
		"editor-font",
		"terminal-font",
		"fallback-font",
		"tree-view-configure-ignore-files",
		"show-open-documents",
		"open-workspace-symbol-search",
		"open-document-symbol-search",
		"show-folder-treeview-tab",
		"show-build-tab",
		"create-new-window",
		"reset-global-file-associations",
		"reset-project-file-associations",
		"maximize-tab-widget",
		"restore-maximized-tab-widget",
		"close-folder",
		"set-custom-date-format",
	};
}

void App::saveProject( bool onlyIfNeeded, bool sessionSnapshotEnabled ) {
	if ( !mCurrentProject.empty() ) {
		mConfig.saveProject(
			mCurrentProject, mSplitter, mConfigPath, mProjectDocConfig,
			mProjectBuildManager ? mProjectBuildManager->getConfig() : ProjectBuildConfiguration(),
			onlyIfNeeded, sessionSnapshotEnabled && mConfig.workspace.sessionSnapshot,
			mShowHiddenFiles, mPluginManager.get() );
	}
}

void App::closeEditors() {
	mRecentClosedFiles = {};

	mSplitter->removeTabWithOwnedWidgetId( "welcome_ecode" );
	mSplitter->clearNavigationHistory();
	showStatusBar( mConfig.ui.showStatusBar );

	saveProject();

	mSplitter->setCurrentEditor( nullptr );
	mSplitter->setCurrentWidget( nullptr );

	std::vector<UICodeEditor*> editors = mSplitter->getAllEditors();
	while ( !editors.empty() ) {
		UICodeEditor* editor = editors[0];
		UITabWidget* tabWidget = mSplitter->tabWidgetFromEditor( editor );
		tabWidget->removeTab( (UITab*)editor->getData(), true, true );
		editors = mSplitter->getAllEditors();
		if ( editors.size() == 1 && editors[0]->getDocument().isEmpty() )
			break;
	};

	std::vector<UITerminal*> terminals;
	mSplitter->forEachWidgetType( UI_TYPE_TERMINAL, [&terminals]( UIWidget* widget ) {
		terminals.push_back( widget->asType<UITerminal>() );
	} );

	for ( UITerminal* terminal : terminals ) {
		UITabWidget* tabWidget = mSplitter->tabWidgetFromWidget( terminal );
		if ( tabWidget )
			tabWidget->removeTab( (UITab*)terminal->getData(), true, true );
	}

	mSplitter->forEachWidgetClass( "build_settings", []( UIWidget* widget ) {
		widget->asType<UIBuildSettings>()->getTab()->removeTab( true, true );
	} );

	mSplitter->forEachTab( []( UITab* tab ) { tab->removeTab( true, true ); } );

	if ( mStatusBuildOutputController )
		mStatusBuildOutputController->clearBuildDiagnostics();
	mCurrentProject = "";
	mCurrentProjectName = "";
	mDirTree = nullptr;
	if ( mFileSystemListener )
		mFileSystemListener->setDirTree( mDirTree );

	mProjectDocConfig = ProjectConfig( mConfig.doc );
	mSettings->updateProjectSettingsMenu();
	if ( !mSplitter->getTabWidgets().empty() && mSplitter->getTabWidgets()[0]->getTabCount() == 0 )
		mSplitter->createCodeEditorInTabWidget( mSplitter->getTabWidgets()[0] );
}

void App::closeFolder() {
	if ( mCurrentProject.empty() )
		return;

	saveSidePanelTabsOrder();

	saveProject( true );

	if ( mProjectBuildManager )
		mProjectBuildManager.reset();

	if ( mSplitter->isAnyEditorDirty() && !mConfig.workspace.sessionSnapshot ) {
		UIMessageBox* msgBox = UIMessageBox::New(
			UIMessageBox::OK_CANCEL,
			i18n( "confirm_close_folder",
				  "Do you really want to close the folder?\nSome files haven't been saved." ) );
		msgBox->on( Event::OnConfirm, [this]( const Event* ) { closeEditors(); } );
		msgBox->setTitle( i18n( "close_folder_question", "Close Folder?" ) );
		msgBox->center();
		msgBox->showWhenReady();
	} else {
		closeEditors();
	}

	mProjectViewEmptyCont->setVisible( true );
	mFileSystemModel->setRootPath( "" );
	mPluginManager->setWorkspaceFolder( "" );
	updateOpenRecentFolderBtn();

	SyntaxDefinitionManager::instance()->resetFileAssociations();

	if ( mUniversalLocator )
		mUniversalLocator->updateFilesTable();
	if ( getConfig().ui.welcomeScreen ) {
		createWelcomeTab();
		mStatusBar->setVisible( false );
	}
}

void App::createWelcomeTab() {
	UIWelcomeScreen::createWelcomeScreen( this );
}

void App::createDocDirtyAlert( UICodeEditor* editor, bool showEnableAutoReload ) {
	UILinearLayout* docAlert = editor->findByClass<UILinearLayout>( "doc_alert" );

	if ( docAlert )
		return;

	const auto msg = R"xml(
	<hbox class="doc_alert" layout_width="wrap_content" layout_height="wrap_content" layout_gravity="top|right" gravity-owner="true">
		<TextView id="doc_alert_text" layout_width="wrap_content" layout_height="wrap_content" margin-right="24dp"
			text='@string(reload_current_file, "The file on the disk is more recent that the current buffer.&#xA;Do you want to reload it?")'
		/>
		<PushButton id="file_autoreload" layout_width="wrap_content" layout_height="18dp" text='@string("enable_autoreload", "Enable Auto-Reload")' margin-right="4dp"
					tooltip='@string(tooltip_autoreload_file, "Will never again warn about on disk changes but always reload unless there are local changes.")' />
		<PushButton id="file_reload" layout_width="wrap_content" layout_height="18dp" text='@string("reload", "Reload")' margin-right="4dp"
					tooltip='@string(tooltip_reload_file, "Reload the file from disk. Unsaved changes will be lost.")' />
		<PushButton id="file_overwrite" layout_width="wrap_content" layout_height="18dp" text='@string("overwrite", "Overwrite")' margin-right="4dp"
					tooltip='@string(tooltip_write_local_changes, "Writes the local changes on disk, overwriting the disk changes")' />
		<PushButton id="file_ignore" layout_width="wrap_content" layout_height="18dp" text='@string("ignore", "Ignore")'
					tooltip='@string(tooltip_ignore_file_changes, "Ignores the changes on disk without any action.")' />
	</hbox>
	)xml";
	docAlert = mUISceneNode->loadLayoutFromString( msg, editor )->asType<UILinearLayout>();

	editor->enableReportSizeChangeToChildren();

	docAlert->find( "file_autoreload" )
		->setVisible( showEnableAutoReload ? !editor->getDocument().isDirty() : false )
		->onClick( [editor, docAlert, this]( const MouseEvent* ) {
			editor->getDocument().reload();
			editor->disableReportSizeChangeToChildren();
			docAlert->close();
			editor->setFocus();
			mConfig.editor.autoReloadOnDiskChange = true;
		} );

	docAlert->find( "file_reload" )->onClick( [editor, docAlert]( const MouseEvent* ) {
		editor->getDocument().reload();
		editor->disableReportSizeChangeToChildren();
		docAlert->close();
		editor->setFocus();
	} );

	docAlert->find( "file_overwrite" )->onClick( [editor, docAlert]( const MouseEvent* ) {
		editor->getDocument().save();
		editor->disableReportSizeChangeToChildren();
		docAlert->close();
		editor->setFocus();
	} );

	docAlert->find( "file_ignore" )->onClick( [docAlert, editor]( const MouseEvent* ) {
		editor->disableReportSizeChangeToChildren();
		docAlert->close();
		editor->setFocus();
	} );

	docAlert->runOnMainThread(
		[docAlert, editor] {
			editor->disableReportSizeChangeToChildren();
			docAlert->close();
			editor->setFocus();
		},
		Seconds( 30.f ) );
}

void App::createDocDoesNotExistsInFSAlert( UICodeEditor* editor ) {
	UILinearLayout* docAlert = editor->findByClass<UILinearLayout>( "doc_alert" );

	if ( docAlert )
		return;

	const auto msg = R"xml(
	<hbox class="doc_alert" layout_width="wrap_content" layout_height="wrap_content" layout_gravity="top|right" gravity-owner="true">
		<TextView id="doc_alert_text" layout_width="wrap_content" layout_height="wrap_content" margin-right="24dp"
			text='@string(reload_current_file, "The file does not exists anymore on the disk. You are editing a non-existent file.&#xA;Do you want to continue editing the saved buffer?")'
		/>
		<PushButton id="file_continue_editing" layout_width="wrap_content" layout_height="18dp" text='@string("continue_editing", "Continue Editing")' margin-right="4dp"
					tooltip='@string(tooltip_continue_editing_file, "Continue editing the text document buffer.")' />
		<PushButton id="file_close" layout_width="wrap_content" layout_height="18dp" text='@string("close_file", "Close File")'
					tooltip='@string(tooltip_close_unexistent_file, "Closes the edited buffer")' />
	</hbox>
	)xml";
	docAlert = mUISceneNode->loadLayoutFromString( msg, editor )->asType<UILinearLayout>();

	editor->enableReportSizeChangeToChildren();

	docAlert->find( "file_continue_editing" )->onClick( [docAlert, editor]( const MouseEvent* ) {
		editor->disableReportSizeChangeToChildren();
		docAlert->close();
		editor->setFocus();
	} );

	docAlert->find( "file_close" )->onClick( [this, editor, docAlert]( const MouseEvent* ) {
		editor->disableReportSizeChangeToChildren();
		docAlert->close();
		mSplitter->closeTab( editor, UITabWidget::FocusTabBehavior::Default );
	} );

	docAlert->runOnMainThread(
		[docAlert, editor] {
			editor->disableReportSizeChangeToChildren();
			docAlert->close();
			editor->setFocus();
		},
		Seconds( 30.f ) );
}

std::map<std::string, std::string>& App::getCurrentLanguageExtensionsPriorities() {
	if ( !mCurrentProject.empty() && mCurrentProject != getPlaygroundPath() )
		return mProjectDocConfig.languagesExtensions.priorities;
	return mConfig.languagesExtensions.priorities;
}

void App::updateLanguageExtensionsPriorities() {
	SyntaxDefinitionManager::instance()->setLanguageExtensionsPriority(
		getCurrentLanguageExtensionsPriorities() );
}

void App::createDocManyLangsAlert( UICodeEditor* editor ) {
	UILinearLayout* docAlert = editor->findByClass<UILinearLayout>( "doc_alert_manylangs" );

	if ( docAlert )
		return;

	auto ext = editor->getDocument().getFileInfo().getExtension();
	auto langs = SyntaxDefinitionManager::instance()->languagesThatSupportExtension( ext );

	if ( langs.size() <= 1 )
		return;

	const auto msg = R"xml(
	<vbox class="doc_alert doc_alert_manylangs" layout_width="wrap_content" layout_height="wrap_content" layout_gravity="top|right" gravity-owner="true">
		<TextView id="doc_alert_text" layout_width="wrap_content" layout_height="wrap_content" margin-right="24dp"
			text='@string(reload_current_file, "The current document uses an extension that can be interpreted as more than one languages.&#xA;Which language is this document?")'
		/>
		<FlowLayout class="languages" layout_width="match_parent" layout_height="wrap_content" margin-right="24dp" margin-top="8dp"></FlowLayout>
		<TextView font-size="9dp" text='@string(lang_selected_default, The language selected will be set as the default language for this file extension.)' margin-top="8dp" />
	</vbox>
	)xml";
	docAlert = mUISceneNode->loadLayoutFromString( msg, editor )->asType<UILinearLayout>();

	UIFlowLayout* flow = docAlert->findByClass<UIFlowLayout>( "languages" );

	if ( !flow ) {
		docAlert->close();
		return;
	}

	for ( const auto& lang : langs ) {
		UIPushButton* btn = UIPushButton::New();
		btn->setParent( flow );
		btn->setText( lang->getLanguageName() );
		btn->setLayoutMarginRight( 8 );
		btn->onClick( [this, editor, lang, docAlert, ext]( auto ) {
			editor->setSyntaxDefinition( *lang );
			editor->disableReportSizeChangeToChildren();
			docAlert->close();
			editor->setFocus();
			getCurrentLanguageExtensionsPriorities()[ext] = lang->getLSPName();
			updateLanguageExtensionsPriorities();
		} );
	}

	editor->enableReportSizeChangeToChildren();

	docAlert->runOnMainThread(
		[docAlert, editor] {
			editor->disableReportSizeChangeToChildren();
			docAlert->close();
			editor->setFocus();
		},
		Seconds( 30.f ) );
}

void App::loadImageFromMedium( const std::string& path, bool isMemory, bool forcePreview,
							   bool forceTab ) {
	if ( ( isMemory && !Image::isImage( reinterpret_cast<const unsigned char*>( path.data() ),
										path.size() ) ) ||
		 ( !isMemory && ( !FileSystem::fileExists( path ) || !Image::isImage( path ) ) ) )
		return;

	if ( !forceTab && ( mConfig.ui.imagesQuickPreview || forcePreview ) ) {
		UIImageViewer* imageView = mImageLayout->findByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER );

		if ( imageView ) {
			mImageLayout->setEnabled( true )->setVisible( true );
			if ( !imageView->hasEventsOfType( Event::OnResourceLoaded ) ) {
				imageView->on( Event::OnResourceLoaded, [this, imageView]( auto ) {
					if ( mImageLayout->isVisible() ) {
						mImageLayout->getFirstChild()->setFocus();
					} else {
						imageView->reset();
					}
				} );
			}
			imageView->loadImageAsync( path, isMemory, true );
		}
	} else {
		UIImageViewer* imageView = UIImageViewer::New();
		imageView->setUseNativeImageSize( true );
		auto [tab, iv] =
			mSplitter->createWidget( imageView, i18n( "image_viewer", "Image Viewer" ) );

		imageView->on( Event::OnResourceLoaded, [tab, imageView, this]( auto ) {
			tab->setText( imageView->getImageName().empty() ? i18n( "image_viewer", "Image Viewer" )
															: String( imageView->getImageName() ) );
			std::string path( imageView->getImagePath() );
			std::string ext( FileSystem::fileExtension( path ) );
			String::toLowerInPlace( ext );
			tab->setTooltipText( path );
			auto icon = findIcon( "filetype-" + ext );
			tab->setIcon( icon ? icon : findIcon( "file" ) );
			if ( mProjectTreeView && mConfig.editor.syncProjectTreeWithEditor ) {
				mProjectTreeView->setFocusOnSelection( false );
				if ( !mCurrentProject.empty() && String::startsWith( path, mCurrentProject ) ) {
					mProjectTreeView->openRowWithPath( path.substr( mCurrentProject.size() ) );
				} else {
					mProjectTreeView->openRowWithPath( FileSystem::fileNameFromPath( path ) );
				}
				mProjectTreeView->setFocusOnSelection( true );
			}
		} );
		imageView->loadImageAsync( path, isMemory, true );
	}
}

void App::loadImageFromMemory( const std::string& content ) {
	loadImageFromMedium( content, true, true );
}

void App::loadImageFromPath( const std::string& path ) {
	loadImageFromMedium( path, false );
}

void App::loadAudioFromPath( const std::string& path, bool autoPlay ) {
	if ( !SoundFileFactory::isValidAudioFile( path ) )
		return;
	UIAudioPlayer* audioPlayer = UIAudioPlayer::New();
	auto [tab, iv] = mSplitter->createWidget( audioPlayer, i18n( "audio_player", "Audio Player" ) );
	tab->setText( FileSystem::fileNameFromPath( path ) )->setTooltipText( path );
	std::string ext( FileSystem::fileExtension( path ) );
	String::toLowerInPlace( ext );
	auto icon = findIcon( "filetype-" + ext );
	tab->setIcon( icon ? icon : findIcon( "file" ) );
	audioPlayer->loadFromPath( path, autoPlay );
}

void App::loadDiffFromMemory( const std::string& content, const std::string& originalFilePath,
							  const std::string& oldFilePath, const std::string& repoPath,
							  bool interactiveFileHeaders ) {
	if ( UIDiffView::isMultiFileDiff( content ) ) {
		auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" ) + ": " + originalFilePath;
		auto icon = findIcon( "filetype-diff" );

		auto multiDiff = UIMultiDiffView::New( content, repoPath, mConfig.editor.diffViewMode,
											   interactiveFileHeaders );
		auto [tab, iv] = getSplitter()->createWidget( multiDiff, diffViewTitle );
		tab->setIcon( icon ? std::move( icon ) : findIcon( "file" ) );
		tab->setText( diffViewTitle );

		for ( auto* diffView : multiDiff->getDiffViews() ) {
			configureDiffView( diffView );
			diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
		}
		return;
	}

	auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" );
	auto* diffView = Tools::UIDiffView::New();
	configureDiffView( diffView );
	diffView->setAutoDeleteOldTempImage( true );
	auto [tab, iv] = getSplitter()->createWidget( diffView, diffViewTitle );
	if ( !tab )
		return;
	if ( !originalFilePath.empty() ) {
		std::string fileName = FileSystem::fileNameFromPath( originalFilePath );
		tab->setText( diffViewTitle + ": " + fileName );
		tab->setTooltipText( originalFilePath );
	} else {
		tab->setText( diffViewTitle );
	}
	auto icon = findIcon( "filetype-diff" );
	tab->setIcon( icon ? std::move( icon ) : findIcon( "file" ) );
	diffView->setHeadersVisible( true );
	diffView->loadFromPatch( content, originalFilePath, oldFilePath );
	diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
	registerUnlockedCommands( *diffView );
}

void App::loadDiffFromPath( const std::string& path ) {
	std::string content;
	if ( !FileSystem::fileGet( path, content ) )
		return;

	if ( UIDiffView::isMultiFileDiff( content ) ) {
		auto diffViewTitle =
			i18n( "diff_viewer", "Diff Viewer" ) + ": " + FileSystem::fileNameFromPath( path );
		auto icon = findIcon( "filetype-diff" );

		auto multiDiff = UIMultiDiffView::New( content, "", mConfig.editor.diffViewMode );
		auto [tab, iv] = getSplitter()->createWidget( multiDiff, diffViewTitle );
		tab->setIcon( icon ? std::move( icon ) : findIcon( "file" ) );
		tab->setText( diffViewTitle );

		for ( auto* diffView : multiDiff->getDiffViews() ) {
			configureDiffView( diffView );
			diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
		}
		return;
	}

	auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" );
	auto* diffView = Tools::UIDiffView::New();
	configureDiffView( diffView );
	auto [tab, iv] = mSplitter->createWidget( diffView, i18n( "diff_viewer", "Diff Viewer" ) );
	if ( !path.empty() ) {
		std::string fileName = FileSystem::fileNameFromPath( path );
		tab->setText( diffViewTitle + ": " + fileName );
		tab->setTooltipText( path );
	} else {
		tab->setText( diffViewTitle );
	}
	auto icon = findIcon( "filetype-diff" );
	tab->setIcon( icon ? icon : findIcon( "file" ) );

	diffView->setHeadersVisible( true );
	diffView->loadFromPatch( content, path );
	diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
	registerUnlockedCommands( *diffView );
}

void App::loadDiffFromPaths( const std::string& oldPath, const std::string& newPath ) {
	auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" );
	auto* diffView = Tools::UIDiffView::New();
	configureDiffView( diffView );
	auto [tab, iv] = mSplitter->createWidget( diffView, i18n( "diff_viewer", "Diff Viewer" ) );
	if ( !newPath.empty() ) {
		std::string fileName = FileSystem::fileNameFromPath( newPath );
		tab->setText( diffViewTitle + ": " + fileName );
		tab->setTooltipText( newPath );
	} else {
		tab->setText( diffViewTitle );
	}
	auto icon = findIcon( "filetype-diff" );
	tab->setIcon( icon ? icon : findIcon( "file" ) );

	diffView->setHeadersVisible( true );
	diffView->loadFromFile( oldPath, newPath );
	diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
	registerUnlockedCommands( *diffView );
}

void App::loadDiffFromStrings( const std::string& str, const std::string& otherStr ) {
	auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" );
	auto* diffView = Tools::UIDiffView::New();
	configureDiffView( diffView );
	auto [tab, iv] = mSplitter->createWidget( diffView, i18n( "diff_viewer", "Diff Viewer" ) );
	tab->setText( diffViewTitle );
	auto icon = findIcon( "filetype-diff" );
	tab->setIcon( icon ? icon : findIcon( "file" ) );
	diffView->setHeadersVisible( true );
	diffView->loadFromStrings( str, otherStr );
	diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
	registerUnlockedCommands( *diffView );
}

void App::configureDiffView( UIDiffView* diffView ) {
	if ( diffView ) {
		diffView->setViewMode( mConfig.editor.diffViewMode );
		mConfig.editor.applyDiffImagePreviewMaxHeight( *diffView );
	}
}

void App::openFileFromPath( const std::string& path ) {
	std::string ext = FileSystem::fileExtension( path );
	if ( !Image::isImageExtension( path ) && !SoundFileFactory::isKnownFileExtension( path ) &&
		 !PathHelper::isOpenExternalExtension( ext ) && TextDocument::fileMightBeBinary( path ) ) {
		auto msgBox = UIMessageBox::New(
			UIMessageBox::YES_NO,
			i18n( "open_binary_file_warning",
				  "File looks like a binary file. Are you sure "
				  "you want to open it as a document?\nOtherwise it will try to open the "
				  "file with an external application." ) );
		msgBox->getButtonOK()->setText( i18n( "open_as_document", "Open as document" ) );
		msgBox->getButtonOK()->getIcon()->setVisible( false );
		msgBox->getButtonCancel()->setText( i18n( "open_externally", "Open externally" ) );
		msgBox->getButtonCancel()->getIcon()->setVisible( false );
		msgBox->setCloseShortcut( { KEY_ESCAPE } );
		msgBox->on( Event::OnConfirm, [this, path]( auto ) { loadFileFromPath( path ); } );
		msgBox->on( Event::OnCancel, [path]( auto ) {
			FileInfo f( path );
			if ( f.isExecutable() )
				Sys::execute( path );
			else
				Engine::instance()->openURI( path );
		} );
		msgBox->showWhenReady();
	} else {
		loadFileFromPath( path );
	}
}

bool App::loadFileFromPath(
	std::string path, bool inNewTab, UICodeEditor* codeEditor,
	std::function<void( UICodeEditor* codeEditor, const std::string& path )> onLoaded,
	FileOpenMode mode ) {
	std::string ext = FileSystem::fileExtension( path );

	if ( ext == "lnk" ) {
		auto target = Sys::getShortcutTarget( path );
		if ( !target.empty() ) {
			if ( !FileSystem::fileExists( target ) )
				return false;
			path = std::move( target );
			ext = FileSystem::fileExtension( path );
		} else if ( !FileSystem::fileExists( path ) )
			return false;
	}

	const bool tryFindMimeType = mode == FileOpenMode::DetectMimeType;
	if ( ( ext != "svg" || ( mConfig.ui.openSvgAsImage && mode != FileOpenMode::SvgAsText &&
							 FileSystem::fileExists( path ) ) ) &&
		 ( Image::isImageExtension( path ) || tryFindMimeType ) && Image::isImage( path ) ) {
		loadImageFromPath( path );
	} else if ( ( SoundFileFactory::isKnownFileExtension( path ) || tryFindMimeType ) &&
				SoundFileFactory::isValidAudioFile( path ) ) {
		loadAudioFromPath( path );
	} else if ( mode != FileOpenMode::BinaryAsDocument &&
				PathHelper::isOpenExternalExtension( ext ) ) {
		Engine::instance()->openURI( path );
	} else if ( tryFindMimeType && TextDocument::fileMightBeBinary( path ) ) {
		// Trigger the warning message box with the message "File looks like a binary file"
		openFileFromPath( path );
	} else {
		UITab* tab = mSplitter->isDocumentOpen( path );
		auto onLoadedRestoreState = [this, onLoaded = std::move( onLoaded )](
										UICodeEditor* codeEditor, const std::string& path ) {
			restoreClosedDocumentState( codeEditor, path );
			if ( onLoaded )
				onLoaded( codeEditor, path );
		};

		if ( tab && tab->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
			UICodeEditor* editor = tab->getOwnedWidget()->asType<UICodeEditor>();
			if ( inNewTab ) {
				auto d = mSplitter->loadDocumentInNewTab( editor->getDocumentRef() );
				updateEditorTitle( d.second );
			} else {
				mSplitter->loadDocument( editor->getDocumentRef(), editor );
				updateEditorTitle( editor );
			}
		} else {
			if ( inNewTab ) {
				mSplitter->loadAsyncFileFromPathInNewTab( path, onLoadedRestoreState );
			} else {
				mSplitter->loadAsyncFileFromPath( path, codeEditor, onLoadedRestoreState );
			}
		}
	}

	return true;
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

UITab* App::createMarkdownPreview( UITabWidget* tabWidget, const std::string& path,
								   const std::string& sourcePath, UICodeEditor* editor,
								   bool focus ) {
	auto* preview = eeNew( UIMarkdownPreview, ( sourcePath ) );
	auto* mdView = preview->getMarkdownView();
	mdView->loadFromString( "", path );
	if ( !path.empty() && ( !editor || editor->getDocument().isLoading() ||
							path != editor->getDocument().getFilePath() ) )
		mdView->loadFromFile( path );
	if ( editor )
		preview->bindSource( editor );
	const std::string filename = editor && path == editor->getDocument().getFilePath()
									 ? editor->getDocument().getFilename()
									 : FileSystem::fileNameFromPath( path );
	auto title = i18n( "markdown_live_preview_colon", "Markdown Live Preview:" ) + " " + filename;
	auto [tab, _] = getSplitter()->createWidgetInTabWidget( tabWidget, preview, title, focus );
	tab->setIcon( findIcon( "filetype-md" ) );
	tab->setTooltipText( title );
	registerUnlockedCommands( *preview );
	return tab;
}

void App::bindMarkdownPreviewSources() {
	getSplitter()->forEachTabWidget( [this]( UITabWidget* tabWidget ) {
		for ( size_t i = 0; i < tabWidget->getTabCount(); ++i ) {
			auto* widget = tabWidget->getTab( i )->getOwnedWidget();
			if ( widget && widget->isWidget() &&
				 widget->asType<UIWidget>()->hasClass( "markdown-preview" ) ) {
				auto* preview = widget->asType<UIMarkdownPreview>();
				if ( auto* editor = getSplitter()->findEditorFromPath( preview->getSourcePath() ) )
					preview->bindSource( editor );
			}
		}
	} );
}

void App::onCodeEditorCreated( UICodeEditor* editor, TextDocument& doc ) {
	if ( mStatusBuildOutputController )
		mStatusBuildOutputController->registerEditor( editor );
	const CodeEditorConfig& config = mConfig.editor;
	const DocumentConfig& docc = !mCurrentProject.empty() && !mProjectDocConfig.useGlobalSettings
									 ? mProjectDocConfig.doc
									 : mConfig.doc;
	editor->setFontSize( config.fontSize.asPixels( 0, Sizef(), mUISceneNode->getDPI() ) );
	editor->setEnableColorPickerOnSelection( true );
	editor->setDisplayLockedIcon( true );
	editor->setColorScheme( mSplitter->getCurrentColorScheme() );
	editor->setShowLineNumber( config.showLineNumbers );
	editor->setShowWhitespaces( config.showWhiteSpaces );
	editor->setShowLineEndings( config.showLineEndings );
	editor->setShowIndentationGuides( config.showIndentationGuides );
	editor->setHighlightMatchingBracket( config.highlightMatchingBracket );
	editor->setVerticalScrollBarEnabled( config.verticalScrollbar );
	editor->setHorizontalScrollBarEnabled( config.horizontalScrollbar );
	editor->setHighlightCurrentLine( config.highlightCurrentLine );
	editor->setTabWidth( docc.tabWidth );
	editor->setLineBreakingColumn( docc.lineBreakingColumn );
	editor->setColumnRulers( config.columnRulers );
	editor->setHighlightSelectionMatch( config.highlightSelectionMatch );
	editor->setEnableColorPickerOnSelection( config.colorPickerSelection );
	editor->setColorPreview( config.colorPreview );
	editor->setFont( mFontMono );
	editor->setMenuIconSize( mMenuIconSize );
	editor->setAutoCloseXMLTags( config.autoCloseXMLTags );
	editor->setLineSpacing( config.lineSpacing );
	editor->setCursorBlinkTime( config.cursorBlinkingTime );
	editor->setCursorShape( config.cursorShape );
	editor->setLineWrapKeepIndentation( config.wrapKeepIndentation );
	editor->setLineWrapMode( config.wrapMode );
	editor->setLineWrapType( config.wrapType );
	editor->setFoldDrawable( findIcon( "chevron-down", PixelDensity::dpToPxI( 12 ) ) );
	editor->setFoldedDrawable( findIcon( "chevron-right", PixelDensity::dpToPxI( 12 ) ) );
	editor->setTabStops( mConfig.doc.tabStops );
	editor->setLigatureFeatures( mConfig.editor.fontFeatures );
	editor->setEnableInlineColorBoxes( config.inlineColorBoxes );

	doc.setAutoCloseBrackets( !mConfig.editor.autoCloseBrackets.empty() );
	doc.setAutoCloseBracketsPairs( makeAutoClosePairs( mConfig.editor.autoCloseBrackets ) );
	doc.setTabOutEnabled( mConfig.doc.tabOutEnabled );
	doc.setTabOutChars( String::fromUtf8( mConfig.doc.tabOutChars ) );
	// The configured default applies to new files; loaded files retain their detected format.
	if ( !doc.hasFilepath() )
		doc.setLineEnding( docc.lineEndings );
	doc.setTrimTrailingWhitespaces( docc.trimTrailingWhitespaces );
	doc.setForceNewLineAtEndOfFile( docc.forceNewLineAtEndOfFile );
	doc.setIndentType( docc.indentSpaces ? TextDocument::IndentType::IndentSpaces
										 : TextDocument::IndentType::IndentTabs );
	doc.setIndentWidth( docc.indentWidth );
	doc.setAutoDetectIndentType( docc.autoDetectIndentType );
	doc.setAutoIndent( docc.autoIndent );
	doc.setBOM( docc.writeUnicodeBOM );

	doc.getFoldRangeService().setEnabled( config.codeFoldingEnabled );
	editor->setFoldsAlwaysVisible( config.codeFoldingAlwaysVisible );
	editor->setFoldsRefreshTime( config.codeFoldingRefreshFreq );

	if ( !config.tabIndentCharacter.empty() ) {
		String indentChar( config.tabIndentCharacter );
		if ( indentChar.size() == 1 )
			editor->setTabIndentCharacter( indentChar[0] );
	}
	editor->setTabIndentAlignment( config.tabIndentAlignment );

	editor->addKeyBinds( getLocalKeybindings() );
	editor->addUnlockedCommands( getUnlockedCommands() );
	doc.setCommand( "save-doc", [this] { saveDoc(); } );
	doc.setCommand( "save-as-doc", [this] {
		if ( mSplitter->curEditorExistsAndFocused() )
			saveFileDialog( mSplitter->getCurEditor() );
	} );
	doc.setCommand( "save-all", [this] { saveAll(); } );
	doc.setCommand( "repeat-find", [this] {
		mDocSearchController->findNextText( mDocSearchController->getSearchState() );
	} );
	doc.setCommand( "find-prev", [this] {
		mDocSearchController->findPrevText( mDocSearchController->getSearchState() );
	} );
	doc.setCommand( "lock", [this] {
		if ( mSplitter->curEditorExistsAndFocused() ) {
			mSplitter->getCurEditor()->setLocked( true );
			mSettings->updateDocumentMenu();
		}
	} );
	doc.setCommand( "unlock", [this] {
		if ( mSplitter->curEditorExistsAndFocused() ) {
			mSplitter->getCurEditor()->setLocked( false );
			mSettings->updateDocumentMenu();
		}
	} );
	doc.setCommand( "lock-toggle", [this] {
		if ( mSplitter->curEditorExistsAndFocused() ) {
			mSplitter->getCurEditor()->setLocked( !mSplitter->getCurEditor()->isLocked() );
			mSettings->updateDocumentMenu();
		}
	} );
	doc.setCommand( "go-to-line", [this] { mUniversalLocator->goToLine(); } );
	doc.setCommand( "load-current-dir", [this] { loadCurrentDirectory(); } );
	doc.setCommand( "open-in-new-window", [this] {
		auto editor = mSplitter->getCurEditor();
		if ( editor == nullptr || editor->getDocumentRef() == nullptr ||
			 editor->getDocumentRef()->getFilePath().empty() )
			return;
		openInNewWindow( "\"" + editor->getDocumentRef()->getFilePath() + "\"" );
	} );
	doc.setCommand( "move-to-new-window", [this] {
		auto editor = mSplitter->getCurEditor();
		if ( editor == nullptr || editor->getDocumentRef() == nullptr ||
			 editor->getDocumentRef()->getFilePath().empty() )
			return;
		UITabWidget* tabWidget = mSplitter->tabWidgetFromEditor( editor );
		if ( tabWidget )
			tabWidget->removeTab( (UITab*)editor->getData() );
		openInNewWindow( "\"" + editor->getDocumentRef()->getFilePath() + "\"" );
	} );
	doc.setCommand( "move-tab-to-start", [this] {
		auto widget = mSplitter->getCurWidget();
		if ( widget == nullptr || widget->getData() == 0 )
			return;
		UITabWidget* tabWidget = mSplitter->tabWidgetFromWidget( widget );
		if ( tabWidget ) {
			UITab* tab = (UITab*)widget->getData();
			tabWidget->moveTab( tab, 0 );
		}
	} );
	doc.setCommand( "move-tab-to-end", [this] {
		auto widget = mSplitter->getCurWidget();
		if ( widget == nullptr || widget->getData() == 0 )
			return;
		UITabWidget* tabWidget = mSplitter->tabWidgetFromWidget( widget );
		if ( tabWidget ) {
			UITab* tab = (UITab*)widget->getData();
			tabWidget->moveTab( tab, tabWidget->getTabCount() );
		}
	} );
	doc.setCommand( "clone-document-buffer", [this] {
		if ( mSplitter->curEditorExistsAndFocused() && mSplitter->getCurEditor() ) {
			UICodeEditor* editor = mSplitter->getCurEditor();
			auto d = mSplitter->createCodeEditorInTabWidget(
				mConfig.editor.openDocumentsInMainSplit
					? mSplitter->getPreferredTabWidget()
					: mSplitter->tabWidgetFromWidget( editor ) );
			if ( d.first == nullptr && d.second == nullptr && !mSplitter->getTabWidgets().empty() )
				d = mSplitter->createCodeEditorInTabWidget( mSplitter->getTabWidgets()[0] );
			if ( d.first != nullptr && d.second != nullptr ) {
				d.first->getTabWidget()->setTabSelected( d.first );
				d.second->getDocument().textInput( editor->getDocument().getText() );
				d.second->getDocument().setSyntaxDefinition(
					editor->getDocument().getSyntaxDefinition() );
			}
		}
	} );
	doc.setCommand( "compare-with-active-tab", [this] {
		if ( mSplitter->curEditorExistsAndFocused() && mSplitter->getCurEditor() ) {
			UICodeEditor* editor = mSplitter->getCurEditor();
			UICodeEditor* otherEditor = nullptr;
			auto tabWidget = mSplitter->getCurTabWidget();
			if ( tabWidget && tabWidget->getTabSelected() &&
				 tabWidget->getTabSelected()->getOwnedWidget() != editor &&
				 tabWidget->getTabSelected()->getOwnedWidget()->isType( UI_TYPE_CODEEDITOR ) ) {
				otherEditor = mSplitter->getCurTabWidget()
								  ->getTabSelected()
								  ->getOwnedWidget()
								  ->asType<UICodeEditor>();
			}

			if ( otherEditor ) {
				loadDiffFromStrings( editor->getDocument().toUtf8String(),
									 otherEditor->getDocument().toUtf8String() );
			}
		}
	} );
	mDateTimeController->registerCommands( doc );
	registerUnlockedCommands( doc );

	editor->on( Event::OnDocumentSave, [this]( const Event* event ) {
		UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
		updateEditorTabTitle( editor );
		if ( mSplitter->curEditorExistsAndFocused() && mSplitter->getCurEditor() == editor )
			editor->setFocus();
		auto nativePath = []( const std::string& path ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
			return std::filesystem::path( String( path ).toWideString() );
#else
			return std::filesystem::path( path );
#endif
		};
		std::error_code pathError;
		const auto& savedPath = editor->getDocument().getFilePath();
		// Opening a document can canonicalize its path. Recognize symlinked profiles and
		// files as well as the original spelling (for example /tmp versus /private/tmp).
		if ( savedPath == mKeybindingsPath ||
			 std::filesystem::equivalent( nativePath( savedPath ), nativePath( mKeybindingsPath ),
										  pathError ) ) {
			reloadKeybindings();
		} else if ( mFileSystemMatcher && mFileSystemMatcher->getIgnoreFilePath() ==
											  editor->getDocument().getFilePath() ) {
			loadFileSystemMatcher( mFileSystemMatcher ? mFileSystemMatcher->getPath()
													  : mCurrentProject );
			refreshFolderView();
		}
		if ( !editor->getDocument().hasSyntaxDefinition() ) {
			editor->setSyntaxDefinition( editor->getDocument().guessSyntax() );
		}
		if ( editor->getData() ) {
			UITab* tab = (UITab*)editor->getData();
			tab->removeClass( "tab_file_deleted" );
		}
	} );

	editor->on( Event::OnDocumentDirtyOnFileSystem, [this, editor]( const Event* event ) {
		const DocEvent* docEvent = static_cast<const DocEvent*>( event );
		FileInfo file( docEvent->getDoc()->getFileInfo().getFilepath() );
		TextDocument* doc = docEvent->getDoc();
		if ( FileSystem::fileExists( doc->getFileInfo().getFilepath() ) ) { // File modified!
			if ( doc->getFileInfo() != file ) {
				if ( !mConfig.editor.autoReloadOnDiskChange || doc->isDirty() ) {
					editor->runOnMainThread( [this, editor]() { createDocDirtyAlert( editor ); } );
				} else {
					auto hash = String::hash( "OnDocumentDirtyOnFileSystem-" +
											  docEvent->getDoc()->getFilePath() );
					editor->removeActionsByTag( hash );
					editor->runOnMainThread(
						[doc, this]() {
							auto docRef = mSplitter->getTextDocumentRef( doc );
							if ( docRef )
								docRef->reload();
						},
						Seconds( 0.5f ), hash );
				}
			}
		} else { // File deleted!
			if ( editor->getData() ) {
				UITab* tab = (UITab*)editor->getData();
				tab->ensureMainThread( [this, tab, doc] {
					tab->addClass( "tab_file_deleted" );
					auto docRef = mSplitter->getTextDocumentRef( doc );
					if ( docRef )
						docRef->setDirtyUntilSave();
				} );
			}
		}
	} );

	editor->getKeyBindings().reset();
	editor->getKeyBindings().addKeybindsStringUnordered( mKeybindings );
	editor->getMouseBindings().reset();
	editor->getMouseBindings().addMousebindsString( mMousebindings );

	editor->on( Event::OnClose, [this, editor]( auto ) {
		if ( SceneManager::existsSingleton() && !SceneManager::instance()->isShuttingDown() &&
			 editor->hasClass( NOT_UNIQUE_FILENAME ) )
			updateNonUniqueTabTitles();
	} );

	editor->on( Event::OnDocumentClosed, [this, editor]( const Event* event ) {
		if ( !appInstance )
			return;
		const DocEvent* docEvent = static_cast<const DocEvent*>( event );
		std::string dir( FileSystem::fileRemoveFileName( docEvent->getDoc()->getFilePath() ) );
		if ( dir.empty() )
			return;
		rememberClosedDocumentState( editor );
		mRecentClosedFiles.push( docEvent->getDoc()->getFilePath() );
		mSettings->updatedReopenClosedFileState();
		Lock l( mWatchesLock );
		auto itWatch = mFilesFolderWatches.find( dir );
		if ( mFileWatcher && itWatch != mFilesFolderWatches.end() ) {
			if ( !mDirTree || !mDirTree->isDirInTree( dir ) )
				mFileWatcher->removeWatch( itWatch->second );
			mFilesFolderWatches.erase( itWatch );
		}
	} );

	editor->on( Event::OnDocumentMoved, [this]( const Event* event ) {
		if ( !appInstance )
			return;
		UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
		editor->runOnMainThread( [this, editor] {
			updateEditorTabTitle( editor );

			UITab* tab = reinterpret_cast<UITab*>( editor->getData() );
			tab->setTooltipText(
				editor->getDocument().hasFilepath() ? editor->getDocument().getFilePath() : "" );

			editor->setSyntaxDefinition( editor->getDocument().guessSyntax() );
		} );
	} );

	auto docChanged = [this]( const Event* event ) {
		if ( !Engine::isMainThread() )
			return;
		const DocEvent* synEvent = static_cast<const DocEvent*>( event );
		UICodeEditor* editor = event->getNode()->asType<UICodeEditor>();
		auto icon = findIcon(
			UIIconThemeManager::getIconNameFromFileName( synEvent->getDoc()->getFilename() ) );
		if ( !icon )
			icon = findIcon( "file" );
		if ( !icon )
			return;
		if ( editor->getData() ) {
			UITab* tab = (UITab*)editor->getData();
			tab->setIcon( std::move( icon ) );
		}
		editor->getDocument().setHExtLanguageType( mProjectDocConfig.hExtLanguageType );

		auto ext = editor->getDocument().getFileInfo().getExtension();
		if ( SyntaxDefinitionManager::instance()->extensionCanRepresentManyLanguages( ext ) ) {
			auto& priorities = getCurrentLanguageExtensionsPriorities();
			auto hasConfig = priorities.find( ext );
			const SyntaxDefinition* def = nullptr;
			if ( hasConfig != priorities.end() &&
				 ( def = SyntaxDefinitionManager::instance()->getPtrByLSPName(
					   hasConfig->second ) ) ) {
				editor->setSyntaxDefinition( *def );
			} else {
				createDocManyLangsAlert( editor );
			}
		}
	};

	auto docLoaded = [this, editor, docChanged]( const Event* event ) {
		auto ext = editor->getDocument().getFileInfo().getExtension();
		if ( ext == "svg" ) {
			editor->getDocument().setCommand(
				"show-image-preview", [this]( TextDocument::Client* client ) {
					loadImageFromMedium(
						static_cast<UICodeEditor*>( client )->getDocument().toUtf8String(), true,
						true );
				} );
			editor->on( Event::OnCreateContextMenu, [this]( const Event* event ) {
				auto cevent = static_cast<const ContextMenuEvent*>( event );
				cevent->getMenu()
					->add( i18n( "show_image_preview", "Show Image Preview" ),
						   findIcon( "filetype-jpg" ) )
					->setId( "show-image-preview" );
			} );
		} else if ( ext == "md" || ext == "markdown" ) {
			editor->getDocument().setCommand(
				"show-markdown-preview", [this]( TextDocument::Client* client ) {
					auto splitter = getSplitter();
					auto editor = static_cast<UICodeEditor*>( client );
					auto doc = editor->getDocumentRef();

					auto tabWidget = splitter->getCurTabWidget();
					bool removeUnusedEditor = false;

					if ( splitter->getTabWidgets().size() >= 2 ) {
						tabWidget = splitter->getTabWidgets()[1];
					} else if ( splitter->getTabWidgets().size() == 1 ) {
						splitter->split( SplitDirection::Right, splitter->getCurWidget(), false );
						tabWidget = splitter->getTabWidgets()[1];
						removeUnusedEditor = true;
					}

					createMarkdownPreview( tabWidget, doc->getFilePath(), doc->getFilePath(),
										   editor );

					if ( removeUnusedEditor )
						splitter->removeUnusedTab( tabWidget );
				} );
		} else if ( ext == "diff" || ext == "patch" ) {
			editor->getDocument().setCommand(
				"show-diff-preview", [this]( TextDocument::Client* client ) {
					auto editor = static_cast<UICodeEditor*>( client );
					if ( getSplitter()->editorExists( editor ) ) {
						if ( !editor->isDirty() ) {
							loadDiffFromPath( editor->getDocument().getFilePath() );
						} else {
							loadDiffFromMemory( editor->getDocument().toUtf8String(),
												editor->getDocument().getFilePath() );
						}
					}
				} );
		}

		editor->getDocument().setCommand( "compare-to", [this]( TextDocument::Client* client ) {
			auto dialog = openFileDialog( false );
			auto editor = static_cast<UICodeEditor*>( client );
			dialog->on( Event::OpenFile, [this, editor]( const Event* event ) {
				if ( !getSplitter()->editorExists( editor ) )
					return;
				auto files = event->getNode()->asType<UIFileDialog>()->getFullPaths();
				if ( !files.empty() ) {
					if ( editor->isDirty() ) {
						std::string otherStr;
						if ( FileSystem::fileGet( files[0], otherStr ) ) {
							loadDiffFromStrings( editor->getDocument().toUtf8String(), otherStr );
						}
					} else {
						loadDiffFromPaths( editor->getDocument().getFilePath(), files[0] );
					}
				}
			} );
		} );

		editor->getDocument().setCommand(
			"compare-with-clipboard", [this]( TextDocument::Client* client ) {
				auto editor = static_cast<UICodeEditor*>( client );
				loadDiffFromStrings( editor->getDocument().toUtf8String(),
									 getWindow()->getClipboard()->getText() );
			} );

		editor->on( Event::OnCreateContextMenu, [this]( const Event* event ) {
			auto editor = event->getNode()->asType<UICodeEditor>();
			auto ext = editor->getDocument().getFileInfo().getExtension();
			auto cevent = static_cast<const ContextMenuEvent*>( event );
			auto menu = cevent->getMenu();

			UIPopUpMenu* compareMenu = UIPopUpMenu::New();
			compareMenu
				->add( i18n( "compare_to_ellipsis", "Compare to..." ), nullptr,
					   getKeybind( "compare-to" ) )
				->setId( "compare-to" );
			compareMenu
				->add( i18n( "compare_with_clipboard", "Compare with clipboard" ), nullptr,
					   getKeybind( "compare-with-clipboard" ) )
				->setId( "compare-with-clipboard" );

			menu->addSeparator();
			menu->addSubMenu( i18n( "compare", "Compare" ), findIcon( "diff" ), compareMenu );

			if ( ext == "md" || ext == "markdown" ) {
				menu->addSeparator();
				menu->add( i18n( "show_markdown_preview", "Show Markdown Live Preview" ),
						   findIcon( "filetype-md" ), getKeybind( "show-markdown-preview" ) )
					->setId( "show-markdown-preview" );
			} else if ( ext == "diff" || ext == "patch" ) {
				menu->addSeparator();
				menu->add( i18n( "show_diff_preview", "Show Diff Preview" ),
						   findIcon( "filetype-diff" ), getKeybind( "show-diff-preview" ) )
					->setId( "show-diff-preview" );
			}
		} );

		docChanged( event );
	};

	editor->on( Event::OnDocumentLoaded, docLoaded );
	editor->on( Event::OnDocumentChanged, docChanged );
	editor->on( Event::OnDocumentSave, docChanged );
	editor->on( Event::OnEditorTabReady, docChanged );
	editor->on( Event::OnDocumentReloaded, [editor]( const Event* event ) {
		if ( editor->getData() ) {
			UITab* tab = (UITab*)editor->getData();
			tab->removeClass( "tab_file_deleted" );
		}
		editor->getDocument().resetUndoRedo();
	} );

	editor->on( Event::OnCursorPosChangeInteresting, [this, editor]( auto ) {
		mSplitter->addEditorPositionToNavigationHistory( editor );
	} );

	editor->showMinimap( config.minimap );
	editor->showLinesRelativePosition( config.linesRelativePosition );

	mPluginManager->onNewEditor( editor );

	if ( mTerminalMode && mTerminalModeSidePanelWasVisible &&
		 mSplitter->getTabWidgets().size() == 1 &&
		 ( mSplitter->getTabWidgets()[0]->getTabCount() == 0 ||
		   ( mSplitter->getTabWidgets()[0]->getTabCount() == 1 && mSplitter->getCurEditor() &&
			 mSplitter->getCurEditor()->getDocument().isUntitledEmpty() ) ) ) {
		showSidePanel( true );
		mConfig.ui.showSidePanel = true;
		if ( mSettings )
			getSettingsMenu()->updateViewMenu();
	}
}

void App::loadCurrentDirectory() {
	if ( !mSplitter->curEditorExistsAndFocused() )
		return;
	std::string path( mSplitter->getCurEditor()->getDocument().getFilePath() );
	if ( path.empty() )
		return;
	path = FileSystem::fileRemoveFileName( path );
	if ( !FileSystem::isDirectory( path ) )
		return;
	loadFolder( path );
}

GlobalSearchController* App::getGlobalSearchController() const {
	return mGlobalSearchController.get();
}

const std::shared_ptr<FileSystemModel>& App::getFileSystemModel() const {
	return mFileSystemModel;
}

void App::reopenClosedTab() {
	if ( mRecentClosedFiles.empty() )
		return;

	auto prevTabPath = mRecentClosedFiles.top();
	mRecentClosedFiles.pop();

	mSettings->updatedReopenClosedFileState();

	loadFileFromPath( std::move( prevTabPath ), true, nullptr, nullptr, FileOpenMode::SvgAsText );
}

std::string App::closedDocumentStateKey( const std::string& path ) const {
	if ( path.empty() )
		return {};
	return FileSystem::fileExists( path ) ? FileSystem::getRealPath( path ) : path;
}

void App::rememberClosedDocumentState( UICodeEditor* editor ) {
	if ( !editor || !editor->getDocument().hasFilepath() )
		return;

	std::string key( closedDocumentStateKey( editor->getDocument().getFilePath() ) );
	if ( key.empty() )
		return;

	mClosedDocumentState[key] = editor->getDocument().getSelections();
}

void App::restoreClosedDocumentState( UICodeEditor* editor, const std::string& path ) {
	if ( !editor )
		return;

	std::string key( closedDocumentStateKey( path ) );
	if ( key.empty() )
		return;

	auto it = mClosedDocumentState.find( key );
	if ( it == mClosedDocumentState.end() )
		return;

	editor->getDocument().setSelection( it->second );
	editor->scrollToCursor();
	mClosedDocumentState.erase( it );
}

void App::updateEditorState() {
	if ( mSplitter->curEditorExistsAndFocused() ) {
		updateEditorTitle( mSplitter->getCurEditor() );
		mSettings->updateCurrentFileType();
		mSettings->updateDocumentMenu();
	}
}

void App::removeFolderWatches() {
	std::unordered_map<std::string, efsw::WatchID> folderWatches;
	std::unordered_map<std::string, efsw::WatchID> filesFolderWatches;

	if ( !mFileWatcher )
		return;

	{
		Lock l( mWatchesLock );
		folderWatches = mFolderWatches;
		filesFolderWatches = mFilesFolderWatches;
		mFolderWatches.clear();
		mFilesFolderWatches.clear();
	}

	for ( const auto& dir : folderWatches )
		mFileWatcher->removeWatch( dir.first );

	for ( const auto& fileFolder : filesFolderWatches )
		mFileWatcher->removeWatch( fileFolder.second );
}

void App::loadDirTree( const std::string& path ) {
	Clock clock;
	mDirTreeReady = false;
	mDirTree = std::make_shared<ProjectDirectoryTree>(
		path, mThreadPool, mPluginManager.get(),
		[this]( auto path ) { loadFileFromPathOrFocus( path ); } );
	Log::info( "Loading DirTree: %s", path );
	std::vector<std::string> supportedExts(
		SyntaxDefinitionManager::instance()->getExtensionsPatternsSupported() );
	auto imgExts( Image::getImageExtensionsSupported() );
	supportedExts.reserve( supportedExts.size() + imgExts.size() );
	for ( auto& ext : imgExts ) {
		ext.insert( 0, "%." );
		ext += "$";
		supportedExts.push_back( ext );
	}
	mDirTree->scan(
		[this, clock]( ProjectDirectoryTree& dirTree ) {
			Log::info( "DirTree read in: %s. Found %ld files.", clock.getElapsedTime().toString(),
					   dirTree.getFilesCount() );
			mDirTreeReady = true;
			mLifetime.weakHandle().run( []( App* app ) {
				app->mUniversalLocator->updateFilesTable();
				if ( app->mSplitter->curEditorExistsAndFocused() )
					app->syncProjectTreeWithEditor( app->mSplitter->getCurEditor() );
			} );
			removeFolderWatches();
			if ( mFileWatcher ) {
				{
					Lock l( mWatchesLock );
					mFolderWatches.insert( { dirTree.getPath(), 0 } );
				}
				mFolderWatches[dirTree.getPath()] =
					mFileWatcher->addWatch( dirTree.getPath(), mFileSystemListener, true,
											{ { efsw::Options::ReportCrossDirectoryMoves, 1 } } );
			}
			mFileSystemListener->setDirTree( mDirTree );
		},
		supportedExts );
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

std::string App::getNewFilePath( const FileInfo& file, UIMessageBox* msgBox, bool keepDir ) {
	auto fileName( msgBox->getTextInput()->getText().toUtf8() );
	auto folderPath( file.getDirectoryPath() );
	if ( file.isDirectory() && !keepDir ) {
		FileSystem::dirRemoveSlashAtEnd( folderPath );
		folderPath = FileSystem::fileRemoveFileName( folderPath );
	}
	FileSystem::dirAddSlashAtEnd( folderPath );
	return folderPath + fileName;
}

const std::stack<std::string>& App::getRecentClosedFiles() const {
	return mRecentClosedFiles;
}

UIMessageBox* App::newInputMsgBox( const String& title, const String& msg ) {
	UIMessageBox* msgBox = UIMessageBox::New( UIMessageBox::INPUT, msg );
	msgBox->setTitle( title );
	msgBox->setCloseShortcut( { KEY_ESCAPE, 0 } );
	msgBox->showWhenReady();
	return msgBox;
}

static void fsRenameFile( const std::string& fpath, const std::string& newFilePath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	fs::rename( String( fpath ).toWideString(), String( newFilePath ).toWideString() );
#else
	fs::rename( fpath, newFilePath );
#endif
}

void App::renameFile( const FileInfo& file ) {
	if ( !file.exists() )
		return;
	UIMessageBox* msgBox =
		newInputMsgBox( i18n( "rename_file", "Rename file" ) + " \"" + file.getFileName() + "\"",
						i18n( "enter_new_file_name", "Enter new file name:" ) );
	msgBox->getTextInput()->setText( file.getFileName() );
	msgBox->on( Event::OnConfirm, [this, file, msgBox]( const Event* ) {
		auto newFilePath( getNewFilePath( file, msgBox, false ) );
		if ( !FileSystem::fileExists( newFilePath ) ||
			 file.getFileName() != msgBox->getTextInput()->getText() ) {
			try {
				std::string fpath( file.getFilepath() );
				if ( file.isDirectory() )
					FileSystem::dirRemoveSlashAtEnd( fpath );
				fsRenameFile( fpath, newFilePath );
			} catch ( const fs::filesystem_error& ) {
				errorMsgBox( i18n( "error_renaming_file", "Error renaming file." ) );
			}
			msgBox->closeWindow();
		} else {
			fileAlreadyExistsMsgBox();
		}
	} );
}

void App::openAllFilesInFolder( const FileInfo& folder ) {
	auto files =
		FileSystem::filesInfoGetInPath( folder.getDirectoryPath(), true, false, true,
										getFileSystemModel()->getDisplayConfig().ignoreHidden );

	std::vector<std::string> supportedExts(
		SyntaxDefinitionManager::instance()->getExtensionsPatternsSupported() );
	std::vector<LuaPatternStorage> acceptedPatterns;
	acceptedPatterns.reserve( supportedExts.size() );
	for ( const auto& strPattern : supportedExts )
		acceptedPatterns.emplace_back( std::string{ strPattern } );

	for ( const auto& file : files ) {
		if ( file.isRegularFile() ) {
			bool foundPattern = acceptedPatterns.empty();
			for ( auto& pattern : acceptedPatterns ) {
				if ( pattern.matches( file.getFilepath() ) ) {
					foundPattern = true;
					break;
				}
			}
			if ( foundPattern )
				loadFileFromPath( file.getFilepath() );
		}
	}
}

void App::toggleHiddenFiles() {
	mShowHiddenFiles = !mShowHiddenFiles;
	mFileSystemModel = FileSystemModel::New( mFileSystemModel->getRootPath(),
											 FileSystemModel::Mode::FilesAndDirectories,
											 { true,
											   true,
											   !mShowHiddenFiles,
											   {},
											   [this]( const std::string& filePath ) -> bool {
												   return isFileVisibleInTreeView( filePath );
											   } },
											 &mUISceneNode->getTranslator(), mThreadPool );
	if ( mProjectTreeView )
		mProjectTreeView->setModel( mFileSystemModel );
	if ( mFileSystemListener )
		mFileSystemListener->setFileSystemModel( mFileSystemModel );
}

void App::newFile( const FileInfo& file ) {
	UIMessageBox* msgBox = newInputMsgBox( i18n( "create_new_file", "Create new file" ),
										   i18n( "enter_new_file_name", "Enter new file name:" ) );
	msgBox->on( Event::OnConfirm, [this, file, msgBox]( const Event* ) {
		auto newFilePath( getNewFilePath( file, msgBox ) );
		if ( !FileSystem::fileExists( newFilePath ) ) {
			// Needs to create sub folders?
			if ( msgBox->getTextInput()->getText().find_first_of( "/\\" ) != String::InvalidPos ) {
				auto folderPath( FileSystem::removeLastFolderFromPath( newFilePath ) );
				if ( !FileSystem::makeDir( folderPath, true ) ) {
					errorMsgBox( i18n( "couldnt_create_folder_of_file",
									   "Couldn't create folder of file." ) );
					msgBox->closeWindow();
					return;
				}
			}

			if ( !FileSystem::fileWrite( newFilePath, nullptr, 0 ) ) {
				errorMsgBox( i18n( "couldnt_create_file", "Couldn't create file." ) );
			} else if ( mProjectTreeView ) {
				// We wait 100 ms to get the notification from the file system
				mLifetime.weakHandle().run(
					[newFilePath]( App* app ) {
						if ( !app->mFileSystemModel || !app->mProjectTreeView )
							return;
						app->loadFileFromPathOrFocus( newFilePath );
					},
					Milliseconds( 100 ) );
			}

			msgBox->closeWindow();
		} else {
			fileAlreadyExistsMsgBox();
		}
	} );
}

void App::newFolderInProject() {
	if ( !projectIsOpen() )
		return;
	const FileInfo project( mCurrentProject );
	if ( project.isDirectory() )
		newFolder( project );
}

void App::newFolderInCurrentDirectory() {
	if ( mProjectTreeView &&
		 ( mProjectTreeView->hasFocusWithin() || mUniversalLocator->usesProjectTreeContext() ) ) {
		if ( mProjectTreeView->getSelection().isEmpty() ) {
			newFolderInProject();
		} else if ( mProjectTreeView->getSelection().size() == 1 ) {
			const auto path = mProjectTreeView->getSelectionPathAtIndex( 0 );
			if ( !path.empty() )
				newFolder( FileInfo( path ) );
		}
		return;
	}

	if ( !mSplitter->curEditorExistsAndFocused() )
		return;
	auto* editor = mSplitter->getCurEditor();
	if ( !editor->hasDocument() || !editor->getDocument().hasFilepath() )
		return;
	const auto& file = editor->getDocument().getFileInfo();
	if ( FileSystem::isDirectory( file.getDirectoryPath() ) )
		newFolder( file );
}

void App::newFolder( const FileInfo& file ) {
	UIMessageBox* msgBox =
		newInputMsgBox( i18n( "create_new_folder", "Create new folder" ),
						i18n( "enter_new_folder_name", "Enter new folder name:" ) );
	msgBox->on( Event::OnConfirm, [this, file, msgBox]( const Event* ) {
		auto newFolderPath( getNewFilePath( file, msgBox ) );
		if ( !FileSystem::fileExists( newFolderPath ) ) {
			if ( !FileSystem::makeDir( newFolderPath ) ) {
				errorMsgBox( i18n( "couldnt_create_directory", "Couldn't create directory." ) );
			} else if ( mProjectTreeView ) {
				// We wait 100 ms to get the notification from the file system
				mLifetime.weakHandle().run(
					[newFolderPath]( App* app ) {
						if ( !app->mFileSystemModel || !app->mProjectTreeView )
							return;
						std::string nfp( newFolderPath );
						FileSystem::filePathRemoveBasePath( app->mFileSystemModel->getRootPath(),
															nfp );
						app->mProjectTreeView->openRowWithPath( nfp );
					},
					Milliseconds( 100 ) );
			}
			msgBox->closeWindow();
		} else {
			fileAlreadyExistsMsgBox();
		}
	} );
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

void App::initProjectViewEmptyCont() {
	mProjectViewEmptyCont = mUISceneNode->find<UILinearLayout>( "project_view_empty" );
	mProjectViewEmptyCont->find<UIPushButton>( "open_folder" )
		->on( Event::MouseClick, [this]( const Event* event ) {
			if ( event->asMouseEvent()->getFlags() & EE_BUTTON_LMASK )
				runCommand( "open-folder" );
		} );
	mProjectViewEmptyCont->find<UIPushButton>( "open_recent_folder" )
		->on( Event::MouseClick, [this]( const Event* event ) {
			if ( event->asMouseEvent()->getFlags() & EE_BUTTON_LMASK )
				createAndShowRecentFolderPopUpMenu(
					mProjectViewEmptyCont->find<UIPushButton>( "open_recent_folder" ) );
		} );
}

void App::initProjectTreeViewUI() {
	initProjectViewEmptyCont();
	mProjectTreeView = mUISceneNode->find<UITreeViewFS>( "project_view" );
	mProjectTreeView->setColumnsHidden(
		{ FileSystemModel::Icon, FileSystemModel::Size, FileSystemModel::Group,
		  FileSystemModel::Inode, FileSystemModel::Owner, FileSystemModel::SymlinkTarget,
		  FileSystemModel::Permissions, FileSystemModel::ModificationTime, FileSystemModel::Path },
		true );
	const auto iconSize = mConfig.ui.fontSize.toString();
	mProjectTreeView->setStyleSheetProperty( StyleSheetProperty( "icon-size", iconSize ) );
	mProjectTreeView->setStyleSheetProperty( StyleSheetProperty( "expander-icon-size", iconSize ) );
	mProjectTreeView->setExpandedIcon( "folder-open" );
	mProjectTreeView->setContractedIcon( "folder" );
	mProjectTreeView->setHeadersVisible( false );
	mProjectTreeView->setExpandersAsIcons( true );
	mProjectTreeView->setSingleClickNavigation( mConfig.editor.singleClickNavigation );
	mProjectTreeView->setScrollViewType( ScrollViewType::Overlay );
	mProjectTreeView->on( Event::OnModelEvent, [this]( const Event* event ) {
		const ModelEvent* modelEvent = static_cast<const ModelEvent*>( event );
		ModelEventType type = modelEvent->getModelEventType();
		if ( type == ModelEventType::Open || type == ModelEventType::OpenMenu ) {
			Variant vPath(
				modelEvent->getModel()->data( modelEvent->getModelIndex(), ModelRole::Custom ) );
			if ( vPath.isValid() && vPath.isString() ) {
				std::string path( vPath.toString() );
				if ( type == ModelEventType::Open ) {
					UITab* tab = mSplitter->isDocumentOpen( path );
					if ( !tab ) {
						FileInfo fileInfo( path );
						if ( fileInfo.exists() && fileInfo.isRegularFile() )
							openFileFromPath( path );
					} else {
						tab->getTabWidget()->setTabSelected( tab );
					}
				} else if ( !mProjectTreeView->getSelection().isEmpty() ) {
					// ModelEventType::OpenMenu
					mSettings->createProjectTreeMenu( mProjectTreeView->getSelectionsFileInfo() );
				}
			}
		}
	} );
	mProjectTreeView->on( Event::MouseClick, [this]( const Event* event ) {
		const MouseEvent* mouseEvent = static_cast<const MouseEvent*>( event );
		if ( mouseEvent->getFlags() & EE_BUTTON_RMASK )
			mSettings->createProjectTreeMenu();
	} );
	mProjectTreeView->on( Event::KeyDown, [this]( const Event* event ) {
		if ( !mFileSystemModel )
			return;
		const KeyEvent* keyEvent = static_cast<const KeyEvent*>( event );
		if ( keyEvent->getKeyCode() == KEY_F2 ||
			 ( ( keyEvent->getKeyCode() == KEY_DELETE ||
				 keyEvent->getKeyCode() == KEY_BACKSPACE ) &&
			   mProjectTreeView->getSelection().size() == 1 ) ) {
			ModelIndex modelIndex = mProjectTreeView->getSelection().first();
			if ( !modelIndex.isValid() )
				return;
			Variant vPath( mProjectTreeView->getModel()->data( modelIndex, ModelRole::Custom ) );
			if ( vPath.isValid() && vPath.isString() ) {
				FileInfo fileInfo( vPath.toString() );
				if ( keyEvent->getKeyCode() == KEY_F2 ) {
					renameFile( fileInfo );
				} else if ( keyEvent->getKeyCode() == KEY_DELETE ||
							keyEvent->getKeyCode() == KEY_BACKSPACE ) {
					mSettings->deleteFileDialog( fileInfo );
				}
			}
		} else if ( ( keyEvent->getKeyCode() == KEY_DELETE ||
					  keyEvent->getKeyCode() == KEY_BACKSPACE ) &&
					!mProjectTreeView->getSelection().isEmpty() ) {
			mProjectTreeView->asType<UITreeViewFS>()->deleteSelectedFiles();
		}
	} );
	mProjectTreeView->setDisableCellClipping( true );
	mProjectTreeView->setAutoExpandOnSingleColumn( true );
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

void App::initProjectTreeView( std::vector<std::string>&& paths, bool openClean, bool readOnly ) {
	initProjectTreeViewUI();

	const auto getInitialPosition = []( std::string& path ) -> TextPosition {
		bool hasPosition = pathHasPosition( path );
		TextPosition initialPosition;
		if ( hasPosition ) {
			auto pathAndPosition = getPathAndPosition( path );
			path = pathAndPosition.first;
			initialPosition = pathAndPosition.second;
		}
		return initialPosition;
	};

	for ( auto& path : paths )
		path = FileSystem::expandTilde( path );

	if ( !paths.empty() ) {
		bool openedFolder = false;
		bool inNewTab = paths.size() != 1;

		for ( auto& path : paths ) {
			if ( FileSystem::isDirectory( path ) ) {
				loadFolder( path, openedFolder );
				openedFolder = true;
			} else if ( String::startsWith( path, "https://" ) ||
						String::startsWith( path, "http://" ) ) {
				if ( !openedFolder )
					loadFolder( "." );
				loadFileFromPath( path, inNewTab, nullptr,
								  [readOnly]( UICodeEditor* editor, const std::string& ) {
									  if ( readOnly )
										  editor->setLocked( true );
								  } );
			} else {
				std::string rpath( FileSystem::getRealPath( path ) );
				std::string folderPath( FileSystem::fileRemoveFileName( rpath ) );

				if ( !inNewTab && FileSystem::isDirectory( folderPath ) ) {
					loadFileSystemMatcher( folderPath );

					mFileSystemModel = FileSystemModel::New(
						folderPath, FileSystemModel::Mode::FilesAndDirectories,
						{ true,
						  true,
						  true,
						  {},
						  [this]( const std::string& filePath ) -> bool {
							  return isFileVisibleInTreeView( filePath );
						  } },
						&mUISceneNode->getTranslator(), mThreadPool );

					mProjectTreeView->setModel( mFileSystemModel );
					mProjectViewEmptyCont->setVisible( false );

					if ( mFileSystemListener )
						mFileSystemListener->setFileSystemModel( mFileSystemModel );

					auto initialPosition = getInitialPosition( path );
					auto forcePosition = getForcePositionFn( initialPosition );
					auto onLoaded = [this, forcePosition, readOnly]( UICodeEditor* codeEditor,
																	 const std::string& path ) {
						if ( readOnly )
							codeEditor->setLocked( true );
						if ( forcePosition )
							forcePosition( codeEditor, path );
						syncProjectTreeWithEditor( mSplitter->getCurEditor() );
					};

					if ( FileSystem::fileExists( rpath ) ||
						 FileSystem::fileCanWrite( folderPath ) ) {
						loadFileFromPath( rpath, false, nullptr, onLoaded,
										  readOnly || initialPosition.isValid()
											  ? FileOpenMode::SvgAsText
											  : FileOpenMode::Default );
					}

					discardEmptyTab();

					mSettings->updateProjectSettingsMenu();
				} else {
					auto initialPosition = getInitialPosition( path );
					auto forcePosition = getForcePositionFn( initialPosition );
					auto onLoaded = [this, forcePosition, readOnly]( UICodeEditor* codeEditor,
																	 const std::string& path ) {
						if ( readOnly )
							codeEditor->setLocked( true );
						if ( forcePosition )
							forcePosition( codeEditor, path );
						syncProjectTreeWithEditor( mSplitter->getCurEditor() );
					};

					if ( FileSystem::fileExists( rpath ) ||
						 FileSystem::fileCanWrite( folderPath ) ) {
						loadFileFromPath( rpath, inNewTab, nullptr, onLoaded,
										  readOnly || initialPosition.isValid()
											  ? FileOpenMode::SvgAsText
											  : FileOpenMode::Default );
					}
				}
			}
		}
	} else if ( mConfig.workspace.restoreLastSession && !mRecentFolders.empty() && !openClean ) {
		loadFolder( mRecentFolders[0] );
	} else {
		if ( mConfig.workspace.sessionSnapshot && !openClean )
			loadFolder( getPlaygroundPath() );

		updateOpenRecentFolderBtn();

		if ( getConfig().ui.welcomeScreen && mSplitter->allEditorsEmpty() ) {
			createWelcomeTab();
			mStatusBar->setVisible( false );
		}
	}
}

void App::initImageView() {
	const auto hideImagePreview = [this] {
		mImageLayout->findByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER )->reset();
		mImageLayout->setEnabled( false )->setVisible( false );
		if ( mSplitter->getCurWidget() )
			mSplitter->getCurWidget()->setFocus();
	};
	mImageLayout->find( "image_close" )->on( Event::MouseClick, [hideImagePreview]( auto ) {
		hideImagePreview();
	} );
	mImageLayout->on( Event::KeyDown, [hideImagePreview]( const Event* event ) {
		if ( event->asKeyEvent()->getKeyCode() == KEY_ESCAPE )
			hideImagePreview();
	} );
}

bool App::isFileVisibleInTreeView( const std::string& filePath ) {
	if ( !appInstance || mDestroyingApp || !mFileSystemMatcher ||
		 !mFileSystemMatcher->matcherReady() )
		return true;
	auto fpath( filePath );
	FileSystem::filePathRemoveBasePath( mCurrentProject, fpath );
	FileSystem::dirRemoveSlashAtEnd( fpath );
	return !mFileSystemMatcher->match( fpath );
}

void App::treeViewConfigureIgnoreFiles() {
	if ( !mFileSystemModel || mFileSystemModel->getRootPath().empty() ) {
		errorMsgBox( i18n( "open_first_a_folder", "You must first open a folder." ) );
		return;
	}

	std::string ignoreFilePath;

	if ( mFileSystemMatcher && !mFileSystemMatcher->getIgnoreFilePath().empty() ) {
		ignoreFilePath = mFileSystemMatcher->getIgnoreFilePath();
	} else {
		ignoreFilePath = mFileSystemModel->getRootPath();
		FileSystem::dirAddSlashAtEnd( ignoreFilePath );
		ignoreFilePath += ".ecode/.fstreeviewignore";
	}

	if ( !FileSystem::fileExists( ignoreFilePath ) ) {
		bool dirExists = true;
		std::string dirPath( FileSystem::fileRemoveFileName( ignoreFilePath ) );
		if ( !FileSystem::fileExists( dirPath ) )
			dirExists = FileSystem::makeDir( dirPath );

		if ( !dirExists ) {
			errorMsgBox( i18n( "couldnt_create_ecode_dir",
							   "Couldn't create .ecode directory in current folder." ) );
			return;
		}

		if ( !FileSystem::fileWrite( ignoreFilePath, "\n" ) ) {
			errorMsgBox( i18n( "couldnt_write_file", "Couldn't write file on disk." ) );
			return;
		}

		loadFileSystemMatcher( mFileSystemModel->getRootPath() );
	}

	loadFileFromPath( ignoreFilePath );
}

void App::loadFileSystemMatcher( const std::string& folderPath ) {
	if ( folderPath.empty() )
		return;
	mFileSystemMatcher =
		std::make_shared<GitIgnoreMatcher>( folderPath, ".ecode/.fstreeviewignore" );
}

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

void App::loadFolder( std::string path, bool forceNewWindow ) {
	if ( !FileSystem::fileExists( path ) || !FileSystem::isDirectory( path ) ) {
		auto msgBox = UIMessageBox::New(
			UIMessageBox::OK, i18n( "directory_does_not_exist",
									"The directory does not exists and cannot be opened" ) );
		msgBox->setTitle( i18n( "invalid_directory", "Invalid Directory" ) );
		msgBox->center();
		msgBox->showWhenReady();
		updateRecentFolders();
		return;
	}

	restoreMaximizedTabWidget();

	Clock dirTreeClock;

	if ( FileSystem::fileExtension( path ) == "lnk" ) {
		auto target = Sys::getShortcutTarget( path );
		if ( !target.empty() ) {
			if ( FileSystem::fileExists( target ) )
				path = target;
			else
				return;
		} else if ( !FileSystem::fileExists( path ) )
			return;
	}

	if ( ( mConfig.ui.openProjectInNewWindow || forceNewWindow ) &&
		 ( !mCurrentProject.empty() && mCurrentProject != getPlaygroundPath() ) ) {
		openInNewWindow( "\"" + path + "\"" );
		return;
	}

	bool projectWasLoaded = !mCurrentProject.empty();
	if ( projectWasLoaded ) {
		saveSidePanelTabsOrder();

		closeEditors();
	} else {
		mSplitter->removeTabWithOwnedWidgetId( "welcome_ecode" );
		showStatusBar( mConfig.ui.showStatusBar );
	}
	mClosedDocumentState.clear();

	if ( !mProjectTreeView ) {
		showSidePanel( mConfig.ui.showSidePanel );
		showStatusBar( mConfig.ui.showStatusBar );
		initProjectTreeViewUI();
	}

	mProjectViewEmptyCont->setVisible( path == getPlaygroundPath() );
	mProjectTreeView->setVisible( !mProjectViewEmptyCont->isVisible() );

	std::string rpath( FileSystem::getRealPath( path ) );
	FileSystem::dirAddSlashAtEnd( rpath );

	if ( mStatusBuildOutputController )
		mStatusBuildOutputController->clearBuildDiagnostics();
	mCurrentProject = rpath;
	mCurrentProjectName = FileSystem::fileNameFromPath( mCurrentProject );

	loadDirTree( rpath );

	Clock projClock;
	if ( mProjectBuildManager )
		mProjectBuildManager.reset();

	updateLanguageExtensionsPriorities();
	SyntaxDefinitionManager::instance()->resetFileAssociations();

	mProjectBuildManager =
		std::make_unique<ProjectBuildManager>( rpath, mThreadPool, mSidePanel, this );
	mConfig.loadProject( rpath, mSplitter, mConfigPath, mProjectDocConfig, this,
						 mConfig.workspace.sessionSnapshot, mShowHiddenFiles,
						 mPluginManager.get() );
	Log::info( "Load project took: %.2f ms", projClock.getElapsedTime().asMilliseconds() );

	loadFileSystemMatcher( rpath );

	mFileSystemModel = FileSystemModel::New( rpath, FileSystemModel::Mode::FilesAndDirectories,
											 { true,
											   true,
											   !mShowHiddenFiles,
											   {},
											   [this]( const std::string& filePath ) -> bool {
												   return isFileVisibleInTreeView( filePath );
											   } },
											 &mUISceneNode->getTranslator(), mThreadPool );

	if ( mProjectTreeView )
		mProjectTreeView->setModel( mFileSystemModel );

	if ( mFileSystemListener )
		mFileSystemListener->setFileSystemModel( mFileSystemModel );

	if ( rpath != getPlaygroundPath() ) {
		insertRecentFolder( rpath );
		cleanUpRecentFolders();
		updateRecentFolders();
	}
	mSettings->updateProjectSettingsMenu();

	if ( mSplitter->getCurWidget() )
		mSplitter->getCurWidget()->setFocus();

	if ( mSplitter->getCurEditor() )
		setAppTitle( titleFromEditor( mSplitter->getCurEditor() ) );

	mPluginManager->setWorkspaceFolder( rpath );

	saveProject( true, false );

	if ( projectWasLoaded || !mConfig.windowState.sidePanelTabsOrder.empty() )
		mSidePanel->runOnMainThread( [this] { sortSidePanel(); } );
}

void App::sortSidePanel() {
	Uint32 index = 0;
	for ( const auto& id : mConfig.windowState.sidePanelTabsOrder ) {
		auto* tab = mSidePanel->getTabById( id );
		if ( tab && mSidePanel->getTabIndex( tab ) >= index )
			mSidePanel->moveTab( tab, index++ );
	}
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

	bool hasPosition = pathHasPosition( file );
	TextPosition position;
	if ( hasPosition ) {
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

void App::tintTitleBar() {
	mUISceneNode->updateWindowTitleBarColor();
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

		Log::info( "Window creation took: %s", globalClock.getElapsedTime().toString() );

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
		if ( !loadKeybindings() )
			loadKeybindings( true );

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

		Log::info( "Base UI took: %.2f ms", globalClock.getElapsedTime().asMilliseconds() );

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
		if ( !mKeybindingsError.empty() )
			mNotificationCenter->addNotification( String( mKeybindingsError ) );

		mDocSearchController = std::make_unique<DocSearchController>( mSplitter, this );
		mDocSearchController->initSearchBar( mUISceneNode->find<UISearchBar>( "search_bar" ),
											 mConfig.searchBarConfig, mDocumentSearchKeybindings );

		mGlobalSearchController =
			std::make_unique<GlobalSearchController>( mSplitter, mUISceneNode, this );
		mGlobalSearchController->initGlobalSearchBar(
			mUISceneNode->find<UIGlobalSearchBar>( "global_search_bar" ),
			mConfig.globalSearchBarConfig, mGlobalSearchKeybindings );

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
		mMainLayout->getKeyBindings().addKeybinds( getRealDefaultKeybindings() );

		Log::instance()->setKeepLog( false );
		Log::info( "Complete UI took: %.2f ms", globalClock.getElapsedTime().asMilliseconds() );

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

		Log::info( "Init ProjectTreeView took: %.2f ms",
				   globalClock.getElapsedTime().asMilliseconds() );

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

static void exportLanguages( const std::string& path, const std::string& langs,
							 const std::string& langsPath ) {
	Language::LanguagesSyntaxHighlighting::load();
	SyntaxDefinitionManager* sdm = SyntaxDefinitionManager::instance();
	SyntaxDefinitionManager::instance()->loadFromFolder( langsPath );
	std::vector<SyntaxDefinition> defs;

	sdm->forEachPreDefinition( []( auto preDef ) { preDef.load(); } );

	if ( !langs.empty() ) {
		if ( langs == "all" ) {
			sdm->forEachDefinition( [&defs]( auto def ) { defs.push_back( *def.get() ); } );
		} else {
			auto langss = String::split( langs, ',' );
			for ( const auto& l : langss ) {
				const auto& sd = sdm->getByLSPName( l );

				if ( !sd.getPatterns().empty() ) {
					defs.push_back( sd );
					continue;
				}

				const auto& sd2 = sdm->getByLanguageNameInsensitive( l );

				if ( !sd2.getPatterns().empty() )
					defs.push_back( sd2 );
			}
		}
	}

	if ( sdm->save( path, defs ) ) {
		std::cout << "Language definitions exported!\n";
	} else {
		std::cout << "Could not write the file\n";
	}
}

static bool resolveFileArgument( std::string& path ) {
	const std::string_view argument( path );
	if ( !String::istartsWith( argument, "file:/"sv ) )
		return true;

	// URI decoding stops at a malformed escape. Reject it before it can shorten the path.
	for ( auto pos = path.find( '%' ); pos != std::string::npos; pos = path.find( '%', pos + 3 ) ) {
		if ( path.size() - pos < 3 ||
			 !std::isxdigit( static_cast<unsigned char>( path[pos + 1] ) ) ||
			 !std::isxdigit( static_cast<unsigned char>( path[pos + 2] ) ) )
			return false;
	}

	const URI uri( path );
	const auto& uriPath = uri.getPath();
	if ( uriPath.empty() || uriPath.front() != '/' || uriPath.find( '\0' ) != std::string::npos ||
		 !uri.getUserInfo().empty() || uri.getSpecifiedPort() != 0 )
		return false;

#if EE_PLATFORM != EE_PLATFORM_WIN
	if ( argument.substr( 6 ).starts_with( '/' ) ) {
		auto authority = argument.substr( 7 );
		authority = authority.substr( 0, authority.find( '/' ) );
		if ( !authority.empty() && !String::iequals( authority, "localhost"sv ) )
			return false;
	}
#endif
	path = uri.getFSPath();
	return true;
}

} // namespace ecode

using namespace ecode;

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	if ( const auto result = eterm::Terminal::ProgramResume::dispatch( argc, argv ) )
		return *result;
	constexpr const char* ConfigEnvironment = "ECODE_CONFIG_PATH";
	args::ArgumentParser parser( "ecode", AppProfileOptions::help( ConfigEnvironment ) );
	args::HelpFlag help( parser, "help", "Display this help menu", { 'h', '?', "help" } );
	args::PositionalList<std::string> fileOrFolderPos(
		parser, "file_or_folder", "File or folder paths or file:// URIs to open" );
	args::ValueFlag<std::string> file( parser, "file",
									   "The file path or file:// URI to open. Append :LINE or "
									   ":LINE:COLUMN to position the cursor.",
									   { 'f', "file" } );
	args::ValueFlag<std::string> folder( parser, "folder", "The folder path or file:// URI to open",
										 { "folder" } );
	args::ValueFlag<Float> pixelDensityConf( parser, "pixel-density",
											 "Set default application pixel density",
											 { 'd', "pixel-density" } );
	args::ValueFlag<std::string> prefersColorScheme(
		parser, "prefers-color-scheme",
		"Set the preferred color scheme (\"light\", \"dark\" or \"system\")",
		{ 'c', "prefers-color-scheme" } );
	args::ValueFlag<std::string> css(
		parser, "css",
		"Sets the path for a custom stylesheet to load at the start of the application",
		{ "css" } );
	args::Flag terminal( parser, "terminal", "Open a new terminal / Open ecode in terminal mode",
						 { 't', "terminal" } );
	args::Flag readOnly( parser, "read-only", "Open input files in read-only mode",
						 { 'r', "read-only" } );
	args::MapFlag<std::string, LogLevel> logLevel(
		parser, "log-level", "The level of details that the application will emit logs.",
		{ 'l', "log-level" }, Log::getMapFlag(), Log::getDefaultLogLevel() );
	args::Flag fb( parser, "framebuffer", "Use frame buffer (more memory usage, less CPU usage)",
				   { "fb", "framebuffer" } );
	args::Flag benchmarkMode( parser, "benchmark-mode",
							  "Render as much as possible to measure the rendering performance.",
							  { "benchmark-mode" } );
	args::Flag verbose( parser, "verbose", "Redirects all logs to stdout.", { 'v', "verbose" } );
	args::Flag version( parser, "version", "Prints version information", { 'V', "version" } );
	AppProfileOptions appProfile( parser, ConfigEnvironment, "config" );
	args::Flag incognito(
		parser, "incognito",
		"It will stop keeping track of the opened files or folders during the session",
		{ 'i', "incognito" } );
	args::ValueFlag<size_t> jobs(
		parser, "jobs",
		"Sets the number of background jobs that the application will spawn "
		"at the start of the application",
		{ 'j', "jobs" }, 0 );
	args::Flag health( parser, "health", "Checks for potential errors in editor setup.",
					   { "health" }, "" );
	args::ValueFlag<std::string> healthLang(
		parser, "health-lang",
		"Checks for potential errors in editor setup for a specific language.", { "health-lang" },
		"" );
	args::MapFlag<std::string, FeaturesHealth::OutputFormat> healthFormat(
		parser, "health-format",
		"Sets the health format report (accepted values: terminal, markdown, ascii, asciidoc)",
		{ "health-format" }, FeaturesHealth::getMapFlag(),
		FeaturesHealth::getDefaultOutputFormat() );
	args::ValueFlag<std::string> exportLangPath(
		parser, "export-lang-path",
		"Export language definitions to the file path. If no \"export-lang\" is defined it will "
		"export all languages available.",
		{ "export-lang-path" }, "" );
	args::ValueFlag<std::string> exportLang(
		parser, "export-lang",
		"Comma separated language names to export its language definitions. \"export-lang-path\" "
		"must be defined. Retrieved with \"--health\" command.",
		{ "export-lang" }, "" );
	args::ValueFlag<std::string> convertLangPath(
		parser, "convert-lang-path",
		"Convert any JSON language definition to CPP syntax definition (development helper)",
		{ "convert-lang-path" }, "" );
	args::ValueFlag<std::string> convertLangOutput(
		parser, "convert-lang-output",
		"Sets the directory output path. If not set it will be printed to stdout",
		{ "convert-lang-output" }, "" );
	args::Flag disableFileLogs( parser, "disable-file-logs", "Disables writing logs to a log file",
								{ "disable-file-logs" } );
	args::Flag openClean( parser, "open-clean",
						  "Open a new instance of ecode without recovering the last session",
						  { "open-clean", 'x' } );
	args::Flag zenMode( parser, "zen-mode", "Start with Zen Mode enabled", { 'z', "zen-mode" } );
	args::ValueFlag<std::string> language(
		parser, "language",
		"Try to set the default language the editor will be loaded. The language must be supported "
		"in order to this option do something.",
		{ "language" }, "" );
	args::Flag disablePlugins( parser, "disable-plugins",
							   "Disable all plugins. This option is not persisted and is effective "
							   "only when the command opens a new window.",
							   { "disable-plugins" } );
	args::Flag redirectToFirstInstance(
		parser, "first-instance",
		"When multiple ecode instances are running, the `--first-instance` flag opens a file in "
		"the earliest launched instance instead of the most recently launched one.",
		{ "first-instance" } );

	args::Flag diff( parser, "diff <OLD_PATH> <NEW_PATH>", "Pairs of file paths to diff.",
					 { "diff" } );

#ifdef EE_TEXT_SHAPER_ENABLED
	args::Flag textShaper( parser, "text-shaper",
						   "WARNING: Do not use this option. It will be completely "
						   "removed soon. It does nothing since text-shaper is enabled by default.",
						   { "text-shaper" } );
	args::Flag noTextShaper( parser, "no-text-shaper", "Disables text-shaping capabilities",
							 { "no-text-shaper" } );
#endif

	std::vector<std::string> args;
	try {
		args = Sys::parseArguments( argc, argv );
		parser.ParseCLI( args );
	} catch ( const args::Help& ) {
		Sys::windowAttachConsole();
		std::cout << parser;
		return EXIT_SUCCESS;
	} catch ( const args::ParseError& e ) {
		Sys::windowAttachConsole();
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	} catch ( args::ValidationError& e ) {
		Sys::windowAttachConsole();
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	}

	SystemFontResolver::setEnabled( true );

	if ( convertLangPath && !convertLangPath.Get().empty() ) {
		Sys::windowAttachConsole();
		IOStreamFile sfile( convertLangPath.Get() );
		if ( !sfile.isOpen() )
			return EXIT_FAILURE;
		std::vector<std::string> addedLangs;
		if ( SyntaxDefinitionManager::instance()->loadFromStream( sfile, &addedLangs ) ) {
			for ( const auto& lang : addedLangs ) {
				const auto& def = SyntaxDefinitionManager::instance()->getByLanguageName( lang );
				auto code = SyntaxDefinitionManager::toCPP( def );
				if ( convertLangOutput && !convertLangOutput.Get().empty() &&
					 FileSystem::isDirectory( convertLangOutput.Get() ) ) {
					std::string output( convertLangOutput.Get() );
					FileSystem::dirAddSlashAtEnd( output );
					std::string fileName( def.getLanguageNameForFileSystem() );
					FileSystem::fileWrite( output + fileName + ".hpp", code.first );
					FileSystem::fileWrite( output + fileName + ".cpp", code.second );
				} else {
					std::cout << code.first << code.second << "\n";
				}
			}
		}
		return EXIT_SUCCESS;
	}

	if ( version.Get() ) {
		Sys::windowAttachConsole();
		std::cout << ecode::Version::getVersionFullName() << '\n';
		return EXIT_SUCCESS;
	}

#ifdef EE_TEXT_SHAPER_ENABLED
	if ( noTextShaper.Get() )
		Text::TextShaperEnabled = false;
#endif

	if ( verbose.Get() )
		Sys::windowAttachConsole();

	App::InitParameters params;
	params.logLevel = logLevel.Get();
	params.files = folder ? std::vector<std::string>{ folder.Get() } : fileOrFolderPos.Get();
	params.pidelDensity = pixelDensityConf ? pixelDensityConf.Get() : 0.f;
	params.colorScheme = prefersColorScheme ? prefersColorScheme.Get() : "";
	params.terminal = terminal.Get();
	params.frameBuffer = fb.Get();
	params.benchmarkMode = benchmarkMode.Get();
	params.css = css.Get();
	params.fileToOpen = file.Get();
	params.stdOutLogs = verbose.Get();
	params.disableFileLogs = disableFileLogs.Get();
	params.zenMode = zenMode.Get();
	params.openClean = openClean.Get() || params.zenMode;
	params.language = language.Get();
	params.incognito = incognito.Get();
	params.prematureExit = health || ( healthLang && !healthLang.Get().empty() ) ||
						   ( exportLangPath && !exportLangPath.Get().empty() );
	params.profile = appProfile.customPath();
	params.disablePlugins = disablePlugins.Get();
	params.redirectToFirstInstance = redirectToFirstInstance.Get() || params.zenMode;
	params.diff = diff.Get();
	params.readOnly = readOnly.Get();

	const auto resolveArgument = []( std::string& path ) {
		if ( resolveFileArgument( path ) )
			return true;
		Sys::windowAttachConsole();
		std::cerr << "error: invalid or unsupported file URI: " << path << '\n';
		return false;
	};
	for ( auto& path : params.files ) {
		if ( !resolveArgument( path ) )
			return EXIT_FAILURE;
	}
	if ( !resolveArgument( params.fileToOpen ) )
		return EXIT_FAILURE;

	if ( params.diff ) {
		if ( params.files.size() != 2 ) {
			Sys::windowAttachConsole();
			std::cout << "error: 2 values required for '--diff <OLD_PATH> <NEW_PATH>' but "
					  << params.files.size() << " was provided" << std::endl;
			return EXIT_FAILURE;
		}

		for ( size_t i = 0; i < params.files.size(); i++ ) {
			if ( !FileSystem::fileExists( params.files[i] ) ||
				 FileSystem::isDirectory( params.files[i] ) ) {
				Sys::windowAttachConsole();
				std::cout << "error: invalid parameter " << ( i + 1 )
						  << " for '--diff <OLD_PATH> <NEW_PATH>' " << std::endl;
				return EXIT_FAILURE;
			}
		}
	}

	LogFileFamily logFileFamily;
	appInstance = eeNew( App, ( jobs, args ) );
	appInstance->init( params, logFileFamily );

	if ( exportLangPath && !exportLangPath.Get().empty() ) {
		Sys::windowAttachConsole();
		exportLanguages( exportLangPath.Get(), exportLang.Get(), appInstance->getLanguagesPath() );
	} else if ( health || ( healthLang && !healthLang.Get().empty() ) ) {
		Sys::windowAttachConsole();
		Language::LanguagesSyntaxHighlighting::load();
		SyntaxDefinitionManager::instance()->loadFromFolder( appInstance->getLanguagesPath() );
		FeaturesHealth::doHealth( appInstance->getPluginManager(), healthLang.Get(),
								  healthFormat.Get() );
	}

	// Join app workers, including font warm-up, before engine and static teardown.
	eeSAFE_DELETE( appInstance );
	Engine::destroySingleton();
	MemoryManager::showResults();

	return EXIT_SUCCESS;
}
