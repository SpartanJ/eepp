#ifndef EEFM_EEFM_HPP
#define EEFM_EEFM_HPP

#include <eepp/graphics/drawable.hpp>
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/system/ipc.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/vfs/transfer.hpp>
#include <eepp/vfs/virtualfilesystem.hpp>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace EE::System {

struct Application;

} // namespace EE::System

namespace EE::UI {

class UIIcon;
class UIImage;
class UIMessageBox;
class UIPushButton;
class UISplitter;
class UISystemIconTheme;

} // namespace EE::UI

namespace eefm {

using EE::System::Application;

using namespace EE;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::Window;
using EE::System::Milliseconds;
using EE::System::Seconds;
using EE::System::ThreadPool;
// Declared inside the namespace so they win over names other headers inject globally.
using EE::VFS::CopyOptions;
using EE::VFS::FileHandle;
using EE::VFS::OpenFlags;
using EE::VFS::OverwritePolicy;
using EE::VFS::RemoveOptions;
using EE::VFS::SpaceInfo;
using EE::VFS::Transfer;
using EE::VFS::TransferProgress;
using EE::VFS::TransferProgressSubscription;
using EE::VFS::TransferResult;
using EE::VFS::VFSError;
using EE::VFS::VFSErrorCode;
using EE::VFS::VFSFileInfo;
using EE::VFS::VFSResult;
using EE::VFS::VirtualFileSystem;
using EE::VFS::WatchStatus;

class FileOperations;
class PaneManager;
class PlacesController;
class SettingsActions;
class TerminalPanel;
class PreviewPanel;
class SSHPrompts;
class Thumbnails;
struct AppConfig;
struct Place;

/** @brief eefm: the window, its layout and the services the parts of the file manager share.
 *
 * The parts (panes, file operations, places, terminal and settings) are owned here and reach each
 * other through it.
 */
class App {
  public:
	App();

	~App();

	int run( int argc, char* argv[] );

	UISceneNode* ui() const { return mUI; }

	EE::Window::Window* window() const { return mApp->getWindow(); }

	UIApplication& application() const { return *mApp; }

	MainThreadExecutor& executor() const { return *mExecutor; }

	/** Pool for blocking work (shared with the scene). */
	const std::shared_ptr<ThreadPool>& pool() const { return mPool; }

	AppConfig& config() const { return *mConfig; }

	VirtualFileSystem* vfs() const { return mVFS; }

	PaneManager& panes() const { return *mPaneManager; }

	FileOperations& fileOps() const { return *mFileOperations; }

	PlacesController& places() const { return *mPlacesController; }

	TerminalPanel& terminal() const { return *mTerminalPanel; }

	PreviewPanel& preview() const { return *mPreviewPanel; }

	PreviewPanel& quickPreview() const { return *mQuickPreview; }

	Thumbnails& thumbnails() const { return *mThumbnails; }

	SettingsActions& settings() const { return *mSettingsActions; }

	/** Display label for a command's registered shortcut, including platform modifiers. */
	std::string getKeybind( const std::string& command ) const;

	/** Appends the registered shortcut to a tooltip when the command has one. */
	String shortcutTooltip( String text, const std::string& command ) const;

	/** Default shortcuts. Symbolic expressions resolve with the current modifiers. */
	KeyBindings::ShortcutMap getDefaultKeybindings() const;

	/** Load keybindings.cfg, or only the defaults, and install it. On failure the active
	 * shortcuts are kept and the reason is stored in `error`. */
	bool loadKeybindings( bool defaultsOnly = false, std::string* error = nullptr );

	/** The Keyboard Shortcuts settings page. */
	UIWidget* createKeybindingsEditor( UIWidget* parent );

	/** Confirms exit while file operations are running, then saves state and stops the loop. */
	void quit();

	bool isSplit() const { return mSplit; }

	void setSplit( bool split );

	bool showHidden() const { return mShowHidden; }

	void setShowHidden( bool show );

	void setFilterBarVisible( bool visible );

	/** The in-window menu bar stays hidden when the native menu bar is active. */
	void setMenuBarVisible( bool visible );

	/** The splitter that holds the panes (the right one only while split). */
	UISplitter* paneSplitter() const { return mPaneSplitter; }

	/** Hidden container for widgets that are not shown (the right pane, the terminal). */
	UIWidget* parking() const { return mParking; }

	/** Icon of a file row: the platform icon for its type, eefm's glyph until it loads. */
	UIIcon* fileIcon( const VFSFileInfo& info );

	/** Forgets the file icons resolved so far (the icon settings changed). */
	void clearFileIcons() { mFileIcons.clear(); }

	/** Icon of a place: the platform icon for it (special folders, drives, trash...). */
	UIIcon* placeIcon( const Place& place );

	/** Theme icon as a drawable for menus, tabs and buttons. */
	DrawablePtr icon( const std::string& name, int sizeDp = 16 ) const;

	/** Popup menu icon at the UI font's pixel size, as in UICodeEditor. */
	DrawablePtr menuIcon( const std::string& name ) const;

	/** Shared platform application icon, loaded asynchronously with a theme fallback. */
	UIIcon* applicationIcon( const Application& application );

	/** Binds a menu item's asynchronously loaded application icon, with a theme fallback. */
	void setApplicationIcon( UIPushButton* item, const Application& application );

	/** Marks the scene when eefm's own (glyph) icons are used, for the stylesheet. */
	void updateIconStyle();

  private:
	int menuIconSize() const;

	void updateApplicationIcon( UIImage* image );

	bool init( const std::vector<std::string>& locations, bool forceSplit );

	bool redirectToRunningProcess( const std::vector<std::string>& locations, bool forceSplit );

	void listenForOpenRequests();

	void loadState();

	void saveState();

	void registerShortcuts();

	/** Refresh menu bar and tooltip shortcut labels after the keybindings change. */
	void updateShortcutLabels();

	void createMenuBar();

	void showAppMenu();

	void setPlacesVisible( bool visible );

	/** The keyboard is in the Places panel: file commands do not apply to the selection. */
	bool placesFocused() const;

	void layoutLocationBars();

	std::unique_ptr<UIApplication> mApp;
	UISceneNode* mUI{ nullptr };
	std::unique_ptr<MainThreadExecutor> mExecutor;
	std::shared_ptr<ThreadPool> mPool;
	std::unique_ptr<AppConfig> mConfig;
	VirtualFileSystem* mVFS{ nullptr };
	std::unique_ptr<PaneManager> mPaneManager;
	std::unique_ptr<FileOperations> mFileOperations;
	std::unique_ptr<PlacesController> mPlacesController;
	std::unique_ptr<TerminalPanel> mTerminalPanel;
	std::unique_ptr<PreviewPanel> mPreviewPanel;
	std::unique_ptr<PreviewPanel> mQuickPreview;
	std::unique_ptr<Thumbnails> mThumbnails;
	std::unique_ptr<SettingsActions> mSettingsActions;
	/** Colored icons from the user's icon theme / the OS shell (glyph icons until loaded). */
	std::shared_ptr<UISystemIconTheme> mSystemIcons;
	/** fileIcon() by MIME type; cleared when the icon settings change. */
	std::unordered_map<std::string, UIIcon*> mFileIcons;
	std::string mConfigDir;
	std::string mIPCPrefix;
	IPC mIPC;
	std::string mKeybindingsPath;
	nlohmann::json mState;

	UIWidget* mToolbar{ nullptr };
	UIWidget* mMenuButton{ nullptr };
	UISplitter* mMainSplitter{ nullptr };
	UISplitter* mPaneSplitter{ nullptr };
	UIWidget* mPlacesScroll{ nullptr };
	UIWidget* mParking{ nullptr };
	/** Borrowed from the scene; repeated quit requests reuse this confirmation. */
	UIMessageBox* mQuitDialog{ nullptr };
#ifdef EE_VFS_SFTP
	std::shared_ptr<SSHPrompts> mSSHPrompts;
#endif
	bool mSplit{ true };
	bool mPlacesVisible{ true };
	bool mFilterBarVisible{ true };
	bool mShowHidden{ false };
};

} // namespace eefm

#endif
