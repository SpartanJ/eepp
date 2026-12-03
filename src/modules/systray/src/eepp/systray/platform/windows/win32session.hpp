#ifndef EE_SYSTRAY_PLATFORM_WINDOWS_WIN32SESSION_HPP
#define EE_SYSTRAY_PLATFORM_WINDOWS_WIN32SESSION_HPP

#include "../../traybackend.hpp"

namespace EE::System::SystemTray::Private {

class Win32TrayThread;

/** A notification area icon (Shell_NotifyIconW, NOTIFYICON_VERSION_4) with a native popup
 * menu.
 *
 * Sessions share one message thread owning a hidden top-level window, which receives icon
 * callbacks and the TaskbarCreated broadcast that re-adds icons after Explorer restarts. The
 * thread exists while any session does.
 */
class Win32Session final : public TrayBackendSession {
  public:
	Win32Session( std::shared_ptr<IconLink> link, Uint64 epoch,
				  std::shared_ptr<const IconSnapshot> snapshot );

	~Win32Session() override;

	void update( std::shared_ptr<const IconSnapshot> snapshot ) override;

  private:
	std::shared_ptr<Win32TrayThread> mThread;
	Uint32 mKey;
};

} // namespace EE::System::SystemTray::Private

#endif
