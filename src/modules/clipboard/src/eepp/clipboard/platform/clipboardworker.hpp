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

	Content content;
	SmallUniqueFunction<void( Result ), 64> complete;
	Selection selection;
};

/** Text that a backend serves to other clients. */
struct PublishedText {
	std::string utf8;
	std::string latin1Bytes; // Only if it is ISO-8859-1 but not ASCII.
	bool ascii{ true };
	/** Whether STRING can represent it: ISO-8859-1 without control characters other than TAB and
	 * NEWLINE, as ICCCM defines it. */
	bool latin1{ true };

	explicit PublishedText( std::string&& text );

	std::string_view asLatin1() const { return latin1Bytes.empty() ? utf8 : latin1Bytes; }
};

/** Content that a backend serves to other clients. Transfers share it, because they can outlast the
 * publication. */
struct PublishedContent {
	std::optional<PublishedText> text;
	std::vector<ContentFormat> formats;

	static Result<std::shared_ptr<const PublishedContent>, PublishError>
	create( Content&& content );
};

inline std::string_view viewOf( const ClipboardData& data ) {
	return { reinterpret_cast<const char*>( data.data() ), data.size() };
}

/** Runs a backend in its own thread, and hands it the operations of the application thread.
 * Derived classes must call stop() in their destructors. */
class ClipboardWorker {
  public:
	virtual ~ClipboardWorker() = default;

	void start( Observer::ChangeCallback onChange, Observer::StatusCallback onStatus );

	bool submit( ClipboardRead&& request );

	bool submit( ClipboardPublication&& publication );

	void setManager( bool enabled );

	void stop();

  protected:
	/** Runs in the worker thread until isStopping(), or until the selections can no longer be
	 * observed, and returns why. It must complete the operations it took. */
	virtual ObserverStatus run( const Observer::ChangeCallback& onChange,
								const Observer::StatusCallback& onStatus ) = 0;

	/** Prepares wake() before the worker starts.
	 * @return Zero, or an error code. */
	virtual int open() { return 0; }

	/** Called once the worker ended. */
	virtual void close() {}

	/** Tells the worker, from any thread, that there is an operation or that it must stop. */
	virtual void wake() = 0;

	/** Called by stop() after waking the worker, to interrupt native calls that wake() does not. */
	virtual void interrupt() {}

	/** Accepts operations from now on. */
	void accept();

	std::optional<ClipboardRead> takeRead();

	std::optional<ClipboardPublication> takePublication();

	bool isStopping() const { return mStopping.load(); }

	bool isManagerRequested() const { return mManager.load(); }

  private:
	void work( const Observer::ChangeCallback& onChange, const Observer::StatusCallback& onStatus );

	std::mutex mMutex;
	std::optional<ClipboardRead> mPending;
	std::array<std::optional<ClipboardPublication>, 2> mPendingPublications; // By Selection.
	std::thread mThread;
	std::atomic<bool> mStopping{ false };
	std::atomic<bool> mManager{ false };
	bool mAccepting{ false };
};

} // namespace EE::System::Clipboard::Private

#endif
