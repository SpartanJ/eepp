#include <eepp/config.hpp>

#ifdef EE_SYSTRAY_XEMBED

#include "xembedsession.hpp"

#include "../../trayimage.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <eepp/system/sys.hpp>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace EE::System::SystemTray::Private {

namespace {

constexpr Uint32 SystemTrayRequestDock = 0;
constexpr Uint32 XEmbedEmbeddedNotify = 0;
constexpr Uint32 XEmbedMapped = 1 << 0;
constexpr Uint32 XEmbedVersion = 0;
constexpr Uint32 WindowIconSize = 32;

constexpr TrayCapabilities Capabilities = TrayCapability::Activation |
										  TrayCapability::SecondaryActivation |
										  TrayCapability::Scroll | TrayCapability::ContextMenu;

/** How long destruction lets the worker withdraw the icon before it breaks the connection. */
constexpr auto ShutdownGrace = std::chrono::milliseconds( 500 );

/** How long a dock request may hold the presentation; as long as a D-Bus call may take. */
constexpr auto DockTimeout = std::chrono::seconds( 5 );

/** How long a withdrawn window may hold the presentation while the X server does not answer,
 * such as while another client grabs it. */
constexpr auto WithdrawTimeout = std::chrono::seconds( 5 );

/** Never destroyed: a worker left behind may leave it during process exit. */
ConnectGate& connectGate() {
	static auto* gate = new ConnectGate();
	return *gate;
}

} // namespace

size_t XEmbedClient::PixelFormat::stride( Uint16 width ) const {
	const size_t bits = static_cast<size_t>( width ) * bitsPerPixel;
	return ( bits + scanlinePad - 1 ) / scanlinePad * scanlinePad / 8;
}

Uint32 XEmbedClient::PixelFormat::load( const Uint8* pixel ) const {
	const int bytes = bitsPerPixel / 8;
	Uint32 value = 0;
	for ( int i = 0; i < bytes; ++i )
		value |= static_cast<Uint32>( pixel[lsbFirst ? i : bytes - 1 - i] ) << ( 8 * i );
	return value;
}

void XEmbedClient::PixelFormat::store( Uint8* pixel, Uint32 value ) const {
	const int bytes = bitsPerPixel / 8;
	for ( int i = 0; i < bytes; ++i )
		pixel[lsbFirst ? i : bytes - 1 - i] = static_cast<Uint8>( value >> ( 8 * i ) );
}

Uint32 XEmbedClient::Channel::pack( Uint32 value ) const {
	return ( ( value * max + 127 ) / 255 ) << shift;
}

Uint32 XEmbedClient::Channel::unpack( Uint32 pixel ) const {
	return max ? ( ( pixel & mask ) >> shift ) * 255 / max : 0;
}

XEmbedSession::XEmbedSession( std::shared_ptr<IconLink> link, Uint64 epoch,
							  std::shared_ptr<const IconSnapshot> snapshot ) :
	mLink( link ),
	mEpoch( epoch ),
	mClient( std::make_shared<XEmbedClient>( std::move( link ), epoch, std::move( snapshot ) ) ) {
	mThread = std::thread( [client = mClient] { client->run(); } );
}

XEmbedSession::~XEmbedSession() {
	mClient->stop();
	// The worker can wait for a reply from a stalled server: break the connection, and leave
	// a worker still connecting to finish by itself.
	if ( mClient->waitFinished( ShutdownGrace ) ||
		 ( mClient->interrupt() && mClient->waitFinished( ShutdownGrace ) ) )
		mThread.join();
	else
		mThread.detach();
	mLink->release( mEpoch );
}

void XEmbedSession::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	mClient->update( std::move( snapshot ) );
}

XEmbedClient::XEmbedClient( std::shared_ptr<IconLink> link, Uint64 epoch,
							std::shared_ptr<const IconSnapshot> snapshot ) :
	mLink( std::move( link ) ), mIcon( std::move( snapshot ) ), mEpoch( epoch ) {
	if ( pipe( mWake ) == 0 ) {
		for ( int fd : mWake ) {
			fcntl( fd, F_SETFD, FD_CLOEXEC );
			fcntl( fd, F_SETFL, O_NONBLOCK );
		}
	}
}

XEmbedClient::~XEmbedClient() {
	for ( int fd : mWake ) {
		if ( fd >= 0 )
			::close( fd );
	}
}

void XEmbedClient::stop() {
	{
		std::lock_guard lock( mMutex );
		mStop = true;
	}
	wake();
	connectGate().wake();
}

bool XEmbedClient::waitFinished( std::chrono::milliseconds timeout ) {
	std::unique_lock lock( mMutex );
	return mFinishedChanged.wait_for( lock, timeout, [this] { return mFinished; } );
}

bool XEmbedClient::interrupt() {
	std::lock_guard lock( mMutex );
	if ( mSocket < 0 )
		return false;
	// Reading ends: blocked replies fail, and the failed connection sends nothing more.
	::shutdown( mSocket, SHUT_RD );
	return true;
}

void XEmbedClient::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	{
		std::lock_guard lock( mMutex );
		mPending = std::move( snapshot );
	}
	wake();
}

void XEmbedClient::wake() {
	const char byte = 1;
	while ( mWake[1] >= 0 && ::write( mWake[1], &byte, 1 ) < 0 && errno == EINTR ) {
	}
}

bool XEmbedClient::stopping() {
	std::lock_guard lock( mMutex );
	return mStop;
}

void XEmbedClient::run() {
	const bool connected = mWake[0] >= 0 && connect();
	if ( connected )
		findManager();
	while ( !stopping() ) {
		if ( connected ) {
			while ( auto* event = mXcb->poll_for_event( mConnection ) ) {
				handle( *event );
				std::free( event );
			}
			checkWithdrawal( false );
			if ( mXcb->connection_has_error( mConnection ) ) {
				report( TrayState::Error,
						{ TrayErrorCode::ConnectionFailed, "Lost the X11 display connection" } );
				break;
			}
			mXcb->flush( mConnection );
		}
		pollfd fds[2] = {
			{ mWake[0], POLLIN, 0 },
			{ connected ? mXcb->get_file_descriptor( mConnection ) : -1, POLLIN, 0 } };
		if ( poll( fds, 2, connected ? pollTimeout() : -1 ) < 0 && errno != EINTR )
			break;
		const auto now = std::chrono::steady_clock::now();
		if ( mDockDeadline && now >= *mDockDeadline )
			dockTimedOut();
		if ( mWithdrawal && now >= mWithdrawal->deadline )
			checkWithdrawal( true );
		if ( fds[0].revents & POLLIN ) {
			char bytes[64];
			while ( ::read( mWake[0], bytes, sizeof( bytes ) ) > 0 ) {
			}
			std::shared_ptr<const IconSnapshot> next;
			{
				std::lock_guard lock( mMutex );
				next.swap( mPending );
			}
			// Withdrawn for another session that has released the presentation since.
			if ( mRetry.exchange( false ) && connected && !mWindow )
				findManager();
			if ( next && connected ) {
				const bool retitle = next->title != mIcon->title;
				const bool iconChanged = next->images != mIcon->images;
				mIcon = std::move( next );
				if ( retitle )
					setTitle();
				if ( iconChanged )
					setWindowIcon();
				draw();
			}
		}
	}
	// Idle until the session ends, so its wake pipe stays serviced.
	while ( !stopping() ) {
		pollfd fd{ mWake[0], POLLIN, 0 };
		poll( &fd, 1, -1 );
		char bytes[64];
		while ( ::read( mWake[0], bytes, sizeof( bytes ) ) > 0 ) {
		}
	}
	if ( mConnection ) {
		// Destroying the window undocks it from the manager.
		destroyWindow();
		mXcb->flush( mConnection );
		{
			std::lock_guard lock( mMutex );
			mSocket = -1;
		}
		mXcb->disconnect( mConnection );
		mConnection = nullptr;
	}
	{
		std::lock_guard lock( mMutex );
		mFinished = true;
	}
	mFinishedChanged.notify_all();
}

bool XEmbedClient::connect() {
	const char* display = std::getenv( "DISPLAY" );
	if ( !display || !*display ) {
		report( TrayState::Unavailable, { TrayErrorCode::RuntimeUnavailable, "No X11 display" } );
		return false;
	}
	mXcb = Xcb::XcbApi::load();
	if ( !mXcb ) {
		report( TrayState::Unavailable,
				{ TrayErrorCode::RuntimeUnavailable, "Could not load libxcb" } );
		return false;
	}
	int screenNumber = 0;
	// xcb_connect() cannot be cancelled: one worker at a time may wait in it.
	if ( !connectGate().enter( [this] { return stopping(); } ) )
		return false;
	mConnection = mXcb->connect( nullptr, &screenNumber );
	connectGate().leave();
	if ( mXcb->connection_has_error( mConnection ) ) {
		mXcb->disconnect( mConnection );
		mConnection = nullptr;
		report( TrayState::Unavailable,
				{ TrayErrorCode::RuntimeUnavailable, "Could not connect to the X11 display" } );
		return false;
	}
	{
		std::lock_guard lock( mMutex );
		mSocket = mXcb->get_file_descriptor( mConnection );
	}
	auto it = mXcb->setup_roots_iterator( mXcb->get_setup( mConnection ) );
	for ( int i = 0; i < screenNumber && it.rem; ++i )
		mXcb->screen_next( &it );
	mScreen = it.data;

	// Use the selected screen's tray, not screen 0.
	const std::string selection = "_NET_SYSTEM_TRAY_S" + std::to_string( screenNumber );
	const char* names[AtomCount] = { selection.c_str(), "_NET_SYSTEM_TRAY_OPCODE",
									 "MANAGER",			"_XEMBED",
									 "_XEMBED_INFO",	"_NET_SYSTEM_TRAY_VISUAL",
									 "_NET_WM_NAME",	"UTF8_STRING",
									 "_NET_WM_PID",		"_NET_WM_ICON" };
	xcb_intern_atom_cookie_t cookies[AtomCount];
	for ( int i = 0; i < AtomCount; ++i )
		cookies[i] = mXcb->intern_atom( mConnection, 0, std::strlen( names[i] ), names[i] );
	for ( int i = 0; i < AtomCount; ++i ) {
		auto* reply = mXcb->intern_atom_reply( mConnection, cookies[i], nullptr );
		mAtoms[i] = reply ? reply->atom : XCB_ATOM_NONE;
		std::free( reply );
	}
	// MANAGER broadcasts reach the root window with StructureNotify.
	const Uint32 mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY;
	mXcb->change_window_attributes( mConnection, mScreen->root, XCB_CW_EVENT_MASK, &mask );
	return true;
}

void XEmbedClient::findManager() {
	// A worker that was stuck when its session ended must not dock once the server responds.
	if ( stopping() )
		return;
	// Starting over decides about the presentation anew: a pending withdrawal must not release
	// it later, from under a new dock request.
	cancelWithdrawal();
	// Grab the server so the owner cannot change between the lookup and the subscription.
	mXcb->grab_server( mConnection );
	auto* owner = mXcb->get_selection_owner_reply(
		mConnection, mXcb->get_selection_owner( mConnection, mAtoms[Selection] ), nullptr );
	mManager = owner ? owner->owner : XCB_NONE;
	std::free( owner );
	if ( mManager ) {
		const Uint32 mask = XCB_EVENT_MASK_STRUCTURE_NOTIFY;
		mXcb->change_window_attributes( mConnection, mManager, XCB_CW_EVENT_MASK, &mask );
	}
	mXcb->ungrab_server( mConnection );
	destroyWindow();
	if ( !mManager ) {
		report( TrayState::Unavailable,
				{ TrayErrorCode::NoHost, "No X11 system tray manager is running" } );
		return;
	}
	// Claimed before the manager can show the icon. The other protocol presents the icon: wait
	// until it stops, without a word, since the main thread replaces this session once it learns
	// about the other one.
	if ( !mLink->claim( mEpoch, retry() ) ) {
		mXcb->flush( mConnection );
		return;
	}
	xcb_visualid_t visual = XCB_NONE;
	auto* property = mXcb->get_property_reply(
		mConnection,
		mXcb->get_property( mConnection, 0, mManager, mAtoms[TrayVisual], XCB_ATOM_VISUALID, 0, 1 ),
		nullptr );
	if ( property && mXcb->get_property_value_length( property ) == 4 )
		visual = *static_cast<xcb_visualid_t*>( mXcb->get_property_value( property ) );
	std::free( property );
	createWindow( visual );

	xcb_client_message_event_t message{};
	message.response_type = XCB_CLIENT_MESSAGE;
	message.format = 32;
	message.window = mManager;
	message.type = mAtoms[Opcode];
	message.data.data32[0] = XCB_CURRENT_TIME;
	message.data.data32[1] = SystemTrayRequestDock;
	message.data.data32[2] = mWindow;
	mXcb->send_event( mConnection, 0, mManager, XCB_EVENT_MASK_NO_EVENT,
					  reinterpret_cast<const char*>( &message ) );
	mXcb->flush( mConnection );
	mDockDeadline = std::chrono::steady_clock::now() + DockTimeout;
	report( TrayState::Registering );
}

void XEmbedClient::createWindow( xcb_visualid_t visual ) {
	destroyWindow();
	// Use the manager's visual when it is a 32-bit TrueColor one: the icon then has real alpha.
	const xcb_visualtype_t* type = nullptr;
	mArgb = false;
	mDepth = mScreen->root_depth;
	xcb_visualid_t chosen = mScreen->root_visual;
	for ( auto depths = mXcb->screen_allowed_depths_iterator( mScreen ); depths.rem;
		  mXcb->depth_next( &depths ) ) {
		for ( auto visuals = mXcb->depth_visuals_iterator( depths.data ); visuals.rem;
			  mXcb->visualtype_next( &visuals ) ) {
			if ( visual && visuals.data->visual_id == visual && depths.data->depth == 32 &&
				 visuals.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR ) {
				type = visuals.data;
				mDepth = 32;
				chosen = visual;
				mArgb = true;
			} else if ( !type && visuals.data->visual_id == mScreen->root_visual ) {
				type = visuals.data;
			}
		}
	}
	if ( !mArgb ) {
		// Not chosen above: look the root visual up again, without an ARGB candidate.
		type = nullptr;
		for ( auto depths = mXcb->screen_allowed_depths_iterator( mScreen ); depths.rem && !type;
			  mXcb->depth_next( &depths ) ) {
			for ( auto visuals = mXcb->depth_visuals_iterator( depths.data ); visuals.rem;
				  mXcb->visualtype_next( &visuals ) ) {
				if ( visuals.data->visual_id == mScreen->root_visual ) {
					type = visuals.data;
					break;
				}
			}
		}
	}
	const Uint32 masks[] = { type ? type->red_mask : 0xff0000, type ? type->green_mask : 0x00ff00,
							 type ? type->blue_mask : 0x0000ff };
	for ( int c = 0; c < 3; ++c ) {
		auto& channel = mChannels[c];
		channel.mask = masks[c];
		channel.shift = masks[c] ? __builtin_ctz( masks[c] ) : 0;
		channel.max = masks[c] >> channel.shift;
	}
	// draw() produces the pixmap format of the window's depth, if it is a direct color one.
	const auto* setup = mXcb->get_setup( mConnection );
	mFormat = {};
	mFormat.lsbFirst = setup->image_byte_order == XCB_IMAGE_ORDER_LSB_FIRST;
	for ( auto formats = mXcb->setup_pixmap_formats_iterator( setup ); formats.rem;
		  mXcb->format_next( &formats ) ) {
		const auto& format = *formats.data;
		if ( format.depth == mDepth &&
			 ( format.bits_per_pixel == 16 || format.bits_per_pixel == 24 ||
			   format.bits_per_pixel == 32 ) &&
			 format.scanline_pad >= 8 && type &&
			 ( type->_class == XCB_VISUAL_CLASS_TRUE_COLOR ||
			   type->_class == XCB_VISUAL_CLASS_DIRECT_COLOR ) ) {
			mFormat.bitsPerPixel = format.bits_per_pixel;
			mFormat.scanlinePad = format.scanline_pad;
		}
	}

	mWindow = mXcb->generate_id( mConnection );
	const Uint32 events = XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY |
						  XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE |
						  XCB_EVENT_MASK_ENTER_WINDOW | XCB_EVENT_MASK_LEAVE_WINDOW;
	if ( mArgb ) {
		mColormap = mXcb->generate_id( mConnection );
		mXcb->create_colormap( mConnection, XCB_COLORMAP_ALLOC_NONE, mColormap, mScreen->root,
							   chosen );
		// A depth differing from the parent's needs explicit border and colormap values.
		const Uint32 values[] = { 0, 0, events, mColormap };
		mXcb->create_window(
			mConnection, mDepth, mWindow, mScreen->root, 0, 0, mWidth, mHeight, 0,
			XCB_WINDOW_CLASS_INPUT_OUTPUT, chosen,
			XCB_CW_BACK_PIXEL | XCB_CW_BORDER_PIXEL | XCB_CW_EVENT_MASK | XCB_CW_COLORMAP, values );
	} else {
		// The parent's background shows through; draw() blends the icon over it.
		const Uint32 values[] = { XCB_BACK_PIXMAP_PARENT_RELATIVE, events };
		mXcb->create_window( mConnection, XCB_COPY_FROM_PARENT, mWindow, mScreen->root, 0, 0,
							 mWidth, mHeight, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
							 XCB_COPY_FROM_PARENT, XCB_CW_BACK_PIXMAP | XCB_CW_EVENT_MASK, values );
	}
	const Uint32 info[] = { XEmbedVersion, XEmbedMapped };
	mXcb->change_property( mConnection, XCB_PROP_MODE_REPLACE, mWindow, mAtoms[XEmbedInfo],
						   mAtoms[XEmbedInfo], 32, 2, info );
	const std::string windowClass = mIcon->id + '\0' + mIcon->id + '\0';
	mXcb->change_property( mConnection, XCB_PROP_MODE_REPLACE, mWindow, XCB_ATOM_WM_CLASS,
						   XCB_ATOM_STRING, 8, windowClass.size(), windowClass.data() );
	const Uint32 pid = static_cast<Uint32>( Sys::getProcessID() );
	mXcb->change_property( mConnection, XCB_PROP_MODE_REPLACE, mWindow, mAtoms[WmPid],
						   XCB_ATOM_CARDINAL, 32, 1, &pid );
	setTitle();
	setWindowIcon();
	mGc = mXcb->generate_id( mConnection );
	mXcb->create_gc( mConnection, mGc, mWindow, 0, nullptr );
}

void XEmbedClient::destroyWindow() {
	if ( mGc ) {
		mXcb->free_gc( mConnection, mGc );
		mGc = XCB_NONE;
	}
	if ( mWindow ) {
		mXcb->destroy_window( mConnection, mWindow );
		mWindow = XCB_NONE;
	}
	if ( mColormap ) {
		mXcb->free_colormap( mConnection, mColormap );
		mColormap = XCB_NONE;
	}
	mDocked = false;
	mDockDeadline.reset();
}

void XEmbedClient::setTitle() {
	if ( !mWindow )
		return;
	const auto& title = mIcon->title.empty() ? mIcon->id : mIcon->title;
	mXcb->change_property( mConnection, XCB_PROP_MODE_REPLACE, mWindow, mAtoms[WmName],
						   mAtoms[Utf8String], 8, title.size(), title.data() );
}

void XEmbedClient::setWindowIcon() {
	if ( !mWindow )
		return;
	const auto* image = mIcon->closestImage( WindowIconSize );
	if ( !image ) {
		mXcb->delete_property( mConnection, mWindow, mAtoms[WmIcon] );
		return;
	}
	// Keep the property small and preserve straight alpha for window icon readers.
	ImageData fitted;
	if ( image->width > WindowIconSize || image->height > WindowIconSize ) {
		fitted = TrayImage::fit( *mIcon, WindowIconSize, WindowIconSize );
		image = &fitted;
	}
	std::array<Uint32, 2 + WindowIconSize * WindowIconSize> data;
	data[0] = image->width;
	data[1] = image->height;
	const auto count = image->width * image->height;
	const Uint8* rgba = image->rgba.data();
	for ( Uint32 i = 0; i < count; ++i, rgba += 4 )
		data[i + 2] = Uint32( rgba[3] ) << 24 | Uint32( rgba[0] ) << 16 | Uint32( rgba[1] ) << 8 |
					  Uint32( rgba[2] );
	mXcb->change_property( mConnection, XCB_PROP_MODE_REPLACE, mWindow, mAtoms[WmIcon],
						   XCB_ATOM_CARDINAL, 32, count + 2, data.data() );
}

void XEmbedClient::handle( const xcb_generic_event_t& event ) {
	switch ( event.response_type & 0x7f ) {
		case 0: {
			// A request failed: usually a window that vanished between two requests.
			const auto& error = reinterpret_cast<const xcb_generic_error_t&>( event );
			if ( mManager && error.resource_id == mManager ) {
				mManager = XCB_NONE;
				findManager();
			}
			break;
		}
		case XCB_CLIENT_MESSAGE: {
			const auto& message = reinterpret_cast<const xcb_client_message_event_t&>( event );
			if ( message.type == mAtoms[Manager] && message.data.data32[1] == mAtoms[Selection] ) {
				// A new tray manager took the selection.
				if ( static_cast<xcb_window_t>( message.data.data32[2] ) != mManager || !mDocked )
					findManager();
			} else if ( message.type == mAtoms[XEmbed] && message.window == mWindow &&
						message.data.data32[1] == XEmbedEmbeddedNotify ) {
				docked();
			}
			break;
		}
		case XCB_REPARENT_NOTIFY: {
			const auto& reparent = reinterpret_cast<const xcb_reparent_notify_event_t&>( event );
			if ( reparent.window != mWindow )
				break;
			// Some managers never send XEMBED_EMBEDDED_NOTIFY: the reparent confirms docking.
			if ( reparent.parent != mScreen->root ) {
				docked();
			} else {
				// The manager cannot map the released window again. Another dock request waits
				// for a new manager or a new session.
				withdraw( { TrayErrorCode::NoHost, "The X11 system tray released the icon" } );
			}
			break;
		}
		case XCB_DESTROY_NOTIFY: {
			const auto& destroy = reinterpret_cast<const xcb_destroy_notify_event_t&>( event );
			if ( destroy.window == mManager ) {
				// Wait for the next MANAGER broadcast; another manager may own it already.
				mManager = XCB_NONE;
				findManager();
			} else if ( destroy.window == mWindow ) {
				// Another client destroyed the icon window: dock a new one.
				mWindow = XCB_NONE;
				destroyWindow();
				findManager();
			}
			break;
		}
		case XCB_CONFIGURE_NOTIFY: {
			const auto& configure = reinterpret_cast<const xcb_configure_notify_event_t&>( event );
			if ( configure.window == mWindow &&
				 ( configure.width != mWidth || configure.height != mHeight ) ) {
				mWidth = configure.width;
				mHeight = configure.height;
				draw();
			}
			break;
		}
		case XCB_EXPOSE: {
			const auto& expose = reinterpret_cast<const xcb_expose_event_t&>( event );
			if ( expose.window == mWindow && expose.count == 0 )
				draw();
			break;
		}
		case XCB_ENTER_NOTIFY:
		case XCB_LEAVE_NOTIFY: {
			// The tray draws no tooltip: the icon's tooltip presenter shows one while hovering.
			const auto& crossing = reinterpret_cast<const xcb_enter_notify_event_t&>( event );
			if ( crossing.event == mWindow && crossing.detail != XCB_NOTIFY_DETAIL_INFERIOR ) {
				mLink->hover( mEpoch, ( event.response_type & 0x7f ) == XCB_ENTER_NOTIFY,
							  { crossing.root_x, crossing.root_y } );
			}
			break;
		}
		case XCB_BUTTON_PRESS:
		case XCB_BUTTON_RELEASE: {
			const auto& press = reinterpret_cast<const xcb_button_release_event_t&>( event );
			if ( press.event == mWindow )
				button( press, ( event.response_type & 0x7f ) == XCB_BUTTON_PRESS );
			break;
		}
		default:
			break;
	}
}

void XEmbedClient::button( const xcb_button_release_event_t& event, bool press ) {
	TrayEvent trayEvent;
	trayEvent.position = { event.root_x, event.root_y };
	trayEvent.hasPosition = true;
	// Wheel steps arrive as press and release pairs of buttons 4 to 7: count the presses.
	if ( event.detail >= 4 && event.detail <= 7 ) {
		if ( !press )
			return;
		trayEvent.type = TrayEventType::Scroll;
		trayEvent.horizontalScroll = event.detail >= 6;
		trayEvent.scrollDelta = event.detail == 4 || event.detail == 6 ? -1 : 1;
	} else {
		if ( press )
			return;
		switch ( event.detail ) {
			case 1:
				trayEvent.type = TrayEventType::Activate;
				break;
			case 2:
				trayEvent.type = TrayEventType::SecondaryActivate;
				break;
			case 3:
				// TrayIcon presents its menu through the menu presenter, if one is installed.
				trayEvent.type = TrayEventType::ContextMenu;
				break;
			default:
				return;
		}
	}
	mLink->event( mEpoch, std::move( trayEvent ) );
}

void XEmbedClient::draw() {
	if ( !mWindow || !mWidth || !mHeight || !mFormat.bitsPerPixel )
		return;
	const auto image = TrayImage::fit( *mIcon, mWidth, mHeight );
	if ( image.rgba.empty() )
		return;
	const size_t stride = mFormat.stride( mWidth );
	const size_t pixelBytes = mFormat.bitsPerPixel / 8;
	std::vector<Uint8> data( stride * mHeight );
	const Uint8* rgba = image.rgba.data();
	if ( mArgb ) {
		// ARGB visuals are composited with premultiplied alpha.
		for ( size_t y = 0; y < mHeight; ++y ) {
			Uint8* row = data.data() + y * stride;
			for ( size_t x = 0; x < mWidth; ++x, rgba += 4 ) {
				const Uint32 a = rgba[3];
				Uint32 pixel = a << 24;
				for ( int c = 0; c < 3; ++c )
					pixel |= mChannels[c].pack( rgba[c] * a / 255 );
				mFormat.store( row + x * pixelBytes, pixel );
			}
		}
	} else {
		// Blend over the parent's background, which clearing the window paints.
		mXcb->clear_area( mConnection, 0, mWindow, 0, 0, mWidth, mHeight );
		auto* background =
			mXcb->get_image_reply( mConnection,
								   mXcb->get_image( mConnection, XCB_IMAGE_FORMAT_Z_PIXMAP, mWindow,
													0, 0, mWidth, mHeight, ~0u ),
								   nullptr );
		const bool usable =
			background && background->depth == mDepth &&
			mXcb->get_image_data_length( background ) >= static_cast<int>( stride * mHeight );
		const Uint8* under = usable ? mXcb->get_image_data( background ) : nullptr;
		for ( size_t y = 0; y < mHeight; ++y ) {
			Uint8* row = data.data() + y * stride;
			for ( size_t x = 0; x < mWidth; ++x, rgba += 4 ) {
				const Uint32 a = rgba[3];
				const Uint32 below =
					under ? mFormat.load( under + y * stride + x * pixelBytes ) : 0;
				Uint32 pixel = 0;
				for ( int c = 0; c < 3; ++c ) {
					const Uint32 base = mChannels[c].unpack( below );
					pixel |= mChannels[c].pack( ( rgba[c] * a + base * ( 255 - a ) ) / 255 );
				}
				mFormat.store( row + x * pixelBytes, pixel );
			}
		}
		std::free( background );
	}
	mXcb->put_image( mConnection, XCB_IMAGE_FORMAT_Z_PIXMAP, mWindow, mGc, mWidth, mHeight, 0, 0, 0,
					 mDepth, data.size(), data.data() );
	mXcb->flush( mConnection );
}

std::function<void()> XEmbedClient::retry() {
	// Weak: a refused worker that outlived its session must not be kept or woken.
	return [weak = weak_from_this()] {
		if ( auto self = weak.lock() ) {
			self->mRetry = true;
			self->wake();
		}
	};
}

void XEmbedClient::docked() {
	if ( mDocked || stopping() )
		return;
	if ( !mLink->claim( mEpoch, retry() ) ) {
		// The other protocol registered first: withdraw until it releases the presentation.
		destroyWindow();
		mXcb->flush( mConnection );
		return;
	}
	mDocked = true;
	mDockDeadline.reset();
	report( TrayState::Registered );
}

void XEmbedClient::dockTimedOut() {
	// A late dock finds no window to show. Another dock request waits for a new manager (a
	// MANAGER broadcast) or a new session.
	withdraw( { TrayErrorCode::RegistrationFailed, "The X11 system tray did not dock the icon" } );
}

void XEmbedClient::withdraw( TrayDiagnostic diagnostic ) {
	destroyWindow();
	// Requests are processed in order: once this one is answered, the window is gone.
	const auto cookie = mXcb->get_input_focus( mConnection );
	mXcb->flush( mConnection );
	mWithdrawal = Withdrawal{ cookie.sequence, std::chrono::steady_clock::now() + WithdrawTimeout,
							  std::move( diagnostic ) };
}

void XEmbedClient::checkWithdrawal( bool expired ) {
	if ( !mWithdrawal )
		return;
	void* reply = nullptr;
	xcb_generic_error_t* error = nullptr;
	if ( mXcb->poll_for_reply( mConnection, mWithdrawal->sequence, &reply, &error ) ) {
		std::free( reply );
		std::free( error );
	} else if ( expired ) {
		// The X server stalls: hand the icon over all the same.
		mXcb->discard_reply( mConnection, mWithdrawal->sequence );
	} else {
		return;
	}
	auto diagnostic = std::move( mWithdrawal->diagnostic );
	mWithdrawal.reset();
	report( TrayState::Unavailable, std::move( diagnostic ) );
}

void XEmbedClient::cancelWithdrawal() {
	if ( !mWithdrawal )
		return;
	// A reply nobody waits for would stay queued on the connection.
	mXcb->discard_reply( mConnection, mWithdrawal->sequence );
	mWithdrawal.reset();
}

int XEmbedClient::pollTimeout() const {
	std::optional<std::chrono::steady_clock::time_point> next = mDockDeadline;
	if ( mWithdrawal && ( !next || mWithdrawal->deadline < *next ) )
		next = mWithdrawal->deadline;
	if ( !next )
		return -1;
	const auto left =
		std::chrono::ceil<std::chrono::milliseconds>( *next - std::chrono::steady_clock::now() );
	return static_cast<int>( std::max<std::chrono::milliseconds::rep>( 0, left.count() ) );
}

void XEmbedClient::report( TrayState state, TrayDiagnostic diagnostic ) {
	// A dock request pending (Registering) keeps the presentation too.
	if ( state != TrayState::Registered && state != TrayState::Registering )
		mLink->release( mEpoch );
	if ( state == mReported && diagnostic.code == mReportedCode )
		return;
	mReported = state;
	mReportedCode = diagnostic.code;
	mLink->status( mEpoch, TrayBackend::XEmbed, state,
				   state == TrayState::Registered ? Capabilities : 0, std::move( diagnostic ) );
}

} // namespace EE::System::SystemTray::Private

#endif
