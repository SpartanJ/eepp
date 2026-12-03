#ifndef EE_WINDOW_PLATFORM_WAYLANDACTIVATION_HPP
#define EE_WINDOW_PLATFORM_WAYLANDACTIVATION_HPP

#include <eepp/config.hpp>
#include <string_view>

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD

#include "../draganddrop/waylandlibrary.hpp"

#ifdef EE_HAS_WAYLAND_DRAG_SOURCE

namespace EE { namespace Window { namespace Private {

/** XDG activation (xdg_activation_v1): lets a surface take the focus with the token of the user
 * action that asked for it, such as a click on a tray icon. Wayland compositors otherwise refuse
 * focus requests from applications that do not have it.
 *
 * The connection observer of WaylandDragAndDrop binds the global while it sets up, so activating
 * never waits for the compositor. Only the requests used here are described, without generated
 * protocol code. */
class WaylandActivation {
  public:
	static bool isGlobal( const char* interface );

	static void* bind( WaylandLibrary& library, wl_registry* registry, uint32_t name );

	static void destroy( WaylandLibrary& library, void* activation );

	/** Sends the activation request; the caller flushes. */
	static void activate( WaylandLibrary& library, void* activation, void* surface,
						  std::string_view token );
};

}}} // namespace EE::Window::Private

#endif

#endif

#endif
