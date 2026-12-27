#ifndef EE_CLIPBOARD_WAYLANDCLIPBOARDOBSERVER_HPP
#define EE_CLIPBOARD_WAYLANDCLIPBOARDOBSERVER_HPP

#include <eepp/clipboard/platform/clipboardworker.hpp>

namespace EE::System::Clipboard::Private {

/** Uses the data control protocols, which need no window or focus. */
class WaylandClipboardObserver final : public ClipboardWorker {
  public:
	WaylandClipboardObserver();

	~WaylandClipboardObserver() override;

  private:
	class Monitor;

	ObserverStatus run( const Observer::ChangeCallback& onChange,
						const Observer::StatusCallback& onStatus ) override;

	std::string mSocketPath;
};

} // namespace EE::System::Clipboard::Private

#endif
