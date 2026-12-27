#ifndef EECLIP_DESKTOPCONTROLS_HPP
#define EECLIP_DESKTOPCONTROLS_HPP

#include "preferences.hpp"
#include <eepp/core/string.hpp>
#include <eepp/globalshortcuts/service.hpp>
#include <eepp/systray/trayicon.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace EE::UI {
class UIApplication;
}

namespace EEClip {

/** The tray icon and the global shortcut that open the history. */
class DesktopControls {
  public:
	struct Callbacks {
		/** These receive an activation token, which can be empty. */
		/** With the position of the click on the tray icon, if known. */
		std::function<void( std::optional<Math::Vector2i>, std::string_view )> toggle;
		std::function<void( std::string_view )> show;
		std::function<void( std::string_view )> showPreferences;
		std::function<void( bool )> setPaused;
		std::function<void()> clear;
		std::function<void()> quit;
		/** The tray icon or the shortcut became available or unavailable. */
		std::function<void()> changed;
	};

	DesktopControls( UI::UIApplication& app, Executor& executor, const Preferences& preferences,
					 Callbacks callbacks );

	~DesktopControls();

	void configureTray();

	void configureShortcut();

	void setPaused( bool paused );

	String trayStatus() const;

	String shortcutStatus() const;

	/** Withdraws the icon and the shortcut, and then calls done. */
	void shutdown( std::function<void()> done );

  private:
	UI::UIApplication& mApp;
	Executor& mExecutor;
	const Preferences& mPreferences;
	Callbacks mCallbacks;
	std::unique_ptr<System::SystemTray::TrayIcon> mTray;
	std::unique_ptr<System::GlobalShortcuts::Service> mShortcuts;
	std::optional<System::GlobalShortcuts::Trigger> mTrigger;
	System::SystemTray::TrayMenuItemId mPauseItem{};
	bool mPaused{};

	bool shortcutBound() const;
};

} // namespace EEClip

#endif
