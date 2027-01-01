#include "uieditor.hpp"
#include "filewatcher.hpp"
#include <args/args.hxx>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uimenucheckbox.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uimenusubmenu.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/runtime.hpp>
#include <iostream>

namespace uieditor {
/**
This is a real time visual editor for the UI module.
The layout files can be edited with any editor, and the layout changes can be seen live with this
editor. The preview uses an isolated nested UI scene, so project styles and resources cannot affect
the editor shell. Changes in the built-in editor are previewed directly from memory; external edits
are watched on disk. Project files can be created by hand and should look like this one:

<uiproject>
	<basepath>/optional/project/root/path</basepath>
	<font>
		<path>font</path>
	</font>
	<drawable>
		<path>drawable</path>
		<path>background</path>
	</drawable>
	<widget>
		<customWidget name="ScreenGame" replacement="RelativeLayout" />
	</widget>
	<layout width="1920" height="1080">
		<path>layout</path>
	</layout>
	<stylesheet path="style.css" />
</uiproject>

basepath is optional, otherwise it will take the base path from the xml file itself ( if the xml is
in /home/project.xml, basepath it going to be /home )

Layout width and height are the default/target window size for the project.

"path"s could be explicit files or directories.

customWidget are defined in the case you use special widgets in your application, you'll need to
indicate a valid replacement to be able to edit the file.
*/

static std::string absolutePath( std::string path ) {
	if ( FileSystem::isRelativePath( path ) ) {
		std::string base = FileSystem::getCurrentWorkingDirectory();
		FileSystem::dirAddSlashAtEnd( base );
		path = base + path;
	}
	return path;
}

void App::loadConfig() {
	std::string path( Sys::getConfigPath( "eepp-uieditor" ) );
	if ( !FileSystem::fileExists( path ) )
		FileSystem::makeDir( path );
	FileSystem::dirAddSlashAtEnd( path );
	path += "config.ini";
	mIni.loadFromFile( path );
	std::string recent = mIni.getValue( "UIEDITOR", "recentprojects", "" );
	mRecentProjects = String::split( recent, ';' );
	recent = mIni.getValue( "UIEDITOR", "recentfiles", "" );
	mRecentFiles = String::split( recent, ';' );
}

void App::saveConfig() {
	mIni.setValue( "UIEDITOR", "recentprojects", String::join( mRecentProjects, ';' ) );
	mIni.setValue( "UIEDITOR", "recentfiles", String::join( mRecentFiles, ';' ) );
	mIni.writeFile();
}

void App::createWidgetInspector() {
	auto context = mAppUISceneNode->makeCurrent();
	UIWidgetInspector::create( mPreview->getPreviewScene(), mMenuIconSize );
}

void App::loadBaseStyleSheet() {
	if ( !mPreview->getController().getUseBaseTheme() )
		return;
	for ( const auto& uri : mPreview->getController().getThemeSources() )
		openDocument( uri.getFSPath() );
}

void App::toggleAppTheme() {
	mPreview->getController().setUseBaseTheme( !mPreview->getController().getUseBaseTheme() );
	if ( mPreview->getController().getUseBaseTheme() )
		loadBaseStyleSheet();
}

void App::loadStyleSheet( std::string path ) {
	path = absolutePath( std::move( path ) );
	if ( !FileSystem::fileExists( path ) )
		return;
	mPreview->getController().setStyleSheetSources( { URI::fromFSPath( path ) } );
	loadBaseStyleSheet();
	openDocument( path );
}

std::pair<UITab*, UICodeEditor*> App::openDocument( const std::string& path ) {
	auto context = mAppUISceneNode->makeCurrent();
	return mSplitter->isDocumentOpen( path )
			   ? std::pair<UITab*, UICodeEditor*>{ nullptr, mSplitter->findEditorFromPath( path ) }
			   : mSplitter->loadFileFromPathInNewTab( path );
}

std::pair<UITab*, UICodeEditor*> App::loadLayout( std::string path ) {
	path = absolutePath( std::move( path ) );
	if ( !FileSystem::fileExists( path ) )
		return { nullptr, nullptr };
	auto result = openDocument( path );
	if ( result.second )
		mPreview->getController().openDocument( result.second->getDocumentRef() );
	return result;
}

void App::showEditor( bool show ) {
	if ( show == mSidePanel->isVisible() )
		return;

	if ( show ) {
		mSidePanel->setVisible( true );
		mSidePanel->setParent( mProjectSplitter );
		mProjectSplitter->swap();
	} else {
		mSidePanel->setVisible( false );
		mSidePanel->setParent( mAppUISceneNode->getRoot() );
	}
}

void App::toggleEditor() {
	showEditor( !mSidePanel->isVisible() );
}

void App::updateRecentMenu( bool projects ) {
	auto context = mAppUISceneNode->makeCurrent();
	if ( !mUIMenuBar )
		return;
	auto* fileMenu = mUIMenuBar->getPopUpMenu( "File" );
	auto* item =
		fileMenu ? fileMenu->getItem( projects ? "Recent projects" : "Recent files" ) : nullptr;
	if ( !item )
		return;
	auto* menu = item->asType<UIMenuSubMenu>()->getSubMenu();
	menu->removeAll();
	for ( const auto& path : projects ? mRecentProjects : mRecentFiles )
		menu->add( path );
	auto& listener = projects ? mRecentProjectEventClickId : mRecentFilesEventClickId;
	if ( listener != 0xFFFFFFFF )
		menu->removeEventListener( listener );
	listener = menu->on( Event::OnItemClicked, [this, projects]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
			return;
		std::string path = event->getNode()->asType<UIMenuItem>()->getText().toUtf8();
		if ( !FileSystem::fileExists( path ) || FileSystem::isDirectory( path ) )
			return;
		if ( projects )
			loadProject( std::move( path ) );
		else
			loadLayoutFile( std::move( path ) );
	} );
}

void App::resizeCb() {
	if ( auto* viewMenu = mUIMenuBar ? mUIMenuBar->getPopUpMenu( "View" ) : nullptr ) {
		if ( auto* item = viewMenu->getItemId( "project-viewport" ) )
			item->asType<UIMenuCheckBox>()->setActive(
				mPreview->getController().getUseProjectViewport() );
	}
}

void App::resizeWindowToLayout() {
	const Sizef projectSize = mPreview->getController().getViewportSize();
	if ( projectSize.x <= 0 || projectSize.y <= 0 )
		return;
	Sizef windowSize( mWindow->getSize().x, mWindow->getSize().y );
	Sizef chrome = windowSize - mPreview->getPixelsSize();
	Sizef desired = projectSize + chrome;
	Rect border = mWindow->getBorderSize();
	Sizei usable = Engine::instance()
					   ->getDisplayManager()
					   ->getDisplayIndex( mWindow->getCurrentDisplayIndex() )
					   ->getUsableBounds()
					   .getSize();
	mWindow->setSize(
		static_cast<Uint32>( eemin( desired.x, Float( usable.x - border.Left - border.Right ) ) ),
		static_cast<Uint32>( eemin( desired.y, Float( usable.y - border.Top - border.Bottom ) ) ) );
	mWindow->centerToDisplay();
}

void App::onLayoutSelected( const Event* event ) {
	if ( !event->getNode()->isType( UI_TYPE_MENUCHECKBOX ) )
		return;
	const URI uri( event->getNode()->asType<UIMenuItem>()->getId() );
	if ( mPreview->getController().selectLayout( uri ) )
		openDocument( uri.getFSPath() );
}

void App::refreshLayoutList() {
	if ( !mUIMenuBar || !mPreview )
		return;
	auto context = mAppUISceneNode->makeCurrent();
	const auto& layouts = mPreview->getController().getLayouts();
	auto* menu = mUIMenuBar->getPopUpMenu( "Layouts" );
	if ( layouts.empty() ) {
		if ( menu )
			mUIMenuBar->removeMenuButton( "Layouts" );
		return;
	}
	if ( !menu ) {
		menu = UIPopUpMenu::New();
		mUIMenuBar->addMenuButton( "Layouts", menu );
		menu->on( Event::OnItemClicked,
				  [this]( const Event* event ) { onLayoutSelected( event ); } );
	}
	// Rebuild menu items only when source identities change; selection changes reuse the items.
	bool unchanged = menu->getCount() == layouts.size();
	for ( size_t i = 0; unchanged && i < layouts.size(); ++i ) {
		auto* item = menu->getItem( i )->asType<UIMenuCheckBox>();
		unchanged = item->getId() == layouts[i].toString();
	}
	if ( unchanged ) {
		for ( size_t i = 0; i < layouts.size(); ++i ) {
			menu->getItem( i )->asType<UIMenuCheckBox>()->setActive(
				layouts[i] == mPreview->getController().getLayoutSource() );
		}
		return;
	}
	menu->removeAll();
	for ( const auto& uri : layouts ) {
		auto name =
			FileSystem::fileRemoveExtension( FileSystem::fileNameFromPath( uri.getFSPath() ) );
		menu->addCheckBox( name, uri == mPreview->getController().getLayoutSource() )
			->setId( uri.toString() );
	}
}

void App::loadLayoutFile( std::string layoutPath ) {
	layoutPath = absolutePath( std::move( layoutPath ) );
	if ( FileSystem::fileExists( layoutPath ) ) {
		loadLayout( layoutPath );

		for ( auto pathIt = mRecentFiles.begin(); pathIt != mRecentFiles.end(); pathIt++ ) {
			if ( *pathIt == layoutPath ) {
				mRecentFiles.erase( pathIt );
				break;
			}
		}

		mRecentFiles.insert( mRecentFiles.begin(), layoutPath );

		if ( mRecentFiles.size() > 10 )
			mRecentFiles.resize( 10 );

		updateRecentMenu( false );
	}
}

void App::loadProject( std::string path ) {
	path = absolutePath( std::move( path ) );
	if ( !mPreview->getController().openProject( URI::fromFSPath( path ) ) ) {
		Log::error( "%s", mPreview->getController().getLastError().c_str() );
		return;
	}
	closeEditors();
	loadBaseStyleSheet();
	for ( const auto& uri : mPreview->getController().getStyleSheetSources() )
		openDocument( uri.getFSPath() );
	if ( !mPreview->getController().getLayoutSource().empty() )
		openDocument( mPreview->getController().getLayoutSource().getFSPath() );
	auto it = std::find( mRecentProjects.begin(), mRecentProjects.end(), path );
	if ( it != mRecentProjects.end() )
		mRecentProjects.erase( it );
	mRecentProjects.insert( mRecentProjects.begin(), std::move( path ) );
	if ( mRecentProjects.size() > 10 )
		mRecentProjects.resize( 10 );
	updateRecentMenu( true );
}

void App::closeEditors() {
	mClosingEditors = true;
	auto context = mAppUISceneNode->makeCurrent();
	std::vector<UICodeEditor*> editors = mSplitter->getAllEditors();
	while ( !editors.empty() ) {
		UICodeEditor* editor = editors[0];
		UITabWidget* tabWidget = mSplitter->tabWidgetFromEditor( editor );
		tabWidget->removeTab( (UITab*)editor->getData(), true, false );
		editors = mSplitter->getAllEditors();
		if ( editors.size() == 1 && editors[0]->getDocument().isEmpty() )
			break;
	};
	if ( !mSplitter->getTabWidgets().empty() && mSplitter->getTabWidgets()[0]->getTabCount() == 0 )
		mSplitter->createCodeEditorInTabWidget( mSplitter->getTabWidgets()[0] );
	mClosingEditors = false;
}

void App::closeProject() {
	mTmpDocs.clear();
	mPreview->getController().close();
	closeEditors();
	loadBaseStyleSheet();
}

bool App::onCloseRequestCallback( EE::Window::Window* ) {
	if ( mMsgBox )
		return false;

	auto context = mAppUISceneNode->makeCurrent();

	mMsgBox = UIMessageBox::New(
		UIMessageBox::OK_CANCEL,
		"Do you really want to close the current file?\nAll changes will be lost.",
		UI_MESSAGE_BOX_DEFAULT_FLAGS | UI_WIN_SHADOW );
	mMsgBox->setTheme( mTheme.get() );
	mMsgBox->on( Event::OnConfirm, [this]( const Event* ) { mWindow->close(); } );
	mMsgBox->on( Event::OnWindowClose, [this]( const Event* ) { mMsgBox = NULL; } );
	mMsgBox->setTitle( "Close Editor?" );
	mMsgBox->center();
	mMsgBox->showWhenReady();

	return false;
}

void App::imagePathOpen( const Event* event ) {
	mPreview->getController().addImages( event->getNode()->asType<UIFileDialog>()->getFullPath() );
}

void App::fontPathOpen( const Event* event ) {
	mPreview->getController().addFonts( event->getNode()->asType<UIFileDialog>()->getFullPath() );
}

void App::styleSheetPathOpen( const Event* event ) {
	loadStyleSheet( event->getNode()->asType<UIFileDialog>()->getFullPath() );
}

void App::layoutOpen( const Event* event ) {
	loadLayoutFile( event->getNode()->asType<UIFileDialog>()->getFullPath() );
}

void App::projectOpen( const Event* event ) {
	loadProject( event->getNode()->asType<UIFileDialog>()->getFullPath() );
}

void App::showFileDialog( const String& title, const std::function<void( const Event* )>& cb,
						  const std::string& filePattern, const Uint32& dialogFlags ) {
	UIFileDialog* dialog = UIFileDialog::New( dialogFlags, filePattern );
	dialog->setTheme( mTheme.get() );
	dialog->setWindowFlags( UI_WIN_DEFAULT_FLAGS | UI_WIN_MAXIMIZE_BUTTON | UI_WIN_MODAL );
	dialog->setTitle( title );
	dialog->on( Event::OpenFile, cb );
	dialog->setCloseShortcut( KEY_ESCAPE );
	dialog->center();
	dialog->show();
}

String App::i18n( const std::string& key, const String& def ) {
	return mAppUISceneNode->getTranslatorStringFromKey( key, def );
}

void App::updateEditorState() {
	if ( mSplitter->curEditorExistsAndFocused() ) {
		updateEditorTitle( mSplitter->getCurEditor() );
	}
}

UIFileDialog* App::saveFileDialog( UICodeEditor* editor, bool focusOnClose ) {
	auto context = mAppUISceneNode->makeCurrent();
	if ( !editor )
		return nullptr;
	UIFileDialog* dialog =
		UIFileDialog::New( UIFileDialog::DefaultFlags | UIFileDialog::SaveDialog, "*" );
	dialog->setWindowFlags( UI_WIN_DEFAULT_FLAGS | UI_WIN_MAXIMIZE_BUTTON | UI_WIN_MODAL );
	dialog->setTitle( i18n( "save_file_as", "Save File As" ) );
	dialog->setCloseShortcut( KEY_ESCAPE );
	std::string filename( editor->getDocument().getFilename() );
	if ( FileSystem::fileExtension( editor->getDocument().getFilename() ).empty() )
		filename += editor->getSyntaxDefinition().getFileExtension();
	dialog->setFileName( filename );
	dialog->on( Event::SaveFile, [this, editor]( const Event* event ) {
		if ( editor ) {
			std::string path( event->getNode()->asType<UIFileDialog>()->getFullPath() );
			if ( !path.empty() && !FileSystem::isDirectory( path ) ) {
				std::string oldPath( editor->getDocument().getFilePath() );
				bool wasTemporary = editor->getDocument().isDeleteOnClose();
				if ( editor->getDocument().save( path ) ) {
					editor->getDocument().setDeleteOnClose( false );
					if ( wasTemporary && oldPath != path )
						FileSystem::fileRemove( oldPath );
					UITab* tab = mSplitter->isDocumentOpen( path );
					if ( tab )
						tab->setTooltipText( editor->getDocument().getFilePath() );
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
			if ( editor && !SceneManager::instance()->isShuttingDown() )
				editor->setFocus();
		} );
	}
	dialog->center();
	dialog->show();
	return dialog;
}

void App::createNewLayout() {
	std::string file;
	std::string tmpPath( Sys::getTempPath() + "untitled_%d.xml" );
	int i = 0;
	do {
		file = String::format( tmpPath.c_str(), ++i );
	} while ( FileSystem::fileExists( file ) );
	FileSystem::fileWrite( file, "<vbox>\n</vbox>" );
	std::pair<UITab*, UICodeEditor*> d = loadLayout( file );
	if ( !d.first )
		return;
	d.second->getDocument().setDeleteOnClose( true );
}

void App::fileMenuClick( const Event* event ) {
	if ( event->getNode()->isType( UI_TYPE_MENUITEM ) )
		executeCommand( event->getNode()->asType<UIMenuItem>()->getId() );
}

void App::executeCommand( const std::string& command ) {
	auto context = mAppUISceneNode->makeCurrent();
	if ( "new-layout" == command ) {
		createNewLayout();
	} else if ( "open-project" == command ) {
		showFileDialog(
			"Open project...", [this]( const Event* event ) { projectOpen( event ); }, "*.xml" );
	} else if ( "open-layout" == command ) {
		showFileDialog(
			"Open layout...", [this]( const Event* event ) { layoutOpen( event ); }, "*.xml" );
	} else if ( "close" == command ) {
		closeProject();
	} else if ( "quit" == command ) {
		onCloseRequestCallback( mWindow );
	} else if ( "load-images-from-path" == command ) {
		showFileDialog(
			"Open images from folder...", [this]( const Event* event ) { imagePathOpen( event ); },
			"*", UIFileDialog::DefaultFlags | UIFileDialog::AllowFolderSelect );
	} else if ( "load-fonts-from-path" == command ) {
		showFileDialog(
			"Open fonts from folder...", [this]( const Event* event ) { fontPathOpen( event ); },
			"*", UIFileDialog::DefaultFlags | UIFileDialog::AllowFolderSelect );
	} else if ( "load-css-from-path" == command ) {
		showFileDialog(
			"Open style sheet from path...",
			[this]( const Event* event ) { styleSheetPathOpen( event ); }, "*.css" );
	} else if ( "toggle-console" == command ) {
		mConsole->toggle();
	} else if ( "toggle-editor" == command ) {
		toggleEditor();
	} else if ( "highlight-focus" == command ) {
		mPreview->getPreviewScene()->setHighlightFocusRecursive(
			!mPreview->getPreviewScene()->getHighlightFocus() );
		mPreview->getPreviewScene()->setHighlightOverRecursive(
			!mPreview->getPreviewScene()->getHighlightOver() );
	} else if ( "debug-boxes" == command ) {
		mPreview->getPreviewScene()->setDrawBoxesRecursive(
			!mPreview->getPreviewScene()->getDrawBoxes() );
	} else if ( "debug-data" == command ) {
		mPreview->getPreviewScene()->setDrawDebugDataRecursive(
			!mPreview->getPreviewScene()->getDrawDebugData() );
	} else if ( "inspect-widgets" == command ) {
		createWidgetInspector();
	} else if ( "save-doc" == command ) {
		saveDoc();
	} else if ( "save-as-doc" == command ) {
		if ( mSplitter->curEditorExistsAndFocused() )
			saveFileDialog( mSplitter->getCurEditor() );
	} else if ( "save-all" == command ) {
		saveAll();
	} else if ( "use-app-theme" == command ) {
		toggleAppTheme();
		mUIMenuBar->getPopUpMenu( "View" )
			->getItemId( "use-app-theme" )
			->asType<UIMenuCheckBox>()
			->setActive( mPreview->getController().getUseBaseTheme() );
	} else if ( "project-viewport" == command ) {
		mPreview->getController().setUseProjectViewport(
			!mPreview->getController().getUseProjectViewport() );
		resizeCb();
	} else if ( "resize-preview" == command ) {
		resizeWindowToLayout();
	} else if ( "reload-style-state" == command ) {
		mPreview->getPreviewScene()->getRoot()->reportStyleStateChangeRecursive();
	}
}

void App::createKeyBindings() {
	static constexpr struct {
		const char* command;
		const char* shortcut;
	} bindings[] = { { "quit", "ctrl+escape" },		 { "resize-preview", "f1" },
					 { "toggle-console", "f3" },	 { "highlight-focus", "f6" },
					 { "debug-boxes", "f7" },		 { "debug-data", "f8" },
					 { "toggle-editor", "f9" },		 { "inspect-widgets", "f11" },
					 { "reload-style-state", "f12" } };
	for ( const auto& binding : bindings ) {
		mAppUISceneNode->addKeyBindingString( binding.shortcut, binding.command );
		mAppUISceneNode->setKeyBindingCommand(
			binding.command, [this, command = binding.command] { executeCommand( command ); } );
	}
	mAppUISceneNode->addKeyBinding( { KEY_BACKSLASH, 0 }, "toggle-console" );
}

DrawablePtr App::findIcon( const std::string& icon ) {
	return mAppUISceneNode->findIconDrawable( icon, mMenuIconSize );
}

void App::createAppMenu() {
	auto context = mAppUISceneNode->makeCurrent();

	mUIMenuBar = mAppUISceneNode->find( "menubar" )->asType<UIMenuBar>();
	UIPopUpMenu* uiPopMenu = UIPopUpMenu::New();
	uiPopMenu->add( "New layout", findIcon( "file-add" ) )->setId( "new-layout" );
	uiPopMenu->add( "Open layout...", findIcon( "document-open" ) )->setId( "open-layout" );
	uiPopMenu->add( "Open project...", findIcon( "document-open" ) )->setId( "open-project" );
	uiPopMenu->addSeparator();
	uiPopMenu->addSubMenu( "Recent files", NULL, UIPopUpMenu::New() )->setId( "recent-files" );
	uiPopMenu->addSubMenu( "Recent projects", NULL, UIPopUpMenu::New() )
		->setId( "recent-projects" );
	uiPopMenu->addSeparator();
	uiPopMenu->add( i18n( "save", "Save" ), findIcon( "document-save" ) )->setId( "save-doc" );
	uiPopMenu->add( i18n( "save_as_ellipsis", "Save as..." ), findIcon( "document-save-as" ) )
		->setId( "save-as-doc" );
	uiPopMenu->add( i18n( "save_all", "Save All" ), findIcon( "document-save-as" ) )
		->setId( "save-all" );
	uiPopMenu->addSeparator();
	uiPopMenu->add( "Close", findIcon( "document-close" ) )->setId( "close" );
	uiPopMenu->addSeparator();
	uiPopMenu->add( "Quit", findIcon( "quit" ) )->setId( "quit" );

	mUIMenuBar->addMenuButton( "File", uiPopMenu );
	uiPopMenu->on( Event::OnItemClicked, [this]( const Event* event ) { fileMenuClick( event ); } );

	UIPopUpMenu* uiResourceMenu = UIPopUpMenu::New();
	uiResourceMenu->add( "Load images from path...", findIcon( "document-open" ) )
		->setId( "load-images-from-path" );
	uiResourceMenu->addSeparator();
	uiResourceMenu->add( "Load fonts from path...", findIcon( "document-open" ) )
		->setId( "load-fonts-from-path" );
	uiResourceMenu->addSeparator();
	uiResourceMenu->add( "Load style sheet from path...", findIcon( "document-open" ) )
		->setId( "load-css-from-path" );
	mUIMenuBar->addMenuButton( "Resources", uiResourceMenu );
	uiResourceMenu->on( Event::OnItemClicked,
						[this]( const Event* event ) { fileMenuClick( event ); } );

	UIPopUpMenu* colorsMenu = UIPopUpMenu::New();
	colorsMenu
		->addRadioButton( i18n( "system", "System" ),
						  mUIColorScheme == ColorSchemeExtPreference::System )
		->setId( "system" );
	colorsMenu
		->addRadioButton( i18n( "light", "Light" ),
						  mUIColorScheme == ColorSchemeExtPreference::Light )
		->setId( "light" );
	colorsMenu
		->addRadioButton( i18n( "dark", "Dark" ), mUIColorScheme == ColorSchemeExtPreference::Dark )
		->setId( "dark" );
	colorsMenu->on( Event::OnItemClicked, [this]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
			return;
		UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
		mUIColorScheme = ColorSchemePreferences::fromStringExt( item->getId() );
		mPreview->getPreviewScene()->setColorSchemePreference( mUIColorScheme );
		mPreview->getController().invalidate();
	} );

	UIPopUpMenu* viewMenu = UIPopUpMenu::New();
	viewMenu->addSubMenu( i18n( "ui_prefers_color_scheme", "UI Prefers Color Scheme" ),
						  findIcon( "color-scheme" ), colorsMenu );
	viewMenu->addSeparator();
	viewMenu->addCheckBox( "Use app theme (Breeze)", mPreview->getController().getUseBaseTheme() )
		->setId( "use-app-theme" );
	viewMenu
		->addCheckBox( "Use project viewport", mPreview->getController().getUseProjectViewport() )
		->setId( "project-viewport" );
	viewMenu->addSeparator();
	viewMenu->add( "Highlight Focus & Hover", nullptr, "F6" )->setId( "highlight-focus" );
	viewMenu->add( "Draw debug boxes", nullptr, "F7" )->setId( "debug-boxes" );
	viewMenu->add( "Draw debug data (mouse hover boxes)", nullptr, "F8" )->setId( "debug-data" );
	viewMenu->addSeparator();
	viewMenu->add( "Inspect Widgets", findIcon( "package" ), "F11" )->setId( "inspect-widgets" );
	viewMenu->add( "Toggle Console", findIcon( "terminal" ), "F3" )->setId( "toggle-console" );
	viewMenu->add( "Toggle Editor", findIcon( "editor" ), "F9" )->setId( "toggle-editor" );
	mUIMenuBar->addMenuButton( "View", viewMenu );
	viewMenu->on( Event::OnItemClicked, [this]( const Event* event ) { fileMenuClick( event ); } );
	mConsole = UIConsole::New();
	mConsole->setQuakeMode( true );
	mConsole->setVisible( false );
}

App::App() {}

App::~App() {
	saveConfig();
	releaseEditor();
	mTheme.reset();
	// Destroy scenes while this client's callback state is still alive.
	mUIApplication.reset();
}

void App::releaseEditor() {
	if ( mMsgBox )
		mMsgBox->clearEventListener();
	mMsgBox = nullptr;
	// Ends the preview session before the splitter that provides its documents.
	eeSAFE_DELETE( mPreview );
	eeSAFE_DELETE( mSplitter );
}

int App::init( const Float& pixelDensityConf, const bool& useAppTheme, std::string cssFile,
			   std::string xmlFile, std::string projectFile, const std::string& colorScheme ) {
	// UIApplication selects the resource working directory; CLI files belong to the caller's cwd.
	if ( !cssFile.empty() )
		cssFile = absolutePath( std::move( cssFile ) );
	if ( !xmlFile.empty() )
		xmlFile = absolutePath( std::move( xmlFile ) );
	if ( !projectFile.empty() )
		projectFile = absolutePath( std::move( projectFile ) );

	Log::instance()->setLiveWrite( true );
	Log::instance()->setLogToStdOut( !Runtime::isOffscreen() );

	std::string resourceBasePath = Sys::getProcessPath();
#if EE_PLATFORM == EE_PLATFORM_MACOS
	if ( String::contains( resourceBasePath, "eepp-UIEditor.app" ) )
		resourceBasePath = FileSystem::getCurrentWorkingDirectory();
#elif EE_PLATFORM == EE_PLATFORM_LINUX
	if ( String::contains( resourceBasePath, ".mount_" ) )
		resourceBasePath = FileSystem::getCurrentWorkingDirectory();
#endif
	FileSystem::dirAddSlashAtEnd( resourceBasePath );
	mResPath = resourceBasePath + "assets/";
	mUIApplication = std::make_unique<UIApplication>(
		WindowSettings( 1280, 720, "eepp - UI Editor", WindowStyle::Default, WindowBackend::Default,
						32, mResPath + "icon/ee.png", pixelDensityConf ),
		UIApplication::Settings( std::move( resourceBasePath ), pixelDensityConf ),
		ContextSettings::desktop2D( false ) );
	mWindow = mUIApplication->getWindow();
	mAppUISceneNode = mUIApplication->getUI();
	if ( !mWindow || !mWindow->isOpen() || !mAppUISceneNode )
		return EXIT_FAILURE;

	mWindow->setCloseRequestCallback(
		[this]( auto* window ) -> bool { return onCloseRequestCallback( window ); } );
	mWindow->setQuitCallback( [this]( EE::Window::Window* win ) {
		if ( mWindow->isOpen() )
			onCloseRequestCallback( win );
	} );
	mAppUISceneNode->setId( "appUiSceneNode" );
	// UIApplication may destroy the scene before run() returns when its window closes.
	mAppUISceneNode->on( Event::OnClose, [this]( const Event* ) { releaseEditor(); } );
	auto context = mAppUISceneNode->makeCurrent();
	mAppUISceneNode->enableDrawInvalidation();
	mDisplayDPI = mAppUISceneNode->getDPI();
	mTheme = mAppUISceneNode->getUIThemeManager()->getDefaultThemeHandle();
	mMenuIconSize =
		StyleSheetLength( 11, StyleSheetLength::Dp ).asPixels( 0, Sizef(), mDisplayDPI );
	mUIColorScheme = ColorSchemePreferences::fromStringExt( colorScheme );
	loadConfig();

	const auto baseUI = R"xml(
	<vbox id="main_layout" layout_width="match_parent" layout_height="match_parent">
		<MenuBar id="menubar" layout_width="match_parent" layout_height="wrap_content" />
		<Splitter id="project_splitter" layout_width="match_parent" layout_height="0dp" layout_weight="1">
			<vbox id="code_container" />
			<vbox id="preview_container" />
		</Splitter>
	</vbox>
	)xml";
	mAppUISceneNode->loadLayoutFromString( baseUI );

	mAppUISceneNode->bind( "preview_container", mPreviewLayout );
	mPreview = UIDesignPreview::New();
	mPreview->setParent( mPreviewLayout );
	mPreview->getPreviewScene()->setId( "previewScene" );
	mPreview->getPreviewScene()->setColorSchemePreference( mUIColorScheme );
	DesignPreviewController::HostServices services;
	services.findDocument = [this]( const URI& uri ) -> std::shared_ptr<TextDocument> {
		if ( !mSplitter )
			return {};
		if ( auto* editor = mSplitter->findEditorFromPath( uri.getFSPath() ) )
			return editor->getDocumentRef();
		return {};
	};
	services.subscribeDocuments = [this]( DesignPreviewController::Changed changed ) {
		mDocumentsChanged = std::move( changed );
		return [this] { mDocumentsChanged = {}; };
	};
	services.subscribeFiles =
		[watcher = std::make_shared<FileWatcher>()]( const FileWatcher::WatchList& paths,
													 FileWatcher::FileChanged changed ) {
			return watcher->subscribe( paths, std::move( changed ) );
		};
	services.reloadUnmodifiedDocuments = true;
	mPreview->getController().setHostServices( std::move( services ) );
	mPreview->getController().setBaseTheme( mTheme );
	mPreview->getController().setThemeSources( { URI::fromFSPath( mTheme->getStyleSheetPath() ) } );
	mPreview->getController().setUseBaseTheme( useAppTheme );
	mPreview->getController().setOnStateChanged( [this] {
		refreshLayoutList();
		resizeCb();
	} );

	createAppMenu();
	createKeyBindings();

	mConfigPath = Sys::getConfigPath( "eepp-uieditor" );
	FileSystem::dirAddSlashAtEnd( mConfigPath );
	mColorSchemesPath = mConfigPath + "colorschemes/";
	auto colorSchemes(
		SyntaxColorScheme::loadFromFile( mResPath + "colorschemes/colorschemes.conf" ) );
	if ( FileSystem::isDirectory( mColorSchemesPath ) ) {
		auto colorSchemesFiles = FileSystem::filesGetInPath( mColorSchemesPath );
		for ( auto& file : colorSchemesFiles ) {
			auto colorSchemesInFile = SyntaxColorScheme::loadFromFile( mColorSchemesPath + file );
			for ( auto& coloScheme : colorSchemesInFile )
				colorSchemes.emplace_back( std::move( coloScheme ) );
		}
	}
	mAppUISceneNode->bind( "code_container", mBaseLayout );
	mAppUISceneNode->bind( "project_splitter", mProjectSplitter );
	mSidePanel = mProjectSplitter->getFirstWidget();
	mSplitter = UICodeEditorSplitter::New( this, mAppUISceneNode, nullptr, colorSchemes, "eepp" );
	mSplitter->setHideTabBarOnSingleTab( false );
	mSplitter->createEditorWithTabWidget( mBaseLayout );
	mProjectSplitter->setSplitPartition( StyleSheetLength( 30, StyleSheetLength::Percentage ) );
	updateRecentMenu( true );
	updateRecentMenu( false );
	resizeCb();
	loadBaseStyleSheet();
	if ( !cssFile.empty() )
		loadStyleSheet( cssFile );

	if ( !xmlFile.empty() )
		loadLayoutFile( xmlFile );

	if ( !projectFile.empty() )
		loadProject( projectFile );

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	if ( xmlFile.empty() && cssFile.empty() ) {
		loadStyleSheet( "assets/layouts/test.css" );
		loadLayoutFile( "assets/layouts/test.xml" );
	}
#endif

	if ( xmlFile.empty() && projectFile.empty() ) {
		createNewLayout();
	}

	return mUIApplication->run();
}

std::string App::titleFromEditor( UICodeEditor* editor ) {
	std::string title( editor->getDocument().getFilename() );
	return editor->getDocument().isDirty() ? title + "*" : title;
}

void App::updateEditorTabTitle( UICodeEditor* editor ) {
	std::string title( titleFromEditor( editor ) );
	if ( editor->getData() ) {
		UITab* tab = (UITab*)editor->getData();
		tab->setText( title );
	}
}

void App::updateEditorTitle( UICodeEditor* editor ) {
	updateEditorTabTitle( editor );
}

void App::tryUpdateEditorTitle( UICodeEditor* editor ) {
	if ( !editor->getData() )
		return;
	bool isDirty = editor->getDocument().isDirty();
	bool tabDirty = ( (UITab*)editor->getData() )->getText().lastChar() == '*';

	if ( isDirty != tabDirty )
		updateEditorTitle( editor );
}

void App::onDocumentSelectionChange( UICodeEditor* editor, TextDocument& ) {
	tryUpdateEditorTitle( editor );
}

void App::onDocumentModified( UICodeEditor* editor, TextDocument& ) {
	tryUpdateEditorTitle( editor );
}

void App::onDocumentUndoRedo( UICodeEditor* editor, TextDocument& doc ) {
	onDocumentModified( editor, doc );
}

void App::onDocumentLoaded( UICodeEditor* editor, const std::string& path ) {
	if ( mDocumentsChanged )
		mDocumentsChanged();
	mSplitter->removeUnusedTab( mSplitter->tabWidgetFromEditor( editor ) );

	updateEditorTabTitle( editor );

	if ( !path.empty() ) {
		UITab* tab = reinterpret_cast<UITab*>( editor->getData() );
		tab->setTooltipText( path );
	}
}

void App::saveAllProcess() {
	if ( mTmpDocs.empty() )
		return;

	mSplitter->forEachEditorStoppable( [this]( UICodeEditor* editor ) {
		if ( editor->getDocument().isDirty() &&
			 mTmpDocs.find( &editor->getDocument() ) != mTmpDocs.end() ) {
			if ( editor->getDocument().hasFilepath() && !editor->getDocument().isDeleteOnClose() ) {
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
					if ( !SceneManager::instance()->isShuttingDown() && !mTmpDocs.empty() )
						saveAllProcess();
				} );
				return true;
			}
		}
		return false;
	} );
}

void App::saveDoc() {
	if ( mSplitter->getCurEditor() ) {
		auto* editor = mSplitter->getCurEditor();
		if ( editor->getDocument().isDeleteOnClose() || !editor->getDocument().hasFilepath() )
			saveFileDialog( editor );
		else
			editor->save();
		updateEditorTabTitle( mSplitter->getCurEditor() );
	}
}

void App::saveAll() {
	mTmpDocs.clear();
	mSplitter->forEachEditor( [this]( UICodeEditor* editor ) {
		if ( editor->isDirty() )
			mTmpDocs.insert( &editor->getDocument() );
	} );
	saveAllProcess();
}

void App::onCodeEditorCreated( UICodeEditor* editor, TextDocument& doc ) {
	editor->setAutoCloseXMLTags( true );
	editor->setColorPreview( true );
	editor->setLineWrapMode( LineWrapMode::Word );
	doc.setCommand( "save-doc", [this] { saveDoc(); } );
	doc.setCommand( "save-as-doc", [this] {
		if ( mSplitter->curEditorExistsAndFocused() )
			saveFileDialog( mSplitter->getCurEditor() );
	} );
	doc.setCommand( "save-all", [this] { saveAll(); } );
	doc.setCommand( "create-new", [this] { createNewLayout(); } );
}

void App::onCodeEditorFocusChange( UICodeEditor* editor ) {
	if ( mClosingEditors || !mPreview )
		return;
	std::string ext( FileSystem::fileExtension( editor->getDocument().getFilePath() ) );
	if ( ext == "xml" && !editor->getDocument().isEmpty() &&
		 URI::fromFSPath( editor->getDocument().getFilePath() ) !=
			 mPreview->getController().getLayoutSource() )
		loadLayout( editor->getDocument().getFilePath() );
}

} // namespace uieditor

using namespace EE::Window;
using namespace uieditor;

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	args::ArgumentParser parser( "eepp UIEditor" );
	args::HelpFlag help( parser, "help", "Display this help menu", { 'h', "help" } );
	args::ValueFlag<std::string> xmlFile( parser, "xml", "Loads XML file", { 'x', "xml" } );
	args::ValueFlag<std::string> cssFile( parser, "css", "Loads CSS file", { 'c', "css" } );
	args::ValueFlag<std::string> projectFile( parser, "project", "Loads project file",
											  { 'p', "project" } );
	args::ValueFlag<Float> pixelDensityConf( parser, "pixel-density",
											 "Set default application pixel density",
											 { 'd', "pixel-density" }, 0.f );
	args::Flag disableAppTheme( parser, "disable-app-theme",
								"Disable the default Breeze theme in the preview.",
								{ "disable-app-theme" } );
	args::ValueFlag<std::string> prefersColorScheme(
		parser, "prefers-color-scheme",
		"Set the preferred color scheme (\"light\", \"dark\" or \"system\")",
		{ "prefers-color-scheme" } );

	try {
		parser.ParseCLI( Sys::parseArguments( argc, argv ) );
	} catch ( const args::Help& ) {
		std::cout << parser;
		return EXIT_SUCCESS;
	} catch ( const args::ParseError& e ) {
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	} catch ( args::ValidationError& e ) {
		std::cerr << e.what() << std::endl;
		std::cerr << parser;
		return EXIT_FAILURE;
	}

	int result;
	{
		App app;
		result = app.init( pixelDensityConf.Get(), !disableAppTheme.Get(), cssFile.Get(),
						   xmlFile.Get(), projectFile.Get(), prefersColorScheme.Get() );
	}

	MemoryManager::showResults();

	return result;
}
