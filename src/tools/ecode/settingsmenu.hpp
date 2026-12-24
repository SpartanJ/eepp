#ifndef SETTINGSMENU_HPP
#define SETTINGSMENU_HPP

#include "ecode.hpp"
#include <eepp/core/string.hpp>
#include <eepp/graphics/drawable.hpp>
#include <eepp/system/fileinfo.hpp>
#include <eterm/ui/uiterminal.hpp>

namespace EE::UI {

class UIMenu;
class UIMenuBar;
class UIPopUpMenu;
class UISceneNode;
class UIWidget;

} // namespace EE::UI

namespace EE::UI::Tools {

class UICodeEditorSplitter;

} // namespace EE::UI::Tools

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Tools;

namespace ecode {

class SettingsMenu {
  public:
	void createSettingsMenu( App* app, UIMenuBar* menuBar );

	String i18n( const std::string& key, const String& def );

	std::string getKeybind( const std::string& command );

	DrawablePtr findIcon( const std::string& name );

	void runCommand( const std::string& command );

	UIMenu* createFileTypeMenu( bool emptyMenu = false );

	UIMenu* createColorSchemeMenu( bool emptyMenu = false );

	UIMenu* createDocumentMenu();

	UIMenu* createTerminalMenu();

	UIMenu* createEditMenu();

	UIMenu* createWindowMenu();

	UIMenu* createViewMenu();

	UIPopUpMenu* createToolsMenu();

	UIMenu* createHelpMenu();

	void updateTerminalMenu();

	void updateEditMenu();

	void updateProjectSettingsMenu();

	void toggleSettingsMenu();

	void updateDocumentMenu();

	void updateViewMenu();

	void showProjectTreeMenu();

	void createProjectTreeMenu();

	void createProjectTreeMenu( const std::vector<FileInfo>& files );

	void updateColorSchemeMenu();

	void updateCurrentFileType();

	void updatedReopenClosedFileState();

	UIPopUpMenu* getViewMenu() const;

	UIPopUpMenu* getWindowMenu() const;

	UIPopUpMenu* getSettingsMenu() const;

	UIPopUpMenu* getToolsMenu() const;

	UIPopUpMenu* getProjectMenu() const;

	UIPopUpMenu* getTerminalMenu() const;

	UIPopUpMenu* getDocMenu() const;

	UIPopUpMenu* getEditMenu() const;

	UIPopUpMenu* getHelpMenu() const;

	void updateRecentFolders();

	void deleteFileDialog( const FileInfo& file );

	void createProjectMenu();

	void updateMenu();

  protected:
	App* mApp{ nullptr };
	UIPopUpMenu* mSettingsMenu{ nullptr };
	UIPopUpMenu* mRecentFilesMenu{ nullptr };
	UIWidget* mSettingsButton{ nullptr };
	UISceneNode* mUISceneNode{ nullptr };
	UICodeEditorSplitter* mSplitter{ nullptr };
	UIPopUpMenu* mDocMenu{ nullptr };
	UIPopUpMenu* mTerminalMenu{ nullptr };
	UIPopUpMenu* mViewMenu{ nullptr };
	UIPopUpMenu* mWindowMenu{ nullptr };
	UIPopUpMenu* mToolsMenu{ nullptr };
	UIPopUpMenu* mProjectTreeMenu{ nullptr };
	UIPopUpMenu* mProjectMenu{ nullptr };
	UIPopUpMenu* mEditMenu{ nullptr };
	UIPopUpMenu* mDateMenu{ nullptr };
	UIPopUpMenu* mHelpMenu{ nullptr };
	UIMenuBar* mMenuBar{ nullptr };
	std::vector<UIPopUpMenu*> mFileTypeMenus;
	Float mFileTypeMenusCreatedWithHeight{ 0 };
	std::vector<UIPopUpMenu*> mColorSchemeMenus;
	Float mColorSchemeMenusCreatedWithHeight{ 0 };

	void updateDateMenu();

	UITerminal* getCurrentTerminal() const;
};

} // namespace ecode

#endif // SETTINGSMENU_HPP
