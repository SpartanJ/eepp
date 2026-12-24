#include "ecode.hpp"
#include "pathhelper.hpp"
#include "settingsmenu.hpp"
#include "uibuildsettings.hpp"
#include "uitreeviewfs.hpp"
#include <eepp/graphics/image.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <filesystem>

namespace fs = std::filesystem;

namespace ecode {

static void fsRenameFile( const std::string& fpath, const std::string& newFilePath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	fs::rename( String( fpath ).toWideString(), String( newFilePath ).toWideString() );
#else
	fs::rename( fpath, newFilePath );
#endif
}

void App::refreshFolderView() {
	if ( !mFileSystemModel )
		return;
	mThreadPool->run( [this]() { mFileSystemModel->refresh(); } );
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

bool App::dirInFolderWatches( const std::string& dir ) {
	Lock l( mWatchesLock );
	for ( const auto& watch : mFolderWatches )
		if ( String::startsWith( dir, watch.first ) )
			return true;
	return false;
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

UIMessageBox* App::newInputMsgBox( const String& title, const String& msg ) {
	UIMessageBox* msgBox = UIMessageBox::New( UIMessageBox::INPUT, msg );
	msgBox->setTitle( title );
	msgBox->setCloseShortcut( { KEY_ESCAPE, 0 } );
	msgBox->showWhenReady();
	return msgBox;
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

bool App::isFileVisibleInTreeView( const std::string& filePath ) {
	if ( !sInstance || mDestroyingApp || !mFileSystemMatcher ||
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

} // namespace ecode
