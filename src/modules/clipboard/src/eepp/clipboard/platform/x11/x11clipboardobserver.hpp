#ifndef EE_CLIPBOARD_X11CLIPBOARDOBSERVER_HPP
#define EE_CLIPBOARD_X11CLIPBOARDOBSERVER_HPP

#include <array>
#include <atomic>
#include <eepp/clipboard/observer.hpp>
#include <mutex>
#include <optional>
#include <thread>
#include <variant>

namespace EE::System::Clipboard::Private {

struct X11ClipboardRead {
	using Result = EE::Result<std::variant<Offer, ClipboardData>, ReadError>;

	std::chrono::steady_clock::time_point deadline;
	std::string format; // Empty for TARGETS enumeration.
	CancellationToken cancel;
	SmallUniqueFunction<void( Result ), 64> complete;
	Uint64 generation;
	size_t maxBytes;
	Selection selection;
};

struct X11ClipboardPublication {
	using Result = EE::Result<Uint64, PublishError>;

	std::string text;
	SmallUniqueFunction<void( Result ), 64> complete;
	Selection selection;
};

class X11ClipboardObserver {
  public:
	~X11ClipboardObserver();

	void start( Observer::ChangeCallback onChange, Observer::StatusCallback onStatus );

	bool submit( X11ClipboardRead&& request );

	bool submit( X11ClipboardPublication&& publication );

	void stop();

  private:
	class Monitor;

	void run( const Observer::ChangeCallback& onChange, const Observer::StatusCallback& onStatus );

	void wake() const;

	std::mutex mMutex;
	std::optional<X11ClipboardRead> mPending;
	std::array<std::optional<X11ClipboardPublication>, 2> mPendingPublications; // By Selection.
	std::thread mThread;
	int mWakeRead{ -1 };
	int mWakeWrite{ -1 };
	int mSocket{ -1 };
	std::atomic<bool> mStopping{ false };
	bool mAccepting{ false };
};

} // namespace EE::System::Clipboard::Private

#endif
