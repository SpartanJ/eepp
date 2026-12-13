#include "freedesktopiconbackend.hpp"

#ifdef EE_SYSTEM_ICONS_FREEDESKTOP

#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>

#include <algorithm>

using namespace EE::Graphics;
using namespace EE::System;

namespace EE { namespace UI { namespace Private {

FreedesktopIconBackend::FreedesktopIconBackend( std::string themeName ) :
	mRequestedTheme( std::move( themeName ) ) {}

void FreedesktopIconBackend::init() {
	std::call_once( mInit, [this] {
		std::string name =
			mRequestedTheme.empty() ? FreedesktopIconLookup::detectThemeName() : mRequestedTheme;
		mLookup = std::make_unique<FreedesktopIconLookup>( name );
	} );
}

std::string FreedesktopIconBackend::themeName() {
	init();
	return mLookup->getThemeName();
}

std::unique_ptr<Image> FreedesktopIconBackend::load( const Request& request, int size, bool* symbolic ) {
	init();
	std::string path = mLookup->find( request.names, size );
	return path.empty() ? nullptr : loadIconFile( path, size, symbolic );
}

std::unique_ptr<Image> FreedesktopIconBackend::loadIconFile( const std::string& path, int size,
																	 bool* symbolic ) {
	std::unique_ptr<Image> image;
	bool symbolicSource = symbolic &&
						  ( String::endsWith( path, "-symbolic.svg" ) ||
							String::endsWith( path, "-symbolic.png" ) );
	if ( FileSystem::fileExtension( path ) == "svg" ) {
		std::string svg;
		if ( !FileSystem::fileGet( path, svg ) )
			return nullptr;
		// Breeze also uses a named text-color role for symbolic art without a -symbolic suffix.
		if ( symbolic && svg.find( "ColorScheme-Text" ) != std::string::npos &&
			 svg.find( "currentColor" ) != std::string::npos )
			symbolicSource = true;
		Image::FormatConfiguration format;
		int width = 0, height = 0, channels = 0;
		if ( !Image::getInfoFromMemory( reinterpret_cast<const unsigned char*>( svg.data() ),
										svg.size(), &width, &height, &channels, format ) ||
			 width <= 0 || height <= 0 ) {
			return nullptr;
		}
		format.svgScale( size / static_cast<Float>( std::max( width, height ) ) );
		image = std::make_unique<Image>( reinterpret_cast<const Uint8*>( svg.data() ),
										 static_cast<unsigned int>( svg.size() ), 4, format );
	} else {
		image = std::make_unique<Image>( path, 4 );
	}
	if ( !image->getPixelsPtr() || image->getWidth() == 0 || image->getHeight() == 0 )
		return nullptr;
	// Keep accents and multitone artwork intact, even when an SVG uses a text-color role.
	if ( symbolicSource && image->getChannels() == 4 ) {
		Uint8* pixels = image->getPixels();
		const size_t bytes = static_cast<size_t>( image->getWidth() ) * image->getHeight() * 4;
		Color ink;
		bool foundInk = false;
		bool singleColor = true;
		for ( size_t i = 0; i < bytes && singleColor; i += 4 ) {
			if ( pixels[i + 3] < 128 )
				continue;
			const Color pixel( pixels[i], pixels[i + 1], pixels[i + 2] );
			if ( !foundInk ) {
				ink = pixel;
				foundInk = true;
			} else if ( std::abs( pixel.r - ink.r ) > 8 || std::abs( pixel.g - ink.g ) > 8 ||
						std::abs( pixel.b - ink.b ) > 8 ) {
				singleColor = false;
			}
		}
		if ( foundInk && singleColor ) {
			for ( size_t i = 0; i < bytes; i += 4 )
				pixels[i] = pixels[i + 1] = pixels[i + 2] = 255;
			*symbolic = true;
		}
	}
	fitImage( *image, size );
	return image;
}

}}} // namespace EE::UI::Private

#endif
