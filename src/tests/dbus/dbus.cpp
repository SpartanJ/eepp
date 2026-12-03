// eepp-dbus transport checks. Run on a private bus:
//   dbus-run-session -- bin/eepp-dbus-tests
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <eepp/system/dbus/dbus.hpp>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace EE;
using namespace EE::System::Dbus;

namespace {

constexpr char Path[] = "/org/eepp/Test";
constexpr char Interface[] = "org.eepp.Test";
constexpr char Shapes[] = "a(iiay)(sa(iiay)ss)a{sv}(ia{sv}av)";
constexpr std::array<Uint8, 8> Pixels{ 255, 1, 2, 3, 0, 4, 5, 6 };

void expect( bool condition, const char* failure ) {
	if ( !condition )
		throw std::runtime_error( failure );
}

bool writePixmaps( DbusWriter& writer ) {
	return writer.container( DBUS_TYPE_ARRAY, "(iiay)", [&]( DbusWriter& array ) {
		return array.container( DBUS_TYPE_STRUCT, nullptr, [&]( DbusWriter& pixmap ) {
			return pixmap.write( Int32{ 2 } ) && pixmap.write( Int32{ 1 } ) &&
				   pixmap.bytes( Pixels.data(), Pixels.size() );
		} );
	} );
}

bool writeProperty( DbusWriter& dict, const char* key, auto value ) {
	return dict.container( DBUS_TYPE_DICT_ENTRY, nullptr, [&]( DbusWriter& entry ) {
		if ( !entry.string( key ) )
			return false;
		if constexpr ( std::is_same_v<decltype( value ), const char*> ) {
			return entry.container( DBUS_TYPE_VARIANT, "s", [&]( DbusWriter& variant ) {
				return variant.string( value );
			} );
		} else {
			return entry.container( DBUS_TYPE_VARIANT, "b",
									[&]( DbusWriter& variant ) { return variant.write( value ); } );
		}
	} );
}

bool writeLayout( DbusWriter& writer, Int32 id, int depth ) {
	return writer.container( DBUS_TYPE_STRUCT, nullptr, [&]( DbusWriter& item ) {
		return item.write( id ) &&
			   item.container( DBUS_TYPE_ARRAY, "{sv}",
							   [&]( DbusWriter& dict ) {
								   return writeProperty( dict, "label", "Ñandú ✓" ) &&
										  writeProperty( dict, "enabled", false );
							   } ) &&
			   item.container( DBUS_TYPE_ARRAY, "v", [&]( DbusWriter& children ) {
				   return depth == 0 ||
						  children.container( DBUS_TYPE_VARIANT, "(ia{sv}av)",
											  [&]( DbusWriter& child ) {
												  return writeLayout( child, id + 1, depth - 1 );
											  } );
			   } );
	} );
}

/** The SNI and D-Bus Menu wire shapes the tray module relies on. */
bool writeShapes( DbusWriter& writer ) {
	return writePixmaps( writer ) &&
		   writer.container( DBUS_TYPE_STRUCT, nullptr,
							 [&]( DbusWriter& tooltip ) {
								 return tooltip.string( "icon-name" ) && writePixmaps( tooltip ) &&
										tooltip.string( "Title" ) && tooltip.string( "Body" );
							 } ) &&
		   writer.container( DBUS_TYPE_ARRAY, "{sv}",
							 [&]( DbusWriter& dict ) {
								 return writeProperty( dict, "Status", "Active" ) &&
										writeProperty( dict, "ItemIsMenu", true );
							 } ) &&
		   writeLayout( writer, 7, 2 );
}

void checkPixmaps( DbusReader pixmaps ) {
	expect( pixmaps.elementType() == DBUS_TYPE_STRUCT, "Pixmap array type" );
	auto entry = pixmaps.child( DBUS_TYPE_ARRAY ).child( DBUS_TYPE_STRUCT );
	Int32 width = 0, height = 0;
	const Uint8* data = nullptr;
	int size = 0;
	expect( entry.read( width ) && entry.next() && entry.read( height ) && entry.next() &&
				entry.bytes( data, size ),
			"Pixmap fields" );
	expect( width == 2 && height == 1 && size == static_cast<int>( Pixels.size() ) &&
				std::memcmp( data, Pixels.data(), size ) == 0,
			"Pixmap bytes did not round-trip" );
}

void checkLayout( DbusReader item, Int32 id, int depth ) {
	Int32 value = 0;
	expect( item.read( value ) && value == id, "Layout item ID" );
	expect( item.next() && item.elementType() == DBUS_TYPE_DICT_ENTRY, "Layout properties" );
	int properties = 0;
	for ( auto dict = item.child( DBUS_TYPE_ARRAY ); dict.type() == DBUS_TYPE_DICT_ENTRY;
		  dict.next() ) {
		auto entry = dict.child( DBUS_TYPE_DICT_ENTRY );
		const std::string key = entry.string();
		expect( entry.next(), "Layout property value" );
		auto variant = entry.child( DBUS_TYPE_VARIANT );
		if ( key == "label" ) {
			expect( variant.string() && std::string( variant.string() ) == "Ñandú ✓",
					"UTF-8 label did not round-trip" );
		} else {
			bool enabled = true;
			expect( key == "enabled" && variant.read( enabled ) && !enabled, "Boolean property" );
		}
		++properties;
	}
	expect( properties == 2, "Layout property count" );
	expect( item.next() && item.elementType() == DBUS_TYPE_VARIANT, "Layout children" );
	auto children = item.child( DBUS_TYPE_ARRAY );
	if ( depth == 0 ) {
		expect( children.type() == DBUS_TYPE_INVALID, "Leaf layout has children" );
		return;
	}
	checkLayout( children.child( DBUS_TYPE_VARIANT ).child( DBUS_TYPE_STRUCT ), id + 1, depth - 1 );
}

void checkShapes( const DbusMessage& message ) {
	expect( message.hasSignature( Shapes ), "Wire shape signature" );
	auto reader = message.read();
	checkPixmaps( reader );
	expect( reader.next(), "Tooltip" );
	auto tooltip = reader.child( DBUS_TYPE_STRUCT );
	expect( tooltip.string() && std::string( tooltip.string() ) == "icon-name" && tooltip.next(),
			"Tooltip icon name" );
	checkPixmaps( tooltip );
	expect( tooltip.next() && std::string( tooltip.string() ) == "Title" && tooltip.next() &&
				std::string( tooltip.string() ) == "Body",
			"Tooltip text" );
	// A mistyped read fails instead of reinterpreting the argument.
	Uint32 wrong = 0;
	expect( !tooltip.read( wrong ) && wrong == 0, "Mistyped read succeeded" );
	expect( reader.next() && reader.elementType() == DBUS_TYPE_DICT_ENTRY && reader.next(),
			"Property dictionary" );
	checkLayout( reader.child( DBUS_TYPE_STRUCT ), 7, 2 );
}

/** A service connection driven by its own thread, as a tray backend would run it. */
class Service {
  public:
	Service() {
		expect( mBus.open() && mBus.exportObject( Path, true ), "Could not export test object" );
		mName = mBus.uniqueName();
		mThread = std::thread( [this] { run(); } );
	}

	~Service() { stop(); }

	void stop() {
		if ( !mThread.joinable() )
			return;
		mStop = true;
		mBus.wake();
		mThread.join();
		mBus.close();
	}

	const std::string& name() const { return mName; }

	int handled() const { return mHandled; }

  private:
	void run() {
		while ( !mStop ) {
			if ( mBus.wait() == DbusConnection::Step::Failed )
				return;
			while ( auto message = mBus.next() )
				handle( std::move( message ) );
		}
	}

	void handle( DbusMessage call ) {
		// The bus also sends this connection signals, such as NameAcquired.
		if ( call.type() != DbusMessage::Type::MethodCall )
			return;
		++mHandled;
		if ( call.isMethodCall( Interface, "Hang" ) )
			return;
		if ( call.isMethodCall( Interface, "Shapes" ) ) {
			checkShapes( call );
			auto reply = mBus.reply( call );
			auto writer = reply.write();
			expect( writeShapes( writer ) && mBus.send( std::move( reply ) ), "Shapes reply" );
			return;
		}
		if ( call.isMethodCall( Interface, "Emit" ) ) {
			auto signal = mBus.signal( call.path().data(), Interface, "Changed" );
			auto writer = signal.write();
			expect( writer.write( Uint32{ 42 } ) && mBus.send( std::move( signal ) ) &&
						mBus.send( mBus.reply( call ) ),
					"Signal emission" );
			return;
		}
		mBus.send( mBus.error( call, DBUS_ERROR_UNKNOWN_METHOD, "No such method" ) );
	}

	DbusConnection mBus;
	std::string mName;
	std::thread mThread;
	std::atomic<bool> mStop{ false };
	std::atomic<int> mHandled{ 0 };
};

DbusMessage await( DbusConnection& bus, Uint32 serial, DbusMessage* signal = nullptr ) {
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 5 );
	for ( ;; ) {
		while ( auto message = bus.next() ) {
			if ( message.type() == DbusMessage::Type::Signal ) {
				if ( signal && message.isSignal( Interface, "Changed" ) )
					*signal = std::move( message );
				continue;
			}
			if ( message.replySerial() == serial )
				return message;
		}
		expect( std::chrono::steady_clock::now() < deadline, "Timed out waiting for a reply" );
		expect( bus.wait() != DbusConnection::Step::Failed, "D-Bus wait failed" );
	}
}

void testConcurrentCalls() {
	Service service;
	DbusConnection client;
	expect( client.open() && client.uniqueName() != service.name(),
			"Private bus names must differ" );

	auto method = [&]( const char* path, const char* member ) {
		return client.method( service.name().c_str(), path, Interface, member );
	};
	auto shapes = method( Path, "Shapes" );
	auto writer = shapes.write();
	expect( writeShapes( writer ), "Could not write the wire shapes" );
	const auto hang = client.call( method( "/org/eepp/Test/child", "Hang" ), 150 );
	const auto cancelled = client.call( method( Path, "Hang" ) );
	const auto shapesCall = client.call( std::move( shapes ) );
	const auto unknown = client.call( method( "/org/eepp/Other", "Shapes" ) );
	expect( hang && cancelled && shapesCall && unknown, "Could not start concurrent calls" );
	client.cancel( cancelled );

	checkShapes( await( client, shapesCall ) );
	expect( await( client, unknown ).error() == DBUS_ERROR_UNKNOWN_METHOD,
			"An unexported path must fail" );
	expect( await( client, hang ).error() == DBUS_ERROR_NO_REPLY, "Expected a method timeout" );

	auto match = client.busMethod( "AddMatch" );
	auto rule = "type='signal',sender='" + service.name() + "',interface='" + Interface + "'";
	auto ruleWriter = match.write();
	expect( ruleWriter.string( rule.c_str() ), "Match rule" );
	await( client, client.call( std::move( match ) ) );
	DbusMessage signal;
	expect(
		await( client, client.call( method( "/org/eepp/Test/item", "Emit" ) ), &signal ).type() ==
			DbusMessage::Type::MethodReturn,
		"Emit call failed" );
	if ( !signal ) {
		expect( client.wait() != DbusConnection::Step::Failed, "Signal wait failed" );
		signal = client.next();
	}
	Uint32 value = 0;
	expect( signal && signal.sender() == service.name() && signal.path() == "/org/eepp/Test/item" &&
				signal.read().read( value ) && value == 42,
			"Did not receive the emitted signal" );
	// Shapes, the cancelled and timed-out Hang calls, and Emit reached the service; the
	// unexported path did not.
	expect( service.handled() == 4, "Unexpected service call count" );

	// Closing one consumer leaves the other connection usable.
	const auto name = service.name();
	service.stop();
	auto owner = client.busMethod( "NameHasOwner" );
	auto ownerWriter = owner.write();
	expect( ownerWriter.string( name.c_str() ), "NameHasOwner argument" );
	auto reply = await( client, client.call( std::move( owner ) ) );
	bool hasOwner = true;
	expect( reply.hasSignature( "b" ) && reply.read().read( hasOwner ) && !hasOwner,
			"Service teardown did not release its name, or broke the client" );
	expect( !client.next(), "The cancelled call delivered a late reply" );
}

void testClosedConnection() {
	DbusConnection bus;
	expect( !bus.call( DbusMessage{} ) && !bus.send( DbusMessage{} ) && !bus.next(),
			"A closed connection accepted messages" );
	expect( bus.open(), "Could not open the session bus" );
	const auto call = bus.call( bus.busMethod( "GetId" ) );
	bus.close();
	expect( call && !bus.next() && !bus.connected(), "Close kept queued state" );
	expect( bus.open() && bus.connected(), "Could not reopen the connection" );
}

} // namespace

int main() {
	try {
		testConcurrentCalls();
		testClosedConnection();
		std::cout << "D-Bus transport checks passed\n";
	} catch ( const std::exception& error ) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
