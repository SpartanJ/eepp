#ifndef EE_UIEDITOR_HPP
#define EE_UIEDITOR_HPP

#include <eepp/ui/iconmanager.hpp>
#include <eepp/ui/tools/uicodeeditorsplitter.hpp>
#include <eepp/ui/uiapplication.hpp>

#include <eepp/core/containers.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/drawable.hpp>
#include <eepp/math/size.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/inifile.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#include <eepp/ui/tools/designpreviewcontroller.hpp>
#include <eepp/ui/uifiledialog.hpp>
#include <eepp/ui/uitheme.hpp>

namespace EE::Scene {

class Event;

} // namespace EE::Scene

namespace EE::UI {

class UICodeEditor;
class UIConsole;
class UILayout;
class UIMenuBar;
class UIMessageBox;
class UISceneNode;
class UISplitter;
class UITab;
class UIWidget;

} // namespace EE::UI

namespace EE::UI::Doc {

class TextDocument;

} // namespace EE::UI::Doc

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

namespace uieditor {

class App : public UICodeEditorSplitter::Client {
  public:
	App();

	~App();

	int init( const Float& pixelDensityConf, const bool& useAppTheme, std::string cssFile,
			  std::string xmlFile, std::string projectFile, const std::string& colorScheme );

	virtual void onCodeEditorCreated( UICodeEditor*, TextDocument& );

	virtual void onCodeEditorFocusChange( UICodeEditor* );

	virtual void onWidgetFocusChange( UIWidget* ) {};

	virtual void onDocumentStateChanged( UICodeEditor*, TextDocument& ) {};

	virtual void onDocumentModified( UICodeEditor*, TextDocument& );

	virtual void onDocumentUndoRedo( UICodeEditor*, TextDocument& );

	virtual void onDocumentSelectionChange( UICodeEditor*, TextDocument& );

	virtual void onDocumentCursorPosChange( UICodeEditor*, TextDocument& ) {};

	virtual void onColorSchemeChanged( const std::string& ) {};

	virtual void onDocumentLoaded( UICodeEditor*, const std::string& );

	virtual void onTabCreated( UITab*, UIWidget* ) {}

	void loadStyleSheet( std::string cssPath );

	std::pair<UITab*, UICodeEditor*> loadLayout( std::string file );

	void loadConfig();

	void saveConfig();

	void closeProject();

	void updateRecentMenu( bool projects );

	void loadProject( std::string projectPath );

	void loadLayoutFile( std::string layoutPath );

	void resizeCb();

	void resizeWindowToLayout();

	void onLayoutSelected( const Event* event );

	void refreshLayoutList();

	bool onCloseRequestCallback( EE::Window::Window* );

	void releaseEditor();

	void imagePathOpen( const Event* event );

	void fontPathOpen( const Event* event );

	void styleSheetPathOpen( const Event* event );

	void layoutOpen( const Event* event );

	void projectOpen( const Event* event );

	void showFileDialog( const String& title, const std::function<void( const Event* )>& cb,
						 const std::string& filePattern = "*",
						 const Uint32& dialogFlags = UIFileDialog::Flags::FoldersFirst |
													 UIFileDialog::Flags::SortAlphabetically |
													 UIFileDialog::Flags::ShowHidden );

	void fileMenuClick( const Event* event );

	void createAppMenu();

	void executeCommand( const std::string& command );

	void createKeyBindings();

	void createWidgetInspector();

	std::string titleFromEditor( UICodeEditor* editor );

	void updateEditorTabTitle( UICodeEditor* editor );

	void updateEditorTitle( UICodeEditor* editor );

	void tryUpdateEditorTitle( UICodeEditor* editor );

	void closeEditors();

	void toggleEditor();

	void showEditor( bool show );

	void createNewLayout();

	UIFileDialog* saveFileDialog( UICodeEditor* editor, bool focusOnClose = true );

	String i18n( const std::string& key, const String& def );

	void updateEditorState();

	void saveDoc();

	void saveAll();

	void saveAllProcess();

	std::pair<UITab*, UICodeEditor*> openDocument( const std::string& path );

	void loadBaseStyleSheet();

	void toggleAppTheme();

  protected:
	std::unique_ptr<UIApplication> mUIApplication;
	EE::Window::Window* mWindow{ nullptr };
	UIMessageBox* mMsgBox{ nullptr };
	UISceneNode* mAppUISceneNode{ nullptr };
	UIDesignPreview* mPreview{ nullptr };
	DesignPreviewController::Changed mDocumentsChanged;
	UIMenuBar* mUIMenuBar{ nullptr };
	UIConsole* mConsole{ nullptr };
	UISplitter* mProjectSplitter{ nullptr };
	UICodeEditorSplitter* mSplitter{ nullptr };
	UILayout* mBaseLayout{ nullptr };
	UILayout* mPreviewLayout{ nullptr };
	UIWidget* mSidePanel{ nullptr };
	UIThemePtr mTheme;
	UnorderedSet<Doc::TextDocument*> mTmpDocs;
	std::vector<std::string> mRecentProjects;
	std::vector<std::string> mRecentFiles;
	std::string mResPath;
	std::string mConfigPath;
	std::string mColorSchemesPath;
	IniFile mIni;
	size_t mMenuIconSize{ 16 };
	Float mDisplayDPI{ 96.f };
	Uint32 mRecentProjectEventClickId{ 0xFFFFFFFF };
	Uint32 mRecentFilesEventClickId{ 0xFFFFFFFF };
	ColorSchemeExtPreference mUIColorScheme{ ColorSchemeExtPreference::System };
	bool mClosingEditors{ false };

	DrawablePtr findIcon( const std::string& icon );
};

} // namespace uieditor

#endif // EE_UIEDITOR_HPP
