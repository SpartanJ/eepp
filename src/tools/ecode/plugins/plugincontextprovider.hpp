#pragma once

#include <eepp/core/string.hpp>
#include <eepp/graphics/drawable.hpp>
#include <eepp/ui/doc/textrange.hpp>
#include <optional>
#include <string>

namespace EE {

namespace Window {
class Window;
}

namespace Graphics {
class Drawable;
class Font;
} // namespace Graphics

namespace UI {

class UISplitter;
class UILayout;
class UITab;
class UITabWidget;
class UISceneNode;
class UICodeEditor;
class UIMessageBox;

namespace Doc {
class SyntaxColorScheme;
}

namespace Tools {
class UICodeEditorSplitter;
}

} // namespace UI

} // namespace EE

using namespace EE;
using namespace EE::Graphics;
using namespace EE::UI;
using namespace EE::UI::Tools;
using namespace EE::UI::Doc;

namespace ecode {

class AppConfig;
class UIStatusBar;
class TerminalManager;
class UniversalLocator;
class GlobalSearchController;
class StatusTerminalController;
class StatusBuildOutputController;
class StatusAppOutputController;
class ProjectBuildManager;
class NotificationCenter;
class ProjectDirectoryTree;
struct TerminalConfig;
class UIMainLayout;
class UITreeViewFS;
class StatusDebuggerController;
class UIRightPanel;

enum class FileOpenMode : Uint8 { Default, BinaryAsDocument, DetectMimeType, SvgAsText };

class PluginContextProvider {
  public:
	virtual UIStatusBar* getStatusBar() const = 0;

	virtual UISplitter* getMainSplitter() const = 0;

	virtual UIRightPanel* getRightPanel() const = 0;

	virtual StatusDebuggerController* getStatusDebuggerController() const = 0;

	virtual UITreeViewFS* getProjectTreeView() const = 0;

	virtual void hideGlobalSearchBar() = 0;

	virtual void hideSearchBar() = 0;

	virtual void hideLocateBar() = 0;

	virtual std::string getKeybind( const std::string& command ) = 0;

	virtual UniversalLocator* getUniversalLocator() const = 0;

	virtual TerminalManager* getTerminalManager() const = 0;

	virtual UICodeEditorSplitter* getSplitter() const = 0;

	virtual GlobalSearchController* getGlobalSearchController() const = 0;

	virtual StatusTerminalController* getStatusTerminalController() const = 0;

	virtual StatusBuildOutputController* getStatusBuildOutputController() const = 0;

	virtual StatusAppOutputController* getStatusAppOutputController() const = 0;

	virtual ProjectBuildManager* getProjectBuildManager() const = 0;

	virtual UITabWidget* getSidePanel() const = 0;

	virtual void restoreSidePanelTabPosition( UITab* tab ) = 0;

	virtual void saveSidePanelTabsOrder() = 0;

	virtual String i18n( const std::string& key, const String& def ) = 0;

	virtual UIMessageBox* errorMsgBox( const String& msg ) = 0;

	virtual const std::string& getWindowTitle() const = 0;

	virtual EE::Window::Window* getWindow() const = 0;

	virtual UISceneNode* getUISceneNode() const = 0;

	virtual NotificationCenter* getNotificationCenter() const = 0;

	virtual bool
	loadFileFromPath( std::string path, bool inNewTab = true, UICodeEditor* codeEditor = nullptr,
					  std::function<void( UICodeEditor*, const std::string& )> onLoaded =
						  std::function<void( UICodeEditor*, const std::string& )>(),
					  FileOpenMode mode = FileOpenMode::Default ) = 0;

	virtual ProjectDirectoryTree* getDirTree() const = 0;

	virtual DrawablePtr findIcon( const std::string& name ) = 0;

	virtual DrawablePtr findIcon( const std::string& name, const size_t iconSize ) = 0;

	virtual TerminalConfig& termConfig() = 0;

	virtual Font* getTerminalFont() const = 0;

	virtual Font* getFontMono() const = 0;

	virtual Font* getFallbackFont() const = 0;

	virtual const Float& getDisplayDPI() const = 0;

	virtual const std::string& getCurrentProject() const = 0;

	virtual std::string getCurrentWorkingDir() const = 0;

	virtual std::string getCurrentFileDir() const = 0;

	virtual void focusOrLoadFile( const std::string& path, const TextRange& range = {},
								  bool searchInSameContext = false ) = 0;

	virtual void runCommand( const std::string& command ) = 0;

	virtual bool commandExists( const std::string& command ) const = 0;

	virtual UIMainLayout* getMainLayout() const = 0;

	virtual std::string getDefaultFileDialogFolder() const = 0;

	virtual AppConfig& getConfig() = 0;

	virtual bool isDirTreeReady() const = 0;

	virtual bool pluginsDisabled() const = 0;

	virtual void loadImageFromMedium( const std::string& path, bool isMemory,

									  bool forcePreview = false, bool forceTab = false ) = 0;

	virtual void loadImageFromPath( const std::string& path ) = 0;

	/** @return The tab of the diff, null if it couldn't be created. */
	virtual UITab* loadDiffFromPaths( const std::string& oldPath, const std::string& newPath ) = 0;

	virtual void loadDiffFromPath( const std::string& path ) = 0;

	/** @return The tab of the diff, null if it couldn't be created. */
	virtual UITab* loadDiffFromMemory( const std::string& content,
									   const std::string& originalFilePath = "",
									   const std::string& oldFilePath = "",
									   const std::string& repoPath = "",
									   bool interactiveFileHeaders = false ) = 0;

	/** Opens a file in the preview tab. The binary files and the files opened by external
	 * applications aren't opened: their tab offers how to open them. */
	virtual void
	previewFileFromPath( const std::string& path,
						 std::function<void( UICodeEditor*, const std::string& )> onLoaded = {},
						 FileOpenMode mode = FileOpenMode::Default ) = 0;

	virtual void loadFolder( std::string path, bool forceNewWindow = false ) = 0;

	virtual void showGlobalSearch( bool searchAndReplace,
								   std::optional<std::string> pathFilters = {} ) = 0;

	virtual const std::unordered_map<std::string, std::string>& getStatusBarKeybindings() const = 0;

	virtual bool projectIsOpen() const = 0;

	virtual size_t getMenuIconSize() const = 0;

	virtual const SyntaxColorScheme* getCurrentColorScheme() const = 0;

	virtual void setAppTitle( const std::string& title ) = 0;
};

} // namespace ecode
