#ifndef EECLIP_PLACEMENT_HPP
#define EECLIP_PLACEMENT_HPP

#include <eepp/math/rect.hpp>
#include <eepp/math/size.hpp>

namespace EE::Window {
class Window;
}

namespace EEClip {

using namespace EE;

/** Native windows take screen coordinates, which on some platforms are pixels. */
Math::Sizei toScreen( const EE::Window::Window& window, Math::Sizei dp );

/** The area without panels of the display that contains the point, in screen coordinates. */
Math::Rect usableArea( Math::Vector2i point );

void centerIn( EE::Window::Window& window, const Math::Rect& area );

} // namespace EEClip

#endif
