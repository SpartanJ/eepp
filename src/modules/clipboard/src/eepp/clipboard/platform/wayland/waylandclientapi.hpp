#ifndef EE_CLIPBOARD_WAYLANDCLIENTAPI_HPP
#define EE_CLIPBOARD_WAYLANDCLIENTAPI_HPP

#include <eepp/system/nativelibrary.hpp>
#include <wayland-client-core.h>

namespace EE::System::Clipboard::Private {

#define EE_WAYLAND_FUNCTIONS( X ) \
	X( display_connect_to_fd )    \
	X( display_disconnect )       \
	X( display_get_fd )           \
	X( display_get_error )        \
	X( display_flush )            \
	X( display_prepare_read )     \
	X( display_read_events )      \
	X( display_cancel_read )      \
	X( display_dispatch_pending ) \
	X( proxy_add_listener )       \
	X( proxy_get_user_data )      \
	X( proxy_get_version )        \
	X( proxy_destroy )            \
	X( proxy_marshal_flags )

/** The libwayland-client functions that the backend uses, without their wl_ prefix. */
struct WaylandClientApi {
	/** @return Null if libwayland-client 1.20 or newer is not installed. Thread-safe. */
	static const WaylandClientApi* load() {
		static const WaylandClientApi api;
		return api.mAvailable ? &api : nullptr;
	}

#define EE_WAYLAND_MEMBER( name ) decltype( &wl_##name ) name{};
	EE_WAYLAND_FUNCTIONS( EE_WAYLAND_MEMBER )
#undef EE_WAYLAND_MEMBER

	const wl_interface* registryInterface{};
	const wl_interface* callbackInterface{};
	const wl_interface* seatInterface{};

  private:
	WaylandClientApi() {
		const NativeLibrary library( { "libwayland-client.so.0", "libwayland-client.so" } );
#define EE_WAYLAND_BIND( name ) &&library.bind( name, "wl_" #name )
		mAvailable = library.bind( registryInterface, "wl_registry_interface" ) &&
					 library.bind( callbackInterface, "wl_callback_interface" ) &&
					 library.bind( seatInterface, "wl_seat_interface" )
						 EE_WAYLAND_FUNCTIONS( EE_WAYLAND_BIND );
#undef EE_WAYLAND_BIND
	}

	bool mAvailable{ false };
};

#undef EE_WAYLAND_FUNCTIONS

} // namespace EE::System::Clipboard::Private

#endif
