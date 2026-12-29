#include <eepp/config.hpp>

#ifdef EE_CLIPBOARD_X11

#include <eepp/clipboard/platform/x11/x11clipboardobserver.hpp>
#include <eepp/clipboard/platform/x11/xfixesapi.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <poll.h>
#include <span>
#include <sys/socket.h>
#include <utility>

namespace EE::System::Clipboard::Private {

namespace {

template <typename T> using XcbReply = std::unique_ptr<T, decltype( &std::free )>;
using XcbConnection = std::unique_ptr<xcb_connection_t, decltype( &xcb_disconnect )>;

constexpr unsigned EventBatch = 64;
constexpr size_t MaxMultiplePairs = 64;

constexpr size_t MaxTransfers = 64;
constexpr size_t MaxSaveRequests = 8;
/** Larger content is sent in pieces of ChunkBytes (INCR), so that it takes little memory in the X
 * server and does not block its other clients. */
constexpr size_t MaxPropertyBytes = 1024 * 1024;
constexpr size_t ChunkBytes = 256 * 1024;
/** A client that stops reading for this long does not get the rest. */
constexpr auto TransferTimeout = std::chrono::seconds( 30 );
/** Applications wait for the manager when they quit. Qt gives up after 5 seconds. */
constexpr auto SaveTimeout = std::chrono::seconds( 4 );

using TimePoint = std::chrono::steady_clock::time_point;

/** Bytes of the property type that a conversion uses. */
struct PropertyData {
	ClipboardData bytes;
	xcb_atom_t type{ XCB_NONE };
	Uint8 width{ 8 };
};

/** Content this module serves as the owner of a selection. */
struct OwnedContent {
	struct Target {
		xcb_atom_t atom;
		xcb_atom_t type;
		Uint8 width;
		std::string_view bytes; // Kept alive by the owner.
	};

	std::shared_ptr<const void> owner;
	std::vector<Target> targets;
	xcb_timestamp_t acquiredAt{ XCB_CURRENT_TIME };

	const Target* find( xcb_atom_t atom ) const {
		const auto target = std::ranges::find( targets, atom, &Target::atom );
		return target == targets.end() ? nullptr : &*target;
	}
};

} // namespace

class X11ClipboardObserver::Monitor {
  public:
	Monitor( X11ClipboardObserver& worker, const XcbApi& xcb, xcb_connection_t* connection,
			 const Observer::ChangeCallback& onChange, const Observer::StatusCallback& onStatus ) :
		mWorker( worker ),
		mXcb( xcb ),
		mConnection( connection ),
		mOnChange( onChange ),
		mOnStatus( onStatus ) {}

	ObserverStatus run( int screenIndex ) {
		const auto* setup = mXcb.get_setup( mConnection );
		auto screen = mXcb.setup_roots_iterator( setup );
		for ( int i = 0; i < screenIndex && screen.rem; ++i )
			mXcb.screen_next( &screen );
		if ( !screen.rem )
			return { ObserverState::NativeFailure };

		constexpr char xwayland[] = "XWAYLAND";
		XcbReply<xcb_query_extension_reply_t> extension(
			mXcb.query_extension_reply(
				mConnection, mXcb.query_extension( mConnection, sizeof( xwayland ) - 1, xwayland ),
				nullptr ),
			&std::free );
		if ( !extension )
			return failure();
		if ( extension->present )
			return { ObserverState::WaylandUnsupported };

		mXfixes = XfixesApi::load();
		if ( !mXfixes )
			return { ObserverState::XFixesUnavailable };
		const auto* fixes = mXcb.get_extension_data( mConnection, mXfixes->id );
		if ( !fixes )
			return failure();
		if ( !fixes->present )
			return { ObserverState::XFixesUnavailable };
		mEventType = fixes->first_event + XCB_XFIXES_SELECTION_NOTIFY;
		XcbReply<xcb_xfixes_query_version_reply_t> version(
			mXfixes->query_version_reply( mConnection, mXfixes->query_version( mConnection, 1, 0 ),
										  nullptr ),
			&std::free );
		if ( !version )
			return failure();
		if ( version->major_version < 1 )
			return { ObserverState::XFixesUnavailable };

		constexpr std::array<std::string_view, 19> names{ "CLIPBOARD",
														  "TARGETS",
														  "INCR",
														  "EEPP_CLIPBOARD_TRANSFER",
														  "TIMESTAMP",
														  "MULTIPLE",
														  "ATOM_PAIR",
														  "UTF8_STRING",
														  "text/plain;charset=utf-8",
														  "text/plain",
														  "TEXT",
														  "CLIPBOARD_MANAGER",
														  "SAVE_TARGETS",
														  "MANAGER",
														  "NULL",
														  "DELETE",
														  "INSERT_PROPERTY",
														  "INSERT_SELECTION",
														  "EEPP_CLIPBOARD_TIME" };
		const std::array atoms{
			&mSelections[0].atom, &mTargets,		 &mIncr,		&mProperty,
			&mTimestamp,		  &mMultiple,		 &mAtomPair,	&mUtf8String,
			&mTextPlainUtf8,	  &mTextPlain,		 &mText,		&mManagerSelection,
			&mSaveTargets,		  &mManager,		 &mNull,		&mDelete,
			&mInsertProperty,	  &mInsertSelection, &mTimeProperty };
		static_assert( atoms.size() == names.size() );
		const auto interned = intern( names );
		if ( !interned )
			return failure();
		for ( size_t i = 0; i < atoms.size(); ++i )
			*atoms[i] = ( *interned )[i];

		mRoot = screen.data->root;
		mWindow = mXcb.generate_id( mConnection );
		constexpr Uint32 windowEvents = XCB_EVENT_MASK_PROPERTY_CHANGE;
		if ( auto error = check( mXcb.create_window_checked(
				 mConnection, XCB_COPY_FROM_PARENT, mWindow, mRoot, 0, 0, 1, 1, 0,
				 XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, XCB_CW_EVENT_MASK,
				 &windowEvents ) ) )
			return *error;

		constexpr Uint32 masks = XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
								 XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
								 XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE;
		for ( auto& selection : mSelections ) {
			if ( auto error = check( mXfixes->select_selection_input_checked(
					 mConnection, mWindow, selection.atom, masks ) ) )
				return *error;
		}
		if ( auto error = check( mXfixes->select_selection_input_checked(
				 mConnection, mWindow, mManagerSelection, masks ) ) )
			return *error;
		for ( auto& selection : mSelections ) {
			const auto request = mXcb.get_selection_owner( mConnection, selection.atom );
			XcbReply<xcb_get_selection_owner_reply_t> owner(
				mXcb.get_selection_owner_reply( mConnection, request, nullptr ), &std::free );
			if ( !owner )
				return failure();
			selection.snapshotSequence = request.sequence;
			selection.owner = owner->owner;
		}

		mWorker.accept();
		mOnStatus( { ObserverState::Ready } );
		for ( auto& selection : mSelections )
			emit( selection, ChangeReason::Initial );

		while ( !mWorker.isStopping() ) {
			const bool backlog = pumpEvents();
			if ( mPollError || mXcb.connection_has_error( mConnection ) )
				return failure( mPollError );
			expireTransfers();
			updateManager();
			if ( !mSaveRequests.empty() ) {
				const auto request = mSaveRequests.front();
				mSaveRequests.erase( mSaveRequests.begin() );
				notify( request, save( request ) );
			} else if ( auto request = mWorker.takeRead() ) {
				auto registration = request->cancel.onCancel( [this] { mWorker.wake(); } );
				auto result = read( *request );
				registration.reset();
				request->complete( std::move( result ) );
			} else if ( !backlog && !wait( transferTimeout() ) ) {
				return failure( mPollError );
			}
		}
		return { ObserverState::Disconnected };
	}

  private:
	struct TrackedSelection {
		Uint64 generation{ 0 };
		xcb_atom_t atom;
		unsigned snapshotSequence{ 0 };
		xcb_window_t owner{ XCB_NONE };
		xcb_timestamp_t changedAt{ XCB_CURRENT_TIME };
		Selection kind;
		std::optional<OwnedContent> published{}; // Set while this module owns the selection.
	};

	/** An acquisition whose XFixes event has not been handled yet. */
	struct Acquisition {
		OwnedContent content;
		Selection selection;
		unsigned sequence;
		Uint64 generation{ 0 }; // Set by the event.
	};

	struct Conversion {
		const ClipboardRead& request;
		const TrackedSelection& selection;
		xcb_window_t requestor{ XCB_NONE };
		xcb_atom_t target{ XCB_NONE };
		xcb_timestamp_t time{ XCB_CURRENT_TIME };
		unsigned createSequence{ 0 };
		unsigned convertSequence{ 0 };
		unsigned deleteSequence{ 0 };
		std::optional<xcb_atom_t> responseProperty{};
		bool chunkReady{ false };
		bool nativeFailure{ false };
	};

	/** Content that a requestor is taking in pieces: it deletes the property to get the next. */
	struct Transfer {
		xcb_window_t requestor;
		xcb_atom_t property;
		xcb_atom_t type;
		Uint8 width;
		std::string_view remaining;
		std::shared_ptr<const void> owner; // Keeps the bytes.
		TimePoint deadline;
	};

	/** Publications and requests for published content are served here, so they also progress while
	 * a read waits for another owner, or reads this module's own content.
	 * @return Whether to poll again before waiting on the descriptor. */
	bool pumpEvents( Conversion* conversion = nullptr, bool queuedOnly = false ) {
		if ( !queuedOnly ) {
			while ( auto publication = mWorker.takePublication() ) {
				auto result = publish( *publication, conversion );
				publication->complete( std::move( result ) );
			}
		}
		const auto pollEvent = queuedOnly ? mXcb.poll_for_queued_event : mXcb.poll_for_event;
		// Serving a request waits for server replies. That can buffer the reply or the events the
		// caller is waiting for, and the descriptor would not signal them again.
		bool served = false;
		for ( unsigned i = 0; i < EventBatch; ++i ) {
			const XcbReply<xcb_generic_event_t> event( pollEvent( mConnection ), &std::free );
			if ( !event )
				return served;
			// Synthetic SendEvent messages have the high bit set and match none of these.
			if ( event->response_type == mEventType ) {
				handle( *event );
			} else if ( event->response_type == XCB_SELECTION_REQUEST ) {
				serve( *event );
				served = true;
			} else {
				if ( event->response_type == XCB_PROPERTY_NOTIFY )
					handleProperty( *event );
				else if ( event->response_type == XCB_DESTROY_NOTIFY )
					handleDestruction( *event );
				if ( conversion )
					handleConversion( *event, *conversion );
			}
		}
		return true;
	}

	bool wait( int timeout ) {
		pollfd descriptors[]{ { mWorker.wakeDescriptor(), POLLIN, 0 },
							  { mXcb.get_file_descriptor( mConnection ), POLLIN, 0 } };
		const auto result = poll( descriptors, 2, timeout );
		if ( result < 0 ) {
			if ( errno == EINTR )
				return true;
			mPollError = errno;
			return false;
		}
		if ( descriptors[0].revents & POLLIN )
			mWorker.clearWake();
		// Let libxcb process an X socket hangup, including events already buffered.
		return true;
	}

	std::optional<ReadError> interrupted( const Conversion& conversion ) const {
		if ( mWorker.isStopping() || conversion.request.cancel.isCancellationRequested() )
			return ReadError::Cancelled;
		if ( mXcb.connection_has_error( mConnection ) )
			return ReadError::Unavailable;
		if ( mPollError || conversion.nativeFailure )
			return ReadError::NativeFailure;
		if ( conversion.request.generation != conversion.selection.generation )
			return ReadError::Stale;
		if ( std::chrono::steady_clock::now() >= conversion.request.deadline )
			return ReadError::Timeout;
		return {};
	}

	void waitForConversion( const Conversion& conversion ) {
		const auto remaining = conversion.request.deadline - std::chrono::steady_clock::now();
		if ( remaining <= std::chrono::steady_clock::duration::zero() )
			return;
		const auto ms = std::chrono::ceil<std::chrono::milliseconds>( remaining ).count();
		wait( static_cast<int>( std::min<std::chrono::milliseconds::rep>( ms, INT_MAX ) ) );
	}

	template <typename T>
	Result<XcbReply<T>, ReadError> reply( unsigned sequence, Conversion& conversion,
										  ReadError protocolError = ReadError::NativeFailure ) {
		for ( ;; ) {
			const bool backlog = pumpEvents( &conversion );
			if ( const auto error = interrupted( conversion ) ) {
				mXcb.discard_reply( mConnection, sequence );
				return Err( *error );
			}
			void* data = nullptr;
			xcb_generic_error_t* error = nullptr;
			if ( mXcb.poll_for_reply( mConnection, sequence, &data, &error ) ) {
				XcbReply<T> result( static_cast<T*>( data ), &std::free );
				std::free( error );
				// Polling for a reply can queue events ordered before the reply.
				while ( pumpEvents( &conversion ) && !interrupted( conversion ) ) {
				}
				if ( const auto stop = interrupted( conversion ) )
					return Err( *stop );
				if ( !result )
					return Err( protocolError );
				return Ok( std::move( result ) );
			}
			if ( !backlog && !pumpEvents( &conversion, true ) && !interrupted( conversion ) )
				waitForConversion( conversion );
		}
	}

	template <typename Ready>
	std::optional<ReadError> waitForEvent( Conversion& conversion, Ready ready ) {
		for ( ;; ) {
			const bool backlog = pumpEvents( &conversion );
			if ( auto error = interrupted( conversion ) )
				return error;
			if ( ready() )
				return {};
			if ( !backlog )
				waitForConversion( conversion );
		}
	}

	/** @return Nothing if the connection failed. */
	std::optional<std::vector<xcb_atom_t>> intern( std::span<const std::string_view> names ) const {
		std::vector<xcb_intern_atom_cookie_t> cookies;
		for ( const auto name : names )
			cookies.push_back( mXcb.intern_atom( mConnection, false, name.size(), name.data() ) );
		std::vector<xcb_atom_t> atoms;
		bool failed = false;
		for ( const auto cookie : cookies ) {
			const XcbReply<xcb_intern_atom_reply_t> atom(
				mXcb.intern_atom_reply( mConnection, cookie, nullptr ), &std::free );
			failed = failed || !atom;
			atoms.push_back( atom ? atom->atom : static_cast<xcb_atom_t>( XCB_NONE ) );
		}
		return failed ? std::nullopt : std::optional( std::move( atoms ) );
	}

	ClipboardRead::Result read( const ClipboardRead& request );
	Result<PropertyData, ReadError> request( Conversion& conversion, xcb_atom_t target,
											 size_t limit );
	Result<PropertyData, ReadError> convert( Conversion& conversion, size_t limit );
	std::optional<ReadError> fence( Conversion& conversion );
	Result<Offer, ReadError> formats( const ClipboardData& bytes, Conversion& conversion );
	void handleConversion( const xcb_generic_event_t& event, Conversion& conversion ) const;

	ClipboardPublication::Result publish( ClipboardPublication& publication,
										  Conversion* conversion );
	ClipboardPublication::Result acquire( Selection kind, OwnedContent content,
										  Conversion* conversion );
	std::optional<xcb_timestamp_t> serverTime( Conversion* conversion );
	PublishError publishError() const;
	void handleProperty( const xcb_generic_event_t& event );
	void handleDestruction( const xcb_generic_event_t& event );
	void serve( const xcb_generic_event_t& event );
	void notify( const xcb_selection_request_event_t& request, bool converted ) const;
	bool serveTarget( const OwnedContent& content, xcb_window_t requestor, xcb_atom_t target,
					  xcb_atom_t property );
	bool serveMultiple( const OwnedContent& content, xcb_window_t requestor, xcb_atom_t property );
	bool store( xcb_window_t requestor, xcb_atom_t property, xcb_atom_t type, Uint8 format,
				const void* data, size_t count ) const;

	bool startTransfer( const OwnedContent& content, const OwnedContent::Target& target,
						xcb_window_t requestor, xcb_atom_t property );
	void endTransfer( std::vector<Transfer>::iterator transfer );
	void expireTransfers();
	int transferTimeout() const;

	/** Obsolete requestors name no property and expect the reply in the target's name. */
	static xcb_atom_t replyProperty( const xcb_selection_request_event_t& request ) {
		return request.property == XCB_NONE ? request.target : request.property;
	}

	/** Largest property that fits in a request. BIG-REQUESTS adds one length word to the header. */
	size_t maxPropertyBytes() const {
		constexpr size_t header = sizeof( xcb_change_property_request_t ) + sizeof( Uint32 );
		const size_t request = size_t{ mXcb.get_maximum_request_length( mConnection ) } * 4;
		return request > header ? request - header : 0;
	}

	/** A multiple of the size of any unit. */
	size_t chunkBytes() const { return std::min( maxPropertyBytes(), ChunkBytes ) & ~size_t{ 3 }; }

	bool isOwnWindow( xcb_window_t window ) const;

	void updateManager();
	bool acquireManager();
	void serveManager( const xcb_selection_request_event_t& request );
	bool save( const xcb_selection_request_event_t& request );
	void setManagerState( ManagerState state );

	ObserverStatus failure( int nativeError = 0 ) const {
		const int connectionError = mXcb.connection_has_error( mConnection );
		if ( connectionError )
			return { ObserverState::Disconnected, connectionError };
		return { ObserverState::NativeFailure, nativeError };
	}

	std::optional<ObserverStatus> check( xcb_void_cookie_t cookie ) const {
		const XcbReply<xcb_generic_error_t> error( mXcb.request_check( mConnection, cookie ),
												   &std::free );
		if ( error || mXcb.connection_has_error( mConnection ) )
			return failure( error ? error->error_code : 0 );
		return {};
	}

	void emit( TrackedSelection& selection, ChangeReason reason ) {
		mOnChange( { ++selection.generation, selection.kind, reason, selection.owner != XCB_NONE,
					 selection.published.has_value() } );
	}

	void handle( const xcb_generic_event_t& event ) {
		// Synthetic SendEvent messages have the high bit set. Only the server reports ownership.
		if ( event.response_type != mEventType )
			return;
		xcb_xfixes_selection_notify_event_t change;
		std::memcpy( &change, &event, sizeof( change ) );
		if ( change.window != mWindow )
			return;
		if ( change.selection == mManagerSelection ) {
			mManagerOwner = change.owner;
			return;
		}

		for ( auto& selection : mSelections ) {
			// XCB queues events while waiting for replies. The snapshot supersedes events
			// generated before the server processed GetSelectionOwner for this selection.
			if ( selection.atom != change.selection ||
				 event.full_sequence < selection.snapshotSequence )
				continue;
			selection.owner = change.owner;
			selection.changedAt = change.timestamp;
			// Requests queued before this event were for the previous content. The event has the
			// sequence of the request that caused it only if this connection made that request.
			selection.published.reset();
			if ( mAcquisition && !mAcquisition->generation &&
				 mAcquisition->selection == selection.kind && change.owner == mWindow &&
				 event.full_sequence == mAcquisition->sequence ) {
				selection.published.emplace( std::move( mAcquisition->content ) );
				mAcquisition->generation = selection.generation + 1;
			}
			switch ( change.subtype ) {
				case XCB_XFIXES_SELECTION_EVENT_SET_SELECTION_OWNER:
					emit( selection, selection.owner != XCB_NONE ? ChangeReason::OwnerSet
																 : ChangeReason::Cleared );
					break;
				case XCB_XFIXES_SELECTION_EVENT_SELECTION_WINDOW_DESTROY:
					emit( selection, ChangeReason::OwnerWindowDestroyed );
					break;
				case XCB_XFIXES_SELECTION_EVENT_SELECTION_CLIENT_CLOSE:
					emit( selection, ChangeReason::OwnerDisconnected );
					break;
			}
			return;
		}
	}

	X11ClipboardObserver& mWorker;
	const XcbApi& mXcb;
	const XfixesApi* mXfixes{ nullptr };
	xcb_connection_t* mConnection;
	const Observer::ChangeCallback& mOnChange;
	const Observer::StatusCallback& mOnStatus;
	std::array<TrackedSelection, 2> mSelections{ {
		{ .atom = XCB_ATOM_NONE, .kind = Selection::Clipboard },
		{ .atom = XCB_ATOM_PRIMARY, .kind = Selection::Primary },
	} };
	xcb_window_t mWindow{ XCB_NONE };
	xcb_window_t mRoot{ XCB_NONE };
	xcb_atom_t mTargets{ XCB_NONE };
	xcb_atom_t mIncr{ XCB_NONE };
	xcb_atom_t mProperty{ XCB_NONE };
	xcb_atom_t mTimestamp{ XCB_NONE };
	xcb_atom_t mMultiple{ XCB_NONE };
	xcb_atom_t mAtomPair{ XCB_NONE };
	xcb_atom_t mUtf8String{ XCB_NONE };
	xcb_atom_t mTextPlainUtf8{ XCB_NONE };
	xcb_atom_t mTextPlain{ XCB_NONE };
	xcb_atom_t mText{ XCB_NONE };
	xcb_atom_t mManagerSelection{ XCB_NONE };
	xcb_atom_t mSaveTargets{ XCB_NONE };
	xcb_atom_t mManager{ XCB_NONE };
	xcb_atom_t mNull{ XCB_NONE };
	xcb_atom_t mDelete{ XCB_NONE };
	xcb_atom_t mInsertProperty{ XCB_NONE };
	xcb_atom_t mInsertSelection{ XCB_NONE };
	xcb_atom_t mTimeProperty{ XCB_NONE };
	std::vector<Transfer> mTransfers;
	std::vector<xcb_selection_request_event_t> mSaveRequests;
	xcb_window_t mManagerOwner{ XCB_NONE }; // Followed while it is requested.
	xcb_timestamp_t mManagerSince{ XCB_CURRENT_TIME };
	ManagerState mManagerState{ ManagerState::Off };
	std::optional<Acquisition> mAcquisition;
	std::optional<xcb_timestamp_t> mServerTime;
	int mPollError{ 0 };
	Uint8 mEventType{ 0 };
};

ClipboardRead::Result X11ClipboardObserver::Monitor::read( const ClipboardRead& request ) {
	const auto& selection = mSelections[static_cast<size_t>( request.selection )];
	Conversion conversion{ request, selection };
	while ( pumpEvents( &conversion ) && !interrupted( conversion ) ) {
	}
	if ( auto error = interrupted( conversion ) )
		return Err( *error );
	if ( selection.owner == XCB_NONE )
		return Err( ReadError::NoSelection );

	const bool enumerate = request.format.empty();
	auto target = mTargets;
	if ( !enumerate ) {
		// These targets perform actions on the selection instead of returning its bytes.
		constexpr std::string_view actions[]{ "DELETE", "INSERT_PROPERTY", "INSERT_SELECTION",
											  "MULTIPLE", "SAVE_TARGETS" };
		if ( std::find( std::begin( actions ), std::end( actions ), request.format ) !=
			 std::end( actions ) )
			return Err( ReadError::UnsupportedFormat );
		const auto cookie =
			mXcb.intern_atom( mConnection, true, request.format.size(), request.format.data() );
		mXcb.flush( mConnection );
		auto atom = reply<xcb_intern_atom_reply_t>( cookie.sequence, conversion );
		if ( !atom )
			return Err( atom.error() );
		target = ( *atom )->atom;
		if ( target == XCB_NONE || target == mTargets || target == mIncr )
			return Err( ReadError::UnsupportedFormat );
	}

	auto data = this->request( conversion, target,
							   enumerate ? MaxFormats * sizeof( xcb_atom_t ) : request.maxBytes );
	if ( !data )
		return Err( data.error() );
	const auto type = enumerate ? static_cast<xcb_atom_t>( XCB_ATOM_ATOM ) : target;
	if ( data->type != type || data->width != ( enumerate ? 32 : 8 ) )
		return Err( ReadError::InvalidData );

	ClipboardRead::Result result = Err( ReadError::NativeFailure );
	if ( enumerate ) {
		auto offer = formats( data->bytes, conversion );
		if ( !offer )
			return Err( offer.error() );
		result = Ok( std::move( offer ).value() );
	} else {
		result = Ok( std::move( data->bytes ) );
	}
	if ( const auto error = fence( conversion ) )
		return Err( *error );
	return result;
}

/** Converts the selection to a target, without checking the type that the owner chose. */
Result<PropertyData, ReadError>
X11ClipboardObserver::Monitor::request( Conversion& conversion, xcb_atom_t target, size_t limit ) {
	conversion.target = target;
	conversion.time = conversion.selection.changedAt;
	conversion.convertSequence = conversion.deleteSequence = 0;
	conversion.responseProperty.reset();
	conversion.requestor = mXcb.generate_id( mConnection );
	if ( conversion.requestor == static_cast<xcb_window_t>( -1 ) )
		return Err( ReadError::NativeFailure );
	constexpr Uint32 events = XCB_EVENT_MASK_PROPERTY_CHANGE;
	conversion.createSequence =
		mXcb.create_window( mConnection, XCB_COPY_FROM_PARENT, conversion.requestor, mRoot, 0, 0, 1,
							1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
							XCB_CW_EVENT_MASK, &events )
			.sequence;
	auto data = convert( conversion, limit );
	// A fresh window per conversion keeps late replies away from subsequent reads.
	mXcb.destroy_window( mConnection, conversion.requestor );
	mXcb.flush( mConnection );
	std::erase_if( mTransfers, [&conversion]( const Transfer& transfer ) {
		return transfer.requestor == conversion.requestor;
	} );
	conversion.requestor = XCB_NONE;
	return data;
}

/** Fences server events, including reacquisition by the same owner window. */
std::optional<ReadError> X11ClipboardObserver::Monitor::fence( Conversion& conversion ) {
	const auto cookie = mXcb.get_selection_owner( mConnection, conversion.selection.atom );
	mXcb.flush( mConnection );
	auto owner = reply<xcb_get_selection_owner_reply_t>( cookie.sequence, conversion );
	if ( !owner )
		return owner.error();
	if ( ( *owner )->owner != conversion.selection.owner )
		return ReadError::Stale;
	return {};
}

Result<PropertyData, ReadError> X11ClipboardObserver::Monitor::convert( Conversion& conversion,
																		size_t limit ) {
	conversion.convertSequence =
		mXcb.convert_selection( mConnection, conversion.requestor, conversion.selection.atom,
								conversion.target, mProperty, conversion.time )
			.sequence;
	mXcb.flush( mConnection );
	if ( auto error =
			 waitForEvent( conversion, [&] { return conversion.responseProperty.has_value(); } ) )
		return Err( *error );
	if ( *conversion.responseProperty == XCB_NONE )
		return Err( ReadError::UnsupportedFormat );
	if ( *conversion.responseProperty != mProperty )
		return Err( ReadError::InvalidData );

	PropertyData result;
	auto& data = result.bytes;
	bool incremental = false;
	for ( ;; ) {
		// GetProperty counts 32-bit units. The first reply also needs room for an INCR header.
		const size_t remaining = limit - data.size();
		const size_t count =
			( ( incremental ? remaining : std::max<size_t>( 4, remaining ) ) + 3 ) / 4;
		const auto cookie = mXcb.get_property( mConnection, false, conversion.requestor, mProperty,
											   XCB_GET_PROPERTY_TYPE_ANY, 0, count );
		mXcb.flush( mConnection );
		auto property = reply<xcb_get_property_reply_t>( cookie.sequence, conversion );
		if ( !property )
			return Err( property.error() );
		const auto* value = property->get();
		const size_t size = mXcb.get_property_value_length( value );
		if ( !incremental && value->type == mIncr ) {
			if ( value->format != 32 || size != sizeof( Uint32 ) || value->bytes_after )
				return Err( ReadError::InvalidData );
			Uint32 lowerBound;
			std::memcpy( &lowerBound, mXcb.get_property_value( value ), sizeof( lowerBound ) );
			if ( lowerBound > remaining )
				return Err( ReadError::TooLarge );
		} else {
			// The type is the same for every piece. The last one, empty, can have none.
			if ( result.type == XCB_NONE ) {
				if ( value->type == XCB_NONE )
					return Err( ReadError::InvalidData );
				result.type = value->type;
				result.width = value->format;
			} else if ( size != 0 &&
						( value->type != result.type || value->format != result.width ) ) {
				return Err( ReadError::InvalidData );
			}
			if ( size > remaining || value->bytes_after )
				return Err( ReadError::TooLarge );
			if ( size != 0 ) {
				const auto* bytes = static_cast<const Uint8*>( mXcb.get_property_value( value ) );
				if ( incremental && data.size() + size > data.capacity() ) {
					// Avoid growing beyond the byte limit, and allocate only for observed data.
					data.reserve(
						std::min( limit, std::max( data.size() + size, data.capacity() * 2 ) ) );
				}
				data.insert( data.end(), bytes, bytes + size );
			}
			if ( !incremental || size == 0 ) {
				mXcb.delete_property( mConnection, conversion.requestor, mProperty );
				return Ok( std::move( result ) );
			}
		}
		incremental = true;
		conversion.chunkReady = false;
		conversion.deleteSequence =
			mXcb.delete_property( mConnection, conversion.requestor, mProperty ).sequence;
		mXcb.flush( mConnection );
		if ( auto error = waitForEvent( conversion, [&] { return conversion.chunkReady; } ) )
			return Err( *error );
	}
}

Result<Offer, ReadError> X11ClipboardObserver::Monitor::formats( const ClipboardData& bytes,
																 Conversion& conversion ) {
	Offer offer{ conversion.request.generation, conversion.request.selection, {} };
	offer.formats.reserve( bytes.size() / sizeof( xcb_atom_t ) );
	for ( size_t offset = 0; offset < bytes.size(); offset += sizeof( xcb_atom_t ) ) {
		xcb_atom_t atom;
		std::memcpy( &atom, bytes.data() + offset, sizeof( atom ) );
		const auto cookie = mXcb.get_atom_name( mConnection, atom );
		mXcb.flush( mConnection );
		auto name =
			reply<xcb_get_atom_name_reply_t>( cookie.sequence, conversion, ReadError::InvalidData );
		if ( !name )
			return Err( name.error() );
		const size_t size = mXcb.get_atom_name_name_length( name->get() );
		if ( size > MaxFormatName )
			return Err( ReadError::TooLarge );
		const std::string_view format( mXcb.get_atom_name_name( name->get() ), size );
		if ( format.empty() || format.find( '\0' ) != std::string_view::npos )
			return Err( ReadError::InvalidData );
		if ( std::find( offer.formats.begin(), offer.formats.end(), format ) ==
			 offer.formats.end() )
			offer.formats.emplace_back( format );
	}
	return Ok( std::move( offer ) );
}

void X11ClipboardObserver::Monitor::handleConversion( const xcb_generic_event_t& event,
													  Conversion& conversion ) const {
	if ( conversion.requestor == XCB_NONE )
		return;
	if ( event.response_type == 0 ) {
		const auto sequence = event.full_sequence;
		if ( sequence == conversion.createSequence || sequence == conversion.convertSequence ||
			 sequence == conversion.deleteSequence )
			conversion.nativeFailure = true;
		return;
	}
	const auto type = event.response_type & 0x7f;
	if ( type == XCB_SELECTION_NOTIFY && !conversion.responseProperty ) {
		xcb_selection_notify_event_t selection;
		std::memcpy( &selection, &event, sizeof( selection ) );
		if ( selection.requestor == conversion.requestor &&
			 selection.selection == conversion.selection.atom &&
			 selection.target == conversion.target &&
			 ( conversion.time == XCB_CURRENT_TIME || selection.time == conversion.time ) )
			conversion.responseProperty = selection.property;
	} else if ( event.response_type == XCB_PROPERTY_NOTIFY && conversion.deleteSequence &&
				event.full_sequence >= conversion.deleteSequence ) {
		xcb_property_notify_event_t property;
		std::memcpy( &property, &event, sizeof( property ) );
		if ( property.window == conversion.requestor && property.atom == mProperty &&
			 property.state == XCB_PROPERTY_NEW_VALUE )
			conversion.chunkReady = true;
	}
}

PublishError X11ClipboardObserver::Monitor::publishError() const {
	return mXcb.connection_has_error( mConnection ) ? PublishError::Unavailable
													: PublishError::NativeFailure;
}

ClipboardPublication::Result
X11ClipboardObserver::Monitor::publish( ClipboardPublication& publication,
										Conversion* conversion ) {
	auto created = PublishedContent::create( std::move( publication.content ) );
	if ( !created )
		return Err( created.error() );
	const auto content = std::move( created ).value();
	OwnedContent owned{ content, {} };
	if ( content->text ) {
		const auto& text = *content->text;
		owned.targets = { { mUtf8String, mUtf8String, 8, text.utf8 },
						  { mTextPlainUtf8, mTextPlainUtf8, 8, text.utf8 } };
		// TEXT lets the owner choose the encoding, and the property type reports it.
		if ( text.latin1 ) {
			owned.targets.push_back( { mText, XCB_ATOM_STRING, 8, text.asLatin1() } );
			owned.targets.push_back( { XCB_ATOM_STRING, XCB_ATOM_STRING, 8, text.asLatin1() } );
		} else {
			owned.targets.push_back( { mText, mUtf8String, 8, text.utf8 } );
		}
		// Without a charset parameter, text/plain is US-ASCII.
		if ( text.ascii )
			owned.targets.push_back( { mTextPlain, mTextPlain, 8, text.utf8 } );
	}
	std::vector<std::string_view> names;
	for ( const auto& format : content->formats )
		names.emplace_back( format.name );
	const auto atoms = intern( names );
	if ( !atoms )
		return Err( publishError() );
	for ( size_t i = 0; i < names.size(); ++i ) {
		owned.targets.push_back(
			{ ( *atoms )[i], ( *atoms )[i], 8, viewOf( content->formats[i].data ) } );
	}
	return acquire( publication.selection, std::move( owned ), conversion );
}

/** ICCCM requires a real server time to acquire a selection. A zero-length append reports it in a
 * PropertyNotify that precedes the reply to the check. */
std::optional<xcb_timestamp_t> X11ClipboardObserver::Monitor::serverTime( Conversion* conversion ) {
	mServerTime.reset();
	const auto append =
		mXcb.change_property_checked( mConnection, XCB_PROP_MODE_APPEND, mWindow, mTimeProperty,
									  XCB_ATOM_INTEGER, 32, 0, nullptr );
	if ( check( append ) )
		return {};
	while ( !mServerTime && pumpEvents( conversion, true ) ) {
	}
	return mServerTime;
}

ClipboardPublication::Result X11ClipboardObserver::Monitor::acquire( Selection kind,
																	 OwnedContent content,
																	 Conversion* conversion ) {
	const auto time = serverTime( conversion );
	if ( !time )
		return Err( publishError() );
	const auto& selection = mSelections[static_cast<size_t>( kind )];
	content.acquiredAt = *time;
	const auto acquire = mXcb.set_selection_owner( mConnection, mWindow, selection.atom, *time );
	mAcquisition.emplace( Acquisition{ std::move( content ), kind, acquire.sequence } );
	const auto request = mXcb.get_selection_owner( mConnection, selection.atom );
	const XcbReply<xcb_get_selection_owner_reply_t> owner(
		mXcb.get_selection_owner_reply( mConnection, request, nullptr ), &std::free );
	// The ownership event precedes the reply.
	while ( !mAcquisition->generation && pumpEvents( conversion, true ) ) {
	}
	const auto generation = mAcquisition->generation;
	mAcquisition.reset();
	if ( !owner )
		return Err( publishError() );
	if ( !generation || owner->owner != mWindow )
		return Err( PublishError::NotAcquired );
	return Ok( generation );
}

void X11ClipboardObserver::Monitor::handleProperty( const xcb_generic_event_t& event ) {
	xcb_property_notify_event_t property;
	std::memcpy( &property, &event, sizeof( property ) );
	if ( property.window == mWindow && property.atom == mTimeProperty )
		mServerTime = property.time;
	if ( property.state != XCB_PROPERTY_DELETE )
		return;
	const auto transfer = std::ranges::find_if( mTransfers, [&property]( const auto& transfer ) {
		return transfer.requestor == property.window && transfer.property == property.atom;
	} );
	if ( transfer == mTransfers.end() )
		return;
	// The requestor took the previous piece. An empty one ends the transfer.
	const auto size = std::min( transfer->remaining.size(), chunkBytes() );
	mXcb.change_property( mConnection, XCB_PROP_MODE_REPLACE, transfer->requestor,
						  transfer->property, transfer->type, transfer->width,
						  size / ( transfer->width / 8 ), transfer->remaining.data() );
	transfer->remaining.remove_prefix( size );
	transfer->deadline = std::chrono::steady_clock::now() + TransferTimeout;
	if ( size == 0 )
		endTransfer( transfer );
	mXcb.flush( mConnection );
}

void X11ClipboardObserver::Monitor::handleDestruction( const xcb_generic_event_t& event ) {
	xcb_destroy_notify_event_t destroyed;
	std::memcpy( &destroyed, &event, sizeof( destroyed ) );
	std::erase_if( mTransfers, [&destroyed]( const Transfer& transfer ) {
		return transfer.requestor == destroyed.window;
	} );
}

void X11ClipboardObserver::Monitor::serve( const xcb_generic_event_t& event ) {
	xcb_selection_request_event_t request;
	std::memcpy( &request, &event, sizeof( request ) );
	if ( request.selection == mManagerSelection ) {
		serveManager( request );
		return;
	}
	const auto selection =
		std::find_if( mSelections.begin(), mSelections.end(), [&]( const auto& tracked ) {
			return tracked.atom == request.selection && request.owner == mWindow;
		} );
	bool converted = false;
	if ( selection != mSelections.end() && selection->published ) {
		const auto& content = *selection->published;
		// Server times wrap around. Content acquired after the requested time is not what the
		// requestor asked for.
		const bool current = request.time == XCB_CURRENT_TIME ||
							 static_cast<Int32>( request.time - content.acquiredAt ) >= 0;
		if ( current && request.target == mMultiple ) {
			converted = request.property != XCB_NONE &&
						serveMultiple( content, request.requestor, request.property );
		} else if ( current ) {
			converted =
				serveTarget( content, request.requestor, request.target, replyProperty( request ) );
		}
	}
	notify( request, converted );
}

void X11ClipboardObserver::Monitor::notify( const xcb_selection_request_event_t& request,
											bool converted ) const {
	// SendEvent always transmits 32 bytes. The notify structure is shorter.
	std::array<char, 32> message{};
	xcb_selection_notify_event_t notify{};
	static_assert( sizeof( notify ) <= message.size() );
	notify.response_type = XCB_SELECTION_NOTIFY;
	notify.time = request.time;
	notify.requestor = request.requestor;
	notify.selection = request.selection;
	notify.target = request.target;
	notify.property = converted ? replyProperty( request ) : static_cast<xcb_atom_t>( XCB_NONE );
	std::memcpy( message.data(), &notify, sizeof( notify ) );
	mXcb.send_event( mConnection, false, request.requestor, XCB_EVENT_MASK_NO_EVENT,
					 message.data() );
	mXcb.flush( mConnection );
}

bool X11ClipboardObserver::Monitor::serveTarget( const OwnedContent& content,
												 xcb_window_t requestor, xcb_atom_t target,
												 xcb_atom_t property ) {
	if ( target == mTargets ) {
		std::vector<xcb_atom_t> targets{ mTargets, mTimestamp, mMultiple };
		for ( const auto& offered : content.targets )
			targets.push_back( offered.atom );
		return store( requestor, property, XCB_ATOM_ATOM, 32, targets.data(), targets.size() );
	}
	if ( target == mTimestamp )
		return store( requestor, property, XCB_ATOM_INTEGER, 32, &content.acquiredAt, 1 );
	const auto* found = content.find( target );
	if ( !found )
		return false;
	if ( found->bytes.size() > std::min( maxPropertyBytes(), MaxPropertyBytes ) )
		return startTransfer( content, *found, requestor, property );
	return store( requestor, property, found->type, found->width, found->bytes.data(),
				  found->bytes.size() / ( found->width / 8 ) );
}

bool X11ClipboardObserver::Monitor::serveMultiple( const OwnedContent& content,
												   xcb_window_t requestor, xcb_atom_t property ) {
	std::array<xcb_atom_t, MaxMultiplePairs * 2> pairs;
	const auto cookie = mXcb.get_property( mConnection, false, requestor, property,
										   XCB_GET_PROPERTY_TYPE_ANY, 0, pairs.size() );
	const XcbReply<xcb_get_property_reply_t> reply(
		mXcb.get_property_reply( mConnection, cookie, nullptr ), &std::free );
	if ( !reply || reply->format != 32 || reply->bytes_after || reply->value_len % 2 != 0 )
		return false;
	const size_t count = reply->value_len;
	std::memcpy( pairs.data(), mXcb.get_property_value( reply.get() ), count * sizeof( pairs[0] ) );

	bool failed = false;
	for ( size_t i = 0; i < count; i += 2 ) {
		// A nested MULTIPLE is refused, and so is a pair that would overwrite this list.
		if ( pairs[i] == mMultiple || pairs[i + 1] == XCB_NONE || pairs[i + 1] == property ||
			 !serveTarget( content, requestor, pairs[i], pairs[i + 1] ) ) {
			pairs[i] = XCB_NONE;
			failed = true;
		}
	}
	return !failed || store( requestor, property, mAtomPair, 32, pairs.data(), count );
}

bool X11ClipboardObserver::Monitor::store( xcb_window_t requestor, xcb_atom_t property,
										   xcb_atom_t type, Uint8 format, const void* data,
										   size_t count ) const {
	// The requestor can disappear at any time, and the server can run out of memory. Only
	// acknowledge conversions that the server stored.
	return !check( mXcb.change_property_checked( mConnection, XCB_PROP_MODE_REPLACE, requestor,
												 property, type, format, count, data ) );
}

bool X11ClipboardObserver::Monitor::isOwnWindow( xcb_window_t window ) const {
	const auto* setup = mXcb.get_setup( mConnection );
	return ( window & ~setup->resource_id_mask ) == setup->resource_id_base;
}

bool X11ClipboardObserver::Monitor::startTransfer( const OwnedContent& content,
												   const OwnedContent::Target& target,
												   xcb_window_t requestor, xcb_atom_t property ) {
	std::erase_if( mTransfers, [&]( const Transfer& transfer ) {
		return transfer.requestor == requestor && transfer.property == property;
	} );
	if ( mTransfers.size() == MaxTransfers )
		return false;
	// The windows of this connection already report their properties, and have a single event mask.
	if ( !isOwnWindow( requestor ) ) {
		constexpr Uint32 events = XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY;
		mXcb.change_window_attributes( mConnection, requestor, XCB_CW_EVENT_MASK, &events );
	}
	const auto size = static_cast<Uint32>( target.bytes.size() );
	if ( !store( requestor, property, mIncr, 32, &size, 1 ) )
		return false;
	mTransfers.push_back( { requestor, property, target.type, target.width, target.bytes,
							content.owner, std::chrono::steady_clock::now() + TransferTimeout } );
	return true;
}

void X11ClipboardObserver::Monitor::endTransfer( std::vector<Transfer>::iterator transfer ) {
	const auto requestor = transfer->requestor;
	mTransfers.erase( transfer );
	if ( !isOwnWindow( requestor ) &&
		 std::ranges::find( mTransfers, requestor, &Transfer::requestor ) == mTransfers.end() ) {
		constexpr Uint32 events = XCB_EVENT_MASK_NO_EVENT;
		mXcb.change_window_attributes( mConnection, requestor, XCB_CW_EVENT_MASK, &events );
	}
}

void X11ClipboardObserver::Monitor::expireTransfers() {
	const auto now = std::chrono::steady_clock::now();
	for ( size_t i = mTransfers.size(); i-- > 0; ) {
		if ( now >= mTransfers[i].deadline )
			endTransfer( mTransfers.begin() + i );
	}
}

int X11ClipboardObserver::Monitor::transferTimeout() const {
	if ( mTransfers.empty() )
		return -1;
	const auto deadline = std::ranges::min_element( mTransfers, {}, &Transfer::deadline )->deadline;
	const auto remaining =
		std::chrono::ceil<std::chrono::milliseconds>( deadline - std::chrono::steady_clock::now() );
	return static_cast<int>( std::max<std::chrono::milliseconds::rep>( remaining.count(), 0 ) );
}

void X11ClipboardObserver::Monitor::setManagerState( ManagerState state ) {
	if ( std::exchange( mManagerState, state ) != state )
		mOnStatus( { ObserverState::Ready, 0, true, state } );
}

void X11ClipboardObserver::Monitor::updateManager() {
	if ( !mWorker.isManagerRequested() ) {
		if ( mManagerState == ManagerState::Active ) {
			mXcb.set_selection_owner( mConnection, XCB_NONE, mManagerSelection, mManagerSince );
			mXcb.flush( mConnection );
		}
		setManagerState( ManagerState::Off );
		return;
	}
	if ( mManagerState == ManagerState::Active && mManagerOwner == mWindow )
		return;
	if ( mManagerState != ManagerState::Occupied || mManagerOwner == XCB_NONE )
		setManagerState( acquireManager() ? ManagerState::Active : ManagerState::Occupied );
}

bool X11ClipboardObserver::Monitor::acquireManager() {
	const auto time = serverTime( nullptr );
	if ( !time )
		return false;
	const auto owner = [this]() -> xcb_window_t {
		const XcbReply<xcb_get_selection_owner_reply_t> reply(
			mXcb.get_selection_owner_reply(
				mConnection, mXcb.get_selection_owner( mConnection, mManagerSelection ), nullptr ),
			&std::free );
		return reply ? reply->owner : static_cast<xcb_window_t>( XCB_NONE );
	};
	// Nobody can take it between the check and the request.
	mXcb.grab_server( mConnection );
	if ( owner() == XCB_NONE )
		mXcb.set_selection_owner( mConnection, mWindow, mManagerSelection, *time );
	mXcb.ungrab_server( mConnection );
	mManagerOwner = owner();
	if ( mManagerOwner != mWindow )
		return false;
	mManagerSince = *time;

	// ICCCM: new managers announce themselves to the clients of the root window.
	std::array<char, 32> message{};
	xcb_client_message_event_t announcement{};
	static_assert( sizeof( announcement ) == message.size() );
	announcement.response_type = XCB_CLIENT_MESSAGE;
	announcement.format = 32;
	announcement.window = mRoot;
	announcement.type = mManager;
	announcement.data.data32[0] = *time;
	announcement.data.data32[1] = mManagerSelection;
	announcement.data.data32[2] = mWindow;
	std::memcpy( message.data(), &announcement, sizeof( announcement ) );
	mXcb.send_event( mConnection, false, mRoot, XCB_EVENT_MASK_STRUCTURE_NOTIFY, message.data() );
	mXcb.flush( mConnection );
	return true;
}

void X11ClipboardObserver::Monitor::serveManager( const xcb_selection_request_event_t& request ) {
	bool converted = false;
	if ( request.owner == mWindow && mManagerState == ManagerState::Active ) {
		if ( request.target == mSaveTargets && mSaveRequests.size() < MaxSaveRequests ) {
			// Reading the selection waits for its owner. The reply comes after that.
			mSaveRequests.push_back( request );
			return;
		}
		const auto property = replyProperty( request );
		if ( request.target == mTargets ) {
			const std::array targets{ mTargets, mTimestamp, mSaveTargets };
			converted = store( request.requestor, property, XCB_ATOM_ATOM, 32, targets.data(),
							   targets.size() );
		} else if ( request.target == mTimestamp ) {
			converted =
				store( request.requestor, property, XCB_ATOM_INTEGER, 32, &mManagerSince, 1 );
		}
	}
	notify( request, converted );
}

/** Copies the selection of an application that is about to quit, and becomes its owner. The
 * application can quit as soon as it gets the reply, so nothing can be left to read then. */
bool X11ClipboardObserver::Monitor::save( const xcb_selection_request_event_t& request ) {
	const auto& selection = mSelections[static_cast<size_t>( Selection::Clipboard )];
	const auto acknowledge = [this, &request] {
		return store( request.requestor, replyProperty( request ), mNull, 32, nullptr, 0 );
	};
	if ( selection.owner == XCB_NONE )
		return false;
	if ( selection.published )
		return acknowledge();

	const ClipboardRead read{ .deadline = std::chrono::steady_clock::now() + SaveTimeout,
							  .format = {},
							  .cancel = {},
							  .complete = {},
							  .generation = selection.generation,
							  .maxBytes = Observer::MaxContentBytes,
							  .selection = Selection::Clipboard };
	Conversion conversion{ read, selection };

	// The request can name the targets to save.
	std::vector<xcb_atom_t> targets;
	const auto addTargets = [&targets]( const void* bytes, size_t size ) {
		targets.resize( size / sizeof( xcb_atom_t ) );
		std::memcpy( targets.data(), bytes, targets.size() * sizeof( xcb_atom_t ) );
	};
	if ( request.property != XCB_NONE ) {
		const auto cookie = mXcb.get_property( mConnection, false, request.requestor,
											   request.property, XCB_ATOM_ATOM, 0, MaxFormats );
		mXcb.flush( mConnection );
		auto list = reply<xcb_get_property_reply_t>( cookie.sequence, conversion );
		if ( list && ( *list )->format == 32 && !( *list )->bytes_after ) {
			addTargets( mXcb.get_property_value( list->get() ),
						mXcb.get_property_value_length( list->get() ) );
		}
	}
	if ( targets.empty() ) {
		const auto list = this->request( conversion, mTargets, MaxFormats * sizeof( xcb_atom_t ) );
		if ( !list || list->type != XCB_ATOM_ATOM || list->width != 32 )
			return false;
		addTargets( list->bytes.data(), list->bytes.size() );
	}

	struct Saved {
		xcb_atom_t target;
		PropertyData data;
	};
	auto saved = std::make_shared<std::vector<Saved>>();
	size_t remaining = read.maxBytes;
	for ( const auto target : targets ) {
		// These describe the owner, or do something to it.
		const std::array skipped{
			xcb_atom_t( XCB_NONE ), mTargets,		 mMultiple,		  mTimestamp, mDelete, mIncr,
			mSaveTargets,			mInsertProperty, mInsertSelection };
		if ( std::ranges::find( skipped, target ) != skipped.end() ||
			 std::ranges::find( *saved, target, &Saved::target ) != saved->end() )
			continue;
		auto data = this->request( conversion, target, remaining );
		if ( data ) {
			remaining -= data->bytes.size();
			saved->push_back( { target, std::move( data ).value() } );
		} else if ( interrupted( conversion ) ) {
			return false;
		}
	}
	if ( saved->empty() || fence( conversion ) )
		return false;

	OwnedContent content{ saved, {} };
	for ( const auto& [target, data] : *saved )
		content.targets.push_back( { target, data.type, data.width, viewOf( data.bytes ) } );
	return acquire( Selection::Clipboard, std::move( content ), nullptr ) && acknowledge();
}

X11ClipboardObserver::~X11ClipboardObserver() {
	stop();
}

void X11ClipboardObserver::interrupt() {
	std::lock_guard lock( mSocketMutex );
	if ( mSocket >= 0 )
		::shutdown( mSocket, SHUT_RDWR );
}

ObserverStatus X11ClipboardObserver::run( const Observer::ChangeCallback& onChange,
										  const Observer::StatusCallback& onStatus ) {
	int screen = 0;
	const auto* xcb = XcbApi::load();
	if ( !xcb )
		return { ObserverState::DisplayUnavailable };
	XcbConnection connection( xcb->connect( nullptr, &screen ), xcb->disconnect );
	if ( const int error = xcb->connection_has_error( connection.get() ) )
		return { ObserverState::DisplayUnavailable, error };
	{
		std::lock_guard lock( mSocketMutex );
		if ( isStopping() )
			return { ObserverState::Disconnected };
		mSocket = xcb->get_file_descriptor( connection.get() );
	}

	// The worker owns the connection. Socket shutdown only interrupts its XCB waits.
	const auto status = Monitor( *this, *xcb, connection.get(), onChange, onStatus ).run( screen );
	std::lock_guard lock( mSocketMutex );
	mSocket = -1;
	return status;
}

} // namespace EE::System::Clipboard::Private

#endif
