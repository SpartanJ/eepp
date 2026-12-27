#ifndef EE_CLIPBOARD_CLIPBOARDWORKER_HPP
#define EE_CLIPBOARD_CLIPBOARDWORKER_HPP

#include <array>
#include <atomic>
#include <eepp/clipboard/observer.hpp>
#include <mutex>
#include <optional>
#include <thread>
#include <variant>

namespace EE::System::Clipboard::Private {

/** Largest number of formats an offer can have. */
constexpr size_t MaxFormats = 256;
constexpr size_t MaxFormatName = 255;

struct ClipboardRead {
	using Result = EE::Result<std::variant<Offer, ClipboardData>, ReadError>;

	std::chrono::steady_clock::time_point deadline;
	std::string format; // Empty to enumerate the formats.
	CancellationToken cancel;
	SmallUniqueFunction<void( Result ), 64> complete;
	Uint64 generation;
	size_t maxBytes;
	Selection selection;
};

struct ClipboardPublication {
	using Result = EE::Result<Uint64, PublishError>;

	std::string text;
	SmallUniqueFunction<void( Result ), 64> complete;
	Selection selection;
};

/** Text that a backend serves to other clients. */
struct PublishedText {
	std::string utf8;
	bool ascii{ true };
	/** Whether STRING can represent it: ISO-8859-1 without control characters other than TAB and
	 * NEWLINE, as ICCCM defines it. */
	bool latin1{ true };

	explicit PublishedText( std::string&& text );

	std::string toLatin1() const;
};

/** Runs a backend in its own thread, and hands it the operations of the application thread.
 * Derived classes must call stop() in their destructors. */
class ClipboardWorker {
  public:
	virtual ~ClipboardWorker() = default;

	void start( Observer::ChangeCallback onChange, Observer::StatusCallback onStatus );

	bool submit( ClipboardRead&& request );

	bool submit( ClipboardPublication&& publication );

	void stop();

  protected:
	/** Runs in the worker thread until isStopping(), or until the selections can no longer be
	 * observed, and returns why. It must complete the operations it took. */
	virtual ObserverStatus run( const Observer::ChangeCallback& onChange,
								const Observer::StatusCallback& onStatus ) = 0;

	/** Called by stop() after waking the worker, to interrupt native calls that do not wait on
	 * wakeDescriptor(). */
	virtual void interrupt() {}

	/** Accepts operations from now on. */
	void accept();

	std::optional<ClipboardRead> takeRead();

	std::optional<ClipboardPublication> takePublication();

	bool isStopping() const { return mStopping.load(); }

	/** Interrupts a wait on wakeDescriptor(), from any thread. */
	void wake() const;

	int wakeDescriptor() const { return mWakeRead; }

	void clearWake() const;

  private:
	void work( const Observer::ChangeCallback& onChange, const Observer::StatusCallback& onStatus );

	std::mutex mMutex;
	std::optional<ClipboardRead> mPending;
	std::array<std::optional<ClipboardPublication>, 2> mPendingPublications; // By Selection.
	std::thread mThread;
	int mWakeRead{ -1 };
	int mWakeWrite{ -1 };
	std::atomic<bool> mStopping{ false };
	bool mAccepting{ false };
};

} // namespace EE::System::Clipboard::Private

#endif
