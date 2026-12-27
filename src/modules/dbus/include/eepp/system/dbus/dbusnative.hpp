#ifndef EE_SYSTEM_DBUS_DBUSNATIVE_HPP
#define EE_SYSTEM_DBUS_DBUSNATIVE_HPP

#include <eepp/config.hpp>

// The part of libdbus' public ABI the module uses. libdbus is loaded at runtime, so building needs
// neither the library nor its headers.

namespace EE::System::Dbus {

namespace Native {

struct DBusConnection;
struct DBusMessage;
struct DBusPendingCall;
struct DBusTimeout;
struct DBusWatch;
struct DBusError {
	const char* name;
	const char* message;
	unsigned int dummy1 : 1;
	unsigned int dummy2 : 1;
	unsigned int dummy3 : 1;
	unsigned int dummy4 : 1;
	unsigned int dummy5 : 1;
	void* padding1;
};

struct DBusMessageIter {
	void* dummy1{};
	void* dummy2{};
	Uint32 dummy3{};
	int dummy4{};
	int dummy5{};
	int dummy6{};
	int dummy7{};
	int dummy8{};
	int dummy9{};
	int dummy10{};
	int dummy11{};
	int pad1{};
	void* pad2{};
	void* pad3{};
};

using DBusHandlerResult = int;
using DBusDispatchStatus = int;
using DBusMessageFunction = DBusHandlerResult ( * )( DBusConnection*, DBusMessage*, void* );
using DBusFreeFunction = void ( * )( void* );

using DBusPendingCallFunction = void ( * )( DBusPendingCall*, void* );
using DBusAddWatchFunction = Uint32 ( * )( DBusWatch*, void* );
using DBusWatchFunction = void ( * )( DBusWatch*, void* );
using DBusAddTimeoutFunction = Uint32 ( * )( DBusTimeout*, void* );
using DBusTimeoutFunction = void ( * )( DBusTimeout*, void* );

constexpr DBusDispatchStatus DBusDispatchDataRemains = 0;
constexpr DBusDispatchStatus DBusDispatchNeedMemory = 2;
constexpr DBusHandlerResult DBusHandlerResultHandled = 0;
constexpr DBusHandlerResult DBusHandlerResultNotYetHandled = 1;
constexpr unsigned int DBusWatchReadable = 1 << 0;
constexpr unsigned int DBusWatchWritable = 1 << 1;
constexpr unsigned int DBusWatchError = 1 << 2;
constexpr unsigned int DBusWatchHangup = 1 << 3;
constexpr int DBusBusSession = 0;
constexpr int DBusTypeInvalid = 0;
constexpr int DBusTypeString = 's';
constexpr int DBusMessageTypeMethodReturn = 2;
constexpr int DBusMessageTypeError = 3;

struct DBusObjectPathVTable {
	void ( *unregisterFunction )( DBusConnection*, void* );
	DBusMessageFunction messageFunction;
	void ( *padding1 )( void* );
	void ( *padding2 )( void* );
	void ( *padding3 )( void* );
	void ( *padding4 )( void* );
};

} // namespace Native

/** Starts an introspection document. A macro, to join it to other literals. */
#define EE_DBUS_INTROSPECT_DOCTYPE                                                       \
	"<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n" \
	"\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"

// Protocol constants, under their libdbus names.

constexpr int DBUS_TYPE_INVALID = 0;
constexpr int DBUS_TYPE_BYTE = 'y';
constexpr int DBUS_TYPE_BOOLEAN = 'b';
constexpr int DBUS_TYPE_INT16 = 'n';
constexpr int DBUS_TYPE_UINT16 = 'q';
constexpr int DBUS_TYPE_INT32 = 'i';
constexpr int DBUS_TYPE_UINT32 = 'u';
constexpr int DBUS_TYPE_INT64 = 'x';
constexpr int DBUS_TYPE_UINT64 = 't';
constexpr int DBUS_TYPE_DOUBLE = 'd';
constexpr int DBUS_TYPE_STRING = 's';
constexpr int DBUS_TYPE_OBJECT_PATH = 'o';
constexpr int DBUS_TYPE_SIGNATURE = 'g';
constexpr int DBUS_TYPE_ARRAY = 'a';
constexpr int DBUS_TYPE_VARIANT = 'v';
constexpr int DBUS_TYPE_STRUCT = 'r';
constexpr int DBUS_TYPE_DICT_ENTRY = 'e';
constexpr const char* DBUS_TYPE_BYTE_AS_STRING = "y";

constexpr int DBUS_MESSAGE_TYPE_METHOD_CALL = 1;
constexpr int DBUS_MESSAGE_TYPE_METHOD_RETURN = 2;
constexpr int DBUS_MESSAGE_TYPE_ERROR = 3;
constexpr int DBUS_MESSAGE_TYPE_SIGNAL = 4;

constexpr const char* DBUS_SERVICE_DBUS = "org.freedesktop.DBus";
constexpr const char* DBUS_PATH_DBUS = "/org/freedesktop/DBus";
constexpr const char* DBUS_INTERFACE_DBUS = "org.freedesktop.DBus";
constexpr const char* DBUS_INTERFACE_INTROSPECTABLE = "org.freedesktop.DBus.Introspectable";
constexpr const char* DBUS_INTERFACE_PROPERTIES = "org.freedesktop.DBus.Properties";
constexpr const char* DBUS_ERROR_ACCESS_DENIED = "org.freedesktop.DBus.Error.AccessDenied";
constexpr const char* DBUS_ERROR_DISCONNECTED = "org.freedesktop.DBus.Error.Disconnected";
constexpr const char* DBUS_ERROR_FAILED = "org.freedesktop.DBus.Error.Failed";
constexpr const char* DBUS_ERROR_INVALID_ARGS = "org.freedesktop.DBus.Error.InvalidArgs";
constexpr const char* DBUS_ERROR_NAME_HAS_NO_OWNER = "org.freedesktop.DBus.Error.NameHasNoOwner";
constexpr const char* DBUS_ERROR_NO_REPLY = "org.freedesktop.DBus.Error.NoReply";
constexpr const char* DBUS_ERROR_PROPERTY_READ_ONLY = "org.freedesktop.DBus.Error.PropertyReadOnly";
constexpr const char* DBUS_ERROR_SERVICE_UNKNOWN = "org.freedesktop.DBus.Error.ServiceUnknown";
constexpr const char* DBUS_ERROR_TIMEOUT = "org.freedesktop.DBus.Error.Timeout";
constexpr const char* DBUS_ERROR_UNKNOWN_INTERFACE = "org.freedesktop.DBus.Error.UnknownInterface";
constexpr const char* DBUS_ERROR_UNKNOWN_METHOD = "org.freedesktop.DBus.Error.UnknownMethod";
constexpr const char* DBUS_ERROR_UNKNOWN_OBJECT = "org.freedesktop.DBus.Error.UnknownObject";
constexpr const char* DBUS_ERROR_UNKNOWN_PROPERTY = "org.freedesktop.DBus.Error.UnknownProperty";

} // namespace EE::System::Dbus

#endif
