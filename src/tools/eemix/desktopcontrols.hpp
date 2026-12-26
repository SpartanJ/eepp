#ifndef EEMIX_DESKTOPCONTROLS_HPP
#define EEMIX_DESKTOPCONTROLS_HPP

#include "mixerwindow.hpp"
#include <array>
#include <eepp/globalshortcuts/service.hpp>
#include <eepp/math/size.hpp>
#include <eepp/systray/trayicon.hpp>

namespace EE::Window {
class Window;
class WindowSettings;
} // namespace EE::Window

namespace EE::UI {
class UIApplication;
class UIProgressBar;
} // namespace EE::UI

namespace EEMix {

class GuiPreferences;

struct DesktopSettings {
	static constexpr int MinPopupWidth = 260;
	static constexpr int MaxPopupWidth = 800;
	std::array<std::string, 4> bindings{ "XF86AudioRaiseVolume", "XF86AudioLowerVolume",
										 "XF86AudioMute", "Ctrl+Shift+F12" };
	int popupWidth{ 460 };
	bool tray{ true };
	bool startInTray{};
	bool shortcuts{ true };
	bool osd{ true };
	bool meters{ true };
	bool monitors{};

	bool useTray() const { return tray || startInTray; }
};

class DesktopControls {
  public:
	struct Callbacks {
		std::function<void( std::string_view, bool )> showMixer;
		std::function<void()> quit;
		std::function<void()> changed;
	};

	DesktopControls( UI::UIApplication&, Executor&, MixerController&, const System::Translator&,
					 UI::UISystemIconTheme*, const DesktopSettings&, const GuiPreferences&,
					 Callbacks );
	~DesktopControls();
	void applyGuiPreferences();
	void configureTray();
	void configureShortcuts();
	void configurePortal();
	void update();
	void meter( const Audio::AudioMeterSample& );
	void closePopup();
	void closeOsd();
	bool canHide() const;
	struct ShortcutStatus {
		std::array<String, 4> bindings;
		String message;
		bool canConfigure{};
	};
	ShortcutStatus shortcutStatus() const;
	String trayStatus() const;
	void shutdown( std::function<void()> done );

  private:
	UI::UIApplication& mApp;
	Executor& mExecutor;
	MixerController& mController;
	const System::Translator& mStrings;
	UI::UISystemIconTheme* mIcons;
	const DesktopSettings& mSettings;
	const GuiPreferences& mGui;
	Callbacks mCallbacks;
	std::unique_ptr<System::SystemTray::TrayIcon> mTray;
	std::unique_ptr<System::GlobalShortcuts::Service> mShortcuts;
	UI::UISceneNode* mPopup{};
	UI::UISceneNode* mOsd{};
	UI::UITextView* mOsdText{};
	UI::UIProgressBar* mOsdVolume{};
	std::unique_ptr<MixerView> mPopupView;
	std::string mShortcutError;
	std::string mTrayIcon;
	Audio::RequestId mShownOsd{};
	System::SystemTray::TrayMenuItemId mMuteItem{};
	int mTrayLevel{ -1 };
	bool mOsdVisible{};
	Uint64 mShortcutRevision{};

	UI::UISceneNode* createWindow( EE::Window::WindowSettings settings );
	void showPopup( const System::SystemTray::TrayEvent& );
	void updateOsd();
	void trayEvent( const System::SystemTray::TrayEvent& );
	void shortcut( const System::GlobalShortcuts::Activation& );
	void setTrayImage( std::string name, int level );
	void place( EE::Window::Window*, std::optional<Math::Vector2i> anchor,
				std::optional<Math::Sizei> sizeDp = {} );
};

} // namespace EEMix

#endif
