#ifndef EE_SYSTEM_XCB_XCBAPI_HPP
#define EE_SYSTEM_XCB_XCBAPI_HPP

#include <eepp/system/sys.hpp>
#include <initializer_list>
#include <xcb/xcb.h>
#include <xcb/xcbext.h>

namespace EE::System::Xcb {

/** A library of the system. It stays loaded, so its functions may be used until the process ends.
 */
class NativeLibrary {
  public:
	/** Loads the first of names that is available. */
	explicit NativeLibrary( std::initializer_list<const char*> names ) {
		for ( const char* name : names ) {
			if ( ( mHandle = Sys::loadObject( name, false ) ) )
				break;
		}
	}

	/** @return False if the library or the symbol is missing. */
	template <typename Symbol> bool bind( Symbol& symbol, const char* name ) const {
		symbol = mHandle ? reinterpret_cast<Symbol>( Sys::loadFunction( mHandle, name, false ) )
						 : nullptr;
		return symbol != nullptr;
	}

  private:
	void* mHandle{ nullptr };
};

#define EE_XCB_FUNCTIONS( X )            \
	X( change_keyboard_mapping_checked ) \
	X( change_property )                 \
	X( change_property_checked )         \
	X( change_window_attributes )        \
	X( clear_area )                      \
	X( connect )                         \
	X( connection_has_error )            \
	X( convert_selection )               \
	X( create_colormap )                 \
	X( create_gc )                       \
	X( create_window )                   \
	X( create_window_checked )           \
	X( delete_property )                 \
	X( depth_next )                      \
	X( depth_visuals_iterator )          \
	X( destroy_window )                  \
	X( discard_reply )                   \
	X( disconnect )                      \
	X( flush )                           \
	X( format_next )                     \
	X( free_colormap )                   \
	X( free_gc )                         \
	X( generate_id )                     \
	X( get_atom_name )                   \
	X( get_atom_name_name )              \
	X( get_atom_name_name_length )       \
	X( get_extension_data )              \
	X( get_file_descriptor )             \
	X( get_image )                       \
	X( get_image_data )                  \
	X( get_image_data_length )           \
	X( get_image_reply )                 \
	X( get_input_focus )                 \
	X( get_input_focus_reply )           \
	X( get_keyboard_control )            \
	X( get_keyboard_control_reply )      \
	X( get_maximum_request_length )      \
	X( get_modifier_mapping )            \
	X( get_modifier_mapping_keycodes )   \
	X( get_modifier_mapping_reply )      \
	X( get_property )                    \
	X( get_property_reply )              \
	X( get_property_value )              \
	X( get_property_value_length )       \
	X( get_selection_owner )             \
	X( get_selection_owner_reply )       \
	X( get_setup )                       \
	X( grab_key_checked )                \
	X( grab_server )                     \
	X( intern_atom )                     \
	X( intern_atom_reply )               \
	X( poll_for_event )                  \
	X( poll_for_queued_event )           \
	X( poll_for_reply )                  \
	X( put_image )                       \
	X( query_extension )                 \
	X( query_extension_reply )           \
	X( request_check )                   \
	X( screen_allowed_depths_iterator )  \
	X( screen_next )                     \
	X( send_event )                      \
	X( set_input_focus_checked )         \
	X( set_selection_owner )             \
	X( setup_pixmap_formats_iterator )   \
	X( setup_roots_iterator )            \
	X( ungrab_key_checked )              \
	X( ungrab_server )                   \
	X( visualtype_next )                 \
	X( wait_for_event )                  \
	X( warp_pointer_checked )

/** The libxcb functions that the X11 backends of the modules use, without their xcb_ prefix. */
struct XcbApi {
	/** @return Null if libxcb is not installed. Thread-safe. */
	static const XcbApi* load() {
		static const XcbApi api;
		return api.mAvailable ? &api : nullptr;
	}

#define EE_XCB_MEMBER( name ) decltype( &xcb_##name ) name{};
	EE_XCB_FUNCTIONS( EE_XCB_MEMBER )
#undef EE_XCB_MEMBER

  private:
	XcbApi() {
		const NativeLibrary library( { "libxcb.so.1", "libxcb.so" } );
#define EE_XCB_BIND( name ) &&library.bind( name, "xcb_" #name )
		mAvailable = true EE_XCB_FUNCTIONS( EE_XCB_BIND );
#undef EE_XCB_BIND
	}

	bool mAvailable{ false };
};

#undef EE_XCB_FUNCTIONS

} // namespace EE::System::Xcb

#endif
