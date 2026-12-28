#include "payloads.hpp"

#include <eepp/clipboard/platform/x11/xfixesapi.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>

namespace {

using namespace ClipboardProbe;
using EE::System::Clipboard::Private::XfixesApi;
using EE::System::Xcb::XcbApi;
template <typename T> using Reply = std::unique_ptr<T, decltype( &std::free )>;
constexpr int ChunkSize = 64 * 1024;
constexpr char PasswordHint[] = "x-kde-passwordManagerHint";

class X11Fixture {
  public:
	X11Fixture( const XcbApi& xcb, xcb_connection_t* connection ) :
		mXcb( xcb ),
		mConnection( connection ),
		mWindow( xcb.generate_id( connection ) ),
		mClipboard( atom( "CLIPBOARD" ) ),
		mManager( atom( "CLIPBOARD_MANAGER" ) ),
		mTargets( atom( "TARGETS" ) ),
		mLarge( atom( LargeType ) ),
		mIncr( atom( "INCR" ) ) {
		const auto* screen = xcb.setup_roots_iterator( xcb.get_setup( connection ) ).data;
		xcb.create_window( connection, XCB_COPY_FROM_PARENT, mWindow, screen->root, 0, 0, 1, 1, 0,
						   XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT, 0, nullptr );
	}

	int run( std::string_view mode ) {
		if ( mode == "state" ) {
			std::printf( "clipboard=%#x primary=%#x manager=%#x max-request-bytes=%u\n",
						 owner( mClipboard ), owner( XCB_ATOM_PRIMARY ), owner( mManager ),
						 4 * mXcb.get_maximum_request_length( mConnection ) );
			return 0;
		}
		if ( mode == "clear" ) {
			acquire( mClipboard, XCB_NONE );
			owner( mClipboard );
			return 0;
		}
		if ( mode == "verify" )
			return verify();
		if ( mode == "verify-text" )
			return verifyText( mClipboard, Formats[0].bytes );
		if ( mode == "verify-saved" ) {
			const xcb_atom_t property = atom( "EEPP_CLIPBOARD_PROBE_REPLY" );
			const xcb_atom_t utf8 = atom( "UTF8_STRING" );
			const bool text = owner( mClipboard ) != XCB_NONE &&
							  convert( mClipboard, utf8, property ) &&
							  takeText( property, utf8, Formats[0].bytes );
			std::printf( "verified saved text=%d\n", text );
			return text ? 0 : 1;
		}
		if ( mode == "verify-primary-text" )
			return verifyText( XCB_ATOM_PRIMARY, PrimaryText );
		if ( mode == "watch" )
			return watch();
		const xcb_atom_t selection = mode == "manager"		  ? mManager
									 : mode == "primary-text" ? XCB_ATOM_PRIMARY
															  : mClipboard;
		if ( mode == "manager" && owner( selection ) != XCB_NONE ) {
			std::puts( "manager occupied" );
			return 3;
		}
		acquire( selection, mWindow );
		if ( owner( selection ) != mWindow )
			return 1;
		std::printf( "ready owner=%#x\n", mWindow );
		if ( mode == "destroy" ) {
			mXcb.destroy_window( mConnection, mWindow );
			owner( selection );
			return 0;
		}
		return serve( mode );
	}

  private:
	xcb_atom_t atom( std::string_view name ) const {
		const Reply<xcb_intern_atom_reply_t> reply(
			mXcb.intern_atom_reply(
				mConnection, mXcb.intern_atom( mConnection, false, name.size(), name.data() ),
				nullptr ),
			&std::free );
		return reply ? reply->atom : XCB_NONE;
	}

	/** The reply also confirms that the server processed the earlier requests. */
	xcb_window_t owner( xcb_atom_t selection ) const {
		const Reply<xcb_get_selection_owner_reply_t> reply(
			mXcb.get_selection_owner_reply(
				mConnection, mXcb.get_selection_owner( mConnection, selection ), nullptr ),
			&std::free );
		return reply ? reply->owner : XCB_NONE;
	}

	void acquire( xcb_atom_t selection, xcb_window_t window ) const {
		mXcb.set_selection_owner( mConnection, window, selection, XCB_CURRENT_TIME );
		mXcb.flush( mConnection );
	}

	/** Ends the process if the server closes the connection, as Xlib does. */
	Reply<xcb_generic_event_t> nextEvent() const {
		Reply<xcb_generic_event_t> event( mXcb.wait_for_event( mConnection ), &std::free );
		if ( !event )
			std::exit( 1 );
		return event;
	}

	static int type( const xcb_generic_event_t& event ) { return event.response_type & 0x7f; }

	template <typename T>
	void change( xcb_window_t window, xcb_atom_t property, xcb_atom_t propertyType,
				 std::span<const T> items ) const {
		mXcb.change_property( mConnection, XCB_PROP_MODE_REPLACE, window, property, propertyType,
							  8 * sizeof( T ), items.size(), items.data() );
	}

	bool convert( xcb_atom_t selection, xcb_atom_t target, xcb_atom_t property ) const {
		mXcb.convert_selection( mConnection, mWindow, selection, target, property,
								XCB_CURRENT_TIME );
		mXcb.flush( mConnection );
		const auto event = nextEvent();
		return type( *event ) == XCB_SELECTION_NOTIFY &&
			   reinterpret_cast<const xcb_selection_notify_event_t&>( *event ).property == property;
	}

	/** Passes the property's bytes to check if it has the expected type and format. */
	template <typename Check>
	bool takeProperty( xcb_atom_t property, xcb_atom_t expectedType, int expectedFormat,
					   Check check ) const {
		const Reply<xcb_get_property_reply_t> reply(
			mXcb.get_property_reply(
				mConnection,
				mXcb.get_property( mConnection, true, mWindow, property, expectedType, 0, 1024 ),
				nullptr ),
			&std::free );
		return reply && reply->type == expectedType && reply->format == expectedFormat &&
			   reply->bytes_after == 0 &&
			   check( static_cast<const unsigned char*>( mXcb.get_property_value( reply.get() ) ),
					  reply->value_len );
	}

	bool takeText( xcb_atom_t property, xcb_atom_t type, std::string_view expected ) {
		return takeProperty(
			property, type, 8, [&]( const unsigned char* bytes, std::uint32_t size ) {
				return std::string_view( reinterpret_cast<const char*>( bytes ), size ) == expected;
			} );
	}

	int verifyText( xcb_atom_t selection, std::string_view expected ) {
		const xcb_atom_t property = atom( "EEPP_CLIPBOARD_PROBE_REPLY" );
		const xcb_atom_t utf8 = atom( "UTF8_STRING" );
		const xcb_atom_t timestamp = atom( "TIMESTAMP" );
		const xcb_atom_t multiple = atom( "MULTIPLE" );
		const bool targets =
			convert( selection, mTargets, property ) &&
			takeProperty(
				property, XCB_ATOM_ATOM, 32, [&]( const unsigned char* bytes, auto size ) {
					const auto* first = reinterpret_cast<const xcb_atom_t*>( bytes );
					return std::ranges::all_of(
						std::array<xcb_atom_t, 5>{ mTargets, timestamp, multiple, utf8,
												   XCB_ATOM_STRING },
						[&]( xcb_atom_t target ) {
							return std::find( first, first + size, target ) != first + size;
						} );
				} );
		const bool time =
			convert( selection, timestamp, property ) &&
			takeProperty(
				property, XCB_ATOM_INTEGER, 32, []( const unsigned char* bytes, auto size ) {
					return size == 1 && *reinterpret_cast<const std::uint32_t*>( bytes ) != 0;
				} );
		const std::array<xcb_atom_t, 4> pairs{ utf8, atom( "EEPP_CLIPBOARD_PROBE_UTF8" ),
											   XCB_ATOM_STRING,
											   atom( "EEPP_CLIPBOARD_PROBE_STRING" ) };
		change<xcb_atom_t>( mWindow, property, atom( "ATOM_PAIR" ), pairs );
		const bool several = convert( selection, multiple, property ) &&
							 takeText( pairs[1], utf8, expected ) &&
							 takeText( pairs[3], XCB_ATOM_STRING, expected );
		const bool text =
			convert( selection, utf8, property ) && takeText( property, utf8, expected );
		std::printf( "verified text=%d targets=%d timestamp=%d multiple=%d\n", text, targets, time,
					 several );
		return text && targets && time && several ? 0 : 1;
	}

	int verify() {
		const xcb_atom_t property = atom( "EEPP_CLIPBOARD_PROBE_REPLY" );
		unsigned matched = 0;
		for ( const auto& [type, expected] : Formats ) {
			const xcb_atom_t target = atom( type );
			if ( convert( mClipboard, target, property ) && takeText( property, target, expected ) )
				++matched;
		}
		std::printf( "verified restored formats=%u\n", matched );
		return matched == std::size( Formats ) ? 0 : 1;
	}

	int watch() {
		const auto* xfixes = XfixesApi::load();
		if ( !xfixes )
			return 1;
		const auto* extension = mXcb.get_extension_data( mConnection, xfixes->id );
		if ( !extension || !extension->present )
			return 1;
		const Reply<xcb_xfixes_query_version_reply_t> version(
			xfixes->query_version_reply( mConnection, xfixes->query_version( mConnection, 2, 0 ),
										 nullptr ),
			&std::free );
		if ( !version )
			return 1;
		constexpr std::uint32_t masks = XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
										XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
										XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE;
		for ( xcb_atom_t selection : { mClipboard, xcb_atom_t( XCB_ATOM_PRIMARY ), mManager } ) {
			const Reply<xcb_generic_error_t> error(
				mXcb.request_check( mConnection, xfixes->select_selection_input_checked(
													 mConnection, mWindow, selection, masks ) ),
				&std::free );
			if ( error )
				return 1;
		}
		std::puts( "ready xfixes" );
		for ( ;; ) {
			const auto event = nextEvent();
			if ( type( *event ) != extension->first_event + XCB_XFIXES_SELECTION_NOTIFY )
				continue;
			const auto& change =
				reinterpret_cast<const xcb_xfixes_selection_notify_event_t&>( *event );
			const char* name = change.selection == mClipboard		  ? "CLIPBOARD"
							   : change.selection == XCB_ATOM_PRIMARY ? "PRIMARY"
																	  : "CLIPBOARD_MANAGER";
			std::printf( "%s reason=%d owner=%#x time=%u selectionTime=%u\n", name, change.subtype,
						 change.owner, change.timestamp, change.selection_timestamp );
		}
	}

	int serve( std::string_view mode ) {
		const xcb_atom_t utf8 = atom( "UTF8_STRING" );
		const xcb_atom_t hint = atom( PasswordHint );
		const xcb_atom_t deleteTarget = atom( "DELETE" );
		const bool text = mode == "text" || mode == "primary-text" || mode == "empty" ||
						  mode == "latin1" || mode == "invalid";
		const xcb_atom_t textType = mode == "latin1" ? XCB_ATOM_STRING : utf8;
		xcb_window_t requestor = XCB_NONE;
		xcb_atom_t property = XCB_NONE;
		int sent = 0;
		std::array<unsigned char, ChunkSize> chunk;
		chunk.fill( LargeByte );
		for ( ;; ) {
			const auto event = nextEvent();
			const int eventType = type( *event );
			if ( eventType == XCB_SELECTION_CLEAR )
				return 0;
			if ( eventType == XCB_DESTROY_NOTIFY &&
				 reinterpret_cast<const xcb_destroy_notify_event_t&>( *event ).window == requestor )
				requestor = XCB_NONE;
			if ( eventType == XCB_SELECTION_REQUEST ) {
				const auto& request =
					reinterpret_cast<const xcb_selection_request_event_t&>( *event );
				const xcb_atom_t output =
					request.property == XCB_NONE ? request.target : request.property;
				// XCB sends the 32 bytes of an event, which is larger than this one.
				union {
					xcb_selection_notify_event_t notify;
					char bytes[32];
				} reply{ .bytes = {} };
				reply.notify.response_type = XCB_SELECTION_NOTIFY;
				reply.notify.time = request.time;
				reply.notify.requestor = request.requestor;
				reply.notify.selection = request.selection;
				reply.notify.target = request.target;
				if ( mode == "manager" ) {
					std::puts( "manager request" );
				} else if ( request.target == mTargets ) {
					std::array<xcb_atom_t, 257> targets{ mTargets, text ? textType : mLarge, hint,
														 deleteTarget };
					const size_t count = mode == "targets-many" ? targets.size() : text ? 4 : 2;
					change<xcb_atom_t>( request.requestor, output, XCB_ATOM_ATOM,
										std::span( targets ).first( count ) );
					reply.notify.property = output;
				} else if ( text && request.target == hint ) {
					change<char>( request.requestor, output, hint, std::string_view( "secret" ) );
					reply.notify.property = output;
				} else if ( text && request.target == textType ) {
					std::puts( "text request" );
					const bool primary = request.selection == XCB_ATOM_PRIMARY;
					const std::string_view bytes = mode == "latin1" ? "caf\xe9"
												   : primary		? PrimaryText
																	: Formats[0].bytes;
					const int width = mode == "invalid" ? 16 : 8;
					const int count = mode == "empty" ? 0 : bytes.size() / ( width / 8 );
					mXcb.change_property( mConnection, XCB_PROP_MODE_REPLACE, request.requestor,
										  output, textType, width, count, bytes.data() );
					reply.notify.property = output;
				} else if ( request.target == deleteTarget ) {
					std::puts( "unexpected side-effect request" );
					return 1;
				} else if ( request.target == mLarge && mode == "stall" ) {
					std::puts( "stalled request" );
					continue;
				} else if ( request.target == mLarge && mode == "reacquire" ) {
					acquire( request.selection, mWindow );
					continue;
				} else if ( request.target == mLarge && requestor == XCB_NONE ) {
					requestor = request.requestor;
					property = output;
					sent = 0;
					constexpr std::uint32_t events =
						XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY;
					mXcb.change_window_attributes( mConnection, requestor, XCB_CW_EVENT_MASK,
												   &events );
					const std::array<std::uint32_t, 1> size{
						mode == "incr-zero-hint" ? 0 : static_cast<std::uint32_t>( LargeSize ) };
					change<std::uint32_t>( requestor, property, mIncr, size );
					reply.notify.property = output;
				}
				mXcb.send_event( mConnection, false, request.requestor, 0, reply.bytes );
				mXcb.flush( mConnection );
			} else if ( eventType == XCB_PROPERTY_NOTIFY ) {
				const auto& changed =
					reinterpret_cast<const xcb_property_notify_event_t&>( *event );
				if ( changed.window != requestor || changed.atom != property ||
					 changed.state != XCB_PROPERTY_DELETE )
					continue;
				if ( mode == "incr-stall" && sent != 0 ) {
					std::puts( "stalled after an INCR chunk" );
					continue;
				}
				const int count = std::min( ChunkSize, static_cast<int>( LargeSize ) - sent );
				change<unsigned char>( requestor, property, mLarge,
									   std::span( chunk ).first( count ) );
				mXcb.flush( mConnection );
				sent += count;
				if ( count == 0 ) {
					std::printf( "incr complete bytes=%d chunks=%d\n", sent, sent / ChunkSize );
					requestor = XCB_NONE;
				}
			}
		}
	}

	const XcbApi& mXcb;
	xcb_connection_t* mConnection;
	xcb_window_t mWindow;
	xcb_atom_t mClipboard;
	xcb_atom_t mManager;
	xcb_atom_t mTargets;
	xcb_atom_t mLarge;
	xcb_atom_t mIncr;
};

} // namespace

int main( int argc, char* argv[] ) {
	std::setvbuf( stdout, nullptr, _IONBF, 0 );
	const char* isolated = std::getenv( "EEPP_CLIPBOARD_PROBE" );
	if ( argc != 2 || !isolated || std::string_view( isolated ) != "isolated" )
		return 2;
	const std::string_view mode = argv[1];
	constexpr std::string_view modes[]{ "watch",		"state",	   "clear",
										"incr",			"stall",	   "manager",
										"verify",		"verify-text", "verify-primary-text",
										"destroy",		"text",		   "primary-text",
										"latin1",		"empty",	   "invalid",
										"targets-many", "reacquire",   "incr-zero-hint",
										"incr-stall",	"verify-saved" };
	if ( std::find( std::begin( modes ), std::end( modes ), mode ) == std::end( modes ) )
		return 2;
	const auto* xcb = XcbApi::load();
	if ( !xcb )
		return 1;
	const std::unique_ptr<xcb_connection_t, decltype( xcb->disconnect )> connection(
		xcb->connect( nullptr, nullptr ), xcb->disconnect );
	return xcb->connection_has_error( connection.get() )
			   ? 1
			   : X11Fixture( *xcb, connection.get() ).run( mode );
}
