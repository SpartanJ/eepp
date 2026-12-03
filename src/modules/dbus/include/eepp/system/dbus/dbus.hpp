#ifndef EE_SYSTEM_DBUS_DBUS_HPP
#define EE_SYSTEM_DBUS_DBUS_HPP

#include <dbus/dbus.h>
#include <eepp/config.hpp>
#include <memory>
#include <string_view>

namespace EE::System::Dbus {

class DbusTransportLibrary;

/** An iterator borrowed from its DbusMessage. The DbusMessage must remain alive. Every read
 * checks the current argument type first and fails without side effects on a mismatch, so
 * malformed input from a peer cannot be misread. */
class DbusReader {
  public:
	DbusReader child( int type ) const;

	bool next();

	int type() const;

	int elementType() const;

	const char* string( int type = DBUS_TYPE_STRING ) const;

	bool read( bool& value ) const;

	bool read( Uint8& value ) const;

	bool read( Int16& value ) const;

	bool read( Uint16& value ) const;

	bool read( Int32& value ) const;

	bool read( Uint32& value ) const;

	bool read( Int64& value ) const;

	bool read( Uint64& value ) const;

	bool read( double& value ) const;

	/** Borrows the contents of a byte array ("ay") at the current position. */
	bool bytes( const Uint8*& data, int& size ) const;

  private:
	friend class DbusMessage;
	explicit DbusReader( const DbusTransportLibrary& library ) : mLibrary( &library ) {}

	bool basic( int expected, void* value ) const;

	const DbusTransportLibrary* mLibrary;
	mutable DBusMessageIter mIter = DBUS_MESSAGE_ITER_INIT_CLOSED;
	bool mValid{ false };
};

/** An append iterator borrowed from its unsent DbusMessage. Integer overloads write the exact
 * D-Bus type of their argument: an `int` literal writes an INT32, so pass `Uint32{ 0 }` for "u".
 */
class DbusWriter {
  public:
	/** Appends a STRING, OBJECT_PATH or SIGNATURE after validating it. */
	bool string( const char* value, int type = DBUS_TYPE_STRING );

	bool write( bool value );

	bool write( Uint8 value );

	bool write( Int16 value );

	bool write( Uint16 value );

	bool write( Int32 value );

	bool write( Uint32 value );

	bool write( Int64 value );

	bool write( Uint64 value );

	bool write( double value );

	/** Appends a complete byte array ("ay") in one copy. */
	bool bytes( const Uint8* data, int size );

	template <typename F> bool container( int type, const char* signature, F append ) {
		DbusWriter child( *mLibrary );
		if ( !open( child, type, signature ) )
			return false;
		if ( append( child ) && close( child ) )
			return true;
		abandon( child );
		return false;
	}

	/** Appends a variant whose single complete type is signature. */
	template <typename F> bool variant( const char* signature, F append ) {
		return container( DBUS_TYPE_VARIANT, signature, append );
	}

	/** Appends a "{sv}" dictionary entry from inside an "a{sv}" array. */
	template <typename F> bool entry( const char* key, const char* signature, F append ) {
		return container( DBUS_TYPE_DICT_ENTRY, nullptr, [&]( DbusWriter& item ) {
			return item.string( key ) && item.variant( signature, append );
		} );
	}

  private:
	friend class DbusMessage;
	explicit DbusWriter( const DbusTransportLibrary& library ) : mLibrary( &library ) {}

	bool basic( int type, const void* value );

	bool open( DbusWriter& child, int type, const char* signature );

	bool close( DbusWriter& child );

	void abandon( DbusWriter& child );

	const DbusTransportLibrary* mLibrary;
	DBusMessageIter mIter = DBUS_MESSAGE_ITER_INIT_CLOSED;
};

class DbusMessage {
  public:
	enum class Type : Uint8 { Invalid, MethodCall, MethodReturn, Error, Signal };

	DbusMessage() = default;

	~DbusMessage();

	DbusMessage( DbusMessage&& other ) noexcept;

	DbusMessage& operator=( DbusMessage&& other ) noexcept;

	explicit operator bool() const { return mMessage != nullptr; }

	DbusReader read() const;

	DbusWriter write();

	Type type() const;

	/** Serial assigned when the message was sent; a reply carries it as replySerial(). */
	Uint32 serial() const;

	Uint32 replySerial() const;

	std::string_view sender() const;

	std::string_view destination() const;

	std::string_view path() const;

	std::string_view interface() const;

	std::string_view member() const;

	/** Error name of an error reply, or empty. */
	std::string_view error() const;

	/** Body signature, such as "sa{sv}". */
	std::string_view signature() const;

	bool hasSignature( const char* value ) const;

	bool isSignal( const char* interface, const char* member ) const;

	/** Matches a method call. A null interface matches calls that name no interface too. */
	bool isMethodCall( const char* interface, const char* member ) const;

	/** True when a method call's sender does not want a reply. */
	bool noReply() const;

  private:
	friend class DbusConnection;
	DbusMessage( const DbusTransportLibrary* library, DBusMessage* message );

	const DbusTransportLibrary* mLibrary{ nullptr };
	DBusMessage* mMessage{ nullptr };
};

/** A private session-bus connection serviced by one owner thread, as a client and a service.
 *
 * Each instance owns an independent connection, so consumers never share bus names, exported
 * objects, subscriptions or pending calls. libdbus is loaded on first use and stays loaded.
 * Only wake() may be called from another thread. A typical owner loop:
 *
 *     while ( running ) {
 *         if ( bus.wait() == DbusConnection::Step::Failed ) { reconnect or stop }
 *         while ( auto message = bus.next() ) { handle the message }
 *     }
 */
class DbusConnection {
  public:
	enum class Step { Idle, Ready, Failed };

	DbusConnection();

	~DbusConnection();

	DbusConnection( const DbusConnection& ) = delete;

	DbusConnection& operator=( const DbusConnection& ) = delete;

	/** Connects to the session bus. Returns false when libdbus or the bus is unavailable. */
	bool open();

	/** Disconnects, discarding pending calls, exported objects and queued messages. The bus
	 * releases owned names and match rules of a closed connection. */
	void close();

	bool connected() const;

	std::string_view uniqueName() const;

	DbusMessage method( const char* destination, const char* path, const char* interface,
						const char* member ) const;

	/** A method call to the bus driver (org.freedesktop.DBus), such as AddMatch or
	 * RequestName. */
	DbusMessage busMethod( const char* member ) const;

	DbusMessage signal( const char* path, const char* interface, const char* member ) const;

	/** A method return for an incoming method call. */
	DbusMessage reply( const DbusMessage& call ) const;

	/** An error reply for an incoming method call. */
	DbusMessage error( const DbusMessage& call, const char* name,
					   const char* message = nullptr ) const;

	/** Starts an asynchronous call with a finite reply timeout. Returns its serial, or 0 on
	 * failure. The reply, or an error for a timeout or disconnect, arrives through next() with
	 * a matching replySerial(). Any number of calls may be pending. */
	Uint32 call( DbusMessage message, int milliseconds = 5000 );

	/** Forgets a pending call; its reply is discarded if it arrives later. */
	void cancel( Uint32 serial );

	/** Queues a message that expects no reply, such as a signal or a method reply. */
	bool send( DbusMessage message );

	/** Routes method calls addressed to path (and its descendants when subtree is set) to
	 * next(). Calls to paths that are not exported get UnknownObject or UnknownMethod errors
	 * from libdbus. */
	bool exportObject( const char* path, bool subtree = false );

	void unexportObject( const char* path );

	/** Next received signal, method call to an exported object, or completed call reply, in
	 * arrival order. Returns an empty message when none is queued. */
	DbusMessage next();

	/** Waits for readiness and processes at most one received message. A caller may
	 * interrupt it via wake(). Drain next() after every step. */
	Step wait();

	void wake() noexcept;

  private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
};

} // namespace EE::System::Dbus

#endif
