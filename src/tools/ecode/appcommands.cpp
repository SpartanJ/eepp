#include "ecode.hpp"
#include "keybindingscontroller.hpp"
#include "settingsactions.hpp"
#include "settingsmenu.hpp"
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/window/input.hpp>

namespace ecode {

void App::registerUnlockedCommandsOn( const CommandRegistrar& registrar ) {
	registrar.setCommand( "keybindings", [this] { openSettings( "general.keybindings" ); } );
	registrar.setCommand( "keybindings-file",
						  [this] { loadFileFromPath( mKeybindingsController->getPath() ); } );
	registrar.setCommand( "close-folder", [this] { closeFolder(); } );
	registrar.setCommand( "debug-draw-boxes-toggle", [this] { debugDrawBoxesToggle(); } );
	registrar.setCommand( "debug-draw-highlight-toggle", [this] { debugDrawHighlightToggle(); } );
	registrar.setCommand( "debug-draw-debug-data", [this] { debugDrawData(); } );
	registrar.setCommand( "debug-widget-tree-view", [this] { createWidgetInspector(); } );
	registrar.setCommand( "menu-toggle", [this] { toggleSettingsMenu(); } );
	registrar.setCommand( "open-settings", [this] { openSettings(); } );
	registrar.setCommand( "open-document-settings", [this] { openSettings( "editor.document" ); } );
	registrar.setCommand( "open-terminal-settings", [this] { openSettings( "terminal.*" ); } );
	registrar.setCommand( "open-project-settings", [this] { openProjectSettings(); } );
	registrar.setCommand( "switch-side-panel", [this] { switchSidePanel(); } );
	registrar.setCommand( "download-file-web", [this] { downloadFileWebDialog(); } );
	registrar.setCommand( "move-panel-left", [this] { panelPosition( PanelPosition::Left ); } );
	registrar.setCommand( "move-panel-right", [this] { panelPosition( PanelPosition::Right ); } );
	registrar.setCommand( "create-new-terminal",
						  [this] { mTerminalManager->createTerminalInSplitter(); } );
	registrar.setCommand( "terminal-split-right", [this] {
		mTerminalManager->createTerminalSplit( SplitDirection::Right );
	} );
	registrar.setCommand( "terminal-split-bottom", [this] {
		mTerminalManager->createTerminalSplit( SplitDirection::Bottom );
	} );
	registrar.setCommand( "terminal-split-left", [this] {
		mTerminalManager->createTerminalSplit( SplitDirection::Left );
	} );
	registrar.setCommand( "terminal-split-top", [this] {
		mTerminalManager->createTerminalSplit( SplitDirection::Top );
	} );
	registrar.setCommand( "reopen-closed-tab", [this] { reopenClosedTab(); } );
	registrar.setCommand( "plugin-manager-open", [this] { createPluginManagerUI(); } );
	registrar.setCommand( "close-app", [this] { closeApp(); } );
	registrar.setCommand( "fullscreen-toggle", [this]() { fullscreenToggle(); } );
	registrar.setCommand( "open-file", [this] { openFileDialog(); } );
	registrar.setCommand( "open-folder", [this] { openFolderDialog(); } );
	registrar.setCommand( "new-folder-in-project", [this] { newFolderInProject(); } );
	registrar.setCommand( "new-folder-in-current-directory",
						  [this] { newFolderInCurrentDirectory(); } );
	registrar.setCommand( "console-toggle", [this] { consoleToggle(); } );
	registrar.setCommand( "find-replace", [this] { showFindView(); } );
	registrar.setCommand( "open-global-search", [this] { showGlobalSearch( false ); } );
	registrar.setCommand( "toggle-status-global-search-bar",
						  [this] { mGlobalSearchController->toggleGlobalSearchBar(); } );
	registrar.setCommand( "toggle-status-build-output",
						  [this] { mStatusBuildOutputController->toggle(); } );
	registrar.setCommand( "toggle-status-app-output",
						  [this] { mStatusAppOutputController->toggle(); } );
	registrar.setCommand( "toggle-status-terminal",
						  [this] { mStatusTerminalController->toggle(); } );
	registrar.setCommand( "open-locatebar", [this] { mUniversalLocator->showLocateBar(); } );
	registrar.setCommand( "open-locatebar-glob-search",
						  [this] { mUniversalLocator->showLocateBar( true ); } );
	registrar.setCommand( "toggle-status-locate-bar",
						  [this] { mUniversalLocator->toggleLocateBar(); } );
	registrar.setCommand( "open-command-palette",
						  [this] { mUniversalLocator->showCommandPalette(); } );
	registrar.setCommand( "show-open-documents",
						  [this] { mUniversalLocator->showOpenDocuments(); } );
	registrar.setCommand( "project-build-start", [this] {
		if ( mProjectBuildManager && mStatusBuildOutputController ) {
			if ( mProjectBuildManager->isBuilding() ) {
				mProjectBuildManager->cancelBuild();
			}
			mProjectBuildManager->buildCurrentConfig( mStatusBuildOutputController.get() );
		}
	} );
	registrar.setCommand( "project-build-start-cancel", [this] {
		if ( mProjectBuildManager && mStatusBuildOutputController ) {
			if ( mProjectBuildManager->isBuilding() ) {
				mProjectBuildManager->cancelBuild();
			} else {
				mProjectBuildManager->buildCurrentConfig( mStatusBuildOutputController.get() );
			}
		}
	} );
	registrar.setCommand( "project-build-cancel", [this] {
		if ( mProjectBuildManager && mProjectBuildManager->isBuilding() ) {
			mProjectBuildManager->cancelBuild();
		}
	} );
	registrar.setCommand( "project-build-clean", [this] {
		if ( mProjectBuildManager && mStatusBuildOutputController )
			mProjectBuildManager->cleanCurrentConfig( mStatusBuildOutputController.get() );
	} );
	registrar.setCommand( "project-run-executable", [this] {
		if ( mProjectBuildManager && mStatusAppOutputController )
			mProjectBuildManager->runCurrentConfig( mStatusAppOutputController.get(), false );
	} );
	registrar.setCommand( "project-build-and-run", [this] {
		if ( mProjectBuildManager && mStatusAppOutputController )
			mProjectBuildManager->runCurrentConfig( mStatusAppOutputController.get(), true,
													mStatusBuildOutputController.get() );
	} );
	registrar.setCommand( "project-stop-executable", [this] {
		if ( mProjectBuildManager && mProjectBuildManager->isRunningApp() )
			mProjectBuildManager->cancelRun();
	} );
	registrar.setCommand( "show-folder-treeview-tab", [this] { showFolderTreeViewTab(); } );
	registrar.setCommand( "show-build-tab", [this] { showBuildTab(); } );
	registrar.setCommand( "open-workspace-symbol-search",
						  [this] { mUniversalLocator->showWorkspaceSymbol(); } );
	registrar.setCommand( "open-document-symbol-search",
						  [this] { mUniversalLocator->showDocumentSymbol(); } );
	registrar.setCommand( "check-for-updates", [this] { mSettingsActions->checkForUpdates(); } );
	registrar.setCommand( "about-ecode", [this] { mSettingsActions->aboutEcode(); } );
	registrar.setCommand( "offline-manual", [this] { openOfflineManual(); } );
	registrar.setCommand( "ecode-source", [this] { mSettingsActions->ecodeSource(); } );
	registrar.setCommand( "take-screenshot", [this] { takeScreenshot(); } );
	registrar.setCommand( "show-side-panel", [this] { switchSidePanel(); } );
	registrar.setCommand( "toggle-status-bar", [this] { switchStatusBar(); } );
	registrar.setCommand( "toggle-menu-bar", [this] { switchMenuBar(); } );
	registrar.setCommand( "zen-mode", [this] { setZenMode( !mZenMode ); } );
	registrar.setCommand( "sans-serif-font",
						  [this] { openFontDialog( mConfig.ui.sansSerifFont, false ); } );
	registrar.setCommand( "editor-font",
						  [this] { openFontDialog( mConfig.ui.monospaceFont, true ); } );
	registrar.setCommand( "terminal-font",
						  [this] { openFontDialog( mConfig.ui.terminalFont, true, true ); } );
	registrar.setCommand( "fallback-font", [this] {
		openFontDialog(
			mConfig.ui.fallbackFont, false, false,
			[this] {
				UIMessageBox::New( UIMessageBox::OK,
								   i18n( "new_fallback_font_requires_restart",
										 "New fallback font has been set. Application must be "
										 "restarted in order to see the changes." ) )
					->showWhenReady();
			},
			false );
	} );
	registrar.setCommand( "tree-view-configure-ignore-files",
						  [this] { treeViewConfigureIgnoreFiles(); } );
	registrar.setCommand( "check-languages-health", [this] { checkLanguagesHealth(); } );
	registrar.setCommand( "configure-terminal-shell",
						  [this] { openSettings( "terminal.behavior" ); } );
	registrar.setCommand( "configure-terminal-scrollback", [this] {
		if ( mTerminalManager )
			mTerminalManager->configureTerminalScrollback();
	} );
	registrar.setCommand( "configure-terminal-working-dir",
						  [this] { openSettings( "terminal.behavior" ); } );
	registrar.setCommand( "check-for-updates",
						  [this] { mSettingsActions->checkForUpdates( false ); } );
	registrar.setCommand( "create-new-window", [this] { openInNewWindow(); } );
	registrar.setCommand( "create-new-welcome-tab", [this] { createWelcomeTab(); } );

	mSplitter->registerSplitterCommands( registrar );

	// Overwrite it
	registrar.setCommand( "create-new", [this] { getSplitter()->createEditorInNewTab(); } );

	registrar.setCommand( "next-tab", [this] {
		UITabWidget* tabWidget =
			getSplitter()->tabWidgetFromWidget( getSplitter()->getCurWidget() );
		if ( tabWidget ) {
			tabWidget->setTabJumpMode( mConfig.editor.tabJumpMode );
			tabWidget->setEnableTabSwitcher( mConfig.editor.tabSwitcher );
			std::vector<Keycode> triggerCodes;
			auto kb = getKeybind( "next-tab" );
			if ( !kb.empty() ) {
				auto shortcut =
					KeyBindings::toShortcut( mWindow->getInput(), getKeybind( "next-tab" ) );
				if ( !shortcut.empty() ) {
					if ( shortcut.mod & KeyMod::getDefaultModifier() ) {
						triggerCodes =
							KeyMod::getKeyCodesFromModifier( KeyMod::getDefaultModifier() );
					}
				}
			}
			tabWidget->focusNextTab( triggerCodes );
		}
	} );

	registrar.setCommand( "previous-tab", [this] {
		UITabWidget* tabWidget =
			getSplitter()->tabWidgetFromWidget( getSplitter()->getCurWidget() );
		if ( tabWidget ) {
			tabWidget->setTabJumpMode( mConfig.editor.tabJumpMode );
			tabWidget->setEnableTabSwitcher( mConfig.editor.tabSwitcher );
			std::vector<Keycode> triggerCodes;
			auto kb = getKeybind( "next-tab" );
			if ( !kb.empty() ) {
				auto shortcut =
					KeyBindings::toShortcut( mWindow->getInput(), getKeybind( "next-tab" ) );
				if ( !shortcut.empty() ) {
					if ( shortcut.mod & KeyMod::getDefaultModifier() ) {
						triggerCodes =
							KeyMod::getKeyCodesFromModifier( KeyMod::getDefaultModifier() );
					}
				}
			}
			tabWidget->focusPreviousTab( triggerCodes );
		}
	} );

	registrar.setCommand( "reset-global-file-associations", [this] {
		mConfig.languagesExtensions.priorities.clear();
		saveConfig();
		mNotificationCenter->addNotification( i18n( "global_file_associations_has_been_reset",
													"Global file associations has been reset" ) );
	} );

	registrar.setCommand( "reset-project-file-associations", [this] {
		if ( !mCurrentProject.empty() && mCurrentProject != getPlaygroundPath() ) {
			mProjectDocConfig.languagesExtensions.priorities.clear();
			saveProject();
			mNotificationCenter->addNotification(
				i18n( "project_file_associations_has_been_reset",
					  "Project file associations has been reset" ) );
		} else {
			mNotificationCenter->addNotification(
				i18n( "no_project_loaded", "No project loaded" ) );
		}
	} );

	registrar.setCommand( "maximize-tab-widget", [this] { maximizeTabWidget(); } );

	registrar.setCommand( "restore-maximized-tab-widget", [this] { restoreMaximizedTabWidget(); } );

	registrar.setCommand( "reset-panel-layout", [this] {
		resetPanelsPartitions();
		mNotificationCenter->addNotification(
			i18n( "panels_partitions_has_been_reset", "Panels partitions has been reset" ) );
	} );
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

} // namespace ecode
