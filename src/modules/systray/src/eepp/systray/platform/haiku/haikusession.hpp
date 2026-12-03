#ifndef EE_SYSTRAY_HAIKUSESSION_HPP
#define EE_SYSTRAY_HAIKUSESSION_HPP

#include "../../traybackend.hpp"
#include <Messenger.h>

namespace EE::System::SystemTray::Private {

class HaikuSession final : public TrayBackendSession {
  public:
	HaikuSession( std::shared_ptr<IconLink> link, Uint64 epoch,
				  std::shared_ptr<const IconSnapshot> snapshot );
	~HaikuSession() override;

	void update( std::shared_ptr<const IconSnapshot> snapshot ) override;

  private:
	struct State;
	class Worker;

	std::shared_ptr<State> mState;
	BMessenger mWorker;

	void wake();
};

} // namespace EE::System::SystemTray::Private

#endif
