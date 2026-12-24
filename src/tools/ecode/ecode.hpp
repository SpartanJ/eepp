#ifndef ECODE_HPP
#define ECODE_HPP

#include "appconfig.hpp"
#include "docsearchcontroller.hpp"
#include "featureshealth.hpp"
#include "filesystemlistener.hpp"
#include "globalsearchcontroller.hpp"
#include "notificationcenter.hpp"
#include "plugins/plugincontextprovider.hpp"
#include "plugins/pluginmanager.hpp"
#include "projectbuild.hpp"
#include "projectdirectorytree.hpp"
#include "settingsactions.hpp"
#include "statusappoutputcontroller.hpp"
#include "statusbuildoutputcontroller.hpp"
#include "statusterminalcontroller.hpp"
#include "terminalmanager.hpp"
#include "uistatusbar.hpp"
#include "universallocator.hpp"
#include <array>
#include <eepp/core/string.hpp>
#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/math/size.hpp>
#include <eepp/scene/mainthreadlifetime.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/ipc.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/mutex.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/system/time.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/doc/syntaxcolorscheme.hpp>
#include <eepp/ui/doc/textposition.hpp>
#include <eepp/ui/doc/textrange.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/models/filesystemmodel.hpp>
#include <eepp/ui/splitdirection.hpp>
#include <eepp/ui/tools/keybindingsconfig.hpp>
#include <eepp/ui/tools/uicodeeditorsplitter.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uinodelink.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/window/idlewaiter.hpp>
#include <eepp/window/keycodes.hpp>
#include <efsw/efsw.hpp>
#include <eterm/ui/uiterminal.hpp>
#include <stack>

namespace EE::Scene {

class KeyEvent;
class Node;

} // namespace EE::Scene

namespace EE::System {

class FileInfo;
class LogFileFamily;

} // namespace EE::System

namespace EE::UI {

class UICodeEditor;
class UIConsole;
class UIFileDialog;
class UILayout;
class UILinearLayout;
class UIMenuBar;
class UISceneNode;
class UISplitter;
class UITab;
class UITextView;
class UIWidget;
class UIWindow;

} // namespace EE::UI

namespace EE::UI::Doc {

class TextDocument;

} // namespace EE::UI::Doc

namespace EE::UI::Tools {

class UIDiffView;

} // namespace EE::UI::Tools

namespace EE::Window {

class Window;

} // namespace EE::Window

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Math;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Tools;
using namespace EE::Window;
using namespace eterm::UI;

namespace ecode {

class AutoCompletePlugin;
class LinterPlugin;
class FormatterPlugin;
class DateTimeController;
class FontPickerController;
class SettingsMenu;
class SettingsPanel;
class UITreeViewFS;
class StatusDebuggerController;
class UIRightPanel;

class App : public UICodeEditorSplitter::Client, public PluginContextProvider {
  public:
	static App* instance();

	explicit App( const size_t& jobs = 0, const std::vector<std::string>& args = {} );

	~App();

	struct InitParameters {
		LogLevel logLevel{ LogLevel::Info };
		std::vector<std::string> files;
		Float pidelDensity{ 0.f };
		std::string colorScheme;
		std::string css;
		std::string fileToOpen;
		std::string language;
		std::string profile;
		bool terminal{ false };
		bool frameBuffer{ false };
		bool benchmarkMode{ false };
		bool stdOutLogs{ false };
		bool disableFileLogs{ false };
		bool openClean{ false };
		bool zenMode{ false };
		bool incognito{ false };
		bool prematureExit{ false };
		bool disablePlugins{ false };
		bool redirectToFirstInstance{ false };
		bool diff{ false };
		bool readOnly{ false };
	};

	void init( InitParameters& params, LogFileFamily& logFileFamily );

	void createWidgetInspector();

	void setAppTitle( const std::string& title ) override;

	UIFileDialog* openFileDialog( bool registerEvents = true );

	std::string getDefaultFileDialogFolder() const override;

	std::string getDefaultScreenshotPath() const;

	void openFolderDialog();

	void openFontDialog( std::string& fontPath, bool loadingMonoFont, bool terminalFont = false,
						 std::function<void()> onFinish = {}, bool pickFontSize = true );

	void updateInputFonts();

	void downloadFileWeb( const std::string& url );

	UIFileDialog* saveFileDialog( UICodeEditor* editor, bool focusOnClose = true );

	void closeApp();

	void mainLoop();

	void runCommand( const std::string& command ) override;

	bool commandExists( const std::string& command ) const override;

	bool loadConfig( const LogLevel& logLevel, const Sizeu& displaySize, bool sync, bool stdOutLogs,
					 bool disableFileLogs, LogFileFamily& logFileFamily );

	void applyLogRotationConfig();

	void saveConfig();

	std::string getKeybind( const std::string& command ) override;

	std::vector<std::string> getUnlockedCommands();

	void saveAll( bool includeBuffers = true );

	ProjectDirectoryTree* getDirTree() const override;

	std::shared_ptr<ThreadPool> getThreadPool() const;

	void openFileFromPath( const std::string& path );

	bool loadFileFromPath( std::string path, bool inNewTab = true,
						   UICodeEditor* codeEditor = nullptr,
						   std::function<void( UICodeEditor*, const std::string& )> onLoaded =
							   std::function<void( UICodeEditor*, const std::string& )>(),
						   FileOpenMode mode = FileOpenMode::Default ) override;

	void hideGlobalSearchBar() override;

	void hideSearchBar() override;

	void hideLocateBar() override;

	bool isDirTreeReady() const override;

	NotificationCenter* getNotificationCenter() const override;

	void fullscreenToggle();

	void takeScreenshot();

	void downloadFileWebDialog();

	void showGlobalSearch( bool searchAndReplace, std::optional<std::string> pathFilters = {} ) override;

	void showFindView();

	void toggleHiddenFiles();

	void newFile( const FileInfo& file );

	void newFolder( const FileInfo& file );

	void newFolderInProject();

	void newFolderInCurrentDirectory();

	void consoleToggle();

	String i18n( const std::string& key, const String& def ) override;

	UICodeEditorSplitter* getSplitter() const override { return mSplitter; }

	TerminalConfig& termConfig() override { return mConfig.term; }

	const std::string& resPath() const { return mResPath; }

	Font* getTerminalFont() const override { return mTerminalFont; }

	Font* getFontMono() const override { return mFontMono; }

	Font* getFallbackFont() const override { return mFallbackFont; }

	const Float& getDisplayDPI() const override { return mDisplayDPI; }

	const std::string& getCurrentProject() const override { return mCurrentProject; }

	std::string getCurrentWorkingDir() const override;

	std::string getCurrentFileDir() const override;

	DrawablePtr findIcon( const std::string& name ) override;

	DrawablePtr findIcon( const std::string& name, const size_t iconSize ) override;

	const KeyBindings::ShortcutMap& getRealDefaultKeybindings();

	KeyBindings::ShortcutMap getDefaultKeybindings();

	KeyBindings::ShortcutMap getLocalKeybindings();

	std::map<std::string, std::string> getMigrateKeybindings();

	std::unordered_map<std::string, std::string>
	getDefaultSearchKeybindings( const std::string& context );

	void switchSidePanel();

	void panelPosition( const PanelPosition& panelPosition );

	UniversalLocator* getUniversalLocator() const override { return mUniversalLocator.get(); }

	TerminalManager* getTerminalManager() const override { return mTerminalManager.get(); }

	UISceneNode* uiSceneNode() const { return mUISceneNode; }

	void reopenClosedTab();

	void createPluginManagerUI();

	void debugDrawHighlightToggle();

	void debugDrawBoxesToggle();

	void debugDrawData();

	void toggleSidePanel();

	UIMainLayout* getMainLayout() const override { return mMainLayout; }

	UIMessageBox* errorMsgBox( const String& msg ) override;

	UIMessageBox* fileAlreadyExistsMsgBox();

	void toggleSettingsMenu();

	void openSettings( const std::string& category = {} );

	void openProjectSettings();

	UIStatusBar* getStatusBar() const override { return mStatusBar; }

	void showFolderTreeViewTab();

	void showBuildTab();

	SettingsMenu* getSettingsMenu() const { return mSettings.get(); }

	template <typename T> void registerUnlockedCommands( T& t ) {
		t.setCommand( "keybindings", [this] { openSettings( "general.keybindings" ); } );
		t.setCommand( "keybindings-file", [this] { loadFileFromPath( mKeybindingsPath ); } );
		t.setCommand( "close-folder", [this] { closeFolder(); } );
		t.setCommand( "debug-draw-boxes-toggle", [this] { debugDrawBoxesToggle(); } );
		t.setCommand( "debug-draw-highlight-toggle", [this] { debugDrawHighlightToggle(); } );
		t.setCommand( "debug-draw-debug-data", [this] { debugDrawData(); } );
		t.setCommand( "debug-widget-tree-view", [this] { createWidgetInspector(); } );
		t.setCommand( "menu-toggle", [this] { toggleSettingsMenu(); } );
		t.setCommand( "open-settings", [this] { openSettings(); } );
		t.setCommand( "open-document-settings", [this] { openSettings( "editor.document" ); } );
		t.setCommand( "open-terminal-settings", [this] { openSettings( "terminal.*" ); } );
		t.setCommand( "open-project-settings", [this] { openProjectSettings(); } );
		t.setCommand( "switch-side-panel", [this] { switchSidePanel(); } );
		t.setCommand( "download-file-web", [this] { downloadFileWebDialog(); } );
		t.setCommand( "move-panel-left", [this] { panelPosition( PanelPosition::Left ); } );
		t.setCommand( "move-panel-right", [this] { panelPosition( PanelPosition::Right ); } );
		t.setCommand( "create-new-terminal",
					  [this] { mTerminalManager->createTerminalInSplitter(); } );
		t.setCommand( "terminal-split-right",
					  [this] { mTerminalManager->createTerminalSplit( SplitDirection::Right ); } );
		t.setCommand( "terminal-split-bottom",
					  [this] { mTerminalManager->createTerminalSplit( SplitDirection::Bottom ); } );
		t.setCommand( "terminal-split-left",
					  [this] { mTerminalManager->createTerminalSplit( SplitDirection::Left ); } );
		t.setCommand( "terminal-split-top",
					  [this] { mTerminalManager->createTerminalSplit( SplitDirection::Top ); } );
		t.setCommand( "reopen-closed-tab", [this] { reopenClosedTab(); } );
		t.setCommand( "plugin-manager-open", [this] { createPluginManagerUI(); } );
		t.setCommand( "close-app", [this] { closeApp(); } );
		t.setCommand( "fullscreen-toggle", [this]() { fullscreenToggle(); } );
		t.setCommand( "open-file", [this] { openFileDialog(); } );
		t.setCommand( "open-folder", [this] { openFolderDialog(); } );
		t.setCommand( "new-folder-in-project", [this] { newFolderInProject(); } );
		t.setCommand( "new-folder-in-current-directory", [this] { newFolderInCurrentDirectory(); } );
		t.setCommand( "console-toggle", [this] { consoleToggle(); } );
		t.setCommand( "find-replace", [this] { showFindView(); } );
		t.setCommand( "open-global-search", [this] { showGlobalSearch( false ); } );
		t.setCommand( "toggle-status-global-search-bar",
					  [this] { mGlobalSearchController->toggleGlobalSearchBar(); } );
		t.setCommand( "toggle-status-build-output",
					  [this] { mStatusBuildOutputController->toggle(); } );
		t.setCommand( "toggle-status-app-output",
					  [this] { mStatusAppOutputController->toggle(); } );
		t.setCommand( "toggle-status-terminal", [this] { mStatusTerminalController->toggle(); } );
		t.setCommand( "open-locatebar", [this] { mUniversalLocator->showLocateBar(); } );
		t.setCommand( "open-locatebar-glob-search",
					  [this] { mUniversalLocator->showLocateBar( true ); } );
		t.setCommand( "toggle-status-locate-bar",
					  [this] { mUniversalLocator->toggleLocateBar(); } );
		t.setCommand( "open-command-palette", [this] { mUniversalLocator->showCommandPalette(); } );
		t.setCommand( "show-open-documents", [this] { mUniversalLocator->showOpenDocuments(); } );
		t.setCommand( "project-build-start", [this] {
			if ( mProjectBuildManager && mStatusBuildOutputController ) {
				if ( mProjectBuildManager->isBuilding() ) {
					mProjectBuildManager->cancelBuild();
				}
				mProjectBuildManager->buildCurrentConfig( mStatusBuildOutputController.get() );
			}
		} );
		t.setCommand( "project-build-start-cancel", [this] {
			if ( mProjectBuildManager && mStatusBuildOutputController ) {
				if ( mProjectBuildManager->isBuilding() ) {
					mProjectBuildManager->cancelBuild();
				} else {
					mProjectBuildManager->buildCurrentConfig( mStatusBuildOutputController.get() );
				}
			}
		} );
		t.setCommand( "project-build-cancel", [this] {
			if ( mProjectBuildManager && mProjectBuildManager->isBuilding() ) {
				mProjectBuildManager->cancelBuild();
			}
		} );
		t.setCommand( "project-build-clean", [this] {
			if ( mProjectBuildManager && mStatusBuildOutputController )
				mProjectBuildManager->cleanCurrentConfig( mStatusBuildOutputController.get() );
		} );
		t.setCommand( "project-run-executable", [this] {
			if ( mProjectBuildManager && mStatusAppOutputController )
				mProjectBuildManager->runCurrentConfig( mStatusAppOutputController.get(), false );
		} );
		t.setCommand( "project-build-and-run", [this] {
			if ( mProjectBuildManager && mStatusAppOutputController )
				mProjectBuildManager->runCurrentConfig( mStatusAppOutputController.get(), true,
														mStatusBuildOutputController.get() );
		} );
		t.setCommand( "project-stop-executable", [this] {
			if ( mProjectBuildManager && mProjectBuildManager->isRunningApp() )
				mProjectBuildManager->cancelRun();
		} );
		t.setCommand( "show-folder-treeview-tab", [this] { showFolderTreeViewTab(); } );
		t.setCommand( "show-build-tab", [this] { showBuildTab(); } );
		t.setCommand( "open-workspace-symbol-search",
					  [this] { mUniversalLocator->showWorkspaceSymbol(); } );
		t.setCommand( "open-document-symbol-search",
					  [this] { mUniversalLocator->showDocumentSymbol(); } );
		t.setCommand( "check-for-updates", [this] { mSettingsActions->checkForUpdates(); } );
		t.setCommand( "about-ecode", [this] { mSettingsActions->aboutEcode(); } );
		t.setCommand( "offline-manual", [this] { openOfflineManual(); } );
		t.setCommand( "ecode-source", [this] { mSettingsActions->ecodeSource(); } );
		t.setCommand( "take-screenshot", [this] { takeScreenshot(); } );
		t.setCommand( "show-side-panel", [this] { switchSidePanel(); } );
		t.setCommand( "toggle-status-bar", [this] { switchStatusBar(); } );
		t.setCommand( "toggle-menu-bar", [this] { switchMenuBar(); } );
		t.setCommand( "zen-mode", [this] { setZenMode( !mZenMode ); } );
		t.setCommand( "sans-serif-font",
					  [this] { openFontDialog( mConfig.ui.sansSerifFont, false ); } );
		t.setCommand( "editor-font", [this] { openFontDialog( mConfig.ui.monospaceFont, true ); } );
		t.setCommand( "terminal-font",
					  [this] { openFontDialog( mConfig.ui.terminalFont, true, true ); } );
		t.setCommand( "fallback-font", [this] {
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
		t.setCommand( "tree-view-configure-ignore-files",
					  [this] { treeViewConfigureIgnoreFiles(); } );
		t.setCommand( "check-languages-health", [this] { checkLanguagesHealth(); } );
		t.setCommand( "configure-terminal-shell", [this] { openSettings( "terminal.behavior" ); } );
		t.setCommand( "configure-terminal-scrollback", [this] {
			if ( mTerminalManager )
				mTerminalManager->configureTerminalScrollback();
		} );
		t.setCommand( "configure-terminal-working-dir",
					  [this] { openSettings( "terminal.behavior" ); } );
		t.setCommand( "check-for-updates", [this] { mSettingsActions->checkForUpdates( false ); } );
		t.setCommand( "create-new-window", [this] { openInNewWindow(); } );
		t.setCommand( "create-new-welcome-tab", [this] { createWelcomeTab(); } );

		mSplitter->registerSplitterCommands( t );

		// Overwrite it
		t.setCommand( "create-new", [this] { getSplitter()->createEditorInNewTab(); } );

		t.setCommand( "next-tab", [this] {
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

		t.setCommand( "previous-tab", [this] {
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

		t.setCommand( "reset-global-file-associations", [this] {
			mConfig.languagesExtensions.priorities.clear();
			saveConfig();
			mNotificationCenter->addNotification(
				i18n( "global_file_associations_has_been_reset",
					  "Global file associations has been reset" ) );
		} );

		t.setCommand( "reset-project-file-associations", [this] {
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

		t.setCommand( "maximize-tab-widget", [this] { maximizeTabWidget(); } );

		t.setCommand( "restore-maximized-tab-widget", [this] { restoreMaximizedTabWidget(); } );

		t.setCommand( "reset-panel-layout", [this] {
			resetPanelsPartitions();
			mNotificationCenter->addNotification(
				i18n( "panels_partitions_has_been_reset", "Panels partitions has been reset" ) );
		} );
	}

	void resetPanelsPartitions();

	void maximizeTabWidget();

	void restoreMaximizedTabWidget();

	PluginManager* getPluginManager() const;

	void
	loadFileFromPathOrFocus( const std::string& path, bool inNewTab = true,
							 UICodeEditor* codeEditor = nullptr,
							 std::function<void( UICodeEditor*, const std::string& )> onLoaded =
								 std::function<void( UICodeEditor*, const std::string& )>(),
							 FileOpenMode mode = FileOpenMode::Default );

	void focusOrLoadFile( const std::string& path, const TextRange& range = {},
						  bool searchInSameContext = true ) override;

	UISceneNode* getUISceneNode() const override { return mUISceneNode; }

	void updateRecentFiles();

	void updateRecentFolders();

	void updateRecentButtons();

	const CodeEditorConfig& getCodeEditorConfig() const;

	AppConfig& getConfig() override;

	const AppConfig& getConfig() const;

	void updateDocInfo( TextDocument& doc );

	std::vector<std::pair<String::StringBaseType, String::StringBaseType>>
	makeAutoClosePairs( const std::string& strPairs );

	ProjectConfig& getProjectConfig();

	const std::string& getWindowTitle() const override;

	void setFocusEditorOnClose( UIMessageBox* msgBox );

	void setUIColorScheme( const ColorSchemeExtPreference& colorScheme );

	void setUIColorSchemeFromUserInteraction( const ColorSchemeExtPreference& colorSchemeExt );

	ColorSchemeExtPreference getUIColorScheme() const;

	EE::Window::Window* getWindow() const override;

	UITextView* getDocInfo() const;

	UITreeViewFS* getProjectTreeView() const override;

	void loadCurrentDirectory();

	GlobalSearchController* getGlobalSearchController() const override;

	const std::shared_ptr<FileSystemModel>& getFileSystemModel() const;

	void renameFile( const FileInfo& file );

	void openAllFilesInFolder( const FileInfo& folder );

	UIMessageBox* newInputMsgBox( const String& title, const String& msg );

	std::string getNewFilePath( const FileInfo& file, UIMessageBox* msgBox, bool keepDir = true );

	const std::stack<std::string>& getRecentClosedFiles() const;

	void refreshFolderView();

	bool isFileVisibleInTreeView( const std::string& filePath );

	void treeViewConfigureIgnoreFiles();

	void loadFileSystemMatcher( const std::string& folderPath );

	void checkLanguagesHealth();

	void loadFileDelayed();

	const std::vector<std::string>& getRecentFolders() const { return mRecentFolders; };

	const std::vector<std::string>& getRecentFiles() const { return mRecentFiles; };

	const std::string& getThemesPath() const;

	std::vector<std::string> getUIThemes() const;

	const std::string& geti18nPath() const;

	std::string getThemePath() const;

	std::string getThemePath( const std::string& theme ) const;

	std::string getDefaultThemePath() const;

	void setTheme( const std::string& path );

	void loadImageFromMedium( const std::string& path, bool isMemory, bool forcePreview = false,
							  bool forceTab = false ) override;

	void loadImageFromPath( const std::string& path ) override;

	void loadImageFromMemory( const std::string& content );

	void loadAudioFromPath( const std::string& path, bool autoPlay = true );

	UITab* createMarkdownPreview( UITabWidget* tabWidget, const std::string& path,
								  const std::string& sourcePath, UICodeEditor* editor = nullptr,
								  bool focus = true );

	void bindMarkdownPreviewSources();

	void openOfflineManual();

	void refreshOfflineManualAppearance();

	void loadDiffFromPath( const std::string& path ) override;

	void loadDiffFromPaths( const std::string& oldPath, const std::string& newPath ) override;

	void loadDiffFromMemory( const std::string& content, const std::string& originalFilePath = "",
							 const std::string& oldFilePath = "", const std::string& repoPath = "",
							 bool interactiveFileHeaders = false ) override;

	void loadDiffFromStrings( const std::string& str, const std::string& otherStr );
	void configureDiffView( UIDiffView* diffView );

	void createAndShowRecentFolderPopUpMenu( Node* recentFoldersBut );

	void createAndShowRecentFilesPopUpMenu( Node* recentFilesBut );

	UISplitter* getMainSplitter() const override;

	UIRightPanel* getRightPanel() const override;

	StatusDebuggerController* getStatusDebuggerController() const override;

	StatusTerminalController* getStatusTerminalController() const override;

	void hideStatusTerminal();

	void hideStatusBuildOutput();

	void hideStatusAppOutput();

	StatusBuildOutputController* getStatusBuildOutputController() const override;

	StatusAppOutputController* getStatusAppOutputController() const override;

	void switchStatusBar();

	void showStatusBar( bool show );

	void switchMenuBar();

	void setZenMode( bool enabled );

	bool isZenMode() const { return mZenMode; }

	ProjectBuildManager* getProjectBuildManager() const override;

	UITabWidget* getSidePanel() const override;

	void restoreSidePanelTabPosition( UITab* tab ) override;

	void saveSidePanelTabsOrder() override;

	const KeyBindings::ShortcutMap& getRealLocalKeybindings() const;

	const KeyBindings::ShortcutMap& getRealSplitterKeybindings() const;

	const KeyBindings::ShortcutMap& getRealTerminalKeybindings() const;

	const KeybindingsConfig::Section& getTerminalKeybindings() const;

	const std::string& getFileToOpen() const;

	void saveProject( bool onlyIfNeeded = false, bool sessionSnapshotEnabled = true );

	std::pair<bool, std::string> generateConfigPath();

	const std::string getScriptsPath() const { return mScriptsPath; }

	const std::string& getPlaygroundPath() const { return mPlaygroundPath; }

	bool isAnyStatusBarSectionVisible() const;

	void createDocDirtyAlert( UICodeEditor* editor, bool showEnableAutoReload = true );

	void createDocDoesNotExistsInFSAlert( UICodeEditor* editor );

	SettingsActions* getSettingsActions() { return mSettingsActions.get(); }

	const std::string& getLanguagesPath() const { return mLanguagesPath; }

	bool pluginsDisabled() const override { return mDisablePlugins; }

	void loadFolder( std::string path, bool forceNewWindow = false ) override;

	const std::unordered_map<std::string, std::string>& getStatusBarKeybindings() const override {
		return mStatusBarKeybindings;
	}

	void updateLanguageExtensionsPriorities();

	std::map<std::string, std::string>& getCurrentLanguageExtensionsPriorities();

	bool isDestroyingApp() const { return mDestroyingApp; }

	bool projectIsOpen() const override {
		return !mCurrentProject.empty() && mCurrentProject != getPlaygroundPath();
	}

	const SyntaxColorScheme* getCurrentColorScheme() const override;

	size_t getMenuIconSize() const override { return mMenuIconSize; }

  protected:
	friend class FontPickerController;

	friend class SettingsPanel;

	std::vector<std::string> mArgs;
	EE::Window::Window* mWindow{ nullptr };
	UISceneNode* mUISceneNode{ nullptr };
	MainThreadLifetime<App> mLifetime;
	UIConsole* mConsole{ nullptr };
	std::string mCurWindowTitle;
	std::string mWindowTitle{ "ecode" };
	UIMainLayout* mMainLayout{ nullptr };
	UILayout* mBaseLayout{ nullptr };
	UILayout* mImageLayout{ nullptr };
	UIWindow* mMaximizedTabWidgetWindow{ nullptr };
	UITabWidget* mMaximizedTabWidget{ nullptr };
	UINodeLink* mMaximizedTabWidgetLink{ nullptr };
	UITextView* mDocInfo{ nullptr };
	std::string mDocInfoLineAbbr;
	std::string mDocInfoColAbbr;
	std::string mDocInfoUtf8Buffer;
	String mDocInfoText;
	std::vector<std::string> mRecentFiles;
	std::stack<std::string> mRecentClosedFiles;
	std::unordered_map<std::string, TextRanges> mClosedDocumentState;
	std::vector<std::string> mRecentFolders;
	AppConfig mConfig;
	UISplitter* mProjectSplitter{ nullptr };
	UITabWidget* mSidePanel{ nullptr };
	UICodeEditorSplitter* mSplitter{ nullptr };
	std::string mInitColorScheme;
	std::unordered_map<std::string, std::string> mKeybindings;
	std::unordered_map<std::string, std::string> mKeybindingsInvert;
	std::unordered_map<std::string, std::string> mGlobalSearchKeybindings;
	std::unordered_map<std::string, std::string> mDocumentSearchKeybindings;
	std::unordered_map<std::string, std::string> mStatusBarKeybindings;
	KeyBindings::ShortcutMap mRealLocalKeybindings;
	KeyBindings::ShortcutMap mRealSplitterKeybindings;
	KeyBindings::ShortcutMap mRealTerminalKeybindings;
	KeybindingsConfig::Section mTerminalKeybindings;
	KeyBindings::ShortcutMap mRealDefaultKeybindings;
	std::unordered_map<std::string, std::string> mMousebindings;
	std::unordered_map<std::string, std::string> mMousebindingsInvert;
	std::string mConfigPath;
	std::string mPluginsPath;
	std::string mColorSchemesPath;
	std::string mKeybindingsPath;
	std::string mKeybindingsError;
	std::string mResPath;
	std::string mLanguagesPath;
	/** Where UI themes are searched, in order: the user's themes, then the bundled ones. */
	std::array<std::string, 2> mUIThemeDirectories;
	std::string mLogsPath;
	std::string mi18nPath;
	std::string mScriptsPath;
	std::string mPlaygroundPath;
	std::string mProfileId;
	IPC mIPC;
	Float mDisplayDPI{ 96 };
	std::shared_ptr<ThreadPool> mThreadPool;
	std::shared_ptr<ProjectDirectoryTree> mDirTree;
	UITreeViewFS* mProjectTreeView{ nullptr };
	UILinearLayout* mProjectViewEmptyCont{ nullptr };
	std::shared_ptr<FileSystemModel> mFileSystemModel;
	std::shared_ptr<GitIgnoreMatcher> mFileSystemMatcher;
	size_t mMenuIconSize{ 16 };
	bool mDirTreeReady{ false };
	bool mShowHiddenFiles{ false };
	bool mUseFrameBuffer{ false };
	bool mBenchmarkMode{ false };
	bool mDisablePlugins{ false };
	bool mRedirectToFirstInstance{ false };
	bool mFileToOpenReadOnly{ false };
	bool mFirstInstance{ false };
	bool mZenMode{ false };
	bool mPortableModeFailed{ false };
	bool mClosing{ false };
	bool mHiddenOnClose{ false };
	bool mDestroyingApp{ false };
	Time mFrameTime{ Time::Zero };
	bool mIncognito{ false };
	Clock mLastRender;
	Clock mSecondsCounter;
	IdleWaiter mIdleWaiter;
	ProjectConfig mProjectDocConfig;
	std::unordered_set<Doc::TextDocument*> mTmpDocs;
	std::string mCurrentProject;
	std::string mCurrentProjectName;
	FontTrueType* mFont{ nullptr };
	FontTrueType* mFontMono{ nullptr };
	FontTrueType* mTerminalFont{ nullptr };
	FontTrueType* mFallbackFont{ nullptr };
	FontTrueType* mUserFallbackFont{ nullptr };
	FontTrueType* mRemixIconFont{ nullptr };
	FontTrueType* mNoniconsFont{ nullptr };
	FontTrueType* mCodIconFont{ nullptr };
	efsw::FileWatcher* mFileWatcher{ nullptr };
	FileSystemListener* mFileSystemListener{ nullptr };
	Mutex mWatchesLock;
	std::unordered_map<std::string, efsw::WatchID> mFolderWatches;
	std::unordered_map<std::string, efsw::WatchID> mFilesFolderWatches;
	std::unique_ptr<GlobalSearchController> mGlobalSearchController;
	std::unique_ptr<DocSearchController> mDocSearchController;
	std::unique_ptr<UniversalLocator> mUniversalLocator;
	std::unique_ptr<NotificationCenter> mNotificationCenter;
	std::unique_ptr<StatusTerminalController> mStatusTerminalController;
	std::unique_ptr<StatusBuildOutputController> mStatusBuildOutputController;
	std::unique_ptr<StatusAppOutputController> mStatusAppOutputController;
	std::unique_ptr<ProjectBuildManager> mProjectBuildManager;
	std::string mLastFileFolder;
	ColorSchemeExtPreference mUIColorScheme;
	std::unique_ptr<TerminalManager> mTerminalManager;
	std::unique_ptr<PluginManager> mPluginManager;
	std::unique_ptr<SettingsMenu> mSettings;
	std::unique_ptr<SettingsPanel> mSettingsPanel;
	std::unique_ptr<DateTimeController> mDateTimeController;
	std::unique_ptr<FontPickerController> mFontPickerController;
	std::string mFileToOpen;
	UIThemePtr mTheme;
	UIStatusBar* mStatusBar{ nullptr };
	UISplitter* mMainSplitter{ nullptr };
	std::unique_ptr<UIRightPanel> mRightPanel;
	UIMessageBox* mCloseMsgBox{ nullptr };
	UIMenuBar* mMenuBar{ nullptr };
	std::unique_ptr<SettingsActions> mSettingsActions;
	std::vector<std::string> mPathsToLoad;
	std::mutex mAsyncResourcesLoadMutex;
	std::condition_variable mAsyncResourcesLoadCond;
	std::vector<SyntaxColorScheme> mColorSchemes;
	bool mAsyncResourcesLoaded{ false };
	bool mTerminalMode{ false };
	bool mTerminalModeSidePanelWasVisible{ false };
	std::string mProfilePath;

	void sortSidePanel();

	void saveAllProcess();

	void initLocateBar();

	void initProjectViewEmptyCont();

	void initProjectTreeViewUI();

	void initProjectTreeView( std::vector<std::string>&& paths, bool openClean, bool readOnly );

	void initImageView();

	void loadDirTree( const std::string& path );

	void showSidePanel( bool show );

	void onFileDropped( std::string file, bool openBinaryAsDocument );

	void onTextDropped( String text );

	void updateEditorTitle( UICodeEditor* editor );

	void updateEditorTabTitle( UICodeEditor* editor );

	void updateNonUniqueTabTitles();

	std::string titleFromEditor( UICodeEditor* editor );

	bool isAnyTerminalDirty() const;

	bool onCloseRequestCallback( EE::Window::Window* );

	bool reopen();

	void beginClosing();

	void addRemainingTabWidgets( Node* widget );

	void updateEditorState();

	std::string closedDocumentStateKey( const std::string& path ) const;

	void rememberClosedDocumentState( UICodeEditor* editor );

	void restoreClosedDocumentState( UICodeEditor* editor, const std::string& path );

	void saveDoc();

	bool loadKeybindings( bool defaultsOnly = false );

	bool reloadKeybindings();

	void onDocumentStateChanged( UICodeEditor*, TextDocument& ) override;

	void onDocumentModified( UICodeEditor* editor, TextDocument& ) override;

	void onDocumentUndoRedo( UICodeEditor* editor, TextDocument& ) override;

	void onColorSchemeChanged( const std::string& ) override;

	void onRealDocumentLoaded( UICodeEditor* editor, const std::string& path );

	void onDocumentLoaded( UICodeEditor* editor, const std::string& path ) override;

	void onCodeEditorCreated( UICodeEditor*, TextDocument& doc ) override;

	void onDocumentSelectionChange( UICodeEditor* editor, TextDocument& ) override;

	void onDocumentCursorPosChange( UICodeEditor* editor, TextDocument& ) override;

	void onWidgetFocusChange( UIWidget* widget ) override;

	void onCodeEditorFocusChange( UICodeEditor* editor ) override;

	void onTabCreated( UITab* tab, UIWidget* widget ) override;

	void applyNewTabPosition( UITab* tab );

	bool trySendUnlockedCmd( const KeyEvent& keyEvent );

	FontTrueType* loadFont( const std::string& name, std::string fontPath,
							const std::string& fallback = "" );

	void closeFolder();

	void closeEditors();

	void removeFolderWatches();

	void createDocManyLangsAlert( UICodeEditor* editor );

	void syncProjectTreeWithEditor( UICodeEditor* editor );

	void initPluginManager();

	void onPluginEnabled( Plugin* plugin );

	std::string getLastUsedFolder() const;

	void insertRecentFolder( const std::string& rpath );

	void cleanUpRecentFolders();

	void cleanUpRecentFiles();

	void updateOpenRecentFolderBtn();

	void updateDocInfoLocation();

	void onReady();

	bool dirInFolderWatches( const std::string& dir );

	void insertRecentFile( const std::string& path );

	void insertRecentFileAndUpdateUI( const std::string& path );

	void createWelcomeTab();

	bool needsRedirectToRunningProcess( std::string file, bool readOnly );

	std::function<void( UICodeEditor*, const std::string& )>
	getForcePositionFn( TextPosition initialPosition );

	void openInNewWindow( const std::string& params = "" );

	std::string firstInstanceIndicatorPath() const;

	void tintTitleBar();

	void updateUIColorScheme( const std::string& theme );

	void discardEmptyTab();
};

} // namespace ecode

#endif // ECODE_HPP
