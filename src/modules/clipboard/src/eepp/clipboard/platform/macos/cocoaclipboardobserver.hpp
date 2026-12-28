#ifndef EE_CLIPBOARD_COCOACLIPBOARDOBSERVER_HPP
#define EE_CLIPBOARD_COCOACLIPBOARDOBSERVER_HPP

#include <condition_variable>
#include <eepp/clipboard/platform/snapshotclipboardworker.hpp>

namespace EE::System::Clipboard::Private {

/** Checks periodically whether the pasteboard changed, because macOS does not report it. */
class CocoaClipboardObserver final : public SnapshotClipboardWorker {
  public:
	CocoaClipboardObserver();

	~CocoaClipboardObserver() override;

  protected:
	void wake() override;

	int connect() override;

	void disconnect() override;

	void wait() override;

	Uint64 sequence() override;

	bool acquire() override;

	void release() override;

	Result<std::vector<std::string>, ReadError> formats() override;

	Result<ClipboardData, ReadError> read( const std::string& format, size_t maxBytes ) override;

	Result<Uint64, PublishError> write( const PublishedContent& content ) override;

  private:
	struct Native;
	std::unique_ptr<Native> mNative;
	std::mutex mWakeMutex;
	std::condition_variable mWakeCondition;
	bool mWoken{ false };
};

} // namespace EE::System::Clipboard::Private

#endif
