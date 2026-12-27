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
#include <eepp/core/utf.hpp>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>
#include <utf8cpp/utf8.h>

namespace EE::System::Clipboard::Private {

namespace {

template <typename T> using XcbReply = std::unique_ptr<T, decltype( &std::free )>;
using XcbConnection = std::unique_ptr<xcb_connection_t, decltype( &xcb_disconnect )>;

constexpr size_t MaxTargets = 256;
constexpr size_t MaxTargetName = 255;
constexpr unsigned EventBatch = 64;
constexpr size_t MaxMultiplePairs = 64;

/** Text this module serves as the owner of a selection. */
struct PublishedText {
	std::string utf8;
	xcb_timestamp_t acquiredAt;
	bool ascii{ true };
	/** Whether STRING can represent it: ISO-8859-1 without control characters other than TAB and
	 * NEWLINE, as ICCCM defines it. */
	bool latin1{ true };

	PublishedText( std::string&& text, xcb_timestamp_t acquiredAt ) :
		utf8( std::move( text ) ), acquiredAt( acquiredAt ) {
		for ( auto it = utf8.begin(); it != utf8.end() && ( ascii || latin1 ); ) {
			Uint32 codepoint;
			it = Utf8::decode( it, utf8.end(), codepoint );
			ascii = ascii && codepoint < 0x80;
			latin1 = latin1 && ( codepoint == '\t' || codepoint == '\n' ||
								 ( codepoint >= 0x20 && codepoint < 0x7f ) ||
								 ( codepoint >= 0xa0 && codepoint <= 0xff ) );
		}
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

		constexpr std::array<std::string_view, 11> names{
			"CLIPBOARD", "TARGETS",	  "INCR",		 "EEPP_CLIPBOARD_TRANSFER",	 "TIMESTAMP",
			"MULTIPLE",	 "ATOM_PAIR", "UTF8_STRING", "text/plain;charset=utf-8", "text/plain",
			"TEXT" };
		std::array<xcb_intern_atom_cookie_t, names.size()> cookies;
		for ( size_t i = 0; i < names.size(); ++i )
			cookies[i] = mXcb.intern_atom( mConnection, false, names[i].size(), names[i].data() );
		const std::array atoms{ &mSelections[0].atom, &mTargets,   &mIncr,	   &mProperty,
								&mTimestamp,		  &mMultiple,  &mAtomPair, &mUtf8String,
								&mTextPlainUtf8,	  &mTextPlain, &mText };
		static_assert( atoms.size() == names.size() );
		for ( size_t i = 0; i < atoms.size(); ++i ) {
			const XcbReply<xcb_intern_atom_reply_t> atom(
				mXcb.intern_atom_reply( mConnection, cookies[i], nullptr ), &std::free );
			if ( !atom )
				return failure();
			*atoms[i] = atom->atom;
		}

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
		for ( auto& selection : mSelections ) {
			const auto request = mXcb.get_selection_owner( mConnection, selection.atom );
			XcbReply<xcb_get_selection_owner_reply_t> owner(
				mXcb.get_selection_owner_reply( mConnection, request, nullptr ), &std::free );
			if ( !owner )
				return failure();
			selection.snapshotSequence = request.sequence;
			selection.owner = owner->owner;
		}

		{
			std::lock_guard lock( mWorker.mMutex );
			mWorker.mAccepting = true;
		}
		mOnStatus( { ObserverState::Ready } );
		for ( auto& selection : mSelections )
			emit( selection, ChangeReason::Initial );

		while ( !mWorker.mStopping.load() ) {
			const bool backlog = pumpEvents();
			if ( mPollError || mXcb.connection_has_error( mConnection ) )
				return failure( mPollError );
			if ( auto request = takeRequest() ) {
				auto registration = request->cancel.onCancel( [this] { mWorker.wake(); } );
				auto result = read( *request );
				registration.reset();
				request->complete( std::move( result ) );
			} else if ( !backlog && !wait( -1 ) ) {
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
		std::optional<PublishedText> published{}; // Set while this module owns the selection.
	};

	/** An acquisition whose XFixes event has not been handled yet. */
	struct Acquisition {
		PublishedText text;
		Selection selection;
		unsigned sequence;
		Uint64 generation{ 0 }; // Set by the event.
	};

	struct Conversion {
		const X11ClipboardRead& request;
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

	std::optional<X11ClipboardRead> takeRequest() {
		std::lock_guard lock( mWorker.mMutex );
		return std::exchange( mWorker.mPending, std::nullopt );
	}

	std::optional<X11ClipboardPublication> takePublication() {
		std::lock_guard lock( mWorker.mMutex );
		for ( auto& pending : mWorker.mPendingPublications ) {
			if ( pending )
				return std::exchange( pending, std::nullopt );
		}
		return {};
	}

	/** Publications and requests for published text are served here, so they also progress while a
	 * read waits for another owner, or reads this module's own text.
	 * @return Whether to poll again before waiting on the descriptor. */
	bool pumpEvents( Conversion* conversion = nullptr, bool queuedOnly = false ) {
		if ( !queuedOnly ) {
			while ( auto publication = takePublication() ) {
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
					handleTimestamp( *event );
				if ( conversion )
					handleConversion( *event, *conversion );
			}
		}
		return true;
	}

	bool wait( int timeout ) {
		pollfd descriptors[]{ { mWorker.mWakeRead, POLLIN, 0 },
							  { mXcb.get_file_descriptor( mConnection ), POLLIN, 0 } };
		const auto result = poll( descriptors, 2, timeout );
		if ( result < 0 ) {
			if ( errno == EINTR )
				return true;
			mPollError = errno;
			return false;
		}
		if ( descriptors[0].revents & POLLIN ) {
			char bytes[64];
			while ( ::read( mWorker.mWakeRead, bytes, sizeof( bytes ) ) < 0 && errno == EINTR ) {
			}
		}
		// Let libxcb process an X socket hangup, including events already buffered.
		return true;
	}

	std::optional<ReadError> interrupted( const Conversion& conversion ) const {
		if ( mWorker.mStopping.load() || conversion.request.cancel.isCancellationRequested() )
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

	X11ClipboardRead::Result read( const X11ClipboardRead& request );
	Result<ClipboardData, ReadError> convert( Conversion& conversion, xcb_atom_t type, Uint8 format,
											  size_t limit );
	Result<Offer, ReadError> formats( const ClipboardData& bytes, Conversion& conversion );
	void handleConversion( const xcb_generic_event_t& event, Conversion& conversion ) const;

	X11ClipboardPublication::Result publish( X11ClipboardPublication& publication,
											 Conversion* conversion );
	void handleTimestamp( const xcb_generic_event_t& event );
	void serve( const xcb_generic_event_t& event );
	bool serveTarget( const PublishedText& text, xcb_window_t requestor, xcb_atom_t target,
					  xcb_atom_t property );
	bool serveMultiple( const PublishedText& text, xcb_window_t requestor, xcb_atom_t property );
	bool store( xcb_window_t requestor, xcb_atom_t property, xcb_atom_t type, Uint8 format,
				const void* data, size_t count ) const;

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

		for ( auto& selection : mSelections ) {
			// XCB queues events while waiting for replies. The snapshot supersedes events
			// generated before the server processed GetSelectionOwner for this selection.
			if ( selection.atom != change.selection ||
				 event.full_sequence < selection.snapshotSequence )
				continue;
			selection.owner = change.owner;
			selection.changedAt = change.timestamp;
			// Requests queued before this event were for the previous text. The event has the
			// sequence of the request that caused it only if this connection made that request.
			selection.published.reset();
			if ( mAcquisition && !mAcquisition->generation &&
				 mAcquisition->selection == selection.kind && change.owner == mWindow &&
				 event.full_sequence == mAcquisition->sequence ) {
				selection.published.emplace( std::move( mAcquisition->text ) );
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
	std::optional<Acquisition> mAcquisition;
	std::optional<xcb_timestamp_t> mServerTime;
	int mPollError{ 0 };
	Uint8 mEventType{ 0 };
};

X11ClipboardRead::Result X11ClipboardObserver::Monitor::read( const X11ClipboardRead& request ) {
	const auto& selection = mSelections[static_cast<size_t>( request.selection )];
	Conversion conversion{ request, selection };
	while ( pumpEvents( &conversion ) && !interrupted( conversion ) ) {
	}
	if ( auto error = interrupted( conversion ) )
		return Err( *error );
	if ( selection.owner == XCB_NONE )
		return Err( ReadError::NoSelection );

	conversion.target = mTargets;
	const bool enumerate = request.format.empty();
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
		conversion.target = ( *atom )->atom;
		if ( conversion.target == XCB_NONE || conversion.target == mTargets ||
			 conversion.target == mIncr )
			return Err( ReadError::UnsupportedFormat );
	}

	conversion.time = selection.changedAt;
	conversion.requestor = mXcb.generate_id( mConnection );
	if ( conversion.requestor == static_cast<xcb_window_t>( -1 ) )
		return Err( ReadError::NativeFailure );
	constexpr Uint32 events = XCB_EVENT_MASK_PROPERTY_CHANGE;
	conversion.createSequence =
		mXcb.create_window( mConnection, XCB_COPY_FROM_PARENT, conversion.requestor, mRoot, 0, 0, 1,
							1, 0, XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT,
							XCB_CW_EVENT_MASK, &events )
			.sequence;
	const auto type = enumerate ? static_cast<xcb_atom_t>( XCB_ATOM_ATOM ) : conversion.target;
	auto bytes = convert( conversion, type, enumerate ? 32 : 8,
						  enumerate ? MaxTargets * sizeof( xcb_atom_t ) : request.maxBytes );
	// A fresh window per conversion keeps late replies away from subsequent reads.
	mXcb.destroy_window( mConnection, conversion.requestor );
	mXcb.flush( mConnection );
	conversion.requestor = XCB_NONE;
	if ( !bytes )
		return Err( bytes.error() );

	X11ClipboardRead::Result result = Err( ReadError::NativeFailure );
	if ( enumerate ) {
		auto offer = formats( *bytes, conversion );
		if ( !offer )
			return Err( offer.error() );
		result = Ok( std::move( offer ).value() );
	} else {
		result = Ok( std::move( bytes ).value() );
	}

	// Fence server events, including reacquisition by the same owner window.
	const auto cookie = mXcb.get_selection_owner( mConnection, selection.atom );
	mXcb.flush( mConnection );
	auto owner = reply<xcb_get_selection_owner_reply_t>( cookie.sequence, conversion );
	if ( !owner )
		return Err( owner.error() );
	if ( ( *owner )->owner != selection.owner )
		return Err( ReadError::Stale );
	return result;
}

Result<ClipboardData, ReadError> X11ClipboardObserver::Monitor::convert( Conversion& conversion,
																		 xcb_atom_t type,
																		 Uint8 format,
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

	ClipboardData data;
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
			if ( value->type != type || value->format != format )
				return Err( ReadError::InvalidData );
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
				return Ok( std::move( data ) );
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
		if ( size > MaxTargetName )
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

X11ClipboardPublication::Result
X11ClipboardObserver::Monitor::publish( X11ClipboardPublication& publication,
										Conversion* conversion ) {
	if ( !utf8::is_valid( publication.text.begin(), publication.text.end() ) )
		return Err( PublishError::InvalidText );
	// Outbound INCR is not implemented, so the text must fit in a single ChangeProperty request.
	// BIG-REQUESTS adds one length word to the header.
	constexpr size_t header = sizeof( xcb_change_property_request_t ) + sizeof( Uint32 );
	const size_t maxRequest = size_t{ mXcb.get_maximum_request_length( mConnection ) } * 4;
	const auto connectionError = [this] {
		return Err( mXcb.connection_has_error( mConnection ) ? PublishError::Unavailable
															 : PublishError::NativeFailure );
	};
	if ( maxRequest <= header )
		return connectionError();
	if ( publication.text.size() > maxRequest - header )
		return Err( PublishError::TooLarge );

	// ICCCM requires a real server time to acquire a selection. A zero-length append reports it
	// in a PropertyNotify that precedes the reply to the check.
	mServerTime.reset();
	const auto append = mXcb.change_property_checked( mConnection, XCB_PROP_MODE_APPEND, mWindow,
													  mProperty, XCB_ATOM_INTEGER, 32, 0, nullptr );
	if ( check( append ) )
		return connectionError();
	while ( !mServerTime && pumpEvents( conversion, true ) ) {
	}
	if ( !mServerTime )
		return connectionError();

	auto& selection = mSelections[static_cast<size_t>( publication.selection )];
	PublishedText text( std::move( publication.text ), *mServerTime );
	const auto acquire =
		mXcb.set_selection_owner( mConnection, mWindow, selection.atom, *mServerTime );
	mAcquisition.emplace( std::move( text ), publication.selection, acquire.sequence );
	const auto request = mXcb.get_selection_owner( mConnection, selection.atom );
	const XcbReply<xcb_get_selection_owner_reply_t> owner(
		mXcb.get_selection_owner_reply( mConnection, request, nullptr ), &std::free );
	// The ownership event precedes the reply.
	while ( !mAcquisition->generation && pumpEvents( conversion, true ) ) {
	}
	const auto generation = mAcquisition->generation;
	mAcquisition.reset();
	if ( !owner )
		return connectionError();
	if ( !generation || owner->owner != mWindow )
		return Err( PublishError::NotAcquired );
	return Ok( generation );
}

void X11ClipboardObserver::Monitor::handleTimestamp( const xcb_generic_event_t& event ) {
	xcb_property_notify_event_t property;
	std::memcpy( &property, &event, sizeof( property ) );
	if ( property.window == mWindow && property.atom == mProperty )
		mServerTime = property.time;
}

void X11ClipboardObserver::Monitor::serve( const xcb_generic_event_t& event ) {
	xcb_selection_request_event_t request;
	std::memcpy( &request, &event, sizeof( request ) );
	const auto selection =
		std::find_if( mSelections.begin(), mSelections.end(), [&]( const auto& tracked ) {
			return tracked.atom == request.selection && request.owner == mWindow;
		} );
	// Obsolete requestors name no property and expect the reply in the target's name.
	const xcb_atom_t property = request.property == XCB_NONE ? request.target : request.property;
	bool converted = false;
	if ( selection != mSelections.end() && selection->published ) {
		const auto& text = *selection->published;
		// Server times wrap around. Text acquired after the requested time is not what the
		// requestor asked for.
		const bool current = request.time == XCB_CURRENT_TIME ||
							 static_cast<Int32>( request.time - text.acquiredAt ) >= 0;
		if ( current && request.target == mMultiple ) {
			converted =
				request.property != XCB_NONE && serveMultiple( text, request.requestor, property );
		} else if ( current ) {
			converted = serveTarget( text, request.requestor, request.target, property );
		}
	}

	// SendEvent always transmits 32 bytes. The notify structure is shorter.
	std::array<char, 32> message{};
	xcb_selection_notify_event_t notify{};
	static_assert( sizeof( notify ) <= message.size() );
	notify.response_type = XCB_SELECTION_NOTIFY;
	notify.time = request.time;
	notify.requestor = request.requestor;
	notify.selection = request.selection;
	notify.target = request.target;
	notify.property = converted ? property : static_cast<xcb_atom_t>( XCB_NONE );
	std::memcpy( message.data(), &notify, sizeof( notify ) );
	mXcb.send_event( mConnection, false, request.requestor, XCB_EVENT_MASK_NO_EVENT,
					 message.data() );
	mXcb.flush( mConnection );
}

bool X11ClipboardObserver::Monitor::serveTarget( const PublishedText& text, xcb_window_t requestor,
												 xcb_atom_t target, xcb_atom_t property ) {
	if ( target == mTargets ) {
		std::array<xcb_atom_t, 8> targets{ mTargets,	mTimestamp,		mMultiple,
										   mUtf8String, mTextPlainUtf8, mText };
		size_t count = 6;
		if ( text.latin1 )
			targets[count++] = XCB_ATOM_STRING;
		if ( text.ascii )
			targets[count++] = mTextPlain;
		return store( requestor, property, XCB_ATOM_ATOM, 32, targets.data(), count );
	}
	if ( target == mTimestamp )
		return store( requestor, property, XCB_ATOM_INTEGER, 32, &text.acquiredAt, 1 );
	// Without a charset parameter, text/plain is US-ASCII.
	if ( target == mUtf8String || target == mTextPlainUtf8 ||
		 ( target == mTextPlain && text.ascii ) || ( target == mText && !text.latin1 ) ) {
		return store( requestor, property, target == mText ? mUtf8String : target, 8,
					  text.utf8.data(), text.utf8.size() );
	}
	// TEXT lets the owner choose the encoding, and the property type reports it.
	if ( text.latin1 && ( target == XCB_ATOM_STRING || target == mText ) ) {
		if ( text.ascii ) {
			return store( requestor, property, XCB_ATOM_STRING, 8, text.utf8.data(),
						  text.utf8.size() );
		}
		std::string latin1;
		latin1.reserve( text.utf8.size() );
		Utf8::toLatin1( text.utf8.begin(), text.utf8.end(), std::back_inserter( latin1 ) );
		return store( requestor, property, XCB_ATOM_STRING, 8, latin1.data(), latin1.size() );
	}
	return false;
}

bool X11ClipboardObserver::Monitor::serveMultiple( const PublishedText& text,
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
			 !serveTarget( text, requestor, pairs[i], pairs[i + 1] ) ) {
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

X11ClipboardObserver::~X11ClipboardObserver() {
	stop();
}

void X11ClipboardObserver::start( Observer::ChangeCallback onChange,
								  Observer::StatusCallback onStatus ) {
	int ends[2];
	if ( pipe2( ends, O_CLOEXEC | O_NONBLOCK ) < 0 ) {
		onStatus( { ObserverState::NativeFailure, errno } );
		return;
	}
	mWakeRead = ends[0];
	mWakeWrite = ends[1];
	try {
		mThread = std::thread(
			[this, onChange = std::move( onChange ), onStatus] { run( onChange, onStatus ); } );
	} catch ( const std::system_error& error ) {
		onStatus( { ObserverState::NativeFailure, error.code().value() } );
	}
}

bool X11ClipboardObserver::submit( X11ClipboardRead&& request ) {
	{
		std::lock_guard lock( mMutex );
		if ( !mAccepting || mPending )
			return false;
		mPending.emplace( std::move( request ) );
	}
	wake();
	return true;
}

bool X11ClipboardObserver::submit( X11ClipboardPublication&& publication ) {
	{
		std::lock_guard lock( mMutex );
		auto& pending = mPendingPublications[static_cast<size_t>( publication.selection )];
		if ( !mAccepting || pending )
			return false;
		pending.emplace( std::move( publication ) );
	}
	wake();
	return true;
}

void X11ClipboardObserver::wake() const {
	const char byte = 1;
	while ( ::write( mWakeWrite, &byte, 1 ) < 0 && errno == EINTR ) {
	}
}

void X11ClipboardObserver::stop() {
	if ( mThread.joinable() ) {
		mStopping.store( true );
		wake();
		{
			std::lock_guard lock( mMutex );
			if ( mSocket >= 0 )
				::shutdown( mSocket, SHUT_RDWR );
		}
		mThread.join();
	}
	if ( mWakeRead >= 0 ) {
		::close( std::exchange( mWakeRead, -1 ) );
		::close( std::exchange( mWakeWrite, -1 ) );
	}
}

void X11ClipboardObserver::run( const Observer::ChangeCallback& onChange,
								const Observer::StatusCallback& onStatus ) {
	if ( mStopping.load() )
		return;

	int screen = 0;
	const auto* xcb = XcbApi::load();
	if ( !xcb ) {
		onStatus( { ObserverState::DisplayUnavailable } );
		return;
	}
	XcbConnection connection( xcb->connect( nullptr, &screen ), xcb->disconnect );
	if ( const int error = xcb->connection_has_error( connection.get() ) ) {
		onStatus( { ObserverState::DisplayUnavailable, error } );
		return;
	}
	{
		std::lock_guard lock( mMutex );
		if ( mStopping.load() )
			return;
		mSocket = xcb->get_file_descriptor( connection.get() );
	}

	// The worker owns the connection. Socket shutdown only interrupts its XCB waits.
	const auto status = Monitor( *this, *xcb, connection.get(), onChange, onStatus ).run( screen );
	std::optional<X11ClipboardRead> pending;
	decltype( mPendingPublications ) publications;
	{
		std::lock_guard lock( mMutex );
		mAccepting = false;
		mSocket = -1;
		pending = std::exchange( mPending, std::nullopt );
		publications.swap( mPendingPublications );
	}
	if ( pending )
		pending->complete(
			Err( mStopping.load() ? ReadError::Cancelled : ReadError::Unavailable ) );
	for ( auto& publication : publications ) {
		if ( publication ) {
			publication->complete(
				Err( mStopping.load() ? PublishError::Cancelled : PublishError::Unavailable ) );
		}
	}
	if ( !mStopping.load() )
		onStatus( status );
}

} // namespace EE::System::Clipboard::Private

#endif
