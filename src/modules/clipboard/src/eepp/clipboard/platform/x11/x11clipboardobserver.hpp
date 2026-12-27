#ifndef EE_CLIPBOARD_X11CLIPBOARDOBSERVER_HPP
#define EE_CLIPBOARD_X11CLIPBOARDOBSERVER_HPP

#include <eepp/clipboard/platform/clipboardworker.hpp>

namespace EE::System::Clipboard::Private {

class X11ClipboardObserver final : public ClipboardWorker {
  public:
	~X11ClipboardObserver() override;

  private:
	class Monitor;

	ObserverStatus run( const Observer::ChangeCallback& onChange,
						const Observer::StatusCallback& onStatus ) override;

	void interrupt() override;

	std::mutex mSocketMutex;
	int mSocket{ -1 };
};

} // namespace EE::System::Clipboard::Private

#endif
