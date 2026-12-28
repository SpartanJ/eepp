#ifndef EE_CLIPBOARD_OBSERVER_HPP
#define EE_CLIPBOARD_OBSERVER_HPP

#include <chrono>
#include <cstddef>
#include <eepp/core/cancellationtoken.hpp>
#include <eepp/core/executor.hpp>
#include <eepp/core/result.hpp>
#include <eepp/core/task.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#if defined( EE_CLIPBOARD_STATIC )
#define EE_CLIPBOARD_API
#elif defined( EE_CLIPBOARD_EXPORTS )
#define EE_CLIPBOARD_API EE_API_EXPORT
#else
#define EE_CLIPBOARD_API EE_API_IMPORT
#endif

namespace EE::System::Clipboard {

enum class Selection : Uint8 { Clipboard, Primary };

enum class ChangeReason : Uint8 {
	Initial,
	OwnerSet,
	/** The selection has no owner. Wayland does not tell whether its owner cleared it or quit. */
	Cleared,
	/** X11 only. */
	OwnerWindowDestroyed,
	/** The owner quit on X11, or its seat was removed on Wayland. */
	OwnerDisconnected
};

struct SelectionChange {
	/** Starts at one for each selection. Gaps can occur when the application falls behind. */
	Uint64 generation;
	Selection selection;
	ChangeReason reason;
	/** Whether a native owner exists. An owner may offer no readable data. */
	bool hasOwner;
	/** Whether this observer caused the change: with publish(), and then the change carries the
	 * generation that the publication returns, or as the clipboard manager. */
	bool selfPublished{ false };
};

enum class ObserverState : Uint8 {
	Ready,
	/** The platform has no backend, or it was left out of the build. */
	Unsupported,
	/** The Wayland compositor has no data control protocol, or only its XWayland display is known,
	 * which does not show the clipboard of the session. */
	WaylandUnsupported,
	/** The Wayland compositor has no seat, or withdrew the access to it. Ready follows when there
	 * is one. The other states are final. */
	SeatUnavailable,
	DisplayUnavailable,
	XFixesUnavailable,
	NativeFailure,
	Disconnected
};

enum class ManagerState : Uint8 {
	/** Not requested with setManager(). */
	Off,
	Active,
	/** Another application is the manager. Active follows once it quits. */
	Occupied,
	/** Only X11 has clipboard managers. See ObserverStatus::keepsContents. */
	Unsupported
};

struct ObserverStatus {
	ObserverState state;
	/** Backend error code, or zero when none is available. */
	int nativeError{ 0 };
	/** Whether Ready includes PRIMARY. It is optional on Wayland. Without it there are no changes
	 * of that selection, and publishing to it fails with Unavailable. */
	bool primarySelection{ true };
	ManagerState manager{ ManagerState::Off };
	/** The system keeps the contents once their application quits, as Windows, macOS and Haiku do.
	 */
	bool keepsContents{ false };
};

enum class ReadError : Uint8 {
	Unavailable,
	InvalidRequest,
	Busy,
	NoSelection,
	UnsupportedFormat,
	Stale,
	Timeout,
	TooLarge,
	Cancelled,
	InvalidData,
	NativeFailure
};

enum class PublishError : Uint8 {
	/** The observer is not ready, its connection was lost, or there is no such selection. */
	Unavailable,
	InvalidRequest,
	/** The previous publication to the same selection has not completed. */
	Busy,
	/** The text is not valid UTF-8. */
	InvalidText,
	TooLarge,
	/** Another client changed the selection first, or replaced the content immediately. */
	NotAcquired,
	/** The observer stopped before the publication completed. */
	Cancelled,
	NativeFailure
};

struct Offer {
	Uint64 generation;
	Selection selection;
	std::vector<std::string> formats;

	/** Picks an advertised UTF-8 target, or STRING as the ISO-8859-1 fallback.
	 * The caller interprets the selected encoding. An empty view means no supported text target. */
	EE_CLIPBOARD_API std::string_view preferredTextFormat() const;
};

struct ReadOptions {
	size_t maxBytes{ 1024 * 1024 };
	std::chrono::milliseconds timeout{ 1000 };
};

using ClipboardData = std::vector<Uint8>;

struct ContentFormat {
	/** A MIME type, or another name that the platform uses. */
	std::string name;
	ClipboardData data;
};

/** What a publication offers, for other clients to choose from. */
struct Content {
	/** UTF-8, offered under every name that text has on the platform. */
	std::optional<std::string> text;
	/** Served byte for byte. */
	std::vector<ContentFormat> formats;
};

/** The formats read by a capture, in the order requested. */
struct Capture {
	struct Skipped {
		std::string name;
		ReadError error;
	};

	std::vector<ContentFormat> formats;
	/** The formats that could not be read. */
	std::vector<Skipped> skipped;
};

using InspectTask = Task<Result<Offer, ReadError>>;
using ReadTask = Task<Result<ClipboardData, ReadError>>;
using CaptureTask = Task<Result<Capture, ReadError>>;
/** Holds the generation created by the publication. */
using PublishTask = Task<Result<Uint64, PublishError>>;

/** Observes, reads and publishes CLIPBOARD and PRIMARY without a renderer or an eepp window.
 *
 * Construct and stop on the application thread. The executor must queue work in submission
 * order on that thread, accept submissions from the native worker without blocking, and
 * outlive the observer. Ready reports that the selections are available for observation.
 * Initial changes follow Ready. A slow executor may see intermediate changes coalesced.
 * Generations are ordered within each selection.
 *
 * Inspect, read and capture are application-thread operations, with one accepted operation at a
 * time. Publishing is an application-thread operation too. It is independent of reads and accepts
 * one outstanding publication per selection. Accepted tasks complete through the executor. Keep it
 * pumping to receive terminal results, including Cancelled after stop.
 *
 * A selection is only acquired by publish and publishText, and by the clipboard manager if
 * setManager enables it. Clears and owner loss are reported and never trigger a publication.
 *
 * On Wayland, each seat has its own selections. They are reported as one, which has the state of
 * the seat that changed it last, and publications use that seat.
 */
class EE_CLIPBOARD_API Observer {
  public:
	using ChangeCallback = std::function<void( const SelectionChange& )>;
	using StatusCallback = std::function<void( const ObserverStatus& )>;

	Observer( Executor& executor, ChangeCallback onChange, StatusCallback onStatus );

	~Observer();

	Observer( const Observer& ) = delete;
	Observer& operator=( const Observer& ) = delete;

	/** Enumerates a generation's native format names, including exclusion hints. */
	InspectTask inspect( Selection selection, Uint64 generation,
						 std::chrono::milliseconds timeout = std::chrono::milliseconds( 1000 ),
						 CancellationToken cancel = {} );

	/** Reads one advertised byte format. X11 payloads must use an 8-bit property.
	 * Success may contain zero bytes. On Wayland that can also mean that the owner failed.
	 * Use offers from this observer and discard them when a newer generation is reported. */
	ReadTask read( const Offer& offer, std::string_view format, ReadOptions options = {},
				   CancellationToken cancel = {} );

	/** Reads several advertised formats of one generation, in order. The limits of the options are
	 * for all of them together. A format that cannot be read, or that does not fit in what is left
	 * of the limits, is skipped. The capture itself only fails if the selection changes, or
	 * if the observer cannot read anything more. */
	CaptureTask capture( const Offer& offer, std::vector<std::string> formats,
						 ReadOptions options = {}, CancellationToken cancel = {} );

	/** Largest content that a publication accepts, counting its text and all its formats. */
	static constexpr size_t MaxContentBytes{ 64 * 1024 * 1024 };

	/** Acquires a selection and serves the content to other clients until another client takes or
	 * clears the selection, a later publication replaces it, or the observer stops.
	 *
	 * The text must be valid UTF-8, and it is served byte for byte. It can be empty. Requestors
	 * can also ask for STRING (ISO-8859-1) when that encoding represents the whole text.
	 * The formats must have different names, which cannot be those of the text, if there is one,
	 * nor the targets that X11 reserves, such as TARGETS. Without text there must be a format. On
	 * Wayland the offer has one more format, which identifies it to this observer. Haiku has no
	 * empty formats, and leaves them out.
	 *
	 * Windows, macOS and Haiku keep the content themselves, also once the observer stops. There,
	 * these formats become the native ones, with an additional bitmap for images:
	 * text/html, text/rtf, image/png, image/jpeg, image/gif, text/uri-list for files, and
	 * application/x-kde-cutselection, which is "1" if they were cut. Offers use the same names.
	 * Every other format keeps its name.
	 *
	 * On success the result is the new generation. Its SelectionChange has selfPublished set and
	 * is delivered first, unless a newer change superseded it in a slow executor. After an
	 * InvalidRequest, Busy, InvalidText or TooLarge error the selection is untouched. */
	PublishTask publish( Selection selection, Content content );

	/** Publishes only text. */
	PublishTask publishText( Selection selection, std::string utf8 );

	/** On X11, keeps the CLIPBOARD contents of the applications that hand them over when they quit
	 * (ICCCM CLIPBOARD_MANAGER). Only one application can do it: this one never replaces another,
	 * and waits for it to quit. ObserverStatus reports the state, also when it changes. */
	void setManager( bool enabled );

	/** Stops the worker and suppresses queued callbacks. Safe to call from a callback. On X11
	 * and Wayland, the selections owned through this observer lose their owner.
	 * If called during the initial X11 connection handshake, waits for that handshake to return. */
	void stop();

  private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};

} // namespace EE::System::Clipboard

#endif
