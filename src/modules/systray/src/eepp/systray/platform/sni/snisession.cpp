#include <eepp/config.hpp>

#ifdef EE_SYSTRAY_SNI

#include "snisession.hpp"
#include <algorithm>

namespace EE::System::SystemTray::Private {

using namespace EE::System::Dbus;

namespace {

constexpr char Watcher[] = "org.kde.StatusNotifierWatcher";
constexpr char WatcherPath[] = "/StatusNotifierWatcher";
constexpr char ItemInterface[] = "org.kde.StatusNotifierItem";
constexpr char ItemPath[] = "/StatusNotifierItem";
constexpr char MenuPath[] = "/MenuBar";
/** The conventional Menu value of an item without a dbusmenu. */
constexpr char NoMenuPath[] = "/NO_DBUSMENU";
constexpr size_t MaxActivationToken = 1024;

/** How long destruction waits for the worker before leaving it behind. */
constexpr auto ShutdownGrace = std::chrono::milliseconds( 500 );

/** Never destroyed: a worker left behind may leave it during process exit. */
ConnectGate& connectGate() {
	static auto* gate = new ConnectGate();
	return *gate;
}

constexpr TrayCapabilities Capabilities =
	TrayCapability::Activation | TrayCapability::SecondaryActivation | TrayCapability::Scroll |
	TrayCapability::ToolTip | TrayCapability::ContextMenu | TrayCapability::IconThemeName;

constexpr const char* ItemProperties[] = { "Category",
										   "Id",
										   "Title",
										   "Status",
										   "WindowId",
										   "IconThemePath",
										   "IconName",
										   "IconPixmap",
										   "OverlayIconName",
										   "OverlayIconPixmap",
										   "AttentionIconName",
										   "AttentionIconPixmap",
										   "AttentionMovieName",
										   "ToolTip",
										   "ItemIsMenu",
										   "Menu" };

constexpr char Introspection[] = DBUS_INTROSPECT_1_0_XML_DOCTYPE_DECL_NODE
	"<node>"
	"<interface name='org.kde.StatusNotifierItem'>"
	"<property name='Category' type='s' access='read'/>"
	"<property name='Id' type='s' access='read'/>"
	"<property name='Title' type='s' access='read'/>"
	"<property name='Status' type='s' access='read'/>"
	"<property name='WindowId' type='i' access='read'/>"
	"<property name='IconThemePath' type='s' access='read'/>"
	"<property name='IconName' type='s' access='read'/>"
	"<property name='IconPixmap' type='a(iiay)' access='read'/>"
	"<property name='OverlayIconName' type='s' access='read'/>"
	"<property name='OverlayIconPixmap' type='a(iiay)' access='read'/>"
	"<property name='AttentionIconName' type='s' access='read'/>"
	"<property name='AttentionIconPixmap' type='a(iiay)' access='read'/>"
	"<property name='AttentionMovieName' type='s' access='read'/>"
	"<property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
	"<property name='ItemIsMenu' type='b' access='read'/>"
	"<property name='Menu' type='o' access='read'/>"
	"<method name='ContextMenu'><arg name='x' type='i' direction='in'/>"
	"<arg name='y' type='i' direction='in'/></method>"
	"<method name='Activate'><arg name='x' type='i' direction='in'/>"
	"<arg name='y' type='i' direction='in'/></method>"
	"<method name='SecondaryActivate'><arg name='x' type='i' direction='in'/>"
	"<arg name='y' type='i' direction='in'/></method>"
	"<method name='Scroll'><arg name='delta' type='i' direction='in'/>"
	"<arg name='orientation' type='s' direction='in'/></method>"
	"<method name='ProvideXdgActivationToken'><arg name='token' type='s' direction='in'/>"
	"</method>"
	"<signal name='NewTitle'/>"
	"<signal name='NewIcon'/>"
	"<signal name='NewAttentionIcon'/>"
	"<signal name='NewOverlayIcon'/>"
	"<signal name='NewMenu'/>"
	"<signal name='NewToolTip'/>"
	"<signal name='NewStatus'><arg name='status' type='s'/></signal>"
	"</interface>" EE_SYSTRAY_DBUS_STANDARD_INTERFACES "</node>";

bool writeEmptyPixmaps( DbusWriter& writer ) {
	return writer.container( DBUS_TYPE_ARRAY, "(iiay)", []( DbusWriter& ) { return true; } );
}

} // namespace

SniSession::SniSession( std::shared_ptr<IconLink> link, Uint64 epoch,
						std::shared_ptr<const IconSnapshot> snapshot ) :
	mLink( link ),
	mEpoch( epoch ),
	mClient( std::make_shared<SniClient>( std::move( link ), epoch, std::move( snapshot ) ) ) {
	mThread = std::thread( [client = mClient] { client->run(); } );
}

SniSession::~SniSession() {
	mClient->stop();
	// Connecting can block in libdbus without a way to cancel it: leave such a worker to finish
	// by itself, holding its own reference to the client.
	if ( mClient->waitFinished( ShutdownGrace ) )
		mThread.join();
	else
		mThread.detach();
	mLink->release( mEpoch );
}

void SniSession::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	mClient->update( std::move( snapshot ) );
}

SniClient::SniClient( std::shared_ptr<IconLink> link, Uint64 epoch,
					  std::shared_ptr<const IconSnapshot> snapshot ) :
	mLink( std::move( link ) ),
	mMenu( mBus, MenuPath ),
	mIcon( std::move( snapshot ) ),
	mEpoch( epoch ) {}

void SniClient::stop() {
	{
		std::lock_guard lock( mMutex );
		mStop = true;
	}
	mChanged.notify_all();
	mBus.wake();
	connectGate().wake();
}

bool SniClient::waitFinished( std::chrono::milliseconds timeout ) {
	std::unique_lock lock( mMutex );
	return mChanged.wait_for( lock, timeout, [this] { return mFinished; } );
}

void SniClient::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	{
		std::lock_guard lock( mMutex );
		mPending = std::move( snapshot );
	}
	mBus.wake();
}

std::function<void()> SniClient::retry() {
	// Weak: a refused worker that outlived its session must not be kept alive or woken.
	return [weak = weak_from_this()] {
		if ( auto self = weak.lock() ) {
			{
				std::lock_guard lock( self->mMutex );
				self->mRetry = true;
			}
			self->mChanged.notify_all();
		}
	};
}

bool SniClient::stopping() {
	std::lock_guard lock( mMutex );
	return mStop;
}

void SniClient::takePending() {
	std::shared_ptr<const IconSnapshot> next;
	{
		std::lock_guard lock( mMutex );
		next.swap( mPending );
	}
	if ( !next )
		return;
	if ( mBus.connected() )
		apply( std::move( next ) );
	else
		mIcon = std::move( next );
}

bool SniClient::pause( std::optional<std::chrono::milliseconds> delay ) {
	std::unique_lock lock( mMutex );
	auto ready = [this] { return mStop || mRetry; };
	if ( delay )
		mChanged.wait_for( lock, *delay, ready );
	else
		mChanged.wait( lock, ready );
	mRetry = false;
	return !mStop;
}

void SniClient::run() {
	using namespace std::chrono_literals;
	constexpr std::chrono::milliseconds MinDelay = 1s;
	constexpr std::chrono::milliseconds MaxDelay = 30s;
	auto delay = MinDelay;
	while ( !stopping() ) {
		takePending();
		if ( start() ) {
			const auto started = std::chrono::steady_clock::now();
			serve();
			// Closing the connection withdraws the item from the watcher: only then may the other
			// protocol present the icon.
			mBus.close();
			unclaim();
			// A connection that lasted starts the delays over.
			if ( std::chrono::steady_clock::now() - started >= MaxDelay )
				delay = MinDelay;
		}
		if ( stopping() )
			break;
		if ( mWithdraw ) {
			// The watcher may have accepted a registration that failed: it went with the
			// connection; try again later.
			mWithdraw = false;
			if ( !pause( delay ) )
				break;
			delay = std::min( delay * 2, MaxDelay );
			continue;
		}
		if ( mRestart ) {
			// Withdrawn from a watcher without host: register anew once one exists.
			mRestart = false;
			continue;
		}
		if ( mYielded ) {
			// Until the other session releases the presentation; the main thread may also end
			// this session first.
			if ( !pause( std::nullopt ) )
				break;
			mYielded = false;
			continue;
		}
		// No session bus, or it went away: it may come (back) later.
		if ( !pause( delay ) )
			break;
		delay = std::min( delay * 2, MaxDelay );
	}
	mBus.close();
	unclaim();
	{
		std::lock_guard lock( mMutex );
		mFinished = true;
	}
	mChanged.notify_all();
}

void SniClient::serve() {
	while ( !stopping() && !mYielded && !mRestart && !mWithdraw ) {
		if ( mBus.wait() == DbusConnection::Step::Failed ) {
			report( TrayState::Unavailable,
					{ TrayErrorCode::ConnectionFailed, "Lost the D-Bus session bus connection" } );
			return;
		}
		while ( !mYielded && !mRestart && !mWithdraw ) {
			auto message = mBus.next();
			if ( !message )
				break;
			handle( std::move( message ) );
		}
		if ( !mYielded && !mRestart && !mWithdraw )
			takePending();
	}
}

bool SniClient::start() {
	mWatcher.clear();
	mActivationToken.clear();
	mOwnerCall = mRegisterCall = mHostCall = 0;
	mRegistered = mHostRegistered = false;
	// Connecting blocks in libdbus: one worker at a time may wait there.
	if ( !connectGate().enter( [this] { return stopping(); } ) )
		return false;
	const bool opened = mBus.open();
	connectGate().leave();
	if ( !opened ) {
		report( TrayState::Unavailable, { TrayErrorCode::RuntimeUnavailable,
										  "Could not connect to the D-Bus session bus" } );
		return false;
	}
	if ( !mBus.exportObject( ItemPath ) || !mBus.exportObject( MenuPath ) ) {
		mBus.close();
		report( TrayState::Error, { TrayErrorCode::RegistrationFailed,
									"Could not export the StatusNotifierItem objects" } );
		return false;
	}
	mMenu.setMenu( mIcon->menu );
	// Subscribe before asking for the owner, so no watcher change can fall in between.
	for ( const char* rule :
		  { "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
			"member='NameOwnerChanged',arg0='org.kde.StatusNotifierWatcher'",
			"type='signal',sender='org.kde.StatusNotifierWatcher',"
			"interface='org.kde.StatusNotifierWatcher'",
			// Some watchers announce hosts only as a property change.
			"type='signal',sender='org.kde.StatusNotifierWatcher',"
			"interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',"
			"path='/StatusNotifierWatcher'" } ) {
		auto match = mBus.busMethod( "AddMatch" );
		auto writer = match.write();
		if ( writer.string( rule ) )
			mBus.call( std::move( match ) );
	}
	auto owner = mBus.busMethod( "GetNameOwner" );
	auto writer = owner.write();
	if ( writer.string( Watcher ) )
		mOwnerCall = mBus.call( std::move( owner ) );
	report();
	return true;
}

void SniClient::apply( std::shared_ptr<const IconSnapshot> snapshot ) {
	auto old = std::exchange( mIcon, std::move( snapshot ) );
	if ( old->title != mIcon->title )
		emit( "NewTitle" );
	if ( old->images != mIcon->images || old->iconName != mIcon->iconName )
		emit( "NewIcon" );
	if ( old->toolTip != mIcon->toolTip )
		emit( "NewToolTip" );
	if ( !old->menu != !mIcon->menu || old->interaction != mIcon->interaction )
		emit( "NewMenu" );
	mMenu.setMenu( mIcon->menu );
}

void SniClient::emit( const char* member ) {
	auto signal = mBus.signal( ItemPath, ItemInterface, member );
	if ( signal )
		mBus.send( std::move( signal ) );
}

void SniClient::handle( Message message ) {
	switch ( message.type() ) {
		case Message::Type::Signal: {
			if ( message.sender() == DBUS_SERVICE_DBUS &&
				 message.isSignal( DBUS_INTERFACE_DBUS, "NameOwnerChanged" ) &&
				 message.hasSignature( "sss" ) ) {
				auto reader = message.read();
				const std::string_view name = reader.string();
				if ( name == Watcher && reader.next() && reader.next() )
					watcherChanged( reader.string() );
			} else if ( !mWatcher.empty() && message.sender() == mWatcher ) {
				if ( message.isSignal( Watcher, "StatusNotifierHostRegistered" ) ) {
					mHostRegistered = true;
					reconcile();
					report();
				} else if ( message.isSignal( Watcher, "StatusNotifierHostUnregistered" ) ||
							( message.isSignal( DBUS_INTERFACE_PROPERTIES, "PropertiesChanged" ) &&
							  message.path() == WatcherPath ) ) {
					// Another host may remain registered.
					queryHost();
				}
			}
			break;
		}
		case Message::Type::MethodCall: {
			if ( message.path() == ItemPath ) {
				handleItemCall( message );
			} else if ( message.path() == MenuPath ) {
				DbusMenu::Clicks clicks;
				mMenu.handle( message, clicks );
				// KDE provides a token when it opens the menu: it belongs to the selection.
				for ( auto id : clicks )
					mLink->menuAction( mEpoch, id, std::exchange( mActivationToken, {} ) );
			} else if ( !message.noReply() ) {
				mBus.send(
					mBus.error( message, DBUS_ERROR_UNKNOWN_OBJECT, "Unknown object path" ) );
			}
			break;
		}
		case Message::Type::MethodReturn:
		case Message::Type::Error:
			handleReply( message );
			break;
		default:
			break;
	}
}

void SniClient::handleReply( const Message& reply ) {
	const auto serial = reply.replySerial();
	const auto error = reply.error();
	if ( serial == mOwnerCall ) {
		mOwnerCall = 0;
		const char* owner =
			error.empty() && reply.hasSignature( "s" ) ? reply.read().string() : nullptr;
		watcherChanged( owner ? owner : "" );
	} else if ( serial == mRegisterCall ) {
		mRegisterCall = 0;
		if ( error.empty() ) {
			mRegistered = true;
			report();
			return;
		}
		// A timeout or an error may still leave the item registered: withdraw it with the
		// connection before the other protocol may take over.
		mWithdraw = true;
		report( TrayState::Error,
				{ error == DBUS_ERROR_ACCESS_DENIED ? TrayErrorCode::PermissionDenied
													: TrayErrorCode::RegistrationFailed,
				  "The StatusNotifierWatcher rejected the icon: " + std::string( error ) } );
	} else if ( serial == mHostCall ) {
		mHostCall = 0;
		bool registered = false;
		if ( error.empty() && reply.hasSignature( "v" ) )
			reply.read().child( DBUS_TYPE_VARIANT ).read( registered );
		mHostRegistered = registered;
		reconcile();
		report();
	}
}

void SniClient::watcherChanged( std::string owner ) {
	mBus.cancel( std::exchange( mRegisterCall, 0 ) );
	mBus.cancel( std::exchange( mHostCall, 0 ) );
	mRegistered = false;
	mHostRegistered = false;
	const bool changed = !mWatcher.empty() && owner != mWatcher;
	mWatcher = std::move( owner );
	if ( changed && mClaimed ) {
		// The old watcher may live on, without its name or replaced, and keep listing the item:
		// withdraw it with the connection before releasing the presentation, and register anew.
		mRestart = true;
		report( TrayState::Unavailable,
				{ TrayErrorCode::NoHost, mWatcher.empty()
											 ? "No StatusNotifierItem watcher is running"
											 : "The StatusNotifierItem watcher was replaced" } );
		return;
	}
	// Registration waits for a host: see reconcile().
	if ( !mWatcher.empty() )
		queryHost();
	report();
}

void SniClient::unclaim() {
	if ( std::exchange( mClaimed, false ) )
		mLink->release( mEpoch );
}

void SniClient::reconcile() {
	if ( mWatcher.empty() )
		return;
	if ( mHostRegistered ) {
		if ( mRegistered || mRegisterCall )
			return;
		// Claimed before the watcher can expose the item: the other protocol may present the
		// icon already.
		if ( !mLink->claim( mEpoch, retry() ) ) {
			mYielded = true;
			return;
		}
		mClaimed = true;
		const std::string name( mBus.uniqueName() );
		mRegisterCall = watcherCall( Watcher, "RegisterStatusNotifierItem",
									 [&]( Writer& w ) { return w.string( name.c_str() ); } );
		if ( !mRegisterCall ) {
			mWithdraw = true;
			report( TrayState::Error, { TrayErrorCode::RegistrationFailed,
										"Could not register with the StatusNotifierWatcher" } );
		}
	} else if ( mRegistered || mRegisterCall ) {
		// The watcher keeps the item for a host that may come back while the other protocol
		// presents the icon: withdraw it with the connection.
		mRestart = true;
	}
}

void SniClient::queryHost() {
	mBus.cancel( mHostCall );
	mHostCall = watcherCall( DBUS_INTERFACE_PROPERTIES, "Get", []( Writer& w ) {
		return w.string( Watcher ) && w.string( "IsStatusNotifierHostRegistered" );
	} );
}

Uint32 SniClient::watcherCall( const char* interface, const char* member, auto append ) {
	// Address the current owner, so a reply can only come from the watcher it was sent to.
	auto message = mBus.method( mWatcher.c_str(), WatcherPath, interface, member );
	if ( !message )
		return 0;
	auto writer = message.write();
	return append( writer ) ? mBus.call( std::move( message ) ) : 0;
}

void SniClient::report() {
	// While a question is pending, an icon already reported unavailable stays so.
	auto pending = [this] {
		if ( mReported != TrayState::Unavailable && mReported != TrayState::Error )
			report( TrayState::Registering, {} );
	};
	if ( mWatcher.empty() && mOwnerCall ) {
		pending();
	} else if ( mWatcher.empty() ) {
		report( TrayState::Unavailable,
				{ TrayErrorCode::NoHost, "No StatusNotifierItem watcher is running" } );
	} else if ( !mHostRegistered && mHostCall ) {
		pending();
	} else if ( !mHostRegistered || mRestart ) {
		report( TrayState::Unavailable,
				{ TrayErrorCode::NoHost, "No StatusNotifierItem host is running" } );
	} else if ( !mRegistered ) {
		pending();
	} else {
		report( TrayState::Registered, {} );
	}
}

void SniClient::report( TrayState state, TrayDiagnostic diagnostic ) {
	if ( state == mReported && diagnostic.code == mReportedDiagnostic.code )
		return;
	mReported = state;
	mReportedDiagnostic = diagnostic;
	mLink->status( mEpoch, TrayBackend::StatusNotifierItem, state,
				   state == TrayState::Registered ? Capabilities : 0, std::move( diagnostic ) );
}

void SniClient::handleItemCall( const Message& call ) {
	auto reader = call.read();
	auto respond = [&]( auto append ) {
		if ( call.noReply() )
			return;
		auto message = mBus.reply( call );
		auto writer = message.write();
		if ( append( writer ) )
			mBus.send( std::move( message ) );
		else
			mBus.send( mBus.error( call, DBUS_ERROR_FAILED, "Could not encode the reply" ) );
	};
	auto fail = [&]( const char* name, const char* text ) {
		if ( !call.noReply() )
			mBus.send( mBus.error( call, name, text ) );
	};
	auto ok = []( Writer& ) { return true; };

	if ( call.isMethodCall( DBUS_INTERFACE_INTROSPECTABLE, "Introspect" ) ) {
		respond( []( Writer& w ) { return w.string( Introspection ); } );
	} else if ( call.isMethodCall( DBUS_INTERFACE_PROPERTIES, "Get" ) ) {
		const char* interface = call.hasSignature( "ss" ) ? reader.string() : nullptr;
		const char* name = interface && reader.next() ? reader.string() : nullptr;
		if ( !name || std::string_view( interface ) != ItemInterface ) {
			fail( DBUS_ERROR_UNKNOWN_INTERFACE, "Unknown interface" );
		} else if ( std::none_of(
						std::begin( ItemProperties ), std::end( ItemProperties ),
						[&]( const char* p ) { return std::string_view( p ) == name; } ) ) {
			fail( DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property" );
		} else {
			respond( [&]( Writer& w ) { return writeProperty( w, name ); } );
		}
	} else if ( call.isMethodCall( DBUS_INTERFACE_PROPERTIES, "GetAll" ) ) {
		const char* interface = call.hasSignature( "s" ) ? reader.string() : nullptr;
		if ( !interface || std::string_view( interface ) != ItemInterface ) {
			fail( DBUS_ERROR_UNKNOWN_INTERFACE, "Unknown interface" );
			return;
		}
		respond( [&]( Writer& w ) {
			return w.container( DBUS_TYPE_ARRAY, "{sv}", [&]( Writer& dict ) {
				for ( const char* name : ItemProperties ) {
					if ( !dict.container( DBUS_TYPE_DICT_ENTRY, nullptr, [&]( Writer& entry ) {
							 return entry.string( name ) && writeProperty( entry, name );
						 } ) )
						return false;
				}
				return true;
			} );
		} );
	} else if ( call.isMethodCall( DBUS_INTERFACE_PROPERTIES, "Set" ) ) {
		fail( DBUS_ERROR_PROPERTY_READ_ONLY, "StatusNotifierItem properties are read-only" );
	} else if ( call.isMethodCall( ItemInterface, "Activate" ) ) {
		interaction( TrayEventType::Activate, call );
		respond( ok );
	} else if ( call.isMethodCall( ItemInterface, "SecondaryActivate" ) ) {
		interaction( TrayEventType::SecondaryActivate, call );
		respond( ok );
	} else if ( call.isMethodCall( ItemInterface, "ContextMenu" ) ) {
		interaction( TrayEventType::ContextMenu, call );
		respond( ok );
	} else if ( call.isMethodCall( ItemInterface, "Scroll" ) ) {
		Int32 delta = 0;
		const char* orientation = nullptr;
		if ( !call.hasSignature( "is" ) || !reader.read( delta ) || !reader.next() ||
			 !( orientation = reader.string() ) ) {
			fail( DBUS_ERROR_INVALID_ARGS, "Expected (is)" );
			return;
		}
		TrayEvent event;
		event.type = TrayEventType::Scroll;
		event.scrollDelta = delta;
		event.horizontalScroll = std::string_view( orientation ) == "horizontal";
		mLink->event( mEpoch, std::move( event ) );
		respond( ok );
	} else if ( call.isMethodCall( ItemInterface, "ProvideXdgActivationToken" ) ) {
		// KDE sends the token of the triggering input just before Activate.
		const char* token = call.hasSignature( "s" ) ? reader.string() : nullptr;
		mActivationToken =
			token && std::string_view( token ).size() <= MaxActivationToken ? token : "";
		respond( ok );
	} else {
		fail( DBUS_ERROR_UNKNOWN_METHOD, "Unknown method" );
	}
}

void SniClient::interaction( TrayEventType type, const Message& call ) {
	TrayEvent event;
	event.type = type;
	auto reader = call.read();
	if ( call.hasSignature( "ii" ) && reader.read( event.position.x ) && reader.next() &&
		 reader.read( event.position.y ) )
		event.hasPosition = event.position.x != 0 || event.position.y != 0;
	if ( type != TrayEventType::ContextMenu )
		event.activationToken = std::exchange( mActivationToken, {} );
	mLink->event( mEpoch, std::move( event ) );
}

bool SniClient::writePixmaps( Writer& writer ) {
	if ( !mIcon->hasImages() )
		return writeEmptyPixmaps( writer );
	if ( mPixmapSource != mIcon->images.get() ) {
		// StatusNotifierItem pixmaps are ARGB32 in network byte order: A, R, G, B.
		mPixmaps.clear();
		for ( const auto& image : *mIcon->images ) {
			auto& argb = mPixmaps.emplace_back( image.rgba.size() );
			for ( size_t i = 0; i < image.rgba.size(); i += 4 ) {
				argb[i] = image.rgba[i + 3];
				argb[i + 1] = image.rgba[i];
				argb[i + 2] = image.rgba[i + 1];
				argb[i + 3] = image.rgba[i + 2];
			}
		}
		mPixmapSource = mIcon->images.get();
	}
	return writer.container( DBUS_TYPE_ARRAY, "(iiay)", [&]( Writer& array ) {
		for ( size_t i = 0; i < mPixmaps.size(); ++i ) {
			const auto& image = ( *mIcon->images )[i];
			if ( !array.container( DBUS_TYPE_STRUCT, nullptr, [&]( Writer& pixmap ) {
					 return pixmap.write( Int32( image.width ) ) &&
							pixmap.write( Int32( image.height ) ) &&
							pixmap.bytes( mPixmaps[i].data(), mPixmaps[i].size() );
				 } ) )
				return false;
		}
		return true;
	} );
}

bool SniClient::writeProperty( Writer& writer, std::string_view name ) {
	auto text = [&]( const char* value ) {
		return writer.variant( "s", [&]( Writer& v ) { return v.string( value ); } );
	};
	const auto& icon = *mIcon;
	if ( name == "Category" )
		return text( "ApplicationStatus" );
	if ( name == "Id" )
		return text( icon.id.c_str() );
	if ( name == "Title" )
		return text( icon.title.empty() ? icon.id.c_str() : icon.title.c_str() );
	if ( name == "Status" )
		return text( "Active" );
	if ( name == "WindowId" )
		return writer.variant( "i", []( Writer& v ) { return v.write( Int32{ 0 } ); } );
	if ( name == "IconName" )
		return text( icon.iconName.c_str() );
	if ( name == "IconPixmap" )
		return writer.variant( "a(iiay)", [&]( Writer& v ) { return writePixmaps( v ); } );
	if ( name == "OverlayIconPixmap" || name == "AttentionIconPixmap" )
		return writer.variant( "a(iiay)", writeEmptyPixmaps );
	if ( name == "IconThemePath" || name == "OverlayIconName" || name == "AttentionIconName" ||
		 name == "AttentionMovieName" )
		return text( "" );
	if ( name == "ToolTip" ) {
		return writer.variant( "(sa(iiay)ss)", [&]( Writer& v ) {
			return v.container( DBUS_TYPE_STRUCT, nullptr, [&]( Writer& tip ) {
				return tip.string( "" ) && writeEmptyPixmaps( tip ) &&
					   tip.string( icon.toolTip.c_str() ) && tip.string( "" );
			} );
		} );
	}
	if ( name == "ItemIsMenu" ) {
		return writer.variant( "b", [&]( Writer& v ) {
			return v.write( icon.interaction == TrayInteraction::Menu );
		} );
	}
	if ( name == "Menu" ) {
		return writer.variant( "o", [&]( Writer& v ) {
			return v.string( icon.menu ? MenuPath : NoMenuPath, DBUS_TYPE_OBJECT_PATH );
		} );
	}
	return false;
}

} // namespace EE::System::SystemTray::Private

#endif
