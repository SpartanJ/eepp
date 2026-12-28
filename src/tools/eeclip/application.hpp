#ifndef EECLIP_APPLICATION_HPP
#define EECLIP_APPLICATION_HPP

#include "clipboardmonitor.hpp"
#include "desktopcontrols.hpp"
#include "dialog.hpp"
#include "history.hpp"
#include "historymenu.hpp"
#include "historystore.hpp"
#include "preferences.hpp"
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/window/window.hpp>

namespace EE::UI {
class UIApplication;
class UISceneNode;
class UITextView;
} // namespace EE::UI

namespace EEClip {

/** Start is a launch without options: it opens the menu only if no tray icon can. */
enum class Command : Uint8 { Start, Show, Tray, Toggle, Preferences, Quit };

/** Connects the clipboard, the history and the desktop. */
class Application {
  public:
	Application( UI::UIApplication& app, Preferences& preferences, HistoryStore& store,
				 Command command );

	~Application();

	int run();

	/** Runs a command from another process. Thread-safe. */
	void handle( Command command );

  private:
	UI::UIApplication& mApp;
	UI::UISceneNode& mScene;
	Preferences& mPreferences;
	HistoryStore& mStore;
	Scene::MainThreadExecutor mExecutor;
	History mHistory;
	std::unique_ptr<ClipboardMonitor> mMonitor;
	std::unique_ptr<HistoryMenu> mMenu;
	std::unique_ptr<DesktopControls> mDesktop;
	std::unique_ptr<Dialog> mPreferencesDialog;
	std::unique_ptr<Dialog> mClearDialog;
	/** Created when it first opens. */
	std::unique_ptr<Dialog> mInterfaceDialog;
	UI::UITextView* mTrayStatus{};
	UI::UITextView* mShortcutStatus{};
	UI::UITextView* mManagerStatus{};
	String mNotice;
	/** The size chosen in the preferences window. Applied when it closes, because typing a number
	 * passes through smaller ones, which would drop entries. */
	unsigned mHistorySize;
	unsigned mMenuEntries;
	bool mPaused{};
	bool mClosing{};
	bool mSavePending{};

	void run( Command command );

	/** The position of the pointer on the screen. */
	Math::Vector2i pointer() const;

	/** Opens the menu next to a point, or centered and larger without one. */
	void show( std::optional<Math::Vector2i> position = {}, std::string_view activationToken = {} );

	void quit();

	void setPaused( bool paused );

	void notify( String notice );

	void updateStatus();

	/** The history changed: update the views and schedule a save. */
	void historyChanged();

	void save();

	void captured( HistoryContent content );

	void skipped( ClipboardMonitor::Skipped reason );

	void copy( Uint64 id, Selection selection, bool onlyText );

	void togglePin( Uint64 id );

	void remove( Uint64 id );

	void createClearDialog();

	void confirmClear();

	void createPreferences();

	void showPreferences( std::string_view activationToken = {} );

	void showInterfaceSettings();

	void applySizes();

	void updateDesktopStatus();
};

} // namespace EEClip

#endif
