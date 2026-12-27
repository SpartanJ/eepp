#ifndef EE_GLOBALSHORTCUTS_XKBAPI_HPP
#define EE_GLOBALSHORTCUTS_XKBAPI_HPP

#include <eepp/system/xcb/xcbapi.hpp>
#include <memory>
#include <xkbcommon/xkbcommon-x11.h>
#include <xkbcommon/xkbcommon.h>

// The XCB protocol header uses a C++ keyword as a field name.
#define explicit explicit_
#include <xcb/xkb.h>
#undef explicit

namespace EE::System::GlobalShortcuts::Private {

#define EE_XCB_XKB_FUNCTIONS( X ) \
	X( per_client_flags )         \
	X( per_client_flags_reply )   \
	X( select_events_aux_checked )

#define EE_XKB_FUNCTIONS( X )         \
	X( context_new )                  \
	X( context_unref )                \
	X( keymap_key_get_syms_by_level ) \
	X( keymap_max_keycode )           \
	X( keymap_min_keycode )           \
	X( keymap_num_layouts_for_key )   \
	X( keymap_num_levels_for_key )    \
	X( keymap_unref )                 \
	X( state_key_get_layout )         \
	X( state_serialize_layout )       \
	X( state_unref )                  \
	X( state_update_mask )

#define EE_XKB_X11_FUNCTIONS( X )        \
	X( x11_get_core_keyboard_device_id ) \
	X( x11_keymap_new_from_device )      \
	X( x11_setup_xkb_extension )         \
	X( x11_state_new_from_device )

/** The functions the X11 backend uses of libxcb-xkb, libxkbcommon and libxkbcommon-x11, without
 * their xcb_xkb_ and xkb_ prefixes. */
struct XkbApi {
	/** @return Null if one of the libraries is not installed. Thread-safe. */
	static const XkbApi* load() {
		static const XkbApi api;
		return api.mAvailable ? &api : nullptr;
	}

#define EE_XCB_XKB_MEMBER( name ) decltype( &xcb_xkb_##name ) name{};
#define EE_XKB_MEMBER( name ) decltype( &xkb_##name ) name{};
	EE_XCB_XKB_FUNCTIONS( EE_XCB_XKB_MEMBER )
	EE_XKB_FUNCTIONS( EE_XKB_MEMBER )
	EE_XKB_X11_FUNCTIONS( EE_XKB_MEMBER )
#undef EE_XKB_MEMBER
#undef EE_XCB_XKB_MEMBER

  private:
	XkbApi() {
		const Xcb::NativeLibrary xcb( { "libxcb-xkb.so.1", "libxcb-xkb.so" } );
		const Xcb::NativeLibrary common( { "libxkbcommon.so.0", "libxkbcommon.so" } );
		const Xcb::NativeLibrary x11( { "libxkbcommon-x11.so.0", "libxkbcommon-x11.so" } );
#define EE_XCB_XKB_BIND( name ) &&xcb.bind( name, "xcb_xkb_" #name )
#define EE_XKB_BIND( name ) &&common.bind( name, "xkb_" #name )
#define EE_XKB_X11_BIND( name ) &&x11.bind( name, "xkb_" #name )
		mAvailable = true EE_XCB_XKB_FUNCTIONS( EE_XCB_XKB_BIND ) EE_XKB_FUNCTIONS( EE_XKB_BIND )
			EE_XKB_X11_FUNCTIONS( EE_XKB_X11_BIND );
#undef EE_XKB_X11_BIND
#undef EE_XKB_BIND
#undef EE_XCB_XKB_BIND
	}

	bool mAvailable{ false };
};

#undef EE_XKB_X11_FUNCTIONS
#undef EE_XKB_FUNCTIONS
#undef EE_XCB_XKB_FUNCTIONS

using XkbContext = std::unique_ptr<xkb_context, decltype( XkbApi::context_unref )>;
using XkbKeymap = std::unique_ptr<xkb_keymap, decltype( XkbApi::keymap_unref )>;
using XkbState = std::unique_ptr<xkb_state, decltype( XkbApi::state_unref )>;

} // namespace EE::System::GlobalShortcuts::Private

#endif
