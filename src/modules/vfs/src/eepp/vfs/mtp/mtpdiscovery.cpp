#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include "mtpdiscovery.hpp"

#include <charconv>
#include <cstring>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <fstream>
#include <memory>
#include <poll.h>
#include <string_view>

namespace EE { namespace VFS {

using System::FileSystem;
using System::Sys;

class MTPDiscovery::API : NonCopyable {
  public:
	struct Device;
	struct Enum;
	struct Entry;

	API() : library( Sys::loadObject( "libudev.so.1", false ) ) {
		if ( !library )
			return;
		auto load = [this]( auto& function, const char* name ) {
			function = reinterpret_cast<std::decay_t<decltype( function )>>(
				Sys::loadFunction( library, name, false ) );
			return function != nullptr;
		};
		const bool loaded =
			load( create, "udev_new" ) && load( unref, "udev_unref" ) &&
			load( createMonitor, "udev_monitor_new_from_netlink" ) &&
			load( unrefMonitor, "udev_monitor_unref" ) &&
			load( filter, "udev_monitor_filter_add_match_subsystem_devtype" ) &&
			load( enable, "udev_monitor_enable_receiving" ) && load( fd, "udev_monitor_get_fd" ) &&
			load( receive, "udev_monitor_receive_device" ) &&
			load( createEnum, "udev_enumerate_new" ) && load( unrefEnum, "udev_enumerate_unref" ) &&
			load( match, "udev_enumerate_add_match_subsystem" ) &&
			load( enumerate, "udev_enumerate_scan_devices" ) &&
			load( entries, "udev_enumerate_get_list_entry" ) &&
			load( next, "udev_list_entry_get_next" ) && load( name, "udev_list_entry_get_name" ) &&
			load( fromPath, "udev_device_new_from_syspath" ) &&
			load( unrefDevice, "udev_device_unref" ) && load( action, "udev_device_get_action" ) &&
			load( sysPath, "udev_device_get_syspath" ) && load( node, "udev_device_get_devnode" ) &&
			load( property, "udev_device_get_property_value" ) &&
			load( sysAttr, "udev_device_get_sysattr_value" );
		if ( !loaded ) {
			Sys::unloadObject( library );
			library = nullptr;
		}
	}

	Context* ( *create )(){};
	Context* ( *unref )(Context*){};
	Monitor* ( *createMonitor )(Context*, const char*){};
	Monitor* ( *unrefMonitor )(Monitor*){};
	int ( *filter )( Monitor*, const char*, const char* ){};
	int ( *enable )( Monitor* ){};
	int ( *fd )( Monitor* ){};
	Device* ( *receive )(Monitor*){};
	Enum* ( *createEnum )(Context*){};
	Enum* ( *unrefEnum )(Enum*){};
	int ( *match )( Enum*, const char* ){};
	int ( *enumerate )( Enum* ){};
	Entry* ( *entries )(Enum*){};
	Entry* ( *next )(Entry*){};
	const char* ( *name )(Entry*){};
	Device* ( *fromPath )(Context*, const char*){};
	Device* ( *unrefDevice )(Device*){};
	const char* ( *action )(Device*){};
	const char* ( *sysPath )(Device*){};
	const char* ( *node )(Device*){};
	const char* ( *property )(Device*, const char*){};
	const char* ( *sysAttr )(Device*, const char*){};
	void* library{};
};

const MTPDiscovery::API& MTPDiscovery::api() {
	static const API methods;
	return methods;
}

MTPDiscovery::MTPDiscovery() {
	const auto& udev = api();
	if ( !udev.library || !( mContext = udev.create() ) )
		return;
	mMonitor = udev.createMonitor( mContext, "udev" );
	if ( mMonitor && ( udev.filter( mMonitor, "usb", "usb_device" ) < 0 ||
					   udev.enable( mMonitor ) < 0 || udev.fd( mMonitor ) < 0 ) ) {
		udev.unrefMonitor( mMonitor );
		mMonitor = nullptr;
	}
}

MTPDiscovery::~MTPDiscovery() {
	if ( mMonitor )
		api().unrefMonitor( mMonitor );
	if ( mContext )
		api().unref( mContext );
}

bool MTPDiscovery::interfaceClaimed( const std::string& sysPath ) {
	const auto prefix = FileSystem::fileNameFromPath( sysPath ) + ":";
	for ( const auto& child : FileSystem::filesGetInPath( sysPath ) ) {
		if ( !child.starts_with( prefix ) )
			continue;
		const auto path = sysPath + "/" + child + "/";
		const auto driver = FileSystem::getRealPath( path + "driver", true );
		if ( FileSystem::fileNameFromPath( driver ) != "usbfs" )
			continue;

		// USB core binds the usbfs driver on a userspace claim. Check the interface,
		// since a composite Android device can also have an independently claimed ADB port.
		auto attributeIs = [&]( const char* attribute, std::string_view value ) {
			std::ifstream stream( path + attribute );
			char text[32];
			return stream.getline( text, sizeof( text ) ) && String::iequals( text, value );
		};
		if ( attributeIs( "interface", "MTP" ) || ( attributeIs( "bInterfaceClass", "06" ) &&
													attributeIs( "bInterfaceSubClass", "01" ) &&
													attributeIs( "bInterfaceProtocol", "01" ) ) )
			return true;
	}
	return false;
}

bool MTPDiscovery::changed( std::vector<std::string>& removed ) {
	if ( !mMonitor )
		return true;
	const auto& udev = api();
	pollfd event{ udev.fd( mMonitor ), POLLIN, 0 };
	if ( poll( &event, 1, 0 ) <= 0 )
		return false;
	if ( event.revents & ( POLLERR | POLLHUP | POLLNVAL ) ) {
		udev.unrefMonitor( mMonitor );
		mMonitor = nullptr;
		return true;
	}
	bool rescan = false;
	// libudev monitors are nonblocking by default. Bound each drain so a storm cannot hold
	// the discovery mutex indefinitely.
	for ( int i = 0; i < 128; ++i ) {
		std::unique_ptr<API::Device, decltype( udev.unrefDevice )> eventDevice(
			udev.receive( mMonitor ), udev.unrefDevice );
		if ( !eventDevice )
			break;
		rescan = true;
		auto* device = eventDevice.get();
		const char* action = udev.action( device );
		const char* path = udev.sysPath( device );
		if ( path && action && std::strcmp( action, "remove" ) == 0 )
			removed.emplace_back( path );
	}
	return rescan;
}

std::optional<std::vector<MTPDiscovery::Device>> MTPDiscovery::scan() const {
	const auto& udev = api();
	std::unique_ptr<API::Enum, decltype( udev.unrefEnum )> list( udev.createEnum( mContext ),
																 udev.unrefEnum );
	if ( !list || udev.match( list.get(), "usb" ) < 0 || udev.enumerate( list.get() ) < 0 )
		return std::nullopt;

	auto number = []( const char* value, unsigned& result ) {
		if ( !value )
			return false;
		const char* end = value + std::strlen( value );
		const auto parsed = std::from_chars( value, end, result );
		return parsed.ec == std::errc{} && parsed.ptr == end && result != 0;
	};
	std::vector<Device> result;
	for ( auto* entry = udev.entries( list.get() ); entry; entry = udev.next( entry ) ) {
		const char* path = udev.name( entry );
		if ( !path )
			continue;
		std::unique_ptr<API::Device, decltype( udev.unrefDevice )> device(
			udev.fromPath( mContext, path ), udev.unrefDevice );
		if ( !device )
			continue;
		auto* native = device.get();
		const char* mtp = udev.property( native, "ID_MTP_DEVICE" );
		const char* node = udev.node( native );
		unsigned bus = 0, address = 0;
		if ( !mtp || std::strcmp( mtp, "1" ) != 0 || !node ||
			 !number( udev.property( native, "BUSNUM" ), bus ) ||
			 !number( udev.property( native, "DEVNUM" ), address ) )
			continue;
		const char* product = udev.sysAttr( native, "product" );
		if ( !product || !*product )
			product = udev.property( native, "ID_MODEL_FROM_DATABASE" );
		if ( !product || !*product )
			product = udev.property( native, "ID_MODEL" );
		const char* serial = udev.sysAttr( native, "serial" );
		const char* stamp = udev.property( native, "USEC_INITIALIZED" );
		result.push_back( { path, node, product && *product ? product : "MTP device",
							serial ? serial : "", stamp ? stamp : "", bus, address } );
	}
	return result;
}

}} // namespace EE::VFS
#endif
