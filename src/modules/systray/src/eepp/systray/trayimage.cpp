#include "trayimage.hpp"
#include <algorithm>
#include <cstring>
#include <eepp/graphics/image.hpp>

namespace EE::System::SystemTray::Private {

ImageData TrayImage::fit( const IconSnapshot& icon, Uint32 width, Uint32 height ) {
	ImageData result;
	const auto* source = icon.closestImage( height );
	if ( !source || !width || !height )
		return result;
	result.width = width;
	result.height = height;
	result.rgba.assign( static_cast<size_t>( width ) * height * 4, 0 );
	// Scale the larger side to fit, keeping the aspect ratio.
	const double scale =
		std::min( double( width ) / source->width, double( height ) / source->height );
	const Uint32 fitWidth = std::max<Uint32>( 1, Uint32( source->width * scale + 0.5 ) );
	const Uint32 fitHeight = std::max<Uint32>( 1, Uint32( source->height * scale + 0.5 ) );
	const Uint8* pixels = source->rgba.data();
	Graphics::Image resized;
	if ( fitWidth != source->width || fitHeight != source->height ) {
		resized = Graphics::Image( source->rgba.data(), source->width, source->height, 4 );
		resized.resize( fitWidth, fitHeight );
		pixels = resized.getPixelsPtr();
	}
	const Uint32 left = ( width - fitWidth ) / 2;
	const Uint32 top = ( height - fitHeight ) / 2;
	for ( Uint32 y = 0; y < fitHeight; ++y ) {
		std::memcpy( &result.rgba[( static_cast<size_t>( top + y ) * width + left ) * 4],
					 &pixels[static_cast<size_t>( y ) * fitWidth * 4], fitWidth * 4 );
	}
	return result;
}

} // namespace EE::System::SystemTray::Private
