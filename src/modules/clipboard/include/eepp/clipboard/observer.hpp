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
	/** Whether this observer's publishText() caused the change. The change carries the generation
	 * that the publication returns. */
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

struct ObserverStatus {
	ObserverState state;
	/** Backend error code, or zero when none is available. */
	int nativeError{ 0 };
	/** Whether Ready includes PRIMARY. It is optional on Wayland. Without it there are no changes
	 * of that selection, and publishing to it fails with Unavailable. */
	bool primarySelection{ true };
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
	/** Another client changed the selection first, or replaced the text immediately. */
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
using InspectTask = Task<Result<Offer, ReadError>>;
using ReadTask = Task<Result<ClipboardData, ReadError>>;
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
 * Inspect and read are application-thread operations, with one accepted operation at a time.
 * publishText is an application-thread operation too. It is independent of reads and accepts one
 * outstanding publication per selection.
 * Accepted tasks complete through the executor. Keep it pumping to receive terminal results,
 * including Cancelled after stop.
 *
 * A selection is only acquired by publishText. Clears and owner loss are reported and never
 * trigger a publication.
 *
 * On Wayland, each seat has its own selections. They are reported as one, which has the state of
 * the seat that changed it last, and publishText uses that seat.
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

	/** Largest text accepted by publishText, in UTF-8 bytes. It matches the default read limit, so
	 * text captured with the default ReadOptions can be restored. X servers without the
	 * BIG-REQUESTS extension impose a lower limit, also reported as TooLarge. */
	static constexpr size_t MaxTextBytes{ 1024 * 1024 };

	/** Acquires a selection and serves the text to other clients until another client takes or
	 * clears the selection, a later publication replaces the text, or the observer stops.
	 *
	 * The text must be valid UTF-8, and it is served byte for byte. It can be empty. Requestors
	 * can also ask for STRING (ISO-8859-1) when that encoding represents the whole text.
	 * On Wayland the offer has one more format, which identifies it to this observer.
	 *
	 * On success the result is the new generation. Its SelectionChange has selfPublished set and
	 * is delivered first, unless a newer change superseded it in a slow executor. After an
	 * InvalidRequest, Busy, InvalidText or TooLarge error the selection is untouched. */
	PublishTask publishText( Selection selection, std::string utf8 );

	/** Stops the worker and suppresses queued callbacks. Safe to call from a callback. Selections
	 * owned through publishText lose their owner.
	 * If called during the initial X11 connection handshake, waits for that handshake to return. */
	void stop();

  private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};

} // namespace EE::System::Clipboard

#endif
