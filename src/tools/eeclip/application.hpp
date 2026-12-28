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
class UIWidget;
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
	std::unique_ptr<Dialog> mConfirmDialog;
	std::unique_ptr<Dialog> mPasswordDialog;
	/** Created when it first opens. */
	std::unique_ptr<Dialog> mInterfaceDialog;
	std::function<void()> mConfirmed;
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
	/** The saved history needs its password. Until then nothing is saved. */
	bool mLocked{};
	/** A password is being checked, or the saved history is changing. */
	bool mStoreBusy{};

	void run( Command command );

	/** The position of the pointer on the screen. */
	Math::Vector2i pointer() const;

	/** Opens the menu next to a point, or centered and larger without one. */
	void show( std::optional<Math::Vector2i> position = {}, std::string_view activationToken = {} );

	void quit();

	void setPaused( bool paused );

	void notify( String notice );

	void updateStatus();

	void loadHistory();

	/** The history changed: update the views and schedule a save. */
	void historyChanged();

	void save();

	void captured( HistoryContent content );

	void skipped( ClipboardMonitor::Skipped reason );

	void copy( Uint64 id, Selection selection, bool onlyText );

	void togglePin( Uint64 id );

	void remove( Uint64 id );

	void createConfirmDialog();

	/** Asks a question, and runs the action after a positive answer. */
	void confirm( const String& title, const String& question, const String& answer,
				  std::function<void()> action );

	void confirmClear();

	void createPasswordDialog();

	/** Asks for the password of the saved history, or for a new one if it is not locked. */
	void showPasswordDialog();

	void showPasswordError( const String& error );

	void acceptPassword();

	void unlock( std::string password );

	void confirmDeleteSaved();

	/** The user chose how to keep the history. */
	void chooseSaveHistory( SaveHistory choice );

	void deleteSaved();

	/** Saves the history with a password, or without encryption. */
	void protect( std::optional<std::string> password );

	/** Shows the state of the saved history in the preferences and the menu. */
	void updateSaveHistory();

	void createPreferences();

	void showPreferences( std::string_view activationToken = {} );

	void showInterfaceSettings();

	void applySizes();

	void updateDesktopStatus();
};

} // namespace EEClip

#endif
