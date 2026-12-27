#ifndef EE_WINDOW_X11_WINDOW_PLACEMENT_HPP
#define EE_WINDOW_X11_WINDOW_PLACEMENT_HPP

#include <eepp/math/vector2.hpp>

namespace EE { namespace Window { namespace Private {

/** Gives the window manager the position of the client area of a window that is about to be mapped.
 * Without it, the window manager maps the window at a place of its own choice, and the backend
 * moves it only afterwards, which is visible. */
void setX11InitialPosition( void* display, unsigned long window, const Math::Vector2i& position );

}}} // namespace EE::Window::Private

#endif
