#ifndef EE_CLIPBOARD_WINDOWSCLIPBOARDOBSERVER_HPP
#define EE_CLIPBOARD_WINDOWSCLIPBOARDOBSERVER_HPP

#include <eepp/clipboard/platform/snapshotclipboardworker.hpp>

namespace EE::System::Clipboard::Private {

/** Listens to the changes with a message-only window. */
class WindowsClipboardObserver final : public SnapshotClipboardWorker {
  public:
	WindowsClipboardObserver();

	~WindowsClipboardObserver() override;

  protected:
	int open() override;

	void close() override;

	void wake() override;

	int connect() override;

	void disconnect() override;

	void wait() override;

	Uint64 sequence() override;

	bool acquire() override;

	void release() override;

	bool isExclusive() const override { return true; }

	Result<std::vector<std::string>, ReadError> formats() override;

	Result<ClipboardData, ReadError> read( const std::string& format, size_t maxBytes ) override;

	Result<Uint64, PublishError> write( const PublishedContent& content ) override;

  private:
	struct Native;
	std::unique_ptr<Native> mNative;
};

} // namespace EE::System::Clipboard::Private

#endif
