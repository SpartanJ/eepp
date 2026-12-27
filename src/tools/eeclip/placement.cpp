#include "placement.hpp"

#include <algorithm>
#include <cmath>
#include <eepp/window/displaymanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/window.hpp>

namespace EEClip {

using namespace EE::Math;

Sizei toScreen( const EE::Window::Window& window, Sizei dp ) {
	const auto scale =
		window.getPixelDensity() / ( window.getScale() > 0 ? window.getScale() : 1.f );
	return { static_cast<int>( std::ceil( dp.getWidth() * scale ) ),
			 static_cast<int>( std::ceil( dp.getHeight() * scale ) ) };
}

Rect usableArea( Vector2i point ) {
	auto* displays = EE::Window::Engine::instance()->getDisplayManager();
	const int count = displays->getDisplayCount();
	for ( int i = 0; i < count; ++i ) {
		auto* display = displays->getDisplayIndex( i );
		const Rect bounds = display->getBounds();
		if ( point.x >= bounds.Left && point.x < bounds.Right && point.y >= bounds.Top &&
			 point.y < bounds.Bottom )
			return display->getUsableBounds();
	}
	return count > 0 ? displays->getDisplayIndex( 0 )->getUsableBounds() : Rect( 0, 0, 800, 600 );
}

void centerIn( EE::Window::Window& window, const Rect& area ) {
	const auto size = window.getSizeInScreenCoordinates();
	window.setPosition( area.Left + std::max( 0, area.getWidth() - size.getWidth() ) / 2,
						area.Top + std::max( 0, area.getHeight() - size.getHeight() ) / 2 );
}

} // namespace EEClip
