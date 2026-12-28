#ifndef EE_CLIPBOARD_SNAPSHOTCLIPBOARDWORKER_HPP
#define EE_CLIPBOARD_SNAPSHOTCLIPBOARDWORKER_HPP

#include <eepp/clipboard/platform/clipboardworker.hpp>

namespace EE::System::Clipboard::Private {

/** The names that the backends give to the native formats. */
constexpr std::string_view TextFormat{ "text/plain;charset=utf-8" };
constexpr std::string_view HtmlFormat{ "text/html" };
constexpr std::string_view RtfFormat{ "text/rtf" };
constexpr std::string_view PngFormat{ "image/png" };
constexpr std::string_view JpegFormat{ "image/jpeg" };
constexpr std::string_view GifFormat{ "image/gif" };
constexpr std::string_view FileListFormat{ "text/uri-list" };
/** "1" if the files were cut. */
constexpr std::string_view CutFormat{ "application/x-kde-cutselection" };

inline ClipboardData bytesOf( std::string_view text ) {
	return { text.begin(), text.end() };
}

/** Local paths of a text/uri-list. The rest is ignored. */
std::vector<std::string> pathsOf( const ClipboardData& uriList );

ClipboardData uriListOf( const std::vector<std::string>& paths );

/** A backend for systems that keep the contents of the clipboard themselves, and number its
 * changes. They only have CLIPBOARD. Every function runs in the worker thread. */
class SnapshotClipboardWorker : public ClipboardWorker {
  protected:
	using TimePoint = std::chrono::steady_clock::time_point;

	/** @return Zero, or an error code. */
	virtual int connect() = 0;

	virtual void disconnect() = 0;

	/** Waits until wake(), or until the clipboard may have changed. */
	virtual void wait() = 0;

	/** Changes with the contents. */
	virtual Uint64 sequence() = 0;

	/** The next functions are only called between acquire() and release().
	 * @return False if the clipboard is not available now. */
	virtual bool acquire() = 0;

	virtual void release() = 0;

	/** Whether acquire() stops other applications from changing the clipboard. */
	virtual bool isExclusive() const { return false; }

	virtual Result<std::vector<std::string>, ReadError> formats() = 0;

	/** Reads a format that formats() returned. */
	virtual Result<ClipboardData, ReadError> read( const std::string& format, size_t maxBytes ) = 0;

	/** @return The sequence number of the new contents. */
	virtual Result<Uint64, PublishError> write( const PublishedContent& content ) = 0;

  private:
	ObserverStatus run( const Observer::ChangeCallback& onChange,
						const Observer::StatusCallback& onStatus ) final;

	template <typename Interrupted> bool acquire( TimePoint deadline, Interrupted interrupted );

	void update( const Observer::ChangeCallback& onChange );

	ClipboardRead::Result serve( const ClipboardRead& request );

	ClipboardPublication::Result serve( ClipboardPublication& publication,
										const Observer::ChangeCallback& onChange );

	std::optional<Uint64> mSequence;
	Uint64 mGeneration{ 0 };
};

} // namespace EE::System::Clipboard::Private

#endif
