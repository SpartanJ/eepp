#ifndef EE_SYSTRAY_TRAYICON_HPP
#define EE_SYSTRAY_TRAYICON_HPP

#include <eepp/core/executor.hpp>
#include <eepp/systray/traymenu.hpp>
#include <eepp/systray/traytypes.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace EE::Graphics {

class Image;

} // namespace EE::Graphics

namespace EE::System::SystemTray {

namespace Private {

class IconLink;
class TrayBackendSession;
struct IconSnapshot;
struct ImageData;

} // namespace Private

struct TrayOptions {
	/** Stable logical ID: 1–255 ASCII letters, digits, '.', '_' or '-', unique among live icons
	 * of the process. Some hosts use it to remember the icon's placement. */
	std::string id;
	TrayBackendPreference backend{ TrayBackendPreference::Auto };
	TrayInteraction interaction{ TrayInteraction::Activate };
};

/** A system tray (notification area, status bar) icon with an optional menu.
 *
 * The icon is application state; each backend projects it natively: StatusNotifierItem with
 * D-Bus menus (or XEmbed) on Linux and FreeBSD, the notification area on Windows and the menu
 * bar on macOS. Creating and configuring an icon allocates nothing native. show() registers it
 * and starts the backend; hide() and destruction withdraw it. Setters work in any state and
 * take effect at the next registration; changes to a visible icon are coalesced and published
 * on the next turn of the executor.
 *
 * Every method must be called on the main thread that owns the executor. The executor must
 * defer work submitted from any thread to that thread, as Scene::MainThreadExecutor does, and
 * outlive the icon. All callbacks run there through it. No callback runs after destruction
 * begins. A callback may destroy its icon.
 *
 * macOS presents icons through AppKit on the main thread, which needs a running NSApplication
 * event loop: an eepp window or UIApplication provides one.
 */
class EE_SYSTRAY_API TrayIcon {
  public:
	using EventCallback = std::function<void( const TrayEvent& )>;

	using StateCallback = std::function<void( TrayState )>;

	/** Shows the icon's menu where no native menu exists, receiving the live menu through the
	 * icon and the screen position of the request. It calls selectMenuItem() for the user's
	 * choice. Called with no position to close the menu, when the registration it was opened
	 * for ends. */
	using MenuPresenter =
		std::function<void( TrayIcon& icon, std::optional<Math::Vector2i> position )>;

	/** Shows the icon's tooltip where the tray cannot: called with the pointer's screen
	 * position when it rests on the icon, and with no position to hide it. */
	using ToolTipPresenter =
		std::function<void( TrayIcon& icon, std::optional<Math::Vector2i> position )>;

	/** Maximum width or height accepted for an icon image. */
	static constexpr unsigned MaxImageSize = 512;

	/** Returns nullptr when the ID is invalid or already used by a live icon. Creating an icon
	 * needs no tray host. */
	static std::unique_ptr<TrayIcon> create( Executor& executor, TrayOptions options );

	~TrayIcon();

	TrayIcon( const TrayIcon& ) = delete;

	TrayIcon& operator=( const TrayIcon& ) = delete;

	const std::string& getId() const { return mId; }

	/** Copies the image's pixels. 1 to 4 channel images are accepted (gray, gray-alpha, RGB,
	 * RGBA). Returns false, keeping the current icon, for an empty or oversized image. */
	bool setIcon( const Graphics::Image& image );

	/** Copies several resolutions of the same icon; each backend chooses the closest size. */
	bool setIcon( std::span<const Graphics::Image* const> images );

	/** Icon theme name, used by backends that resolve themed icons (StatusNotifierItem). Others
	 * use the images: set images too for portability. */
	void setIconName( std::string name );

	/** On macOS, lets the system recolor a monochrome icon for the menu bar appearance. */
	void setIconTemplate( bool templateImage );

	void setTitle( std::string title );

	const std::string& getTitle() const { return mTitle; }

	void setToolTip( std::string toolTip );

	const std::string& getToolTip() const { return mToolTip; }

	void setInteraction( TrayInteraction interaction );

	TrayInteraction getInteraction() const { return mInteraction; }

	/** Takes ownership of a menu, replacing the current one. Items of the old menu can no longer
	 * be selected, even from a menu that is still open. */
	void setMenu( TrayMenu menu );

	/** The live menu owned by this icon. The reference stays valid until the icon is
	 * destroyed; setMenu() and clearMenu() replace its contents. */
	TrayMenu& getMenu() { return mMenu; }

	const TrayMenu& getMenu() const { return mMenu; }

	void clearMenu();

	/** Requests visibility. Idempotent; after an Error it retries registration. */
	void show();

	/** Withdraws the icon. Idempotent. */
	void hide();

	/** Whether show() was requested, not whether the desktop presents the icon. */
	bool isVisibilityRequested() const { return mVisible; }

	TrayState getState() const { return mState; }

	TrayBackend getBackend() const { return mBackend; }

	/** The backend's capabilities, plus the ones installed presenters provide. */
	TrayCapabilities getCapabilities() const;

	/** The reason for an Unavailable or Error state, or for a failed update while Registered. */
	const TrayDiagnostic& getDiagnostic() const { return mDiagnostic; }

	/** The XDG activation token of the interaction whose event or menu callback is running, for
	 * Window::activate() under Wayland. A menu action gets the token the host provided when it
	 * opened the menu (KDE Plasma). Empty outside callbacks or when the host provided none. */
	const std::string& getActivationToken() const { return mActivationToken; }

	/** Receives every interaction. */
	void setOnEvent( EventCallback callback );

	/** Receives primary activation, after the event callback. */
	void setOnActivate( std::function<void()> callback );

	/** Called when the state, backend, capabilities or diagnostic change. */
	void setOnStateChanged( StateCallback callback );

	/** Presents the menu for backends that have no native menu, currently XEmbed. A context
	 * menu request then shows the menu instead of reaching the event callback. Without a
	 * presenter such backends deliver TrayEventType::ContextMenu. Other backends never use
	 * it. A presenter may destroy the icon. */
	void setMenuPresenter( MenuPresenter presenter );

	/** Performs a user's selection of a menu item, as a native menu does: the item must still
	 * exist and be selectable, and the menu presenter must have shown the menu since the icon
	 * last registered. For menu presenters. */
	void selectMenuItem( TrayMenuItemId id );

	/** Shows the tooltip for backends whose tray draws none, currently XEmbed. A presenter may
	 * destroy the icon. */
	void setToolTipPresenter( ToolTipPresenter presenter );

  private:
	friend class TrayMenu;
	friend class Private::IconLink;

	class ActivationScope;

	TrayIcon( Executor& executor, TrayOptions options );

	void menuChanged();

	void changed();

	void publish();

	std::shared_ptr<const Private::IconSnapshot> snapshot() const;

	void startSession();

	void startStandby();

	void assertThread() const;

	void setStatus( TrayBackend backend, TrayState state, TrayCapabilities capabilities,
					TrayDiagnostic diagnostic );

	void handleStatus( Uint64 epoch, TrayBackend backend, TrayState state,
					   TrayCapabilities capabilities, TrayDiagnostic diagnostic );

	void handleEvent( const TrayEvent& event );

	void handleMenuAction( TrayMenuItemId id, const std::string& activationToken = {} );

	void handleHover( bool entered, Math::Vector2i position );

	/** Asks the presenters to close what they show. Returns false if they destroyed the icon. */
	[[nodiscard]] bool dismissPresented();

	/** Returns false if the presenter destroyed the icon. */
	[[nodiscard]] bool hideToolTip();

	/** Returns false if the presenter destroyed the icon. */
	[[nodiscard]] bool closeMenu();

	std::string mId;
	std::string mIconName;
	std::string mTitle;
	std::string mToolTip;
	/** Set while an interaction's callback runs: see getActivationToken(). */
	std::string mActivationToken;
	TrayDiagnostic mDiagnostic;
	/** The active backend's failure, held back until a new standby backend reports. */
	std::optional<TrayDiagnostic> mDeferredDiagnostic;
	std::shared_ptr<const std::vector<Private::ImageData>> mImages;
	TrayMenu mMenu;
	EventCallback mOnEvent;
	std::function<void()> mOnActivate;
	StateCallback mOnStateChanged;
	MenuPresenter mMenuPresenter;
	ToolTipPresenter mToolTipPresenter;
	std::shared_ptr<Private::IconLink> mLink;
	std::unique_ptr<Private::TrayBackendSession> mSession;
	/** With TrayBackendPreference::Auto, while the active backend has no host: the other
	 * protocol's session, watching for its own host. The first to register becomes active. */
	std::unique_ptr<Private::TrayBackendSession> mStandby;
	Executor& mExecutor;
	std::thread::id mThread;
	/** Identifies the active session; results of withdrawn sessions are ignored. */
	Uint64 mEpoch{ 0 };
	Uint64 mStandbyEpoch{ 0 };
	Uint64 mNextEpoch{ 0 };
	TrayCapabilities mCapabilities{ 0 };
	TrayState mState{ TrayState::Hidden };
	TrayBackend mBackend{ TrayBackend::None };
	TrayBackend mDeferredBackend{ TrayBackend::None };
	TrayState mDeferredState{ TrayState::Hidden };
	TrayBackendPreference mPreference{ TrayBackendPreference::Auto };
	TrayInteraction mInteraction{ TrayInteraction::Activate };
	bool mTemplateImage{ false };
	/** Indexes of the active and standby backends in TrayBackends::candidates(). */
	Uint8 mCandidate{ 0 };
	Uint8 mStandbyCandidate{ 0 };
	bool mVisible{ false };
	/** The tooltip presenter shows the tooltip. */
	bool mToolTipShown{ false };
	/** The menu presenter showed the menu for the current registration. */
	bool mMenuShown{ false };
	/** A publish is queued on the executor. */
	bool mPublishQueued{ false };
};

} // namespace EE::System::SystemTray

#endif
