#include "customwidgets.hpp"
#include "datetimecontroller.hpp"
#include "ecode.hpp"
#include "keybindingscontroller.hpp"
#include "pathhelper.hpp"
#include "settingsmenu.hpp"
#include "uidesignpreviewtab.hpp"
#include "uifilenotdisplayed.hpp"
#include "uimarkdownpreview.hpp"
#include "uitreeviewfs.hpp"
#include <algorithm>
#include <eepp/audio/soundfilefactory.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/doc/textformat.hpp>
#include <eepp/ui/tools/uiaudioplayer.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uiflowlayout.hpp>
#include <eepp/ui/uiiconthememanager.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uitab.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <filesystem>

using namespace EE::Audio;
using namespace std::literals;

namespace ecode {

static const auto NOT_UNIQUE_FILENAME = "not_unique";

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

		if ( mSplitter->isPreviewTab( tab ) ) {
			menuAdd( "editor_tab_menu_keep_open", "Keep Open", "", "keep-tab-open" );
			menu->addSeparator();
		}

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

	forEachDesignPreview( []( auto* preview ) { preview->onDocumentOpened(); } );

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

UITab* App::loadDiffFromMemory( const std::string& content, const std::string& originalFilePath,
								const std::string& oldFilePath, const std::string& repoPath,
								bool interactiveFileHeaders ) {
	if ( UIDiffView::isMultiFileDiff( content ) ) {
		auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" ) + ": " + originalFilePath;
		auto icon = findIcon( "filetype-diff" );

		auto multiDiff = UIMultiDiffView::New( content, repoPath, mConfig.editor.diffViewMode,
											   interactiveFileHeaders );
		auto [tab, iv] = getSplitter()->createWidget( multiDiff, diffViewTitle );
		if ( !tab )
			return nullptr;
		tab->setIcon( icon ? std::move( icon ) : findIcon( "file" ) );
		tab->setText( diffViewTitle );

		for ( auto* diffView : multiDiff->getDiffViews() ) {
			configureDiffView( diffView );
			diffView->setSyntaxColorScheme( *getCurrentColorScheme() );
		}
		return tab;
	}

	auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" );
	auto* diffView = Tools::UIDiffView::New();
	configureDiffView( diffView );
	diffView->setAutoDeleteOldTempImage( true );
	auto [tab, iv] = getSplitter()->createWidget( diffView, diffViewTitle );
	if ( !tab )
		return nullptr;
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
	return tab;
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

UITab* App::loadDiffFromPaths( const std::string& oldPath, const std::string& newPath ) {
	auto diffViewTitle = i18n( "diff_viewer", "Diff Viewer" );
	auto* diffView = Tools::UIDiffView::New();
	configureDiffView( diffView );
	auto [tab, iv] = mSplitter->createWidget( diffView, i18n( "diff_viewer", "Diff Viewer" ) );
	if ( !tab )
		return nullptr;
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
	return tab;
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
		msgBox->on( Event::OnCancel, [this, path]( auto ) { openFileExternally( path ); } );
		msgBox->showWhenReady();
	} else {
		loadFileFromPath( path );
	}
}

UITab* App::findTabFromPath( const std::string& path ) const {
	if ( UITab* tab = mSplitter->isDocumentOpen( path, false, true ) )
		return tab;
	UITab* found = nullptr;
	mSplitter->forEachTab( [&found, &path]( UITab* tab ) {
		if ( found || !tab->getOwnedWidget() )
			return;
		if ( ( tab->getOwnedWidget()->isType( UI_TYPE_IMAGE_VIEWER ) &&
			   tab->getOwnedWidget()->asType<UIImageViewer>()->getRequestedPath() == path ) ||
			 ( tab->getOwnedWidget()->isType( UI_TYPE_AUDIO_PLAYER ) &&
			   tab->getOwnedWidget()->asType<UIAudioPlayer>()->getFilePath() == path ) )
			found = tab;
	} );
	return found;
}

UITab* App::createFileNotDisplayedTab( const std::string& path, UITabWidget* tabWidget ) {
	auto* widget = UIFileNotDisplayed::New( this, path );
	const auto title = FileSystem::fileNameFromPath( path );
	UITab* tab = tabWidget
					 ? mSplitter->createWidgetInTabWidget( tabWidget, widget, title, false ).first
					 : mSplitter->createWidget( widget, title ).first;
	if ( !tab ) {
		widget->close();
		return nullptr;
	}
	tab->setTooltipText( path );
	auto icon = findIcon( "filetype-" + String::toLower( FileSystem::fileExtension( path ) ) );
	tab->setIcon( icon ? icon : findIcon( "file" ) );
	mSplitter->removeUnusedTab( tab->getTabWidget(), true, false );
	return tab;
}

UITab* App::findFileNotDisplayedTab( const std::string& path ) const {
	UITab* found = nullptr;
	mSplitter->forEachTab( [&found, &path]( UITab* tab ) {
		if ( !found && tab->getOwnedWidget() &&
			 tab->getOwnedWidget()->isType(
				 static_cast<Uint32>( CustomWidgets::UI_TYPE_FILE_NOT_DISPLAYED ) ) &&
			 static_cast<UIFileNotDisplayed*>( tab->getOwnedWidget() )->getFilePath() == path )
			found = tab;
	} );
	return found;
}

void App::openFileExternally( const std::string& path ) {
	if ( !PathHelper::isOpenExternalExtension( FileSystem::fileExtension( path ) ) &&
		 FileInfo( path ).isExecutable() )
		Sys::execute( path );
	else
		Engine::instance()->openURI( path );
}

void App::openFileFromList( const std::string& path, bool preview ) {
	Node* focusNode = mUISceneNode->getEventDispatcher()->getFocusNode();

	if ( UITab* tab = findTabFromPath( path ) ) {
		tab->getTabWidget()->setTabSelected( tab );
		if ( !preview )
			mSplitter->keepTab( tab );
	} else {
		FileInfo fileInfo( path );
		if ( !fileInfo.exists() || !fileInfo.isRegularFile() )
			return;
		if ( preview )
			previewFileFromPath( path );
		else
			openFileFromPath( path );
	}

	if ( preview && focusNode )
		focusNode->setFocus();
}

void App::previewFileFromPath(
	const std::string& path,
	std::function<void( UICodeEditor* codeEditor, const std::string& path )> onLoaded,
	FileOpenMode mode ) {
	const std::string ext = FileSystem::fileExtension( path );
	// A shortcut can point to anything.
	if ( ext == "lnk" ||
		 ( !Image::isImageExtension( path ) && !SoundFileFactory::isKnownFileExtension( path ) &&
		   ( PathHelper::isOpenExternalExtension( ext ) ||
			 TextDocument::fileMightBeBinary( path ) ) ) ) {
		if ( UITab* tab = findFileNotDisplayedTab( path ) )
			tab->getTabWidget()->setTabSelected( tab );
		else
			mSplitter->setPreviewTab( createFileNotDisplayedTab( path ) );
		return;
	}
	if ( loadFileFromPath( path, true, nullptr, std::move( onLoaded ), mode ) ) {
		// There is no tab when the image is displayed in the quick preview.
		mSplitter->setPreviewTab( findTabFromPath( path ) );
	}
}

void App::setPreviewTabs( bool enabled ) {
	if ( mProjectTreeView )
		mProjectTreeView->setPreviewOnClick( enabled );
	if ( mGlobalSearchController )
		mGlobalSearchController->setPreviewOnClick( enabled );
	if ( !enabled && mSplitter )
		mSplitter->keepAllTabs();
}

bool App::loadFileFromPath(
	std::string path, bool inNewTab, UICodeEditor* codeEditor,
	std::function<void( UICodeEditor* codeEditor, const std::string& path )> onLoaded,
	FileOpenMode mode ) {
	std::string ext = FileSystem::fileExtension( path );
	const std::string requestedPath = path;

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
			if ( inNewTab && mSplitter->isPreviewTab( tab ) ) {
				// The preview already is the new tab.
				tab->getTabWidget()->setTabSelected( tab );
				mSplitter->keepTab( tab );
			} else if ( inNewTab ) {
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

		// The document replaces the tab that offered to open it.
		if ( UITab* offerTab = findFileNotDisplayedTab( requestedPath ) )
			mSplitter->closeTab( offerTab->getOwnedWidget()->asType<UIWidget>(),
								 UITabWidget::FocusTabBehavior::Default );
	}

	return true;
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

UITab* App::createDesignPreview( UITabWidget* tabWidget, UICodeEditor* editor ) {
	return createDesignPreview( tabWidget,
								eeNew( UIDesignPreviewTab, ( *this, editor->getDocumentRef() ) ),
								editor->getDocument().getFilename(), true );
}

UITab* App::createDesignPreview( UITabWidget* tabWidget, UIDesignPreviewTab* preview,
								 const std::string& filename, bool focus ) {
	auto title = i18n( "design_live_preview_colon", "Design Live Preview:" ) + " " + filename;
	auto [tab, _] = getSplitter()->createWidgetInTabWidget( tabWidget, preview, title, focus );
	tab->setIcon( findIcon( "filetype-xml" ) );
	tab->setTooltipText( title );
	registerUnlockedCommands( *preview );
	return tab;
}

void App::forEachDesignPreview( const std::function<void( UIDesignPreviewTab* )>& run ) {
	if ( mSplitter )
		mSplitter->forEachWidgetClass( UIDesignPreviewTab::ClassName, [&run]( UIWidget* widget ) {
			run( static_cast<UIDesignPreviewTab*>( widget ) );
		} );
}

void App::createInSideTabWidget( const std::function<void( UITabWidget* )>& create ) {
	const auto& tabWidgets = mSplitter->getTabWidgets();
	const bool split = tabWidgets.size() == 1;
	if ( split )
		mSplitter->split( SplitDirection::Right, mSplitter->getCurWidget(), false );
	auto* tabWidget = tabWidgets.size() >= 2 ? tabWidgets[1] : mSplitter->getCurTabWidget();
	create( tabWidget );
	if ( split )
		mSplitter->removeUnusedTab( tabWidget );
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

	editor->addKeyBinds( mKeybindingsController->getLocalKeybindings() );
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
			mSplitter->keepTab( tab );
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
			mSplitter->keepTab( tab );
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
		if ( savedPath == mKeybindingsController->getPath() ||
			 std::filesystem::equivalent( nativePath( savedPath ),
										  nativePath( mKeybindingsController->getPath() ),
										  pathError ) ) {
			mKeybindingsController->reload();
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
				bool previewed = false;
				forEachDesignPreview( [&previewed, doc]( auto* preview ) {
					previewed = previewed || preview->usesDocument( *doc );
				} );
				if ( previewed && !doc->isDirty() ) {
					// The preview shows the edits of other tools without asking: it reloads its
					// sources. Ask only if it couldn't, as when the user started typing meanwhile.
					const auto hash = String::hash( "OnPreviewedDocumentDirtyOnFileSystem" );
					editor->removeActionsByTag( hash );
					editor->runOnMainThread(
						[this, editor] {
							if ( editor->getDocument().isDirtyOnFileSystem() )
								createDocDirtyAlert( editor );
						},
						Seconds( 1.f ), hash );
				} else if ( !mConfig.editor.autoReloadOnDiskChange || doc->isDirty() ) {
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
	editor->getKeyBindings().addKeybindsStringUnordered(
		mKeybindingsController->getEditorKeybindings() );
	editor->getMouseBindings().reset();
	editor->getMouseBindings().addMousebindsString( mKeybindingsController->getMousebindings() );

	editor->on( Event::OnClose, [this, editor]( auto ) {
		if ( SceneManager::existsSingleton() && !SceneManager::instance()->isShuttingDown() &&
			 editor->hasClass( NOT_UNIQUE_FILENAME ) )
			updateNonUniqueTabTitles();
	} );

	editor->on( Event::OnDocumentClosed, [this, editor]( const Event* event ) {
		if ( !sInstance )
			return;
		const DocEvent* docEvent = static_cast<const DocEvent*>( event );
		std::string dir( FileSystem::fileRemoveFileName( docEvent->getDoc()->getFilePath() ) );
		if ( dir.empty() )
			return;
		rememberClosedDocumentState( editor );
		// Browsing files must not fill the list of closed tabs.
		if ( !editor->hasClass( UICodeEditorSplitter::PreviewReplacedClass ) ) {
			mRecentClosedFiles.push( docEvent->getDoc()->getFilePath() );
			mSettings->updatedReopenClosedFileState();
		}
		Lock l( mWatchesLock );
		auto itWatch = mFilesFolderWatches.find( dir );
		if ( mFileWatcher && itWatch != mFilesFolderWatches.end() ) {
			if ( !mDirTree || !mDirTree->isDirInTree( dir ) )
				mFileWatcher->removeWatch( itWatch->second );
			mFilesFolderWatches.erase( itWatch );
		}
	} );

	editor->on( Event::OnDocumentMoved, [this]( const Event* event ) {
		if ( !sInstance )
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
					auto editor = static_cast<UICodeEditor*>( client );
					createInSideTabWidget( [this, editor]( UITabWidget* tabWidget ) {
						const auto& path = editor->getDocument().getFilePath();
						createMarkdownPreview( tabWidget, path, path, editor );
					} );
				} );
		} else if ( ext == "xml" ) {
			editor->getDocument().setCommand(
				"show-design-preview", [this]( TextDocument::Client* client ) {
					auto editor = static_cast<UICodeEditor*>( client );
					createInSideTabWidget( [this, editor]( UITabWidget* tabWidget ) {
						createDesignPreview( tabWidget, editor );
					} );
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
			} else if ( ext == "xml" && UIDesignPreviewTab::isLayout( editor->getDocument() ) ) {
				menu->addSeparator();
				menu->add( i18n( "show_design_preview", "Show Design Live Preview" ),
						   findIcon( "filetype-xml" ), getKeybind( "show-design-preview" ) )
					->setId( "show-design-preview" );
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

} // namespace ecode
