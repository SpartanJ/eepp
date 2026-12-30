#include <eepp/core/string.hpp>
#include <eepp/core/utf.hpp>
#include <eepp/system/cpu.hpp>

#include <thirdparty/fast_float/include/fast_float/fast_float.h>
#define FTS_FUZZY_MATCH_IMPLEMENTATION
#include <thirdparty/fts_fuzzy_match/fts_fuzzy_match.h>
#include <thirdparty/simdutf/simdutf.h>
#include <thirdparty/utf8cpp/utf8.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory_resource>
#include <random>

#include <cpp-unicodelib/unicodelib.h>

// Floating-point to_chars: MSVC's STL, libstdc++ 11 and libc++ 14. Apple ships the libc++
// implementation in the OS library from macOS 13.3 and iOS 16.3.
#if defined( _MSC_VER ) || ( defined( _GLIBCXX_RELEASE ) && _GLIBCXX_RELEASE >= 11 )
#define STD_SUPPORTS_FLOAT_TO_CHARS
#elif defined( _LIBCPP_VERSION ) && _LIBCPP_VERSION >= 14000
#if defined( __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ )
#if __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 130300
#define STD_SUPPORTS_FLOAT_TO_CHARS
#endif
#elif defined( __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ )
#if __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ >= 160300
#define STD_SUPPORTS_FLOAT_TO_CHARS
#endif
#elif !defined( __APPLE__ )
#define STD_SUPPORTS_FLOAT_TO_CHARS
#endif
#endif

#ifndef STD_SUPPORTS_FLOAT_TO_CHARS
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#endif

#ifdef EE_ARCH_X86_64
#if defined( _MSC_VER )
#define COMPILER_MSVC 1
#include <intrin.h>
#elif ( defined( __GNUC__ ) || defined( __clang__ ) )
#define COMPILER_GCC_CLANG 1
#include <cpuid.h>
#endif
#endif

#if defined( EE_ARCH_X86_64 )
#if defined( _MSC_VER )
#include <intrin.h>
#elif defined( __GNUC__ ) || defined( __clang__ )
#include <emmintrin.h>
#include <immintrin.h>
#endif
#elif defined( EE_ARCH_ARM64 )
#include <arm_neon.h>
#endif

namespace EE {

static constexpr std::size_t SimdUtfConversionThreshold = 32;

static bool hasUtf8Bom( std::string_view string ) {
	return string.size() >= 3 && static_cast<Uint8>( string[0] ) == 0xEF &&
		   static_cast<Uint8>( string[1] ) == 0xBB && static_cast<Uint8>( string[2] ) == 0xBF;
}

static void decodeUtf8( std::string_view input, String::StringType& output, bool skipBom ) {
	if ( skipBom && hasUtf8Bom( input ) )
		input.remove_prefix( 3 );

	output.clear();
	if ( input.empty() )
		return;

	if ( input.size() < SimdUtfConversionThreshold ) {
		output.reserve( input.size() + 1 );
		Utf8::toUtf32( input.begin(), input.end(), std::back_inserter( output ) );
		return;
	}

	// UTF-32 cannot contain more code units than the UTF-8 input contains bytes.
	output.resize( input.size() );
	const std::size_t written =
		simdutf::convert_utf8_to_utf32( input.data(), input.size(), output.data() );
	if ( written != 0 ) {
		output.resize( written );
		return;
	}

	// Preserve the existing permissive behavior for malformed UTF-8.
	output.clear();
	Utf8::toUtf32( input.begin(), input.end(), std::back_inserter( output ) );
}

template <typename T> static bool _fromString( T& t, std::string_view s, int base = 10 ) {
	const char* begin = s.data();
	const char* end = s.data() + s.size();

	if constexpr ( std::is_integral_v<T> && std::is_signed_v<T> ) {
		long long value = 0;
		auto result = std::from_chars( begin, end, value, base );
		if ( result.ec == std::errc{} && result.ptr == end &&
			 value >= std::numeric_limits<T>::min() && value <= std::numeric_limits<T>::max() ) {
			t = static_cast<T>( value );
			return true;
		}
		return false;
	} else if constexpr ( std::is_integral_v<T> && std::is_unsigned_v<T> ) {
		unsigned long long value = 0;
		auto result = std::from_chars( begin, end, value, base );
		if ( result.ec == std::errc{} && result.ptr == end &&
			 value <= std::numeric_limits<T>::max() ) {
			t = static_cast<T>( value );
			return true;
		}
		return false;
	} else if constexpr ( (std::is_same_v<T, float> || std::is_same_v<T, double>)) {
		auto result = fast_float::from_chars( begin, end, t );
		bool res = result.ec == std::errc{} && result.ptr == end;
		return res;
	} else {
		T value;
		auto result = std::from_chars( begin, end, value, base );
		if ( result.ec == std::errc{} && result.ptr == end ) {
			t = static_cast<T>( value );
			return true;
		}
	}
}

template <class T> static std::string _toString( const T& value, size_t digitsAfterComma = 2 ) {
	char buffer[32];
	if constexpr ( (std::is_same_v<T, float> || std::is_same_v<T, double>)) {
		// A finite T has at most digits - min_exponent significant fractional digits (1074 for a
		// double, 149 for a float); later digits are zeros. The callers that pass a precision
		// strip trailing zeros, so clamping changes no output. It keeps the precision in
		// to_chars' int range and bounds the fallback buffer below.
		constexpr std::size_t maxFractionDigits =
			std::numeric_limits<T>::digits - std::numeric_limits<T>::min_exponent;
		const int precision = static_cast<int>( std::min( digitsAfterComma, maxFractionDigits ) );
#ifdef STD_SUPPORTS_FLOAT_TO_CHARS
		auto [ptr, ec] = std::to_chars( buffer, buffer + sizeof( buffer ), value,
										std::chars_format::fixed, precision );
		if ( ec == std::errc() )
			return std::string( buffer, ptr );
		if ( ec != std::errc::value_too_large )
			return {};
		// Rare: fixed notation needs up to max_exponent10 + 1 integer digits (309 for a double),
		// plus the sign, the dot and the requested decimals. Format straight into the result.
		std::string text( std::numeric_limits<T>::max_exponent10 + 3 + precision, '\0' );
		const auto wide = std::to_chars( text.data(), text.data() + text.size(), value,
										 std::chars_format::fixed, precision );
		if ( wide.ec != std::errc() )
			return {};
		text.resize( wide.ptr - text.data() );
		return text;
#else
		// Same output as to_chars: classic locale and exactly digitsAfterComma decimals.
		std::ostringstream ss;
		ss.imbue( std::locale::classic() );
		ss << std::fixed << std::setprecision( precision ) << value;
		return ss.str();
#endif
	} else {
		auto [ptr, ec] = std::to_chars( buffer, buffer + sizeof( buffer ), value );
		return ec == std::errc() ? std::string( buffer, ptr ) : std::string{};
	}
}

bool String::fromString( Int8& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Int16& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Int32& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Int64& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Uint8& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Uint16& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Uint32& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( Uint64& t, const std::string& s, int base ) {
	return fromString( t, std::string_view( s ), base );
}

bool String::fromString( float& t, const std::string& s ) {
	return fromString( t, std::string_view( s ) );
}

bool String::fromString( double& t, const std::string& s ) {
	return fromString( t, std::string_view( s ) );
}

bool String::fromString( Int8& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Int16& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Int32& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Int64& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Uint8& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Uint16& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Uint32& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( Uint64& t, std::string_view s, int base ) {
	return _fromString<>( t, s, base );
}

bool String::fromString( float& t, std::string_view s ) {
	return _fromString<>( t, s );
}

bool String::fromString( double& t, std::string_view s ) {
	return _fromString<>( t, s );
}

bool String::fromString( Int8& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Int16& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Int32& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Int64& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Uint8& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Uint16& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Uint32& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( Uint64& t, const String& s, int base ) {
	return _fromString<>( t, s.toUtf8(), base );
}

bool String::fromString( float& t, const String& s ) {
	return _fromString<>( t, s.toUtf8() );
}

bool String::fromString( double& t, const String& s ) {
	return _fromString<>( t, s.toUtf8() );
}

std::string String::toString( const Int8& i ) {
	return _toString<>( i );
}

std::string String::toString( const Int16& i ) {
	return _toString<>( i );
}

std::string String::toString( const Int32& i ) {
	return _toString<>( i );
}

std::string String::toString( const Int64& i ) {
	return _toString<>( i );
}

std::string String::toString( const Uint8& i ) {
	return _toString<>( i );
}

std::string String::toString( const Uint16& i ) {
	return _toString<>( i );
}

std::string String::toString( const Uint32& i ) {
	return _toString<>( i );
}

std::string String::toString( const Uint64& i ) {
	return _toString<>( i );
}

std::string String::toString( const float& i ) {
	return _toString<>( i );
}

std::string String::toString( const double& i ) {
	return _toString<>( i );
}

std::string String::toShortestString( const double& value ) {
#ifdef STD_SUPPORTS_FLOAT_TO_CHARS
	char buffer[32];
	const auto result =
		std::to_chars( buffer, buffer + sizeof( buffer ), value, std::chars_format::general );
	return std::string( buffer, result.ptr );
#else
	std::ostringstream stream;
	stream.imbue( std::locale::classic() );
	std::string text;
	for ( int precision = 1; precision <= std::numeric_limits<double>::max_digits10; ++precision ) {
		stream.str( {} );
		stream << std::setprecision( precision ) << value;
		text = stream.str();
		double roundTrip;
		if ( !std::isfinite( value ) || ( fromString( roundTrip, text ) && roundTrip == value ) )
			break;
	}
	return text;
#endif
}

std::string String::fromFloat( const Float& value, const std::string& append,
							   const std::string& prepend, size_t digitsAfterComma ) {
	// Most of the values converted are small whole numbers, as "0px": they need no decimals to be
	// written and removed later. The negative zero, and what isn't a number, take the other path.
	if ( value > -1000000.f && value < 1000000.f && !( value == 0.f && std::signbit( value ) ) ) {
		const int whole = static_cast<int>( value );
		if ( static_cast<Float>( whole ) == value ) {
			char digits[8];
			const auto end = std::to_chars( digits, digits + sizeof( digits ), whole ).ptr;
			std::string result;
			result.reserve( prepend.size() + ( end - digits ) + append.size() );
			result.append( prepend ).append( digits, end ).append( append );
			return result;
		}
	}
	std::string val( _toString( value, digitsAfterComma ) );
	numberCleanInPlace( val );
	return prepend + val + append;
}

std::string String::fromDouble( const double& value, const std::string& append,
								const std::string& prepend, size_t digitsAfterComma ) {
	std::string val( _toString( value, digitsAfterComma ) );
	numberCleanInPlace( val );
	return prepend + val + append;
}

const std::size_t String::InvalidPos = StringType::npos;

// Author:      Robert A. van Engelen, engelen@genivia.com
// Date:        August 5, 2019
// License:     The Code Project Open License (CPOL)
//              https://www.codeproject.com/info/cpol10.aspx

#define DOTGLOB 1
#define PATHSEP '/'
#define CASE( c, caseInsensitive ) ( caseInsensitive ? std::tolower( c ) : ( c ) )

bool String::globMatch( std::string_view text, std::string_view glob, bool caseInsensitive ) {
	size_t i = 0;
	size_t j = 0;
	size_t n = text.size();
	size_t m = glob.size();
	size_t text1_backup = std::string_view::npos;
	size_t glob1_backup = std::string_view::npos;
	size_t text2_backup = std::string_view::npos;
	size_t glob2_backup = std::string_view::npos;
	bool nodot = !DOTGLOB;
	// match pathname if glob contains a / otherwise match the basename
	if ( j + 1 < m && glob[j] == '/' ) {
		// if pathname starts with ./ then ignore these pairs
		while ( i + 1 < n && text[i] == '.' && text[i + 1] == PATHSEP )
			i += 2;
		// if pathname starts with a / then ignore it
		if ( i < n && text[i] == PATHSEP )
			i++;
		j++;
	} else if ( glob.find( '/' ) == std::string_view::npos ) {
		size_t sep = text.rfind( PATHSEP );
		if ( sep != std::string_view::npos )
			i = sep + 1;
	}
	while ( i < n ) {
		if ( j < m ) {
			switch ( glob[j] ) {
				case '*':
					// match anything except . after /
					if ( nodot && text[i] == '.' )
						break;
					if ( ++j < m && glob[j] == '*' ) {
						// trailing ** match everything after /
						if ( ++j >= m )
							return true;
						// ** followed by a / match zero or more directories
						if ( glob[j] != '/' )
							return false;
						// new **-loop, discard *-loop
						text1_backup = std::string_view::npos;
						glob1_backup = std::string_view::npos;
						text2_backup = i;
						glob2_backup = ++j;
						continue;
					}
					// trailing * matches everything except /
					text1_backup = i;
					glob1_backup = j;
					continue;
				case '?':
					// match anything except . after /
					if ( nodot && text[i] == '.' )
						break;
					// match any character except /
					if ( text[i] == PATHSEP )
						break;
					i++;
					j++;
					continue;
				case '[': {
					// match anything except . after /
					if ( nodot && text[i] == '.' )
						break;
					// match any character in [...] except /
					if ( text[i] == PATHSEP )
						break;
					int lastchr;
					bool matched = false;
					bool reverse = j + 1 < m && ( glob[j + 1] == '^' || glob[j + 1] == '!' );
					// inverted character class
					if ( reverse )
						j++;
					// match character class
					for ( lastchr = 256; ++j < m && glob[j] != ']';
						  lastchr = CASE( glob[j], caseInsensitive ) )
						if ( lastchr < 256 && glob[j] == '-' && j + 1 < m && glob[j + 1] != ']'
								 ? CASE( text[i], caseInsensitive ) <=
										   CASE( glob[++j], caseInsensitive ) &&
									   CASE( text[i], caseInsensitive ) >= lastchr
								 : CASE( text[i], caseInsensitive ) ==
									   CASE( glob[j], caseInsensitive ) )
							matched = true;
					if ( matched == reverse )
						break;
					i++;
					if ( j < m )
						j++;
					continue;
				}
				case '\\':
					// literal match \-escaped character
					if ( j + 1 < m )
						j++;
					// FALLTHROUGH
				default:
					// match the current non-NUL character
					if ( CASE( glob[j], caseInsensitive ) != CASE( text[i], caseInsensitive ) &&
						 !( glob[j] == '/' && text[i] == PATHSEP ) )
						break;
					// do not match a . with *, ? [] after /
					nodot = !DOTGLOB && glob[j] == '/';
					i++;
					j++;
					continue;
			}
		}
		if ( glob1_backup != std::string_view::npos && text[text1_backup] != PATHSEP ) {
			// *-loop: backtrack to the last * but do not jump over /
			i = ++text1_backup;
			j = glob1_backup;
			continue;
		}
		if ( glob2_backup != std::string_view::npos ) {
			// **-loop: backtrack to the last **
			i = ++text2_backup;
			j = glob2_backup;
			continue;
		}
		return false;
	}
	// ignore trailing stars
	while ( j < m && glob[j] == '*' )
		j++;
	// at end of text means success if nothing else is left to match
	return j >= m;
}

bool String::globMatch( const std::string_view& text, const std::vector<std::string>& globs,
						bool caseInsensitive ) {
	for ( const auto& glob : globs ) {
		if ( globMatch( text, glob, caseInsensitive ) )
			return true;
	}
	return false;
}

/*
 * Originally written by Joel Yliluoma <joel.yliluoma@iki.fi>
 * http://en.wikipedia.org/wiki/Talk:Boyer%E2%80%93Moore_string_search_algorithm#Common_functions
 *
 * Copyright (c) 2008 Joel Yliluoma
 * Copyright (c) 2010 Hongli Lai
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

static inline unsigned char asciiToLower( unsigned char c ) {
	return c >= 'A' && c <= 'Z' ? c + ( 'a' - 'A' ) : c;
}

static inline unsigned char asciiToUpper( unsigned char c ) {
	return c >= 'a' && c <= 'z' ? c - ( 'a' - 'A' ) : c;
}

static inline bool asciiEqualCaseInsensitive( unsigned char a, unsigned char b ) {
	return asciiToLower( a ) == asciiToLower( b );
}

static bool memEqualCaseInsensitiveAscii( const unsigned char* a, const unsigned char* b,
										  size_t len ) {
	for ( size_t i = 0; i < len; ++i ) {
		if ( !asciiEqualCaseInsensitive( a[i], b[i] ) )
			return false;
	}
	return true;
}

/* This function creates an occ table to be used by the search algorithms. */
/* It only needs to be created once per a needle to search. */
const String::BMH::OccTable String::BMH::createOccTable( const unsigned char* needle,
														 size_t needleLength,
														 bool caseInsensitive ) {
	OccTable occ( UCHAR_MAX + 1, needleLength );

	if ( needleLength >= 1 ) {
		const size_t needleLengthMinus1 = needleLength - 1;

		for ( size_t a = 0; a < needleLengthMinus1; ++a ) {
			const size_t shift = needleLengthMinus1 - a;
			const unsigned char c = needle[a];

			occ[c] = shift;

			if ( caseInsensitive ) {
				occ[asciiToLower( c )] = shift;
				occ[asciiToUpper( c )] = shift;
			}
		}
	}

	return occ;
}

size_t String::BMH::search( const unsigned char* haystack, size_t haystackLength,
							const unsigned char* needle, const size_t needleLength,
							const OccTable& occ, bool caseInsensitive ) {
	if ( needleLength > haystackLength )
		return haystackLength;

	if ( needleLength == 0 )
		return 0;

	if ( needleLength == 1 ) {
		if ( !caseInsensitive ) {
			const unsigned char* result =
				(const unsigned char*)std::memchr( haystack, *needle, haystackLength );
			return result ? size_t( result - haystack ) : haystackLength;
		}

		const unsigned char needleChar = asciiToLower( *needle );

		for ( size_t i = 0; i < haystackLength; ++i ) {
			if ( asciiToLower( haystack[i] ) == needleChar )
				return i;
		}

		return haystackLength;
	}

	const size_t needleLengthMinus1 = needleLength - 1;
	const unsigned char lastNeedleChar = needle[needleLengthMinus1];

	size_t haystackPosition = 0;

	if ( !caseInsensitive ) {
		while ( haystackPosition <= haystackLength - needleLength ) {
			const unsigned char occChar = haystack[haystackPosition + needleLengthMinus1];

			// The author modified this part. Original algorithm matches needle right-to-left.
			// This code calls memcmp() (usually matches left-to-right) after matching the last
			// character, thereby incorporating some ideas from
			// "Tuning the Boyer-Moore-Horspool String Searching Algorithm"
			// by Timo Raita, 1992.
			if ( lastNeedleChar == occChar &&
				 std::memcmp( needle, haystack + haystackPosition, needleLengthMinus1 ) == 0 ) {
				return haystackPosition;
			}

			haystackPosition += occ[occChar];
		}
	} else {
		const unsigned char lastNeedleCharLower = asciiToLower( lastNeedleChar );

		while ( haystackPosition <= haystackLength - needleLength ) {
			const unsigned char occChar = haystack[haystackPosition + needleLengthMinus1];

			if ( lastNeedleCharLower == asciiToLower( occChar ) &&
				 memEqualCaseInsensitiveAscii( needle, haystack + haystackPosition,
											   needleLengthMinus1 ) ) {
				return haystackPosition;
			}

			haystackPosition += occ[occChar];
		}
	}

	return haystackLength;
}

Int64 String::BMH::find( const std::string& haystack, const std::string& needle,
						 const size_t& haystackOffset, const OccTable& occ, bool caseInsensitive ) {
	if ( haystackOffset > haystack.size() )
		return -1;

	size_t result = search(
		reinterpret_cast<const unsigned char*>( haystack.data() ) + haystackOffset,
		haystack.size() - haystackOffset, reinterpret_cast<const unsigned char*>( needle.data() ),
		needle.size(), occ, caseInsensitive );

	return result == haystack.size() - haystackOffset
			   ? -1
			   : static_cast<Int64>( haystackOffset + result );
}

Int64 String::BMH::find( const std::string& haystack, const std::string& needle,
						 const size_t& haystackOffset, bool caseInsensitive ) {
	const auto occ = createOccTable( reinterpret_cast<const unsigned char*>( needle.data() ),
									 needle.size(), caseInsensitive );

	return find( haystack, needle, haystackOffset, occ, caseInsensitive );
}

Int64 String::BMH::find( std::string_view haystack, std::string_view needle,
						 const size_t& haystackOffset, const OccTable& occ, bool caseInsensitive ) {
	if ( haystackOffset > haystack.size() )
		return -1;

	size_t result = search(
		reinterpret_cast<const unsigned char*>( haystack.data() ) + haystackOffset,
		haystack.size() - haystackOffset, reinterpret_cast<const unsigned char*>( needle.data() ),
		needle.size(), occ, caseInsensitive );

	return result == haystack.size() - haystackOffset
			   ? -1
			   : static_cast<Int64>( haystackOffset + result );
}

Int64 String::BMH::find( std::string_view haystack, std::string_view needle,
						 const size_t& haystackOffset, bool caseInsensitive ) {
	const auto occ = createOccTable( reinterpret_cast<const unsigned char*>( needle.data() ),
									 needle.size(), caseInsensitive );

	return find( haystack, needle, haystackOffset, occ, caseInsensitive );
}

template <typename Output, typename Input> static Output escapeStringSequence( const Input& str ) {
	Output output;
	output.reserve( str.size() );
	for ( size_t i = 0; i < str.size(); ++i ) {
		switch ( str[i] ) {
			case '\r':
				output += "\\r";
				break;
			case '\t':
				output += "\\t";
				break;
			case '\n':
				output += "\\n";
				break;
			case '\a':
				output += "\\a";
				break;
			case '\b':
				output += "\\b";
				break;
			case '\f':
				output += "\\f";
				break;
			case '\v':
				output += "\\v";
				break;
			default: {
				output += str[i];
				break;
			}
		}
	}
	return output;
}

String String::escape( const String& str ) {
	return escapeStringSequence<String>( str );
}

std::string String::escape( std::string_view str ) {
	return escapeStringSequence<std::string>( str );
}

String String::unescape( const String& str ) {
	String output;
	bool lastWasEscape = false;
	bool lastInsertedEscape = false;

	for ( size_t i = 0; i < str.size(); i++ ) {
		lastWasEscape = lastWasEscape && !lastInsertedEscape;
		lastInsertedEscape = false;

		if ( lastWasEscape ) {
			switch ( str[i] ) {
				case '\\':
					output.push_back( '\\' );
					lastInsertedEscape = true;
					break;
				case 'r':
					output.push_back( '\r' );
					break;
				case 't':
					output.push_back( '\t' );
					break;
				case 'n':
					output.push_back( '\n' );
					break;
				case '\'':
					output.push_back( '\'' );
					break;
				case '"':
					output.push_back( '"' );
					break;
				case '?':
					output.push_back( '\?' );
					break;
				case 'a':
					output.push_back( '\a' );
					break;
				case 'b':
					output.push_back( '\b' );
					break;
				case 'f':
					output.push_back( '\f' );
					break;
				case 'v':
					output.push_back( '\v' );
					break;
				case 'x': {
					size_t len = 2;
					if ( i + len < str.size() ) {
						std::string buffer;
						for ( i = i + 1; i < str.size(); i++ )
							if ( std::isxdigit( str[i] ) ) {
								buffer.push_back( str[i] );
							} else {
								break;
							}
						if ( buffer.size() >= len ) {
							Uint32 value;
							if ( String::fromString( value, buffer, 16 ) )
								output.push_back( value );
						}
					}
					break;
				}
				case 'u':
				case 'U': {
					size_t len = str[i] == 'u' ? 4 : 8;
					if ( i + len < str.size() ) {
						size_t to = i + len;
						std::string buffer;
						for ( i = i + 1; i <= to; i++ ) {
							if ( std::isxdigit( str[i] ) ) {
								buffer.push_back( str[i] );
							}
						}
						if ( buffer.size() == len ) {
							Uint32 value;
							if ( String::fromString( value, buffer, 16 ) )
								output.push_back( value );
						}
					}
					break;
				}
				case '0':
				case '1':
				case '2':
				case '3':
				case '4':
				case '5':
				case '6':
				case '7':
				case '8': {
					size_t to = eemin( (size_t)i + 3, str.size() );
					std::string buffer;
					for ( ; i < to; i++ ) {
						if ( ( str[i] >= '0' && str[i] <= '8' ) ) {
							buffer.push_back( str[i] );
						} else {
							break;
						}
					}
					if ( buffer.size() <= 3 ) {
						Uint32 value;
						if ( String::fromString( value, buffer, 8 ) )
							output.push_back( value );
					}
					break;
				}
				default: {
					output.push_back( '\\' );
					output.push_back( str[i] );
					break;
				}
			}
		} else if ( str[i] != '\\' ) {
			output.push_back( str[i] );
		}

		lastWasEscape = str[i] == '\\';
	}
	return output;
}

std::string String::unescape( std::string_view str ) {
	std::string output;
	output.reserve( str.size() );
	for ( size_t i = 0; i < str.size(); ++i ) {
		if ( str[i] != '\\' || i + 1 >= str.size() ) {
			output += str[i];
			continue;
		}

		const char escaped = str[++i];
		switch ( escaped ) {
			case '\\':
			case '\'':
			case '"':
			case '?':
				output += escaped;
				break;
			case 'r':
				output += '\r';
				break;
			case 't':
				output += '\t';
				break;
			case 'n':
				output += '\n';
				break;
			case 'a':
				output += '\a';
				break;
			case 'b':
				output += '\b';
				break;
			case 'f':
				output += '\f';
				break;
			case 'v':
				output += '\v';
				break;
			default:
				if ( escaped < '0' || escaped > '7' ) {
					output += '\\';
					output += escaped;
					break;
				}
				unsigned char value = static_cast<unsigned char>( escaped - '0' );
				for ( int digit = 1;
					  digit < 3 && i + 1 < str.size() && str[i + 1] >= '0' && str[i + 1] <= '7';
					  ++digit ) {
					value = static_cast<unsigned char>( value * 8 + str[++i] - '0' );
				}
				output += static_cast<char>( value );
				break;
		}
	}
	return output;
}

String::HashType String::hash( const std::string& str ) {
	return String::hash( str.c_str() );
}

String::HashType String::hash( const std::string_view& str ) {
	return String::hash( str.data(), str.length() );
}

String::HashType String::hash( const String& str ) {
	return String::hash( reinterpret_cast<const char*>( str.mString.data() ),
						 str.size() * sizeof( String::StringBaseType ) );
}

String::HashType String::hashToLower( const std::string& str ) {
	return String::hashToLower( str.c_str(), str.length() );
}

String::HashType String::hashToLower( const std::string_view& str ) {
	return String::hashToLower( str.data(), str.length() );
}

String::HashType String::hashToLower( const String::View& str ) {
	String::HashType hash = 5381;
	for ( size_t i = 0; i < str.size(); ++i ) {
		int c = str[i];
		hash = ( ( hash << 5 ) + hash ) + ( c >= 'A' && c <= 'Z' ? c + 32 : c );
	}
	return hash;
}

String::HashType String::hashToLower( const String& str ) {
	return String::hashToLower( str.view() );
}

bool String::isCharacter( const int& value ) {
	return ( value >= 32 && value <= 126 ) || ( value >= 161 && value <= 255 ) || ( value == 9 );
}

bool String::isNumber( const int& value, bool AllowDot, bool AllowScientific ) {
	if ( AllowScientific )
		return ( value >= 48 && value <= 57 ) || value == 46 || value == 101 || value == 69 ||
			   value == 45 || value == 43;
	if ( AllowDot )
		return ( value >= 48 && value <= 57 ) || value == 46;
	return value >= 48 && value <= 57;
}

bool String::isNumber( const std::string& value, bool AllowDot, bool AllowScientific ) {
	return isNumber( std::string_view( value ), AllowDot, AllowScientific );
}

bool String::isNumber( const char* value, bool AllowDot, bool AllowScientific ) {
	return isNumber( std::string_view( value ? value : "" ), AllowDot, AllowScientific );
}

bool String::isNumber( std::string_view value, bool AllowDot, bool AllowScientific ) {
	if ( AllowScientific ) {
		Float t;
		return fromString( t, value );
	}
	for ( auto& val : value ) {
		if ( !isNumber( val, AllowDot ) )
			return false;
	}
	return true;
}

bool String::isLetter( const int& value ) {
	return ( ( ( value >= 65 && value <= 90 ) || ( value >= 97 && value <= 122 ) ||
			   ( value >= 192 && value <= 255 ) ) &&
			 ( value != 215 ) && ( value != 247 ) );
}

bool String::isAlphaNum( const int& value ) {
	return isLetter( value ) || isNumber( value );
}

bool String::isHexNotation( const std::string& value, const std::string& withPrefix ) {
	if ( !withPrefix.empty() && !String::startsWith( value, withPrefix ) ) {
		return false;
	}
	return value.find_first_not_of( "0123456789abcdefABCDEF", withPrefix.size() ) ==
		   std::string::npos;
}

std::vector<String> String::split( const String& str, const StringBaseType& delim,
								   const bool& pushEmptyString, const bool& keepDelim ) {
	if ( str.empty() )
		return {};
	std::vector<String> cont;
	std::size_t current, previous = 0;
	current = str.find( delim );
	while ( current != String::InvalidPos ) {
		String substr( str.substr( previous, current - previous ) );
		if ( pushEmptyString || !substr.empty() )
			cont.emplace_back( std::move( substr ) );
		previous = current + 1;
		current = str.find( delim, previous );
	}
	String substr( str.substr( previous, current - previous ) );
	if ( pushEmptyString || !substr.empty() )
		cont.emplace_back( std::move( substr ) );
	if ( keepDelim ) {
		for ( size_t i = 0; i < cont.size(); i++ ) {
			if ( i != cont.size() - 1 ||
				 ( str.lastChar() == delim && cont[cont.size() - 1].lastChar() != delim ) )
				cont[i].push_back( delim );
			if ( cont[cont.size() - 1].empty() )
				cont.pop_back();
		}
	}
	return cont;
}

std::vector<std::string> String::split( const std::string& str, const Int8& delim,
										const bool& pushEmptyString, const bool& keepDelim ) {
	if ( str.empty() )
		return {};
	std::vector<std::string> cont;
	std::size_t current, previous = 0;
	current = str.find( delim );
	while ( current != std::string::npos ) {
		if ( (Int64)current - (Int64)previous < 0 ) {
			std::cerr << "String::split fatal error: current " << current << " previous "
					  << previous << " with str " << str << " delim " << delim
					  << " pushEmptyString " << pushEmptyString << " keepDelim " << keepDelim
					  << "\n";
			return cont;
		}
		std::string substr( str.substr( previous, current - previous ) );
		if ( pushEmptyString || !substr.empty() )
			cont.emplace_back( std::move( substr ) );
		previous = current + 1;
		current = str.find( delim, previous );
	}
	std::string substr( str.substr( previous, current - previous ) );
	if ( pushEmptyString || !substr.empty() )
		cont.emplace_back( std::move( substr ) );
	if ( keepDelim ) {
		for ( size_t i = 0; i < cont.size(); i++ ) {
			if ( i != cont.size() - 1 ||
				 ( !str.empty() && str[str.size() - 1] == delim && !cont.empty() &&
				   !cont[cont.size() - 1].empty() &&
				   cont[cont.size() - 1][cont[cont.size() - 1].size() - 1] != delim ) )
				cont[i].push_back( delim );
			if ( cont[cont.size() - 1].empty() )
				cont.pop_back();
		}
	}
	return cont;
}

std::vector<std::string_view> String::split( const std::string_view& str, const Int8& delim,
											 const bool& pushEmptyString ) {
	if ( str.empty() )
		return {};
	std::vector<std::string_view> cont;
	std::size_t current, previous = 0;
	current = str.find( delim );
	while ( current != std::string::npos ) {
		if ( (Int64)current - (Int64)previous < 0 ) {
			std::cerr << "String::split fatal error: current " << current << " previous "
					  << previous << " with str " << str << " delim " << delim
					  << " pushEmptyString " << pushEmptyString << "\n";
			return cont;
		}
		std::string_view substr( str.substr( previous, current - previous ) );
		if ( pushEmptyString || !substr.empty() )
			cont.emplace_back( std::move( substr ) );
		previous = current + 1;
		current = str.find( delim, previous );
	}
	std::string_view substr( str.substr( previous, current - previous ) );
	if ( pushEmptyString || !substr.empty() )
		cont.emplace_back( std::move( substr ) );
	return cont;
}

std::vector<String> String::split( const StringBaseType& delim, const bool& pushEmptyString,
								   const bool& keepDelim ) const {
	return String::split( *this, delim, pushEmptyString, keepDelim );
}

std::string String::getFirstLine( const std::string& string ) {
	auto pos = string.find_first_of( '\n' );
	if ( pos == std::string::npos )
		return string;
	return string.substr( 0, pos );
}

String String::getFirstLine() {
	auto pos = find_first_of( '\n' );
	if ( pos == String::InvalidPos )
		return *this;
	return substr( 0, pos );
}

std::vector<std::string> String::split( const std::string& str, const std::string& delims,
										const std::string& delimsPreserve, const std::string& quote,
										const bool& removeQuotes ) {
	std::vector<std::string> tokens;
	if ( str.empty() || ( delims.empty() && delimsPreserve.empty() ) ) {
		return tokens;
	}

	std::string allDelims = delims + delimsPreserve + quote;

	std::string::size_type tokenStart = 0;
	std::string::size_type tokenEnd = str.find_first_of( allDelims, tokenStart );
	std::string::size_type tokenLen = 0;
	std::string token;
	while ( true ) {
		bool fromQuote = false;
		while ( tokenEnd != std::string::npos &&
				quote.find_first_of( str[tokenEnd] ) != std::string::npos ) {
			if ( str[tokenEnd] == '(' ) {
				tokenEnd = findCloseBracket( str, tokenEnd, '(', ')' );
			} else if ( str[tokenEnd] == '[' ) {
				tokenEnd = findCloseBracket( str, tokenEnd, '[', ']' );
			} else if ( str[tokenEnd] == '{' ) {
				tokenEnd = findCloseBracket( str, tokenEnd, '{', '}' );
			} else {
				fromQuote = true;
				tokenEnd = str.find_first_of( str[tokenEnd], tokenEnd + 1 );
			}
			if ( tokenEnd != std::string::npos ) {
				tokenEnd = str.find_first_of( allDelims, tokenEnd + 1 );
			}
		}

		if ( tokenEnd == std::string::npos ) {
			tokenLen = std::string::npos;
		} else {
			tokenLen = tokenEnd - tokenStart;
		}

		token = str.substr( tokenStart, tokenLen );
		if ( !token.empty() ) {
			if ( fromQuote && removeQuotes && token.size() > 2 )
				token = token.substr( 1, token.size() - 2 );
			tokens.push_back( token );
		}
		if ( tokenEnd != std::string::npos && !delimsPreserve.empty() &&
			 delimsPreserve.find_first_of( str[tokenEnd] ) != std::string::npos ) {
			tokens.push_back( str.substr( tokenEnd, 1 ) );
		}

		tokenStart = tokenEnd;
		if ( tokenStart == std::string::npos )
			break;
		tokenStart++;
		if ( tokenStart == str.length() )
			break;
		tokenEnd = str.find_first_of( allDelims, tokenStart );
	}

	return tokens;
}

void String::splitCb( std::function<bool( std::string_view )> fnCb, const std::string& str,
					  const std::string& delims, const std::string& delimsPreserve,
					  const std::string& quote, const bool& removeQuotes ) {
	if ( str.empty() || ( delims.empty() && delimsPreserve.empty() ) )
		return;

	std::string allDelims = delims + delimsPreserve + quote;

	std::string::size_type tokenStart = 0;
	std::string::size_type tokenEnd = str.find_first_of( allDelims, tokenStart );
	std::string::size_type tokenLen = 0;
	std::string_view token;
	while ( true ) {
		bool fromQuote = false;
		while ( tokenEnd != std::string::npos &&
				quote.find_first_of( str[tokenEnd] ) != std::string::npos ) {
			if ( str[tokenEnd] == '(' ) {
				tokenEnd = findCloseBracket( str, tokenEnd, '(', ')' );
			} else if ( str[tokenEnd] == '[' ) {
				tokenEnd = findCloseBracket( str, tokenEnd, '[', ']' );
			} else if ( str[tokenEnd] == '{' ) {
				tokenEnd = findCloseBracket( str, tokenEnd, '{', '}' );
			} else {
				fromQuote = true;
				tokenEnd = str.find_first_of( str[tokenEnd], tokenEnd + 1 );
			}
			if ( tokenEnd != std::string::npos ) {
				tokenEnd = str.find_first_of( allDelims, tokenEnd + 1 );
			}
		}

		if ( tokenEnd == std::string::npos ) {
			tokenLen = std::string::npos;
		} else {
			tokenLen = tokenEnd - tokenStart;
		}

		token = std::string_view{ str }.substr( tokenStart, tokenLen );
		if ( !token.empty() ) {
			if ( fromQuote && removeQuotes && token.size() > 2 )
				token = token.substr( 1, token.size() - 2 );
			if ( !fnCb( token ) )
				return;
		}
		if ( tokenEnd != std::string::npos && !delimsPreserve.empty() &&
			 delimsPreserve.find_first_of( str[tokenEnd] ) != std::string::npos ) {
			if ( !fnCb( std::string_view{ str }.substr( tokenEnd, 1 ) ) )
				return;
		}

		tokenStart = tokenEnd;
		if ( tokenStart == std::string::npos )
			break;
		tokenStart++;
		if ( tokenStart == str.length() )
			break;
		tokenEnd = str.find_first_of( allDelims, tokenStart );
	}
}

std::string String::join( const std::vector<std::string>& strArray, const Int8& joinchar,
						  const bool& appendLastJoinChar ) {
	size_t s = strArray.size();
	std::string str;

	if ( s > 0 ) {
		for ( size_t i = 0; i < s; i++ ) {
			str += strArray[i];

			if ( i != s - 1 || appendLastJoinChar ) {
				str += joinchar;
			}
		}
	}

	return str;
}

String String::join( const std::vector<String>& strArray, const Int8& joinchar,
					 const bool& appendLastJoinChar ) {
	size_t s = strArray.size();
	String str;

	if ( s > 0 ) {
		for ( size_t i = 0; i < s; i++ ) {
			str += strArray[i];

			if ( joinchar >= 0 && ( i != s - 1 || appendLastJoinChar ) ) {
				str += joinchar;
			}
		}
	}

	return str;
}

std::string String::join( const std::vector<const char*>& strArray, const Int8& joinchar,
						  const bool& appendLastJoinChar ) {
	size_t s = strArray.size();
	std::string str;

	if ( s > 0 ) {
		for ( size_t i = 0; i < s; i++ ) {
			if ( strArray[i] == nullptr )
				continue;
			str += strArray[i];

			if ( joinchar >= 0 && ( i != s - 1 || appendLastJoinChar ) ) {
				str += joinchar;
			}
		}
	}

	return str;
}

std::string String::lTrim( const std::string& str, char character ) {
	std::string::size_type pos1 = str.find_first_not_of( character );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( pos1 );
}

std::string String::rTrim( const std::string& str, char character ) {
	std::string::size_type pos1 = str.find_last_not_of( character );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

std::string String::trim( const std::string& str, char character ) {
	std::string::size_type pos1 = str.find_first_not_of( character );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == std::string::npos )
		return {};
	std::string::size_type pos2 = str.find_last_not_of( character );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

std::string_view String::lTrim( const std::string_view& str, char character ) {
	std::string::size_type pos1 = str.find_first_not_of( character );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( pos1 );
}

std::string_view String::rTrim( const std::string_view& str, char character ) {
	std::string::size_type pos1 = str.find_last_not_of( character );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

std::string_view String::trim( const std::string_view& str, char character ) {
	std::string::size_type pos1 = str.find_first_not_of( character );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == std::string::npos )
		return {};
	std::string::size_type pos2 = str.find_last_not_of( character );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

String::View String::lTrim( const String::View& str, char character ) {
	String::View::size_type pos1 = str.find_first_not_of( character );
	if ( pos1 == String::View::npos )
		return {};
	return str.substr( pos1 );
}

String::View String::rTrim( const String::View& str, char character ) {
	String::View::size_type pos1 = str.find_last_not_of( character );
	if ( pos1 == String::View::npos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

String::View String::trim( const String::View& str, char character ) {
	String::View::size_type pos1 = str.find_first_not_of( character );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == String::View::npos )
		return {};
	String::View::size_type pos2 = str.find_last_not_of( character );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

void String::trimInPlace( std::string& str, char character ) {
	// Trim only if there's something to trim
	if ( !str.empty() && ( str[0] == character || str[str.size() - 1] == character ) )
		str = trim( str, character );
}

String String::lTrim( const String& str, char character ) {
	StringType::size_type pos1 = str.find_first_not_of( character );
	if ( pos1 == String::InvalidPos )
		return {};
	return str.substr( pos1 );
}

String String::rTrim( const String& str, char character ) {
	StringType::size_type pos1 = str.find_last_not_of( character );
	if ( pos1 == String::InvalidPos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

String String::trim( const String& str, char character ) {
	StringType::size_type pos1 = str.find_first_not_of( character );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == String::InvalidPos )
		return {};
	StringType::size_type pos2 = str.find_last_not_of( character );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

void String::trimInPlace( String& str, char character ) {
	str = trim( str, character );
}

std::string String::lTrim( const std::string& str, std::string_view characters ) {
	std::string::size_type pos1 = str.find_first_not_of( characters );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( pos1 );
}

std::string String::rTrim( const std::string& str, std::string_view characters ) {
	std::string::size_type pos1 = str.find_last_not_of( characters );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

std::string String::trim( const std::string& str, std::string_view characters ) {
	std::string::size_type pos1 = str.find_first_not_of( characters );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == std::string::npos )
		return {};
	std::string::size_type pos2 = str.find_last_not_of( characters );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

std::string_view String::lTrim( const std::string_view& str, std::string_view characters ) {
	std::string::size_type pos1 = str.find_first_not_of( characters );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( pos1 );
}

std::string_view String::rTrim( const std::string_view& str, std::string_view characters ) {
	std::string::size_type pos1 = str.find_last_not_of( characters );
	if ( pos1 == std::string::npos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

std::string_view String::trim( const std::string_view& str, std::string_view characters ) {
	std::string::size_type pos1 = str.find_first_not_of( characters );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == std::string::npos )
		return {};
	std::string::size_type pos2 = str.find_last_not_of( characters );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

String::View String::lTrim( const String::View& str, String::View characters ) {
	String::View::size_type pos1 = str.find_first_not_of( characters );
	if ( pos1 == String::View::npos )
		return {};
	return str.substr( pos1 );
}

String::View String::rTrim( const String::View& str, String::View characters ) {
	String::View::size_type pos1 = str.find_last_not_of( characters );
	if ( pos1 == String::View::npos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

String::View String::trim( const String::View& str, String::View characters ) {
	String::View::size_type pos1 = str.find_first_not_of( characters );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == String::View::npos )
		return {};
	String::View::size_type pos2 = str.find_last_not_of( characters );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

void String::trimInPlace( std::string& str, std::string_view characters ) {
	str = trim( str, characters );
}

String String::lTrim( const String& str, std::string_view characters ) {
	StringType::size_type pos1 = str.find_first_not_of( characters );
	if ( pos1 == String::InvalidPos )
		return {};
	return str.substr( pos1 );
}

String String::rTrim( const String& str, std::string_view characters ) {
	StringType::size_type pos1 = str.find_last_not_of( characters );
	if ( pos1 == String::InvalidPos )
		return {};
	return str.substr( 0, pos1 + 1 );
}

String String::trim( const String& str, std::string_view characters ) {
	StringType::size_type pos1 = str.find_first_not_of( characters );
	// A string made only of separators has nothing left once trimmed.
	if ( pos1 == String::InvalidPos )
		return {};
	StringType::size_type pos2 = str.find_last_not_of( characters );
	return str.substr( pos1, pos2 - pos1 + 1 );
}

void String::trimInPlace( String& str, std::string_view characters ) {
	str = trim( str, characters );
}

void String::toUpperInPlace( std::string& str ) {
	std::transform( str.begin(), str.end(), str.begin(), (int ( * )( int ))std::toupper );
}

std::string String::toUpper( std::string str ) {
	for ( std::string::iterator i = str.begin(); i != str.end(); ++i )
		*i = static_cast<char>( std::toupper( *i ) );
	return str;
}

void String::toLowerInPlace( std::string& str ) {
	std::transform( str.begin(), str.end(), str.begin(), (int ( * )( int ))std::tolower );
}

void String::capitalizeInPlace( std::string& str ) {
	char last = ' ';
	for ( std::string::iterator i = str.begin(); i != str.end(); ++i ) {
		if ( isspace( last ) || last == '.' )
			*i = toupper( *i );
		last = *i;
	}
}

std::string String::toLower( std::string str ) {
	for ( std::string::iterator i = str.begin(); i != str.end(); ++i )
		*i = static_cast<char>( std::tolower( *i ) );
	return str;
}

std::string String::capitalize( std::string str ) {
	char last = ' ';
	for ( std::string::iterator i = str.begin(); i != str.end(); ++i ) {
		if ( isspace( last ) || last == '.' )
			*i = toupper( *i );
		last = *i;
	}
	return str;
}

String String::toUpper( const String& str ) {
	String cpy( str );
	cpy.toUpper();
	return cpy;
}

String String::toLower( const String& str ) {
	String cpy( str );
	cpy.toLower();
	return cpy;
}

String String::capitalize( const String& str ) {
	String cpy( str );
	cpy.capitalize();
	return cpy;
}

String& String::toLower() {
	for ( StringType::iterator i = mString.begin(); i != mString.end(); ++i )
		*i = static_cast<Uint32>( std::tolower( *i ) );
	return *this;
}

String& String::toUpper() {
	for ( StringType::iterator i = mString.begin(); i != mString.end(); ++i )
		*i = static_cast<Uint32>( std::toupper( *i ) );
	return *this;
}

String& String::capitalize() {
	String::StringBaseType last = ' ';
	for ( StringType::iterator i = mString.begin(); i != mString.end(); ++i ) {
		if ( isspace( last ) || last == '.' )
			*i = toupper( *i );
		last = *i;
	}
	return *this;
}

String& String::escape() {
	this->assign( String::escape( *this ) );
	return *this;
}

String& String::unescape() {
	this->assign( String::unescape( *this ) );
	return *this;
}

String::StringBaseType String::lastChar() const {
	return mString.empty() ? std::numeric_limits<StringBaseType>::max()
						   : mString[mString.size() - 1];
}

// Lite (https://github.com/rxi/lite) fuzzy match implementation
template <typename T>
constexpr int tFuzzyMatch( const T* str, const T* ptn, bool allowUneven, bool permissive ) {
	int score = 0;
	int run = 0;
	while ( *str && *ptn ) {
		while ( *str == ' ' )
			str++;
		while ( *ptn == ' ' )
			ptn++;
		if ( std::tolower( *str ) == std::tolower( *ptn ) ) {
			score += run * 10 - ( *str != *ptn );
			run++;
			ptn++;
		} else {
			score -= 10;
			run = 0;
		}
		str++;
	}
	if ( *ptn && !allowUneven )
		return INT_MIN;
	return score - ( permissive ? 0 : strlen( str ) );
}

int String::fuzzyMatchSimple( const std::string& pattern, const std::string& string,
							  bool allowUneven, bool permissive ) {
	return tFuzzyMatch<char>( string.c_str(), pattern.c_str(), allowUneven, permissive );
}

int String::fuzzyMatch( const std::string& pattern, const std::string& string ) {
	int score = std::numeric_limits<int>::min();
	uint8_t matches[256];
	fts::fuzzy_match( pattern.c_str(), string.c_str(), score, matches, sizeof( matches ) );
	return score;
}

std::vector<Uint8> String::stringToUint8( const std::string& str ) {
	return std::vector<Uint8>( str.begin(), str.end() );
}

std::string String::Uint8ToString( const std::vector<Uint8>& v ) {
	return std::string( v.begin(), v.end() );
}

void String::strCopy( char* Dst, const char* Src, unsigned int DstSize ) {
	strncpy( Dst, Src, DstSize );
}

bool String::startsWith( const std::string& haystack, const std::string& needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin() );
}

bool String::startsWith( const String& haystack, const String& needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin() );
}

bool String::startsWith( String::View haystack, String::View needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin() );
}

bool String::startsWith( const char* haystack, const char* needle ) {
	return strncmp( needle, haystack, strlen( needle ) ) == 0;
}

bool String::startsWith( std::string_view haystack, std::string_view needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin() );
}

bool String::istartsWith( const std::string& haystack, const std::string& needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin(), []( char c1, char c2 ) {
			   return std::tolower( c1 ) == std::tolower( c2 );
		   } );
}

bool String::istartsWith( const String& haystack, const String& needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin(),
					   []( String::StringBaseType c1, String::StringBaseType c2 ) {
						   return std::tolower( c1 ) == std::tolower( c2 );
					   } );
}

bool String::istartsWith( String::View haystack, String::View needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin(),
					   []( String::StringBaseType c1, String::StringBaseType c2 ) {
						   return std::tolower( c1 ) == std::tolower( c2 );
					   } );
}

bool String::istartsWith( const char* haystack, const char* needle ) {
	size_t needleLen = strlen( needle );
	if ( needleLen > strlen( haystack ) )
		return false;
	return std::equal( needle, needle + needleLen, haystack, []( char c1, char c2 ) {
		return std::tolower( c1 ) == std::tolower( c2 );
	} );
}

bool String::istartsWith( std::string_view haystack, std::string_view needle ) {
	return needle.length() <= haystack.length() &&
		   std::equal( needle.begin(), needle.end(), haystack.begin(), []( char c1, char c2 ) {
			   return std::tolower( c1 ) == std::tolower( c2 );
		   } );
}

bool String::endsWith( const std::string& haystack, const std::string& needle ) {
	return needle.length() <= haystack.length() &&
		   haystack.compare( haystack.size() - needle.size(), needle.size(), needle ) == 0;
}

bool String::endsWith( const String& haystack, const String& needle ) {
	return needle.length() <= haystack.length() &&
		   haystack.compare( haystack.size() - needle.size(), needle.size(), needle ) == 0;
}

bool String::endsWith( String::View haystack, String::View needle ) {
	return needle.length() <= haystack.length() &&
		   haystack.compare( haystack.size() - needle.size(), needle.size(), needle ) == 0;
}

bool String::contains( const std::string& haystack, const std::string& needle ) {
	return haystack.find( needle ) != std::string::npos;
}

bool String::contains( const String& haystack, const String& needle ) {
	return haystack.find( needle ) != String::InvalidPos;
}

bool String::contains( std::string_view haystack, std::string_view needle ) {
	return haystack.find( needle ) != String::InvalidPos;
}

bool String::icontains( const std::string& haystack, const std::string& needle ) {
	return std::search( haystack.begin(), haystack.end(), needle.begin(), needle.end(),
						[]( char ch1, char ch2 ) {
							return std::tolower( ch1 ) == std::tolower( ch2 );
						} ) != haystack.end();
}

bool String::icontains( const String& haystack, const String& needle ) {
	return std::search( haystack.begin(), haystack.end(), needle.begin(), needle.end(),
						[]( String::StringBaseType ch1, String::StringBaseType ch2 ) {
							return std::tolower( ch1 ) == std::tolower( ch2 );
						} ) != haystack.end();
}

bool String::icontains( std::string_view haystack, std::string_view needle ) {
	return std::search( haystack.begin(), haystack.end(), needle.begin(), needle.end(),
						[]( char ch1, char ch2 ) {
							return std::tolower( ch1 ) == std::tolower( ch2 );
						} ) != haystack.end();
}

void String::replaceAll( std::string& target, std::string_view that, std::string_view with ) {
	std::string::size_type pos = 0;

	while ( ( pos = target.find( that, pos ) ) != std::string::npos ) {
		target.erase( pos, that.length() );
		target.insert( pos, with );
		pos += with.length();
	}
}

void String::replaceAll( String& target, const String& that, const String& with ) {
	std::string::size_type pos = 0;

	while ( ( pos = target.find( that, pos ) ) != String::InvalidPos ) {
		target.erase( pos, that.length() );
		target.insert( pos, with );
		pos += with.length();
	}
}

void String::replaceAll( const String& that, const String& with ) {
	String::replaceAll( *this, that, with );
}

void String::pop_back() {
	mString.pop_back();
}

const String::StringBaseType& String::front() const {
	return mString.front();
}

const String::StringBaseType& String::back() const {
	return mString.back();
}

String& String::trim( char character ) {
	trimInPlace( *this, character );
	return *this;
}

String& String::lTrim( char character ) {
	*this = lTrim( *this, character );
	return *this;
}

String& String::rTrim( char character ) {
	*this = rTrim( *this, character );
	return *this;
}

bool String::contains( const String& needle ) const {
	return String::contains( *this, needle );
}

#ifdef EE_ARCH_X86_64
#if defined( __GNUC__ ) || defined( __clang__ )
__attribute__( ( target( "avx2" ) ) )
#endif
static bool isAsciiAVX2( const char32_t* data, size_t len, uint32_t limit ) {
	const char32_t* end = data + len;
	const __m256i maskVec = _mm256_set1_epi32( ~limit );

	while ( data + 8 <= end ) {
		__m256i chunk = _mm256_loadu_si256( (const __m256i*)data );
		if ( _mm256_testz_si256( chunk, maskVec ) == 0 )
			return false;
		data += 8;
	}

	while ( data < end ) {
		if ( *data > limit )
			return false;
		data++;
	}
	return true;
}
#endif

#ifdef EE_ARCH_ARM64
static bool isAsciiNEON( const char32_t* data, size_t len, uint32_t limit ) {
	const char32_t* end = data + len;
	const uint32x4_t maskVec = vdupq_n_u32( ~limit );

	while ( data + 4 <= end ) {
		uint32x4_t chunk = vld1q_u32( (const uint32_t*)data );
		uint32x4_t tst = vtstq_u32( chunk, maskVec );
		if ( vmaxvq_u32( tst ) != 0 )
			return false;
		data += 4;
	}

	while ( data < end ) {
		if ( *data > limit )
			return false;
		data++;
	}
	return true;
}
#endif

template <typename StringType, auto Limit = 127>
static inline bool isAsciiTpl( const StringType& str ) {
#ifdef EE_ARCH_X86_64
	if ( System::CPU::hasAVX2() ) {
		return isAsciiAVX2( (const char32_t*)str.data(), str.size(), Limit );
	}
#elif defined( EE_ARCH_ARM64 )
	if ( System::CPU::hasNEON() ) {
		return isAsciiNEON( (const char32_t*)str.data(), str.size(), Limit );
	}
#endif

	for ( const auto& codepoint : str )
		if ( codepoint > Limit )
			return false;
	return true;
}

bool String::isAscii( String::View str ) {
	return isAsciiTpl<String::View>( str );
}

bool String::isAscii() const {
	return isAsciiTpl<String::StringType>( mString );
}

bool String::isLatin1() const {
	return isAsciiTpl<String::StringType, 255>( mString );
}

bool String::isLatin1( String::View str ) {
	return isAsciiTpl<String::View, 255>( str );
}

Uint32 String::getTextHints() const {
	if ( isAscii() )
		return TextHints::AllAscii | TextHints::AllLatin1;
	if ( isLatin1() )
		return TextHints::AllLatin1;
	return 0;
}

Uint32 String::getTextHints( String::View str ) {
	if ( isAscii( str ) )
		return TextHints::AllAscii | TextHints::AllLatin1;
	if ( isLatin1( str ) )
		return TextHints::AllLatin1;
	return 0;
}

String::View String::view() const {
	return String::View( mString );
}

void String::replace( std::string& target, const std::string& that, const std::string& with ) {
	std::size_t start_pos = target.find( that );
	if ( start_pos == std::string::npos )
		return;
	target.replace( start_pos, that.length(), with );
}

void String::replace( String& target, const String& that, const String& with ) {
	std::size_t start_pos = target.find( that );
	if ( start_pos == String::InvalidPos )
		return;
	target.replace( start_pos, that.length(), with );
}

std::string String::removeNumbersAtEnd( std::string txt ) {
	while ( txt.size() && txt[txt.size() - 1] >= '0' && txt[txt.size() - 1] <= '9' ) {
		txt.resize( txt.size() - 1 );
	}
	return txt;
}

std::size_t String::findCloseBracket( const std::string& string, std::size_t startOffset,
									  char openBracket, char closeBracket ) {
	int count = 0;
	size_t len = string.size();
	for ( size_t i = startOffset; i < len; i++ ) {
		if ( string[i] == openBracket ) {
			count++;
		} else if ( string[i] == closeBracket ) {
			count--;
			if ( 0 == count )
				return i;
		}
	}
	return std::string::npos;
}

int String::valueIndex( const std::string& val, const std::string& strings, int defValue,
						char delim ) {
	if ( val.empty() || strings.empty() || !delim ) {
		return defValue;
	}

	int idx = 0;
	std::string::size_type delimStart = 0;
	std::string::size_type delimEnd = strings.find( delim, delimStart );
	std::string::size_type itemLen = 0;
	while ( true ) {
		if ( delimEnd == std::string::npos ) {
			itemLen = strings.length() - delimStart;
		} else {
			itemLen = delimEnd - delimStart;
		}
		if ( itemLen == val.length() ) {
			if ( val == strings.substr( delimStart, itemLen ) ) {
				return idx;
			}
		}
		idx++;
		delimStart = delimEnd;
		if ( delimStart == std::string::npos )
			break;
		delimStart++;
		if ( delimStart == strings.length() )
			break;
		delimEnd = strings.find( delim, delimStart );
	}
	return defValue;
}

std::string String::randString( size_t len, std::string dictionary ) {
	std::random_device rd;
	std::mt19937 generator( rd() );
	std::shuffle( dictionary.begin(), dictionary.end(), generator );
	return dictionary.substr( 0, len );
}

std::string_view String::numberClean( std::string_view strNumber ) {
	const auto decimal = strNumber.find( '.' );
	if ( decimal == std::string_view::npos ||
		 strNumber.find_first_of( "eE", decimal ) != std::string_view::npos ) {
		return strNumber;
	}
	while ( strNumber.size() > decimal + 1 && strNumber.back() == '0' )
		strNumber.remove_suffix( 1 );
	if ( strNumber.back() == '.' )
		strNumber.remove_suffix( 1 );
	return strNumber;
}

std::string String::numberClean( const std::string& number ) {
	return std::string( numberClean( std::string_view( number ) ) );
}

void String::numberCleanInPlace( std::string& strNumber ) {
	strNumber.resize( numberClean( std::string_view( strNumber ) ).size() );
}

void String::insertChar( String& str, const unsigned int& pos, const StringBaseType& tchar ) {
	str.insert( str.begin() + pos, tchar );
}

void String::formatBuffer( char* Buffer, int BufferSize, const char* format, ... ) {
	va_list args;
	va_start( args, format );
#ifdef EE_COMPILER_MSVC
	_vsnprintf_s( Buffer, BufferSize, BufferSize, format, args );
#else
	vsnprintf( Buffer, BufferSize - 1, format, args );
#endif
	va_end( args );
}

String::View String::formatBuffer( String::StringBaseType* Buffer, int BufferSize,
								   const char* format, ... ) {
	static constexpr std::size_t PMR_LOCAL_BUFFER_SIZE = 512;
	alignas( std::max_align_t ) std::array<std::byte, PMR_LOCAL_BUFFER_SIZE> stack_buffer;
	std::pmr::monotonic_buffer_resource mbr( stack_buffer.data(), stack_buffer.size(),
											 std::pmr::get_default_resource() );
	std::pmr::vector<char> pmrBuf( static_cast<std::size_t>( BufferSize ), &mbr );
	if ( !pmrBuf.empty() )
		pmrBuf[0] = '\0';
	va_list args;
	va_start( args, format );
	int result_len = 0;
#ifdef EE_COMPILER_MSVC
	result_len = _vsnprintf_s( pmrBuf.data(), pmrBuf.size(), pmrBuf.size() - 1, format, args );
	if ( result_len < 0 && !pmrBuf.empty() ) {
		pmrBuf.back() = '\0';
		result_len = static_cast<int>( pmrBuf.size() - 1 );
	} else if ( result_len < 0 ) {
		result_len = 0;
	}
#else
	result_len = vsnprintf( pmrBuf.data(), pmrBuf.size(), format, args );
	if ( result_len >= static_cast<int>( pmrBuf.size() ) ) {
		result_len = static_cast<int>( pmrBuf.size() - 1 );
	} else if ( result_len < 0 ) {
		result_len = 0;
		if ( !pmrBuf.empty() )
			pmrBuf[0] = '\0';
	}
#endif
	va_end( args );
	return String::View{ Buffer, String::toUtf32( pmrBuf.data(), Buffer, BufferSize ) };
}

String::String() {}

String::String( char ansiChar ) {
	mString += Utf32::decodeAnsi( ansiChar, std::locale() );
}

#ifndef EE_NO_WIDECHAR
String::String( wchar_t wideChar ) {
	mString += Utf32::decodeWide( wideChar );
}
#endif

String::String( StringBaseType utf32Char ) {
	mString += utf32Char;
}

String::String( size_t count, StringBaseType utf32Char ) : mString( count, utf32Char ) {}

String::String( const char* utf8String ) {
	if ( utf8String )
		decodeUtf8( utf8String, mString, false );
}

String::String( const char* utf8String, const size_t& utf8StringSize ) {
	if ( utf8String )
		decodeUtf8( std::string_view{ utf8String, utf8StringSize }, mString, true );
}

String::String( const std::string& utf8String ) {
	decodeUtf8( utf8String, mString, true );
}

String::String( const std::basic_string<char8_t>& utf8String ) {
	decodeUtf8(
		std::string_view{ reinterpret_cast<const char*>( utf8String.data() ), utf8String.size() },
		mString, true );
}

String::String( const std::string_view& utf8String ) {
	decodeUtf8( utf8String, mString, true );
}

#ifndef EE_NO_WIDECHAR
String::String( const wchar_t* wideString ) {
	if ( wideString ) {
		std::size_t length = std::wcslen( wideString );
		if ( length > 0 ) {
			mString.reserve( length + 1 );
			Utf32::fromWide( wideString, wideString + length, std::back_inserter( mString ) );
		}
	}
}

String::String( const std::wstring& wideString ) {
	mString.reserve( wideString.length() + 1 );
	Utf32::fromWide( wideString.begin(), wideString.end(), std::back_inserter( mString ) );
}

String String::fromWide( const wchar_t* wideString ) {
	return String( wideString );
}
#endif

String::String( const StringBaseType* utf32String ) {
	if ( utf32String )
		mString = utf32String;
}

String::String( const StringType& utf32String ) : mString( utf32String ) {}

String::String( const String& str ) : mString( str.mString ) {}

String::String( String&& str ) noexcept : mString( std::move( str.mString ) ) {}

String::String( const String::View& utf32String ) : mString( utf32String ) {}

String String::fromUtf16( const char* utf16String, const size_t& utf16StringSize,
						  bool isBigEndian ) {
	int skip = 0;
	// Skip BOM
	if ( utf16StringSize >= 2 ) {
		if ( ( (char)0xFF == utf16String[0] && (char)0xFE == utf16String[1] ) ||
			 ( (char)0xFE == utf16String[0] && (char)0xFF == utf16String[1] ) ) {
			skip = 2;
		}
	}

	String::StringType utf32;
	Utf16::toUtf32( reinterpret_cast<const Uint16*>( utf16String + skip ),
					reinterpret_cast<const Uint16*>( utf16String + utf16StringSize ),
					std::back_inserter( utf32 ), isBigEndian );
	return String( utf32 );
}

String String::fromLatin1( const char* str, const size_t& stringSize ) {
	String::StringType utf32;
	utf32.reserve( stringSize );
	for ( size_t i = 0; i < stringSize; i++ )
		utf32.push_back( static_cast<Uint8>( str[i] ) );
	return String( utf32 );
}

bool String::equalsUtf8( std::string_view utf8String, bool skipBom ) const {
	if ( skipBom && hasUtf8Bom( utf8String ) )
		utf8String.remove_prefix( 3 );
	// The fast path of decodeUtf8 only differs from this decoder on invalid input, which it then
	// decodes with it as well.
	auto it = utf8String.begin();
	const auto end = utf8String.end();
	std::size_t i = 0;
	while ( it < end ) {
		Uint32 codepoint;
		it = Utf8::decode( it, end, codepoint );
		if ( i == mString.size() || mString[i] != codepoint )
			return false;
		++i;
	}
	return i == mString.size();
}

String String::fromUtf8( const std::string& utf8String ) {
	return String( utf8String );
}

String String::fromUtf8( const std::string_view& utf8String ) {
	return String( utf8String );
}

#define iscont( p ) ( ( *( p ) & 0xC0 ) == 0x80 )

static inline const char* utf8_next( const char* s, const char* e ) {
	while ( s < e && iscont( s + 1 ) )
		++s;
	return s < e ? s + 1 : e;
}

static inline size_t utf8_length( const char* s, const char* e ) {
	size_t i = 0;
	for ( i = 0; s < e; ++i )
		s = utf8_next( s, e );
	return i;
}

static inline size_t utf8LengthImpl( const char* data, std::size_t size ) {
	if ( size >= SimdUtfConversionThreshold )
		return simdutf::count_utf8( data, size );
	return utf8_length( data, data + size );
}

size_t String::utf8Length( const std::string& utf8String ) {
	return utf8LengthImpl( utf8String.data(), utf8String.size() );
}

size_t String::utf8Length( const std::string_view& utf8String ) {
	return utf8LengthImpl( utf8String.data(), utf8String.size() );
}

Uint32 String::utf8Next( char*& utf8String ) {
	return utf8::unchecked::next( utf8String );
}

size_t String::utf8ToCodepointPosition( const std::string_view& utf8Text, size_t utf8Pos ) {
	size_t codepointPos = 0;
	size_t bytePos = 0;

	while ( bytePos < utf8Pos && bytePos < utf8Text.length() ) {
		unsigned char c = utf8Text[bytePos];

		// Skip continuation bytes (10xxxxxx)
		if ( ( c & 0xC0 ) == 0x80 ) {
			bytePos++;
			continue;
		}

		// Count this as one codepoint
		codepointPos++;

		// Move to the next character
		if ( c < 0x80 )
			bytePos += 1; // ASCII
		else if ( c < 0xE0 )
			bytePos += 2; // 2-byte sequence
		else if ( c < 0xF0 )
			bytePos += 3; // 3-byte sequence
		else
			bytePos += 4; // 4-byte sequence

		// Handle potential truncated sequences
		if ( bytePos > utf8Text.length() )
			break;
	}

	// If we're in the middle of a character, return the previous complete character position
	if ( utf8Pos > bytePos )
		codepointPos--;

	return codepointPos;
}

String::operator std::string() const {
	return toUtf8();
}

#ifndef EE_NO_WIDECHAR
std::wstring String::toWideString() const {
	// Prepare the output string
	std::wstring output;
	output.reserve( mString.length() + 1 );

	// Convert
	Utf32::toWide( mString.begin(), mString.end(), std::back_inserter( output ), 0 );

	return output;
}
#endif

std::string String::toUtf8() const {
	std::string output;
	toUtf8( output );
	return output;
}

void String::toUtf8( std::string& output ) const {
	output.clear();
	appendUtf8( mString, output );
}

std::size_t String::utf8EncodedLength( View string, Uint32 textHints ) {
	if ( textHints & TextHints::AllAscii )
		return string.size();
	return simdutf::utf8_length_from_utf32( string.data(), string.size() );
}

void String::appendUtf8( View string, std::string& output, Uint32 textHints ) {
	static constexpr std::size_t SimdThreshold = 32;
	if ( textHints & TextHints::AllAscii ) {
		const std::size_t initialSize = output.size();
		output.resize( initialSize + string.size() );
		char* destination = output.data() + initialSize;
		for ( std::size_t i = 0; i < string.size(); ++i )
			destination[i] = static_cast<char>( string[i] );
		return;
	}

	if ( string.size() < SimdThreshold ) {
		output.reserve( output.size() + string.size() );
		Utf32::toUtf8( string.begin(), string.end(), std::back_inserter( output ) );
		return;
	}

	const std::size_t initialSize = output.size();
	const std::size_t outputSize = utf8EncodedLength( string, textHints );
	output.resize( initialSize + outputSize );
	char* destination = output.data() + initialSize;
	const std::size_t written =
		simdutf::convert_utf32_to_utf8( string.data(), string.size(), destination );
	if ( written == outputSize )
		return;

	// Preserve conversion for malformed UTF-32 without penalizing valid text.
	output.resize( initialSize );
	Utf32::toUtf8( string.begin(), string.end(), std::back_inserter( output ) );
}

std::basic_string<char16_t> String::toUtf16() const {
	// Prepare the output string
	std::basic_string<char16_t> output;
	output.reserve( mString.length() );

	// Convert
	Utf32::toUtf16( mString.begin(), mString.end(), std::back_inserter( output ) );

	return output;
}

String::HashType String::getHash() const {
	return String::hash( *this );
}

String& String::operator=( const String& right ) {
	mString = right.mString;
	return *this;
}

String& String::operator=( String&& right ) noexcept {
	mString = std::move( right.mString );
	return *this;
}

String& String::operator=( const StringBaseType& right ) {
	mString = right;
	return *this;
}

String& String::operator+=( const String& right ) {
	mString += right.mString;
	return *this;
}

String& String::operator+=( const StringBaseType& right ) {
	mString += right;
	return *this;
}

const String::StringBaseType& String::operator[]( std::size_t index ) const {
	return mString[index];
}

String::StringBaseType& String::operator[]( std::size_t index ) {
	return mString[index];
}

const String::StringBaseType& String::at( std::size_t index ) const {
	return mString.at( index );
}

void String::push_back( StringBaseType c ) {
	mString.push_back( c );
}

void String::swap( String& str ) {
	mString.swap( str.mString );
}

void String::clear() {
	mString.clear();
}

std::size_t String::size() const {
	return mString.size();
}

std::size_t String::length() const {
	return mString.length();
}

bool String::empty() const {
	return mString.empty();
}

void String::erase( std::size_t position, std::size_t count ) {
	mString.erase( position, count );
}

String& String::insert( std::size_t position, const String& str ) {
	mString.insert( position, str.mString );
	return *this;
}

String& String::insert( std::size_t pos1, const String& str, std::size_t pos2, std::size_t n ) {
	mString.insert( pos1, str.mString, pos2, n );
	return *this;
}

String& String::insert( size_t pos1, const char* s, size_t n ) {
	String tmp( s );

	mString.insert( pos1, tmp.data(), n );

	return *this;
}

String& String::insert( size_t pos1, size_t n, const StringBaseType& c ) {
	mString.insert( pos1, n, c );
	return *this;
}

String& String::insert( size_t pos1, const char* s ) {
	String tmp( s );

	mString.insert( pos1, tmp.data() );

	return *this;
}

String::Iterator String::insert( Iterator p, const String::StringBaseType& c ) {
	return mString.insert( p, c );
}

void String::insert( Iterator p, size_t n, const String::StringBaseType& c ) {
	mString.insert( p, n, c );
}

const String::StringBaseType* String::c_str() const {
	return mString.c_str();
}

const String::StringBaseType* String::data() const {
	return mString.data();
}

String::Iterator String::begin() {
	return mString.begin();
}

String::ConstIterator String::begin() const {
	return mString.begin();
}

String::Iterator String::end() {
	return mString.end();
}

String::ConstIterator String::end() const {
	return mString.end();
}

String::ReverseIterator String::rbegin() {
	return mString.rbegin();
}

String::ConstReverseIterator String::rbegin() const {
	return mString.rbegin();
}

String::ReverseIterator String::rend() {
	return mString.rend();
}

String::ConstReverseIterator String::rend() const {
	return mString.rend();
}

void String::resize( std::size_t n, StringBaseType c ) {
	mString.resize( n, c );
}

void String::resize( std::size_t n ) {
	mString.resize( n );
}

std::size_t String::max_size() const {
	return mString.max_size();
}

void String::reserve( size_t res_arg ) {
	mString.reserve( res_arg );
}

std::size_t String::capacity() const {
	return mString.capacity();
}

String& String::assign( const String& str ) {
	mString.assign( str.mString );
	return *this;
}

String& String::assign( const String& str, size_t pos, size_t n ) {
	mString.assign( str.mString, pos, n );
	return *this;
}

String& String::assign( const char* s ) {
	String tmp( s );

	mString.assign( tmp.mString );

	return *this;
}

String& String::assignUtf8( std::string_view utf8String ) {
	decodeUtf8( utf8String, mString, false );
	return *this;
}

String& String::assign( size_t n, StringBaseType c ) {
	mString.assign( n, c );

	return *this;
}

String& String::append( const String& str ) {
	mString.append( str.mString );

	return *this;
}

String& String::append( const String& str, size_t pos, size_t n ) {
	mString.append( str.mString, pos, n );

	return *this;
}

String& String::append( const char* s ) {
	String tmp( s );

	mString.append( tmp.mString );

	return *this;
}

String& String::append( size_t n, char c ) {
	mString.append( n, c );

	return *this;
}

String& String::append( std::size_t n, StringBaseType c ) {
	mString.append( n, c );

	return *this;
}

String& String::replace( size_t pos1, size_t n1, const String& str ) {
	mString.replace( pos1, n1, str.mString );

	return *this;
}

String& String::replace( Iterator i1, Iterator i2, const String& str ) {
	mString.replace( i1, i2, str.mString );

	return *this;
}

String& String::replace( size_t pos1, size_t n1, const String& str, size_t pos2, size_t n2 ) {
	mString.replace( pos1, n1, str.mString, pos2, n2 );

	return *this;
}

String& String::replace( size_t pos1, size_t n1, const char* s, size_t n2 ) {
	String tmp( s );

	mString.replace( pos1, n1, tmp.data(), n2 );

	return *this;
}

String& String::replace( Iterator i1, Iterator i2, const char* s, size_t n2 ) {
	String tmp( s );

	mString.replace( i1, i2, tmp.data(), n2 );

	return *this;
}

String& String::replace( size_t pos1, size_t n1, const char* s ) {
	String tmp( s );

	mString.replace( pos1, n1, tmp.mString );

	return *this;
}

String& String::replace( Iterator i1, Iterator i2, const char* s ) {
	String tmp( s );

	mString.replace( i1, i2, tmp.mString );

	return *this;
}

String& String::replace( size_t pos1, size_t n1, size_t n2, StringBaseType c ) {
	mString.replace( pos1, n1, n2, (StringBaseType)c );

	return *this;
}

String& String::replace( Iterator i1, Iterator i2, size_t n2, StringBaseType c ) {
	mString.replace( i1, i2, n2, (StringBaseType)c );

	return *this;
}

std::size_t String::find( const String& str, std::size_t start ) const {
	return mString.find( str.mString, start );
}

std::size_t String::find( const char* s, std::size_t pos ) const {
	return find( String( s ), pos );
}

size_t String::find( const StringBaseType& c, std::size_t pos ) const {
	return mString.find( c, pos );
}

std::size_t String::rfind( const String& str, std::size_t pos ) const {
	return mString.rfind( str.mString, pos );
}

std::size_t String::rfind( const char* s, std::size_t pos ) const {
	return rfind( String( s ), pos );
}

std::size_t String::rfind( const StringBaseType& c, std::size_t pos ) const {
	return mString.rfind( c, pos );
}

std::size_t String::copy( StringBaseType* s, std::size_t n, std::size_t pos ) const {
	return mString.copy( s, n, pos );
}

String String::substr( std::size_t pos, std::size_t n ) const {
	return mString.substr( pos, n );
}

int String::compare( const String& str ) const {
	return mString.compare( str.mString );
}

int String::compare( const char* s ) const {
	return compare( String( s ) );
}

int String::compare( std::size_t pos1, std::size_t n1, const String& str ) const {
	return mString.compare( pos1, n1, str.mString );
}

int String::compare( std::size_t pos1, std::size_t n1, const char* s ) const {
	return compare( pos1, n1, String( s ) );
}

int String::compare( std::size_t pos1, std::size_t n1, const String& str, std::size_t pos2,
					 std::size_t n2 ) const {
	return mString.compare( pos1, n1, str.mString, pos2, n2 );
}

int String::compare( std::size_t pos1, std::size_t n1, const char* s, std::size_t n2 ) const {
	return compare( pos1, n1, String( s ), 0, n2 );
}

std::size_t String::find_first_of( const String& str, std::size_t pos ) const {
	return mString.find_first_of( str.mString, pos );
}

std::size_t String::find_first_of( const char* s, std::size_t pos ) const {
	return find_first_of( String( s ), pos );
}

std::size_t String::find_first_of( StringBaseType c, std::size_t pos ) const {
	return mString.find_first_of( c, pos );
}

std::size_t String::find_last_of( const String& str, std::size_t pos ) const {
	return mString.find_last_of( str.mString, pos );
}

std::size_t String::find_last_of( const char* s, std::size_t pos ) const {
	return find_last_of( String( s ), pos );
}

std::size_t String::find_last_of( StringBaseType c, std::size_t pos ) const {
	return mString.find_last_of( c, pos );
}

std::size_t String::find_first_not_of( const String& str, std::size_t pos ) const {
	return mString.find_first_not_of( str.mString, pos );
}

std::size_t String::find_first_not_of( const char* s, std::size_t pos ) const {
	return find_first_not_of( String( s ), pos );
}

std::size_t String::find_first_not_of( StringBaseType c, std::size_t pos ) const {
	return mString.find_first_not_of( c, pos );
}

std::size_t String::find_last_not_of( const String& str, std::size_t pos ) const {
	return mString.find_last_not_of( str.mString, pos );
}

std::size_t String::find_last_not_of( const char* s, std::size_t pos ) const {
	return find_last_not_of( String( s ), pos );
}

std::size_t String::find_last_not_of( StringBaseType c, std::size_t pos ) const {
	return mString.find_last_not_of( c, pos );
}

size_t String::countChar( String::StringBaseType c ) const {
	return std::count( begin(), end(), c );
}

String& String::padLeft( unsigned int minDigits, String::StringBaseType padChar ) {
	if ( mString.length() < minDigits ) {
		mString.insert( mString.begin(), minDigits - mString.length(), padChar );
	}
	return *this;
}

bool operator==( const String& left, const String& right ) {
	return left.mString == right.mString;
}

bool operator!=( const String& left, const String& right ) {
	return !( left == right );
}

bool operator<( const String& left, const String& right ) {
	return left.mString < right.mString;
}

bool operator>( const String& left, const String& right ) {
	return right < left;
}

bool operator<=( const String& left, const String& right ) {
	return !( right < left );
}

bool operator>=( const String& left, const String& right ) {
	return !( left < right );
}

String operator+( const String& left, const String& right ) {
	String string = left;
	string += right;

	return string;
}

bool String::isWholeWord( const std::string& haystack, const std::string& needle,
						  const Int64& startPos ) {
	return ( 0 == startPos ||
			 !( std::isalnum( static_cast<unsigned char>( haystack[startPos - 1] ) ) ) ) &&
		   ( startPos + needle.size() >= haystack.size() ||
			 !( std::isalnum(
				 static_cast<unsigned char>( haystack[startPos + needle.size()] ) ) ) );
}

bool String::isWholeWord( std::string_view haystack, std::string_view needle,
						  const Int64& startPos ) {
	return ( 0 == startPos ||
			 !( std::isalnum( static_cast<unsigned char>( haystack[startPos - 1] ) ) ) ) &&
		   ( startPos + needle.size() >= haystack.size() ||
			 !( std::isalnum(
				 static_cast<unsigned char>( haystack[startPos + needle.size()] ) ) ) );
}

bool String::isWholeWord( const String& haystack, const String& needle, const Int64& startPos ) {
	return ( 0 == startPos ||
			 !( isAlphaNum( static_cast<unsigned char>( haystack[startPos - 1] ) ) ) ) &&
		   ( startPos + needle.size() >= haystack.size() ||
			 !( isAlphaNum( static_cast<unsigned char>( haystack[startPos + needle.size()] ) ) ) );
}

size_t String::toUtf32( std::string_view utf8str, String::StringBaseType* buffer,
						size_t bufferSize ) {
	auto start = utf8str.data();
	auto end = start + utf8str.size();
	size_t pos = 0;
	while ( start < end && pos < bufferSize )
		buffer[pos++] = utf8::unchecked::next( start );
	return pos;
}

size_t String::tryToUtf32( std::string_view utf8str, String::StringBaseType* buffer,
						   size_t bufferSize ) {
	if ( utf8str.empty() || bufferSize == 0 )
		return 0;
	// The byte count bounds the output codepoints. Tight buffers need a validated count first.
	if ( utf8str.size() > bufferSize &&
		 ( !simdutf::validate_utf8( utf8str.data(), utf8str.size() ) ||
		   simdutf::count_utf8( utf8str.data(), utf8str.size() ) > bufferSize ) )
		return 0;
	return simdutf::convert_utf8_to_utf32( utf8str.data(), utf8str.size(), buffer );
}

void String::readBySeparator( std::string_view buf,
							  std::function<void( std::string_view )> onSepChunkRead, char sep ) {
	// An empty buffer holds no chunks, so the callback is never handed a spurious empty one.
	if ( buf.empty() )
		return;

	auto lastNL = 0;
	auto nextNL = buf.find_first_of( sep );
	if ( nextNL != std::string_view::npos ) {
		while ( nextNL != std::string_view::npos ) {
			onSepChunkRead( buf.substr( lastNL, nextNL - lastNL ) );
			lastNL = nextNL + 1;
			nextNL = buf.find_first_of( sep, nextNL + 1 );
		}

		if ( lastNL < static_cast<int>( buf.size() ) ) {
			onSepChunkRead( buf.substr( lastNL ) );
		}
	} else {
		onSepChunkRead( buf );
	}
}

void String::readBySeparatorStoppable( std::string_view buf,
									   std::function<bool( std::string_view )> onSepChunkRead,
									   char sep ) {
	// An empty buffer holds no chunks, so the callback is never handed a spurious empty one.
	if ( buf.empty() )
		return;

	auto lastNL = 0;
	auto nextNL = buf.find_first_of( sep );
	if ( nextNL != std::string_view::npos ) {
		while ( nextNL != std::string_view::npos ) {
			if ( onSepChunkRead( buf.substr( lastNL, nextNL - lastNL ) ) )
				return;
			lastNL = nextNL + 1;
			nextNL = buf.find_first_of( sep, nextNL + 1 );
		}

		if ( lastNL < static_cast<int>( buf.size() ) ) {
			if ( onSepChunkRead( buf.substr( lastNL ) ) )
				return;
		}
	} else {
		if ( onSepChunkRead( buf ) )
			return;
	}
}

size_t String::countLines( std::string_view text ) {
	if ( text.empty() )
		return 0;
	size_t count = 1;
	for ( const auto& c : text )
		if ( c == '\n' )
			count++;
	return count;
}

void String::readBySeparator( String::View buf, std::function<void( String::View )> onSepChunkRead,
							  String::StringBaseType sep ) {
	auto lastNL = 0;
	auto nextNL = buf.find_first_of( sep );
	while ( nextNL != String::View::npos ) {
		onSepChunkRead( buf.substr( lastNL, nextNL - lastNL ) );
		lastNL = nextNL + 1;
		nextNL = buf.find_first_of( sep, nextNL + 1 );
	}
}

void String::readBySeparatorStoppable( String::View buf,
									   std::function<bool( String::View )> onSepChunkRead,
									   String::StringBaseType sep ) {
	auto lastNL = 0;
	auto nextNL = buf.find_first_of( sep );
	while ( nextNL != String::View::npos ) {
		if ( onSepChunkRead( buf.substr( lastNL, nextNL - lastNL ) ) )
			return;
		lastNL = nextNL + 1;
		nextNL = buf.find_first_of( sep, nextNL + 1 );
	}
}

size_t String::countLines( String::View text ) {
	if ( text.empty() )
		return 0;
	size_t count = 1;
	for ( const auto& c : text )
		if ( c == '\n' )
			count++;
	return count;
}

bool String::constantTimeEquals( std::string_view first, std::string_view second ) {
	if ( first.size() != second.size() )
		return false;
	// Volatile prevents replacing the complete scan with an early-exit memcmp.
	volatile unsigned difference = 0;
	for ( size_t i = 0; i < first.size(); ++i )
		difference = difference | ( static_cast<unsigned char>( first[i] ) ^
									static_cast<unsigned char>( second[i] ) );
	return difference == 0;
}

bool String::iequals( std::string_view str1, std::string_view str2 ) {
	return str1.length() == str2.length() &&
		   std::equal( str1.begin(), str1.end(), str2.begin(), []( char c1, char c2 ) {
			   return std::tolower( c1 ) == std::tolower( c2 );
		   } );
}

int String::icompare( std::string_view str1, std::string_view str2 ) {
	const size_t length = std::min( str1.size(), str2.size() );
	for ( size_t i = 0; i < length; ++i ) {
		const int c1 = std::tolower( static_cast<unsigned char>( str1[i] ) );
		const int c2 = std::tolower( static_cast<unsigned char>( str2[i] ) );
		if ( c1 != c2 )
			return c1 < c2 ? -1 : 1;
	}
	return str1.size() < str2.size() ? -1 : ( str1.size() > str2.size() ? 1 : 0 );
}

int String::naturalCompare( std::string_view first, std::string_view second, bool caseSensitive ) {
	size_t a = 0, b = 0;
	auto digit = []( unsigned char c ) { return c >= '0' && c <= '9'; };
	while ( a < first.size() && b < second.size() ) {
		unsigned char ac = static_cast<unsigned char>( first[a] );
		unsigned char bc = static_cast<unsigned char>( second[b] );
		if ( digit( ac ) && digit( bc ) ) {
			while ( a < first.size() && first[a] == '0' )
				++a;
			while ( b < second.size() && second[b] == '0' )
				++b;
			size_t aEnd = a, bEnd = b;
			while ( aEnd < first.size() && digit( first[aEnd] ) )
				++aEnd;
			while ( bEnd < second.size() && digit( second[bEnd] ) )
				++bEnd;
			if ( aEnd - a != bEnd - b )
				return aEnd - a < bEnd - b ? -1 : 1;
			int cmp = first.substr( a, aEnd - a ).compare( second.substr( b, bEnd - b ) );
			if ( cmp != 0 )
				return cmp;
			a = aEnd;
			b = bEnd;
			continue;
		}
		if ( !caseSensitive ) {
			if ( ac >= 'A' && ac <= 'Z' )
				ac += 'a' - 'A';
			if ( bc >= 'A' && bc <= 'Z' )
				bc += 'a' - 'A';
		}
		if ( ac != bc )
			return ac < bc ? -1 : 1;
		++a;
		++b;
	}
	return a < first.size() ? 1 : ( b < second.size() ? -1 : 0 );
}

bool String::iequals( String::View str1, String::View str2 ) {
	return str1.length() == str2.length() &&
		   std::equal( str1.begin(), str1.end(), str2.begin(),
					   []( String::StringBaseType c1, String::StringBaseType c2 ) {
						   return std::tolower( c1 ) == std::tolower( c2 );
					   } );
}

bool String::isGraphemeBoundary( std::size_t position ) const {
	return unicode::is_grapheme_boundary( mString.data(), mString.size(), position );
}

bool String::isGraphemeBoundary( String::View string, std::size_t position ) {
	return unicode::is_grapheme_boundary( string.data(), string.size(), position );
}

String::GraphemeBreakProperty String::graphemeBreakProperty( StringBaseType codepoint ) {
	switch ( unicode::_grapheme_break_properties::get_value( codepoint ) ) {
		case unicode::GraphemeBreak::Prepend:
			return GraphemeBreakProperty::Prepend;
		case unicode::GraphemeBreak::CR:
			return GraphemeBreakProperty::CR;
		case unicode::GraphemeBreak::LF:
			return GraphemeBreakProperty::LF;
		case unicode::GraphemeBreak::Control:
			return GraphemeBreakProperty::Control;
		case unicode::GraphemeBreak::Extend:
			return GraphemeBreakProperty::Extend;
		case unicode::GraphemeBreak::Regional_Indicator:
			return GraphemeBreakProperty::RegionalIndicator;
		case unicode::GraphemeBreak::SpacingMark:
			return GraphemeBreakProperty::SpacingMark;
		case unicode::GraphemeBreak::L:
			return GraphemeBreakProperty::L;
		case unicode::GraphemeBreak::V:
			return GraphemeBreakProperty::V;
		case unicode::GraphemeBreak::T:
			return GraphemeBreakProperty::T;
		case unicode::GraphemeBreak::LV:
			return GraphemeBreakProperty::LV;
		case unicode::GraphemeBreak::LVT:
			return GraphemeBreakProperty::LVT;
		case unicode::GraphemeBreak::ZWJ:
			return GraphemeBreakProperty::ZWJ;
		case unicode::GraphemeBreak::Unassigned:
		default:
			return GraphemeBreakProperty::Other;
	}
}

bool String::isExtendedPictographic( StringBaseType codepoint ) {
	// The table keeps one property per codepoint, the last listed in emoji-data.txt;
	// Extended_Pictographic is listed last, so it is exact (the GB11 rule relies on it too).
	return unicode::_emoji_properties::get_value( codepoint ) ==
		   unicode::Emoji::Extended_Pictographic;
}

bool String::hasEmojiProperty( StringBaseType codepoint ) {
	return unicode::_emoji_properties::get_value( codepoint ) != unicode::Emoji::Unassigned;
}

bool String::isWordBoundary( std::size_t position ) const {
	return unicode::is_word_boundary( mString.data(), mString.size(), position );
}

bool String::isWordBoundary( String::View string, std::size_t position ) {
	return unicode::is_word_boundary( string.data(), string.size(), position );
}

bool String::isSentenceBoundary( std::size_t position ) const {
	return unicode::is_sentence_boundary( mString.data(), mString.size(), position );
}

bool String::isSentenceBoundary( String::View string, std::size_t position ) {
	return unicode::is_sentence_boundary( string.data(), string.size(), position );
}

void strip_ansi_scalar( std::string& str ) {
	if ( str.empty() )
		return;

	char* data = &str[0];
	const size_t len = str.size();
	size_t read_idx = 0;
	size_t write_idx = 0;

	while ( read_idx < len ) {
		// Fast scan for ESC
		if ( unlikely( data[read_idx] == '\x1B' ) ) {
			// Check for CSI sequence: ESC + [
			if ( read_idx + 1 < len && data[read_idx + 1] == '[' ) {
				size_t scan = read_idx + 2;
				// Scan for the terminator byte (0x40 - 0x7E)
				while ( scan < len ) {
					unsigned char c = static_cast<unsigned char>( data[scan] );
					if ( c >= 0x40 && c <= 0x7E ) {
						scan++; // Include the terminator
						break;
					}
					scan++;
				}
				read_idx = scan;
				continue;
			}
		}

		// Copy char if indices diverged
		if ( read_idx != write_idx ) {
			data[write_idx] = data[read_idx];
		}
		write_idx++;
		read_idx++;
	}
	str.resize( write_idx );
}

#ifdef EE_ARCH_X86

// Force AVX2 generation for this function on GCC/Clang
#if defined( COMPILER_GCC_CLANG )
__attribute__( ( target( "avx2" ) ) )
#endif
void strip_ansi_avx2( std::string& str ) {
	if ( str.empty() )
		return;

	char* data = &str[0];
	const size_t len = str.size();
	size_t read_idx = 0;
	size_t write_idx = 0;

	const __m256i esc_vec = _mm256_set1_epi8( '\x1B' );

	// Process 32-byte chunks
	while ( read_idx + 32 <= len ) {
		__m256i chunk = _mm256_loadu_si256( reinterpret_cast<const __m256i*>( data + read_idx ) );
		__m256i cmp = _mm256_cmpeq_epi8( chunk, esc_vec );
		int mask = _mm256_movemask_epi8( cmp );

		if ( likely( mask == 0 ) ) {
			if ( read_idx != write_idx ) {
				_mm256_storeu_si256( reinterpret_cast<__m256i*>( data + write_idx ), chunk );
			}
			read_idx += 32;
			write_idx += 32;
		} else {
			// Found ESC. Let the scalar loop handle the complexity of finding EXACT location
			// and parsing the variable length ANSI code.
			break;
		}
	}

	// Finish remaining with Scalar Logic
	while ( read_idx < len ) {
		if ( unlikely( data[read_idx] == '\x1B' ) ) {
			if ( read_idx + 1 < len && data[read_idx + 1] == '[' ) {
				size_t scan = read_idx + 2;
				while ( scan < len ) {
					unsigned char c = static_cast<unsigned char>( data[scan] );
					if ( c >= 0x40 && c <= 0x7E ) {
						scan++;
						break;
					}
					scan++;
				}
				read_idx = scan;
				continue;
			}
		}
		if ( read_idx != write_idx ) {
			data[write_idx] = data[read_idx];
		}
		write_idx++;
		read_idx++;
	}
	str.resize( write_idx );
}
#endif // ARCH_X86

#ifdef EE_ARCH_ARM64

void strip_ansi_neon( std::string& str ) {
	if ( str.empty() )
		return;

	char* data = &str[0];
	const size_t len = str.size();
	size_t read_idx = 0;
	size_t write_idx = 0;

	const uint8x16_t esc_vec = vdupq_n_u8( '\x1B' );

	// Process 16-byte chunks (NEON register size is 128-bit)
	while ( read_idx + 16 <= len ) {
		// Load 16 bytes
		uint8x16_t chunk = vld1q_u8( reinterpret_cast<const uint8_t*>( data + read_idx ) );

		// Compare with ESC (0xFF if equal, 0x00 if not)
		uint8x16_t cmp = vceqq_u8( chunk, esc_vec );

		// Check if any byte matched.
		// vmaxvq_u32 checks 32-bit lanes, but if any byte is 0xFF, the 32-bit lane will be
		// non-zero. This is a fast reduction instruction on AArch64.
		uint32_t has_esc = vmaxvq_u32( vreinterpretq_u32_u8( cmp ) );

		if ( likely( has_esc == 0 ) ) {
			// No escape codes found
			if ( read_idx != write_idx ) {
				vst1q_u8( reinterpret_cast<uint8_t*>( data + write_idx ), chunk );
			}
			read_idx += 16;
			write_idx += 16;
		} else {
			// Found ESC. Break to scalar to handle specific parsing.
			break;
		}
	}

	// Scalar fallback for the rest
	while ( read_idx < len ) {
		if ( unlikely( data[read_idx] == '\x1B' ) ) {
			if ( read_idx + 1 < len && data[read_idx + 1] == '[' ) {
				size_t scan = read_idx + 2;
				while ( scan < len ) {
					unsigned char c = static_cast<unsigned char>( data[scan] );
					if ( c >= 0x40 && c <= 0x7E ) {
						scan++;
						break;
					}
					scan++;
				}
				read_idx = scan;
				continue;
			}
		}
		if ( read_idx != write_idx ) {
			data[write_idx] = data[read_idx];
		}
		write_idx++;
		read_idx++;
	}
	str.resize( write_idx );
}
#endif // EE_ARCH_ARM64

typedef void ( *stripper_func )( std::string& );

stripper_func resolve_ansi_strip_fn() {
#ifdef EE_ARCH_ARM64
	return strip_ansi_neon;
#endif

#ifdef EE_ARCH_X86
	if ( CPU::hasAVX2() ) {
		return strip_ansi_avx2;
	}
#endif

	return strip_ansi_scalar;
}

/** Strips any ANSI code found in the string.
 *	@param str The string to strip
 */
void String::stripAnsiCodes( std::string& str ) {
	static const stripper_func implementation = resolve_ansi_strip_fn();
	implementation( str );
}

void String::removeExtraSpaces( std::string& str ) {
	size_t write_idx = 0;
	size_t read_idx = 0;
	size_t n = str.length();
	bool is_first_word = true;

	while ( read_idx < n ) {
		// 1. Skip all leading spaces for the current word
		while ( read_idx < n && std::isspace( str[read_idx] ) ) {
			read_idx++;
		}

		if ( read_idx == n )
			break; // Reached the end of the string

		// 2. If it's not the first word, add a single separating space
		if ( !is_first_word ) {
			str[write_idx++] = ' ';
		}

		// 3. Copy the actual word
		while ( read_idx < n && !std::isspace( str[read_idx] ) ) {
			str[write_idx++] = str[read_idx++];
		}

		is_first_word = false;
	}

	// 4. Shrink the string to the new size (this is O(1) and doesn't reallocate)
	str.resize( write_idx );
}

} // namespace EE
