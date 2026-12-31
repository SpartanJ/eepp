#include <cmath>
#include <eepp/core/retainsymbol.hpp>
#include <eepp/graphics/fontservice.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/resourcescope.hpp>
#include <eepp/graphics/systemfontresolver.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/textlayout.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostream.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/pack.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/window/engine.hpp>
using namespace EE::Window;

#include <freetype/ftlcdfil.h>
#include <freetype/ftmodapi.h>
#include <freetype/otsvg.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_GLYPH_H
#include FT_OUTLINE_H
#include FT_BITMAP_H
#include FT_STROKER_H
#include FT_TRUETYPE_TABLES_H
#include FT_MULTIPLE_MASTERS_H
#include <atomic>
#include <cstdlib>
#include <cstring>

#ifdef EE_TEXT_SHAPER_ENABLED
#include <harfbuzz/hb-ft.h>
#include <harfbuzz/hb.h>
#endif

#include <thirdparty/nanosvg/nanosvg.h>
#include <thirdparty/nanosvg/nanosvgrast.h>

namespace {

RETAIN_SYMBOL( FT_Palette_Select );

using namespace EE;

#ifdef EE_TRUETYPE_SVG_FONT_ENABLED
struct SVG_Data {
	NSVGrasterizer* rasterizer;
};

FT_Error svg_init( FT_Pointer* data_pointer ) {
	SVG_Data* data = new SVG_Data();
	data->rasterizer = nsvgCreateRasterizer();
	if ( !data->rasterizer ) {
		delete data;
		return FT_Err_Out_Of_Memory;
	}
	*data_pointer = data;
	return FT_Err_Ok;
}

void svg_free( FT_Pointer* data_pointer ) {
	SVG_Data* data = static_cast<SVG_Data*>( *data_pointer );
	if ( data ) {
		nsvgDeleteRasterizer( data->rasterizer );
		delete data;
		*data_pointer = nullptr;
	}
}

FT_Error svg_preset( FT_GlyphSlot slot, FT_Bool cache, FT_Pointer* data_pointer ) {
	FT_UNUSED( data_pointer );
	FT_UNUSED( cache );
	FT_SVG_Document document = (FT_SVG_Document)slot->other;

	auto ceilPixels = []( FT_Pos value ) -> unsigned int {
		return value > 0 ? static_cast<unsigned int>( ( value + 63 ) >> 6 ) : 0;
	};

	unsigned int pixel_width = document->metrics.x_ppem;
	unsigned int pixel_height = document->metrics.y_ppem;

	if ( pixel_width == 0 && document->units_per_EM != 0 )
		pixel_width = ceilPixels( FT_MulFix( document->units_per_EM, document->metrics.x_scale ) );
	if ( pixel_height == 0 && document->units_per_EM != 0 )
		pixel_height = ceilPixels( FT_MulFix( document->units_per_EM, document->metrics.y_scale ) );

	if ( pixel_width == 0 )
		pixel_width = ceilPixels( document->metrics.max_advance );
	if ( pixel_height == 0 )
		pixel_height = ceilPixels( document->metrics.height );

	if ( pixel_width == 0 || pixel_height == 0 ) {
		slot->bitmap.width = 0;
		slot->bitmap.rows = 0;
		return FT_Err_Ok;
	}

	slot->bitmap.width = pixel_width;
	slot->bitmap.rows = pixel_height;
	slot->bitmap.pitch = pixel_width * 4;
	slot->bitmap.pixel_mode = FT_PIXEL_MODE_BGRA;
	slot->bitmap_top = pixel_height;
	slot->bitmap_left = 0;
	slot->metrics.width = (FT_Pos)( pixel_width * 64 );
	slot->metrics.height = (FT_Pos)( pixel_height * 64 );
	slot->metrics.horiBearingX = (FT_Pos)( slot->bitmap_left * 64 );
	slot->metrics.horiBearingY = (FT_Pos)( slot->bitmap_top * 64 );

	return FT_Err_Ok;
}

FT_Error svg_render( FT_GlyphSlot slot, FT_Pointer* data_pointer ) {
	SVG_Data* svg_data = static_cast<SVG_Data*>( *data_pointer );
	if ( !svg_data || !svg_data->rasterizer ) {
		return FT_Err_Invalid_Handle;
	}

	FT_SVG_Document document = (FT_SVG_Document)slot->other;

	if ( !slot->bitmap.buffer && slot->bitmap.width > 0 && slot->bitmap.rows > 0 )
		return FT_Err_Invalid_Slot_Handle;

	memset( slot->bitmap.buffer, 0, slot->bitmap.pitch * slot->bitmap.rows );

	// Handle empty glyphs
	if ( document->svg_document_length == 0 ) {
		return FT_Err_Ok;
	}

	std::string svg_string( (const char*)document->svg_document, document->svg_document_length );
	NSVGimage* image = nsvgParse( &svg_string[0], "px", 96.0f, 0xFFFFFFFF );
	if ( !image ) {
		return FT_Err_Invalid_File_Format;
	}

	if ( !image->shapes ) {
		nsvgDelete( image );
		return FT_Err_Ok; // No shapes to render
	}

	float overallBounds[4];
	memcpy( overallBounds, image->shapes->bounds, sizeof( float ) * 4 );

	// Iterate through the rest of the shapes to find the union of all bounding boxes
	for ( NSVGshape* shape = image->shapes->next; shape != nullptr; shape = shape->next ) {
		overallBounds[0] = std::min( overallBounds[0], shape->bounds[0] ); // min-x
		overallBounds[1] = std::min( overallBounds[1], shape->bounds[1] ); // min-y
		overallBounds[2] = std::max( overallBounds[2], shape->bounds[2] ); // max-x
		overallBounds[3] = std::max( overallBounds[3], shape->bounds[3] ); // max-y
	}

	float svgMinX = overallBounds[0];
	float svgMinY = overallBounds[1];
	float svgWidth = overallBounds[2] - svgMinX;
	float svgHeight = overallBounds[3] - svgMinY;

	if ( svgWidth == 0 || svgHeight == 0 ) {
		nsvgDelete( image );
		return FT_Err_Ok; // Nothing to render
	}

	// Calculate the scale to fit the target bitmap size, preserving aspect ratio
	float scaleX = (float)slot->bitmap.width / svgWidth;
	float scaleY = (float)slot->bitmap.rows / svgHeight;
	float scale = std::min( scaleX, scaleY );

	// Calculate the translation needed to align the SVG's content with the bitmap's origin (0,0)
	float tx = -svgMinX * scale;
	float ty = -svgMinY * scale;

	// Center the glyph within the bitmap slot
	float centered_tx = tx + ( (float)slot->bitmap.width - svgWidth * scale ) * 0.5f;
	float centered_ty = ty + ( (float)slot->bitmap.rows - svgHeight * scale ) * 0.5f;

	// Rasterize directly into a temporary RGBA buffer.
	std::vector<unsigned char> rgba_buffer( slot->bitmap.width * slot->bitmap.rows * 4 );
	nsvgRasterize( svg_data->rasterizer, image, centered_tx, centered_ty, scale, rgba_buffer.data(),
				   slot->bitmap.width, slot->bitmap.rows, slot->bitmap.width * 4 );
	nsvgDelete( image );

	// Swizzle from RGBA (nanosvg) to BGRA (FreeType bitmap).
	// Your original code performed RGBA -> RGBA copy.
	// FT_PIXEL_MODE_BGRA requires Blue in the first byte.
	for ( unsigned int y = 0; y < slot->bitmap.rows; ++y ) {
		for ( unsigned int x = 0; x < slot->bitmap.width; ++x ) {
			unsigned char* src = &rgba_buffer[( y * slot->bitmap.width + x ) * 4];
			unsigned char* dst = &slot->bitmap.buffer[( y * slot->bitmap.pitch ) + x * 4];
			dst[0] = src[2]; // Blue
			dst[1] = src[1]; // Green
			dst[2] = src[0]; // Red
			dst[3] = src[3]; // Alpha
		}
	}

	slot->format = FT_GLYPH_FORMAT_BITMAP;

	return FT_Err_Ok;
}

static SVG_RendererHooks svg_hooks = { svg_init, svg_free, svg_render, svg_preset };
#endif

// FreeType callbacks that operate on a IOStream
unsigned long read( FT_Stream rec, unsigned long offset, unsigned char* buffer,
					unsigned long count ) {
	IOStream* stream = static_cast<IOStream*>( rec->descriptor.pointer );
	if ( static_cast<unsigned long>( stream->seek( offset ) ) == offset ) {
		if ( count > 0 )
			return static_cast<unsigned long>(
				stream->read( reinterpret_cast<char*>( buffer ), count ) );
		else
			return 0;
	} else
		return count > 0 ? 0 : 1; // error code is 0 if we're reading, or nonzero if we're seeking
}

void close( FT_Stream ) {}

// Helper to interpret memory as a specific type
template <typename T, typename U> inline T reinterpret( const U& input ) {
	T output;
	std::memcpy( &output, &input, sizeof( U ) );
	return output;
}

} // namespace

namespace EE { namespace Graphics {

FontHinting Font::fontHintingFromEnvironment( FontHinting fallback ) {
	const char* value = std::getenv( "EEPP_FONT_HINTING" );
	if ( !value )
		return fallback;
	const std::string_view setting( value );
	return setting == "none" || setting == "slight" || setting == "full"
			   ? fontHintingFromString( setting )
			   : fallback;
}

FontAntialiasing Font::fontAntialiasingFromEnvironment( FontAntialiasing fallback ) {
	const char* value = std::getenv( "EEPP_FONT_ANTIALIASING" );
	if ( !value )
		return fallback;
	const std::string_view setting( value );
	return setting == "none" || setting == "grayscale" || setting == "subpixel"
			   ? fontAntialiasingFromString( setting )
			   : fallback;
}
using std::move;

static std::unordered_map<std::string, Uint32> fontsInternalIds;
static std::atomic<Uint32> fontInternalIdCounter{ 0 };

// Combine outline thickness, boldness, italics and font glyph index into a single 64-bit key
static inline Uint64 getIndexKey( Uint32 fontInternalId, Uint32 index, bool bold, bool italics,
								  Float outlineThickness ) {
	return ( static_cast<EE::Uint64>( reinterpret<EE::Uint32>( fontInternalId ) ) << 48 ) |
		   ( static_cast<EE::Uint64>(
				 reinterpret<EE::Uint32>( static_cast<Uint32>( outlineThickness ) * 100 ) )
			 << 34 ) |
		   ( static_cast<EE::Uint64>( bold ) << 33 ) |
		   ( static_cast<EE::Uint64>( italics ) << 32 ) | index;
}

static inline Uint64 getCodePointKey( Uint32 codePoint, bool bold, bool italics,
									  Float outlineThickness ) {
	return ( static_cast<EE::Uint64>(
				 reinterpret<EE::Uint32>( static_cast<Uint32>( outlineThickness ) * 100 ) )
			 << 34 ) |
		   ( static_cast<EE::Uint64>( bold ) << 33 ) |
		   ( static_cast<EE::Uint64>( italics ) << 32 ) | codePoint;
}

// Combine kerning parameters into a single 64-bit key for O(1) lookups.
// - first/index1 : 21 bits (covers full Unicode range up to 0x10FFFF)
// - second/index2: 21 bits
// - characterSize: 12 bits (max font size 4095)
// - bold         : 1 bit
// - italic       : 1 bit
// - outline      : 8 bits (max outline thickness 2.55 scaled by 100)
static inline Uint64 getKerningKey( Uint32 first, Uint32 second, unsigned int characterSize,
									bool bold, bool italic, Float outlineThickness ) {
	return ( static_cast<Uint64>( first & 0x1FFFFF ) << 43 ) |
		   ( static_cast<Uint64>( second & 0x1FFFFF ) << 22 ) |
		   ( static_cast<Uint64>( characterSize & 0xFFF ) << 10 ) |
		   ( static_cast<Uint64>( bold ) << 9 ) | ( static_cast<Uint64>( italic ) << 8 ) |
		   ( static_cast<Uint64>( static_cast<Uint32>( outlineThickness * 100.f ) & 0xFF ) );
}

FontTrueTypePtr FontTrueType::New( const std::string& FontName ) {
	FontTrueTypePtr font(
		eeNew( FontTrueType, ( FontName, defaultResourceScope().getFontService() ) ),
		ResourceDeleter<FontTrueType>() );
	defaultResourceScope().publishLocalFont( FontName, font );
	return font;
}

FontTrueTypePtr FontTrueType::New( const std::string& FontName, ResourceScope& resourceScope ) {
	FontTrueTypePtr font( eeNew( FontTrueType, ( FontName, resourceScope.getFontService() ) ),
						  ResourceDeleter<FontTrueType>() );
	resourceScope.publishLocalFont( FontName, font );
	return font;
}

FontTrueTypePtr FontTrueType::New( const std::string& FontName, const std::string& filename ) {
	FontTrueTypePtr fontTrueType = New( FontName );
	fontTrueType->loadFromFile( filename );
	return fontTrueType;
}

FontTrueTypePtr FontTrueType::New( const std::string& FontName, const std::string& filename,
								   ResourceScope& resourceScope ) {
	FontTrueTypePtr fontTrueType = New( FontName, resourceScope );
	fontTrueType->loadFromFile( filename );
	return fontTrueType;
}

FontTrueTypePtr FontTrueType::New( const std::string& FontName, const std::string& filename,
								   Uint32 faceIndex ) {
	FontTrueTypePtr fontTrueType = New( FontName );
	fontTrueType->loadFromFile( filename, faceIndex );
	return fontTrueType;
}

FontTrueTypePtr FontTrueType::New( const std::string& FontName, const std::string& filename,
								   Uint32 faceIndex, ResourceScope& resourceScope ) {
	FontTrueTypePtr fontTrueType = New( FontName, resourceScope );
	fontTrueType->loadFromFile( filename, faceIndex );
	return fontTrueType;
}

FontTrueType::FontTrueType( const std::string& FontName, FontService& fontService ) :
	Font( FontType::TTF, FontName ),
	mLibrary( NULL ),
	mFace( NULL ),
	mStreamRec( NULL ),
	mStroker( NULL ),
	mHBFont( NULL ),
	mFontInternalId( 0 ),
	mBoldAdvanceSameAsRegular( false ),
	mIsColorEmojiFont( false ),
	mIsEmojiFont( false ),
	mHasSvgGlyphs( false ),
	mHasColrGlyphs( false ),
	mIsBitmapOnly( false ),
	mIsMonospace( false ),
	mIsMonospaceComplete( false ),
	mUsingFallback( false ),
	mEnableEmojiFallback( true ),
	mEnableFallbackFont( true ),
	mEnableSystemFallback( true ),
	mEnableDynamicMonospace( false ),
	mIsBold( false ),
	mIsItalic( false ),
	mMonospaceFlags( 0 ),
	mHinting( fontService.getHinting() ),
	mAntialiasing( fontService.getAntialiasing() ),
	mFontService( &fontService ),
	mFaceIndex( 0 ) {}

void FontTrueType::setFontService( FontService* fontService ) {
	mFontService = fontService;
}

FontTrueType::~FontTrueType() {
	// Cached shaped glyphs borrow FontTrueType pointers. Drop layouts referencing this font before
	// it dies, while preserving unrelated entries in the shared cache.
	TextLayout::clearLayoutCache( this );
	cleanup();
}

static bool checkHasSvgTable( const FT_Face& face ) {
	static const uint32_t tag = FT_MAKE_TAG( 'S', 'V', 'G', ' ' ); // The tag for the SVG table
	unsigned long length = 0;
	FT_Load_Sfnt_Table( face, tag, 0, nullptr, &length );
	return length > 0;
}

static bool checkIsColorEmojiFont( const FT_Face& face ) {
	static const uint32_t tag = FT_MAKE_TAG( 'C', 'B', 'D', 'T' );
	unsigned long length = 0;
	FT_Load_Sfnt_Table( face, tag, 0, nullptr, &length );
	return length > 0;
}

static bool checkHasColrTable( const FT_Face& face ) {
	static const uint32_t tag = FT_MAKE_TAG( 'C', 'O', 'L', 'R' );
	unsigned long length = 0;
	FT_Load_Sfnt_Table( face, tag, 0, nullptr, &length );
	return length > 0;
}

bool FontTrueType::loadFromFile( const std::string& filename, Uint32 faceIndex ) {
	if ( !FileSystem::fileExists( filename ) &&
		 PackRegistry::instance()->isFallbackToPacksActive() ) {
		std::string path( filename );
		Pack* pack = PackRegistry::instance()->exists( path );

		if ( NULL != pack ) {
			Log::info( "Loading font from pack: %s", path.c_str() );

			return loadFromPack( pack, path, faceIndex );
		}

		return false;
	}

	// Cleanup the previous resources
	cleanup();

	mFaceIndex = faceIndex;

	// Initialize FreeType
	FT_Library library;
	if ( FT_Init_FreeType( &library ) != 0 ) {
		Log::error( "Failed to load font \"%s\" (%s) (failed to initialize FreeType)",
					filename.c_str(), mFontName.c_str() );
		return false;
	}
	mLibrary = library;

	// Load the new font face from the specified file
	FT_Face face;
	FT_Error err = FT_New_Face( static_cast<FT_Library>( mLibrary ), filename.c_str(),
								static_cast<FT_Long>( mFaceIndex ), &face );
	if ( err != 0 ) {
		const char* err_str = FT_Error_String( err );
		Log::error( "Failed to load font \"%s\" (%s, face index %zu) - %s (code %d)", filename,
					mFontName, mFaceIndex, err_str ? err_str : "Unknown error", err );
		return false;
	}

	mInfo.fontpath = FileSystem::fileRemoveFileName( filename );
	mInfo.filename = FileSystem::fileNameFromPath( filename );

	return setFontFace( face );
}

bool FontTrueType::loadFromMemory( const void* data, std::size_t sizeInBytes, bool copyData,
								   Uint32 faceIndex ) {
	const void* ptr = data;

	if ( copyData ) {
		mMemCopy.reset( reinterpret_cast<const Uint8*>( data ), sizeInBytes );

		ptr = mMemCopy.get();
	}

	// Cleanup the previous resources
	cleanup();

	mFaceIndex = faceIndex;

	// Initialize FreeType
	FT_Library library;
	if ( FT_Init_FreeType( &library ) != 0 ) {
		Log::error( "Failed to load font from memory (failed to initialize FreeType)" );
		return false;
	}
	mLibrary = library;

	// Load the new font face from the specified file
	FT_Face face;
	FT_Error err = FT_New_Memory_Face(
		static_cast<FT_Library>( mLibrary ), reinterpret_cast<const FT_Byte*>( ptr ),
		static_cast<FT_Long>( sizeInBytes ), static_cast<FT_Long>( mFaceIndex ), &face );
	if ( err != 0 ) {
		const char* err_str = FT_Error_String( err );
		Log::error( "Failed to load font from memory (failed to create the font face, face index "
					"%zu): %s (code %d)",
					mFaceIndex, err_str ? err_str : "Unknown error", err );
		return false;
	}

	return setFontFace( face );
}

bool FontTrueType::loadFromStream( IOStream& stream, Uint32 faceIndex ) {
	// Cleanup the previous resources
	cleanup();

	mFaceIndex = faceIndex;

	// Initialize FreeType
	FT_Library library;
	if ( FT_Init_FreeType( &library ) != 0 ) {
		Log::error( "Failed to load font from stream (failed to initialize FreeType)" );
		return false;
	}
	mLibrary = library;

	// Make sure that the stream's reading position is at the beginning
	stream.seek( 0 );

	// Prepare a wrapper for our stream, that we'll pass to FreeType callbacks
	FT_StreamRec* rec = new FT_StreamRec;
	std::memset( rec, 0, sizeof( *rec ) );
	rec->base = NULL;
	rec->size = static_cast<unsigned long>( stream.getSize() );
	rec->pos = 0;
	rec->descriptor.pointer = &stream;
	rec->read = &read;
	rec->close = &close;

	// Setup the FreeType callbacks that will read our stream
	FT_Open_Args args;
	args.flags = FT_OPEN_STREAM;
	args.stream = rec;
	args.driver = 0;

	// Load the new font face from the specified stream
	FT_Face face;
	if ( FT_Open_Face( static_cast<FT_Library>( mLibrary ), &args,
					   static_cast<FT_Long>( mFaceIndex ), &face ) != 0 ) {
		Log::error( "Failed to load font from stream (failed to create the font face)" );
		delete rec;
		return false;
	}

	bool res = setFontFace( face );
	if ( res )
		mStreamRec = rec;

	return res;
}

bool FontTrueType::loadFromPack( Pack* pack, std::string filePackPath, Uint32 faceIndex ) {
	if ( NULL == pack )
		return false;

	bool ret = false;

	mMemCopy.clear();

	if ( pack->isOpen() && pack->extractFileToMemory( filePackPath, mMemCopy ) )
		ret = loadFromMemory( mMemCopy.get(), mMemCopy.length(), false, faceIndex );

	mInfo.fontpath = FileSystem::fileRemoveFileName( filePackPath );
	mInfo.filename = FileSystem::fileNameFromPath( filePackPath );

	return ret;
}

bool FontTrueType::setFontFace( void* _face ) {
	FT_Face face = (FT_Face)_face;
	mFace = face;
#ifdef EE_TEXT_SHAPER_ENABLED
	mHBFont = hb_ft_font_create( static_cast<FT_Face>( face ), NULL );
#endif
	mIsMonospaceComplete = mIsMonospace = FT_IS_FIXED_WIDTH( face );
	mIsColorEmojiFont = checkIsColorEmojiFont( face ); // For CBDT (COLRv0)
	mHasSvgGlyphs = checkHasSvgTable( face );		   // For SVG table
	mHasColrGlyphs = checkHasColrTable( face );		   // For COLR table (COLRv1)
	mIsBitmapOnly = !FT_IS_SCALABLE( face ) && ( face->num_fixed_sizes > 0 );
	mIsEmojiFont = FT_Get_Char_Index( face, 0x1F600 ) != 0;
	mIsBold = face->style_flags & FT_STYLE_FLAG_BOLD;
	mIsItalic = face->style_flags & FT_STYLE_FLAG_ITALIC;

	if ( mHasSvgGlyphs ) {
#ifdef EE_TRUETYPE_SVG_FONT_ENABLED
		FT_Property_Set( static_cast<FT_Library>( mLibrary ), "ot-svg", "svg-hooks", &svg_hooks );
#else
		cleanup();
		return false;
#endif
	}

	if ( mFontService && ( mIsColorEmojiFont || mHasColrGlyphs ) &&
		 mFontService->getColorEmojiFont() == nullptr )
		mFontService->setColorEmojiFont( this );

	if ( mFontService && mIsEmojiFont && !mHasSvgGlyphs && mFontService->getEmojiFont() == nullptr )
		mFontService->setEmojiFont( this );

	// Load the stroker that will be used to outline the font
	FT_Stroker stroker = nullptr;
	if ( !mIsColorEmojiFont ) {
		if ( FT_Stroker_New( static_cast<FT_Library>( mLibrary ), &stroker ) != 0 ) {
			Log::error( "Failed to load font from memory (failed to create the stroker)" );
			cleanup();
			return false;
		}
	}

	// Select the Unicode character map
	if ( FT_Select_Charmap( face, FT_ENCODING_UNICODE ) != 0 ) {
		Log::error( "Failed to load font from memory (failed to set the Unicode character set)" );
		if ( stroker )
			FT_Stroker_Done( stroker );
		cleanup();
		return false;
	}

	// Store the loaded font in our ugly void* :)
	mStroker = stroker;

	// Store the font information
	mInfo.family = face->family_name ? face->family_name : std::string();

	updateFontInternalId();

	updateMonospaceState();

	sendEvent( Event::Load );

	return true;
}

const FontTrueType::Info& FontTrueType::getInfo() const {
	return mInfo;
}

bool FontTrueType::getFontDesc( FontDesc& desc ) const {
	if ( !loaded() || mInfo.filename.empty() || mInfo.fontpath.empty() )
		return false;

	desc = FontDesc{};
	desc.family = mInfo.family.empty() ? getName() : mInfo.family;
	desc.path = mInfo.fontpath + mInfo.filename;
	desc.faceIndex = getFaceIndex();
	desc.weight = isBold() || isBoldItalic() ? FontWeight::Bold : FontWeight::Normal;
	desc.italic = isItalic() || isBoldItalic();
	desc.monospace = isIdentifiedAsMonospace();
	return !desc.family.empty() && !desc.path.empty();
}

std::string FontTrueType::filePathOf( const Font* font ) {
	FontDesc desc;
	if ( !font || font->getType() != FontType::TTF ||
		 !static_cast<const FontTrueType*>( font )->getFontDesc( desc ) ) {
		return {};
	}
	return FileSystem::getRealPath( desc.path );
}

bool FontTrueType::setVariableFontWeight( FontWeight weight ) {
	if ( !loaded() || !mFace || !mLibrary )
		return false;

	FT_Face face = static_cast<FT_Face>( mFace );
	FT_MM_Var* mmVar = nullptr;
	if ( FT_Get_MM_Var( face, &mmVar ) != 0 || !mmVar )
		return false;

	std::vector<FT_Fixed> coords( mmVar->num_axis );
	bool hasWeightAxis = false;
	for ( FT_UInt i = 0; i < mmVar->num_axis; i++ ) {
		const FT_Var_Axis& axis = mmVar->axis[i];
		coords[i] = axis.def;
		if ( axis.tag == FT_MAKE_TAG( 'w', 'g', 'h', 't' ) ) {
			FT_Fixed requested = static_cast<FT_Fixed>(
				static_cast<Float>( static_cast<Uint16>( weight ) ) * 65536.f );
			if ( requested < axis.minimum )
				requested = axis.minimum;
			else if ( requested > axis.maximum )
				requested = axis.maximum;
			coords[i] = requested;
			hasWeightAxis = true;
		}
	}

	bool applied =
		hasWeightAxis && FT_Set_Var_Design_Coordinates( face, mmVar->num_axis, coords.data() ) == 0;
	FT_Done_MM_Var( static_cast<FT_Library>( mLibrary ), mmVar );

	if ( !applied )
		return false;

	mIsBold = weight >= FontWeight::SemiBold;
	mPages.clear();
	mKeyCache.clear();
	mKerningCache.clear();
	mKerningGlyphCache.clear();
	mAsciiMetrics.clear();
	mGlyphAdvanceCache.clear();
#ifdef EE_TEXT_SHAPER_ENABLED
	if ( mHBFont )
		hb_ft_font_changed( static_cast<hb_font_t*>( mHBFont ) );
#endif
	updateMonospaceState();
	return true;
}

void FontTrueType::updateFontInternalId() {
	auto fontInternalId = fontsInternalIds.find( mInfo.family );
	if ( fontsInternalIds.end() == fontInternalId ) {
		mFontInternalId = ++fontInternalIdCounter;
		fontsInternalIds[mInfo.family] = mFontInternalId;
	} else {
		mFontInternalId = fontInternalId->second;
	}
}

bool FontTrueType::hasGlyph( Uint32 codePoint ) const {
	return getGlyphIndex( codePoint ) != 0;
}

Uint32 FontTrueType::getGlyphIndex( const Uint32& codePoint ) const {
	Uint32 index;
	auto indexIter = mCodePointIndexCache.find( codePoint );
	if ( mCodePointIndexCache.end() != indexIter ) {
		index = indexIter->second;
	} else {
		index = FT_Get_Char_Index( static_cast<FT_Face>( mFace ), codePoint );
		mCodePointIndexCache[codePoint] = index;
	}
	return index;
}

Glyph FontTrueType::getGlyph( Uint32 codePoint, unsigned int characterSize, bool bold, bool italic,
							  Float outlineThickness ) const {
	Uint32 idx = 0;
	if ( mEnableEmojiFallback && !mIsColorEmojiFont && !mHasSvgGlyphs && !mHasColrGlyphs &&
		 !mIsEmojiFont && Font::isEmojiCodePoint( codePoint ) ) {
		if ( mFontService && !mIsColorEmojiFont && mFontService->getColorEmojiFont() != nullptr &&
			 mFontService->getColorEmojiFont()->getType() == FontType::TTF ) {

			FontTrueType* fontEmoji =
				static_cast<FontTrueType*>( mFontService->getColorEmojiFont() );
			if ( ( idx = fontEmoji->getGlyphIndex( codePoint ) ) ) {
				if ( mIsMonospace && mEnableDynamicMonospace ) {
					mIsMonospaceComplete = false;
					mUsingFallback = true;
				}
				return fontEmoji->getGlyphByIndex( idx, characterSize, bold, italic,
												   outlineThickness, getPage( characterSize ) );
			}
		} else if ( mFontService && !mIsEmojiFont && mFontService->getEmojiFont() != nullptr &&
					mFontService->getEmojiFont()->getType() == FontType::TTF ) {

			FontTrueType* fontEmoji = static_cast<FontTrueType*>( mFontService->getEmojiFont() );
			if ( ( idx = fontEmoji->getGlyphIndex( codePoint ) ) ) {
				if ( mIsMonospace && mEnableDynamicMonospace ) {
					mIsMonospaceComplete = false;
					mUsingFallback = true;
				}
				return fontEmoji->getGlyphByIndex( idx, characterSize, bold, italic,
												   outlineThickness, getPage( characterSize ) );
			}
		}
	}

	if ( bold && italic && mFontBoldItalic &&
		 ( idx = mFontBoldItalic->getGlyphIndex( codePoint ) ) ) {
		return mFontBoldItalic->getGlyphByIndex( idx, characterSize, true, true, outlineThickness,
												 getPage( characterSize ) );
	}

	if ( bold && !italic && mFontBold && ( idx = mFontBold->getGlyphIndex( codePoint ) ) ) {
		return mFontBold->getGlyphByIndex( idx, characterSize, true, false, outlineThickness,
										   getPage( characterSize ) );
	}

	if ( italic && !bold && mFontItalic && ( idx = mFontItalic->getGlyphIndex( codePoint ) ) ) {
		return mFontItalic->getGlyphByIndex( idx, characterSize, false, true, outlineThickness,
											 getPage( characterSize ) );
	}

	idx = getGlyphIndex( codePoint );
	if ( 0 == idx && mEnableFallbackFont && mFontService && mFontService->hasFallbackFonts() ) {
		for ( const FontPtr& fallbackFontHandle : mFontService->getFallbackFonts() ) {
			Font* fallbackFontPtr = fallbackFontHandle.get();
			if ( fallbackFontPtr->getType() != FontType::TTF )
				continue;
			FontTrueType* fallbackFont = static_cast<FontTrueType*>( fallbackFontPtr );
			if ( ( idx = fallbackFont->getGlyphIndex( codePoint ) ) ) {
				if ( mIsMonospace && mEnableDynamicMonospace ) {
					mIsMonospaceComplete = false;
					mUsingFallback = true;
				}
				return fallbackFont->getGlyphByIndex( idx, characterSize, bold, italic,
													  outlineThickness, getPage( characterSize ) );
			}
		}
	}

	if ( 0 == idx && mEnableSystemFallback && SystemFontResolver::isEnabled() ) {
		FontDesc fallbackDesc = SystemFontResolver::instance()->getFallbackForCodepoint(
			codePoint, FontWeight::Normal, false );
		if ( !fallbackDesc.path.empty() ) {
			FontTrueType* systemFallback =
				mFontService ? mFontService->getOrLoadSystemFallbackFont( fallbackDesc ) : nullptr;
			if ( systemFallback && ( idx = systemFallback->getGlyphIndex( codePoint ) ) ) {
				if ( mIsMonospace && mEnableDynamicMonospace ) {
					mIsMonospaceComplete = false;
					mUsingFallback = true;
				}
				return systemFallback->getGlyphByIndex(
					idx, characterSize, bold, italic, outlineThickness, getPage( characterSize ) );
			}
		}
	}

	return getGlyphByIndex( idx, characterSize, bold, italic, outlineThickness );
}

Glyph FontTrueType::getGlyph( Uint32 codePoint, unsigned int characterSize, bool bold, bool italic,
							  Float outlineThickness, Page& page ) const {
	Uint32 index = getGlyphIndex( codePoint );
	return getGlyphByIndex( index, characterSize, bold, italic, outlineThickness, page );
}

Glyph FontTrueType::getGlyphByIndex( Uint32 index, unsigned int characterSize, bool bold,
									 bool italic, Float outlineThickness, Page& page ) const {
	eeASSERT( Engine::isMainThread() );

	// Get the page corresponding to the character size
	GlyphTable& glyphs = page.glyphs;

	// Build the key by combining the code point, bold flag, and outline thickness
	Uint64 key = getIndexKey( mFontInternalId, index, bold, italic, outlineThickness );

	// Search the glyph into the cache
	GlyphTable::const_iterator it = glyphs.find( key );
	if ( it != glyphs.end() ) {
		// Found: just return it
		return it->second;
	} else {
		// Not found: we have to load it
		Glyph glyph =
			loadGlyphByIndex( index, characterSize, bold, italic, outlineThickness, page );

		return glyphs.emplace( key, glyph ).first->second;
	}
}

Glyph FontTrueType::getGlyphByIndex( Uint32 index, unsigned int characterSize, bool bold,
									 bool italic, Float outlineThickness ) const {
	return getGlyphByIndex( index, characterSize, bold, italic, outlineThickness,
							getPage( characterSize ) );
}

GlyphDrawable* FontTrueType::getGlyphDrawable( Uint32 codePoint, unsigned int characterSize,
											   bool bold, bool italic,
											   Float outlineThickness ) const {
	Page& page = getPage( characterSize );
	GlyphDrawableTable& drawables = page.drawables;

	Uint32 glyphIndex = 0;
	Uint32 fontInternalId = mFontInternalId;

	Uint64 codePointKey = getCodePointKey( codePoint, bold, italic, outlineThickness );
	auto cache = mKeyCache.find( codePointKey );
	bool isItalic = false;

	if ( cache != mKeyCache.end() ) {
		fontInternalId = std::get<0>( cache->second );
		glyphIndex = std::get<1>( cache->second );
		isItalic = std::get<2>( cache->second );
	} else {
		Uint32 tGlyphIndex = 0;

		if ( mEnableEmojiFallback && Font::isEmojiCodePoint( codePoint ) && !mIsColorEmojiFont &&
			 !mIsEmojiFont ) {
			if ( mFontService && !mIsColorEmojiFont &&
				 mFontService->getColorEmojiFont() != nullptr &&
				 mFontService->getColorEmojiFont()->getType() == FontType::TTF ) {
				FontTrueType* fontEmoji =
					static_cast<FontTrueType*>( mFontService->getColorEmojiFont() );
				tGlyphIndex = fontEmoji->getGlyphIndex( codePoint );
				if ( 0 != tGlyphIndex ) {
					glyphIndex = tGlyphIndex;
					fontInternalId = fontEmoji->getFontInternalId();
				} else {
					glyphIndex = getGlyphIndex( codePoint );
				}
			} else if ( mFontService && !mIsEmojiFont && mFontService->getEmojiFont() != nullptr &&
						mFontService->getEmojiFont()->getType() == FontType::TTF ) {
				FontTrueType* fontEmoji =
					static_cast<FontTrueType*>( mFontService->getEmojiFont() );
				tGlyphIndex = fontEmoji->getGlyphIndex( codePoint );
				if ( 0 != tGlyphIndex ) {
					glyphIndex = tGlyphIndex;
					fontInternalId = fontEmoji->getFontInternalId();
				} else {
					glyphIndex = getGlyphIndex( codePoint );
				}
			} else {
				glyphIndex = getGlyphIndex( codePoint );
			}
		} else {
			glyphIndex = getGlyphIndex( codePoint );
		}

		if ( bold && italic && mFontBoldItalic &&
			 ( tGlyphIndex = mFontBoldItalic->getGlyphIndex( codePoint ) ) ) {
			glyphIndex = tGlyphIndex;
			fontInternalId = mFontBoldItalic->getFontInternalId();
			isItalic = true;
		}

		if ( bold && !italic && mFontBold &&
			 ( tGlyphIndex = mFontBold->getGlyphIndex( codePoint ) ) ) {
			glyphIndex = tGlyphIndex;
			fontInternalId = mFontBold->getFontInternalId();
		}

		if ( italic && !bold && mFontItalic &&
			 ( tGlyphIndex = mFontItalic->getGlyphIndex( codePoint ) ) ) {
			glyphIndex = tGlyphIndex;
			fontInternalId = mFontItalic->getFontInternalId();
			isItalic = true;
		}

		if ( 0 == glyphIndex && mEnableFallbackFont && mFontService &&
			 mFontService->hasFallbackFonts() ) {
			for ( const FontPtr& fontFallbackHandle : mFontService->getFallbackFonts() ) {
				Font* fontFallbackPtr = fontFallbackHandle.get();
				if ( fontFallbackPtr->getType() != FontType::TTF )
					continue;
				FontTrueType* fontFallback = static_cast<FontTrueType*>( fontFallbackPtr );
				tGlyphIndex = fontFallback->getGlyphIndex( codePoint );
				if ( 0 != tGlyphIndex ) {
					glyphIndex = tGlyphIndex;
					fontInternalId = fontFallback->getFontInternalId();
					if ( mIsMonospace && mEnableDynamicMonospace ) {
						mIsMonospaceComplete = false;
						mUsingFallback = true;
					}
					break;
				}
			}
			if ( 0 == glyphIndex )
				glyphIndex = getGlyphIndex( codePoint );
		}

		if ( 0 == glyphIndex && mEnableSystemFallback && SystemFontResolver::isEnabled() ) {
			FontDesc fallbackDesc = SystemFontResolver::instance()->getFallbackForCodepoint(
				codePoint, FontWeight::Normal, false );
			if ( !fallbackDesc.path.empty() ) {
				FontTrueType* systemFallback =
					mFontService ? mFontService->getOrLoadSystemFallbackFont( fallbackDesc )
								 : nullptr;
				if ( systemFallback &&
					 ( tGlyphIndex = systemFallback->getGlyphIndex( codePoint ) ) ) {
					glyphIndex = tGlyphIndex;
					fontInternalId = systemFallback->getFontInternalId();
					if ( mIsMonospace && mEnableDynamicMonospace ) {
						mIsMonospaceComplete = false;
						mUsingFallback = true;
					}
				}
			}
			if ( 0 == glyphIndex )
				glyphIndex = getGlyphIndex( codePoint );
		}

		mKeyCache[codePointKey] = { fontInternalId, glyphIndex, isItalic };
	}

	Uint64 key = getIndexKey( fontInternalId, glyphIndex, bold, italic, outlineThickness );

	auto it = drawables.find( key );
	if ( it != drawables.end() ) {
		return it->second;
	} else {
		auto glyph = getGlyph( codePoint, characterSize, bold, italic, outlineThickness );
		GlyphDrawable* region = GlyphDrawable::New(
			page.texture, glyph.textureRect, glyph.size,
			String::format( "%s_%d_%u", mFontName.c_str(), characterSize, glyphIndex ) );

		region->setGlyphOffset(
			{ glyph.bounds.Left - outlineThickness,
			  getGlyphTopOffset( characterSize ) + glyph.bounds.Top - outlineThickness } );
		region->setAdvance( glyph.advance );
		region->setIsItalic( isItalic );
		region->setGlyphRenderMode( glyph.renderMode );

		drawables[key] = region;
		return region;
	}
	return nullptr;
}

GlyphDrawable* FontTrueType::getGlyphDrawableFromGlyphIndex( Uint32 glyphIndex,
															 unsigned int characterSize, bool bold,
															 bool italic, Float outlineThickness,
															 Page& page ) const {
	GlyphDrawableTable& drawables = page.drawables;
	Uint64 key = getIndexKey( mFontInternalId, glyphIndex, bold, italic, outlineThickness );

	auto it = drawables.find( key );
	if ( it != drawables.end() ) {
		return it->second;
	} else {
		auto glyph =
			getGlyphByIndex( glyphIndex, characterSize, bold, italic, outlineThickness, page );
		GlyphDrawable* region = GlyphDrawable::New(
			page.texture, glyph.textureRect, glyph.size,
			String::format( "%s_%d_%u", mFontName.c_str(), characterSize, glyphIndex ) );

		region->setGlyphOffset(
			{ glyph.bounds.Left - outlineThickness,
			  getGlyphTopOffset( characterSize ) + glyph.bounds.Top - outlineThickness } );
		region->setAdvance( glyph.advance );
		region->setIsItalic( italic );
		region->setGlyphRenderMode( glyph.renderMode );

		drawables[key] = region;
		return region;
	}
	return nullptr;
}

GlyphDrawable* FontTrueType::getGlyphDrawableFromGlyphIndex( Uint32 glyphIndex,
															 unsigned int characterSize, bool bold,
															 bool italic,
															 Float outlineThickness ) const {
	return getGlyphDrawableFromGlyphIndex( glyphIndex, characterSize, bold, italic,
										   outlineThickness, getPage( characterSize ) );
}

/* Codepoints a shaping run hides when the font has no glyph for them. */
static bool isClusterJoiner( String::StringBaseType codepoint ) {
	return codepoint == 0x200C || codepoint == 0x200D ||
		   ( codepoint >= 0xFE00 && codepoint <= 0xFE0F ) ||
		   ( codepoint >= 0xE0100 && codepoint <= 0xE01EF );
}

static bool isEmojiSequence( String::View cluster ) {
	if ( cluster.size() < 2 || !String::hasEmojiProperty( cluster[0] ) )
		return false;
	bool emoji = false;
	for ( std::size_t i = 1; i < cluster.size(); ++i ) {
		const auto codepoint = cluster[i];
		if ( codepoint == 0xFE0E )
			return false; /* Text presentation. */
		if ( codepoint == 0xFE0F || codepoint == 0x20E3 || codepoint == 0x200D ||
			 ( codepoint >= 0x1F3FB && codepoint <= 0x1F3FF ) ||
			 ( codepoint >= 0x1F1E6 && codepoint <= 0x1F1FF ) ||
			 ( codepoint >= 0xE0020 && codepoint <= 0xE007F ) )
			emoji = true;
	}
	return emoji;
}

static bool coversCluster( const FontTrueType* font, String::View cluster ) {
	for ( const auto codepoint : cluster ) {
		if ( !isClusterJoiner( codepoint ) && font->getGlyphIndex( codepoint ) == 0 )
			return false;
	}
	return true;
}

static inline const FontTrueType* asTrueType( const Font* font ) {
	return font && font->getType() == FontType::TTF ? static_cast<const FontTrueType*>( font )
													: nullptr;
}

Font* FontTrueType::getClusterFont( String::View cluster, unsigned int characterSize, bool bold,
									bool italic, Float outlineThickness ) const {
	if ( cluster.empty() )
		return nullptr;
	Font* base = getGlyph( cluster[0], characterSize, bold, italic, outlineThickness ).font;
	if ( cluster.size() == 1 )
		return base;
	/* Variation selector 15 asks for text presentation, which emoji fallback would override. */
	if ( cluster.find( 0xFE0E ) != String::View::npos && coversCluster( this, cluster ) )
		return const_cast<FontTrueType*>( this );
	/* The same fallback policies as getGlyph(). */
	if ( mEnableEmojiFallback && !mIsColorEmojiFont && !mHasSvgGlyphs && !mHasColrGlyphs &&
		 !mIsEmojiFont && mFontService && isEmojiSequence( cluster ) ) {
		for ( Font* emoji : { mFontService->getColorEmojiFont(), mFontService->getEmojiFont() } ) {
			if ( const FontTrueType* font = asTrueType( emoji );
				 font && coversCluster( font, cluster ) )
				return emoji;
		}
	}
	if ( const FontTrueType* font = asTrueType( base ); !font || coversCluster( font, cluster ) )
		return base;
	if ( coversCluster( this, cluster ) )
		return const_cast<FontTrueType*>( this );
	if ( mEnableFallbackFont && mFontService ) {
		for ( const FontPtr& fallback : mFontService->getFallbackFonts() ) {
			if ( const FontTrueType* font = asTrueType( fallback.get() );
				 font && coversCluster( font, cluster ) )
				return fallback.get();
		}
	}
	return base;
}

GlyphDrawable* FontTrueType::getShapedGlyphDrawable( const ShapedGlyph& glyph,
													 unsigned int characterSize, bool bold,
													 bool italic, Float outlineThickness ) const {
	const FontTrueType* font = glyph.font ? glyph.font : this;
	return font->getGlyphDrawableFromGlyphIndex( glyph.glyphIndex, characterSize, bold, italic,
												 outlineThickness, getPage( characterSize ) );
}

Float FontTrueType::getKerning( Uint32 first, Uint32 second, unsigned int characterSize, bool bold,
								bool italic, Float outlineThickness ) const {
	// Special case where first or second is 0 (null character)
	if ( first == 0 || second == 0 || isMonospace() )
		return 0.f;

	Uint64 key = getKerningKey( first, second, characterSize, bold, italic, outlineThickness );
	auto it = mKerningCache.find( key );
	if ( it != mKerningCache.end() ) {
		return it->second;
	}

	Float kerningVal = 0.f;
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		auto glyph1 = getGlyph( first, characterSize, bold, italic, outlineThickness );
		auto glyph2 = getGlyph( second, characterSize, bold, italic, outlineThickness );

		if ( glyph1.font == glyph2.font ) {
			// Convert the characters to indices
			FT_UInt index1 = getGlyphIndex( first );
			FT_UInt index2 = getGlyphIndex( second );

			// Get the kerning vector
			FT_Vector kerning;
			kerning.x = kerning.y = 0;
			if ( FT_HAS_KERNING( face ) )
				FT_Get_Kerning( face, index1, index2, FT_KERNING_UNFITTED, &kerning );

			// X advance is already in pixels for bitmap fonts
			if ( !FT_IS_SCALABLE( face ) ) {
				kerningVal = static_cast<Float>( kerning.x );
			} else {
				auto firstRsbDelta = static_cast<Float>( glyph1.rsbDelta );
				auto secondLsbDelta = static_cast<Float>( glyph2.lsbDelta );
				kerningVal = std::floor(
					( secondLsbDelta - firstRsbDelta + static_cast<float>( kerning.x ) + 32 ) /
					static_cast<float>( 1 << 6 ) );
			}
		}
	}

	mKerningCache[key] = kerningVal;
	return kerningVal;
}

Float FontTrueType::getKerningFromGlyphIndex( Uint32 index1, Uint32 index2,
											  unsigned int characterSize, bool bold, bool italic,
											  Float outlineThickness ) const {
	// Special case where first or second is 0 (null character)
	if ( index1 == 0 || index2 == 0 || isMonospace() )
		return 0.f;

	Uint64 key = getKerningKey( index1, index2, characterSize, bold, italic, outlineThickness );
	auto it = mKerningGlyphCache.find( key );
	if ( it != mKerningGlyphCache.end() ) {
		return it->second;
	}

	Float kerningVal = 0.f;
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		// Retrieve position compensation deltas generated by FT_LOAD_FORCE_AUTOHINT flag
		auto firstRsbDelta = static_cast<float>(
			getGlyphByIndex( index1, characterSize, bold, italic, outlineThickness ).rsbDelta );
		auto secondLsbDelta = static_cast<float>(
			getGlyphByIndex( index2, characterSize, bold, italic, outlineThickness ).lsbDelta );

		// Get the kerning vector
		FT_Vector kerning;
		kerning.x = kerning.y = 0;
		if ( FT_HAS_KERNING( face ) )
			FT_Get_Kerning( face, index1, index2, FT_KERNING_UNFITTED, &kerning );

		// X advance is already in pixels for bitmap fonts
		if ( !FT_IS_SCALABLE( face ) ) {
			kerningVal = static_cast<Float>( kerning.x );
		} else {
			// Get the X advance
			kerningVal = std::floor(
				( secondLsbDelta - firstRsbDelta + static_cast<float>( kerning.x ) + 32 ) /
				static_cast<float>( 1 << 6 ) );
		}
	}

	mKerningGlyphCache[key] = kerningVal;
	return kerningVal;
}

Float FontTrueType::getLineSpacing( unsigned int characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		return static_cast<Float>( face->size->metrics.height ) / static_cast<Float>( 1 << 6 );
	} else {
		return 0.f;
	}
}

Float FontTrueType::getGlyphTopOffset( unsigned int characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );
	return FT_IS_SCALABLE( face ) || mIsColorEmojiFont ? characterSize : getAscent( characterSize );
}

Float FontTrueType::getAscent( unsigned int characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		if ( !FT_IS_SCALABLE( face ) )
			return static_cast<Float>( face->size->metrics.ascender ) /
				   static_cast<Float>( 1 << 6 );

		return static_cast<Float>( FT_MulFix( face->ascender, face->size->metrics.y_scale ) ) /
			   static_cast<Float>( 1 << 6 );
	} else {
		return 0.f;
	}
}

Float FontTrueType::getDescent( unsigned int characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		if ( !FT_IS_SCALABLE( face ) )
			return static_cast<Float>( face->size->metrics.descender ) /
				   static_cast<Float>( 1 << 6 );

		return static_cast<Float>( FT_MulFix( -face->descender, face->size->metrics.y_scale ) ) /
			   static_cast<Float>( 1 << 6 );
	} else {
		return 0.f;
	}
}

#define FT_FLOOR( X ) ( ( X & -64 ) / 64 )
#define FT_CEIL( X ) ( ( ( X + 63 ) & -64 ) / 64 )

Uint32 FontTrueType::getFontHeight( const Uint32& characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		if ( FT_IS_SCALABLE( face ) ) {
			FT_Fixed scale = face->size->metrics.y_scale;

			int ascent = ( FT_CEIL( FT_MulFix( face->ascender, scale ) ) );
			int descent = ( FT_CEIL( FT_MulFix( face->descender, scale ) ) );
			int height = ( ascent - descent + 1 );
			return height;
		} else {
			return static_cast<Float>( (Float)face->size->metrics.height ) /
				   static_cast<Float>( 1 << 6 );
		}
	} else {
		return 0.f;
	}
}

Float FontTrueType::getUnderlinePosition( unsigned int characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		// Return a fixed position if font is a bitmap font
		if ( !FT_IS_SCALABLE( face ) )
			return -1; // getGlyphTopOffset( characterSize ) / 10.f;

		return -static_cast<Float>(
				   FT_MulFix( face->underline_position, face->size->metrics.y_scale ) ) /
			   static_cast<Float>( 1 << 6 );
	} else {
		return 0.f;
	}
}

Float FontTrueType::getUnderlineThickness( unsigned int characterSize ) const {
	FT_Face face = static_cast<FT_Face>( mFace );

	if ( face && setCurrentSize( characterSize ) ) {
		// Return a fixed thickness if font is a bitmap font
		if ( !FT_IS_SCALABLE( face ) )
			return getGlyphTopOffset( characterSize ) / 14.f;

		return static_cast<Float>(
				   FT_MulFix( face->underline_thickness, face->size->metrics.y_scale ) ) /
			   static_cast<Float>( 1 << 6 );
	} else {
		return 0.f;
	}
}

const TexturePtr& FontTrueType::getTexture( unsigned int characterSize ) const {
	return getPage( characterSize ).texture;
}

bool FontTrueType::loaded() const {
	return NULL != mFace;
}

FontService* FontTrueType::getFontService() const {
	return mFontService;
}

void FontTrueType::cleanup() {
	sendEvent( Event::Unload );

	if ( mFontService && mFontService->getColorEmojiFont() == this )
		mFontService->setColorEmojiFont( nullptr );

	mCallbacks.clear();
	mNumCallBacks = 0;

#ifdef EE_TEXT_SHAPER_ENABLED
	if ( mHBFont )
		hb_font_destroy( (hb_font_t*)mHBFont );
#endif

	// Destroy the stroker
	if ( mStroker )
		FT_Stroker_Done( static_cast<FT_Stroker>( mStroker ) );

	// Destroy the font face
	if ( mFace )
		FT_Done_Face( static_cast<FT_Face>( mFace ) );

	// Destroy the stream rec instance, if any (must be done after FT_Done_Face!)
	if ( mStreamRec )
		delete static_cast<FT_StreamRec*>( mStreamRec );

	// Close the library
	if ( mLibrary )
		FT_Done_FreeType( static_cast<FT_Library>( mLibrary ) );

	// Reset members
	mLibrary = NULL;
	mFace = NULL;
	mStroker = NULL;
	mHBFont = NULL;
	mStreamRec = NULL;
	mFaceIndex = 0;
	mInfo = Info();
	mFontInternalId = 0;
	mBoldAdvanceSameAsRegular = false;
	mIsColorEmojiFont = false;
	mIsEmojiFont = false;
	mHasSvgGlyphs = false;
	mHasColrGlyphs = false;
	mIsBitmapOnly = false;
	mIsMonospace = false;
	mIsMonospaceComplete = false;
	mUsingFallback = false;
	mEnableEmojiFallback = true;
	mEnableFallbackFont = true;
	mEnableSystemFallback = true;
	mEnableDynamicMonospace = false;
	mIsBold = false;
	mIsItalic = false;
	mMonospaceFlags = 0;
	mFontBold.reset();
	mFontItalic.reset();
	mFontBoldItalic.reset();
	mPages.clear();
	std::vector<Uint8>().swap( mPixelBuffer );
	mKerningCache.clear();
	mKerningGlyphCache.clear();
	mAsciiMetrics.clear();
	mGlyphAdvanceCache.clear();
	mCodePointIndexCache.clear();
	mKeyCache.clear();
	mClosestCharacterSize.clear();
}

static int fontSetLoadOptions( FontAntialiasing antialiasing, FontHinting hinting ) {
	int load_target =
		antialiasing == FontAntialiasing::None
			? FT_LOAD_TARGET_MONO
			: ( hinting == FontHinting::Slight ? FT_LOAD_TARGET_LIGHT : FT_LOAD_TARGET_NORMAL );
	int hint = hinting == FontHinting::None ? FT_LOAD_NO_HINTING : FT_LOAD_FORCE_AUTOHINT;
	return load_target | hint;
}

// Tables of FontTrueType::AsciiMetrics, for each size and style of a proportional font:
// 0: none, everything is read from the hash maps.
// 1: advances, ~0.4 KB.
// 2: advances and kernings, ~9.4 KB.
#ifndef EE_FONT_ASCII_METRICS
#define EE_FONT_ASCII_METRICS 2
#endif

FontTrueType::AsciiMetrics::AsciiMetrics( const FontTrueType& font, unsigned int characterSize,
										  bool bold, bool italic ) :
	mFont( font ), mCharacterSize( characterSize ), mBold( bold ), mItalic( italic ) {
	mAdvances.fill( Unknown );
#if EE_FONT_ASCII_METRICS >= 2
	mKernings.reset( new Int8[Count * Count] );
	std::fill_n( mKernings.get(), Count * Count, UnknownKerning );
#endif
}

bool FontTrueType::AsciiMetrics::canStore( Uint32 codePoint ) const {
	// The glyphs of other fonts, for emojis or for what this one lacks, can change without this
	// font knowing it.
	return !Font::isEmojiCodePoint( codePoint ) && mFont.getGlyphIndex( codePoint ) != 0;
}

Float FontTrueType::AsciiMetrics::loadAdvance( Uint32 codePoint ) {
	const Float advance = mFont.getGlyph( codePoint, mCharacterSize, mBold, mItalic, 0.f ).advance;
	if ( canStore( codePoint ) )
		mAdvances[codePoint - First] = advance;
	return advance;
}

Float FontTrueType::AsciiMetrics::loadKerning( Uint32 first, Uint32 second ) {
	const Float kerning = mFont.getKerning( first, second, mCharacterSize, mBold, mItalic, 0.f );
	if ( mKernings && kerning > UnknownKerning && kerning <= 127.f &&
		 kerning == std::trunc( kerning ) && canStore( first ) && canStore( second ) )
		mKernings[( first - First ) * Count + second - First] = static_cast<Int8>( kerning );
	return kerning;
}

FontTrueType::AsciiMetrics* FontTrueType::getAsciiMetrics( unsigned int characterSize, bool bold,
														   bool italic,
														   Float outlineThickness ) const {
	if ( EE_FONT_ASCII_METRICS == 0 || outlineThickness != 0.f || isMonospace() )
		return nullptr;
	auto& metrics = mAsciiMetrics[( characterSize << 2 ) | ( bold ? 2 : 0 ) | ( italic ? 1 : 0 )];
	if ( !metrics )
		metrics.reset( new AsciiMetrics( *this, characterSize, bold, italic ) );
	return metrics.get();
}

Float FontTrueType::getGlyphAdvance( Uint32 codePoint, unsigned int characterSize, bool bold,
									 bool italic, Float outlineThickness ) const {
	Uint32 index = 0;
	if ( mEnableEmojiFallback && !mIsColorEmojiFont && !mHasSvgGlyphs && !mHasColrGlyphs &&
		 !mIsEmojiFont && mFontService && Font::isEmojiCodePoint( codePoint ) ) {
		Font* emojiFont = mFontService->getColorEmojiFont();
		if ( !emojiFont )
			emojiFont = mFontService->getEmojiFont();
		if ( emojiFont && emojiFont->getType() == FontType::TTF ) {
			auto emojiTrueType = static_cast<FontTrueType*>( emojiFont );
			if ( emojiTrueType->getGlyphIndex( codePoint ) )
				return emojiTrueType->getGlyphAdvance( codePoint, characterSize, bold, italic,
													   outlineThickness );
		}
	}

	if ( bold && italic ) {
		if ( mFontBoldItalic && ( index = mFontBoldItalic->getGlyphIndex( codePoint ) ) )
			return mFontBoldItalic->getGlyphAdvance( codePoint, characterSize, true, true,
													 outlineThickness );
	} else if ( bold ) {
		if ( mFontBold && ( index = mFontBold->getGlyphIndex( codePoint ) ) )
			return mFontBold->getGlyphAdvance( codePoint, characterSize, true, false,
											   outlineThickness );
	} else if ( italic ) {
		if ( mFontItalic && ( index = mFontItalic->getGlyphIndex( codePoint ) ) )
			return mFontItalic->getGlyphAdvance( codePoint, characterSize, false, true,
												 outlineThickness );
	}

	const FontTrueType* advanceFont = this;
	index = getGlyphIndex( codePoint );
	if ( index == 0 && mEnableFallbackFont && mFontService && mFontService->hasFallbackFonts() ) {
		for ( const FontPtr& fallbackHandle : mFontService->getFallbackFonts() ) {
			if ( !fallbackHandle || fallbackHandle->getType() != FontType::TTF )
				continue;
			auto fallbackFont = static_cast<FontTrueType*>( fallbackHandle.get() );
			if ( ( index = fallbackFont->getGlyphIndex( codePoint ) ) ) {
				advanceFont = fallbackFont;
				break;
			}
		}
	}
	if ( index == 0 && mEnableSystemFallback && mFontService && SystemFontResolver::isEnabled() ) {
		FontDesc fallbackDesc = SystemFontResolver::instance()->getFallbackForCodepoint(
			codePoint, FontWeight::Normal, false );
		FontTrueType* fallbackFont =
			fallbackDesc.path.empty() ? nullptr
									  : mFontService->getOrLoadSystemFallbackFont( fallbackDesc );
		if ( fallbackFont && ( index = fallbackFont->getGlyphIndex( codePoint ) ) )
			advanceFont = fallbackFont;
	}

	Uint64 key = getIndexKey( advanceFont->mFontInternalId, index, bold, italic, outlineThickness );
	auto& advances = advanceFont->mGlyphAdvanceCache[characterSize];
	auto advanceIt = advances.find( key );
	if ( advanceIt != advances.end() )
		return advanceIt->second;
	FT_Face face = static_cast<FT_Face>( advanceFont->mFace );
	if ( !face || !advanceFont->setCurrentSize( characterSize ) )
		return 0.f;
	FT_Int32 flags =
		fontSetLoadOptions( advanceFont->mAntialiasing, advanceFont->mHinting ) | FT_LOAD_COLOR;
	if ( FT_Load_Glyph( face, index, flags ) != 0 )
		return 0.f;

	Float advance =
		static_cast<Float>( face->glyph->metrics.horiAdvance ) / static_cast<Float>( 1 << 6 );
	if ( bold && !advanceFont->mIsBold && !advanceFont->mBoldAdvanceSameAsRegular )
		advance += 1.f;
	advances[key] = advance;
	return advance;
}

static constexpr FT_Render_Mode fontSetRenderOptions( FT_Library library,
													  FontAntialiasing antialiasing,
													  FontHinting hinting,
													  FT_Glyph_Format glyphFormat ) {
	if ( antialiasing == FontAntialiasing::None )
		return FT_RENDER_MODE_MONO;
	if ( glyphFormat == FT_GLYPH_FORMAT_SVG )
		return FT_RENDER_MODE_NORMAL;
	if ( antialiasing == FontAntialiasing::Subpixel ) {
		// The weights are in 1/256 units and must sum to at most 256: since FreeType 2.14.2 the
		// LCD filter adds them into each 8-bit subpixel without clamping, so a larger sum wraps
		// full coverage around to near zero.
		unsigned char weights[] = { 0x0F, 0x3C, 0x6A, 0x3C, 0x0F };
		switch ( hinting ) {
			case FontHinting::None:
				FT_Library_SetLcdFilter( library, FT_LCD_FILTER_NONE );
				break;
			case FontHinting::Slight:
			case FontHinting::Full:
				FT_Library_SetLcdFilterWeights( library, weights );
				break;
		}
		return FT_RENDER_MODE_LCD;
	} else {
		switch ( hinting ) {
			case FontHinting::None:
				return FT_RENDER_MODE_NORMAL;
				break;
			case FontHinting::Slight:
				return FT_RENDER_MODE_LIGHT;
				break;
			case FontHinting::Full:
				return FT_RENDER_MODE_LIGHT;
				break;
		}
	}
	return FT_RENDER_MODE_NORMAL;
}

Glyph FontTrueType::loadGlyphByIndex( Uint32 index, unsigned int characterSize, bool bold,
									  bool /*italic*/, Float outlineThickness, Page& page ) const {
	// The glyph to return
	Glyph glyph;

	// First, transform our ugly void* to a FT_Face
	FT_Face face = static_cast<FT_Face>( mFace );
	if ( !face ) {
		Log::error( "FT_Face failed for: codePoint %d characterSize: %d font %s", index,
					characterSize, mFontName.c_str() );
		return glyph;
	}

	// Set the character size
	if ( !setCurrentSize( characterSize ) ) {
		Log::error(
			"FontTrueType::setCurrentSize failed for: codePoint %d characterSize: %d font %s",
			index, characterSize, mFontName.c_str() );
		return glyph;
	}

	FT_Error err = 0;

	auto loadOptions = fontSetLoadOptions( mAntialiasing, mHinting );
	if ( mIsColorEmojiFont || mHasSvgGlyphs )
		loadOptions = FT_LOAD_TARGET_NORMAL;

	// Load the glyph corresponding to the code point
	FT_Int32 flags = loadOptions | FT_LOAD_COLOR;
	if ( outlineThickness != 0 && !mIsColorEmojiFont )
		flags |= FT_LOAD_NO_BITMAP;
	if ( ( err = FT_Load_Glyph( face, index, flags ) ) != 0 ) {
		Log::error( "FT_Load_Char failed for: codePoint %d characterSize: %d font: %s error: %d",
					index, characterSize, mFontName.c_str(), err );
		return glyph;
	}

	// Retrieve the glyph
	FT_Glyph glyphDesc;
	FT_GlyphSlot slot = face->glyph;
	if ( FT_Get_Glyph( slot, &glyphDesc ) != 0 ) {
		Log::error( "FT_Get_Glyph failed for: codePoint %d characterSize: %d font: %s", index,
					characterSize, mFontName.c_str() );
		return glyph;
	}

	// Apply bold and outline (there is no fallback for outline) if necessary -- first technique
	// using outline (highest quality)
	FT_Pos weight = 1 << 6;
	bool outline = ( glyphDesc->format == FT_GLYPH_FORMAT_OUTLINE );
	if ( outline ) {
		if ( bold && !mIsBold ) {
			FT_OutlineGlyph outlineGlyph = (FT_OutlineGlyph)glyphDesc;
			FT_Outline_EmboldenXY( &outlineGlyph->outline, 1 << 5, weight );
		}

		if ( outlineThickness != 0 && !mIsColorEmojiFont ) {
			FT_Stroker stroker = static_cast<FT_Stroker>( mStroker );

			FT_Stroker_Set(
				stroker, static_cast<FT_Fixed>( outlineThickness * static_cast<Float>( 1 << 6 ) ),
				FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0 );
			FT_Glyph_Stroke( &glyphDesc, stroker, true );
		}
	}

	FT_Render_Mode finalRenderMode = fontSetRenderOptions(
		static_cast<FT_Library>( mLibrary ), mAntialiasing, mHinting, glyphDesc->format );

	// Convert the glyph to a bitmap (i.e. rasterize it)
	if ( ( err = FT_Glyph_To_Bitmap( &glyphDesc, finalRenderMode, 0, 1 ) ) != 0 ) {
		Log::error( "FT_Glyph_To_Bitmap failed for: glyphIndex %d characterSize: %d font: %s "
					"error: %d",
					index, characterSize, mFontName.c_str(), err );
		FT_Done_Glyph( glyphDesc );
		return glyph;
	}

	if ( glyphDesc->format != FT_GLYPH_FORMAT_BITMAP ) {
		Log::error( "FT_Glyph_To_Bitmap produced non-bitmap glyph for: glyphIndex %d "
					"characterSize: %d font: %s",
					index, characterSize, mFontName.c_str() );
		FT_Done_Glyph( glyphDesc );
		return glyph;
	}

	FT_Bitmap& bitmap = reinterpret_cast<FT_BitmapGlyph>( glyphDesc )->bitmap;
	if ( bitmap.pixel_mode == FT_PIXEL_MODE_LCD ) {
		const bool programmableRenderer =
			GLi &&
			( ( GLi->version() == GLv_2 && GLi->shadersSupported() ) || GLi->version() == GLv_3 ||
			  GLi->version() == GLv_3CP || GLi->version() == GLv_ES2 );
		glyph.renderMode = programmableRenderer ? GlyphRenderMode::Subpixel : GlyphRenderMode::Mask;
	} else if ( bitmap.pixel_mode == FT_PIXEL_MODE_BGRA )
		glyph.renderMode = GlyphRenderMode::Color;

	// Apply bold if necessary -- fallback technique using bitmap (lower quality)
	if ( !outline ) {
		if ( bold && !mIsBold )
			FT_Bitmap_Embolden( static_cast<FT_Library>( mLibrary ), &bitmap, weight, weight );

		if ( outlineThickness != 0 && !mIsColorEmojiFont )
			Log::error( "Failed to outline glyph (no fallback available)" );
	}

	// Compute the glyph's advance offset
	glyph.advance = static_cast<Float>( slot->metrics.horiAdvance ) / static_cast<Float>( 1 << 6 );

	if ( bold && !mIsBold && !mBoldAdvanceSameAsRegular )
		glyph.advance += static_cast<Float>( weight ) / static_cast<Float>( 1 << 6 );

	glyph.lsbDelta = static_cast<int>( slot->lsb_delta );
	glyph.rsbDelta = static_cast<int>( slot->rsb_delta );
	glyph.font = (Font*)this;

	int width = bitmap.width;
	int height = bitmap.rows;

	if ( mAntialiasing == FontAntialiasing::Subpixel && bitmap.pixel_mode == FT_PIXEL_MODE_LCD )
		width /= 3;

	if ( ( width > 0 ) && ( height > 0 ) ) {
		int minimumPitch = width;
		if ( bitmap.pixel_mode == FT_PIXEL_MODE_MONO )
			minimumPitch = ( bitmap.width + 7 ) / 8;
		else if ( bitmap.pixel_mode == FT_PIXEL_MODE_BGRA )
			minimumPitch = bitmap.width * 4;
		else if ( bitmap.pixel_mode == FT_PIXEL_MODE_LCD )
			minimumPitch = bitmap.width;
		else if ( bitmap.pixel_mode != FT_PIXEL_MODE_GRAY ) {
			Log::error( "Unsupported glyph bitmap pixel mode: %d for glyphIndex %d "
						"characterSize: %d font: %s",
						bitmap.pixel_mode, index, characterSize, mFontName.c_str() );
			FT_Done_Glyph( glyphDesc );
			return glyph;
		}

		if ( bitmap.buffer == nullptr || eeabs( bitmap.pitch ) < minimumPitch ) {
			Log::error( "Invalid glyph bitmap buffer for glyphIndex %d characterSize: %d "
						"font: %s size: %dx%d pitch: %d mode: %d",
						index, characterSize, mFontName.c_str(), bitmap.width, bitmap.rows,
						bitmap.pitch, bitmap.pixel_mode );
			FT_Done_Glyph( glyphDesc );
			return glyph;
		}

		// Leave a small padding around characters, so that filtering doesn't
		// pollute them with pixels from neighbors
		const int padding = 2;

		Float scale = 1.f;
		int destWidth = width;
		int destHeight = height;

		if ( mIsColorEmojiFont ) {
			// Browsers scale emojis slightly larger than the EM size to match the visual weight
			// of the text's Ascender.
			// Noto Sans Ascent is ~1.07em. Applying 1.1x scaling results in ~1.18em,
			// which matches Chrome/Firefox rendering behavior for Noto Color Emoji.
			Float targetSize = ( page.font != this )
								   ? (Float)page.font->getAscent( characterSize ) * 1.1f
								   : (Float)characterSize;

			scale = eemin( 1.f, targetSize / height );
		} else if ( mIsEmojiFont ) {
			scale = eemin( 1.f, (Float)characterSize / height );
		}

		glyph.advance = eeceil( glyph.advance * scale );

		if ( scale >= 1.f ) {
			destWidth *= scale;
			destHeight *= scale;
			width += 2 * padding;
			height += 2 * padding;
		}

		destWidth += 2 * padding;
		destHeight += 2 * padding;

		// Compute the glyph's bounding box
		glyph.bounds.Left =
			static_cast<Float>( slot->metrics.horiBearingX ) / static_cast<Float>( 1 << 6 );
		glyph.bounds.Top =
			-static_cast<Float>( slot->metrics.horiBearingY ) / static_cast<Float>( 1 << 6 );
		glyph.bounds.Right =
			static_cast<Float>( slot->metrics.width ) / static_cast<Float>( 1 << 6 ) +
			outlineThickness * 2;
		glyph.bounds.Bottom =
			static_cast<Float>( slot->metrics.height ) / static_cast<Float>( 1 << 6 ) +
			outlineThickness * 2;
		if ( bitmap.pixel_mode == FT_PIXEL_MODE_LCD ) {
			const FT_BitmapGlyph bitmapGlyph = reinterpret_cast<FT_BitmapGlyph>( glyphDesc );
			// LCD filtering may shift the bitmap beyond the outline bearing. Keep the logical
			// dimensions expected by retained Text, but position the filtered ink from its actual
			// bitmap origin.
			glyph.bounds.Left = bitmapGlyph->left + outlineThickness;
			glyph.bounds.Top = -bitmapGlyph->top + outlineThickness;
		}

		// Resize the pixel buffer to the new size and fill it with transparent white pixels
		const Uint32 bufferSize = width * height * 4;
		mPixelBuffer.resize( bufferSize );

		Uint8* pixelPtr = &mPixelBuffer[0];
		Uint8* current = pixelPtr;
		Uint8* end = current + bufferSize;

		std::fill( (Uint32*)pixelPtr, (Uint32*)end,
				   bitmap.pixel_mode == FT_PIXEL_MODE_LCD ? 0x00000000 : 0x00FFFFFF );

		// Extract the glyph's pixels from the bitmap
		const Uint8* pixels = bitmap.buffer;
		if ( bitmap.pixel_mode == FT_PIXEL_MODE_MONO ) {
			// Pixels are 1 bit monochrome values
			for ( int y = padding; y < height - padding; ++y ) {
				for ( int x = padding; x < width - padding;
					  ++x ) // Extract the glyph's pixels from the bitmap
				{
					// The color channels remain white, just fill the alpha channel
					std::size_t index = x + y * width;
					mPixelBuffer[index * 4 + 3] = ( ( pixels[( x - padding ) / 8] ) &
													( 1 << ( 7 - ( ( x - padding ) % 8 ) ) ) )
													  ? 255
													  : 0;
				}
				pixels += bitmap.pitch;
			}
		} else if ( bitmap.pixel_mode == FT_PIXEL_MODE_BGRA ) {
			Image source( const_cast<Uint8*>( pixels ), bitmap.width, bitmap.rows, 4 );
			Image dest( &mPixelBuffer[0], width, height, 4 );
			source.avoidFreeImage( true );
			dest.avoidFreeImage( true );
			for ( size_t y = 0; y < bitmap.rows; ++y ) {
				for ( size_t x = 0; x < bitmap.width; ++x ) {
					Color col = source.getPixel( x, y );
					dest.setPixel( x, y, Color( col.b, col.g, col.r, col.a ) );
				}
			}

			if ( scale < 1.f ) {
				dest.scale( scale );
				dest.avoidFreeImage( true );
				pixelPtr = dest.getPixels();
				glyph.bounds.Left = glyph.bounds.Left * scale + outlineThickness;
				glyph.bounds.Right *= scale;
				glyph.bounds.Top = glyph.bounds.Top * scale + outlineThickness;
				glyph.bounds.Bottom *= scale;
				destWidth = dest.getWidth() + 2 * padding;
				destHeight = dest.getHeight() + 2 * padding;
			}
		} else if ( bitmap.pixel_mode == FT_PIXEL_MODE_LCD ) {
			if ( scale < 1.f ) {
				for ( int y = 0; y < height; ++y ) {
					for ( int x = 0; x < width; ++x ) {
						const std::size_t index = ( x + y * width ) * 4;
						const Uint8* px = &pixels[x * 3];
						mPixelBuffer[index + 0] =
							glyph.renderMode == GlyphRenderMode::Subpixel ? px[0] : 255;
						mPixelBuffer[index + 1] =
							glyph.renderMode == GlyphRenderMode::Subpixel ? px[1] : 255;
						mPixelBuffer[index + 2] =
							glyph.renderMode == GlyphRenderMode::Subpixel ? px[2] : 255;
						mPixelBuffer[index + 3] =
							(Uint8)( ( (int)px[0] + (int)px[1] + (int)px[2] ) / 3.f );
					}
					pixels += bitmap.pitch;
				}

				Image dest( &mPixelBuffer[0], width, height, 4 );
				dest.avoidFreeImage( true );
				dest.scale( scale );
				dest.avoidFreeImage( true );
				pixelPtr = dest.getPixels();
				glyph.bounds.Left *= scale;
				glyph.bounds.Right *= scale;
				glyph.bounds.Top *= scale;
				glyph.bounds.Bottom *= scale;
				destWidth = dest.getWidth() + 2 * padding;
				destHeight = dest.getHeight() + 2 * padding;
			} else {
				for ( int y = padding; y < height - padding; ++y ) {
					for ( int x = padding; x < width - padding; ++x ) {
						const std::size_t index = ( x + y * width ) * 4;
						const Uint8* px = &pixels[( x - padding ) * 3];
						mPixelBuffer[index + 0] =
							glyph.renderMode == GlyphRenderMode::Subpixel ? px[0] : 255;
						mPixelBuffer[index + 1] =
							glyph.renderMode == GlyphRenderMode::Subpixel ? px[1] : 255;
						mPixelBuffer[index + 2] =
							glyph.renderMode == GlyphRenderMode::Subpixel ? px[2] : 255;
						mPixelBuffer[index + 3] =
							(Uint8)( ( (int)px[0] + (int)px[1] + (int)px[2] ) / 3.f );
					}
					pixels += bitmap.pitch;
				}
			}
		} else {
			if ( scale < 1.f ) {
				// Pixels are 8 bits gray levels
				for ( int y = 0; y < height; ++y ) {
					for ( int x = 0; x < width; ++x ) {
						// The color channels remain white, just fill the alpha channel
						std::size_t index = x + y * width;
						mPixelBuffer[index * 4 + 3] = pixels[x];
					}
					pixels += bitmap.pitch;
				}

				Image dest( &mPixelBuffer[0], bitmap.width, bitmap.rows, 4 );
				dest.avoidFreeImage( true );
				dest.scale( scale );
				dest.avoidFreeImage( true );
				pixelPtr = dest.getPixels();
				glyph.bounds.Left = glyph.bounds.Left * scale;
				glyph.bounds.Right *= scale;
				glyph.bounds.Top = glyph.bounds.Top * scale;
				glyph.bounds.Bottom *= scale;
				destWidth = dest.getWidth() + 2 * padding;
				destHeight = dest.getHeight() + 2 * padding;
			} else {
				// Pixels are 8 bits gray levels
				for ( int y = padding; y < height - padding; ++y ) {
					for ( int x = padding; x < width - padding; ++x ) {
						// The color channels remain white, just fill the alpha channel
						std::size_t index = x + y * width;
						mPixelBuffer[index * 4 + 3] = pixels[x - padding];
					}
					pixels += bitmap.pitch;
				}
			}
		}

		// Find a good position for the new glyph into the texture
		glyph.textureRect = findGlyphRect( page, destWidth, destHeight );

		// Write the pixels to the texture
		unsigned int x = glyph.textureRect.Left;
		unsigned int y = glyph.textureRect.Top;
		unsigned int w = glyph.textureRect.Right;
		unsigned int h = glyph.textureRect.Bottom;

		if ( scale < 1.f ) {
			w = destWidth - 2 * padding;
			h = destHeight - 2 * padding;
			x += padding;
			y += padding;
		}

		// Make sure the texture data is positioned in the center
		// of the allocated texture rectangle
		glyph.textureRect.Left += padding;
		glyph.textureRect.Top += padding;
		glyph.textureRect.Right -= 2 * padding;
		glyph.textureRect.Bottom -= 2 * padding;

		glyph.size = { (Float)glyph.textureRect.Right, (Float)glyph.textureRect.Bottom };

		page.texture->update( pixelPtr, w, h, x, y );

		if ( scale < 1.f && pixelPtr != mPixelBuffer.data() )
			eeSAFE_DELETE_ARRAY( pixelPtr );
	}

	// Delete the FT glyph
	FT_Done_Glyph( glyphDesc );

	// Done :)
	return glyph;
}

Rect FontTrueType::findGlyphRect( Page& page, unsigned int width, unsigned int height ) const {
	// Find the line that fits well the glyph
	Row* row = NULL;
	Float bestRatio = 0;
	for ( std::vector<Row>::iterator it = page.rows.begin(); it != page.rows.end() && !row; ++it ) {
		Float ratio = static_cast<Float>( height ) / it->height;

		// Ignore rows that are either too small or too high
		if ( ( ratio < 0.7f ) || ( ratio > 1.f ) )
			continue;

		// Check if there's enough horizontal space left in the row
		if ( width > page.texture->getPixelsSize().x - it->width )
			continue;

		// Make sure that this new row is the best found so far
		if ( ratio < bestRatio )
			continue;

		// The current row passed all the tests: we can select it
		row = &*it;
		bestRatio = ratio;
	}

	// If we didn't find a matching row, create a new one (10% taller than the glyph)
	if ( !row ) {
		int rowHeight = height + height / 10;
		while ( ( page.nextRow + rowHeight >= (Uint32)page.texture->getPixelsSize().y ) ||
				( width >= (Uint32)page.texture->getPixelsSize().x ) ) {
			// Not enough space: resize the texture if possible
			unsigned int textureWidth = page.texture->getPixelsSize().x;
			unsigned int textureHeight = page.texture->getPixelsSize().y;
			if ( ( textureWidth * 2 <= Texture::getMaximumSize() ) &&
				 ( textureHeight * 2 <= Texture::getMaximumSize() ) ) {
				// Make the texture 2 times bigger
				Image newImage;
				newImage.create( textureWidth * 2, textureHeight * 2, 4 );
				newImage.copyImage( page.texture.get() );

				page.texture->replace( &newImage );
			} else {
				// Oops, we've reached the maximum texture size...
				Log::error(
					"Failed to add a new character to the font: the maximum texture size has "
					"been reached" );
				return Rect( 0, 0, 2, 2 );
			}
		}

		// We can now create the new row
		page.rows.push_back( Row( page.nextRow, rowHeight ) );
		page.nextRow += rowHeight;
		row = &page.rows.back();
	}

	// Find the glyph's rectangle on the selected row
	Rect rect( row->width, row->top, width, height );

	// Update the row information
	row->width += width;

	return rect;
}

bool FontTrueType::setCurrentSize( unsigned int characterSize ) const {
	// FT_Set_Pixel_Sizes is an expensive function, so we must call it
	// only when necessary to avoid killing performances

	FT_Face face = static_cast<FT_Face>( mFace );

	if ( !face || !face->size )
		return false;

	FT_UShort currentSize = face->size->metrics.x_ppem;

	if ( currentSize != characterSize ) {
		if ( mIsColorEmojiFont ) {
			int bestMatch = 0;
			int diff = eeabs( characterSize - face->available_sizes[0].width );
			for ( int i = 1; i < face->num_fixed_sizes; ++i ) {
				int ndiff = eeabs( characterSize - face->available_sizes[i].width );
				if ( ndiff < diff ) {
					bestMatch = i;
					diff = ndiff;
				}
			}
			characterSize = bestMatch;
		} else if ( mIsBitmapOnly ) {
			int bestMatch = face->available_sizes[0].height;
			int diff = eeabs( characterSize - face->available_sizes[0].height );
			for ( int i = 1; i < face->num_fixed_sizes; ++i ) {
				int ndiff = eeabs( characterSize - face->available_sizes[i].height );
				if ( ndiff < diff ) {
					bestMatch = face->available_sizes[i].height;
					diff = ndiff;
				}
			}
			characterSize = bestMatch;
		}

		FT_Error result = mIsColorEmojiFont ? FT_Select_Size( face, characterSize )
											: FT_Set_Pixel_Sizes( face, 0, characterSize );

		if ( result == FT_Err_Invalid_Pixel_Size ) {
			// In the case of bitmap fonts, resizing can
			// fail if the requested size is not available
			if ( !FT_IS_SCALABLE( face ) ) {
				auto it = mClosestCharacterSize.find( characterSize );

				if ( it == mClosestCharacterSize.end() ) {
					Log::warning( "Failed to set bitmap font size to %d", characterSize );
					Log::warning( "Available sizes are: " );
					if ( face->num_fixed_sizes > 0 ) {
						std::string str;
						unsigned int selectedHeight = face->available_sizes[0].height;
						int curDistance = eeabs( characterSize - selectedHeight );
						for ( int i = 0; i < face->num_fixed_sizes; ++i ) {
							str += String::format( "%d ", face->available_sizes[i].height );
							int tDistance =
								eeabs( characterSize - face->available_sizes[i].height );
							if ( tDistance < curDistance ) {
								curDistance = tDistance;
								selectedHeight = face->available_sizes[i].height;
							}
						}
						Log::warning( str );
						Log::warning( "Setting closest bitmap font size available: ",
									  selectedHeight );
						mClosestCharacterSize[characterSize] = selectedHeight;
						return setCurrentSize( selectedHeight );
					} else {
						return false;
					}
				} else if ( characterSize != currentSize &&
							( result = FT_Set_Pixel_Sizes( face, 0, it->second ) ) == FT_Err_Ok ) {
#ifdef EE_TEXT_SHAPER_ENABLED
					hb_ft_font_changed( (hb_font_t*)mHBFont );
#endif
					return true;
				}
			}
		}

#ifdef EE_TEXT_SHAPER_ENABLED
		hb_ft_font_changed( (hb_font_t*)mHBFont );
#endif
		return result == FT_Err_Ok;
	} else {
		return true;
	}
}

FontTrueType::Page& FontTrueType::getPage( unsigned int characterSize ) const {
	auto pageIt = mPages.find( characterSize );
	if ( pageIt == mPages.end() ) {
		std::string name =
			String::format( "@font:TrueType:%s:%d", mInfo.family.c_str(), characterSize );
		if ( mIsBold )
			name += ":bold";
		if ( mIsItalic )
			name += ":italic";
		mPages[characterSize] = std::make_unique<Page>( mFontInternalId, name, this );
		pageIt = mPages.find( characterSize );
	}
	return *pageIt->second;
}

FontAntialiasing FontTrueType::getAntialiasing() const {
	return mAntialiasing;
}

void FontTrueType::setAntialiasing( FontAntialiasing antialiasing ) {
	antialiasing = Font::fontAntialiasingFromEnvironment( antialiasing );
	if ( antialiasing != mAntialiasing ) {
		mAntialiasing = antialiasing;
		clearCache();
		updateMonospaceState();
	}
}

FontHinting FontTrueType::getHinting() const {
	return mHinting;
}

void FontTrueType::setHinting( FontHinting hinting ) {
	hinting = Font::fontHintingFromEnvironment( hinting );
	if ( hinting != mHinting ) {
		mHinting = hinting;
		clearCache();
		updateMonospaceState();
	}
}

bool FontTrueType::getEnableDynamicMonospace() const {
	return mEnableDynamicMonospace;
}

void FontTrueType::setEnableDynamicMonospace( bool enableDynamicMonospace ) {
	mEnableDynamicMonospace = enableDynamicMonospace;
}

bool FontTrueType::isFallbackFontEnabled() const {
	return mEnableFallbackFont;
}

void FontTrueType::setEnableFallbackFont( bool enableFallbackFont ) {
	if ( mEnableFallbackFont != enableFallbackFont ) {
		mEnableFallbackFont = enableFallbackFont;
		mGlyphAdvanceCache.clear();
	}
}

bool FontTrueType::isSystemFallbackEnabled() const {
	return mEnableSystemFallback;
}

void FontTrueType::setEnableSystemFallback( bool enableSystemFallback ) {
	if ( mEnableSystemFallback != enableSystemFallback ) {
		mEnableSystemFallback = enableSystemFallback;
		mGlyphAdvanceCache.clear();
	}
}

bool FontTrueType::isEmojiFallbackEnabled() const {
	return mEnableEmojiFallback;
}

void FontTrueType::setEnableEmojiFallback( bool enableEmojiFallback ) {
	if ( mEnableEmojiFallback != enableEmojiFallback ) {
		mEnableEmojiFallback = enableEmojiFallback;
		mGlyphAdvanceCache.clear();
	}
}

const Uint32& FontTrueType::getFontInternalId() const {
	return mFontInternalId;
}

void FontTrueType::setIsEmojiFont( bool isEmojiFont ) {
	mIsEmojiFont = isEmojiFont;
}

void FontTrueType::setForceIsMonospace( bool isMonospace ) {
	mIsMonospaceComplete = isMonospace;
}

void FontTrueType::setIsColorEmojiFont( bool isColorEmojiFont ) {
	mIsColorEmojiFont = isColorEmojiFont;
}

bool FontTrueType::isColorEmojiFont() const {
	return mIsColorEmojiFont;
}

bool FontTrueType::isMonospace() const {
	if ( mMonospaceFlags & MonospacePending )
		updateMonospaceState();
	return mIsMonospaceComplete;
}

bool FontTrueType::isMonospaceForAscii() const {
	if ( mMonospaceFlags & MonospacePending )
		updateMonospaceState();
	return ( mMonospaceFlags & MonospaceStylesCompatible ) != 0;
}

bool FontTrueType::isIdentifiedAsMonospace() const {
	return mIsMonospace;
}

bool FontTrueType::isScalable() const {
	return mFace ? FT_IS_SCALABLE( static_cast<FT_Face>( mFace ) ) : false;
}

bool FontTrueType::isEmojiFont() const {
	return mIsEmojiFont;
}

bool FontTrueType::getBoldAdvanceSameAsRegular() const {
	return mBoldAdvanceSameAsRegular;
}

void FontTrueType::setBoldAdvanceSameAsRegular( bool boldAdvanceSameAsRegular ) {
	if ( mBoldAdvanceSameAsRegular != boldAdvanceSameAsRegular ) {
		mBoldAdvanceSameAsRegular = boldAdvanceSameAsRegular;
		// The policy applies to the related faces too, including already rasterized glyphs.
		if ( mFontBold )
			mFontBold->setBoldAdvanceSameAsRegular( boldAdvanceSameAsRegular );
		if ( mFontItalic )
			mFontItalic->setBoldAdvanceSameAsRegular( boldAdvanceSameAsRegular );
		if ( mFontBoldItalic )
			mFontBoldItalic->setBoldAdvanceSameAsRegular( boldAdvanceSameAsRegular );
		clearCache();
		updateMonospaceState();
	}
}

void FontTrueType::updateMonospaceState() const {
	mMonospaceFlags = 0;
	mIsMonospaceComplete = false;
	if ( !Engine::isEngineRunning() || !Engine::instance()->isMainThread() ) {
		mMonospaceFlags = MonospacePending;
		return;
	}
	if ( !mIsMonospace || !mFace )
		return;
	const Float advance = getGlyphAdvance( ' ', 10 );
	const auto compatible = [this, advance]( const FontTrueTypePtr& related, bool bold,
											 bool italic ) {
		const auto* style = related ? related.get() : this;
		if ( !style->mIsMonospace || !style->mFace )
			return false;
		// A synthetic bold advance adds a pixel unless explicitly kept at the regular width.
		if ( bold && !style->mIsBold && !style->mBoldAdvanceSameAsRegular )
			return false;
		const auto regularFace = static_cast<FT_Face>( mFace );
		const auto styleFace = static_cast<FT_Face>( style->mFace );
		// Matching rounded widths at size 10 alone can conceal different fixed-pitch faces.
		if ( FT_IS_SCALABLE( regularFace ) && FT_IS_SCALABLE( styleFace ) &&
			 static_cast<Int64>( regularFace->max_advance_width ) * styleFace->units_per_EM !=
				 static_cast<Int64>( styleFace->max_advance_width ) * regularFace->units_per_EM )
			return false;
		return getGlyphAdvance( ' ', 10, bold, italic ) == advance;
	};
	if ( compatible( mFontBold, true, false ) && compatible( mFontItalic, false, true ) &&
		 compatible( mFontBoldItalic, true, true ) ) {
		mMonospaceFlags |= MonospaceStylesCompatible;
		mIsMonospaceComplete = !mUsingFallback;
	}
}

void FontTrueType::setBoldFont( const FontTrueTypePtr& fontBold ) {
	mFontBold = fontBold;
	clearCache();
	updateMonospaceState();
}

void FontTrueType::setItalicFont( const FontTrueTypePtr& fontItalic ) {
	mFontItalic = fontItalic;
	clearCache();
	updateMonospaceState();
}

void FontTrueType::setBoldItalicFont( const FontTrueTypePtr& fontBoldItalic ) {
	mFontBoldItalic = fontBoldItalic;
	clearCache();
	updateMonospaceState();
}

bool FontTrueType::hasSvgGlyphs() const {
	return mHasSvgGlyphs;
}

bool FontTrueType::hasColrGlyphs() const {
	return mHasColrGlyphs;
}

FontTrueType::Page::Page( const Uint32 fontInternalId, const std::string& pageName,
						  const FontTrueType* font ) :
	texture(), fontInternalId( fontInternalId ), nextRow( 3 ), font( font ) {
	// Make sure that the texture is initialized by default
	Image image;
	image.create( 128, 128, 4 );

	// Reserve a 2x2 white square for texturing underlines and the solid quads batched with text
	for ( int x = 0; x < 2; ++x )
		for ( int y = 0; y < 2; ++y )
			image.setPixel( x, y, Color( 255, 255, 255, 255 ) );

	// Create the texture
	texture = TextureFactory::instance()->loadFromPixels(
		image.getPixelsPtr(), image.getWidth(), image.getHeight(), image.getChannels(), false,
		Texture::ClampMode::ClampToEdge, false, true );
	texture->setCoordinateType( Texture::CoordinateType::Pixels );
	texture->setHasSolidTexels( true );
	texture->setName( pageName );
}

FontTrueType::Page::~Page() {
	for ( auto drawable : drawables )
		eeDelete( drawable.second );
}

void FontTrueType::clearCache() {
	sendEvent( Event::CacheClear );
	mPages.clear();
	mClosestCharacterSize.clear();
	mCodePointIndexCache.clear();
	mKeyCache.clear();
	mKerningCache.clear();
	mKerningGlyphCache.clear();
	mAsciiMetrics.clear();
	mGlyphAdvanceCache.clear();
	Text::GlobalInvalidationId++;
}

}} // namespace EE::Graphics
