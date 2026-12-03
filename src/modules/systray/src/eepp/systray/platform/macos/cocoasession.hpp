#ifndef EE_SYSTRAY_PLATFORM_MACOS_COCOASESSION_HPP
#define EE_SYSTRAY_PLATFORM_MACOS_COCOASESSION_HPP

#include "../../traybackend.hpp"

namespace EE::System::SystemTray::Private {

/** An NSStatusItem in the menu bar with a native NSMenu.
 *
 * AppKit objects are main-thread only: the session lives on the thread that owns the TrayIcon,
 * which must be the main thread running the NSApplication event loop. Status item actions are
 * queued through the IconLink, so application callbacks run after AppKit returns, outside menu
 * tracking.
 */
class CocoaSession final : public TrayBackendSession {
  public:
	CocoaSession( std::shared_ptr<IconLink> link, Uint64 epoch,
				  std::shared_ptr<const IconSnapshot> snapshot );

	~CocoaSession() override;

	void update( std::shared_ptr<const IconSnapshot> snapshot ) override;

	/** Called by the status item's Objective-C target. */
	void clicked();

	void selected( TrayMenuItemId id );

  private:
	struct Native;

	void apply( const IconSnapshot* old );

	std::unique_ptr<Native> mNative;
	std::shared_ptr<IconLink> mLink;
	std::shared_ptr<const IconSnapshot> mIcon;
	Uint64 mEpoch;
};

} // namespace EE::System::SystemTray::Private

#endif
