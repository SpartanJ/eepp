#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <deque>
#include <eepp/core/small_vector.hpp>
#include <eepp/system/dbus/dbus.hpp>
#include <eepp/system/dbus/dbuslibrary.hpp>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <utility>

namespace EE::System::Dbus {

using namespace Native;

class DbusTransportLibrary {
  public:
	static const DbusTransportLibrary* load() {
		static const DbusTransportLibrary library;
		return library.mAvailable ? &library : nullptr;
	}

#define DBUS_SYMBOLS( X )                                                                          \
	X( DBusConnection*, bus_get_private, (int, DBusError*))                                        \
	X( void, connection_set_exit_on_disconnect, ( DBusConnection*, Uint32 ) )                      \
	X( Uint32, connection_set_watch_functions,                                                     \
	   ( DBusConnection*, DBusAddWatchFunction, DBusWatchFunction, DBusWatchFunction, void*,       \
		 DBusFreeFunction ) )                                                                      \
	X( Uint32, connection_set_timeout_functions,                                                   \
	   ( DBusConnection*, DBusAddTimeoutFunction, DBusTimeoutFunction, DBusTimeoutFunction, void*, \
		 DBusFreeFunction ) )                                                                      \
	X( void, connection_set_max_message_size, (DBusConnection*, long))                             \
	X( void, connection_set_max_received_size, (DBusConnection*, long))                            \
	X( Uint32, connection_add_filter,                                                              \
	   ( DBusConnection*, DBusMessageFunction, void*, DBusFreeFunction ) )                         \
	X( void, connection_close, (DBusConnection*))                                                  \
	X( void, connection_unref, (DBusConnection*))                                                  \
	X( Uint32, connection_get_is_connected, (DBusConnection*))                                     \
	X( Uint32, connection_send, (DBusConnection*, DBusMessage*, Uint32*))                          \
	X( Uint32, connection_send_with_reply,                                                         \
	   (DBusConnection*, DBusMessage*, DBusPendingCall**, int))                                    \
	X( DBusDispatchStatus, connection_get_dispatch_status, (DBusConnection*))                      \
	X( DBusDispatchStatus, connection_dispatch, (DBusConnection*))                                 \
	X( Uint32, connection_register_object_path,                                                    \
	   (DBusConnection*, const char*, const DBusObjectPathVTable*, void*))                         \
	X( Uint32, connection_register_fallback,                                                       \
	   (DBusConnection*, const char*, const DBusObjectPathVTable*, void*))                         \
	X( Uint32, connection_unregister_object_path, (DBusConnection*, const char*))                  \
	X( const char*, bus_get_unique_name, (DBusConnection*))                                        \
	X( Uint32, watch_get_enabled, (DBusWatch*))                                                    \
	X( int, watch_get_unix_fd, (DBusWatch*))                                                       \
	X( unsigned int, watch_get_flags, (DBusWatch*))                                                \
	X( Uint32, watch_handle, (DBusWatch*, unsigned int))                                           \
	X( Uint32, timeout_get_enabled, (DBusTimeout*))                                                \
	X( int, timeout_get_interval, (DBusTimeout*))                                                  \
	X( Uint32, timeout_handle, (DBusTimeout*))                                                     \
	X( Uint32, pending_call_set_notify,                                                            \
	   ( DBusPendingCall*, DBusPendingCallFunction, void*, DBusFreeFunction ) )                    \
	X( Uint32, pending_call_get_completed, (DBusPendingCall*))                                     \
	X( DBusMessage*, pending_call_steal_reply, (DBusPendingCall*))                                 \
	X( void, pending_call_cancel, (DBusPendingCall*))                                              \
	X( void, pending_call_unref, (DBusPendingCall*))                                               \
	X( DBusMessage*, message_new_method_call,                                                      \
	   (const char*, const char*, const char*, const char*))                                       \
	X( DBusMessage*, message_new_method_return, (DBusMessage*))                                    \
	X( DBusMessage*, message_new_error, (DBusMessage*, const char*, const char*))                  \
	X( DBusMessage*, message_new_signal, (const char*, const char*, const char*))                  \
	X( DBusMessage*, message_ref, (DBusMessage*))                                                  \
	X( void, message_unref, (DBusMessage*))                                                        \
	X( int, message_get_type, (DBusMessage*))                                                      \
	X( Uint32, message_get_serial, (DBusMessage*))                                                 \
	X( Uint32, message_get_reply_serial, (DBusMessage*))                                           \
	X( const char*, message_get_sender, (DBusMessage*))                                            \
	X( const char*, message_get_destination, (DBusMessage*))                                       \
	X( const char*, message_get_path, (DBusMessage*))                                              \
	X( const char*, message_get_interface, (DBusMessage*))                                         \
	X( const char*, message_get_member, (DBusMessage*))                                            \
	X( const char*, message_get_error_name, (DBusMessage*))                                        \
	X( const char*, message_get_signature, (DBusMessage*))                                         \
	X( Uint32, message_get_no_reply, (DBusMessage*))                                               \
	X( Uint32, message_has_signature, (DBusMessage*, const char*))                                 \
	X( Uint32, message_is_signal, (DBusMessage*, const char*, const char*))                        \
	X( Uint32, message_is_method_call, (DBusMessage*, const char*, const char*))                   \
	X( Uint32, message_iter_init, (DBusMessage*, DBusMessageIter*))                                \
	X( void, message_iter_init_append, (DBusMessage*, DBusMessageIter*))                           \
	X( int, message_iter_get_arg_type, (DBusMessageIter*))                                         \
	X( int, message_iter_get_element_type, (DBusMessageIter*))                                     \
	X( void, message_iter_recurse, (DBusMessageIter*, DBusMessageIter*))                           \
	X( Uint32, message_iter_next, (DBusMessageIter*))                                              \
	X( void, message_iter_get_basic, (DBusMessageIter*, void*))                                    \
	X( void, message_iter_get_fixed_array, (DBusMessageIter*, void*, int*))                        \
	X( Uint32, message_iter_append_basic, (DBusMessageIter*, int, const void*))                    \
	X( Uint32, message_iter_append_fixed_array, (DBusMessageIter*, int, const void*, int))         \
	X( Uint32, message_iter_open_container,                                                        \
	   (DBusMessageIter*, int, const char*, DBusMessageIter*))                                     \
	X( Uint32, message_iter_close_container, (DBusMessageIter*, DBusMessageIter*))                 \
	X( void, message_iter_abandon_container_if_open, (DBusMessageIter*, DBusMessageIter*))         \
	X( Uint32, validate_path, (const char*, DBusError*))                                           \
	X( Uint32, validate_utf8, (const char*, DBusError*))
#define DECLARE( Return, name, Arguments ) Return( *name ) Arguments{ nullptr };
	DBUS_SYMBOLS( DECLARE )
#undef DECLARE

  private:
	DbusTransportLibrary() : mAvailable( open() ) {}

	bool open() {
		void* handle = DbusLibrary::loadHandle();
		if ( !handle )
			return false;
#define LOAD( Return, name, Arguments )                            \
	if ( !DbusLibrary::loadSymbol( handle, name, "dbus_" #name ) ) \
		return false;
		DBUS_SYMBOLS( LOAD )
#undef LOAD
		return true;
	}

	bool mAvailable;
};

#undef DBUS_SYMBOLS

namespace {

std::string_view view( const char* value ) {
	return value ? value : "";
}

} // namespace

DbusReader DbusReader::child( int expected ) const {
	DbusReader child( *mLibrary );
	if ( type() == expected ) {
		mLibrary->message_iter_recurse( &mIter, &child.mIter );
		child.mValid = true;
	}
	return child;
}

bool DbusReader::next() {
	return mValid && mLibrary->message_iter_next( &mIter );
}

int DbusReader::type() const {
	return mValid ? mLibrary->message_iter_get_arg_type( &mIter ) : DBUS_TYPE_INVALID;
}

int DbusReader::elementType() const {
	return type() == DBUS_TYPE_ARRAY ? mLibrary->message_iter_get_element_type( &mIter )
									 : DBUS_TYPE_INVALID;
}

const char* DbusReader::string( int expected ) const {
	const char* value = nullptr;
	if ( type() == expected )
		mLibrary->message_iter_get_basic( &mIter, &value );
	return value;
}

bool DbusReader::basic( int expected, void* value ) const {
	if ( type() != expected )
		return false;
	mLibrary->message_iter_get_basic( &mIter, value );
	return true;
}

bool DbusReader::read( bool& value ) const {
	Uint32 native = false;
	if ( !basic( DBUS_TYPE_BOOLEAN, &native ) )
		return false;
	value = native != 0;
	return true;
}

bool DbusReader::read( Uint8& value ) const {
	return basic( DBUS_TYPE_BYTE, &value );
}

bool DbusReader::read( Int16& value ) const {
	return basic( DBUS_TYPE_INT16, &value );
}

bool DbusReader::read( Uint16& value ) const {
	return basic( DBUS_TYPE_UINT16, &value );
}

bool DbusReader::read( Int32& value ) const {
	return basic( DBUS_TYPE_INT32, &value );
}

bool DbusReader::read( Uint32& value ) const {
	return basic( DBUS_TYPE_UINT32, &value );
}

bool DbusReader::read( Int64& value ) const {
	return basic( DBUS_TYPE_INT64, &value );
}

bool DbusReader::read( Uint64& value ) const {
	return basic( DBUS_TYPE_UINT64, &value );
}

bool DbusReader::read( double& value ) const {
	return basic( DBUS_TYPE_DOUBLE, &value );
}

bool DbusReader::bytes( const Uint8*& data, int& size ) const {
	if ( elementType() != DBUS_TYPE_BYTE )
		return false;
	auto items = child( DBUS_TYPE_ARRAY );
	data = nullptr;
	size = 0;
	// An empty array's iterator points at no element; libdbus reads a fixed array only from a
	// positioned one.
	if ( items.type() == DBUS_TYPE_BYTE )
		mLibrary->message_iter_get_fixed_array( &items.mIter, &data, &size );
	return true;
}

bool DbusWriter::string( const char* value, int type ) {
	if ( type != DBUS_TYPE_STRING && type != DBUS_TYPE_OBJECT_PATH && type != DBUS_TYPE_SIGNATURE )
		return false;
	if ( !value || ( type == DBUS_TYPE_OBJECT_PATH ? !mLibrary->validate_path( value, nullptr )
												   : !mLibrary->validate_utf8( value, nullptr ) ) )
		return false;
	return basic( type, &value );
}

bool DbusWriter::basic( int type, const void* value ) {
	return mLibrary->message_iter_append_basic( &mIter, type, value );
}

bool DbusWriter::write( bool value ) {
	const Uint32 native = value;
	return basic( DBUS_TYPE_BOOLEAN, &native );
}

bool DbusWriter::write( Uint8 value ) {
	return basic( DBUS_TYPE_BYTE, &value );
}

bool DbusWriter::write( Int16 value ) {
	return basic( DBUS_TYPE_INT16, &value );
}

bool DbusWriter::write( Uint16 value ) {
	return basic( DBUS_TYPE_UINT16, &value );
}

bool DbusWriter::write( Int32 value ) {
	return basic( DBUS_TYPE_INT32, &value );
}

bool DbusWriter::write( Uint32 value ) {
	return basic( DBUS_TYPE_UINT32, &value );
}

bool DbusWriter::write( Int64 value ) {
	return basic( DBUS_TYPE_INT64, &value );
}

bool DbusWriter::write( Uint64 value ) {
	return basic( DBUS_TYPE_UINT64, &value );
}

bool DbusWriter::write( double value ) {
	return basic( DBUS_TYPE_DOUBLE, &value );
}

bool DbusWriter::bytes( const Uint8* data, int size ) {
	if ( size < 0 || ( size > 0 && !data ) )
		return false;
	return container( DBUS_TYPE_ARRAY, DBUS_TYPE_BYTE_AS_STRING, [&]( DbusWriter& array ) {
		return array.mLibrary->message_iter_append_fixed_array( &array.mIter, DBUS_TYPE_BYTE, &data,
																size );
	} );
}

bool DbusWriter::open( DbusWriter& child, int type, const char* signature ) {
	return mLibrary->message_iter_open_container( &mIter, type, signature, &child.mIter );
}

bool DbusWriter::close( DbusWriter& child ) {
	return mLibrary->message_iter_close_container( &mIter, &child.mIter );
}

void DbusWriter::abandon( DbusWriter& child ) {
	mLibrary->message_iter_abandon_container_if_open( &mIter, &child.mIter );
}

DbusMessage::DbusMessage( const DbusTransportLibrary* library, DBusMessage* message ) :
	mLibrary( library ), mMessage( message ) {}

DbusMessage::~DbusMessage() {
	if ( mMessage )
		mLibrary->message_unref( mMessage );
}

DbusMessage::DbusMessage( DbusMessage&& other ) noexcept :
	mLibrary( other.mLibrary ), mMessage( std::exchange( other.mMessage, nullptr ) ) {}

DbusMessage& DbusMessage::operator=( DbusMessage&& other ) noexcept {
	DbusMessage old( std::move( other ) );
	std::swap( mLibrary, old.mLibrary );
	std::swap( mMessage, old.mMessage );
	return *this;
}

DbusReader DbusMessage::read() const {
	DbusReader reader( *mLibrary );
	reader.mValid = mLibrary->message_iter_init( mMessage, &reader.mIter );
	return reader;
}

DbusWriter DbusMessage::write() {
	DbusWriter writer( *mLibrary );
	mLibrary->message_iter_init_append( mMessage, &writer.mIter );
	return writer;
}

DbusMessage::Type DbusMessage::type() const {
	if ( !mMessage )
		return Type::Invalid;
	switch ( mLibrary->message_get_type( mMessage ) ) {
		case DBUS_MESSAGE_TYPE_METHOD_CALL:
			return Type::MethodCall;
		case DBUS_MESSAGE_TYPE_METHOD_RETURN:
			return Type::MethodReturn;
		case DBUS_MESSAGE_TYPE_ERROR:
			return Type::Error;
		case DBUS_MESSAGE_TYPE_SIGNAL:
			return Type::Signal;
		default:
			return Type::Invalid;
	}
}

Uint32 DbusMessage::serial() const {
	return mLibrary->message_get_serial( mMessage );
}

Uint32 DbusMessage::replySerial() const {
	return mLibrary->message_get_reply_serial( mMessage );
}

std::string_view DbusMessage::sender() const {
	return view( mLibrary->message_get_sender( mMessage ) );
}

std::string_view DbusMessage::destination() const {
	return view( mLibrary->message_get_destination( mMessage ) );
}

std::string_view DbusMessage::path() const {
	return view( mLibrary->message_get_path( mMessage ) );
}

std::string_view DbusMessage::interface() const {
	return view( mLibrary->message_get_interface( mMessage ) );
}

std::string_view DbusMessage::member() const {
	return view( mLibrary->message_get_member( mMessage ) );
}

std::string_view DbusMessage::error() const {
	return view( mLibrary->message_get_error_name( mMessage ) );
}

std::string_view DbusMessage::signature() const {
	return view( mLibrary->message_get_signature( mMessage ) );
}

bool DbusMessage::hasSignature( const char* value ) const {
	return mLibrary->message_has_signature( mMessage, value );
}

bool DbusMessage::isSignal( const char* interface, const char* member ) const {
	return mLibrary->message_is_signal( mMessage, interface, member );
}

bool DbusMessage::isMethodCall( const char* interface, const char* member ) const {
	if ( interface )
		return mLibrary->message_is_method_call( mMessage, interface, member );
	return type() == Type::MethodCall && this->member() == member;
}

bool DbusMessage::noReply() const {
	return mLibrary->message_get_no_reply( mMessage );
}

struct DbusConnection::Impl {
	using Clock = std::chrono::steady_clock;

	struct Watch {
		DBusWatch* value{ nullptr };
		Uint64 generation{ 0 };
	};

	struct Timeout {
		DBusTimeout* value{ nullptr };
		Clock::time_point due{};
	};

	struct Pending {
		DBusPendingCall* call{ nullptr };
		Uint32 serial{ 0 };
	};

	static Uint32 addWatch( DBusWatch* watch, void* data ) {
		auto& self = *static_cast<Impl*>( data );
		for ( auto& entry : self.watches ) {
			if ( !entry.value ) {
				entry = { watch, ++self.generation };
				return true;
			}
		}
		return false;
	}

	static void removeWatch( DBusWatch* watch, void* data ) {
		for ( auto& entry : static_cast<Impl*>( data )->watches ) {
			if ( entry.value == watch )
				entry = {};
		}
	}

	static void toggleWatch( DBusWatch* watch, void* data ) {
		auto& self = *static_cast<Impl*>( data );
		for ( auto& entry : self.watches ) {
			if ( entry.value == watch ) {
				entry.generation = ++self.generation;
				return;
			}
		}
	}

	// Every pending call owns a libdbus timeout, so the table grows with concurrent calls.
	// Removal only clears a slot: libdbus adds and removes timeouts from inside timeout_handle()
	// while handleTimeouts() iterates the table.
	static Uint32 addTimeout( DBusTimeout* timeout, void* data ) {
		auto& self = *static_cast<Impl*>( data );
		auto free = std::find_if( self.timeouts.begin(), self.timeouts.end(),
								  []( const Timeout& entry ) { return !entry.value; } );
		if ( free != self.timeouts.end() )
			free->value = timeout;
		else
			self.timeouts.push_back( { timeout, {} } );
		toggleTimeout( timeout, data );
		return true;
	}

	static void removeTimeout( DBusTimeout* timeout, void* data ) {
		for ( auto& entry : static_cast<Impl*>( data )->timeouts ) {
			if ( entry.value == timeout )
				entry = {};
		}
	}

	static void toggleTimeout( DBusTimeout* timeout, void* data ) {
		auto& self = *static_cast<Impl*>( data );
		for ( auto& entry : self.timeouts ) {
			if ( entry.value == timeout ) {
				entry.due = self.library->timeout_get_enabled( timeout )
								? Clock::now() + std::chrono::milliseconds(
													 self.library->timeout_get_interval( timeout ) )
								: Clock::time_point::max();
				return;
			}
		}
	}

	static DBusHandlerResult filter( DBusConnection*, DBusMessage* message, void* data ) {
		auto& self = *static_cast<Impl*>( data );
		if ( self.library->message_get_type( message ) != DBUS_MESSAGE_TYPE_SIGNAL )
			return DBusHandlerResultNotYetHandled;
		self.queue( message );
		return DBusHandlerResultHandled;
	}

	static DBusHandlerResult route( DBusConnection*, DBusMessage* message, void* data ) {
		auto& self = *static_cast<Impl*>( data );
		if ( self.library->message_get_type( message ) != DBUS_MESSAGE_TYPE_METHOD_CALL )
			return DBusHandlerResultNotYetHandled;
		self.queue( message );
		return DBusHandlerResultHandled;
	}

	static void completed( DBusPendingCall* call, void* data ) {
		static_cast<Impl*>( data )->complete( call );
	}

	void queue( DBusMessage* message ) {
		incoming.emplace_back( DbusMessage( library, library->message_ref( message ) ) );
	}

	void complete( DBusPendingCall* call ) {
		auto it = std::find_if( pending.begin(), pending.end(),
								[call]( const Pending& entry ) { return entry.call == call; } );
		if ( it == pending.end() )
			return;
		pending.erase( it );
		if ( auto* reply = library->pending_call_steal_reply( call ) )
			incoming.emplace_back( DbusMessage( library, reply ) );
		library->pending_call_unref( call );
	}

	bool openPipe();

	void drainPipe();

	bool handleTimeouts();

	const DbusTransportLibrary* library{ nullptr };
	DBusConnection* connection{ nullptr };
	std::deque<DbusMessage> incoming;
	SmallVector<Pending, 8> pending;
	SmallVector<Timeout, 8> timeouts;
	std::array<Watch, 8> watches{};
	Uint64 generation{ 0 };
	std::atomic<int> writeFd{ -1 };
	std::atomic<bool> woken{ false };
	int readFd{ -1 };
};

bool DbusConnection::Impl::openPipe() {
	if ( readFd >= 0 )
		return true;
	int fds[2];
#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( pipe2( fds, O_NONBLOCK | O_CLOEXEC ) < 0 )
		return false;
#else
	if ( pipe( fds ) < 0 )
		return false;
	for ( int fd : fds ) {
		if ( fcntl( fd, F_SETFD, FD_CLOEXEC ) < 0 || fcntl( fd, F_SETFL, O_NONBLOCK ) < 0 ) {
			::close( fds[0] );
			::close( fds[1] );
			return false;
		}
	}
#endif
	readFd = fds[0];
	writeFd.store( fds[1] );
	return true;
}

void DbusConnection::Impl::drainPipe() {
	if ( readFd < 0 )
		return;
	char bytes[128];
	ssize_t count;
	do {
		count = read( readFd, bytes, sizeof( bytes ) );
	} while ( count > 0 || ( count < 0 && errno == EINTR ) );
}

bool DbusConnection::Impl::handleTimeouts() {
	const auto now = Clock::now();
	// Index the table: a handler can add a timeout and grow it.
	for ( size_t i = 0; i < timeouts.size(); ++i ) {
		auto* value = timeouts[i].value;
		if ( value && timeouts[i].due <= now ) {
			toggleTimeout( value, this );
			if ( !library->timeout_handle( value ) )
				return false;
		}
	}
	return true;
}

DbusConnection::DbusConnection() : mImpl( std::make_unique<Impl>() ) {}

DbusConnection::~DbusConnection() {
	close();
	if ( mImpl->readFd >= 0 ) {
		::close( mImpl->readFd );
		::close( mImpl->writeFd.load() );
	}
}

bool DbusConnection::open() {
	auto& self = *mImpl;
	if ( self.connection )
		return connected();
	if ( !self.openPipe() )
		return false;
	self.library = DbusTransportLibrary::load();
	if ( !self.library )
		return false;
	auto& dbus = *self.library;
	self.connection = dbus.bus_get_private( DBusBusSession, nullptr );
	if ( !self.connection )
		return false;
	dbus.connection_set_exit_on_disconnect( self.connection, false );
	dbus.connection_set_max_message_size( self.connection, 1024 * 1024 );
	dbus.connection_set_max_received_size( self.connection, 4 * 1024 * 1024 );
	if ( dbus.connection_set_watch_functions( self.connection, Impl::addWatch, Impl::removeWatch,
											  Impl::toggleWatch, &self, nullptr ) &&
		 dbus.connection_set_timeout_functions( self.connection, Impl::addTimeout,
												Impl::removeTimeout, Impl::toggleTimeout, &self,
												nullptr ) &&
		 dbus.connection_add_filter( self.connection, Impl::filter, &self, nullptr ) )
		return true;
	close();
	return false;
}

void DbusConnection::close() {
	auto& self = *mImpl;
	for ( const auto& entry : self.pending ) {
		self.library->pending_call_cancel( entry.call );
		self.library->pending_call_unref( entry.call );
	}
	self.pending.clear();
	self.incoming.clear();
	if ( auto* connection = std::exchange( self.connection, nullptr ) ) {
		auto& dbus = *self.library;
		dbus.connection_close( connection );
		dbus.connection_unref( connection );
		self.watches = {};
		self.timeouts.clear();
	}
}

bool DbusConnection::connected() const {
	return mImpl->connection && mImpl->library->connection_get_is_connected( mImpl->connection );
}

std::string_view DbusConnection::uniqueName() const {
	if ( !mImpl->connection )
		return {};
	return view( mImpl->library->bus_get_unique_name( mImpl->connection ) );
}

DbusMessage DbusConnection::method( const char* destination, const char* path,
									const char* interface, const char* member ) const {
	const auto* dbus = mImpl->library;
	if ( !dbus || !path || !member || !dbus->validate_path( path, nullptr ) )
		return {};
	return DbusMessage( dbus,
						dbus->message_new_method_call( destination, path, interface, member ) );
}

DbusMessage DbusConnection::busMethod( const char* member ) const {
	return method( DBUS_SERVICE_DBUS, DBUS_PATH_DBUS, DBUS_INTERFACE_DBUS, member );
}

DbusMessage DbusConnection::signal( const char* path, const char* interface,
									const char* member ) const {
	const auto* dbus = mImpl->library;
	if ( !dbus || !path || !interface || !member || !dbus->validate_path( path, nullptr ) )
		return {};
	return DbusMessage( dbus, dbus->message_new_signal( path, interface, member ) );
}

DbusMessage DbusConnection::reply( const DbusMessage& call ) const {
	if ( !call || call.type() != DbusMessage::Type::MethodCall )
		return {};
	return DbusMessage( call.mLibrary, call.mLibrary->message_new_method_return( call.mMessage ) );
}

DbusMessage DbusConnection::error( const DbusMessage& call, const char* name,
								   const char* message ) const {
	if ( !call || !name || call.type() != DbusMessage::Type::MethodCall )
		return {};
	return DbusMessage( call.mLibrary,
						call.mLibrary->message_new_error( call.mMessage, name, message ) );
}

Uint32 DbusConnection::call( DbusMessage message, int milliseconds ) {
	auto& self = *mImpl;
	if ( !message || !connected() )
		return 0;
	auto& dbus = *self.library;
	DBusPendingCall* call = nullptr;
	if ( !dbus.connection_send_with_reply( self.connection, message.mMessage, &call,
										   milliseconds ) ||
		 !call )
		return 0;
	const Uint32 serial = dbus.message_get_serial( message.mMessage );
	self.pending.push_back( { call, serial } );
	if ( !dbus.pending_call_set_notify( call, Impl::completed, &self, nullptr ) ) {
		cancel( serial );
		return 0;
	}
	// A call to a closing connection can complete before its notification is installed.
	if ( dbus.pending_call_get_completed( call ) )
		self.complete( call );
	return serial;
}

void DbusConnection::cancel( Uint32 serial ) {
	auto& self = *mImpl;
	auto it =
		std::find_if( self.pending.begin(), self.pending.end(),
					  [serial]( const Impl::Pending& entry ) { return entry.serial == serial; } );
	if ( it == self.pending.end() )
		return;
	auto* call = it->call;
	self.pending.erase( it );
	self.library->pending_call_cancel( call );
	self.library->pending_call_unref( call );
}

bool DbusConnection::send( DbusMessage message ) {
	return message && connected() &&
		   mImpl->library->connection_send( mImpl->connection, message.mMessage, nullptr );
}

bool DbusConnection::exportObject( const char* path, bool subtree ) {
	static const DBusObjectPathVTable vtable{ nullptr, Impl::route, nullptr,
											  nullptr, nullptr,		nullptr };
	auto& self = *mImpl;
	if ( !self.connection || !path || !self.library->validate_path( path, nullptr ) )
		return false;
	return subtree
			   ? self.library->connection_register_fallback( self.connection, path, &vtable, &self )
			   : self.library->connection_register_object_path( self.connection, path, &vtable,
																&self );
}

void DbusConnection::unexportObject( const char* path ) {
	auto& self = *mImpl;
	if ( self.connection && path && self.library->validate_path( path, nullptr ) )
		self.library->connection_unregister_object_path( self.connection, path );
}

DbusMessage DbusConnection::next() {
	auto& incoming = mImpl->incoming;
	if ( incoming.empty() )
		return {};
	auto message = std::move( incoming.front() );
	incoming.pop_front();
	return message;
}

void DbusConnection::wake() noexcept {
	mImpl->woken.store( true );
	mImpl->woken.notify_one();
	const int fd = mImpl->writeFd.load();
	if ( fd >= 0 ) {
		const char byte = 1;
		while ( ::write( fd, &byte, 1 ) < 0 && errno == EINTR ) {
		}
	}
}

DbusConnection::Step DbusConnection::wait() {
	auto& self = *mImpl;
	// Messages queued outside a wait, such as a call that completed while it was sent, must
	// not wait for unrelated traffic.
	if ( !self.incoming.empty() )
		return Step::Ready;
	if ( self.woken.exchange( false ) ) {
		self.drainPipe();
		return Step::Idle;
	}
	if ( !self.connection ) {
		self.woken.wait( false );
		return Step::Idle;
	}
	auto& dbus = *self.library;
	if ( !self.handleTimeouts() )
		return Step::Failed;
	const auto dispatch = dbus.connection_get_dispatch_status( self.connection );
	if ( dispatch == DBusDispatchNeedMemory )
		return Step::Failed;
	if ( dispatch == DBusDispatchDataRemains ) {
		return dbus.connection_dispatch( self.connection ) == DBusDispatchNeedMemory ? Step::Failed
																					 : Step::Ready;
	}
	if ( !connected() )
		return Step::Failed;

	std::array<pollfd, 9> fds{};
	std::array<Uint64, 8> generations{};
	fds[0] = { self.readFd, POLLIN, 0 };
	for ( size_t i = 0; i < self.watches.size(); ++i ) {
		const auto& watch = self.watches[i];
		fds[i + 1].fd = -1;
		if ( watch.value && dbus.watch_get_enabled( watch.value ) ) {
			const auto flags = dbus.watch_get_flags( watch.value );
			fds[i + 1] = { dbus.watch_get_unix_fd( watch.value ),
						   static_cast<short>( ( flags & DBusWatchReadable ? POLLIN : 0 ) |
											   ( flags & DBusWatchWritable ? POLLOUT : 0 ) ),
						   0 };
			generations[i] = watch.generation;
		}
	}
	const auto now = Impl::Clock::now();
	auto due = Impl::Clock::time_point::max();
	for ( const auto& timeout : self.timeouts ) {
		if ( timeout.value )
			due = std::min( due, timeout.due );
	}
	const auto delay =
		due == Impl::Clock::time_point::max()
			? -1
			: static_cast<int>( std::max<int64_t>(
				  0, std::chrono::ceil<std::chrono::milliseconds>( due - now ).count() ) );
	if ( poll( fds.data(), fds.size(), delay ) < 0 )
		return errno == EINTR ? Step::Idle : Step::Failed;
	if ( fds.front().revents & ( POLLERR | POLLHUP | POLLNVAL ) )
		return Step::Failed;
	if ( fds.front().revents & POLLIN ) {
		self.drainPipe();
		return Step::Idle;
	}
	for ( size_t i = 0; i < self.watches.size(); ++i ) {
		const auto events = fds[i + 1].revents;
		const auto& watch = self.watches[i];
		if ( !events || !watch.value || generations[i] != watch.generation ||
			 !dbus.watch_get_enabled( watch.value ) )
			continue;
		const auto flags = ( events & POLLIN ? DBusWatchReadable : 0 ) |
						   ( events & POLLOUT ? DBusWatchWritable : 0 ) |
						   ( events & ( POLLERR | POLLNVAL ) ? DBusWatchError : 0 ) |
						   ( events & POLLHUP ? DBusWatchHangup : 0 );
		if ( !dbus.watch_handle( watch.value, flags ) )
			return Step::Failed;
	}
	return self.handleTimeouts() ? Step::Ready : Step::Failed;
}

} // namespace EE::System::Dbus
