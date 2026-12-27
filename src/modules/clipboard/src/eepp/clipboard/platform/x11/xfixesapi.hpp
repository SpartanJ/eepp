#ifndef EE_CLIPBOARD_XFIXESAPI_HPP
#define EE_CLIPBOARD_XFIXESAPI_HPP

#include <eepp/system/xcb/xcbapi.hpp>
#include <xcb/xfixes.h>

namespace EE::System::Clipboard::Private {

using Xcb::XcbApi;

/** The libxcb-xfixes symbols the X11 backend uses. */
struct XfixesApi {
	/** @return Null if libxcb-xfixes is not installed. Thread-safe. */
	static const XfixesApi* load() {
		static const XfixesApi api;
		return api.mAvailable ? &api : nullptr;
	}

	decltype( &xcb_xfixes_id ) id{};
	decltype( &xcb_xfixes_query_version ) query_version{};
	decltype( &xcb_xfixes_query_version_reply ) query_version_reply{};
	decltype( &xcb_xfixes_select_selection_input_checked ) select_selection_input_checked{};

  private:
	XfixesApi() {
		const Xcb::NativeLibrary library( { "libxcb-xfixes.so.0", "libxcb-xfixes.so" } );
		mAvailable = library.bind( id, "xcb_xfixes_id" ) &&
					 library.bind( query_version, "xcb_xfixes_query_version" ) &&
					 library.bind( query_version_reply, "xcb_xfixes_query_version_reply" ) &&
					 library.bind( select_selection_input_checked,
								   "xcb_xfixes_select_selection_input_checked" );
	}

	bool mAvailable{ false };
};

} // namespace EE::System::Clipboard::Private

#endif
