#include <eepp/system/color.hpp>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/luapattern.hpp>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctype.h>
#include <string_view>

namespace EE { namespace System {

namespace {

template <typename T> inline T _round( T r ) {
	return ( r > 0.0f ) ? std::floor( r + 0.5f ) : std::ceil( r - 0.5f );
}

static bool parseCssColorComponent( Float& out, const char* start, const char* end, bool isAlpha ) {
	while ( start < end && ( *start == ' ' || *start == '\t' || *start == '\n' || *start == '\r' ) )
		start++;
	while ( end > start && ( *( end - 1 ) == ' ' || *( end - 1 ) == '\t' || *( end - 1 ) == '\n' ||
							 *( end - 1 ) == '\r' ) )
		end--;

	if ( start >= end )
		return false;

	if ( ( end - start == 4 && std::strncmp( start, "none", 4 ) == 0 ) ||
		 ( end - start == 4 && std::strncmp( start, "None", 4 ) == 0 ) ) {
		out = 0;
		return true;
	}

	bool hasPercent = ( *( end - 1 ) == '%' );
	const char* numEnd = hasPercent ? end - 1 : end;
	while ( numEnd > start && ( *( numEnd - 1 ) == ' ' || *( numEnd - 1 ) == '\t' ||
								*( numEnd - 1 ) == '\n' || *( numEnd - 1 ) == '\r' ) )
		numEnd--;

	if ( start >= numEnd )
		return false;

	char buffer[64];
	std::size_t len = static_cast<std::size_t>( numEnd - start );
	if ( len >= sizeof( buffer ) )
		return false;
	std::memcpy( buffer, start, len );
	buffer[len] = '\0';

	char* endptr = nullptr;
	Float val = std::strtof( buffer, &endptr );
	if ( endptr == buffer || static_cast<std::size_t>( endptr - buffer ) != len )
		return false;

	out = hasPercent ? ( isAlpha ? val / 100.f : val / 100.f * 255.f ) : val;
	return true;
}

static int tokenizeModernColorParams( std::string_view paramsStr, std::string_view tokens[4] ) {
	int count = 0;
	const char* p = paramsStr.data();
	const char* end = p + paramsStr.size();
	while ( p < end && count < 4 ) {
		while ( p < end && ( *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' ) )
			p++;
		if ( p >= end )
			break;
		if ( *p == '/' ) {
			p++;
			continue;
		}
		const char* tokStart = p;
		while ( p < end && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && *p != '/' )
			p++;
		tokens[count++] = std::string_view( tokStart, static_cast<std::size_t>( p - tokStart ) );
	}
	return count;
}

static bool parseCssColorComponentFromView( Float& out, std::string_view tok, bool isAlpha ) {
	return parseCssColorComponent( out, tok.data(), tok.data() + tok.size(), isAlpha );
}

static bool tryParseModernRgbRgba( std::string_view paramsStr, Color& outColor ) {
	std::string_view tokens[4];
	int tokenCount = tokenizeModernColorParams( paramsStr, tokens );
	if ( tokenCount < 3 )
		return false;

	Float components[4];
	for ( int i = 0; i < tokenCount; i++ ) {
		if ( !parseCssColorComponentFromView( components[i], tokens[i], i == 3 ) )
			return false;
	}

	Float alpha = ( tokenCount >= 4 ) ? components[3] : 1.f;

	outColor = Color( static_cast<Uint8>( eemax( eemin( 255.f, _round( components[0] ) ), 0.f ) ),
					  static_cast<Uint8>( eemax( eemin( 255.f, _round( components[1] ) ), 0.f ) ),
					  static_cast<Uint8>( eemax( eemin( 255.f, _round( components[2] ) ), 0.f ) ),
					  static_cast<Uint8>( eemax( eemin( 1.f, alpha ), 0.f ) * 255.f + 0.5f ) );
	return true;
}

static bool parseHslHue( Float& out, std::string_view tok ) {
	tok = String::trim( tok, " \t" );
	if ( tok.empty() )
		return false;
	if ( tok.size() == 4 && ( std::strncmp( tok.data(), "none", 4 ) == 0 ||
							  std::strncmp( tok.data(), "None", 4 ) == 0 ) ) {
		out = 0;
		return true;
	}
	char buffer[64];
	if ( tok.size() >= sizeof( buffer ) )
		return false;
	std::memcpy( buffer, tok.data(), tok.size() );
	buffer[tok.size()] = '\0';
	char* endptr = nullptr;
	Float val = std::strtof( buffer, &endptr );
	if ( endptr == buffer || static_cast<std::size_t>( endptr - buffer ) != tok.size() )
		return false;
	if ( val < 0 || val > 360 )
		return false;
	out = val;
	return true;
}

static bool parseHslPercentOrNumber( Float& out, std::string_view tok ) {
	tok = String::trim( tok, " \t" );
	if ( tok.empty() )
		return false;
	if ( tok.size() == 4 && ( std::strncmp( tok.data(), "none", 4 ) == 0 ||
							  std::strncmp( tok.data(), "None", 4 ) == 0 ) ) {
		out = 0;
		return true;
	}
	bool hasPercent = ( tok.back() == '%' );
	if ( hasPercent )
		tok.remove_suffix( 1 );
	char buffer[64];
	if ( tok.size() >= sizeof( buffer ) )
		return false;
	std::memcpy( buffer, tok.data(), tok.size() );
	buffer[tok.size()] = '\0';
	char* endptr = nullptr;
	Float val = std::strtof( buffer, &endptr );
	if ( endptr == buffer || static_cast<std::size_t>( endptr - buffer ) != tok.size() )
		return false;
	if ( val < 0 || val > 100 )
		return false;
	out = val;
	return true;
}

static bool tryParseModernHslHsla( std::string_view paramsStr, Color& outColor ) {
	std::string_view tokens[4];
	int tokenCount = tokenizeModernColorParams( paramsStr, tokens );
	if ( tokenCount < 3 )
		return false;

	Float hue, saturation, lightness;
	if ( !parseHslHue( hue, tokens[0] ) )
		return false;
	if ( !parseHslPercentOrNumber( saturation, tokens[1] ) )
		return false;
	if ( !parseHslPercentOrNumber( lightness, tokens[2] ) )
		return false;

	Float alphaVal = 1;
	if ( tokenCount >= 4 ) {
		if ( !parseCssColorComponentFromView( alphaVal, tokens[3], true ) )
			return false;
	}

	Colorf hsl;
	hsl.hsl.h = hue / 360.f;
	hsl.hsl.s = saturation / 100.f;
	hsl.hsl.l = lightness / 100.f;
	hsl.hsl.a = eemax( eemin( 1.f, alphaVal ), 0.f );

	outColor = Color::fromHsl( hsl );
	return true;
}

static bool tryParseModernHsvHsva( std::string_view paramsStr, Color& outColor ) {
	std::string_view tokens[4];
	int tokenCount = tokenizeModernColorParams( paramsStr, tokens );
	if ( tokenCount < 3 )
		return false;

	Float hue, saturation, value;
	if ( !parseHslHue( hue, tokens[0] ) )
		return false;
	if ( !parseHslPercentOrNumber( saturation, tokens[1] ) )
		return false;
	if ( !parseHslPercentOrNumber( value, tokens[2] ) )
		return false;

	Float alphaVal = 1;
	if ( tokenCount >= 4 ) {
		if ( !parseCssColorComponentFromView( alphaVal, tokens[3], true ) )
			return false;
	}

	Colorf hsv;
	hsv.hsv.h = hue;
	hsv.hsv.s = saturation / 100.f;
	hsv.hsv.v = value / 100.f;
	hsv.hsv.a = eemax( eemin( 1.f, alphaVal ), 0.f );

	outColor = Color::fromHsv( hsv );
	return true;
}

} // namespace

UnorderedMap<std::string, Color> Color::sColors;
UnorderedMap<String::HashType, Color> Color::sColorHash;
UnorderedMap<String::HashType, Color> Color::sColorMap;

// Keep the old defined colors
const Color Color::Transparent = Color( 0x00000000 );
const Color Color::Black = Color( 0x000000FF );
const Color Color::Silver = Color( 0xC0C0C0FF );
const Color Color::Gray = Color( 0x808080FF );
const Color Color::White = Color( 0xFFFFFFFF );
const Color Color::Maroon = Color( 0x800000FF );
const Color Color::Red = Color( 0xFF0000FF );
const Color Color::Purple = Color( 0x800080FF );
const Color Color::Fuchsia = Color( 0xFF00FFFF );
const Color Color::Green = Color( 0x008000FF );
const Color Color::Lime = Color( 0x00FF00FF );
const Color Color::Olive = Color( 0x808000FF );
const Color Color::Yellow = Color( 0xFFFF00FF );
const Color Color::Navy = Color( 0x000080FF );
const Color Color::Blue = Color( 0x0000FFFF );
const Color Color::Teal = Color( 0x008080FF );
const Color Color::Aqua = Color( 0x00FFFFFF );

// Reference: https://www.w3.org/TR/css-color-3/
const Color Color::aliceblue = Color( 0xF0F8FFFF );
const Color Color::antiquewhite = Color( 0xFAEBD7FF );
const Color Color::aqua = Color( 0x00FFFFFF );
const Color Color::aquamarine = Color( 0x7FFFD4FF );
const Color Color::azure = Color( 0xF0FFFFFF );
const Color Color::beige = Color( 0xF5F5DCFF );
const Color Color::bisque = Color( 0xFFE4C4FF );
const Color Color::black = Color( 0x000000FF );
const Color Color::blanchedalmond = Color( 0xFFEBCDFF );
const Color Color::blue = Color( 0x0000FFFF );
const Color Color::blueviolet = Color( 0x8A2BE2FF );
const Color Color::brown = Color( 0xA52A2AFF );
const Color Color::burlywood = Color( 0xDEB887FF );
const Color Color::cadetblue = Color( 0x5F9EA0FF );
const Color Color::chartreuse = Color( 0x7FFF00FF );
const Color Color::chocolate = Color( 0xD2691EFF );
const Color Color::coral = Color( 0xFF7F50FF );
const Color Color::cornflowerblue = Color( 0x6495EDFF );
const Color Color::cornsilk = Color( 0xFFF8DCFF );
const Color Color::crimson = Color( 0xDC143CFF );
const Color Color::cyan = Color( 0x00FFFFFF );
const Color Color::darkblue = Color( 0x00008BFF );
const Color Color::darkcyan = Color( 0x008B8BFF );
const Color Color::darkgoldenrod = Color( 0xB8860BFF );
const Color Color::darkgray = Color( 0xA9A9A9FF );
const Color Color::darkgreen = Color( 0x006400FF );
const Color Color::darkgrey = Color( 0xA9A9A9FF );
const Color Color::darkkhaki = Color( 0xBDB76BFF );
const Color Color::darkmagenta = Color( 0x8B008BFF );
const Color Color::darkolivegreen = Color( 0x556B2FFF );
const Color Color::darkorange = Color( 0xFF8C00FF );
const Color Color::darkorchid = Color( 0x9932CCFF );
const Color Color::darkred = Color( 0x8B0000FF );
const Color Color::darksalmon = Color( 0xE9967AFF );
const Color Color::darkseagreen = Color( 0x8FBC8FFF );
const Color Color::darkslateblue = Color( 0x483D8BFF );
const Color Color::darkslategray = Color( 0x2F4F4FFF );
const Color Color::darkslategrey = Color( 0x2F4F4FFF );
const Color Color::darkturquoise = Color( 0x00CED1FF );
const Color Color::darkviolet = Color( 0x9400D3FF );
const Color Color::deeppink = Color( 0xFF1493FF );
const Color Color::deepskyblue = Color( 0x00BFFFFF );
const Color Color::dimgray = Color( 0x696969FF );
const Color Color::dimgrey = Color( 0x696969FF );
const Color Color::dodgerblue = Color( 0x1E90FFFF );
const Color Color::firebrick = Color( 0xB22222FF );
const Color Color::floralwhite = Color( 0xFFFAF0FF );
const Color Color::forestgreen = Color( 0x228B22FF );
const Color Color::fuchsia = Color( 0xFF00FFFF );
const Color Color::gainsboro = Color( 0xDCDCDCFF );
const Color Color::ghostwhite = Color( 0xF8F8FFFF );
const Color Color::gold = Color( 0xFFD700FF );
const Color Color::goldenrod = Color( 0xDAA520FF );
const Color Color::gray = Color( 0x808080FF );
const Color Color::green = Color( 0x008000FF );
const Color Color::greenyellow = Color( 0xADFF2FFF );
const Color Color::grey = Color( 0x808080FF );
const Color Color::honeydew = Color( 0xF0FFF0FF );
const Color Color::hotpink = Color( 0xFF69B4FF );
const Color Color::indianred = Color( 0xCD5C5CFF );
const Color Color::indigo = Color( 0x4B0082FF );
const Color Color::ivory = Color( 0xFFFFF0FF );
const Color Color::khaki = Color( 0xF0E68CFF );
const Color Color::lavender = Color( 0xE6E6FAFF );
const Color Color::lavenderblush = Color( 0xFFF0F5FF );
const Color Color::lawngreen = Color( 0x7CFC00FF );
const Color Color::lemonchiffon = Color( 0xFFFACDFF );
const Color Color::lightblue = Color( 0xADD8E6FF );
const Color Color::lightcoral = Color( 0xF08080FF );
const Color Color::lightcyan = Color( 0xE0FFFFFF );
const Color Color::lightgoldenrodyellow = Color( 0xFAFAD2FF );
const Color Color::lightgray = Color( 0xD3D3D3FF );
const Color Color::lightgreen = Color( 0x90EE90FF );
const Color Color::lightgrey = Color( 0xD3D3D3FF );
const Color Color::lightpink = Color( 0xFFB6C1FF );
const Color Color::lightsalmon = Color( 0xFFA07AFF );
const Color Color::lightseagreen = Color( 0x20B2AAFF );
const Color Color::lightskyblue = Color( 0x87CEFAFF );
const Color Color::lightslategray = Color( 0x778899FF );
const Color Color::lightslategrey = Color( 0x778899FF );
const Color Color::lightsteelblue = Color( 0xB0C4DEFF );
const Color Color::lightyellow = Color( 0xFFFFE0FF );
const Color Color::lime = Color( 0x00FF00FF );
const Color Color::limegreen = Color( 0x32CD32FF );
const Color Color::linen = Color( 0xFAF0E6FF );
const Color Color::magenta = Color( 0xFF00FFFF );
const Color Color::maroon = Color( 0x800000FF );
const Color Color::mediumaquamarine = Color( 0x66CDAAFF );
const Color Color::mediumblue = Color( 0x0000CDFF );
const Color Color::mediumorchid = Color( 0xBA55D3FF );
const Color Color::mediumpurple = Color( 0x9370DBFF );
const Color Color::mediumseagreen = Color( 0x3CB371FF );
const Color Color::mediumslateblue = Color( 0x7B68EEFF );
const Color Color::mediumspringgreen = Color( 0x00FA9AFF );
const Color Color::mediumturquoise = Color( 0x48D1CCFF );
const Color Color::mediumvioletred = Color( 0xC71585FF );
const Color Color::midnightblue = Color( 0x191970FF );
const Color Color::mintcream = Color( 0xF5FFFAFF );
const Color Color::mistyrose = Color( 0xFFE4E1FF );
const Color Color::moccasin = Color( 0xFFE4B5FF );
const Color Color::navajowhite = Color( 0xFFDEADFF );
const Color Color::navy = Color( 0x000080FF );
const Color Color::oldlace = Color( 0xFDF5E6FF );
const Color Color::olive = Color( 0x808000FF );
const Color Color::olivedrab = Color( 0x6B8E23FF );
const Color Color::orange = Color( 0xFFA500FF );
const Color Color::orangered = Color( 0xFF4500FF );
const Color Color::orchid = Color( 0xDA70D6FF );
const Color Color::palegoldenrod = Color( 0xEEE8AAFF );
const Color Color::palegreen = Color( 0x98FB98FF );
const Color Color::paleturquoise = Color( 0xAFEEEEFF );
const Color Color::palevioletred = Color( 0xDB7093FF );
const Color Color::papayawhip = Color( 0xFFEFD5FF );
const Color Color::peachpuff = Color( 0xFFDAB9FF );
const Color Color::peru = Color( 0xCD853FFF );
const Color Color::pink = Color( 0xFFC0CBFF );
const Color Color::plum = Color( 0xDDA0DDFF );
const Color Color::powderblue = Color( 0xB0E0E6FF );
const Color Color::purple = Color( 0x800080FF );
const Color Color::red = Color( 0xFF0000FF );
const Color Color::rosybrown = Color( 0xBC8F8FFF );
const Color Color::royalblue = Color( 0x4169E1FF );
const Color Color::saddlebrown = Color( 0x8B4513FF );
const Color Color::salmon = Color( 0xFA8072FF );
const Color Color::sandybrown = Color( 0xF4A460FF );
const Color Color::seagreen = Color( 0x2E8B57FF );
const Color Color::seashell = Color( 0xFFF5EEFF );
const Color Color::sienna = Color( 0xA0522DFF );
const Color Color::silver = Color( 0xC0C0C0FF );
const Color Color::skyblue = Color( 0x87CEEBFF );
const Color Color::slateblue = Color( 0x6A5ACDFF );
const Color Color::slategray = Color( 0x708090FF );
const Color Color::slategrey = Color( 0x708090FF );
const Color Color::snow = Color( 0xFFFAFAFF );
const Color Color::springgreen = Color( 0x00FF7FFF );
const Color Color::steelblue = Color( 0x4682B4FF );
const Color Color::tan = Color( 0xD2B48CFF );
const Color Color::teal = Color( 0x008080FF );
const Color Color::thistle = Color( 0xD8BFD8FF );
const Color Color::tomato = Color( 0xFF6347FF );
const Color Color::turquoise = Color( 0x40E0D0FF );
const Color Color::violet = Color( 0xEE82EEFF );
const Color Color::wheat = Color( 0xF5DEB3FF );
const Color Color::white = Color( 0xFFFFFFFF );
const Color Color::whitesmoke = Color( 0xF5F5F5FF );
const Color Color::yellow = Color( 0xFFFF00FF );
const Color Color::yellowgreen = Color( 0x9ACD32FF );

RGB::RGB() : tRGB<Uint8>() {}

/** Creates an RGB color from each component.
**	@param r Red component
**	@param g Green component
**	@param b Blue component
*/
RGB::RGB( Uint8 r, Uint8 g, Uint8 b ) : tRGB<Uint8>( r, g, b ) {}

RGB::RGB( const tRGB<Uint8>& color ) : tRGB<Uint8>( color.r, color.g, color.b ) {}

RGB::RGB( const Color& color ) : tRGB<Uint8>( color.r, color.g, color.b ) {}

RGB::RGB( Uint32 Col ) {
	Col = BitOp::swapLE32( Col );
	r = static_cast<Uint8>( Col >> 16 );
	g = static_cast<Uint8>( Col >> 8 );
	b = static_cast<Uint8>( Col >> 0 );
}

Color RGB::toColor() {
	return Color( r, g, b );
}

/** Blend a source color to destination color */
ColorAf Color::blend( ColorAf srcf, ColorAf dstf ) {
	Float alpha = srcf.a + dstf.a * ( 1.f - srcf.a );
	Float red = ( srcf.r * srcf.a + dstf.r * dstf.a * ( 1.f - srcf.a ) ) / alpha;
	Float green = ( srcf.g * srcf.a + dstf.g * dstf.a * ( 1.f - srcf.a ) ) / alpha;
	Float blue = ( srcf.b * srcf.a + dstf.b * dstf.a * ( 1.f - srcf.a ) ) / alpha;

	return ColorAf( red, green, blue, alpha );
}

#define EE_COLOR_BLEND_FTOU8( color ) ( Uint8 )( color == 1.f ? 255 : ( color * 255.99f ) )

/** Blend a source color to destination color */
Color Color::blend( Color src, Color dst ) {
	ColorAf srcf( (Float)src.r / 255.f, (Float)src.g / 255.f, (Float)src.b / 255.f,
				  (Float)src.a / 255.f );
	ColorAf dstf( (Float)dst.r / 255.f, (Float)dst.g / 255.f, (Float)dst.b / 255.f,
				  (Float)dst.a / 255.f );
	Float alpha = srcf.a + dstf.a * ( 1.f - srcf.a );
	Float red = ( srcf.r * srcf.a + dstf.r * dstf.a * ( 1.f - srcf.a ) ) / alpha;
	Float green = ( srcf.g * srcf.a + dstf.g * dstf.a * ( 1.f - srcf.a ) ) / alpha;
	Float blue = ( srcf.b * srcf.a + dstf.b * dstf.a * ( 1.f - srcf.a ) ) / alpha;

	return Color( EE_COLOR_BLEND_FTOU8( red ), EE_COLOR_BLEND_FTOU8( green ),
				  EE_COLOR_BLEND_FTOU8( blue ), EE_COLOR_BLEND_FTOU8( alpha ) );
}

Color::Color() : tColor<Uint8>() {}

Color::Color( const Color& c ) {
	Value = c.Value;
}

Color::Color( const std::string& colorString ) {
	Color c( fromString( colorString ) );
	Value = c.Value;
}

Color::Color( Uint8 r, Uint8 g, Uint8 b, Uint8 a ) : tColor<Uint8>( r, g, b, a ) {}

Color::Color( const tRGB<Uint8>& Col ) : tColor<Uint8>( Col ) {}

Color::Color( const tRGB<Uint8>& Col, Uint8 a ) : tColor<Uint8>( Col, a ) {}

Color::Color( const tColor<Uint8>& Col, Uint8 a ) : tColor<Uint8>( Col.r, Col.g, Col.b, a ) {}

Color::Color( const tColor<Uint8>& Col ) : tColor<Uint8>( Col.r, Col.g, Col.b, Col.a ) {}

Color::Color( const Uint32& Col ) : tColor<Uint8>( Col ) {}

Color& Color::operator=( const Color& col ) {
	Value = col.Value;
	return *this;
}

Colorf Color::toHsv() const {
	Colorf hsv;
	Colorf rgba( this->r / 255.f, this->g / 255.f, this->b / 255.f, this->a / 255.f );
	Float rgbMax = eemax( rgba.r, eemax( rgba.g, rgba.b ) );
	Float rgbMin = eemin( rgba.r, eemin( rgba.g, rgba.b ) );
	Float delta = ( rgbMax - rgbMin );

	hsv.hsv.v = rgbMax;
	hsv.hsv.a = rgba.a;

	if ( hsv.hsv.v == 0 ) {
		hsv.hsv.h = 0;
		hsv.hsv.s = 0;
		return hsv;
	}

	hsv.hsv.s = delta / rgbMax;
	if ( hsv.hsv.s == 0 ) {
		hsv.hsv.h = 0;
		return hsv;
	}

	if ( delta == 0 ) {
		hsv.hsv.h = 0;
		return hsv;
	} else if ( rgba.r == rgbMax ) {
		hsv.hsv.h = ( rgba.g - rgba.b ) / delta;
	} else if ( rgba.g == rgbMax ) {
		hsv.hsv.h = 2.f + ( rgba.b - rgba.r ) / delta;
	} else {
		hsv.hsv.h = 4.f + ( rgba.r - rgba.g ) / delta;
	}

	hsv.hsv.h *= 60.f;

	if ( hsv.hsv.h < 0.f )
		hsv.hsv.h += 360.f;

	return hsv;
}

Color Color::fromHsv( const Colorf& hsv ) {
	Color rgba( Color::Transparent );
	Float c = hsv.hsv.v * hsv.hsv.s;
	Float k = hsv.hsv.h / 60.f;
	Float x = c * ( 1 - eeabs( eemod( k, 2 ) - 1 ) );
	Float r1 = 0, g1 = 0, b1 = 0;
	if ( k >= 0 && k <= 1 ) {
		r1 = c;
		g1 = x;
	}
	if ( k > 1 && k <= 2 ) {
		r1 = x;
		g1 = c;
	}
	if ( k > 2 && k <= 3 ) {
		g1 = c;
		b1 = x;
	}
	if ( k > 3 && k <= 4 ) {
		g1 = x;
		b1 = c;
	}
	if ( k > 4 && k <= 5 ) {
		r1 = x;
		b1 = c;
	}
	if ( k > 5 && k <= 6 ) {
		r1 = c;
		b1 = x;
	}
	Float m = hsv.hsv.v - c;
	rgba.r = static_cast<Uint8>( eemax( 0.f, eemin( 255.f, r1 + m ) ) * 255.f + 0.5f );
	rgba.g = static_cast<Uint8>( eemax( 0.f, eemin( 255.f, g1 + m ) ) * 255.f + 0.5f );
	rgba.b = static_cast<Uint8>( eemax( 0.f, eemin( 255.f, b1 + m ) ) * 255.f + 0.5f );
	rgba.a = static_cast<Uint8>( hsv.hsv.a * 255.f + 0.5f );
	return rgba;
}

Colorf Color::toHsl() const {
	Colorf hsl;
	Float r = this->r / 255.f;
	Float g = this->g / 255.f;
	Float b = this->b / 255.f;
	Float a = this->a / 255.f;
	Float max = eemax( r, eemax( g, b ) );
	Float min = eemin( r, eemin( g, b ) );
	Float h, s, l = ( max + min ) / 2.f;

	if ( max == min ) {
		h = s = 0; // achromatic
	} else {
		float d = max - min;

		s = l > 0.5f ? d / ( 2.f - max - min ) : d / ( max + min );

		if ( r > g && r > b ) {
			h = ( g - b ) / d + ( g < b ? 6.f : 0.f );
		} else if ( g > b ) {
			h = ( b - r ) / d + 2.f;
		} else {
			h = ( r - g ) / d + 4.f;
		}

		h /= 6.f;
	}

	hsl.hsl.h = h;
	hsl.hsl.s = s;
	hsl.hsl.l = l;
	hsl.hsl.a = a;

	return hsl;
}

RGB Color::toRGB() const {
	return RGB( r, g, b );
}

Color Color::clone() const {
	return Color( *this );
}

Color Color::invert() const {
	Uint32 red = ( getValue() >> 24 ) & 0xFF;
	Uint32 green = ( getValue() >> 16 ) & 0xFF;
	Uint32 blue = ( getValue() >> 8 ) & 0xFF;
	Uint32 alpha = ( getValue() >> 0 ) & 0xFF;
	return Color( ( ~red ) & 0xFF, ( ~green ) & 0xFF, ( ~blue ) & 0xFF, alpha );
}

Color Color::div( int divisor, bool divAlpha ) {
	Color c( *this );
	c.r /= divisor;
	c.g /= divisor;
	c.b /= divisor;
	if ( divAlpha )
		c.a /= divisor;
	return c;
}

std::string Color::toHexString( const bool& prependHashtag ) const {
	static constexpr char hex[] = "0123456789abcdef";
	const std::size_t offset = prependHashtag ? 1 : 0;
	std::string result( offset + ( a == 255 ? 6 : 8 ), '0' );
	if ( prependHashtag )
		result[0] = '#';
	const auto writeByte = [&]( std::size_t position, Uint8 value ) {
		result[offset + position] = hex[value >> 4];
		result[offset + position + 1] = hex[value & 0x0F];
	};
	writeByte( 0, r );
	writeByte( 2, g );
	writeByte( 4, b );
	if ( a != 255 )
		writeByte( 6, a );
	return result;
}

std::string Color::toRgbaString() const {
	return String::format( "rgba(%d, %d, %d, %.2f)", r, g, b, a / 255.f );
}

std::string Color::toRgbString() const {
	return String::format( "rgb(%d, %d, %d)", r, g, b );
}

Color& Color::blendAlpha( const Uint8& alpha ) {
	if ( alpha != 255 )
		this->a = static_cast<Uint8>( ( alpha * this->a ) / 255.f );
	return *this;
}

static Float hue2rgb( Float p, Float q, Float t ) {
	if ( t < 0.f )
		t += 1.f;
	if ( t > 1.f )
		t -= 1.f;
	if ( t < 1.f / 6.f )
		return p + ( q - p ) * 6.f * t;
	if ( t < 1.f / 2.f )
		return q;
	if ( t < 2.f / 3.f )
		return p + ( q - p ) * ( 2.f / 3.f - t ) * 6.f;
	return p;
}

Color Color::fromHsl( const Colorf& hsl ) {
	Float r, g, b;

	if ( hsl.hsl.s == 0 ) {
		r = g = b = hsl.hsl.l; // achromatic
	} else {
		Float q = hsl.hsl.l < 0.5f ? hsl.hsl.l * ( 1.f + hsl.hsl.s )
								   : hsl.hsl.l + hsl.hsl.s - hsl.hsl.l * hsl.hsl.s;
		Float p = 2.f * hsl.hsl.l - q;
		r = hue2rgb( p, q, hsl.hsl.h + 1.f / 3.f );
		g = hue2rgb( p, q, hsl.hsl.h );
		b = hue2rgb( p, q, hsl.hsl.h - 1.f / 3.f );
	}

	return Color( (Uint8)_round( r * 255.f ), (Uint8)_round( g * 255.f ),
				  (Uint8)_round( b * 255.f ), (Uint8)_round( hsl.hsl.a * 255.f ) );
}

Color Color::fromPointer( void* ptr ) {
	UintPtr val = (UintPtr)ptr;

	// hash the pointer up nicely
	val = ( val + 0x7ed55d16 ) + ( val << 12 );
	val = ( val ^ 0xc761c23c ) ^ ( val >> 19 );
	val = ( val + 0x165667b1 ) + ( val << 5 );
	val = ( val + 0xd3a2646c ) ^ ( val << 9 );
	val = ( val + 0xfd7046c5 ) + ( val << 3 );
	val = ( val ^ 0xb55a4f09 ) ^ ( val >> 16 );

	unsigned char r = ( val >> 0 ) & 0xFF;
	unsigned char g = ( val >> 8 ) & 0xFF;
	unsigned char b = ( val >> 16 ) & 0xFF;

	unsigned char max = r > g ? ( r > b ? r : b ) : ( g > b ? g : b );

	const int mult = 127;
	const int add = 63;
	r = ( r * mult ) / max + add;
	g = ( g * mult ) / max + add;
	b = ( b * mult ) / max + add;

	return Color( r, g, b, 255 );
}

// Splits "<color> <percentage>" or "<percentage> <color>", a color-mix() argument.
static bool parseColorMixArgument( std::string_view arg, std::string_view& color, Float& percent,
								   bool& hasPercent ) {
	hasPercent = false;
	color = arg;
	std::string_view percentage;
	const std::size_t last = arg.find_last_of( " \t\n\r" );
	const std::size_t first = arg.find_first_of( " \t\n\r" );
	if ( last != std::string_view::npos && arg.back() == '%' ) {
		percentage = arg.substr( last + 1 );
		color = String::trim( arg.substr( 0, last ), " \t\n\r" );
	} else if ( first != std::string_view::npos && arg[first - 1] == '%' ) {
		percentage = arg.substr( 0, first );
		color = String::trim( arg.substr( first + 1 ), " \t\n\r" );
	}
	if ( percentage.empty() )
		return !color.empty();
	percentage.remove_suffix( 1 );
	if ( !String::fromString( percent, percentage ) || percent < 0 || percent > 100 )
		return false;
	hasPercent = true;
	return !color.empty();
}

// color-mix( in srgb | hsl [<hue method> hue], <color> [<percentage>], <color> [<percentage>] ),
// interpolated with premultiplied alpha as CSS Color 5 specifies.
static bool parseColorMix( std::string_view str, Color& out ) {
	auto view = FunctionString::parseView( str );
	if ( view.isEmpty() )
		return false;
	std::string_view args[3];
	int count = 0;
	view.forEachParameter( [&]( std::string_view param, bool ) {
		if ( count == 3 ) {
			count++;
			return false;
		}
		args[count++] = param;
		return true;
	} );
	if ( count != 3 )
		return false;

	// "in srgb" or "in hsl [shorter | longer | increasing | decreasing hue]".
	std::string_view space = args[0];
	if ( !String::istartsWith( space, "in " ) )
		return false;
	space = String::trim( space.substr( 3 ), " \t\n\r" );
	enum class Hue { Shorter, Longer, Increasing, Decreasing } hueMethod = Hue::Shorter;
	bool hsl = false;
	if ( String::istartsWith( space, "hsl" ) &&
		 ( space.size() == 3 || isspace( (unsigned char)space[3] ) ) ) {
		hsl = true;
		std::string_view method = String::trim( space.substr( 3 ), " \t\n\r" );
		if ( !method.empty() ) {
			const std::size_t gap = method.find_first_of( " \t\n\r" );
			if ( gap == std::string_view::npos ||
				 !String::iequals( String::trim( method.substr( gap ), " \t\n\r" ), "hue" ) )
				return false;
			method = method.substr( 0, gap );
			if ( String::iequals( method, "longer" ) )
				hueMethod = Hue::Longer;
			else if ( String::iequals( method, "increasing" ) )
				hueMethod = Hue::Increasing;
			else if ( String::iequals( method, "decreasing" ) )
				hueMethod = Hue::Decreasing;
			else if ( !String::iequals( method, "shorter" ) )
				return false;
		}
	} else if ( !String::iequals( space, "srgb" ) ) {
		return false;
	}

	std::string_view colorStr[2];
	Float p[2] = { 0, 0 };
	bool has[2];
	for ( int i = 0; i < 2; ++i ) {
		if ( !parseColorMixArgument( args[i + 1], colorStr[i], p[i], has[i] ) ||
			 !Color::isColorString( colorStr[i] ) )
			return false;
	}
	if ( !has[0] && !has[1] ) {
		p[0] = p[1] = 50;
	} else if ( !has[0] ) {
		p[0] = 100 - p[1];
	} else if ( !has[1] ) {
		p[1] = 100 - p[0];
	}
	const Float sum = p[0] + p[1];
	if ( sum <= 0 )
		return false;
	// Percentages that add up to less than 100% make the result transparent by the difference.
	const Float alphaMultiplier = eemin( sum, 100.f ) / 100.f;
	const Float w0 = p[0] / sum;
	const Float w1 = p[1] / sum;

	const Color c0( Color::fromString( colorStr[0] ) );
	const Color c1( Color::fromString( colorStr[1] ) );
	const Float a0 = c0.a / 255.f;
	const Float a1 = c1.a / 255.f;
	const Float alpha = a0 * w0 + a1 * w1;
	const Float resultAlpha = eemin( 1.f, alpha * alphaMultiplier );

	if ( hsl ) {
		Colorf h0 = c0.toHsl();
		Colorf h1 = c1.toHsl();
		// An achromatic color has no hue, so it takes the other color's.
		if ( h0.hsl.s == 0 )
			h0.hsl.h = h1.hsl.h;
		else if ( h1.hsl.s == 0 )
			h1.hsl.h = h0.hsl.h;
		Float hue0 = h0.hsl.h * 360.f;
		Float hue1 = h1.hsl.h * 360.f;
		const Float delta = hue1 - hue0;
		switch ( hueMethod ) {
			case Hue::Shorter:
				if ( delta > 180.f )
					hue0 += 360.f;
				else if ( delta < -180.f )
					hue1 += 360.f;
				break;
			case Hue::Longer:
				if ( delta > 0.f && delta < 180.f )
					hue0 += 360.f;
				else if ( delta > -180.f && delta <= 0.f )
					hue1 += 360.f;
				break;
			case Hue::Increasing:
				if ( delta < 0.f )
					hue1 += 360.f;
				break;
			case Hue::Decreasing:
				if ( delta > 0.f )
					hue0 += 360.f;
				break;
		}
		// Hue is not premultiplied; saturation and lightness are.
		auto premultiplied = [&]( Float v0, Float v1 ) {
			return alpha <= 0 ? 0.f : ( v0 * a0 * w0 + v1 * a1 * w1 ) / alpha;
		};
		Colorf mixed;
		mixed.hsl.h = std::fmod( hue0 * w0 + hue1 * w1, 360.f ) / 360.f;
		mixed.hsl.s = premultiplied( h0.hsl.s, h1.hsl.s );
		mixed.hsl.l = premultiplied( h0.hsl.l, h1.hsl.l );
		mixed.hsl.a = resultAlpha;
		out = Color::fromHsl( mixed );
		return true;
	}

	auto channel = [&]( Uint8 v0, Uint8 v1 ) -> Uint8 {
		if ( alpha <= 0 )
			return 0;
		const Float premultiplied = v0 * a0 * w0 + v1 * a1 * w1;
		return static_cast<Uint8>( eemax( eemin( 255.f, premultiplied / alpha + 0.5f ), 0.f ) );
	};
	out = Color( channel( c0.r, c1.r ), channel( c0.g, c1.g ), channel( c0.b, c1.b ),
				 static_cast<Uint8>( resultAlpha * 255.f + 0.5f ) );
	return true;
}

Color Color::fromString( std::string_view str ) {
	if ( str.empty() )
		return Color::Transparent;

	if ( str[0] == '#' ) {
		str.remove_prefix( 1 );
		const std::size_t size = str.size();
		if ( size != 3 && size != 4 && size != 6 && size != 8 )
			return Color::Transparent;

		// Shorthand CSS notation repeats each digit; an omitted alpha is opaque.
		const bool shorthand = size <= 4;
		const std::size_t digits = shorthand ? size * 2 : size;
		Uint32 value = 0;
		for ( std::size_t i = 0; i < digits; ++i ) {
			const char c = str[shorthand ? i / 2 : i];
			Uint32 nibble;
			if ( c >= '0' && c <= '9' )
				nibble = c - '0';
			else if ( c >= 'a' && c <= 'f' )
				nibble = c - 'a' + 10;
			else if ( c >= 'A' && c <= 'F' )
				nibble = c - 'A' + 10;
			else
				return Color::Transparent;
			value = ( value << 4 ) | nibble;
		}
		if ( digits == 6 )
			value = ( value << 8 ) | 0xFF;
		return Color( value );
	} else if ( String::startsWith( str, "rgba(" ) || String::startsWith( str, "rgb(" ) ) {
		size_t parenStart = str.find( '(' );
		size_t parenEnd = str.find_last_of( ')' );
		if ( parenStart != std::string::npos && parenEnd != std::string::npos &&
			 parenEnd > parenStart ) {
			std::string_view paramsStr( str.data() + parenStart + 1, parenEnd - parenStart - 1 );
			if ( paramsStr.find( ',' ) == std::string_view::npos &&
				 paramsStr.find_first_not_of( " \t\n\r" ) != std::string_view::npos ) {
				Color result;
				if ( tryParseModernRgbRgba( paramsStr, result ) )
					return result;
			}
		}

		FunctionString functionString = FunctionString::parse( str );

		if ( functionString.getParameters().size() >= 3 &&
			 ( functionString.getName() == "rgb" || functionString.getName() == "rgba" ) ) {
			Color color( Color::Transparent );
			auto params = functionString.getParameters();

			// Handle "rgb(r, g, b / alpha)" hybrid syntax produced by var()
			// substitution where comma-separated channels are mixed with the
			// modern-slash alpha separator.
			if ( params.size() == 3 ) {
				std::string::size_type slashPos = params[2].find( '/' );
				if ( slashPos != std::string::npos ) {
					std::string alphaStr = String::trim( params[2].substr( slashPos + 1 ) );
					std::string blueStr = String::trim( params[2].substr( 0, slashPos ) );
					if ( !blueStr.empty() ) {
						params[2] = blueStr;
						params.push_back( alphaStr );
					}
				}
			}

			Float val = 0;
			if ( !parseCssColorComponent( val, params[0].data(),
										  params[0].data() + params[0].size(), false ) )
				return Color::Transparent;
			color.r = static_cast<Uint8>( eemax( eemin( 255.f, _round( val ) ), 0.f ) );
			if ( !parseCssColorComponent( val, params[1].data(),
										  params[1].data() + params[1].size(), false ) )
				return Color::Transparent;
			color.g = static_cast<Uint8>( eemax( eemin( 255.f, _round( val ) ), 0.f ) );
			if ( !parseCssColorComponent( val, params[2].data(),
										  params[2].data() + params[2].size(), false ) )
				return Color::Transparent;
			color.b = static_cast<Uint8>( eemax( eemin( 255.f, _round( val ) ), 0.f ) );

			Float alpha = 1;
			if ( params.size() >= 4 ) {
				if ( !parseCssColorComponent( alpha, params[3].data(),
											  params[3].data() + params[3].size(), true ) )
					return Color::Transparent;
			}
			color.a = static_cast<Uint8>( eemax( eemin( 1.f, alpha ), 0.f ) * 255.f + 0.5f );

			return color;
		} else if ( functionString.getParameters().size() >= 2 &&
					( functionString.getName() == "rgb" || functionString.getName() == "rgba" ) &&
					isColorString( functionString.getParameters()[0] ) ) {
			Color color( Color::fromString( functionString.getParameters()[0] ) );
			Float val = 255;
			if ( String::fromString( val, functionString.getParameters().at( 1 ) ) )
				color.a = static_cast<Uint8>( eemax( eemin( 1.f, val ), 0.f ) * 255.f + 0.5f );

			return color;
		} else {
			return Color::Transparent;
		}
	} else if ( String::startsWith( str, "hsla(" ) || String::startsWith( str, "hsl(" ) ) {
		size_t parenStart = str.find( '(' );
		size_t parenEnd = str.find_last_of( ')' );
		if ( parenStart != std::string::npos && parenEnd != std::string::npos &&
			 parenEnd > parenStart ) {
			std::string_view paramsStr( str.data() + parenStart + 1, parenEnd - parenStart - 1 );
			if ( paramsStr.find( ',' ) == std::string_view::npos &&
				 paramsStr.find_first_not_of( " \t\n\r" ) != std::string_view::npos ) {
				Color result;
				if ( tryParseModernHslHsla( paramsStr, result ) )
					return result;
			}
		}

		FunctionString functionString = FunctionString::parse( str );

		if ( functionString.getParameters().size() >= 3 &&
			 ( functionString.getName() == "hsl" || functionString.getName() == "hsla" ) ) {
			Colorf color;
			const auto& params = functionString.getParameters();

			Float hueVal;
			if ( !parseHslHue( hueVal, params[0] ) )
				return Color::Transparent;

			Float saturationFloatVal;
			if ( !parseHslPercentOrNumber( saturationFloatVal, params[1] ) )
				return Color::Transparent;

			Float lightnessFloatVal;
			if ( !parseHslPercentOrNumber( lightnessFloatVal, params[2] ) )
				return Color::Transparent;

			Float alphaVal = 1;
			if ( params.size() >= 4 ) {
				if ( !parseCssColorComponentFromView( alphaVal, params[3], true ) )
					return Color::Transparent;
				alphaVal = eemax( eemin( 1.f, alphaVal ), 0.f );
			}

			color.hsl.h = hueVal / 360.f;
			color.hsl.s = saturationFloatVal / 100.f;
			color.hsl.l = lightnessFloatVal / 100.f;
			color.hsl.a = alphaVal;

			return Color::fromHsl( color );
		} else {
			return Color::Transparent;
		}
	} else if ( String::startsWith( str, "hsva(" ) || String::startsWith( str, "hsv(" ) ) {
		size_t parenStart = str.find( '(' );
		size_t parenEnd = str.find_last_of( ')' );
		if ( parenStart != std::string::npos && parenEnd != std::string::npos &&
			 parenEnd > parenStart ) {
			std::string_view paramsStr( str.data() + parenStart + 1, parenEnd - parenStart - 1 );
			if ( paramsStr.find( ',' ) == std::string_view::npos &&
				 paramsStr.find_first_not_of( " \t\n\r" ) != std::string_view::npos ) {
				Color result;
				if ( tryParseModernHsvHsva( paramsStr, result ) )
					return result;
			}
		}

		FunctionString functionString = FunctionString::parse( str );

		if ( functionString.getParameters().size() >= 3 &&
			 ( functionString.getName() == "hsv" || functionString.getName() == "hsva" ) ) {
			Colorf color;
			const auto& params = functionString.getParameters();

			Float hueVal;
			if ( !parseHslHue( hueVal, params[0] ) )
				return Color::Transparent;

			Float saturationFloatVal;
			if ( !parseHslPercentOrNumber( saturationFloatVal, params[1] ) )
				return Color::Transparent;

			Float valueFloatVal;
			if ( !parseHslPercentOrNumber( valueFloatVal, params[2] ) )
				return Color::Transparent;

			Float alphaVal = 1;
			if ( params.size() >= 4 ) {
				if ( !parseCssColorComponentFromView( alphaVal, params[3], true ) )
					return Color::Transparent;
				alphaVal = eemax( eemin( 1.f, alphaVal ), 0.f );
			}

			color.hsv.h = hueVal;
			color.hsv.s = saturationFloatVal / 100.f;
			color.hsv.v = valueFloatVal / 100.f;
			color.hsv.a = alphaVal;

			return Color::fromHsv( color );
		} else {
			return Color::Transparent;
		}
	} else if ( String::startsWith( str, "color-mix(" ) ) {
		Color result;
		return parseColorMix( str, result ) ? result : Color::Transparent;
	} else if ( String::startsWith( str, "@color/" ) ) {
		std::string_view colorName( std::string_view( str ).substr( 7 ) );
		const auto& it = sColorHash.find( String::hashToLower( colorName ) );

		if ( it != sColorHash.end() ) {
			return it->second;
		} else {
			return Color::Transparent;
		}
	} else if ( str.size() >= 3 && isalpha( str[0] ) && isalpha( str[1] ) && isalpha( str[2] ) ) {
		initColorMap();
		auto it = sColorMap.find( String::hashToLower( str ) );
		if ( it != sColorMap.end() )
			return it->second;
	} else {
		const auto& it = sColorHash.find( String::hashToLower( str ) );

		if ( it != sColorHash.end() ) {
			return it->second;
		} else {
			return Color::Transparent;
		}
	}

	return Color::Transparent;
}

template <typename StringType> bool Color::isColorStringT( StringType str, bool searchColorNames ) {
	if ( str.empty() )
		return false;

	if ( str[0] == '#' )
		return validHexColorString( str );

	if ( searchColorNames && str.size() <= 32 ) {
		initColorMap();

		String::HashType hash = String::hashToLower( str );
		if ( sColorMap.find( hash ) != sColorMap.end() )
			return true;

		if ( sColorHash.find( hash ) != sColorHash.end() )
			return true;
	}

	if ( String::istartsWith( str, "@color/" ) ) {
		std::string utf8Str;
		if constexpr ( std::is_same_v<StringType, String::View> ) {
			if ( LuaPattern::hasMatches( String( str ).toUtf8(), "@color/[%w_][%w_-]+" ) ) {
				return true;
			}
		} else {
			if ( LuaPattern::hasMatches( str, "@color/[%w_][%w_-]+" ) ) {
				return true;
			}
		}
	}

	if ( str.back() == ')' ) {
		FunctionString func = FunctionString::parse( str );

		if ( !func.isEmpty() ) {
			std::string name = func.getName();
			String::toLowerInPlace( name );

			// Its colors may still hold unresolved var() calls, so only its shape is checked.
			if ( name == "color-mix" ) {
				const auto& params = func.getParameters();
				return params.size() == 3 && String::istartsWith( params[0], "in " );
			}

			if ( name == "rgb" || name == "rgba" || name == "hsl" || name == "hsla" ||
				 name == "hsv" || name == "hsva" ) {

				const auto& params = func.getParameters();
				if ( params.empty() || params.size() > 4 )
					return false;

				for ( const auto& param : params ) {
					if ( param.empty() )
						return false;

					bool hasFunc = false;
					static const char* allowedFuncs[] = {
						"var(", "calc(", "min(", "max(", "clamp(", "env(", "color-mix(", "color(" };

					for ( const char* f : allowedFuncs ) {
						if ( param.find( f ) != std::string::npos ) {
							hasFunc = true;
							break;
						}
					}

					if ( hasFunc )
						continue;

					for ( auto c : param ) {
						if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) ||
								( c >= '0' && c <= '9' ) || c == '.' || c == '%' || c == '-' ||
								c == '+' || c == ' ' || c == '/' ) ) {
							return false;
						}
					}
				}

				return true;
			}
		}
	}

	return false;
}

bool Color::isColorString( std::string_view str, bool searchColorNames ) {
	return isColorStringT<std::string_view>( str, searchColorNames );
}

bool Color::isColorString( String::View str, bool searchColorNames ) {
	return isColorStringT<String::View>( str, searchColorNames );
}

void Color::registerColor( const std::string& name, const Color& color ) {
	std::string lowerName( String::toLower( name ) );
	sColors[lowerName] = color;
	sColorHash[String::hash( lowerName )] = color;
}

bool Color::unregisterColor( const std::string& name ) {
	std::string lowerName( String::toLower( name ) );
	sColorHash.erase( String::hash( lowerName ) );
	return sColors.erase( lowerName ) > 0;
}

bool Color::validHexColorString( String::View hexColor ) {
	if ( hexColor.size() < 2 || hexColor[0] != '#' )
		return false;

	for ( size_t i = 1; i < hexColor.size(); i++ ) {
		if ( !( String::isNumber( hexColor[i] ) || ( hexColor[i] >= 'a' && hexColor[i] <= 'f' ) ||
				( hexColor[i] >= 'A' && hexColor[i] <= 'F' ) ) ) {
			return false;
		}
	}

	return true;
}

bool Color::validHexColorString( std::string_view hexColor ) {
	if ( hexColor.empty() || hexColor[0] != '#' )
		return false;

	const size_t len = hexColor.size() - 1;

	if ( len != 3 && len != 4 && len != 6 && len != 8 )
		return false;

	for ( size_t i = 1; i < hexColor.size(); i++ ) {
		char c = hexColor[i];

		if ( !( String::isNumber( c ) || ( c >= 'a' && c <= 'f' ) || ( c >= 'A' && c <= 'F' ) ) ) {
			return false;
		}
	}

	return true;
}

void Color::initColorMap() {
	if ( !sColorMap.empty() )
		return;
	sColorMap.insert( { String::hash( "transparent" ), Color::Transparent } );
	sColorMap.insert( { String::hash( "aliceblue" ), Color::aliceblue } );
	sColorMap.insert( { String::hash( "antiquewhite" ), Color::antiquewhite } );
	sColorMap.insert( { String::hash( "aqua" ), Color::aqua } );
	sColorMap.insert( { String::hash( "aquamarine" ), Color::aquamarine } );
	sColorMap.insert( { String::hash( "azure" ), Color::azure } );
	sColorMap.insert( { String::hash( "beige" ), Color::beige } );
	sColorMap.insert( { String::hash( "bisque" ), Color::bisque } );
	sColorMap.insert( { String::hash( "black" ), Color::black } );
	sColorMap.insert( { String::hash( "blanchedalmond" ), Color::blanchedalmond } );
	sColorMap.insert( { String::hash( "blue" ), Color::blue } );
	sColorMap.insert( { String::hash( "blueviolet" ), Color::blueviolet } );
	sColorMap.insert( { String::hash( "brown" ), Color::brown } );
	sColorMap.insert( { String::hash( "burlywood" ), Color::burlywood } );
	sColorMap.insert( { String::hash( "cadetblue" ), Color::cadetblue } );
	sColorMap.insert( { String::hash( "chartreuse" ), Color::chartreuse } );
	sColorMap.insert( { String::hash( "chocolate" ), Color::chocolate } );
	sColorMap.insert( { String::hash( "coral" ), Color::coral } );
	sColorMap.insert( { String::hash( "cornflowerblue" ), Color::cornflowerblue } );
	sColorMap.insert( { String::hash( "cornsilk" ), Color::cornsilk } );
	sColorMap.insert( { String::hash( "crimson" ), Color::crimson } );
	sColorMap.insert( { String::hash( "cyan" ), Color::cyan } );
	sColorMap.insert( { String::hash( "darkblue" ), Color::darkblue } );
	sColorMap.insert( { String::hash( "darkcyan" ), Color::darkcyan } );
	sColorMap.insert( { String::hash( "darkgoldenrod" ), Color::darkgoldenrod } );
	sColorMap.insert( { String::hash( "darkgray" ), Color::darkgray } );
	sColorMap.insert( { String::hash( "darkgreen" ), Color::darkgreen } );
	sColorMap.insert( { String::hash( "darkgrey" ), Color::darkgrey } );
	sColorMap.insert( { String::hash( "darkkhaki" ), Color::darkkhaki } );
	sColorMap.insert( { String::hash( "darkmagenta" ), Color::darkmagenta } );
	sColorMap.insert( { String::hash( "darkolivegreen" ), Color::darkolivegreen } );
	sColorMap.insert( { String::hash( "darkorange" ), Color::darkorange } );
	sColorMap.insert( { String::hash( "darkorchid" ), Color::darkorchid } );
	sColorMap.insert( { String::hash( "darkred" ), Color::darkred } );
	sColorMap.insert( { String::hash( "darksalmon" ), Color::darksalmon } );
	sColorMap.insert( { String::hash( "darkseagreen" ), Color::darkseagreen } );
	sColorMap.insert( { String::hash( "darkslateblue" ), Color::darkslateblue } );
	sColorMap.insert( { String::hash( "darkslategray" ), Color::darkslategray } );
	sColorMap.insert( { String::hash( "darkslategrey" ), Color::darkslategrey } );
	sColorMap.insert( { String::hash( "darkturquoise" ), Color::darkturquoise } );
	sColorMap.insert( { String::hash( "darkviolet" ), Color::darkviolet } );
	sColorMap.insert( { String::hash( "deeppink" ), Color::deeppink } );
	sColorMap.insert( { String::hash( "deepskyblue" ), Color::deepskyblue } );
	sColorMap.insert( { String::hash( "dimgray" ), Color::dimgray } );
	sColorMap.insert( { String::hash( "dimgrey" ), Color::dimgrey } );
	sColorMap.insert( { String::hash( "dodgerblue" ), Color::dodgerblue } );
	sColorMap.insert( { String::hash( "firebrick" ), Color::firebrick } );
	sColorMap.insert( { String::hash( "floralwhite" ), Color::floralwhite } );
	sColorMap.insert( { String::hash( "forestgreen" ), Color::forestgreen } );
	sColorMap.insert( { String::hash( "fuchsia" ), Color::fuchsia } );
	sColorMap.insert( { String::hash( "gainsboro" ), Color::gainsboro } );
	sColorMap.insert( { String::hash( "ghostwhite" ), Color::ghostwhite } );
	sColorMap.insert( { String::hash( "gold" ), Color::gold } );
	sColorMap.insert( { String::hash( "goldenrod" ), Color::goldenrod } );
	sColorMap.insert( { String::hash( "gray" ), Color::gray } );
	sColorMap.insert( { String::hash( "green" ), Color::green } );
	sColorMap.insert( { String::hash( "greenyellow" ), Color::greenyellow } );
	sColorMap.insert( { String::hash( "grey" ), Color::grey } );
	sColorMap.insert( { String::hash( "honeydew" ), Color::honeydew } );
	sColorMap.insert( { String::hash( "hotpink" ), Color::hotpink } );
	sColorMap.insert( { String::hash( "indianred" ), Color::indianred } );
	sColorMap.insert( { String::hash( "indigo" ), Color::indigo } );
	sColorMap.insert( { String::hash( "ivory" ), Color::ivory } );
	sColorMap.insert( { String::hash( "khaki" ), Color::khaki } );
	sColorMap.insert( { String::hash( "lavender" ), Color::lavender } );
	sColorMap.insert( { String::hash( "lavenderblush" ), Color::lavenderblush } );
	sColorMap.insert( { String::hash( "lawngreen" ), Color::lawngreen } );
	sColorMap.insert( { String::hash( "lemonchiffon" ), Color::lemonchiffon } );
	sColorMap.insert( { String::hash( "lightblue" ), Color::lightblue } );
	sColorMap.insert( { String::hash( "lightcoral" ), Color::lightcoral } );
	sColorMap.insert( { String::hash( "lightcyan" ), Color::lightcyan } );
	sColorMap.insert( { String::hash( "lightgoldenrodyellow" ), Color::lightgoldenrodyellow } );
	sColorMap.insert( { String::hash( "lightgray" ), Color::lightgray } );
	sColorMap.insert( { String::hash( "lightgreen" ), Color::lightgreen } );
	sColorMap.insert( { String::hash( "lightgrey" ), Color::lightgrey } );
	sColorMap.insert( { String::hash( "lightpink" ), Color::lightpink } );
	sColorMap.insert( { String::hash( "lightsalmon" ), Color::lightsalmon } );
	sColorMap.insert( { String::hash( "lightseagreen" ), Color::lightseagreen } );
	sColorMap.insert( { String::hash( "lightskyblue" ), Color::lightskyblue } );
	sColorMap.insert( { String::hash( "lightslategray" ), Color::lightslategray } );
	sColorMap.insert( { String::hash( "lightslategrey" ), Color::lightslategrey } );
	sColorMap.insert( { String::hash( "lightsteelblue" ), Color::lightsteelblue } );
	sColorMap.insert( { String::hash( "lightyellow" ), Color::lightyellow } );
	sColorMap.insert( { String::hash( "lime" ), Color::lime } );
	sColorMap.insert( { String::hash( "limegreen" ), Color::limegreen } );
	sColorMap.insert( { String::hash( "linen" ), Color::linen } );
	sColorMap.insert( { String::hash( "magenta" ), Color::magenta } );
	sColorMap.insert( { String::hash( "maroon" ), Color::maroon } );
	sColorMap.insert( { String::hash( "mediumaquamarine" ), Color::mediumaquamarine } );
	sColorMap.insert( { String::hash( "mediumblue" ), Color::mediumblue } );
	sColorMap.insert( { String::hash( "mediumorchid" ), Color::mediumorchid } );
	sColorMap.insert( { String::hash( "mediumpurple" ), Color::mediumpurple } );
	sColorMap.insert( { String::hash( "mediumseagreen" ), Color::mediumseagreen } );
	sColorMap.insert( { String::hash( "mediumslateblue" ), Color::mediumslateblue } );
	sColorMap.insert( { String::hash( "mediumspringgreen" ), Color::mediumspringgreen } );
	sColorMap.insert( { String::hash( "mediumturquoise" ), Color::mediumturquoise } );
	sColorMap.insert( { String::hash( "mediumvioletred" ), Color::mediumvioletred } );
	sColorMap.insert( { String::hash( "midnightblue" ), Color::midnightblue } );
	sColorMap.insert( { String::hash( "mintcream" ), Color::mintcream } );
	sColorMap.insert( { String::hash( "mistyrose" ), Color::mistyrose } );
	sColorMap.insert( { String::hash( "moccasin" ), Color::moccasin } );
	sColorMap.insert( { String::hash( "navajowhite" ), Color::navajowhite } );
	sColorMap.insert( { String::hash( "navy" ), Color::navy } );
	sColorMap.insert( { String::hash( "oldlace" ), Color::oldlace } );
	sColorMap.insert( { String::hash( "olive" ), Color::olive } );
	sColorMap.insert( { String::hash( "olivedrab" ), Color::olivedrab } );
	sColorMap.insert( { String::hash( "orange" ), Color::orange } );
	sColorMap.insert( { String::hash( "orangered" ), Color::orangered } );
	sColorMap.insert( { String::hash( "orchid" ), Color::orchid } );
	sColorMap.insert( { String::hash( "palegoldenrod" ), Color::palegoldenrod } );
	sColorMap.insert( { String::hash( "palegreen" ), Color::palegreen } );
	sColorMap.insert( { String::hash( "paleturquoise" ), Color::paleturquoise } );
	sColorMap.insert( { String::hash( "palevioletred" ), Color::palevioletred } );
	sColorMap.insert( { String::hash( "papayawhip" ), Color::papayawhip } );
	sColorMap.insert( { String::hash( "peachpuff" ), Color::peachpuff } );
	sColorMap.insert( { String::hash( "peru" ), Color::peru } );
	sColorMap.insert( { String::hash( "pink" ), Color::pink } );
	sColorMap.insert( { String::hash( "plum" ), Color::plum } );
	sColorMap.insert( { String::hash( "powderblue" ), Color::powderblue } );
	sColorMap.insert( { String::hash( "purple" ), Color::purple } );
	sColorMap.insert( { String::hash( "red" ), Color::red } );
	sColorMap.insert( { String::hash( "rosybrown" ), Color::rosybrown } );
	sColorMap.insert( { String::hash( "royalblue" ), Color::royalblue } );
	sColorMap.insert( { String::hash( "saddlebrown" ), Color::saddlebrown } );
	sColorMap.insert( { String::hash( "salmon" ), Color::salmon } );
	sColorMap.insert( { String::hash( "sandybrown" ), Color::sandybrown } );
	sColorMap.insert( { String::hash( "seagreen" ), Color::seagreen } );
	sColorMap.insert( { String::hash( "seashell" ), Color::seashell } );
	sColorMap.insert( { String::hash( "sienna" ), Color::sienna } );
	sColorMap.insert( { String::hash( "silver" ), Color::silver } );
	sColorMap.insert( { String::hash( "skyblue" ), Color::skyblue } );
	sColorMap.insert( { String::hash( "slateblue" ), Color::slateblue } );
	sColorMap.insert( { String::hash( "slategray" ), Color::slategray } );
	sColorMap.insert( { String::hash( "slategrey" ), Color::slategrey } );
	sColorMap.insert( { String::hash( "snow" ), Color::snow } );
	sColorMap.insert( { String::hash( "springgreen" ), Color::springgreen } );
	sColorMap.insert( { String::hash( "steelblue" ), Color::steelblue } );
	sColorMap.insert( { String::hash( "tan" ), Color::tan } );
	sColorMap.insert( { String::hash( "teal" ), Color::teal } );
	sColorMap.insert( { String::hash( "thistle" ), Color::thistle } );
	sColorMap.insert( { String::hash( "tomato" ), Color::tomato } );
	sColorMap.insert( { String::hash( "turquoise" ), Color::turquoise } );
	sColorMap.insert( { String::hash( "violet" ), Color::violet } );
	sColorMap.insert( { String::hash( "wheat" ), Color::wheat } );
	sColorMap.insert( { String::hash( "white" ), Color::white } );
	sColorMap.insert( { String::hash( "whitesmoke" ), Color::whitesmoke } );
	sColorMap.insert( { String::hash( "yellow" ), Color::yellow } );
	sColorMap.insert( { String::hash( "yellowgreen" ), Color::yellowgreen } );
}

}} // namespace EE::System
