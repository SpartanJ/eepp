// The MIT License (MIT)

// Copyright (c) 2020 Fredrik A. Kristiansen
// Copyright (c) 2014 - 2020 Hiltjo Posthuma<hiltjo at codemadness dot org>
// Copyright (c) 2018 Devin J.Pohly<djpohly at gmail dot com>
// Copyright (c) 2014 - 2017 Quentin Rameau<quinq at fifth dot space>
// Copyright (c) 2009 - 2012 Aurélien APTEL<aurelien dot aptel at gmail dot com>
// Copyright (c) 2008 - 2017 Anselm R Garbe<garbeam at gmail dot com>
// Copyright (c) 2012 - 2017 Roberto E.Vargas Caballero<k0ga at shike2 dot com>
// Copyright (c) 2012 - 2016 Christoph Lohmann<20h at r - 36 dot net>
// Copyright (c) 2013 Eon S.Jeon<esjeon at hyunmu dot am>
// Copyright (c) 2013 Alexander Sedov<alex0player at gmail dot com>
// Copyright (c) 2013 Mark Edgar<medgar123 at gmail dot com>
// Copyright (c) 2013 - 2014 Eric Pruitt<eric.pruitt at gmail dot com>
// Copyright (c) 2013 Michael Forney<mforney at mforney dot org>
// Copyright (c) 2013 - 2014 Markus Teich<markus dot teich at stusta dot mhn dot de>
// Copyright (c) 2014 - 2015 Laslo Hunhold<dev at frign dot de>

//  Permission is hereby granted, free of charge, to any person obtaining a
//  copy of this software and associated documentation files (the "Software"),
//  to deal in the Software without restriction, including without limitation
//  the rights to use, copy, modify, merge, publish, distribute, sublicense,
//  and/or sell copies of the Software, and to permit persons to whom the
//  Software is furnished to do so, subject to the following conditions:
//
//  The above copyright notice and this permission notice shall be included in
//  all copies or substantial portions of the Software.
//
//  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
//  OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
//  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
//  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
//  FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
//  DEALINGS IN THE SOFTWARE.
#include <eterm/terminal/terminalemulator.hpp>

#include <eterm/terminal/boxdrawdata.hpp>
#include <eterm/terminal/terminaldisplay.hpp>

#include <eepp/core/memorymanager.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/system/base64.hpp>
#include <eepp/system/cpu.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/version.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/terminal/private/kittyuiscale.hpp>

using namespace EE::Network;
using namespace EE::System;
using EE::Window::Private::KittyUIScale;

#include <algorithm>
#include <assert.h>
#include <bit>
#include <bitset>
#include <cmath>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <limits>
#include <memory.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <thread>

#if EE_PLATFORM != EE_PLATFORM_WIN
#include <unistd.h>
#endif

#if defined( EE_ARCH_X86_64 )
#include <immintrin.h>
#elif defined( EE_ARCH_ARM64 )
#include <arm_neon.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_LINUX
// For malloc_trim, which is a GNU extension
extern "C" {
#include <malloc.h>
}
#endif

namespace eterm { namespace Terminal {

namespace {

constexpr Rune KittyGraphicsPlaceholder = 0x10EEEE;

// Grapheme cluster registry bounds: live cluster IDs, and codepoints kept per cluster (more are
// dropped, keeping the cluster's base).
constexpr uint32_t MaxClusterIds = 0xFFFF;
constexpr size_t MaxClusterCodepoints = 32;

bool terminalDiagnosticsEnabled() {
#ifdef EE_DEBUG
	return true;
#else
	// Release builds stay quiet unless diagnostics are explicitly requested. This is cached because
	// malformed or unsupported sequences can otherwise hit this path for every rendered cell.
	static const char* setting = getenv( "ETERM_LOG_ERRORS" );
	static const bool enabled =
		setting != nullptr && setting[0] != '\0' && strcmp( setting, "0" ) != 0;
	return enabled;
#endif
}

void terminalDiagnostic( const char* format, ... ) {
	if ( !terminalDiagnosticsEnabled() )
		return;
	va_list args;
	va_start( args, format );
	vfprintf( stderr, format, args );
	va_end( args );
}

TerminalCursorMode blinkingCursorVariant( TerminalCursorMode mode ) {
	switch ( mode ) {
		case BlinkUnderline:
		case SteadyUnderline:
			return BlinkUnderline;
		case BlinkBar:
		case SteadyBar:
			return BlinkBar;
		case BlinkingBlock:
		case BlinkingBlockDefault:
		case SteadyBlock:
			return BlinkingBlock;
		case StExtension:
			return StExtension;
		case TerminalCursorMode::MAX_CURSOR:
			return BlinkingBlock;
	}
	return BlinkingBlock;
}

} // namespace

// Linked spaces are content: line-length, reflow and max-width scans must keep them.
static inline bool isTrailingBlank( const TerminalGlyph& glyph ) {
	return glyph.u == ' ' && ( glyph.mode & GLYPH_LINK_MASK ) == 0;
}

/* A byte that the string-sequence state of tputc() would not simply append as one character: BEL,
 * CAN, SUB and ESC end or abort the string. In UTF-8 mode every non-ASCII byte qualifies, so
 * multi-byte characters (including the two-byte C1 controls such as U+009C ST) and malformed input
 * are decoded on the normal path; otherwise only the raw C1 bytes 0x80-0x9F do. Both cases are
 * ( byte & highBitsMask ) == 0x80. */
static inline unsigned char stringSequenceHighBitsMask( bool utf8 ) {
	return utf8 ? 0x80 : 0xE0;
}

static inline bool isStringSequenceStop( unsigned char byte, unsigned char highBitsMask ) {
	return byte == '\a' || byte == 030 || byte == 032 || byte == 033 ||
		   ( byte & highBitsMask ) == 0x80;
}

static int findStringSequenceStopScalar( const char* data, int begin, int end,
										 unsigned char highBitsMask ) {
	while ( begin < end &&
			!isStringSequenceStop( static_cast<unsigned char>( data[begin] ), highBitsMask ) )
		++begin;
	return begin;
}

#if defined( EE_ARCH_X86_64 )
#if defined( __GNUC__ ) || defined( __clang__ )
__attribute__( ( target( "avx2" ) ) )
#endif
static int findStringSequenceStopAVX2( const char* data, int begin, int end,
									   unsigned char highBitsMask ) {
	const __m256i highBits = _mm256_set1_epi8( static_cast<char>( highBitsMask ) );
	const __m256i c1Prefix = _mm256_set1_epi8( static_cast<char>( 0x80 ) );
	const __m256i bell = _mm256_set1_epi8( 0x07 );
	const __m256i cancel = _mm256_set1_epi8( 0x18 );
	const __m256i substitute = _mm256_set1_epi8( 0x1A );
	const __m256i escape = _mm256_set1_epi8( 0x1B );
	int offset = begin;
	for ( ; offset + 32 <= end; offset += 32 ) {
		const __m256i bytes =
			_mm256_loadu_si256( reinterpret_cast<const __m256i*>( data + offset ) );
		const __m256i high = _mm256_cmpeq_epi8( _mm256_and_si256( bytes, highBits ), c1Prefix );
		const __m256i explicitControls = _mm256_or_si256(
			_mm256_or_si256( _mm256_cmpeq_epi8( bytes, bell ), _mm256_cmpeq_epi8( bytes, cancel ) ),
			_mm256_or_si256( _mm256_cmpeq_epi8( bytes, substitute ),
							 _mm256_cmpeq_epi8( bytes, escape ) ) );
		if ( _mm256_movemask_epi8( _mm256_or_si256( high, explicitControls ) ) != 0 )
			break;
	}
	return findStringSequenceStopScalar( data, offset, end, highBitsMask );
}
#elif defined( EE_ARCH_ARM64 )
static int findStringSequenceStopNEON( const char* data, int begin, int end,
									   unsigned char highBitsMask ) {
	const uint8x16_t highBits = vdupq_n_u8( highBitsMask );
	const uint8x16_t c1Prefix = vdupq_n_u8( 0x80 );
	/* TBL yields 0 for indices >= 32, so one lookup flags BEL, CAN, SUB and ESC and clears every
	 * other byte. */
	alignas( 16 ) static constexpr uint8_t c0Stops[32] = {
		0, 0, 0, 0, 0, 0, 0, 0xFF, 0,	 0, 0,	  0,	0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0,	   0xFF, 0, 0xFF, 0xFF, 0, 0, 0, 0 };
	const uint8x16x2_t c0Table = { { vld1q_u8( c0Stops ), vld1q_u8( c0Stops + 16 ) } };
	const auto stops = [&]( uint8x16_t bytes ) {
		return vorrq_u8( vqtbl2q_u8( c0Table, bytes ),
						 vceqq_u8( vandq_u8( bytes, highBits ), c1Prefix ) );
	};
	const auto* bytes = reinterpret_cast<const uint8_t*>( data );
	int offset = begin;
	for ( ; offset + 64 <= end; offset += 64 ) {
		const uint8x16_t any = vorrq_u8( vorrq_u8( stops( vld1q_u8( bytes + offset ) ),
												   stops( vld1q_u8( bytes + offset + 16 ) ) ),
										 vorrq_u8( stops( vld1q_u8( bytes + offset + 32 ) ),
												   stops( vld1q_u8( bytes + offset + 48 ) ) ) );
		if ( vmaxvq_u8( any ) != 0 )
			break;
	}
	return findStringSequenceStopScalar( data, offset, end, highBitsMask );
}
#endif

typedef int ( *string_sequence_stop_func )( const char*, int, int, unsigned char );

static string_sequence_stop_func resolveStringSequenceStopFn() {
#if defined( EE_ARCH_ARM64 )
	return findStringSequenceStopNEON;
#elif defined( EE_ARCH_X86_64 )
	if ( CPU::hasAVX2() )
		return findStringSequenceStopAVX2;
#endif
	return findStringSequenceStopScalar;
}

/* The scanners run for every parsed chunk: resolve them once at load time, at file scope, so calls
 * pay no CPU check or function-local static guard. */
static const string_sequence_stop_func findStringSequenceStopImpl = resolveStringSequenceStopFn();

/* Returns the end of the run in [begin, end) that a string sequence appends verbatim. */
static inline int findStringSequenceStop( const char* data, int begin, int end, bool utf8 ) {
	return findStringSequenceStopImpl( data, begin, end, stringSequenceHighBitsMask( utf8 ) );
}

/* Printable ASCII is 0x20-0x7E: ( byte - 0x20 ) wraps every other byte to >= 0x5F. */
static inline bool isPrintableAscii( unsigned char byte ) {
	return static_cast<unsigned char>( byte - 0x20 ) < 0x5F;
}

static int findPrintableAsciiEndScalar( const char* data, int begin, int end ) {
	while ( begin < end && isPrintableAscii( static_cast<unsigned char>( data[begin] ) ) )
		++begin;
	return begin;
}

#if defined( EE_ARCH_X86_64 )
#if defined( __GNUC__ ) || defined( __clang__ )
__attribute__( ( target( "avx2" ) ) )
#endif
static int findPrintableAsciiEndAVX2( const char* data, int begin, int end ) {
	const __m256i space = _mm256_set1_epi8( 0x20 );
	const __m256i printableCount = _mm256_set1_epi8( 0x5F );
	int offset = begin;
	for ( ; offset + 32 <= end; offset += 32 ) {
		const __m256i shifted = _mm256_sub_epi8(
			_mm256_loadu_si256( reinterpret_cast<const __m256i*>( data + offset ) ), space );
		/* AVX2 has no unsigned byte compare: shifted >= 0x5F exactly when max() keeps it. */
		const __m256i stops =
			_mm256_cmpeq_epi8( _mm256_max_epu8( shifted, printableCount ), shifted );
		if ( _mm256_movemask_epi8( stops ) != 0 )
			break;
	}
	return findPrintableAsciiEndScalar( data, offset, end );
}
#elif defined( EE_ARCH_ARM64 )
static int findPrintableAsciiEndNEON( const char* data, int begin, int end ) {
	const uint8x16_t space = vdupq_n_u8( 0x20 );
	const uint8x16_t printableCount = vdupq_n_u8( 0x5F );
	const auto stops = [&]( uint8x16_t bytes ) {
		return vcgeq_u8( vsubq_u8( bytes, space ), printableCount );
	};
	const auto* bytes = reinterpret_cast<const uint8_t*>( data );
	int offset = begin;
	for ( ; offset + 64 <= end; offset += 64 ) {
		const uint8x16_t any = vorrq_u8( vorrq_u8( stops( vld1q_u8( bytes + offset ) ),
												   stops( vld1q_u8( bytes + offset + 16 ) ) ),
										 vorrq_u8( stops( vld1q_u8( bytes + offset + 32 ) ),
												   stops( vld1q_u8( bytes + offset + 48 ) ) ) );
		if ( vmaxvq_u8( any ) != 0 )
			break;
	}
	return findPrintableAsciiEndScalar( data, offset, end );
}
#endif

typedef int ( *printable_ascii_end_func )( const char*, int, int );

static printable_ascii_end_func resolvePrintableAsciiEndFn() {
#if defined( EE_ARCH_ARM64 )
	return findPrintableAsciiEndNEON;
#elif defined( EE_ARCH_X86_64 )
	if ( CPU::hasAVX2() )
		return findPrintableAsciiEndAVX2;
#endif
	return findPrintableAsciiEndScalar;
}

/* Returns the end of the printable ASCII run that starts at begin. Resolved like
 * findStringSequenceStopImpl. */
static const printable_ascii_end_func findPrintableAsciiEnd = resolvePrintableAsciiEndFn();

static void fillGlyphsScalar( Line glyphs, int count, const TerminalGlyph& blank ) {
	const TerminalGlyph pattern = blank;
	// Copy four glyphs per iteration to reduce loop overhead when std::fill_n remains scalar.
	while ( count >= 4 ) {
		glyphs[0] = pattern;
		glyphs[1] = pattern;
		glyphs[2] = pattern;
		glyphs[3] = pattern;
		glyphs += 4;
		count -= 4;
	}
	std::fill_n( glyphs, count, pattern );
}

#if defined( EE_ARCH_ARM64 )
static void fillGlyphsNEON( Line glyphs, int count, const TerminalGlyph& blank ) {
	const uint8x16_t pattern = vld1q_u8( reinterpret_cast<const uint8_t*>( &blank ) );
	while ( count >= 4 ) {
		vst1q_u8( reinterpret_cast<uint8_t*>( glyphs ), pattern );
		vst1q_u8( reinterpret_cast<uint8_t*>( glyphs + 1 ), pattern );
		vst1q_u8( reinterpret_cast<uint8_t*>( glyphs + 2 ), pattern );
		vst1q_u8( reinterpret_cast<uint8_t*>( glyphs + 3 ), pattern );
		glyphs += 4;
		count -= 4;
	}
	while ( count-- > 0 )
		vst1q_u8( reinterpret_cast<uint8_t*>( glyphs++ ), pattern );
}
#elif defined( EE_ARCH_X86_64 )
static void fillGlyphsSSE2( Line glyphs, int count, const TerminalGlyph& blank ) {
	const __m128i pattern = _mm_loadu_si128( reinterpret_cast<const __m128i*>( &blank ) );
	while ( count >= 4 ) {
		_mm_storeu_si128( reinterpret_cast<__m128i*>( glyphs ), pattern );
		_mm_storeu_si128( reinterpret_cast<__m128i*>( glyphs + 1 ), pattern );
		_mm_storeu_si128( reinterpret_cast<__m128i*>( glyphs + 2 ), pattern );
		_mm_storeu_si128( reinterpret_cast<__m128i*>( glyphs + 3 ), pattern );
		glyphs += 4;
		count -= 4;
	}
	while ( count-- > 0 )
		_mm_storeu_si128( reinterpret_cast<__m128i*>( glyphs++ ), pattern );
}

#if defined( __GNUC__ ) || defined( __clang__ )
__attribute__( ( target( "avx2" ) ) )
#endif
static void fillGlyphsAVX2( Line glyphs, int count, const TerminalGlyph& blank ) {
	const __m256i pattern = _mm256_broadcastsi128_si256(
		_mm_loadu_si128( reinterpret_cast<const __m128i*>( &blank ) ) );
	while ( count >= 4 ) {
		_mm256_storeu_si256( reinterpret_cast<__m256i*>( glyphs ), pattern );
		_mm256_storeu_si256( reinterpret_cast<__m256i*>( glyphs + 2 ), pattern );
		glyphs += 4;
		count -= 4;
	}
	if ( count >= 2 ) {
		_mm256_storeu_si256( reinterpret_cast<__m256i*>( glyphs ), pattern );
		glyphs += 2;
		count -= 2;
	}
	if ( count ) {
		_mm_storeu_si128( reinterpret_cast<__m128i*>( glyphs ), _mm256_castsi256_si128( pattern ) );
	}
}
#endif

typedef void ( *fill_glyphs_func )( Line, int, const TerminalGlyph& );

static fill_glyphs_func resolveFillGlyphsFn() {
#if defined( EE_ARCH_ARM64 )
	if ( CPU::hasNEON() )
		return fillGlyphsNEON;
#elif defined( EE_ARCH_X86_64 )
	if ( CPU::hasAVX2() )
		return fillGlyphsAVX2;
	return fillGlyphsSSE2; // SSE2 is part of the x86-64 baseline.
#endif
	return fillGlyphsScalar;
}

// Resolve once like the scanners above: no feature checks or local-static guards per clear.
static const fill_glyphs_func fillGlyphsImpl = resolveFillGlyphsFn();

namespace {

/* Printable ASCII bytes as a run for TerminalEmulator::tputrun(). */
struct AsciiRun {
	/* Every character is one column wide, so a row segment's length is known up front. */
	static constexpr bool Narrow = true;
	const char* text;

	Rune codepoint( int i ) const { return static_cast<uchar>( text[i] ); }

	int width( int ) const { return 1; }

	uint32_t mode( int ) const { return 0; }
};

/* One printable ASCII character repeated, for REP. */
struct RepeatRun {
	static constexpr bool Narrow = true;
	Rune character;

	Rune codepoint( int ) const { return character; }

	int width( int ) const { return 1; }

	uint32_t mode( int ) const { return 0; }
};

} // namespace

#if defined( EE_ARCH_X86_64 )
#if defined( __GNUC__ ) || defined( __clang__ )
__attribute__( ( target( "avx2" ) ) )
#endif
static int trailingNonSpaceWidthAVX2( Line line, int width, int minimumWidth ) {
	// Contiguous loads of two glyphs each (u, mode, fg, bg) are cheaper than gathers. A glyph is
	// blank when its codepoint is a space and its mode carries no hyperlink; fg/bg are ignored.
	const __m256i keep = _mm256_setr_epi32( -1, static_cast<int>( GLYPH_LINK_MASK ), 0, 0, -1,
											static_cast<int>( GLYPH_LINK_MASK ), 0, 0 );
	const __m256i blank = _mm256_setr_epi32( ' ', 0, 0, 0, ' ', 0, 0, 0 );
	while ( width - minimumWidth >= 8 ) {
		int start = width - 8;
		unsigned int nonSpaces = 0;
		for ( int pair = 0; pair < 4; ++pair ) {
			const __m256i glyphs =
				_mm256_loadu_si256( reinterpret_cast<const __m256i*>( line + start + pair * 2 ) );
			const auto equal = static_cast<unsigned int>( _mm256_movemask_epi8(
				_mm256_cmpeq_epi32( _mm256_and_si256( glyphs, keep ), blank ) ) );
			nonSpaces |= static_cast<unsigned int>( ( equal & 0xFFFFu ) != 0xFFFFu )
						 << ( pair * 2 );
			nonSpaces |= static_cast<unsigned int>( ( equal >> 16 ) != 0xFFFFu )
						 << ( pair * 2 + 1 );
		}
		if ( nonSpaces != 0 )
			return start + std::bit_width( nonSpaces );
		width = start;
	}
	while ( width > minimumWidth && isTrailingBlank( line[width - 1] ) )
		--width;
	return width;
}
#elif defined( EE_ARCH_ARM64 )
static int trailingNonSpaceWidthNEON( Line line, int width, int minimumWidth ) {
	const uint32x4_t spaces = vdupq_n_u32( ' ' );
	const uint32x4_t linkMask = vdupq_n_u32( GLYPH_LINK_MASK );
	while ( width - minimumWidth >= 4 ) {
		int start = width - 4;
		const uint32x4x4_t glyphs = vld4q_u32( reinterpret_cast<const uint32_t*>( line + start ) );
		const uint32x4_t blanks = vandq_u32( vceqq_u32( glyphs.val[0], spaces ),
											 vceqzq_u32( vandq_u32( glyphs.val[1], linkMask ) ) );
		if ( vminvq_u32( blanks ) != UINT32_MAX ) {
			for ( int x = width - 1; x >= start; --x )
				if ( !isTrailingBlank( line[x] ) )
					return x + 1;
		}
		width = start;
	}
	while ( width > minimumWidth && isTrailingBlank( line[width - 1] ) )
		--width;
	return width;
}
#endif

/* identification sequence returned in DA and DECID */
static const char* vtiden = "\033[?6c";

/*
 * word delimiter string
 *
 * More advanced example: L" `'\"()[]{}"
 */
const static unsigned int worddelimiters[] = { ' ', 0 };

/*
 * spaces per tab
 *
 * When you are changing this value, don't forget to adapt the »it« value in
 * the st.info and appropriately install the st.info in the environment where
 * you use this st version.
 *
 *	it#$tabspaces,
 *
 * Secondly make sure your kernel is not expanding tabs. When running `stty
 * -a` »tab0« should appear. You can tell the terminal to not expand tabs by
 *  running following command:
 *
 *	stty tabs
 */
static const unsigned int tabspaces = 4;

#ifdef _WIN32
#define MICROSOFT_WINDOWS_WINBASE_H_DEFINE_INTERLOCKED_CPLUSPLUS_OVERLOADS 0
#include <windows.h>
#endif

#define MIN( a, b ) ( ( a ) < ( b ) ? ( a ) : ( b ) )
#define MAX( a, b ) ( ( a ) < ( b ) ? ( b ) : ( a ) )
#define LEN( a ) ( sizeof( a ) / sizeof( a )[0] )
#define BETWEEN( x, a, b ) ( ( a ) <= ( x ) && ( x ) <= ( b ) )
#define DIVCEIL( n, d ) ( ( ( n ) + ( ( d ) - 1 ) ) / ( d ) )
#define DEFAULT( a, b ) ( a ) = ( a ) ? ( a ) : ( b )
#define LIMIT( x, a, b ) ( x ) = ( x )<( a ) ? ( a ) : ( x )>( b ) ? ( b ) : ( x )
#define ATTRCMP( a, b ) ( ( a ).mode != ( b ).mode || ( a ).fg != ( b ).fg || ( a ).bg != ( b ).bg )
#define TIMEDIFF( t1, t2 ) ( ( t1.tv_sec - t2.tv_sec ) * 1000 + ( t1.tv_nsec - t2.tv_nsec ) / 1E6 )
#define MODBIT( x, set, bit ) ( ( set ) ? ( ( x ) |= ( bit ) ) : ( ( x ) &= ~( bit ) ) )

#define TRUECOLOR( r, g, b ) ( 1 << 24 | ( r ) << 16 | ( g ) << 8 | ( b ) )
#define IS_TRUECOL( x ) ( 1 << 24 & ( x ) )

static int kittyDiacriticIndex( Rune value ) {
	static constexpr Rune values[] = {
		0x0305,	 0x030D,  0x030E,  0x0310,	0x0312,	 0x033D,  0x033E,  0x033F,	0x0346,	 0x034A,
		0x034B,	 0x034C,  0x0350,  0x0351,	0x0352,	 0x0357,  0x035B,  0x0363,	0x0364,	 0x0365,
		0x0366,	 0x0367,  0x0368,  0x0369,	0x036A,	 0x036B,  0x036C,  0x036D,	0x036E,	 0x036F,
		0x0483,	 0x0484,  0x0485,  0x0486,	0x0487,	 0x0592,  0x0593,  0x0594,	0x0595,	 0x0597,
		0x0598,	 0x0599,  0x059C,  0x059D,	0x059E,	 0x059F,  0x05A0,  0x05A1,	0x05A8,	 0x05A9,
		0x05AB,	 0x05AC,  0x05AF,  0x05C4,	0x0610,	 0x0611,  0x0612,  0x0613,	0x0614,	 0x0615,
		0x0616,	 0x0617,  0x0657,  0x0658,	0x0659,	 0x065A,  0x065B,  0x065D,	0x065E,	 0x06D6,
		0x06D7,	 0x06D8,  0x06D9,  0x06DA,	0x06DB,	 0x06DC,  0x06DF,  0x06E0,	0x06E1,	 0x06E2,
		0x06E4,	 0x06E7,  0x06E8,  0x06EB,	0x06EC,	 0x0730,  0x0732,  0x0733,	0x0735,	 0x0736,
		0x073A,	 0x073D,  0x073F,  0x0740,	0x0741,	 0x0743,  0x0745,  0x0747,	0x0749,	 0x074A,
		0x07EB,	 0x07EC,  0x07ED,  0x07EE,	0x07EF,	 0x07F0,  0x07F1,  0x07F3,	0x0816,	 0x0817,
		0x0818,	 0x0819,  0x081B,  0x081C,	0x081D,	 0x081E,  0x081F,  0x0820,	0x0821,	 0x0822,
		0x0823,	 0x0825,  0x0826,  0x0827,	0x0829,	 0x082A,  0x082B,  0x082C,	0x082D,	 0x0951,
		0x0953,	 0x0954,  0x0F82,  0x0F83,	0x0F86,	 0x0F87,  0x135D,  0x135E,	0x135F,	 0x17DD,
		0x193A,	 0x1A17,  0x1A75,  0x1A76,	0x1A77,	 0x1A78,  0x1A79,  0x1A7A,	0x1A7B,	 0x1A7C,
		0x1B6B,	 0x1B6D,  0x1B6E,  0x1B6F,	0x1B70,	 0x1B71,  0x1B72,  0x1B73,	0x1CD0,	 0x1CD1,
		0x1CD2,	 0x1CDA,  0x1CDB,  0x1CE0,	0x1DC0,	 0x1DC1,  0x1DC3,  0x1DC4,	0x1DC5,	 0x1DC6,
		0x1DC7,	 0x1DC8,  0x1DC9,  0x1DCB,	0x1DCC,	 0x1DD1,  0x1DD2,  0x1DD3,	0x1DD4,	 0x1DD5,
		0x1DD6,	 0x1DD7,  0x1DD8,  0x1DD9,	0x1DDA,	 0x1DDB,  0x1DDC,  0x1DDD,	0x1DDE,	 0x1DDF,
		0x1DE0,	 0x1DE1,  0x1DE2,  0x1DE3,	0x1DE4,	 0x1DE5,  0x1DE6,  0x1DFE,	0x20D0,	 0x20D1,
		0x20D4,	 0x20D5,  0x20D6,  0x20D7,	0x20DB,	 0x20DC,  0x20E1,  0x20E7,	0x20E9,	 0x20F0,
		0x2CEF,	 0x2CF0,  0x2CF1,  0x2DE0,	0x2DE1,	 0x2DE2,  0x2DE3,  0x2DE4,	0x2DE5,	 0x2DE6,
		0x2DE7,	 0x2DE8,  0x2DE9,  0x2DEA,	0x2DEB,	 0x2DEC,  0x2DED,  0x2DEE,	0x2DEF,	 0x2DF0,
		0x2DF1,	 0x2DF2,  0x2DF3,  0x2DF4,	0x2DF5,	 0x2DF6,  0x2DF7,  0x2DF8,	0x2DF9,	 0x2DFA,
		0x2DFB,	 0x2DFC,  0x2DFD,  0x2DFE,	0x2DFF,	 0xA66F,  0xA67C,  0xA67D,	0xA6F0,	 0xA6F1,
		0xA8E0,	 0xA8E1,  0xA8E2,  0xA8E3,	0xA8E4,	 0xA8E5,  0xA8E6,  0xA8E7,	0xA8E8,	 0xA8E9,
		0xA8EA,	 0xA8EB,  0xA8EC,  0xA8ED,	0xA8EE,	 0xA8EF,  0xA8F0,  0xA8F1,	0xAAB0,	 0xAAB2,
		0xAAB3,	 0xAAB7,  0xAAB8,  0xAABE,	0xAABF,	 0xAAC1,  0xFE20,  0xFE21,	0xFE22,	 0xFE23,
		0xFE24,	 0xFE25,  0xFE26,  0x10A0F, 0x10A38, 0x1D185, 0x1D186, 0x1D187, 0x1D188, 0x1D189,
		0x1D1AA, 0x1D1AB, 0x1D1AC, 0x1D1AD, 0x1D242, 0x1D243, 0x1D244,
	};
	for ( size_t i = 0; i < sizeof( values ) / sizeof( values[0] ); ++i ) {
		if ( values[i] == value )
			return static_cast<int>( i );
	}
	return -1;
}

/* Arbitrary sizes */
#define UTF_INVALID 0xFFFD
#define UTF_SIZ 4

/* macros */

#define IS_SET( flag ) ( ( mTerm.mode & ( flag ) ) != 0 )
#define ISCONTROLC0( c ) ( BETWEEN( c, 0, 0x1f ) || ( c ) == 0x7f )
#define ISCONTROLC1( c ) ( BETWEEN( c, 0x80, 0x9f ) )
#define ISCONTROL( c ) ( ISCONTROLC0( c ) || ISCONTROLC1( c ) )
#define ISDELIM( u ) ( u && _wcschr( worddelimiters, u ) )
#define TLINE( y )                                                                                \
	( ( y ) < mTerm.scr && mTerm.histsize > 0                                                     \
		  ? mTerm.hist[( ( y ) + mTerm.histi - mTerm.scr + mTerm.histsize + 1 ) % mTerm.histsize] \
		  : mTerm.line[( y ) - mTerm.scr] )

typedef struct emoji_range {
	int32_t min_code;
	int32_t max_code;
	uint8_t bitmap[347];
} emoji_range_t;

static const emoji_range_t bmp_emoji_block = {
	0x231a,
	0x2b55,
	{ 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x47, 0x02, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x18, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc0, 0xff, 0x03, 0x00,
	  0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x02, 0x80, 0x00, 0x03, 0x00, 0x18, 0x0c, 0x10, 0x04,
	  0x00, 0x00, 0x01, 0x0b, 0x09, 0x08, 0x03, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x14,
	  0x2e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x38, 0x00, 0x00, 0x40, 0x00, 0x20, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x08 } };

static const emoji_range_t smp_emoji_block = {
	0x1f004,
	0x1fad6,
	{ 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0xe4, 0x7f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x40, 0x00, 0x00, 0xc8, 0x77, 0x00, 0x00, 0x30, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0xff, 0xff, 0xff, 0x1f, 0x00, 0xfe, 0xfb, 0xff, 0xff,
	  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfd, 0xff, 0xff, 0x00, 0xf0, 0xff, 0xff, 0xff, 0xff,
	  0x7f, 0xf8, 0x00, 0xf0, 0xff, 0x1f, 0xf1, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	  0xd7, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xf9, 0xff, 0xff, 0xff, 0xff, 0xff,
	  0xff, 0xff, 0x03, 0x80, 0xf7, 0xff, 0xff, 0x0f, 0x00, 0x40, 0x00, 0x00, 0x00, 0x06, 0x00,
	  0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xff, 0xff, 0xff, 0xff,
	  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0xff, 0xff,
	  0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x03, 0x71, 0x0e, 0x00, 0x80, 0x01, 0xff, 0x01, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0xff, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f, 0xff, 0xfb, 0xff, 0xff, 0xff,
	  0xff, 0xff, 0xdf, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0xff,
	  0xff, 0xff, 0xff, 0xff, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	  0x00, 0x00, 0x00, 0xf0, 0x71, 0xf0, 0x07, 0xf0, 0xff, 0xff, 0x1f, 0xf0, 0x07, 0x70, 0x00,
	  0xf0, 0x07 } };

static inline bool is_emoji_in( const emoji_range_t& range, int32_t code ) {
	const int ofs = code - range.min_code;
	return ( range.bitmap[ofs / 8] >> ( ofs % 8 ) ) & 1;
}

/* Called for every non-ASCII character: the two blocks are tested directly, so most text (CJK
 * included) is rejected with range compares alone. */
static inline bool is_emoji( int32_t code ) {
	if ( code >= bmp_emoji_block.min_code && code <= bmp_emoji_block.max_code )
		return is_emoji_in( bmp_emoji_block, code );
	if ( code >= smp_emoji_block.min_code && code <= smp_emoji_block.max_code )
		return is_emoji_in( smp_emoji_block, code );
	return false;
}

static size_t _wcslen( const Rune* s ) {
	const Rune* a;
	for ( a = s; *s; s++ )
		;
	return s - a;
}

static Rune* _wcschr( const Rune* s, const Rune& c ) {
	if ( !c )
		return (Rune*)s + _wcslen( s );
	for ( ; *s && *s != c; s++ )
		;
	return *s ? (Rune*)s : 0;
}

static const uchar utfbyte[UTF_SIZ + 1] = { 0x80, 0, 0xC0, 0xE0, 0xF0 };
static const uchar utfmask[UTF_SIZ + 1] = { 0xC0, 0x80, 0xE0, 0xF0, 0xF8 };
static const Rune utfmin[UTF_SIZ + 1] = { 0, 0, 0x80, 0x800, 0x10000 };
static const Rune utfmax[UTF_SIZ + 1] = { 0x10FFFF, 0x7F, 0x7FF, 0xFFFF, 0x10FFFF };

static int isboxdraw( const Rune& u ) {
	Rune block = u & ~0xff;
	return ( block == 0x2500 && boxdata[u & 0xFF] ) || ( block == 0x2800 );
}

/* the "index" is actually the entire shape data encoded as ushort */
ushort TerminalEmulator::boxdrawindex( const TerminalGlyph* g ) {
	if ( ( g->u & ~0xff ) == 0x2800 )
		return BRL | ( g->u & 0xFF );
	if ( ( g->mode & ATTR_BOLD ) )
		return BDB | boxdata[g->u & 0xFF];
	return boxdata[g->u & 0xFF];
}

#define xfree( p ) eeFree( p )
#define xmalloc( p ) eeMalloc( p )
#define xrealloc( p, len ) eeRealloc( p, len )

static size_t utf8decode( const char*, Rune*, size_t );
static Rune utf8decodebyte( char, size_t* );
static char utf8encodebyte( Rune, size_t );
static size_t utf8validate( Rune*, size_t );
static size_t utf8encode( Rune, char* );

// static intmax_t xwrite( int, const char*, size_t );

size_t utf8decode( const char* c, Rune* u, size_t clen ) {
	size_t i, j, len, type;
	Rune udecoded;

	*u = UTF_INVALID;
	if ( !clen )
		return 0;
	udecoded = utf8decodebyte( c[0], &len );
	if ( !BETWEEN( len, 1, UTF_SIZ ) )
		return 1;
	for ( i = 1, j = 1; i < clen && j < len; ++i, ++j ) {
		udecoded = ( udecoded << 6 ) | utf8decodebyte( c[i], &type );
		if ( type != 0 )
			return j;
	}
	if ( j < len )
		return 0;
	*u = udecoded;
	utf8validate( u, len );

	return len;
}

Rune utf8decodebyte( char c, size_t* i ) {
	for ( *i = 0; *i < LEN( utfmask ); ++( *i ) )
		if ( ( (uchar)c & utfmask[*i] ) == utfbyte[*i] )
			return (uchar)c & ~utfmask[*i];

	return 0;
}

size_t utf8encode( Rune u, char* c ) {
	size_t len, i;

	len = utf8validate( &u, 0 );
	if ( len > UTF_SIZ )
		return 0;

	for ( i = len - 1; i != 0; --i ) {
		c[i] = utf8encodebyte( u, 0 );
		u >>= 6;
	}
	c[0] = utf8encodebyte( u, len );

	return len;
}

char utf8encodebyte( Rune u, size_t i ) {
	return utfbyte[i] | ( u & ~utfmask[i] );
}

size_t utf8validate( Rune* u, size_t i ) {
	if ( !BETWEEN( *u, utfmin[i], utfmax[i] ) || BETWEEN( *u, 0xD800, 0xDFFF ) )
		*u = UTF_INVALID;
	for ( i = 1; *u > utfmax[i]; ++i )
		;

	return i;
}

void TerminalEmulator::selinit( void ) {
	mSel.mode = SEL_IDLE;
	mSel.snap = 0;
	mSel.ob.x = -1;
}

int TerminalEmulator::tlinelen( int y ) const {
	if ( y < mTerm.scr - mTerm.histlen || y >= mTerm.scr + mTerm.row )
		return 0;

	int i = mTerm.col;

	if ( TLINE( y )[i - 1].mode & ATTR_WRAP )
		return i;

	while ( i > 0 && isTrailingBlank( TLINE( y )[i - 1] ) )
		--i;

	return i;
}

int TerminalEmulator::tlinelen( Line line, int col ) const {
	int i = col;
	if ( i > 0 && ( line[i - 1].mode & ATTR_WRAP ) )
		return i;
	/* Scan backwards in 4-glyph steps while possible: the trailing-run check is
	 * branch-light and the common cases are either a full-width wrapped line
	 * or a short trailing space run, so this keeps the scan cheap without
	 * changing semantics. */
	while ( i >= 4 && isTrailingBlank( line[i - 1] ) && isTrailingBlank( line[i - 2] ) &&
			isTrailingBlank( line[i - 3] ) && isTrailingBlank( line[i - 4] ) )
		i -= 4;
	while ( i > 0 && isTrailingBlank( line[i - 1] ) )
		--i;
	return i;
}

void TerminalEmulator::setSearchQuery( TerminalSearchQuery query ) {
	TerminalSearchMatch previousMatch;
	const bool preserveCurrent =
		query.requestId == mSearchQuery.requestId && mCurrentSearchMatch >= 0 &&
		mCurrentSearchMatch < static_cast<Int32>( mSearch.matches().size() );
	if ( preserveCurrent )
		previousMatch = mSearch.matches()[mCurrentSearchMatch];
	mSearchQuery = std::move( query );
	mSearchDirty = false;
	mSearchRefreshClock.restart();
	mSearchRows.clear();
	if ( !TerminalSearch::isQuerySearchable( mSearchQuery ) ) {
		mSearch.search( mSearchRows, mSearchQuery, &mClusters );
		mCurrentSearchMatch = -1;
		redraw();
		return;
	}
	if ( tisaltscr() ) {
		mSearchRows.reserve( mTerm.row );
		for ( int row = 0; row < mTerm.row; ++row ) {
			const int length = tlinelen( mTerm.line[row], mTerm.col );
			mSearchRows.push_back(
				{ mTerm.line[row], TerminalBufferSource::AlternateScreen, row, mTerm.col, length,
				  length > 0 && ( mTerm.line[row][length - 1].mode & ATTR_WRAP ) } );
		}
	} else {
		mSearchRows.reserve( mTerm.histlen + mTerm.row );
		for ( int row = -mTerm.histlen; row < mTerm.row; ++row ) {
			Line line =
				row < 0 ? mTerm.hist[( row + mTerm.histi + mTerm.histsize + 1 ) % mTerm.histsize]
						: mTerm.line[row];
			const int length = tlinelen( line, mTerm.col );
			mSearchRows.push_back(
				{ line,
				  row < 0 ? TerminalBufferSource::MainHistory : TerminalBufferSource::MainScreen,
				  row, mTerm.col, length, length > 0 && ( line[length - 1].mode & ATTR_WRAP ) } );
		}
	}
	mSearch.search( mSearchRows, mSearchQuery, &mClusters );
	mCurrentSearchMatch = mSearch.matches().empty() ? -1 : 0;
	if ( preserveCurrent ) {
		const auto& matches = mSearch.matches();
		for ( size_t index = 0; index < matches.size(); ++index ) {
			if ( matches[index].start.source == previousMatch.start.source &&
				 matches[index].start.row == previousMatch.start.row &&
				 matches[index].start.column == previousMatch.start.column ) {
				mCurrentSearchMatch = static_cast<Int32>( index );
				break;
			}
		}
	}
	if ( mCurrentSearchMatch >= 0 )
		navigateSearch( 0 );
	else
		redraw();
}

void TerminalEmulator::navigateSearch( int direction ) {
	const auto& matches = mSearch.matches();
	if ( matches.empty() )
		return;
	if ( direction != 0 ) {
		mCurrentSearchMatch =
			( mCurrentSearchMatch + direction + static_cast<Int32>( matches.size() ) ) %
			static_cast<Int32>( matches.size() );
	}
	const auto& match = matches[mCurrentSearchMatch];
	if ( match.start.source == TerminalBufferSource::MainHistory ) {
		TerminalArg scroll( eeclamp( static_cast<int>( -match.start.row ), 0, mTerm.histlen ) );
		kscrollto( &scroll );
	} else if ( match.start.source == TerminalBufferSource::MainScreen && mTerm.scr != 0 ) {
		TerminalArg scroll( 0 );
		kscrollto( &scroll );
	}
	redraw();
}

void TerminalEmulator::clearSearch() {
	mSearchQuery = {};
	mSearch.search( {}, mSearchQuery );
	mCurrentSearchMatch = -1;
	mSearchDirty = false;
	redraw();
}

const std::vector<TerminalSearchMatch>& TerminalEmulator::getSearchMatches() const {
	return mSearch.matches();
}

Int32 TerminalEmulator::getCurrentSearchMatch() const {
	return mCurrentSearchMatch;
}

int TerminalEmulator::tiswrapped( int y ) {
	int len = tlinelen( y );

	return len > 0 && ( TLINE( y )[len - 1].mode & ATTR_WRAP );
}

TerminalSelectionMode TerminalEmulator::getSelectionMode() const {
	return (TerminalSelectionMode)mSel.mode;
}

void TerminalEmulator::selstart( int col, int row, int snap ) {
	selclear();
	mSel.mode = SEL_EMPTY;
	mSel.type = SEL_REGULAR;
	mSel.alt = IS_SET( MODE_ALTSCREEN );
	mSel.snap = snap;
	mSel.oe.x = mSel.ob.x = col;
	mSel.oe.y = mSel.ob.y = row;
	selnormalize();

	if ( mSel.snap != 0 )
		mSel.mode = SEL_READY;
	tsetdirt( mSel.nb.y, mSel.ne.y );
}

void TerminalEmulator::selextend( int col, int row, int type, int done ) {
	int oldey, oldex, oldsby, oldsey, oldtype;

	if ( type == SEL_KEEP_TYPE ? !hasSelection() : mSel.mode == SEL_IDLE )
		return;
	if ( done && mSel.mode == SEL_EMPTY ) {
		selclear();
		return;
	}

	oldey = mSel.oe.y;
	oldex = mSel.oe.x;
	oldsby = mSel.nb.y;
	oldsey = mSel.ne.y;
	oldtype = mSel.type;

	mSel.oe.x = col;
	mSel.oe.y = row;
	if ( type != SEL_KEEP_TYPE )
		mSel.type = type;
	selnormalize();

	if ( oldey != mSel.oe.y || oldex != mSel.oe.x || oldtype != mSel.type ||
		 mSel.mode == SEL_EMPTY )
		tsetdirt( MIN( mSel.nb.y, oldsby ), MAX( mSel.ne.y, oldsey ) );

	mSel.mode = done ? SEL_IDLE : SEL_READY;
}

void TerminalEmulator::selnormalize( void ) {
	int i;

	if ( mSel.type == SEL_REGULAR && mSel.ob.y != mSel.oe.y ) {
		mSel.nb.x = mSel.ob.y < mSel.oe.y ? mSel.ob.x : mSel.oe.x;
		mSel.ne.x = mSel.ob.y < mSel.oe.y ? mSel.oe.x : mSel.ob.x;
	} else {
		mSel.nb.x = MIN( mSel.ob.x, mSel.oe.x );
		mSel.ne.x = MAX( mSel.ob.x, mSel.oe.x );
	}
	mSel.nb.y = MIN( mSel.ob.y, mSel.oe.y );
	mSel.ne.y = MAX( mSel.ob.y, mSel.oe.y );

	selsnap( &mSel.nb.x, &mSel.nb.y, -1 );
	selsnap( &mSel.ne.x, &mSel.ne.y, +1 );

	/* selection is over terminal size? */
	// mSel.nb.y = MIN( mTerm.bot, mSel.nb.y );
	// mSel.ne.y = MIN( mTerm.bot, mSel.ne.y );

	/* expand selection over line breaks */
	if ( mSel.type == SEL_RECTANGULAR )
		return;
	i = tlinelen( mSel.nb.y );
	if ( i < mSel.nb.x )
		mSel.nb.x = i;
	if ( tlinelen( mSel.ne.y ) <= mSel.ne.x )
		mSel.ne.x = mTerm.col - 1;
}

int TerminalEmulator::selected( int x, int y ) {
	if ( mSel.mode == SEL_EMPTY || mSel.ob.x == -1 || mSel.alt != IS_SET( MODE_ALTSCREEN ) )
		return 0;

	if ( mSel.type == SEL_RECTANGULAR )
		return BETWEEN( y, mSel.nb.y, mSel.ne.y ) && BETWEEN( x, mSel.nb.x, mSel.ne.x );

	return BETWEEN( y, mSel.nb.y, mSel.ne.y ) && ( y != mSel.nb.y || x >= mSel.nb.x ) &&
		   ( y != mSel.ne.y || x <= mSel.ne.x );
}

void TerminalEmulator::selsnap( int* x, int* y, int direction ) {
	int newx, newy, xt, yt;
	int delim, prevdelim;
	TerminalGlyph *gp, *prevgp;

	switch ( mSel.snap ) {
		case SNAP_WORD:
			/*
			 * Snap around if the word wraps around at the end or
			 * beginning of a line.
			 */
			*x = eeclamp( *x, 0, mTerm.col - 1 );
			prevgp = &TLINE( *y )[*x];
			prevdelim = ISDELIM( glyphBaseCodepoint( *prevgp ) );
			for ( ;; ) {
				newx = *x + direction;
				newy = *y;
				if ( !BETWEEN( newx, 0, mTerm.col - 1 ) ) {
					newy += direction;
					newx = ( newx + mTerm.col ) % mTerm.col;
					if ( !BETWEEN( newy, 0, mTerm.row - 1 ) )
						break;

					if ( direction > 0 )
						yt = *y, xt = *x;
					else
						yt = newy, xt = newx;
					if ( !( TLINE( yt )[xt].mode & ATTR_WRAP ) )
						break;
				}

				if ( newx >= tlinelen( newy ) )
					break;

				gp = &TLINE( newy )[newx];
				delim = ISDELIM( glyphBaseCodepoint( *gp ) );
				if ( !( gp->mode & ATTR_WDUMMY ) &&
					 ( delim != prevdelim || ( delim && gp->u != prevgp->u ) ) )
					break;

				*x = newx;
				*y = newy;
				prevgp = gp;
				prevdelim = delim;
			}
			break;
		case SNAP_LINE:
			/*
			 * Snap around if the the previous line or the current one
			 * has set ATTR_WRAP at its end. Then the whole next or
			 * previous line will be selected.
			 */
			*x = ( direction < 0 ) ? 0 : mTerm.col - 1;
			if ( direction < 0 ) {
				for ( ; *y > 0; *y += direction ) {
					if ( !tiswrapped( *y - 1 ) )
						break;
				}
			} else if ( direction > 0 ) {
				for ( ; *y < mTerm.row - 1; *y += direction ) {
					if ( !tiswrapped( *y ) )
						break;
				}
			}
			break;
	}
}

std::string TerminalEmulator::getSelection() const {
	std::string selection;
	if ( mSel.ob.x == -1 )
		return selection;

	/* append every set & selected glyph to the selection */
	char encoded[UTF_SIZ];
	for ( int y = mSel.nb.y; y <= mSel.ne.y; y++ ) {
		const int linelen = tlinelen( y );
		if ( linelen == 0 ) {
			selection += '\n';
			continue;
		}

		const TerminalGlyph *gp, *last;
		int lastx;
		if ( mSel.type == SEL_RECTANGULAR ) {
			gp = &TLINE( y )[mSel.nb.x];
			lastx = mSel.ne.x;
		} else {
			gp = &TLINE( y )[mSel.nb.y == y ? mSel.nb.x : 0];
			lastx = ( mSel.ne.y == y ) ? mSel.ne.x : mTerm.col - 1;
		}
		bool wrapped = ( TLINE( y )[mTerm.col - 1].mode & ATTR_WRAP );
		last = &TLINE( y )[MIN( lastx, linelen - 1 )];
		if ( !wrapped ) {
			while ( last >= gp && last->u == ' ' )
				--last;
		}

		for ( const TerminalGlyph* it = gp; it <= last; ++it ) {
			if ( it->mode & ATTR_WDUMMY )
				continue;
			visitGlyphCodepoints( *it, [&]( Rune codepoint ) {
				selection.append( encoded, utf8encode( codepoint, encoded ) );
			} );
		}

		/*
		 * Copy and pasting of line endings is inconsistent
		 * in the inconsistent terminal and GUI world.
		 * The best solution seems like to produce '\n' when
		 * something is copied from st and convert '\n' to
		 * '\r', when something to be pasted is received by
		 * st.
		 * FIXME: Fix the computer world.
		 */
		if ( ( y < mSel.ne.y || lastx >= linelen ) &&
			 ( last < gp || !wrapped || mSel.type == SEL_RECTANGULAR ) )
			selection += '\n';
	}
	return selection;
}

void TerminalEmulator::selclear( void ) {
	if ( mSel.ob.x == -1 )
		return;
	mSel.mode = SEL_IDLE;
	mSel.ob.x = -1;
	tsetdirt( mSel.nb.y, mSel.ne.y );
}

void TerminalEmulator::_die( const char* errstr, ... ) {
	char buf[256];

	memset( buf, 0, 256 );
	va_list ap;
	va_start( ap, errstr );
	vsnprintf( buf, 256, errstr, ap );
	va_end( ap );
	logError( buf );
	terminate();
}

size_t TerminalEmulator::ttyread( void ) {
	/* append read bytes to unprocessed bytes */
	const int ret = mPty->read( mBuf + mBuflen, LEN( mBuf ) - mBuflen );
	if ( ret < 0 ) {
		_die( "couldn't read from shell: %s\n", strerror( errno ) );
		return 0;
	}
	if ( ret == 0 )
		return 0;
	if ( mDataCb )
		mDataCb( mBuf + mBuflen, ret );
	if ( !mProgramStatusScanner.isMetadataOnly( mBuf + mBuflen, ret,
												mTerm.esc == 0 && mBuflen == 0 ) )
		mPtyPresentationPending = true;

	mBuflen += ret;
	int consumed = 0;
	do {
		const int old_scr = mTerm.scr;
		// Selection coordinates share the viewport's coordinate space. Translate them before
		// the temporary live-screen switch so parser writes cannot mistake historical text for
		// a live cell and clear the selection.
		if ( old_scr > 0 )
			selmove( -old_scr );
		mTerm.scr = 0;

		// Parsing must update the live screen at scr == 0, but that temporary viewport is not
		// presentation state. Publishing there lets the UI mistake it for a user scroll and
		// feed it back through the scrollbar. Stop at DECRST 2026 and restore the viewport first:
		// a following DECSET in the same read must not hide a completed frame indefinitely.
		mPtyHistoryLinesPushed = 0;
		mPtyFrameComplete = false;
		mProcessingPtyInput = true;
		consumed += twrite( mBuf + consumed, mBuflen - consumed, 0 );
		mProcessingPtyInput = false;

		if ( old_scr > 0 ) {
			const int lines_pushed = mPtyHistoryLinesPushed;
			mTerm.scr = eemin( mTerm.histlen, old_scr + lines_pushed );
			selmove( mTerm.scr );
			if ( mTerm.scr != old_scr )
				onScrollPositionChange();
		}
		if ( mPtyFrameComplete )
			draw();
		// Consume the next frame from the same buffer without another read or a copy. The
		// producer may be waiting for input and never write another byte.
	} while ( mPtyFrameComplete && consumed < mBuflen );

	mBuflen -= consumed;
	/* keep any incomplete UTF-8 byte sequence for the next call */
	if ( mBuflen > 0 )
		memmove( mBuf, mBuf + consumed, mBuflen );
	return ret;
}

void TerminalEmulator::kscrolldown( const TerminalArg* a ) {
	int n = a->i;

	if ( n == INT_MAX )
		n = mTerm.scr;

	if ( n < 0 )
		n = mTerm.row + n;

	if ( n > mTerm.scr )
		n = mTerm.scr;

	if ( mTerm.scr > 0 ) {
		mTerm.scr -= n;
		selmove( -n );
		tfulldirt();
		onScrollPositionChange();
	}
}

void TerminalEmulator::kscrollup( const TerminalArg* a ) {
	int n = a->i;

	if ( n == INT_MAX )
		n = mTerm.histlen - mTerm.scr;

	if ( n < 0 )
		n = mTerm.row + n;

	if ( mTerm.scr + n > mTerm.histlen )
		n = mTerm.histlen - mTerm.scr;

	if ( n == 0 )
		return;

	if ( mTerm.scr <= mTerm.histsize - n && mTerm.scr + n <= mTerm.histlen ) {
		mTerm.scr += n;
		selmove( n );
		tfulldirt();
		onScrollPositionChange();
	}
}

void TerminalEmulator::kscrollto( const TerminalArg* a ) {
	int n = a->i;

	if ( 0 <= n && n <= mTerm.histlen ) {
		int delta = n - mTerm.scr;
		mTerm.scr = n;
		selmove( delta );
		tfulldirt();
		onScrollPositionChange();
	}
}

int TerminalEmulator::tisaltscr() {
	return IS_SET( MODE_ALTSCREEN );
}

int TerminalEmulator::scrollSize() const {
	return mTerm.histlen;
}

int TerminalEmulator::rowCount() const {
	return mTerm.row;
}

void TerminalEmulator::trimMemory() {
#if EE_PLATFORM == EE_PLATFORM_LINUX && defined( __GLIBC__ )
	if ( mAllowMemoryTrimnming ) {
		malloc_trim( 0 );
	}
#endif
}

void TerminalEmulator::clearHistory() {
	for ( int i = 0; i < mTerm.histcursize; ++i ) {
		if ( mTerm.hist[i] && !mKittyPlaceholderMetadata.empty() ) {
			for ( int column = 0; column < mTerm.col; ++column ) {
				if ( mTerm.hist[i][column].u == KittyGraphicsPlaceholder )
					mKittyPlaceholderMetadata.erase( &mTerm.hist[i][column] );
			}
		}
		eeSAFE_FREE( mTerm.hist[i] );
	}
	eeSAFE_FREE( mTerm.hist );
	mTerm.histcursize = 0;
	mTerm.histi = 0;
	mTerm.histlen = 0;
	mTerm.max_width = 0;
	mTerm.histcapacity = 0;
	mTerm.scr = 0;
	collectGlyphReferences();
	trimMemory();
}

int TerminalEmulator::scrollPos() {
	return mTerm.scr;
}

bool TerminalEmulator::getAllowMemoryTrimnming() const {
	return mAllowMemoryTrimnming;
}

void TerminalEmulator::setAllowMemoryTrimnming( bool allowMemoryTrimnming ) {
	mAllowMemoryTrimnming = allowMemoryTrimnming;
}

void TerminalEmulator::setPresentationInterval( Time interval ) {
	mPresentationInterval = interval > Time::Zero ? interval : Microseconds( 1000000.0 / 60.0 );
}

void TerminalEmulator::setDefaultCursorMode( TerminalCursorMode mode ) {
	mDefaultCursorMode = mode;
}

void TerminalEmulator::notifyColorSchemeChanged() {
	const int scheme = colorScheme();
	if ( mColorSchemeNotifications && mColorScheme != 0 && scheme != mColorScheme )
		reportColorScheme();
	mColorScheme = scheme;
}

void TerminalEmulator::requestGraphicsResync() {
	mKittyGraphics.resync();
	mDirty = true;
	draw();
}

Vector2i TerminalEmulator::getSize() const {
	return { mTerm.col, mTerm.row };
}

IProcess* TerminalEmulator::getProcess() const {
	return mProcess ? mProcess.get() : nullptr;
}

bool TerminalEmulator::isScrolling() const {
	return mTerm.scr != 0;
}

void TerminalEmulator::ttywrite( const char* s, size_t n, int may_echo ) {
	ttywriteInternal( s, n, may_echo, true );
}

void TerminalEmulator::ttywriteInternal( const char* s, size_t n, int may_echo,
										 bool scrollToBottom ) {
	const char* next;

	if ( scrollToBottom ) {
		TerminalArg arg = { (int)mTerm.scr };
		kscrolldown( &arg );
	}

	if ( may_echo && IS_SET( MODE_ECHO ) )
		twrite( s, (int)n, 1 );

	if ( !IS_SET( MODE_CRLF ) ) {
		ttywriteraw( s, n );
		return;
	}

	/* This is similar to how the kernel handles ONLCR for ttys */
	while ( n > 0 ) {
		if ( *s == '\r' ) {
			next = s + 1;
			ttywriteraw( "\r\n", 2 );
		} else {
			next = (const char*)memchr( s, '\r', n );
			DEFAULT( next, s + n );
			ttywriteraw( s, next - s );
		}
		n -= next - s;
		s = next;
	}
}

static bool isModifierKey( Keycode keycode ) {
	switch ( keycode ) {
		case KEY_LCTRL:
		case KEY_LSHIFT:
		case KEY_LALT:
		case KEY_LGUI:
		case KEY_RCTRL:
		case KEY_RSHIFT:
		case KEY_RALT:
		case KEY_RGUI:
			return true;
		default:
			return false;
	}
}

static char legacyControlCharacter( Scancode scancode ) {
	if ( scancode >= SCANCODE_A && scancode <= SCANCODE_Z )
		return static_cast<char>( scancode - SCANCODE_A + 1 );
	if ( scancode == SCANCODE_LEFTBRACKET )
		return 27;
	if ( scancode == SCANCODE_SLASH )
		return 28;
	if ( scancode == SCANCODE_RIGHTBRACKET )
		return 29;
	return 0;
}

void TerminalEmulator::keyEvent( const KittyKeyEvent& event ) {
	const Uint32 flags = activeKeyboardState().flags;
	const Uint32 keycode = static_cast<Uint32>( event.keycode );
	const bool reportAll =
		flags & kittyKeyboardFlag( KittyKeyboardFlag::ReportAllKeysAsEscapeCodes );
	const bool altGr = event.modifiers & KEYMOD_RALT;
	const bool textProducingModifiers = ( event.modifiers & ( KEYMOD_LALT | KEYMOD_META ) ) == 0 &&
										( altGr || ( event.modifiers & KEYMOD_CTRL ) == 0 );
	// AltGr keydown can already carry the layout-produced character, but SDL still follows it with
	// the authoritative text-input event. Always defer AltGr here so it is normalized as composed
	// text instead of being emitted immediately as an Alt shortcut.
	if ( reportAll && event.type != KittyKeyEventType::Release &&
		 ( event.character == 0 || altGr ) && keycode >= 32 && keycode <= 126 &&
		 textProducingModifiers ) {
		mPendingTextKey = event;
		mHasPendingTextKey = true;
		return;
	}
	const auto enhanced = KittyKeyboardEncoder::encode( event, flags );
	if ( enhanced.handled ) {
		ttywriteInternal( enhanced.bytes.data(), enhanced.bytes.size(), 1,
						  !isModifierKey( event.keycode ) );
		mExpectedTextInput = enhanced.expectedText;
		return;
	}
	if ( event.type == KittyKeyEventType::Release )
		return;

	if ( event.modifiers & KEYMOD_CTRL ) {
		const char control = legacyControlCharacter( event.scancode );
		if ( control ) {
			ttywrite( &control, 1, 1 );
			return;
		}
	}

	const Uint32 modifiers = Input::sanitizeMod( event.modifiers );
	const auto dpy = mDpy.lock();
	const bool appKeypad = dpy && dpy->getMode( MODE_APPKEYPAD );
	const bool numLock = dpy && dpy->getMode( MODE_NUMLOCK );
	const bool appCursor = dpy && dpy->getMode( MODE_APPCURSOR );
	auto writeMapped = [this, modifiers, appKeypad, numLock, appCursor]( const auto& entries ) {
		for ( const auto& entry : entries ) {
			if ( entry.mask != KEYMOD_CTRL_SHIFT_ALT_META && entry.mask != modifiers )
				continue;
			if ( appKeypad ? entry.appkey < 0 : entry.appkey > 0 )
				continue;
			if ( numLock && entry.appkey == 2 )
				continue;
			if ( appCursor ? entry.appcursor < 0 : entry.appcursor > 0 )
				continue;
			if ( !entry.string.empty() ) {
				ttywrite( entry.string.data(), entry.string.size(), 1 );
				return true;
			}
			break;
		}
		return false;
	};

	const auto key = terminalKeyMap.KeyMap().find( event.keycode );
	if ( key != terminalKeyMap.KeyMap().end() && writeMapped( key->second ) )
		return;
	const auto platform = terminalKeyMap.PlatformKeyMap().find( event.scancode );
	if ( platform != terminalKeyMap.PlatformKeyMap().end() )
		writeMapped( platform->second );
}

void TerminalEmulator::textInput( Uint32 codepoint ) {
	if ( mHasPendingTextKey ) {
		if ( mPendingTextKey.modifiers & KEYMOD_RALT ) {
			// SDL's text event is the authoritative result of the AltGr layout level. Report that
			// result as text, without turning the consumed AltGr (or its platform-synthetic Ctrl)
			// into an application shortcut. Keep the physical scancode for base-layout reporting.
			mPendingTextKey.keycode = static_cast<Keycode>( codepoint );
			mPendingTextKey.modifiers &= ~( KEYMOD_RALT | KEYMOD_CTRL | KEYMOD_SHIFT );
		}
		mPendingTextKey.character = codepoint;
		const auto encoded =
			KittyKeyboardEncoder::encode( mPendingTextKey, activeKeyboardState().flags );
		mHasPendingTextKey = false;
		if ( encoded.handled ) {
			ttywrite( encoded.bytes.data(), encoded.bytes.size(), 1 );
			return;
		}
	}
	if ( mExpectedTextInput ) {
		const bool matches = mExpectedTextInput == codepoint;
		mExpectedTextInput = 0;
		if ( matches )
			return;
	}
	const std::string enhanced =
		KittyKeyboardEncoder::encodeText( codepoint, activeKeyboardState().flags );
	if ( !enhanced.empty() ) {
		ttywrite( enhanced.data(), enhanced.size(), 1 );
		return;
	}
	String input;
	input.push_back( codepoint );
	const std::string utf8 = input.toUtf8();
	ttywrite( utf8.data(), utf8.size(), 1 );
}

void TerminalEmulator::clearPendingKeyboardInput() {
	mExpectedTextInput = 0;
	mHasPendingTextKey = false;
}

void TerminalEmulator::reportFocus( bool focused ) {
	if ( !focused ) {
		mPendingWheel = Vector2f::Zero;
		clearPendingKeyboardInput();
	}
	if ( xgetmode( MODE_FOCUS ) )
		ttywriteInternal( focused ? "\033[I" : "\033[O", 3, false, false );
}

void TerminalEmulator::ttywriteraw( const char* s, size_t n ) {
	if ( mPty->write( s, n ) < (int)n ) {
		_die( "Failed to write to TTY" );
	}
}

void TerminalEmulator::ttyreply( const char* s, size_t n, int may_echo, bool raw ) {
	if ( !mPty->beginReply( n ) )
		return;
	if ( raw )
		write( s, n );
	else
		ttywrite( s, n, may_echo );
	mPty->endReply();
}

void TerminalEmulator::ttyhangup() {
	if ( mProcess )
		mProcess->terminate();
}

int TerminalEmulator::tattrset( int attr ) {
	int i, j;

	for ( i = 0; i < mTerm.row - 1; i++ ) {
		for ( j = 0; j < mTerm.col - 1; j++ ) {
			if ( mTerm.line[i][j].mode & attr )
				return 1;
		}
	}

	return 0;
}

void TerminalEmulator::tsetdirt( int top, int bot ) {
	int i;

	if ( mTerm.row < 1 )
		return;

	LIMIT( top, 0, mTerm.row - 1 );
	LIMIT( bot, 0, mTerm.row - 1 );
	mDirty = true;
	if ( mAllDirty )
		return;
	for ( i = top; i <= bot; i++ )
		mTerm.dirty[i] = 1;
	if ( top == 0 && bot == mTerm.row - 1 )
		mAllDirty = true;
}

void TerminalEmulator::tsetdirtattr( int attr ) {
	int i, j;

	for ( i = 0; i < mTerm.row - 1; i++ ) {
		for ( j = 0; j < mTerm.col - 1; j++ ) {
			if ( mTerm.line[i][j].mode & attr ) {
				tsetdirt( i, i );
				break;
			}
		}
	}
}

void TerminalEmulator::tfulldirt( void ) {
	tsetdirt( 0, mTerm.row - 1 );
}

void TerminalEmulator::tcursor( int mode ) {
	static TerminalCursor c[2];
	int alt = IS_SET( MODE_ALTSCREEN );

	if ( mode == CURSOR_SAVE ) {
		c[alt] = mTerm.c;
	} else if ( mode == CURSOR_LOAD ) {
		mTerm.c = c[alt];
		tmoveto( c[alt].x, c[alt].y );
	}
	refreshPrintAttributes();
}

void TerminalEmulator::treset( void ) {
	uint i;

	setActiveHyperlink( 0 );
	// Region operations address the displayed viewport; RIS must clear the screens, not history.
	mTerm.scr = 0;
	mCurrentWorkingDirectory.clear();
	resetKittyKeyboardProtocol();
	mColorSchemeNotifications = false;
	mTerm.is_syncing = false;
	mTerm.c = TerminalCursor{};
	mTerm.c.attr = TerminalGlyph{};
	mTerm.c.attr.u = ' ';
	mTerm.c.attr.mode = ATTR_NULL;
	mTerm.c.attr.fg = mDefaultFg;
	mTerm.c.attr.bg = mDefaultBg;
	mTerm.c.x = 0;
	mTerm.c.y = 0;
	mTerm.c.state = CURSOR_DEFAULT;

	memset( mTerm.tabs, 0, mTerm.col * sizeof( *mTerm.tabs ) );
	for ( i = tabspaces; i < (uint)mTerm.col; i += tabspaces )
		mTerm.tabs[i] = 1;
	mTerm.top = 0;
	mTerm.bot = mTerm.row - 1;
	mTerm.mode = MODE_WRAP | MODE_UTF8 | ( mGraphemeClustering ? MODE_GRAPHEME : 0 );
	memset( mTerm.trantbl, CS_USA, sizeof( mTerm.trantbl ) );
	mTerm.charset = 0;

	for ( i = 0; i < 2; i++ ) {
		tmoveto( 0, 0 );
		tcursor( CURSOR_SAVE );
		tclearregion( 0, 0, mTerm.col - 1, mTerm.row - 1 );
		tswapscreen();
	}
	// RIS preserves scrollback. Reclaim only descriptors that neither buffer nor history uses.
	collectGlyphReferences();

	xsetmode( 0, MODE_MOUSE | MODE_MOUSESGR | MODE_MOUSESGR_PIXELS | MODE_APPKEYPAD |
					 MODE_APPCURSOR | MODE_FOCUS | MODE_BRCKTPASTE | MODE_MOUSEX10 |
					 MODE_MOUSEMANY );
	// Preserve eterm's established behavior and xterm's default alternateScroll resource.
	xsetmode( 1, MODE_ALTSCRROLL );
	auto dpy = mDpy.lock();
	if ( dpy ) {
		dpy->setMode( MODE_VISIBLE, 1 );
		dpy->setCursorMode( mDefaultCursorMode );
	}
}

void TerminalEmulator::tnew( int col, int row, size_t historySize ) {
	mTerm = Term{};
	mTerm.c = TerminalCursor{};
	mTerm.c.attr = TerminalGlyph{};
	mTerm.c.attr.u = ' ';
	mTerm.c.attr.fg = mDefaultFg;
	mTerm.c.attr.bg = mDefaultBg;
	mTerm.histsize = historySize;

	tresize( col, row );
	treset();
}

void TerminalEmulator::tswapscreen( void ) {
	mPendingWheel = Vector2f::Zero;
	Line* tmp = mTerm.line;

	mTerm.line = mTerm.alt;
	mTerm.alt = tmp;
	mTerm.mode ^= MODE_ALTSCREEN;
	tfulldirt();
}

KittyKeyboardState& TerminalEmulator::activeKeyboardState() {
	return tisaltscr() ? mAlternateKeyboardState : mPrimaryKeyboardState;
}

void TerminalEmulator::resetKittyKeyboardProtocol() {
	mPrimaryKeyboardState.reset();
	mAlternateKeyboardState.reset();
	clearPendingKeyboardInput();
}

bool TerminalEmulator::handleKittyKeyboardProtocol() {
	if ( mCsiescseq.mode[0] != 'u' || ( mCsiescseq.priv != '?' && mCsiescseq.priv != '>' &&
										mCsiescseq.priv != '<' && mCsiescseq.priv != '=' ) )
		return false;

	auto& state = activeKeyboardState();
	const bool omitted = mCsiescseq.buf[1] == 'u';
	if ( mCsiescseq.priv == '?' ) {
		if ( omitted ) {
			char response[24];
			const int len = snprintf( response, sizeof( response ), "\033[?%uu", state.flags );
			ttyreply( response, static_cast<size_t>( len ), 0 );
		}
	} else if ( mCsiescseq.priv == '>' ) {
		if ( mCsiescseq.narg == 1 && mCsiescseq.arg[0] >= 0 )
			state.push( static_cast<Uint32>( mCsiescseq.arg[0] ) );
	} else if ( mCsiescseq.priv == '<' ) {
		if ( mCsiescseq.narg == 1 && mCsiescseq.arg[0] >= 0 )
			state.pop( omitted ? 1 : static_cast<size_t>( mCsiescseq.arg[0] ) );
	} else if ( mCsiescseq.priv == '=' && mCsiescseq.narg <= 2 && mCsiescseq.arg[0] >= 0 ) {
		const Uint32 mode = mCsiescseq.narg == 1 ? 1 : static_cast<Uint32>( mCsiescseq.arg[1] );
		state.set( static_cast<Uint32>( mCsiescseq.arg[0] ), mode );
	}
	return true;
}

void TerminalEmulator::tscrolldown( int top, int n ) {
	int i;
	Line temp;

	LIMIT( n, 0, mTerm.bot - top + 1 );

	tsetdirt( top, mTerm.bot - n );
	tclearregion( 0, mTerm.bot - n + 1, mTerm.col - 1, mTerm.bot );

	for ( i = mTerm.bot; i >= top + n; i-- ) {
		temp = mTerm.line[i];
		mTerm.line[i] = mTerm.line[i - n];
		mTerm.line[i - n] = temp;
	}

	if ( mTerm.scr == 0 )
		selscroll( top, n );
	mKittyGraphics.scrollScreen( top, mTerm.bot, n, false );
}

void TerminalEmulator::tscrollup( int top, int n, int copyhist ) {
	int i;

	LIMIT( n, 0, mTerm.bot - top + 1 );

	if ( copyhist && mTerm.histsize > 0 && !IS_SET( MODE_ALTSCREEN ) && top == mTerm.top ) {
		bool attop = ( mTerm.histlen != 0 && mTerm.scr == mTerm.histlen );

		if ( mTerm.scr > 0 && !attop )
			mTerm.scr += n;

		for ( i = 0; i < n; i++ )
			historyStealPush( &mTerm.line[top + i], mTerm.col );
		if ( mProcessingPtyInput )
			mPtyHistoryLinesPushed += n;

		if ( attop )
			mTerm.scr = mTerm.histlen;
		else if ( mTerm.scr > mTerm.histlen )
			mTerm.scr = mTerm.histlen;
	}

	tclearregion( 0, top, mTerm.col - 1, top + n - 1, copyhist != 0 );
	tsetdirt( top + n, mTerm.bot );

	/* Move the whole live region with a single rotation instead of swapping line
	 * pointers one by one: this loop is the hot path when large amounts of output
	 * stream through the terminal. The semantics match the original per-line
	 * swap: the vacated bottom slots receive the pointers of the cleared top
	 * rows (a rotation), so every slot keeps owning exactly one unique buffer.
	 * The per-line dirty flags are gathered first because tsetdirt() above
	 * already marked the rows that must be redrawn and the move below would
	 * otherwise clobber that information for the rows being shifted. */
	int shift = mTerm.bot - n - top + 1;
	if ( shift > 0 ) {
		std::rotate( &mTerm.line[top], &mTerm.line[top + n], &mTerm.line[mTerm.bot + 1] );

		/* After a plain scroll every shifted-in row is either a cleared row (top
		 * region) or an untouched row moving up; both keep their previous dirty
		 * state except that the vacated bottom rows must be redrawn with the
		 * cleared content. */
		for ( i = mTerm.bot; i > mTerm.bot - n && i >= top; i-- )
			mTerm.dirty[i] = 1;
	}

	/* A full-screen scroll dirties the cleared rows and every shifted row. Once
	 * presentation is deferred, later scrolls in the same PTY burst can skip
	 * repeatedly walking the complete dirty array. */
	if ( top == 0 && mTerm.bot == mTerm.row - 1 )
		mAllDirty = true;

	if ( mTerm.scr == 0 )
		selscroll( top, -n );
	mKittyGraphics.scrollScreen( top, mTerm.bot, -n,
								 copyhist && mTerm.histsize > 0 && !IS_SET( MODE_ALTSCREEN ) &&
									 top == mTerm.top );

	onScrollPositionChange();
}

void TerminalEmulator::historyUpdateMaxWidth( Line line, int col ) {
	if ( mTerm.max_width >= col )
		return;

	if ( line[col - 1].mode & ATTR_WRAP ) {
		mTerm.max_width = col;
		return;
	}

	/* Only inspect cells that could extend the current maximum. This preserves
	 * tlinelen() semantics for lines with trailing spaces without repeatedly
	 * scanning the already-known prefix of short history lines. */
	int width = col;
#if defined( EE_ARCH_X86_64 )
	if ( EE::System::CPU::hasAVX2() )
		width = trailingNonSpaceWidthAVX2( line, width, mTerm.max_width );
	else
#elif defined( EE_ARCH_ARM64 )
	if ( EE::System::CPU::hasNEON() )
		width = trailingNonSpaceWidthNEON( line, width, mTerm.max_width );
	else
#endif
		while ( width > mTerm.max_width && isTrailingBlank( line[width - 1] ) )
			--width;
	if ( width > mTerm.max_width )
		mTerm.max_width = width;
}

void TerminalEmulator::historyPush( Line line, int col ) {
	if ( mTerm.histsize <= 0 )
		return;

	historyUpdateMaxWidth( line, col );

	mTerm.histi = ( mTerm.histi + 1 ) % mTerm.histsize;
	if ( mTerm.histlen < mTerm.histsize ) {
		mTerm.histlen++;
		if ( mTerm.histi >= (int)mTerm.histcursize ) {
			int newSize = eemin( mTerm.histi + mTerm.row, mTerm.histsize );
			mTerm.hist = (Line*)xrealloc( mTerm.hist, newSize * sizeof( Line ) );
			for ( int i = mTerm.histcursize; i < newSize; i++ )
				mTerm.hist[i] = nullptr;
			mTerm.histcursize = newSize;
		}
	}

	Line* slot = &mTerm.hist[mTerm.histi];
	/* All slots are (re)allocated together whenever the terminal width changes
	 * (see tresize/historyReflow), so a single shared capacity is enough to know
	 * when a slot can be recycled in place. This avoids a malloc+free pair for
	 * every pushed line, which is the hot path when output scrolls quickly. */
	if ( !*slot || mTerm.histcapacity < col ) {
		eeSAFE_FREE( *slot );
		mTerm.histcapacity = col;
		*slot = (Line)eeMalloc( col * sizeof( TerminalGlyph ) );
	}
	memcpy( *slot, line, col * sizeof( TerminalGlyph ) );
}

void TerminalEmulator::historyStealPush( Line* lineSlot, int col ) {
	if ( mTerm.histsize <= 0 )
		return;

	/* Inspect the line before its ownership moves into the history ring. */
	historyUpdateMaxWidth( *lineSlot, col );

	mTerm.histi = ( mTerm.histi + 1 ) % mTerm.histsize;
	if ( mTerm.histlen < mTerm.histsize )
		mTerm.histlen++;

	if ( mTerm.histi >= (int)mTerm.histcursize ) {
		int newSize = eemin( mTerm.histi + mTerm.row, mTerm.histsize );
		mTerm.hist = (Line*)xrealloc( mTerm.hist, newSize * sizeof( Line ) );
		for ( int i = mTerm.histcursize; i < newSize; i++ )
			mTerm.hist[i] = nullptr;
		mTerm.histcursize = newSize;
	}

	/* Zero-copy scroll: the screen row's buffer becomes the history entry and
	 * the evicted history buffer becomes the screen row. Ownership trades
	 * places; no bytes move. tscrollup() blanks the returned buffer right
	 * after through tclearregion(), so no clearing happens here. This keeps a
	 * single write pass per scrolled row instead of a copy plus a clear. */
	Line* slot = &mTerm.hist[mTerm.histi];
	Line recycled = *slot;
	*slot = *lineSlot;
	*lineSlot = recycled;

	if ( !recycled || mTerm.histcapacity < col ) {
		/* Fresh ring growth (null slot) or an undersized leftover buffer: the
		 * screen row gets a brand-new buffer instead. */
		eeSAFE_FREE( recycled );
		*lineSlot = (Line)eeMalloc( col * sizeof( TerminalGlyph ) );
		mTerm.histcapacity = col;
	}
}

/* The last column a wide character skips is padding only while it shows nothing: the cursor may
 * have been moved onto text there before the character was printed. */
static bool isWrapPaddingCandidate( const TerminalGlyph& glyph ) {
	return ( glyph.u == ' ' || glyph.u == 0 ) && !( glyph.mode & ( ATTR_WIDE | ATTR_WDUMMY ) );
}

void TerminalEmulator::historyReflow( int old_col, int new_col ) {
	int i, j;
	int new_len = 0;
	int new_histi = -1;
	int new_max_width = 0;
	bool has_sel = mSel.ob.x != -1;
	int ob_abs_y = mSel.ob.y;
	int oe_abs_y = mSel.oe.y;
	int ob_x = mSel.ob.x;
	int oe_x = mSel.oe.x;
	int ob_logical_offset = -1;
	int oe_logical_offset = -1;

	if ( mTerm.histlen == 0 )
		return;

	Line* new_hist = (Line*)eeMalloc( mTerm.histsize * sizeof( Line ) );
	for ( i = 0; i < mTerm.histsize; i++ )
		new_hist[i] = nullptr;

	int logical_cap = old_col * 2;
	Line logical = (Line)eeMalloc( logical_cap * sizeof( TerminalGlyph ) );
	int logical_len = 0;

	for ( i = 0; i < mTerm.histlen; i++ ) {
		int idx = ( mTerm.histi - mTerm.histlen + 1 + i + mTerm.histsize ) % mTerm.histsize;
		Line line = mTerm.hist[idx];
		int is_wrapped = ( line[old_col - 1].mode & ATTR_WRAP );

		if ( logical_len + old_col > logical_cap ) {
			logical_cap *= 2;
			logical = (Line)eeRealloc( logical, logical_cap * sizeof( TerminalGlyph ) );
		}

		if ( has_sel ) {
			if ( mSel.type == SEL_RECTANGULAR ) {
				if ( i == ob_abs_y )
					mSel.ob.y = new_len;
				if ( i == oe_abs_y )
					mSel.oe.y = new_len;
			} else {
				if ( i == ob_abs_y )
					ob_logical_offset = logical_len + ob_x;
				if ( i == oe_abs_y )
					oe_logical_offset = logical_len + oe_x;
			}
		}

		memcpy( logical + logical_len, line, old_col * sizeof( TerminalGlyph ) );
		for ( j = 0; j < old_col; j++ )
			logical[logical_len + j].mode &= ~( ATTR_WRAP | ATTR_WRAP_PADDING );

		logical_len += old_col;
		/* The column a wide character skipped is not content: it disappears when rewrapped. */
		if ( is_wrapped && ( line[old_col - 1].mode & ATTR_WRAP_PADDING ) )
			logical_len--;

		if ( is_wrapped )
			continue;
		while ( logical_len > 0 ) {
			TerminalGlyph* g = &logical[logical_len - 1];
			if ( g->u == ' ' && g->bg == mDefaultBg && ( g->mode & ATTR_BOLD ) == 0 &&
				 glyphLinkId( *g ) == 0 )
				logical_len--;
			else
				break;
		}
		if ( logical_len == 0 )
			logical_len = 1;

		if ( has_sel ) {
			if ( ob_logical_offset != -1 && ob_logical_offset > logical_len )
				ob_logical_offset = logical_len;
			if ( oe_logical_offset != -1 && oe_logical_offset > logical_len )
				oe_logical_offset = logical_len;
		}

		int cursor = 0;
		while ( cursor < logical_len ) {
			Line nl;
			if ( new_len < mTerm.histsize ) {
				/* Fresh slot: allocate a new line buffer. */
				nl = (Line)eeMalloc( new_col * sizeof( TerminalGlyph ) );
			} else {
				/* Destination ring already holds histsize lines: detach the oldest
				 * one and reuse its buffer instead of free+malloc. */
				int next = ( new_histi + 1 ) % mTerm.histsize;
				nl = new_hist[next];
				new_hist[next] = nullptr;
			}
			for ( j = 0; j < new_col; j++ ) {
				nl[j] = mTerm.c.attr;
				nl[j].u = ' ';
				nl[j].mode = 0;
			}

			int copy_width = logical_len - cursor;
			if ( copy_width > new_col )
				copy_width = new_col;

			bool widePadding = false;
			if ( copy_width > 1 && copy_width == new_col && copy_width < logical_len - cursor &&
				 ( logical[cursor + copy_width - 1].mode & ATTR_WIDE ) ) {
				copy_width--;
				widePadding = true;
			}

			if ( has_sel ) {
				if ( ob_logical_offset >= cursor && ob_logical_offset < cursor + copy_width ) {
					mSel.ob.y = new_len;
					mSel.ob.x = ob_logical_offset - cursor;
				} else if ( ob_logical_offset == logical_len &&
							cursor + copy_width == logical_len ) {
					mSel.ob.y = new_len;
					mSel.ob.x = eemin( copy_width, new_col - 1 );
				}
				if ( oe_logical_offset >= cursor && oe_logical_offset < cursor + copy_width ) {
					mSel.oe.y = new_len;
					mSel.oe.x = oe_logical_offset - cursor;
				} else if ( oe_logical_offset == logical_len &&
							cursor + copy_width == logical_len ) {
					mSel.oe.y = new_len;
					mSel.oe.x = eemin( copy_width, new_col - 1 );
				}
			}

			memcpy( nl, logical + cursor, copy_width * sizeof( TerminalGlyph ) );
			for ( j = 0; j < copy_width; j++ )
				nl[j].mode &= ~ATTR_WRAP;

			if ( cursor + copy_width < logical_len )
				nl[new_col - 1].mode |= ATTR_WRAP;
			else
				nl[new_col - 1].mode &= ~ATTR_WRAP;

			/* Clear the rest of a reused buffer so no stale glyphs from the previous
			 * reflow pass remain visible beyond the copied content. */
			for ( j = copy_width; j < new_col; j++ ) {
				nl[j] = mTerm.c.attr;
				nl[j].u = ' ';
				nl[j].mode = 0;
			}
			/* A wide character moved to the next row leaves this column as padding. */
			if ( widePadding )
				nl[new_col - 1].mode |= ATTR_WRAP | ATTR_WRAP_PADDING;

			new_histi = ( new_histi + 1 ) % mTerm.histsize;
			if ( new_len < mTerm.histsize ) {
				new_len++;
			}
			/* When the ring is full the buffer ownership was already resolved above
			 * (oldest line detached and reused, or freshly allocated), so there is
			 * nothing left to free here. */
			new_hist[new_histi] = nl;

			int current_width = ( cursor + copy_width < logical_len ) ? new_col : copy_width;
			if ( current_width > new_max_width )
				new_max_width = current_width;

			cursor += copy_width;
		}
		logical_len = 0;
		ob_logical_offset = -1;
		oe_logical_offset = -1;
	}
	eeSAFE_FREE( logical );

	for ( i = 0; i < mTerm.histcursize; i++ )
		eeSAFE_FREE( mTerm.hist[i] );
	eeSAFE_FREE( mTerm.hist );

	mTerm.hist = new_hist;
	mTerm.histcursize = mTerm.histsize;
	mTerm.histlen = new_len;
	mTerm.histi = ( new_histi == -1 ) ? 0 : new_histi;
	mTerm.max_width = new_max_width;
	mTerm.histcapacity = new_col;
}

void TerminalEmulator::historyPopToScreen( int loaded, int col ) {
	int i;
	int start_logical = mTerm.histlen - loaded;
	for ( i = 0; i < loaded; i++ ) {
		int idx = ( mTerm.histi - mTerm.histlen + 1 + start_logical + i + mTerm.histsize ) %
				  mTerm.histsize;
		Line line = mTerm.hist[idx];
		memcpy( mTerm.line[i], line, col * sizeof( TerminalGlyph ) );
		eeSAFE_FREE( mTerm.hist[idx] );
		mTerm.hist[idx] = nullptr;
	}
	mTerm.histi = ( mTerm.histi - loaded + mTerm.histsize ) % mTerm.histsize;
	mTerm.histlen -= loaded;
	if ( mTerm.histlen == 0 ) {
		mTerm.histcursize = 0;
		mTerm.histcapacity = 0;
		eeSAFE_FREE( mTerm.hist );
	}
}

void TerminalEmulator::selmove( int n ) {
	mSel.ob.y += n, mSel.nb.y += n;
	mSel.oe.y += n, mSel.ne.y += n;
}

void TerminalEmulator::selscroll( int top, int n ) {
	if ( mTerm.scr != 0 )
		return;
	if ( mSel.ob.x == -1 || mSel.alt != IS_SET( MODE_ALTSCREEN ) )
		return;

	if ( top == 0 ||
		 ( BETWEEN( mSel.nb.y, top, mTerm.bot ) && BETWEEN( mSel.ne.y, top, mTerm.bot ) ) ) {
		mSel.ob.y += n;
		mSel.oe.y += n;
		int miny = ( mTerm.histsize > 0 && !IS_SET( MODE_ALTSCREEN ) ) ? -mTerm.histsize : 0;
		if ( mSel.ob.y < miny || mSel.ob.y > mTerm.bot || mSel.oe.y < miny ||
			 mSel.oe.y > mTerm.bot ) {
			selclear();
		} else {
			selnormalize();
		}
	} else if ( BETWEEN( mSel.nb.y, top, mTerm.bot ) || BETWEEN( mSel.ne.y, top, mTerm.bot ) ) {
		selclear();
	}
}

void TerminalEmulator::tnewline( int first_col ) {
	int y = mTerm.c.y;

	if ( y == mTerm.bot ) {
		tscrollup( mTerm.top, 1, 1 );
	} else {
		y++;
	}
	tmoveto( first_col ? 0 : mTerm.c.x, y );
}

/* strtol( p, end, 10 ) for the plain decimals CSI parameters nearly always are. Up to digits10
 * digits always fit in a long (9 where long is 32 bits, as on Windows; 18 where it is 64). A sign,
 * leading whitespace, no digits or more digits (possible overflow) take strtol() itself from the
 * start, so overflow still yields LONG_MAX. */
static inline long parseCsiNumber( char* p, char** end ) {
	constexpr int MaxSafeDigits = std::numeric_limits<long>::digits10;
	if ( *p >= '0' && *p <= '9' ) {
		long value = 0;
		char* digit = p;
		while ( *digit >= '0' && *digit <= '9' && digit - p < MaxSafeDigits )
			value = value * 10 + ( *digit++ - '0' );
		if ( *digit < '0' || *digit > '9' ) {
			*end = digit;
			return value;
		}
	}
	return strtol( p, end, 10 );
}

void TerminalEmulator::csiparse( void ) {
	char *p = mCsiescseq.buf, *np;
	long int v;

	mCsiescseq.narg = 0;
	if ( *p == '<' || *p == '=' || *p == '>' || *p == '?' ) {
		mCsiescseq.priv = *p;
		p++;
	}

	mCsiescseq.buf[mCsiescseq.len] = '\0';
	while ( p < mCsiescseq.buf + mCsiescseq.len && mCsiescseq.narg < ESC_ARG_SIZ ) {
		np = NULL;
		v = parseCsiNumber( p, &np );
		if ( np == p )
			v = 0;
		if ( v == LONG_MAX || v == LONG_MIN )
			v = -1;
		mCsiescseq.arg[mCsiescseq.narg] = v;
		p = np;
		mCsiescseq.sep[mCsiescseq.narg++] = *p == ';' || *p == ':' ? *p : '\0';
		if ( *p != ';' && *p != ':' )
			break;
		p++;
	}
	mCsiescseq.mode[0] = *p++;
	mCsiescseq.mode[1] = ( p < mCsiescseq.buf + mCsiescseq.len ) ? *p : '\0';
}

/* for absolute user moves, when decom is set */
void TerminalEmulator::tmoveato( int x, int y ) {
	tmoveto( x, y + ( ( mTerm.c.state & CURSOR_ORIGIN ) ? mTerm.top : 0 ) );
}

void TerminalEmulator::tmoveto( int x, int y ) {
	int miny, maxy;

	if ( mTerm.c.state & CURSOR_ORIGIN ) {
		miny = mTerm.top;
		maxy = mTerm.bot;
	} else {
		miny = 0;
		maxy = mTerm.row - 1;
	}
	mTerm.c.state &= ~CURSOR_WRAPNEXT;
	mTerm.c.x = LIMIT( x, 0, mTerm.col - 1 );
	mTerm.c.y = LIMIT( y, miny, maxy );
}

void TerminalEmulator::tsetchar( Rune u, int x, int y ) {
	static const char* vt100_0[62] = {
		/* 0x41 - 0x7e */
		"↑", "↓", "→", "←", "█", "▚", "☃",		/* A - G */
		0,	 0,	  0,   0,	0,	 0,	  0,   0,	/* H - O */
		0,	 0,	  0,   0,	0,	 0,	  0,   0,	/* P - W */
		0,	 0,	  0,   0,	0,	 0,	  0,   " ", /* X - _ */
		"◆", "▒", "␉", "␌", "␍", "␊", "°", "±", /* ` - g */
		"␤", "␋", "┘", "┐", "┌", "└", "┼", "⎺", /* h - o */
		"⎻", "─", "⎼", "⎽", "├", "┤", "┴", "┬", /* p - w */
		"│", "≤", "≥", "π", "≠", "£", "·",		/* x - ~ */
	};

	/*
	 * The table is proudly stolen from rxvt.
	 */
	if ( mTerm.trantbl[mTerm.charset] == CS_GRAPHIC0 && BETWEEN( u, 0x41, 0x7e ) &&
		 vt100_0[u - 0x41] )
		utf8decode( vt100_0[u - 0x41], &u, UTF_SIZ );

	if ( TLINE( y )[x].mode & ATTR_WIDE ) {
		if ( x + 1 < mTerm.col ) {
			TLINE( y )[x + 1].u = ' ';
			TLINE( y )[x + 1].mode &= ~( ATTR_WDUMMY | GLYPH_LINK_MASK );
		}
	} else if ( TLINE( y )[x].mode & ATTR_WDUMMY ) {
		TLINE( y )[x - 1].u = ' ';
		TLINE( y )[x - 1].mode &= ~( ATTR_WIDE | GLYPH_LINK_MASK );
	}

	if ( TLINE( y )[x].u == KittyGraphicsPlaceholder )
		mKittyPlaceholderMetadata.erase( &TLINE( y )[x] );
	mTerm.dirty[y] = 1;
	TLINE( y )[x] = mPrintAttributes;
	TLINE( y )[x].u = u;
	mDirty = true;

	if ( isboxdraw( u ) )
		TLINE( y )[x].mode |= ATTR_BOXDRAW;
}

TerminalGlyph TerminalEmulator::blankGlyph() const {
	TerminalGlyph blank = mTerm.c.attr;
	blank.mode = 0;
	blank.u = ' ';
	return blank;
}

void TerminalEmulator::terase( int x1, int y1, int x2, int y2 ) {
	// A selection may need clearing, and a scrolled viewport is not the rows the marks describe.
	if ( hasSelection() || mTerm.scr != 0 ) {
		tclearregion( x1, y1, x2, y2 );
		return;
	}
	if ( y1 > y2 )
		std::swap( y1, y2 );
	if ( x1 > x2 )
		std::swap( x1, x2 );
	LIMIT( y1, 0, mTerm.row - 1 );
	LIMIT( y2, 0, mTerm.row - 1 );
	LIMIT( x1, 0, mTerm.col - 1 );
	LIMIT( x2, 0, mTerm.col - 1 );

	const TerminalGlyph blank = blankGlyph();
	bool sameBlank = std::memcmp( &blank, &mBlankRowGlyph, sizeof( blank ) ) == 0;
	const bool wholeRow = x1 == 0 && x2 == mTerm.col - 1;
	for ( int y = y1; y <= y2; ++y ) {
		if ( sameBlank && ( mTerm.dirty[y] & RowBlank ) )
			continue;
		tclearregion( x1, y, x2, y );
		if ( !wholeRow )
			continue;
		// Marks describe one glyph. Other rows stay marked through partial erases of another
		// color, which programs do constantly, and are only given up to mark a row in it.
		if ( !sameBlank ) {
			for ( int row = 0; row < mTerm.row; ++row )
				mTerm.dirty[row] &= ~RowBlank;
			mBlankRowGlyph = blank;
			sameBlank = true;
		}
		mTerm.dirty[y] |= RowBlank;
		// tsetdirt() must keep walking the rows, or it would leave this mark behind.
		mAllDirty = false;
	}
}

void TerminalEmulator::tclearregion( int x1, int y1, int x2, int y2, bool skip_clear ) {
	int x, y, temp;
	TerminalGlyph* gp;

	if ( x1 > x2 )
		temp = x1, x1 = x2, x2 = temp;
	if ( y1 > y2 )
		temp = y1, y1 = y2, y2 = temp;
	LIMIT( x1, 0, mTerm.col - 1 );
	LIMIT( x2, 0, mTerm.col - 1 );
	LIMIT( y1, 0, mTerm.row - 1 );
	LIMIT( y2, 0, mTerm.row - 1 );
	// A partial wide-cell erase must not leave the other half pointing at an old URI. Full-width
	// erases (the scroll path) have no outside half.
	if ( hasHyperlinks() && ( x1 > 0 || x2 + 1 < mTerm.col ) ) {
		for ( int row = y1; row <= y2; ++row ) {
			Line line = TLINE( row );
			if ( x1 > 0 && ( line[x1].mode & ATTR_WDUMMY ) )
				setGlyphLinkId( line[x1 - 1], 0 );
			if ( x2 + 1 < mTerm.col && ( line[x2].mode & ATTR_WIDE ) )
				setGlyphLinkId( line[x2 + 1], 0 );
		}
	}
	if ( !mKittyPlaceholderMetadata.empty() ) {
		for ( int clearY = y1; clearY <= y2; ++clearY ) {
			for ( int clearX = x1; clearX <= x2; ++clearX ) {
				if ( TLINE( clearY )[clearX].u == KittyGraphicsPlaceholder )
					mKittyPlaceholderMetadata.erase( &TLINE( clearY )[clearX] );
			}
		}
	}

	/*
	 * Fast path for clears that cannot affect the selection (scrolling skips the test, and
	 * selected() is false without a selection), which is nearly all of them: every cleared cell
	 * gets the exact same glyph, so fill complete glyph objects instead of touching four
	 * scattered members per cell and running a per-cell selected() check.
	 */
	if ( skip_clear || !hasSelection() ) {
		static_assert( sizeof( TerminalGlyph ) == 16,
					   "tclearregion fast path expects 16-byte glyphs" );
		const TerminalGlyph blank = blankGlyph();
		for ( y = y1; y <= y2; y++ ) {
			gp = TLINE( y );
			mTerm.dirty[y] = 1;
			fillGlyphsImpl( gp + x1, x2 - x1 + 1, blank );
			mDirty = true;
		}
		return;
	}

	for ( y = y1; y <= y2; y++ ) {
		mTerm.dirty[y] = 1;
		mDirty = true;
		for ( x = x1; x <= x2; x++ ) {
			gp = &TLINE( y )[x];
			if ( !skip_clear && selected( x, y ) )
				selclear();
			gp->fg = mTerm.c.attr.fg;
			gp->bg = mTerm.c.attr.bg;
			gp->mode = 0;
			gp->u = ' ';
		}
	}
}

void TerminalEmulator::tdeletechar( int n ) {
	int dst, src, size;
	TerminalGlyph* line;

	LIMIT( n, 0, mTerm.col - mTerm.c.x );

	dst = mTerm.c.x;
	src = mTerm.c.x + n;
	size = mTerm.col - src;
	line = mTerm.line[mTerm.c.y];

	memmove( &line[dst], &line[src], size * sizeof( TerminalGlyph ) );
	tclearregion( mTerm.col - n, mTerm.c.y, mTerm.col - 1, mTerm.c.y );
}

void TerminalEmulator::tinsertblank( int n ) {
	int dst, src, size;
	TerminalGlyph* line;

	LIMIT( n, 0, mTerm.col - mTerm.c.x );

	dst = mTerm.c.x + n;
	src = mTerm.c.x;
	size = mTerm.col - dst;
	line = mTerm.line[mTerm.c.y];

	memmove( &line[dst], &line[src], size * sizeof( TerminalGlyph ) );
	tclearregion( src, mTerm.c.y, dst - 1, mTerm.c.y );
}

void TerminalEmulator::tinsertblankline( int n ) {
	if ( BETWEEN( mTerm.c.y, mTerm.top, mTerm.bot ) )
		tscrolldown( mTerm.c.y, n );
}

void TerminalEmulator::tdeleteline( int n ) {
	if ( BETWEEN( mTerm.c.y, mTerm.top, mTerm.bot ) )
		tscrollup( mTerm.c.y, n, 0 );
}

int32_t TerminalEmulator::tdefcolor( int* attr, const char* separators, int* npar, int l ) {
	int32_t idx = -1;
	uint r, g, b;
	if ( !attr || !npar || l < 0 || l > ESC_ARG_SIZ || *npar < 0 || *npar >= l ) {
		terminalDiagnostic( "erresc(color): invalid parameter index\n" );
		return idx;
	}
	const bool subparameters = separators && separators[*npar] == ':';
	const int selector = *npar + 1;

	if ( selector >= l ) {
		terminalDiagnostic( "erresc(color): missing color type\n" );
		return idx;
	}

	switch ( attr[selector] ) {
		case 2: /* direct color in RGB space */
			if ( subparameters ) {
				int end = selector;
				while ( end < l - 1 && separators[end] == ':' )
					++end;
				const int componentCount = end - selector;
				if ( componentCount != 3 && componentCount != 4 ) {
					terminalDiagnostic( "erresc(color): invalid RGB subparameter count %d\n",
										componentCount );
					*npar = end;
					break;
				}
				const int rgb = selector + ( componentCount == 4 ? 2 : 1 );
				r = attr[rgb];
				g = attr[rgb + 1];
				b = attr[rgb + 2];
				*npar = end;
			} else if ( *npar + 4 < l ) {
				r = attr[*npar + 2];
				g = attr[*npar + 3];
				b = attr[*npar + 4];
				*npar += 4;
			} else {
				terminalDiagnostic( "erresc(color): incorrect number of RGB parameters (%d)\n",
									*npar );
				break;
			}
			if ( !BETWEEN( r, 0, 255 ) || !BETWEEN( g, 0, 255 ) || !BETWEEN( b, 0, 255 ) )
				terminalDiagnostic( "erresc: bad rgb color (%u,%u,%u)\n", r, g, b );
			else
				idx = TRUECOLOR( r, g, b );
			break;
		case 5: /* indexed color */
			if ( *npar + 2 >= l ) {
				terminalDiagnostic( "erresc(color): incorrect number of indexed parameters (%d)\n",
									*npar );
				break;
			}
			*npar += 2;
			if ( !BETWEEN( attr[*npar], 0, 255 ) )
				terminalDiagnostic( "erresc: bad indexed color %d\n", attr[*npar] );
			else
				idx = attr[*npar];
			break;
		case 0: /* implemented defined (only foreground) */
		case 1: /* transparent */
		case 3: /* direct color in CMY space */
		case 4: /* direct color in CMYK space */
		default:
			terminalDiagnostic( "erresc(color): color type %d unknown\n", attr[selector] );
			if ( subparameters ) {
				while ( *npar < l - 1 && separators[*npar] == ':' )
					++*npar;
			}
			break;
	}

	return idx;
}

void TerminalEmulator::tsetattr( int* attr, int l, const char* separators ) {
	// Check if this is a private sequence (should be ignored for SGR)
	// Private sequences start with '?' and should not affect text attributes
	if ( mCsiescseq.priv ) {
		// Private mode queries/commands don't set text attributes
		// Just return without changing any attributes
		return;
	}

	int i;
	int32_t idx;

	for ( i = 0; i < l; i++ ) {
		switch ( attr[i] ) {
			case 0:
				mTerm.c.attr.mode &= ~( ATTR_BOLD | ATTR_FAINT | ATTR_ITALIC | ATTR_UNDERLINE |
										ATTR_BLINK | ATTR_REVERSE | ATTR_INVISIBLE | ATTR_STRUCK );
				mTerm.c.attr.fg = mDefaultFg;
				mTerm.c.attr.bg = mDefaultBg;
				mKittyUnderlineColor = 0;
				break;
			case 1:
				mTerm.c.attr.mode |= ATTR_BOLD;
				break;
			case 2:
				mTerm.c.attr.mode |= ATTR_FAINT;
				break;
			case 3:
				mTerm.c.attr.mode |= ATTR_ITALIC;
				break;
			case 4:
				mTerm.c.attr.mode |= ATTR_UNDERLINE;
				break;
			case 5: /* slow blink */
					/* FALLTHROUGH */
			case 6: /* rapid blink */
				mTerm.c.attr.mode |= ATTR_BLINK;
				break;
			case 7:
				mTerm.c.attr.mode |= ATTR_REVERSE;
				break;
			case 8:
				mTerm.c.attr.mode |= ATTR_INVISIBLE;
				break;
			case 9:
				mTerm.c.attr.mode |= ATTR_STRUCK;
				break;
			case 22:
				mTerm.c.attr.mode &= ~( ATTR_BOLD | ATTR_FAINT );
				break;
			case 23:
				mTerm.c.attr.mode &= ~ATTR_ITALIC;
				break;
			case 24:
				mTerm.c.attr.mode &= ~ATTR_UNDERLINE;
				break;
			case 25:
				mTerm.c.attr.mode &= ~ATTR_BLINK;
				break;
			case 27:
				mTerm.c.attr.mode &= ~ATTR_REVERSE;
				break;
			case 28:
				mTerm.c.attr.mode &= ~ATTR_INVISIBLE;
				break;
			case 29:
				mTerm.c.attr.mode &= ~ATTR_STRUCK;
				break;
			case 38:
				if ( ( idx = tdefcolor( attr, separators, &i, l ) ) >= 0 )
					mTerm.c.attr.fg = idx;
				break;
			case 39: /* set foreground color to default */
				mTerm.c.attr.fg = mDefaultFg;
				break;
			case 48:
				if ( ( idx = tdefcolor( attr, separators, &i, l ) ) >= 0 )
					mTerm.c.attr.bg = idx;
				break;
			case 49: /* set background color to default */
				mTerm.c.attr.bg = mDefaultBg;
				break;
			case 58:
				if ( ( idx = tdefcolor( attr, separators, &i, l ) ) >= 0 )
					mKittyUnderlineColor = idx;
				break;
			case 59:
				mKittyUnderlineColor = 0;
				break;
			default:
				if ( BETWEEN( attr[i], 30, 37 ) ) {
					mTerm.c.attr.fg = attr[i] - 30;
				} else if ( BETWEEN( attr[i], 40, 47 ) ) {
					mTerm.c.attr.bg = attr[i] - 40;
				} else if ( BETWEEN( attr[i], 90, 97 ) ) {
					mTerm.c.attr.fg = attr[i] - 90 + 8;
				} else if ( BETWEEN( attr[i], 100, 107 ) ) {
					mTerm.c.attr.bg = attr[i] - 100 + 8;
				} else {
					terminalDiagnostic( "erresc(default): gfx attr %d unknown\n", attr[i] );
					if ( terminalDiagnosticsEnabled() )
						csidump();
				}
				break;
		}
	}
	refreshPrintAttributes();
}

void TerminalEmulator::tsetscroll( int t, int b ) {
	int temp;

	LIMIT( t, 0, mTerm.row - 1 );
	LIMIT( b, 0, mTerm.row - 1 );
	if ( t > b ) {
		temp = t;
		t = b;
		b = temp;
	}
	mTerm.top = t;
	mTerm.bot = b;
}

void TerminalEmulator::tsetmode( int priv, int set, int* args, int narg ) {
	int alt, *lim;

	for ( lim = args + narg; args < lim; ++args ) {
		if ( priv ) {
			switch ( *args ) {
				case 1: /* DECCKM -- Cursor key */
					xsetmode( set, MODE_APPCURSOR );
					break;
				case 5: /* DECSCNM -- Reverse video */
					xsetmode( set, MODE_REVERSE );
					break;
				case 6: /* DECOM -- Origin */
					MODBIT( mTerm.c.state, set, CURSOR_ORIGIN );
					tmoveato( 0, 0 );
					break;
				case 7: /* DECAWM -- Auto wrap */
					MODBIT( mTerm.mode, set, MODE_WRAP );
					break;
				case 0:	 /* Error (IGNORED) */
				case 2:	 /* DECANM -- ANSI/VT52 (IGNORED) */
				case 3:	 /* DECCOLM -- Column  (IGNORED) */
				case 4:	 /* DECSCLM -- Scroll (IGNORED) */
				case 8:	 /* DECARM -- Auto repeat (IGNORED) */
				case 18: /* DECPFF -- Printer feed (IGNORED) */
				case 19: /* DECPEX -- Printer extent (IGNORED) */
				case 42: /* DECNRCM -- National characters (IGNORED) */
				case 45: /* Reverse wrap-around (IGNORED) */
				case 67: /* DECBKM -- Backarrow key sends backspace vs DEL (IGNORED) */
				case 12: /* att610 -- Start blinking cursor (IGNORED) */
					break;
				case 25: /* DECTCEM -- Text Cursor Enable Mode */
					xsetmode( !set, MODE_HIDE );
					break;
				case 9: /* X10 mouse compatibility mode */
					xsetpointermotion( 0 );
					xsetmousemode( set, MODE_MOUSEX10 );
					break;
				case 1000: /* 1000: report button press */
					xsetpointermotion( 0 );
					xsetmousemode( set, MODE_MOUSEBTN );
					break;
				case 1002: /* 1002: report motion on button press */
					xsetpointermotion( 0 );
					xsetmousemode( set, MODE_MOUSEMOTION );
					break;
				case 1003: /* 1003: enable all mouse motions */
					xsetpointermotion( set );
					xsetmousemode( set, MODE_MOUSEMANY );
					break;
				case 1004: /* 1004: send focus events to tty */
					xsetmode( set, MODE_FOCUS );
					break;
				case 1006: /* 1006: extended reporting mode */
					xsetmode( set, MODE_MOUSESGR );
					break;
				case 1016: /* 1016: extended reporting in terminal-grid pixels */
					xsetmode( set, MODE_MOUSESGR_PIXELS );
					if ( set )
						xsetmode( 1, MODE_MOUSESGR );
					break;
				case 1007: /* wheel sends cursor keys on the alternate screen */
					xsetmode( set, MODE_ALTSCRROLL );
					break;
				case 1034:
					xsetmode( set, MODE_8BIT );
					break;
				case 1049: /* swap screen & set/restore cursor as xterm */
					if ( !mAllowAltScreen )
						break;
					tcursor( ( set ) ? CURSOR_SAVE : CURSOR_LOAD );
					/* FALLTHROUGH */
				case 47: /* swap screen */
				case 1047:
					if ( !mAllowAltScreen )
						break;
					alt = IS_SET( MODE_ALTSCREEN );
					if ( alt ) {
						tclearregion( 0, 0, mTerm.col - 1, mTerm.row - 1 );
					}
					if ( set ^ alt ) /* set is always 1 or 0 */
					{
						tswapscreen();
						mKittyGraphics.setAlternateScreen( set != 0 );
					}
					if ( *args != 1049 )
						break;
					/* FALLTHROUGH */
				case 1048: /* save/restore cursor (like DECSC/DECRC) */
					tcursor( ( set ) ? CURSOR_SAVE : CURSOR_LOAD );
					break;
				case 2004: /* 2004: bracketed paste mode */
					xsetmode( set, MODE_BRCKTPASTE );
					break;
				/* Not implemented mouse modes. See comments there. */
				case 1001: /* mouse highlight mode; can hang the
						  terminal by design when implemented. */
				case 1005: /* UTF-8 mouse mode; will confuse
						  applications not supporting UTF-8
						  and luit. */
				case 1015: /* urxvt mangled mouse mode; incompatible
						  and can be mistaken for other control
						  codes. */
				case 1039: /* ESC to Meta (not implemented) */
					break;
				case 2026: {
					if ( set ) {
						mTerm.is_syncing = true;
						mSynchronizedUpdateClock.restart();
					} else if ( mTerm.is_syncing ) {
						mTerm.is_syncing = false;
						// Publish this frame immediately after PTY parsing restores the viewport.
						if ( mProcessingPtyInput )
							mPtyFrameComplete = true;
						else
							draw();
					}
					break;
				}
				case 2027: /* Grapheme clustering: Unicode clusters and widths (see tattach()). */
					MODBIT( mTerm.mode, set, MODE_GRAPHEME );
					break;
				case 2031: /* Light/dark color-scheme change notifications. */
					mColorSchemeNotifications = set;
					mColorScheme = colorScheme();
					break;
				default:
					terminalDiagnostic( "erresc: unknown private set/reset mode %d\n", *args );
					break;
			}
		} else {
			switch ( *args ) {
				case 0: /* Error (IGNORED) */
					break;
				case 2:
					xsetmode( set, MODE_KBDLOCK );
					break;
				case 4: /* IRM -- Insertion-replacement */
					MODBIT( mTerm.mode, set, MODE_INSERT );
					break;
				case 12: /* SRM -- Send/Receive */
					MODBIT( mTerm.mode, !set, MODE_ECHO );
					break;
				case 20: /* LNM -- Linefeed/new line */
					MODBIT( mTerm.mode, set, MODE_CRLF );
					break;
				default:
					terminalDiagnostic( "erresc: unknown set/reset mode %d\n", *args );
					break;
			}
		}
	}
}

int TerminalEmulator::modeReport( bool priv, int mode ) {
	/* DECRPM values: 1 set, 2 reset, 0 not recognized. Only modes tsetmode() implements. */
	const auto state = []( bool set ) { return set ? 1 : 2; };
	if ( !priv ) {
		switch ( mode ) {
			case 2: /* KAM */
				return state( xgetmode( MODE_KBDLOCK ) );
			case 4: /* IRM */
				return state( IS_SET( MODE_INSERT ) );
			case 12: /* SRM: set means local echo off */
				return state( !IS_SET( MODE_ECHO ) );
			case 20: /* LNM */
				return state( IS_SET( MODE_CRLF ) );
			default:
				return 0;
		}
	}
	switch ( mode ) {
		case 1:
			return state( xgetmode( MODE_APPCURSOR ) );
		case 5:
			return state( xgetmode( MODE_REVERSE ) );
		case 6:
			return state( mTerm.c.state & CURSOR_ORIGIN );
		case 7:
			return state( IS_SET( MODE_WRAP ) );
		case 9:
			return state( xgetmode( MODE_MOUSEX10 ) );
		case 25:
			return state( !xgetmode( MODE_HIDE ) );
		case 47:
		case 1047:
		case 1049:
			return state( IS_SET( MODE_ALTSCREEN ) );
		case 1000:
			return state( xgetmode( MODE_MOUSEBTN ) );
		case 1002:
			return state( xgetmode( MODE_MOUSEMOTION ) );
		case 1003:
			return state( xgetmode( MODE_MOUSEMANY ) );
		case 1004:
			return state( xgetmode( MODE_FOCUS ) );
		case 1006:
			return state( xgetmode( MODE_MOUSESGR ) );
		case 1007:
			return state( xgetmode( MODE_ALTSCRROLL ) );
		case 1016:
			return state( xgetmode( MODE_MOUSESGR_PIXELS ) );
		case 1034:
			return state( xgetmode( MODE_8BIT ) );
		case 2004:
			return state( xgetmode( MODE_BRCKTPASTE ) );
		case 2026:
			return state( mTerm.is_syncing );
		case 2027:
			return state( IS_SET( MODE_GRAPHEME ) );
		case 2031:
			return state( mColorSchemeNotifications );
		default:
			return 0;
	}
}

void TerminalEmulator::handleDeviceAttributes() {
	if ( mCsiescseq.priv == '>' ) {
		char buf[64];
		const auto version = EE::Version::getVersion();
		const int revision = version.major * 10000 + version.minor * 100 + version.patch;
		const int len = snprintf( buf, sizeof( buf ), "\033[>0;%d;0c", revision );
		ttyreply( buf, len, 0 );
	} else if ( mCsiescseq.priv == '?' ) {
		char buf[64];
		int len;
		// Private Device Attributes - respond with terminal capabilities
		switch ( mCsiescseq.arg[0] ) {
			case 0: // Primary DA
			case 1: // Secondary DA
				// Respond with VT220 emulation
				len = snprintf( buf, sizeof( buf ), "\033[?1;2c" );
				ttyreply( buf, len, 0 );
				break;
			case 62: // Request terminfo/termcap name
				// Respond with our terminal name
				len = snprintf( buf, sizeof( buf ), "\033P1+r%s\033\\", "st-256color" );
				ttyreply( buf, len, 0 );
				break;
			case 63: // Request terminfo/termcap name (secondary)
				// Similar response
				break;
			default:
				// Unknown private DA query
				break;
		}
	} else if ( !mCsiescseq.priv ) {
		// Standard DA - respond with VT100 identification
		ttyreply( vtiden, strlen( vtiden ), 0 );
	}
}

void TerminalEmulator::csihandle( void ) {
	char buf[40];
	int len;

	std::shared_ptr<ITerminalDisplay> dpy{};
	if ( handleKittyKeyboardProtocol() )
		return;

	switch ( mCsiescseq.mode[0] ) {
		default:
		unknown:
			terminalDiagnostic( "erresc: unknown csi " );
			csidump();
			/* die(""); */
			break;
		case '@': /* ICH -- Insert <n> blank char */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tinsertblank( mCsiescseq.arg[0] );
			break;
		case 'A': /* CUU -- Cursor <n> Up */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( mTerm.c.x, mTerm.c.y - mCsiescseq.arg[0] );
			break;
		case 'B': /* CUD -- Cursor <n> Down */
		case 'e': /* VPR --Cursor <n> Down */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( mTerm.c.x, mTerm.c.y + mCsiescseq.arg[0] );
			break;
		case 'i': /* MC -- Media Copy */
			switch ( mCsiescseq.arg[0] ) {
				case 0:
					tdump();
					break;
				case 1:
					tdumpline( mTerm.c.y );
					break;
				case 2:
					tdumpsel();
					break;
				case 4:
					mTerm.mode &= ~MODE_PRINT;
					break;
				case 5:
					mTerm.mode |= MODE_PRINT;
					break;
			}
			break;
		case 'c': /* DA -- Device Attributes */
			handleDeviceAttributes();
			break;
		case 'b': /* REP -- if last char is printable print it <n> more times */
			DEFAULT( mCsiescseq.arg[0], 1 );
			/* DEFAULT() keeps negative counts, which repeat nothing. */
			if ( mCsiescseq.arg[0] > 0 && mTerm.lastc < 0x80 && isPrintableAscii( mTerm.lastc ) &&
				 canPutPrintable() ) {
				tputrun( RepeatRun{ mTerm.lastc }, mCsiescseq.arg[0] );
			} else if ( mTerm.lastc ) {
				while ( mCsiescseq.arg[0]-- > 0 )
					tputc( mTerm.lastc );
			}
			break;
		case 'C': /* CUF -- Cursor <n> Forward */
		case 'a': /* HPR -- Cursor <n> Forward */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( mTerm.c.x + mCsiescseq.arg[0], mTerm.c.y );
			break;
		case 'D': /* CUB -- Cursor <n> Backward */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( mTerm.c.x - mCsiescseq.arg[0], mTerm.c.y );
			break;
		case 'E': /* CNL -- Cursor <n> Down and first col */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( 0, mTerm.c.y + mCsiescseq.arg[0] );
			break;
		case 'F': /* CPL -- Cursor <n> Up and first col */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( 0, mTerm.c.y - mCsiescseq.arg[0] );
			break;
		case 'g': /* TBC -- Tabulation clear */
			switch ( mCsiescseq.arg[0] ) {
				case 0: /* clear current tab stop */
					mTerm.tabs[mTerm.c.x] = 0;
					break;
				case 3: /* clear all the tabs */
					memset( mTerm.tabs, 0, mTerm.col * sizeof( *mTerm.tabs ) );
					break;
				default:
					goto unknown;
			}
			break;
		case 'G': /* CHA -- Move to <col> */
		case '`': /* HPA */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveto( mCsiescseq.arg[0] - 1, mTerm.c.y );
			break;
		case 'H': /* CUP -- Move to <row> <col> */
		case 'f': /* HVP */
			DEFAULT( mCsiescseq.arg[0], 1 );
			DEFAULT( mCsiescseq.arg[1], 1 );
			tmoveato( mCsiescseq.arg[1] - 1, mCsiescseq.arg[0] - 1 );
			break;
		case 'I': /* CHT -- Cursor Forward Tabulation <n> tab stops */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tputtab( mCsiescseq.arg[0] );
			break;
		case 'J': /* ED -- Clear screen */
			switch ( mCsiescseq.arg[0] ) {
				case 0: /* below */
					terase( mTerm.c.x, mTerm.c.y, mTerm.col - 1, mTerm.c.y );
					if ( mTerm.c.y < mTerm.row - 1 ) {
						terase( 0, mTerm.c.y + 1, mTerm.col - 1, mTerm.row - 1 );
					}
					break;
				case 1: /* above */
					if ( mTerm.c.y > 0 )
						terase( 0, 0, mTerm.col - 1, mTerm.c.y - 1 );
					terase( 0, mTerm.c.y, mTerm.c.x, mTerm.c.y );
					break;
				case 3:
					clearHistory();
					// fallthrough
				case 2: /* all */
					terase( 0, 0, mTerm.col - 1, mTerm.row - 1 );
					mKittyGraphics.clearScreen();
					break;
				default:
					goto unknown;
			}
			break;
		case 'K': /* EL -- Clear line */
			switch ( mCsiescseq.arg[0] ) {
				case 0: /* right */
					terase( mTerm.c.x, mTerm.c.y, mTerm.col - 1, mTerm.c.y );
					break;
				case 1: /* left */
					terase( 0, mTerm.c.y, mTerm.c.x, mTerm.c.y );
					break;
				case 2: /* all */
					terase( 0, mTerm.c.y, mTerm.col - 1, mTerm.c.y );
					break;
			}
			break;
		case 'S': /* SU -- Scroll <n> line up */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tscrollup( mTerm.top, mCsiescseq.arg[0], 1 );
			break;
		case 'T': /* SD -- Scroll <n> line down */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tscrolldown( mTerm.top, mCsiescseq.arg[0] );
			break;
		case 'L': /* IL -- Insert <n> blank lines */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tinsertblankline( mCsiescseq.arg[0] );
			break;
		case 'l': /* RM -- Reset Mode */
			if ( mCsiescseq.priv && mCsiescseq.priv != '?' )
				goto unknown;
			tsetmode( mCsiescseq.priv == '?', 0, mCsiescseq.arg, mCsiescseq.narg );
			break;
		case 'M': /* DL -- Delete <n> lines */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tdeleteline( mCsiescseq.arg[0] );
			break;
		case 'X': /* ECH -- Erase <n> char */
			DEFAULT( mCsiescseq.arg[0], 1 );
			terase( mTerm.c.x, mTerm.c.y, mTerm.c.x + mCsiescseq.arg[0] - 1, mTerm.c.y );
			break;
		case 'P': /* DCH -- Delete <n> char */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tdeletechar( mCsiescseq.arg[0] );
			break;
		case 'Z': /* CBT -- Cursor Backward Tabulation <n> tab stops */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tputtab( -mCsiescseq.arg[0] );
			break;
		case 'd': /* VPA -- Move to <row> */
			DEFAULT( mCsiescseq.arg[0], 1 );
			tmoveato( mTerm.c.x, mCsiescseq.arg[0] - 1 );
			break;
		case 'h': /* SM -- Set terminal mode */
			if ( mCsiescseq.priv && mCsiescseq.priv != '?' )
				goto unknown;
			tsetmode( mCsiescseq.priv == '?', 1, mCsiescseq.arg, mCsiescseq.narg );
			break;
		case 'm': /* SGR -- Terminal attribute (color) */
			if ( mCsiescseq.priv == '>' )
				break; // Extended underline styles are not rendered yet.
			tsetattr( mCsiescseq.arg, mCsiescseq.narg, mCsiescseq.sep );
			break;
		case 'n': /* DSR – Device Status Report (cursor position) */
			if ( mCsiescseq.priv == '?' && mCsiescseq.arg[0] == 996 ) {
				reportColorScheme();
			} else if ( !mCsiescseq.priv && mCsiescseq.arg[0] == 5 ) {
				// Operating status: always "OK". Programs use it as an ordered parse barrier.
				ttyreply( "\033[0n", 4, 0 );
			} else if ( !mCsiescseq.priv && mCsiescseq.arg[0] == 6 ) {
				len = snprintf( buf, sizeof( buf ), "\033[%i;%iR", mTerm.c.y + 1, mTerm.c.x + 1 );
				ttyreply( buf, len, 0 );
			}
			break;
		case 'r': /* DECSTBM -- Set Scrolling Region */
			if ( mCsiescseq.priv ) {
				goto unknown;
			} else {
				DEFAULT( mCsiescseq.arg[0], 1 );
				DEFAULT( mCsiescseq.arg[1], mTerm.row );
				tsetscroll( mCsiescseq.arg[0] - 1, mCsiescseq.arg[1] - 1 );
				tmoveato( 0, 0 );
			}
			break;
		case 's': /* DECSC -- Save cursor position (ANSI.SYS) */
			tcursor( CURSOR_SAVE );
			break;
		case 'u': /* DECRC -- Restore cursor position (ANSI.SYS) */
			if ( mCsiescseq.priv ) {
				goto unknown;
			} else {
				tcursor( CURSOR_LOAD );
			}
			break;
		case '$':
			switch ( mCsiescseq.mode[1] ) {
				case 'p': { /* DECRQM -- Request mode */
					if ( mCsiescseq.priv && mCsiescseq.priv != '?' )
						goto unknown;
					const bool priv = mCsiescseq.priv == '?';
					len = snprintf( buf, sizeof( buf ), priv ? "\033[?%d;%d$y" : "\033[%d;%d$y",
									mCsiescseq.arg[0], modeReport( priv, mCsiescseq.arg[0] ) );
					ttyreply( buf, len, 0 );
					break;
				}
				default:
					goto unknown;
			}
			break;
		case ' ':
			switch ( mCsiescseq.mode[1] ) {
				case 'q': /* DECSCUSR -- Set Cursor Style */
					if ( mCsiescseq.priv || mCsiescseq.arg[0] < 0 ||
						 mCsiescseq.arg[0] >= TerminalCursorMode::StExtension )
						goto unknown;
					dpy = mDpy.lock();
					if ( dpy ) {
						const auto mode = static_cast<TerminalCursorMode>( mCsiescseq.arg[0] );
						dpy->setCursorMode( mode == BlinkingBlock
												? blinkingCursorVariant( mDefaultCursorMode )
												: mode );
					}
					break;
				default:
					goto unknown;
			}
			break;
		case 'q': /* XTVERSION -- Report terminal name and version */
			if ( mCsiescseq.priv != '>' || mCsiescseq.arg[0] != 0 )
				goto unknown;
			len = snprintf( buf, sizeof( buf ), "\033P>|eterm %s\033\\",
							EE::Version::getVersionName( false ).c_str() );
			ttyreply( buf, len, 0 );
			break;
		case 't': /* Window manipulation */
			switch ( mCsiescseq.arg[0] ) {
				case 14: /* Report terminal grid size in pixels. */
					len =
						snprintf( buf, sizeof( buf ), "\033[4;%d;%dt", mPixelHeight, mPixelWidth );
					ttyreply( buf, len, 0 );
					break;
				case 16: { /* Report terminal cell size in pixels. */
					const int cellWidth = mTerm.col > 0 ? mPixelWidth / mTerm.col : 0;
					const int cellHeight = mTerm.row > 0 ? mPixelHeight / mTerm.row : 0;
					len = snprintf( buf, sizeof( buf ), "\033[6;%d;%dt", cellHeight, cellWidth );
					ttyreply( buf, len, 0 );
					break;
				}
				case 22: /* Save window title */
					// Push current title to title stack
					mTerm.title_stack.push_back( mTerm.title );
					break;
				case 23: /* Restore window title */
					// Pop title from stack and set it
					if ( !mTerm.title_stack.empty() ) {
						mTerm.title = mTerm.title_stack.back();
						mTerm.title_stack.pop_back();
						// Notify display to update title
						dpy = mDpy.lock();
						if ( dpy ) {
							dpy->setTitle( mTerm.title.data() );
						}
					}
					break;
				// Add other window manipulation codes as needed
				default:
					goto unknown;
			}
			break;
	}
}

void TerminalEmulator::csidump( void ) {
	if ( !terminalDiagnosticsEnabled() )
		return;
	size_t i;
	uint c;

	fprintf( stderr, "ESC[" );
	for ( i = 0; i < mCsiescseq.len; i++ ) {
		c = mCsiescseq.buf[i] & 0xff;
		if ( isprint( c ) ) {
			putc( c, stderr );
		} else if ( c == '\n' ) {
			fprintf( stderr, "(\\n)" );
		} else if ( c == '\r' ) {
			fprintf( stderr, "(\\r)" );
		} else if ( c == 0x1b ) {
			fprintf( stderr, "(\\e)" );
		} else {
			fprintf( stderr, "(%02x)", c );
		}
	}
	putc( '\n', stderr );
}

void TerminalEmulator::csireset( void ) {
	/* Runs for every escape sequence, so the 512-byte buffer is not cleared: it is only read up to
	 * len, and csiparse() terminates it there. Arguments are cleared in full because DEFAULT()
	 * writes past narg. */
	mCsiescseq.len = 0;
	mCsiescseq.priv = 0;
	mCsiescseq.narg = 0;
	memset( mCsiescseq.arg, 0, sizeof( mCsiescseq.arg ) );
	memset( mCsiescseq.sep, 0, sizeof( mCsiescseq.sep ) );
	mCsiescseq.mode[0] = mCsiescseq.mode[1] = 0;
}

static size_t hyperlinkHash( std::string_view uri, std::string_view externalId ) {
	return hashCombine( std::hash<std::string_view>{}( uri ),
						std::hash<std::string_view>{}( externalId ) );
}

const TerminalHyperlink* TerminalEmulator::getHyperlink( uint16_t id ) const {
	return id != 0 && id < mHyperlinks.size() && mHyperlinks[id].uri ? &mHyperlinks[id] : nullptr;
}

void TerminalEmulator::setGraphemeClusteringEnabled( bool enabled ) {
	mGraphemeClustering = enabled;
	MODBIT( mTerm.mode, enabled, MODE_GRAPHEME );
}

void TerminalEmulator::setOsc8HyperlinksEnabled( bool enabled ) {
	if ( mEnableOsc8Hyperlinks == enabled )
		return;
	mEnableOsc8Hyperlinks = enabled;
	if ( !enabled )
		setActiveHyperlink( 0 );
	tfulldirt();
}

void TerminalEmulator::handleHyperlink( std::string_view sequence ) {
	// OSC 8 replaces the active run, independently of SGR and saved cursor attributes.
	setActiveHyperlink( 0 );
	if ( !mEnableOsc8Hyperlinks )
		return;
	const size_t separator = sequence.find( ';' );
	if ( separator == std::string_view::npos )
		return;
	const auto params = sequence.substr( 0, separator );
	const auto uri = sequence.substr( separator + 1 );
	constexpr size_t maxUriSize = 8192;
	constexpr size_t maxExternalIdSize = 1024;
	constexpr size_t maxRegistryBytes = 8 * 1024 * 1024;
	if ( uri.empty() || uri.size() > maxUriSize || uri.find( ':' ) == std::string_view::npos )
		return;
	for ( unsigned char c : sequence ) {
		if ( c < 0x20 || c == 0x7F )
			return;
	}
	std::string_view externalId;
	for ( size_t start = 0; start < params.size(); ) {
		const auto end = params.find( ':', start );
		const auto param =
			params.substr( start, end == std::string_view::npos ? end : end - start );
		if ( param.substr( 0, 3 ) == "id=" )
			externalId = param.substr( 3 );
		if ( end == std::string_view::npos )
			break;
		start = end + 1;
	}
	if ( externalId.size() > maxExternalIdSize )
		return;
	const size_t hash = hyperlinkHash( uri, externalId );
	if ( !externalId.empty() ) {
		auto found = mExplicitHyperlinks.find( hash );
		if ( found != mExplicitHyperlinks.end() ) {
			for ( auto id : found->second ) {
				const auto& link = mHyperlinks[id];
				if ( *link.uri == uri && link.externalId == externalId ) {
					setActiveHyperlink( id );
					return;
				}
			}
		}
	}
	const size_t bytes = uri.size() + externalId.size();
	const auto exhausted = [&] {
		return mHyperlinkBytes + bytes > maxRegistryBytes ||
			   ( mFreeHyperlinkIds.empty() && mHyperlinks.size() > GLYPH_LINK_MAX );
	};
	if ( exhausted() )
		collectExhaustedGlyphReferences();
	if ( exhausted() )
		return;
	if ( mHyperlinks.empty() )
		mHyperlinks.emplace_back(); // ID zero always means no hyperlink.
	uint16_t id;
	if ( !mFreeHyperlinkIds.empty() ) {
		id = mFreeHyperlinkIds.back();
		mFreeHyperlinkIds.pop_back();
	} else {
		id = static_cast<uint16_t>( mHyperlinks.size() );
		mHyperlinks.emplace_back();
	}
	mHyperlinks[id] = { std::make_shared<const std::string>( uri ), std::string( externalId ) };
	mHyperlinkBytes += bytes;
	mGlyphReferenceCollectionPending = true;
	if ( !externalId.empty() )
		mExplicitHyperlinks[hash].push_back( id );
	setActiveHyperlink( id );
}

void TerminalEmulator::collectExhaustedGlyphReferences() {
	// A collection scans every live buffer, including cold history (~15 ms for 10k x 120 rows),
	// so run it only when an ID space or byte budget is exhausted, never per N allocations. Bound
	// its duty cycle to ~20%: a producer that keeps a registry full while churning links or
	// clusters must not turn every allocation into a full scan. No reference counting or registry
	// work is performed in the character/scroll hot paths.
	if ( mGlyphReferenceCollectionPending &&
		 mGlyphReferenceGcClock.getElapsedTime() >= mGlyphReferenceCollectionCost * 5.0 )
		collectGlyphReferences();
}

void TerminalEmulator::collectGlyphReferences() {
	mGlyphReferenceGcClock.restart();
	mGlyphReferenceCollectionPending = false;
	if ( mHyperlinks.empty() && mClusters.empty() )
		return;
	// 12 KiB on the worker stack, rather than more dense per-cell allocations.
	std::bitset<GLYPH_LINK_MAX + 1> live;
	std::bitset<MaxClusterIds + 1> liveClusters;
	live.set( mActiveHyperlinkId );
	auto markLine = [&live, &liveClusters]( Line line, int columns ) {
		for ( int x = 0; x < columns; ++x ) {
			live.set( glyphLinkId( line[x] ) );
			if ( isGlyphCluster( line[x] ) && glyphClusterId( line[x] ) <= MaxClusterIds )
				liveClusters.set( glyphClusterId( line[x] ) );
		}
	};
	for ( int y = 0; y < mTerm.row; ++y ) {
		markLine( mTerm.line[y], mTerm.col );
		markLine( mTerm.alt[y], mTerm.col );
	}
	for ( int row = 0; row < mTerm.histlen; ++row ) {
		const int index =
			( mTerm.histi - mTerm.histlen + 1 + row + mTerm.histsize ) % mTerm.histsize;
		// histcapacity is only an upper bound: a narrowing resize without reflow shrinks each
		// history line to mTerm.col but keeps the larger capacity.
		markLine( mTerm.hist[index], mTerm.col );
	}
	mFreeHyperlinkIds.clear();
	mExplicitHyperlinks.clear();
	mHyperlinkBytes = 0;
	for ( size_t id = 1; id < mHyperlinks.size(); ++id ) {
		auto& link = mHyperlinks[id];
		if ( !link.uri || !live.test( id ) ) {
			// Retained snapshots keep their own reference to the URI.
			link.uri.reset();
			std::string{}.swap( link.externalId );
			mFreeHyperlinkIds.push_back( static_cast<uint16_t>( id ) );
		} else {
			mHyperlinkBytes += link.uri->size() + link.externalId.size();
			if ( !link.externalId.empty() ) {
				mExplicitHyperlinks[hyperlinkHash( *link.uri, link.externalId )].push_back(
					static_cast<uint16_t>( id ) );
			}
		}
	}
	mFreeClusterIds.clear();
	mClusterIndex.clear();
	mClusterCount = 0;
	for ( uint32_t id = 1; id < mClusters.size(); ++id ) {
		auto& cluster = mClusters[id];
		if ( !cluster || !liveClusters.test( id ) ) {
			// Retained snapshots keep their own reference to the codepoints.
			cluster.reset();
			mFreeClusterIds.push_back( id );
		} else {
			++mClusterCount;
			mClusterIndex[std::hash<std::u32string_view>()( *cluster )].push_back( id );
		}
	}
	mGlyphReferenceCollectionCost = mGlyphReferenceGcClock.getElapsedTime();
}

uint32_t TerminalEmulator::internCluster( std::u32string_view codepoints ) {
	const size_t hash = std::hash<std::u32string_view>()( codepoints );
	if ( auto found = mClusterIndex.find( hash ); found != mClusterIndex.end() ) {
		for ( auto id : found->second ) {
			if ( *mClusters[id] == codepoints )
				return id;
		}
	}
	const auto exhausted = [this] {
		return mFreeClusterIds.empty() && mClusters.size() > MaxClusterIds;
	};
	if ( exhausted() ) {
		/* While a stream keeps the registry full, a clock read per attach would cost more than the
		 * attach; retry the collection every 256 calls instead. */
		if ( mClusterRetryCountdown > 0 ) {
			--mClusterRetryCountdown;
			return 0;
		}
		collectExhaustedGlyphReferences();
		if ( exhausted() ) {
			mClusterRetryCountdown = 255;
			return 0;
		}
	}
	if ( mClusters.empty() )
		mClusters.emplace_back(); // ID zero is never a cluster.
	uint32_t id;
	if ( !mFreeClusterIds.empty() ) {
		id = mFreeClusterIds.back();
		mFreeClusterIds.pop_back();
	} else {
		id = static_cast<uint32_t>( mClusters.size() );
		mClusters.emplace_back();
	}
	mClusters[id] = std::make_shared<const std::u32string>( codepoints );
	mClusterIndex[hash].push_back( id );
	++mClusterCount;
	mGlyphReferenceCollectionPending = true;
	return id;
}

void TerminalEmulator::handleWorkingDirectory( std::string_view value ) {
	// Clear a prior local report when a process starts reporting a remote or invalid origin.
	mCurrentWorkingDirectory.clear();
	mDirty = true; // Publish reports even when the shell emits no printable text afterwards.
	if ( value.size() < 8 || value.size() > 8192 || value.substr( 4, 3 ) != "://" )
		return;
	for ( size_t i = 0; i < value.size(); ++i ) {
		const auto c = static_cast<unsigned char>( value[i] );
		if ( c <= 0x20 || c == 0x7F || c == '\\' )
			return;
		if ( c == '%' ) {
			if ( i + 2 >= value.size() || !isxdigit( static_cast<unsigned char>( value[i + 1] ) ) ||
				 !isxdigit( static_cast<unsigned char>( value[i + 2] ) ) )
				return;
			i += 2;
		}
	}
	URI uri{ std::string( value ) };
	if ( uri.getScheme() != "file" || !uri.getQuery().empty() || !uri.getFragment().empty() )
		return;
	const auto slash = value.find( '/', 7 );
	if ( slash == std::string_view::npos )
		return;
	const auto authority = value.substr( 7, slash - 7 );
	if ( !authority.empty() && !String::iequals( authority, "localhost" ) ) {
		static const std::string localHost = [] {
			char host[256]{};
#if EE_PLATFORM == EE_PLATFORM_WIN
			DWORD size = sizeof( host );
			if ( !GetComputerNameExA( ComputerNameDnsHostname, host, &size ) )
				return std::string{};
#else
			if ( gethostname( host, sizeof( host ) - 1 ) != 0 )
				return std::string{};
#endif
			return std::string( host );
		}();
		// Shells report either the short name or the FQDN, independently of gethostname(). Accept
		// one being the other's short form, but never two different domains.
		const auto shortName = []( std::string_view host ) {
			return host.substr( 0, host.find( '.' ) );
		};
		const bool authorityShort = authority.find( '.' ) == std::string_view::npos;
		const bool localShort = localHost.find( '.' ) == std::string::npos;
		if ( localHost.empty() ||
			 ( !String::iequals( authority, localHost ) &&
			   ( authorityShort == localShort ||
				 !String::iequals( shortName( authority ), shortName( localHost ) ) ) ) )
			return;
	}
	// A matching hostname denotes a local drive, not a Windows UNC share.
	uri.setHost( "" );
	auto path = uri.getFSPath();
	if ( path.empty() || path.find( '\0' ) != std::string::npos ||
		 FileSystem::isRelativePath( path ) )
		return;
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( path.size() < 3 || !String::isLetter( path[0] ) || path[1] != ':' ||
		 ( path[2] != '/' && path[2] != '\\' ) )
		return;
#endif
	mCurrentWorkingDirectory = std::move( path );
}

void TerminalEmulator::handleClipboardWrite( std::string_view sequence ) {
	if ( !mAllowOsc52ClipboardWrite )
		return;
	const auto separator = sequence.find( ';' );
	if ( separator == std::string_view::npos )
		return;
	const auto selector = sequence.substr( 0, separator );
	// Accept every xterm target (clipboard, primary, secondary, select and cut buffers 0-7), as
	// Ghostty does: eterm writes all of them to the system clipboard. Neovim, for example, sends
	// `s` for its "* register. Primary-selection integration and reads are not supported.
	for ( char target : selector ) {
		if ( std::string_view( "cpqs01234567" ).find( target ) == std::string_view::npos )
			return;
	}
	const auto encoded = sequence.substr( separator + 1 );
	constexpr size_t maxDecodedSize = 256 * 1024;
	constexpr size_t maxEncodedSize = ( ( maxDecodedSize + 2 ) / 3 ) * 4;
	if ( encoded == "?" || encoded.size() > maxEncodedSize )
		return;
	std::string decoded;
	const auto length = Base64::decode( encoded, decoded, Base64::DecodeMode::NoWhitespaceStrict );
	if ( length == static_cast<size_t>( -1 ) || length > maxDecodedSize ||
		 decoded.find( '\0' ) != std::string::npos )
		return;
	setClipboard( decoded.c_str() );
}

void TerminalEmulator::handleProgramStatus( std::string_view body ) {
	if ( body == "?" ) {
		ttyreply( ProgramStatusTracker::ProbeReply.data(), ProgramStatusTracker::ProbeReply.size(),
				  0 );
		return;
	}
	mProgramStatus.handleReport( body );
}

void TerminalEmulator::handleLegacyProgress( std::string_view body ) {
	if ( mProgramStatus.handleLegacyProgress( body ) )
		mLegacyProgressClock.restart();
}

void TerminalEmulator::publishProgramStatus() {
	if ( !mProgramStatus.hasPendingChange() )
		return;
	mProgramStatusPublishClock.restart();
	auto dpy = mDpy.lock();
	auto status = mProgramStatus.takeSnapshot();
	if ( dpy )
		dpy->onProgramStatusChange( std::move( status ) );
}

void TerminalEmulator::setProgramResumeToken( std::string token ) {
	mProgramResume =
		token.empty() ? nullptr : std::make_unique<ProgramResume>( std::move( token ) );
}

void TerminalEmulator::strhandle( void ) {
	char* p = NULL;
	int j, narg, par;

	mTerm.esc &= ~( ESC_STR_END | ESC_STR );
	if ( mStrescseq.discarded ) {
		// An oversized OSC 8 must not leave a previous hyperlink active.
		if ( mStrescseq.type == ']' && mStrescseq.len >= 2 && mStrescseq.buf[0] == '8' &&
			 mStrescseq.buf[1] == ';' )
			setActiveHyperlink( 0 );
		if ( mStrescseq.type == ']' && mStrescseq.len >= 2 && mStrescseq.buf[0] == '7' &&
			 mStrescseq.buf[1] == ';' ) {
			mCurrentWorkingDirectory.clear();
			mDirty = true;
		}
		return;
	}
	if ( mStrescseq.type == ']' && mStrescseq.len >= 2 && mStrescseq.buf[0] == '8' &&
		 mStrescseq.buf[1] == ';' ) {
		handleHyperlink( { mStrescseq.buf + 2, mStrescseq.len - 2 } );
		return;
	}
	if ( mStrescseq.type == ']' ) {
		const std::string_view sequence{ mStrescseq.buf, mStrescseq.len };
		if ( sequence.starts_with( ProgramResume::Prefix ) ) {
			if ( mProgramResume && mProcess && mProcess->pid() > 0 &&
				 mProgramResume->report( sequence.substr( ProgramResume::Prefix.size() ),
										 mProcess->pid() ) )
				mDirty = true;
			return;
		}
		if ( sequence.substr( 0, 2 ) == "7;" ) {
			handleWorkingDirectory( sequence.substr( 2 ) );
			return;
		}
		if ( sequence.substr( 0, 3 ) == "52;" ) {
			handleClipboardWrite( sequence.substr( 3 ) );
			return;
		}
		// Before strparse(), which overwrites the separators. These match whole prefixes, unlike
		// its atoi(): OSC 75010 is not OSC 7501, and other OSC 9 forms are not progress.
		if ( const auto body = ProgramStatusTracker::reportBody( sequence ) ) {
			handleProgramStatus( *body );
			return;
		}
		if ( const auto body = ProgramStatusTracker::legacyProgressBody( sequence ) ) {
			handleLegacyProgress( *body );
			return;
		}
	}
	if ( mStrescseq.type == '_' && mStrescseq.len > 0 && mStrescseq.buf[0] == 'G' ) {
		const std::string_view command{ mStrescseq.buf + 1, mStrescseq.len - 1 };
		if ( KittyUIScale::isQuery( command ) ) {
			const auto reply = KittyUIScale::reply( mHostUIScale );
			if ( !reply.empty() ) {
				ttyreply( reply.data(), reply.size(), 0, true );
				return;
			}
		}
		auto result = mKittyGraphics.handle( command, Vector2i( mTerm.c.x, mTerm.c.y ) );
		if ( !result.response.empty() )
			ttyreply( result.response.data(), result.response.size(), 0, true );
		if ( result.changed )
			mDirty = true;
		if ( result.cursorMovement != Vector2i::Zero )
			tmoveto( mTerm.c.x + result.cursorMovement.x, mTerm.c.y + result.cursorMovement.y );
		return;
	}
	strparse();
	par = ( narg = mStrescseq.narg ) ? atoi( mStrescseq.args[0] ) : 0;

	static constexpr unsigned int defaultfg = GLYPH_COLOR_DEFAULT_FG;
	static constexpr unsigned int defaultbg = GLYPH_COLOR_DEFAULT_BG;
	static constexpr unsigned int defaultcs = 256;
	const struct {
		int idx;
		const char* str;
	} osc_table[] = {
		{ defaultfg, "foreground" }, { defaultbg, "background" }, { defaultcs, "cursor" } };

	std::shared_ptr<ITerminalDisplay> dpy = mDpy.lock();

	if ( !dpy )
		return;

	switch ( mStrescseq.type ) {
		case ']': /* OSC -- Operating System Command */
			switch ( par ) {
				case 0:
					if ( narg > 1 ) {
						dpy->setTitle( mStrescseq.args[1] );
						dpy->setIconTitle( mStrescseq.args[1] );
						mTerm.title = mStrescseq.args[1];
					}
					return;
				case 1:
					if ( narg > 1 )
						dpy->setIconTitle( mStrescseq.args[1] );
					return;
				case 2:
					if ( narg > 1 ) {
						dpy->setTitle( mStrescseq.args[1] );
						mTerm.title = mStrescseq.args[1];
					}
					return;
				case 10: /* set dynamic VT100 text foreground color */
				case 11: /* set dynamic VT100 text background color */
				case 12: /* set dynamic text cursor color */
					if ( narg < 2 )
						break;
					p = mStrescseq.args[1];
					if ( ( j = par - 10 ) < 0 || j >= (int)LEN( osc_table ) )
						break; /* shouldn't be possible */

					if ( !strcmp( p, "?" ) ) {
						osc_color_response( par, osc_table[j].idx, 0 );
					} else if ( xsetcolorname( osc_table[j].idx, p ) ) {
						terminalDiagnostic( "erresc: invalid %s color: %s\n", osc_table[j].str, p );
					} else {
						tfulldirt();
					}
					return;
				case 4: { /* set or query palette colors */
					bool changed = false;
					for ( int arg = 1; arg + 1 < narg; arg += 2 ) {
						p = mStrescseq.args[arg + 1];
						if ( !String::fromString( j, std::string_view{ mStrescseq.args[arg] } ) ||
							 j < 0 ) {
							terminalDiagnostic( "erresc: invalid OSC 4 color index: %s\n",
												mStrescseq.args[arg] );
							continue;
						}
						if ( !strcmp( p, "?" ) ) {
							osc_color_response( j, j, 1 );
						} else if ( resetColor( j, p ) ) {
							terminalDiagnostic( "erresc: invalid color j=%d, p=%s\n", j, p );
						} else {
							changed = true;
						}
					}
					if ( changed )
						redraw();
					return;
				}
				case 104: { /* reset palette colors */
					if ( narg <= 1 ) {
						loadColors();
						tfulldirt();
						return;
					}
					bool changed = false;
					for ( int arg = 1; arg < narg; ++arg ) {
						if ( !String::fromString( j, std::string_view{ mStrescseq.args[arg] } ) ||
							 j < 0 ) {
							terminalDiagnostic( "erresc: invalid OSC 104 color index: %s\n",
												mStrescseq.args[arg] );
							continue;
						}
						if ( resetColor( j, nullptr ) ) {
							terminalDiagnostic( "erresc: palette color %d not found\n", j );
						} else {
							changed = true;
						}
					}
					if ( changed )
						tfulldirt();
					return;
				}
				case 110: /* reset dynamic VT100 text foreground color */
				case 111: /* reset dynamic VT100 text background color */
				case 112: /* reset dynamic text cursor color */
					if ( narg != 1 )
						break;
					if ( ( j = par - 110 ) < 0 || j >= (int)LEN( osc_table ) )
						break; /* shouldn't be possible */
					if ( resetColor( osc_table[j].idx, NULL ) ) {
						terminalDiagnostic( "erresc: %s color not found\n", osc_table[j].str );
					} else {
						tfulldirt();
					}
					return;
				case 7:
					mCurrentWorkingDirectory.clear();
					mDirty = true;
					return;
				case 8: /* Hyperlink: OSC 8 ; params ; URI ST */
					// Valid OSC 8 is handled before destructive generic argument splitting.
					setActiveHyperlink( 0 );
					return;
				case 133: {
					if ( narg > 1 ) {
						j = ( narg > 1 ) ? mStrescseq.args[1][0] : -1;
						if ( j == 'A' )
							mProgramStatus.onPromptStart();
						bool valid = false;
						switch ( j ) {
							case 'A': {
								mPromptState = PromptState::WaitingPrompt;
								valid = true;
								break;
							}
							case 'B': {
								mPromptState = PromptState::PromptEnded;
								valid = true;
								break;
							}
							case 'C': {
								mPromptState = PromptState::CommandExecuting;
								valid = true;
								break;
							}
							case 'D': {
								mPromptState = PromptState::CommandExecuted;
								valid = true;
								break;
							}
						}

						if ( valid && mPromptStateChangedCb ) {
							mPromptStateChangedCb( mPromptState,
												   narg > 2 ? std::string_view{ mStrescseq.args[2] }
															: "" );
						}
					}
					return;
				}
			}
			break;
		case 'k': /* old title set compatibility */ {
			if ( mStrescseq.args[0] ) {
				dpy->setTitle( mStrescseq.args[0] );
				mTerm.title = mStrescseq.args[0];
			}
			return;
		}
		case 'P': /* DCS -- Device Control String */
		case '_': /* APC -- Application Program Command */
		case '^': /* PM -- Privacy Message */
			return;
	}

	terminalDiagnostic( "erresc: unknown str " );
	strdump();
}

void TerminalEmulator::strparse( void ) {
	char* const begin = mStrescseq.buf;
	char* const end = begin + mStrescseq.len;

	mStrescseq.narg = 0;
	*end = '\0';

	if ( *begin == '\0' )
		return;

	/* Every argument ends at a ';' (the last one used is terminated too) or at the end of the
	 * string. memchr() keeps long payloads (OSC 52, unknown OSCs) off a per-byte loop. */
	char* separators[STR_ARG_SIZ];
	int count = 0;
	for ( char* p = begin; count < STR_ARG_SIZ; ) {
		char* separator = static_cast<char*>( memchr( p, ';', end - p ) );
		if ( !separator )
			break;
		separators[count++] = separator;
		p = separator + 1;
	}
	/* String sequences may carry embedded NUL bytes, and arguments stop at the first one. It
	 * only drops separators that follow it, so the scan ends at the last separator used. */
	if ( count > 0 ) {
		const char* nul =
			static_cast<const char*>( memchr( begin, '\0', separators[count - 1] - begin ) );
		while ( nul && count > 0 && separators[count - 1] > nul )
			--count;
	}

	mStrescseq.args[mStrescseq.narg++] = begin;
	for ( int i = 0; i < count; ++i ) {
		*separators[i] = '\0';
		if ( mStrescseq.narg < STR_ARG_SIZ )
			mStrescseq.args[mStrescseq.narg++] = separators[i] + 1;
	}
}

void TerminalEmulator::strdump( void ) {
	if ( !terminalDiagnosticsEnabled() )
		return;
	size_t i;
	uint c;

	fprintf( stderr, "ESC%c", mStrescseq.type );
	for ( i = 0; i < mStrescseq.len; i++ ) {
		c = mStrescseq.buf[i] & 0xff;
		if ( c == '\0' ) {
			putc( '\n', stderr );
			return;
		} else if ( isprint( c ) ) {
			putc( c, stderr );
		} else if ( c == '\n' ) {
			fprintf( stderr, "(\\n)" );
		} else if ( c == '\r' ) {
			fprintf( stderr, "(\\r)" );
		} else if ( c == 0x1b ) {
			fprintf( stderr, "(\\e)" );
		} else {
			fprintf( stderr, "(%02x)", c );
		}
	}
	fprintf( stderr, "ESC\\\n" );
}

void TerminalEmulator::strreset( void ) {
	char* buffer = mStrescseq.buf;
	size_t capacity = mStrescseq.siz;
	/* Large enough to keep the buffer a 128 KiB kitty graphics chunk grows (doubling) to, so a
	 * stream of chunks does not shrink and regrow it every time. */
	constexpr size_t MaxRetainedStringCapacity = 256 * 1024;
	if ( !buffer || capacity > MaxRetainedStringCapacity ) {
		buffer = (char*)xrealloc( buffer, STR_BUF_SIZ );
		capacity = STR_BUF_SIZ;
	}
	mStrescseq = STREscape{};
	mStrescseq.buf = buffer;
	mStrescseq.siz = capacity;
}

void TerminalEmulator::strappend( const char* data, size_t len ) {
	if ( mStrescseq.discarded )
		return;

	const bool kittyGraphics =
		mStrescseq.type == '_' && mStrescseq.len > 0 && mStrescseq.buf[0] == 'G';
	const size_t sequenceLimit =
		kittyGraphics ? MAX_KITTY_GRAPHICS_APC_SIZE : MAX_GENERIC_STRING_SEQUENCE_SIZE;
	/* strparse() needs room for a NUL terminator, so at most sequenceLimit - 1 bytes are kept.
	 * An oversized string keeps the prefix that fits: strhandle() still inspects the leading
	 * "8;" / "7;" of a discarded OSC. */
	const size_t room = sequenceLimit - 1 - mStrescseq.len;
	if ( len > room ) {
		len = room;
		mStrescseq.discarded = true;
	}
	if ( len == 0 )
		return;

	const size_t required = mStrescseq.len + len + 1;
	if ( required > mStrescseq.siz ) {
		size_t newSize = mStrescseq.siz;
		while ( newSize < required )
			newSize = eemin( newSize * 2, sequenceLimit );
		mStrescseq.siz = newSize;
		mStrescseq.buf = (char*)xrealloc( mStrescseq.buf, mStrescseq.siz );
	}

	memcpy( &mStrescseq.buf[mStrescseq.len], data, len );
	mStrescseq.len += len;
	// Checked after appending: only then does a chunk's first bytes identify the sequence.
	if ( mStrescseq.type == ']' ) {
		const std::string_view sequence{ mStrescseq.buf, mStrescseq.len };
		if ( ProgramStatusTracker::isOversized( sequence ) ||
			 ( sequence.size() > ProgramResume::MaxBodySize + ProgramResume::Prefix.size() &&
			   sequence.starts_with( ProgramResume::Prefix ) ) )
			mStrescseq.discarded = true;
	}
}

void TerminalEmulator::sendbreak( const TerminalArg* ) {
	// TODO: Do something about this
	// if (tcsendbreak(cmdfd, 0))
	//     perror("Error sending break");
}

void TerminalEmulator::tprinter( const char* /*s*/, size_t /*len*/ ) {
	// TODO: Do something about this
	// if (iofd != -1 && xwrite(iofd, s, len) < 0)
	// {
	//     perror("Error writing to output file");
	//     close(iofd);
	//     iofd = -1;
	// }
}

void TerminalEmulator::toggleprinter( const TerminalArg* ) {
	mTerm.mode ^= MODE_PRINT;
}

void TerminalEmulator::printscreen( const TerminalArg* ) {
	tdump();
}

void TerminalEmulator::printsel( const TerminalArg* ) {
	tdumpsel();
}

void TerminalEmulator::tdumpsel( void ) {
	const std::string selection = getSelection();
	if ( !selection.empty() )
		tprinter( selection.data(), selection.size() );
}

void TerminalEmulator::tdumpline( int n ) {
	char buf[UTF_SIZ];
	TerminalGlyph *bp, *end;

	bp = &mTerm.line[n][0];
	end = &bp[MIN( tlinelen( n ), mTerm.col ) - 1];
	if ( bp != end || bp->u != ' ' ) {
		for ( ; bp <= end; ++bp ) {
			visitGlyphCodepoints(
				*bp, [&]( Rune codepoint ) { tprinter( buf, utf8encode( codepoint, buf ) ); } );
		}
	}
	tprinter( "\n", 1 );
}

void TerminalEmulator::tdump( void ) {
	int i;

	for ( i = 0; i < mTerm.row; ++i )
		tdumpline( i );
}

void TerminalEmulator::tputtab( int n ) {
	int x = mTerm.c.x;

	if ( n > 0 ) {
		while ( x < mTerm.col && n-- )
			for ( ++x; x < mTerm.col && !mTerm.tabs[x]; ++x )
				/* nothing */;
	} else if ( n < 0 ) {
		while ( x > 0 && n++ )
			for ( --x; x > 0 && !mTerm.tabs[x]; --x )
				/* nothing */;
	}
	mTerm.c.x = LIMIT( x, 0, mTerm.col - 1 );
}

void TerminalEmulator::tdefutf8( char ascii ) {
	if ( ascii == 'G' )
		mTerm.mode |= MODE_UTF8;
	else if ( ascii == '@' )
		mTerm.mode &= ~MODE_UTF8;
}

void TerminalEmulator::tdeftran( char ascii ) {
	static char cs[] = "0B";
	static int vcs[] = { CS_GRAPHIC0, CS_USA };
	char* p;

	if ( ( p = strchr( cs, ascii ) ) == NULL ) {
		terminalDiagnostic( "esc unhandled charset: ESC ( %c\n", ascii );
	} else {
		mTerm.trantbl[mTerm.icharset] = vcs[p - cs];
	}
}

void TerminalEmulator::tdectest( char c ) {
	int x, y;

	if ( c == '8' ) { /* DEC screen alignment test. */
		for ( x = 0; x < mTerm.col; ++x ) {
			for ( y = 0; y < mTerm.row; ++y )
				tsetchar( 'E', x, y );
		}
	}
}

void TerminalEmulator::tstrsequence( uchar c ) {
	switch ( c ) {
		case 0x90: /* DCS -- Device Control String */
			c = 'P';
			break;
		case 0x9f: /* APC -- Application Program Command */
			c = '_';
			break;
		case 0x9e: /* PM -- Privacy Message */
			c = '^';
			break;
		case 0x9d: /* OSC -- Operating System Command */
			c = ']';
			break;
	}
	strreset();
	mStrescseq.type = c;
	mTerm.esc |= ESC_STR;
}

void TerminalEmulator::tcontrolcode( uchar ascii ) {
	switch ( ascii ) {
		case '\t': /* HT */
			tputtab( 1 );
			return;
		case '\b': /* BS */
			tmoveto( mTerm.c.x - 1, mTerm.c.y );
			return;
		case '\r': /* CR */
			tmoveto( 0, mTerm.c.y );
			return;
		case '\f': /* LF */
		case '\v': /* VT */
		case '\n': /* LF */
			/* go to first col if the mode is set */
			tnewline( IS_SET( MODE_CRLF ) );
			return;
		case '\a': /* BEL */
			if ( mTerm.esc & ESC_STR_END ) {
				/* backwards compatibility to xterm */
				strhandle();
			} else {
				auto dpy = mDpy.lock();
				if ( dpy )
					dpy->bell();
			}
			break;
		case '\033': /* ESC */
			csireset();
			mTerm.esc &= ~( ESC_CSI | ESC_ALTCHARSET | ESC_TEST );
			mTerm.esc |= ESC_START;
			return;
		case '\016': /* SO (LS1 -- Locking shift 1) */
		case '\017': /* SI (LS0 -- Locking shift 0) */
			mTerm.charset = 1 - ( ascii - '\016' );
			return;
		case '\032': /* SUB */
			tsetchar( '?', mTerm.c.x, mTerm.c.y );
			/* FALLTHROUGH */
		case '\030': /* CAN */
			csireset();
			break;
		case '\005': /* ENQ (IGNORED) */
		case '\000': /* NUL (IGNORED) */
		case '\021': /* XON (IGNORED) */
		case '\023': /* XOFF (IGNORED) */
		case 0177:	 /* DEL (IGNORED) */
			return;
		case 0x80: /* TODO: PAD */
		case 0x81: /* TODO: HOP */
		case 0x82: /* TODO: BPH */
		case 0x83: /* TODO: NBH */
		case 0x84: /* TODO: IND */
			break;
		case 0x85:		   /* NEL -- Next line */
			tnewline( 1 ); /* always go to first col */
			break;
		case 0x86: /* TODO: SSA */
		case 0x87: /* TODO: ESA */
			break;
		case 0x88: /* HTS -- Horizontal tab stop */
			mTerm.tabs[mTerm.c.x] = 1;
			break;
		case 0x89: /* TODO: HTJ */
		case 0x8a: /* TODO: VTS */
		case 0x8b: /* TODO: PLD */
		case 0x8c: /* TODO: PLU */
		case 0x8d: /* TODO: RI */
		case 0x8e: /* TODO: SS2 */
		case 0x8f: /* TODO: SS3 */
		case 0x91: /* TODO: PU1 */
		case 0x92: /* TODO: PU2 */
		case 0x93: /* TODO: STS */
		case 0x94: /* TODO: CCH */
		case 0x95: /* TODO: MW */
		case 0x96: /* TODO: SPA */
		case 0x97: /* TODO: EPA */
		case 0x98: /* TODO: SOS */
		case 0x99: /* TODO: SGCI */
			break;
		case 0x9a: /* DECID -- Identify Terminal */
			ttyreply( vtiden, strlen( vtiden ), 0 );
			break;
		case 0x9b: /* TODO: CSI */
			break;
		case 0x9c: /* ST -- String Terminator */
			if ( mTerm.esc & ESC_STR_END )
				strhandle();
			break;
		case 0x90: /* DCS -- Device Control String */
		case 0x9d: /* OSC -- Operating System Command */
		case 0x9e: /* PM -- Privacy Message */
		case 0x9f: /* APC -- Application Program Command */
			tstrsequence( ascii );
			return;
	}
	/* only CAN, SUB, \a and C1 chars interrupt a sequence */
	mTerm.esc &= ~( ESC_STR_END | ESC_STR );
}

/*
 * returns 1 when the sequence is finished and it hasn't to read
 * more characters for this sequence, otherwise 0
 */
int TerminalEmulator::eschandle( uchar ascii ) {
	switch ( ascii ) {
		case '[':
			mTerm.esc |= ESC_CSI;
			return 0;
		case '#':
			mTerm.esc |= ESC_TEST;
			return 0;
		case '%':
			mTerm.esc |= ESC_UTF8;
			return 0;
		case 'P': /* DCS -- Device Control String */
		case '_': /* APC -- Application Program Command */
		case '^': /* PM -- Privacy Message */
		case ']': /* OSC -- Operating System Command */
		case 'k': /* old title set compatibility */
			tstrsequence( ascii );
			return 0;
		case 'n': /* LS2 -- Locking shift 2 */
		case 'o': /* LS3 -- Locking shift 3 */
			mTerm.charset = 2 + ( ascii - 'n' );
			break;
		case '(': /* GZD4 -- set primary charset G0 */
		case ')': /* G1D4 -- set secondary charset G1 */
		case '*': /* G2D4 -- set tertiary charset G2 */
		case '+': /* G3D4 -- set quaternary charset G3 */
			mTerm.icharset = ascii - '(';
			mTerm.esc |= ESC_ALTCHARSET;
			return 0;
		case 'D': /* IND -- Linefeed */
			if ( mTerm.c.y == mTerm.bot ) {
				tscrollup( mTerm.top, 1, 1 );
			} else {
				tmoveto( mTerm.c.x, mTerm.c.y + 1 );
			}
			break;
		case 'E':		   /* NEL -- Next line */
			tnewline( 1 ); /* always go to first col */
			break;
		case 'H': /* HTS -- Horizontal tab stop */
			mTerm.tabs[mTerm.c.x] = 1;
			break;
		case 'M': /* RI -- Reverse index */
			if ( mTerm.c.y == mTerm.top ) {
				tscrolldown( mTerm.top, 1 );
			} else {
				tmoveto( mTerm.c.x, mTerm.c.y - 1 );
			}
			break;
		case 'Z': /* DECID -- Identify Terminal */
			ttyreply( vtiden, strlen( vtiden ), 0 );
			break;
		case 'c': /* RIS -- Reset to initial state */
			mKittyGraphics.reset();
			mProgramStatus.reset();
			treset();
			resettitle();
			loadColors();
			break;
		case '=': /* DECPAM -- Application keypad */
			xsetmode( 1, MODE_APPKEYPAD );
			break;
		case '>': /* DECPNM -- Normal keypad */
			xsetmode( 0, MODE_APPKEYPAD );
			break;
		case '7': /* DECSC -- Save Cursor */
			tcursor( CURSOR_SAVE );
			break;
		case '8': /* DECRC -- Restore Cursor */
			tcursor( CURSOR_LOAD );
			break;
		case '\\': /* ST -- String Terminator */
			if ( mTerm.esc & ESC_STR_END )
				strhandle();
			break;
		default:
			terminalDiagnostic( "erresc: unknown sequence ESC 0x%02X '%c'\n", (uchar)ascii,
								isprint( ascii ) ? ascii : '.' );
			break;
	}
	return 1;
}

static const unsigned char table[] = {
#include "nonspacing.hpp"
};

static const unsigned char wtable[] = {
#include "wide.hpp"
};

/* emoji, when given, reports is_emoji( wc ); emoji are always 2 columns wide. */
/* Named apart from libc's wcwidth(): some C libraries (FreeBSD) define that as a one-argument
 * function-like macro. */
static int codepointWidth( Rune wc, bool* emoji = nullptr ) {
	if ( wc < 0xffU )
		return ( ( wc + 1 ) & 0x7f ) >= 0x21 ? 1 : wc ? -1 : 0;

	if ( is_emoji( wc ) ) {
		if ( emoji )
			*emoji = true;
		return 2;
	}

	if ( ( wc & 0xfffeffffU ) < 0xfffe ) {
		if ( ( table[table[wc >> 8] * 32 + ( ( wc & 255 ) >> 3 )] >> ( wc & 7 ) ) & 1 )
			return 0;
		if ( ( wtable[wtable[wc >> 8] * 32 + ( ( wc & 255 ) >> 3 )] >> ( wc & 7 ) ) & 1 )
			return 2;
		return 1;
	}

	if ( ( wc & 0xfffe ) == 0xfffe )
		return -1;
	if ( wc - 0x20000U < 0x20000 )
		return 2;
	if ( wc == 0xe0001 || wc - 0xe0020U < 0x5f || wc - 0xe0100 < 0xef )
		return 0;

	return 1;
}

int TerminalEmulator::tattachColumn() const {
	/* The previous character is under the cursor with a pending wrap, otherwise to its left; a
	 * wide character's dummy half points at its first half. */
	int x = mTerm.c.x - ( ( mTerm.c.state & CURSOR_WRAPNEXT ) ? 0 : 1 );
	if ( x > 0 && ( TLINE( mTerm.c.y )[x].mode & ATTR_WDUMMY ) )
		--x;
	return x;
}

size_t TerminalEmulator::tclusterCodepoints( const TerminalGlyph& glyph,
											 char32_t* codepoints ) const {
	size_t count = 0;
	visitGlyphCodepoints( glyph, [&]( Rune codepoint ) {
		if ( count < MaxClusterCodepoints )
			codepoints[count++] = static_cast<char32_t>( codepoint );
	} );
	return count;
}

bool TerminalEmulator::isClusterBoundary( const TerminalGlyph& cluster, char32_t next ) const {
	char32_t codepoints[MaxClusterCodepoints + 1];
	const size_t count = tclusterCodepoints( cluster, codepoints );
	if ( count == 0 )
		return false;
	codepoints[count] = next;
	return String::isGraphemeBoundary( String::View( codepoints, count + 1 ), count );
}

void TerminalEmulator::tsetcluster( int x, int y, uint32_t id ) {
	/* Box drawing is drawn per codepoint; a cluster is drawn by the font. */
	TLINE( y )[x].u = GLYPH_CLUSTER_BASE + id;
	TLINE( y )[x].mode &= ~ATTR_BOXDRAW;
	mTerm.dirty[y] = 1;
	mDirty = true;
}

void TerminalEmulator::tattachZeroWidth( const char32_t* added, size_t addedCount ) {
	/* Without mode 2027, Ghostty's rules: zero-width codepoints attach to the previous character
	 * without boundary rules or width changes; emoji variation selectors attach only when the
	 * character's base is a pictograph and are ignored otherwise; with nothing to attach to they
	 * are dropped. With mode 2027 the caller restricts the burst to zero-width Extend codepoints
	 * other than VS15/VS16: after the first boundary check, GB9 joins the whole burst without
	 * changing width. A burst is interned once, without allocating its intermediate prefixes. */
	const int x = tattachColumn();
	const int y = mTerm.c.y;
	if ( x < 0 )
		return;
	const TerminalGlyph& glyph = TLINE( y )[x];
	if ( glyph.u == 0 || glyph.u == KittyGraphicsPlaceholder )
		return;
	char32_t codepoints[MaxClusterCodepoints];
	size_t count = tclusterCodepoints( glyph, codepoints );
	if ( count == 0 || count == MaxClusterCodepoints )
		return;
	const size_t baseCount = count;
	if ( IS_SET( MODE_GRAPHEME ) && addedCount > 0 ) {
		codepoints[count] = added[0];
		/* GB4 takes precedence over GB9: e.g. a rendered soft hyphen is a Control, so all
		 * following Extend codepoints are dropped instead of attaching to it. */
		if ( String::isGraphemeBoundary( String::View( codepoints, count + 1 ), count ) )
			return;
	}
	for ( size_t i = 0; i < addedCount && count < MaxClusterCodepoints; ++i ) {
		const char32_t codepoint = added[i];
		if ( ( codepoint == 0xFE0F || codepoint == 0xFE0E ) &&
			 !String::isExtendedPictographic( codepoints[0] ) )
			continue;
		codepoints[count++] = codepoint;
	}
	if ( count == baseCount )
		return;
	const uint32_t id = internCluster( std::u32string_view( codepoints, count ) );
	if ( id == 0 )
		return; /* Registry full: keep the cluster as it was. */
	if ( hasSelection() && selected( x, y ) )
		selclear();
	tsetcluster( x, y, id );
}

bool TerminalEmulator::tattach( Rune u, int width ) {
	if ( !IS_SET( MODE_GRAPHEME ) ) {
		const char32_t codepoint = static_cast<char32_t>( u );
		tattachZeroWidth( &codepoint, 1 );
		return true;
	}
	/* With mode 2027, Ghostty's rules: a codepoint above U+00FF joins the previous cluster when
	 * UAX #29 finds no boundary, and may widen or narrow it; a zero-width codepoint at a boundary
	 * is dropped. */
	int x = tattachColumn();
	int y = mTerm.c.y;
	if ( x < 0 )
		return width == 0;
	Line line = TLINE( y );
	if ( line[x].u == 0 || line[x].u == KittyGraphicsPlaceholder )
		return width == 0;

	char32_t codepoints[MaxClusterCodepoints + 1];
	const size_t count = tclusterCodepoints( line[x], codepoints );
	if ( count == 0 )
		return true;
	const char32_t previous = codepoints[count - 1];
	codepoints[count] = static_cast<char32_t>( u );

	enum class WidthEffect { None, Wide, Narrow } effect = WidthEffect::None;
	if ( u == 0xFE0F || u == 0xFE0E ) {
		/* A variation selector without a valid base is ignored, not stored. */
		if ( !String::hasEmojiProperty( previous ) )
			return true;
		effect = u == 0xFE0F ? WidthEffect::Wide : WidthEffect::Narrow;
	} else {
		if ( String::isGraphemeBoundary( String::View( codepoints, count + 1 ), count ) )
			return width == 0;
		/* A codepoint that has width of its own makes the whole cluster wide. */
		if ( width > 0 )
			effect = WidthEffect::Wide;
	}
	/* Only extensions of a full cluster are dropped; a codepoint that starts a new cluster was
	 * printed above. */
	if ( count == MaxClusterCodepoints )
		return true;

	const uint32_t id = internCluster( std::u32string_view( codepoints, count + 1 ) );
	if ( id == 0 )
		return true; /* Registry full: keep the cluster as it was. */
	if ( hasSelection() && selected( x, y ) )
		selclear();

	const int columns = mTerm.col;
	if ( effect == WidthEffect::Wide && !( line[x].mode & ATTR_WIDE ) ) {
		if ( x + 1 >= columns ) {
			/* No second column: like a wide character at the last column, the cluster moves to
			 * the next row, leaving a blank. */
			if ( !IS_SET( MODE_WRAP ) || columns < 2 )
				return true;
			const TerminalGlyph moved = line[x];
			line[x].u = ' ';
			line[x].mode =
				( line[x].mode & ~( ATTR_EMOJI | ATTR_BOXDRAW ) ) | ATTR_WRAP | ATTR_WRAP_PADDING;
			mTerm.dirty[y] = 1;
			tnewline( 1 );
			x = 0;
			y = mTerm.c.y;
			line = TLINE( y );
			if ( line[0].u == KittyGraphicsPlaceholder )
				mKittyPlaceholderMetadata.erase( &line[0] );
			line[0] = moved;
		}
		/* The new dummy half overwrites the next cell; repair a wide character it splits. */
		TerminalGlyph& dummy = line[x + 1];
		if ( ( dummy.mode & ATTR_WIDE ) && x + 2 < columns ) {
			line[x + 2].u = ' ';
			line[x + 2].mode &= ~( ATTR_WDUMMY | GLYPH_LINK_MASK );
		}
		if ( dummy.u == KittyGraphicsPlaceholder )
			mKittyPlaceholderMetadata.erase( &dummy );
		line[x].mode |= ATTR_WIDE;
		dummy.u = '\0';
		dummy.mode = ATTR_WDUMMY;
		setGlyphLinkId( dummy, glyphLinkId( line[x] ) );
		if ( x + 2 < columns ) {
			tmoveto( x + 2, y );
		} else {
			tmoveto( x + 1, y );
			mTerm.c.state |= CURSOR_WRAPNEXT;
		}
	} else if ( effect == WidthEffect::Narrow && ( line[x].mode & ATTR_WIDE ) ) {
		line[x].mode &= ~( ATTR_WIDE | ATTR_EMOJI );
		if ( x + 1 < columns ) {
			line[x + 1].u = ' ';
			line[x + 1].mode &= ~( ATTR_WDUMMY | GLYPH_LINK_MASK );
		}
		tmoveto( eemin( x + 1, columns - 1 ), y );
	}
	if ( effect == WidthEffect::Wide && u == 0xFE0F )
		line[x].mode |= ATTR_EMOJI;
	tsetcluster( x, y, id );
	return true;
}

void TerminalEmulator::tputc( Rune u ) {
	char c[UTF_SIZ];
	int control;
	int width = 1;
	size_t len;
	TerminalGlyph* gp;

	control = ISCONTROL( u );
	if ( u < 127 || !IS_SET( MODE_UTF8 ) ) {
		c[0] = u;
		width = (int)( len = 1 );
	} else {
		len = utf8encode( u, c );
		if ( !control && ( width = codepointWidth( u ) ) < 0 ) {
			if ( width == -1 ) {
				width = 0;
			} else {
				width = 1;
			}
		}
	}

	if ( IS_SET( MODE_PRINT ) )
		tprinter( c, len );

	/*
	 * STR sequence must be checked before anything else
	 * because it uses all following characters until it
	 * receives a ESC, a SUB, a ST or any other C1 control
	 * character.
	 */
	if ( mTerm.esc & ESC_STR ) {
		if ( u == '\a' || u == 030 || u == 032 || u == 033 || ISCONTROLC1( u ) ) {
			mTerm.esc &= ~( ESC_START | ESC_STR );
			mTerm.esc |= ESC_STR_END;
			goto check_control_code;
		}

		strappend( c, len );
		return;
	}

check_control_code:
	/*
	 * Actions of control codes must be performed as soon they arrive
	 * because they can be embedded inside a control sequence, and
	 * they must not cause conflicts with sequences.
	 */
	if ( control ) {
		tcontrolcode( u );
		/*
		 * control codes are not shown ever
		 */
		if ( !mTerm.esc )
			mTerm.lastc = 0;
		return;
	} else if ( mTerm.esc & ESC_START ) {
		if ( mTerm.esc & ESC_CSI ) {
			mCsiescseq.buf[mCsiescseq.len++] = u;
			if ( BETWEEN( u, 0x40, 0x7E ) || mCsiescseq.len >= sizeof( mCsiescseq.buf ) - 1 ) {
				mTerm.esc = 0;
				csiparse();
				csihandle();
			}
			return;
		} else if ( mTerm.esc & ESC_UTF8 ) {
			tdefutf8( u );
		} else if ( mTerm.esc & ESC_ALTCHARSET ) {
			tdeftran( u );
		} else if ( mTerm.esc & ESC_TEST ) {
			tdectest( u );
		} else {
			if ( !eschandle( u ) )
				return;
			/* sequence already finished */
		}
		mTerm.esc = 0;
		/*
		 * All characters which form part of a sequence are not
		 * printed
		 */
		return;
	}
	if ( mKittyPlaceholderCell.x >= 0 ) {
		const int diacritic = kittyDiacriticIndex( u );
		if ( diacritic >= 0 ) {
			auto* placeholder = &mTerm.line[mKittyPlaceholderCell.y][mKittyPlaceholderCell.x];
			auto metadata = mKittyPlaceholderMetadata.find( placeholder );
			if ( metadata == mKittyPlaceholderMetadata.end() ) {
				mKittyPlaceholderCell = Vector2i( -1, -1 );
				return;
			}
			switch ( metadata->second.diacriticCount++ ) {
				case 0:
					metadata->second.row = static_cast<Uint16>( diacritic );
					break;
				case 1:
					metadata->second.column = static_cast<Uint16>( diacritic );
					break;
				case 2:
					if ( diacritic <= 255 )
						metadata->second.imageIdMsb = static_cast<Uint8>( diacritic );
					break;
				default:
					break;
			}
			mTerm.dirty[mKittyPlaceholderCell.y] = 1;
			mDirty = true;
			return;
		}
		mKittyPlaceholderCell = Vector2i( -1, -1 );
	}
	if ( ( width == 0 || ( IS_SET( MODE_GRAPHEME ) && u > 0xFF ) ) && tattach( u, width ) )
		return;
	if ( selected( mTerm.c.x, mTerm.c.y ) )
		selclear();

	gp = &mTerm.line[mTerm.c.y][mTerm.c.x];
	if ( IS_SET( MODE_WRAP ) && ( mTerm.c.state & CURSOR_WRAPNEXT ) ) {
		gp->mode |= ATTR_WRAP;
		mTerm.dirty[mTerm.c.y] = 1;
		tnewline( 1 );
		gp = &mTerm.line[mTerm.c.y][mTerm.c.x];
	}

	if ( IS_SET( MODE_INSERT ) && mTerm.c.x + width < mTerm.col )
		memmove( gp + width, gp, ( mTerm.col - mTerm.c.x - width ) * sizeof( TerminalGlyph ) );

	if ( mTerm.c.x + width > mTerm.col ) {
		auto& last = mTerm.line[mTerm.c.y][mTerm.col - 1];
		last.mode |= ATTR_WRAP;
		if ( isWrapPaddingCandidate( last ) )
			last.mode |= ATTR_WRAP_PADDING;
		mTerm.dirty[mTerm.c.y] = 1;
		tnewline( 1 );
		gp = &mTerm.line[mTerm.c.y][mTerm.c.x];
	}

	tsetchar( u, mTerm.c.x, mTerm.c.y );
	if ( u == KittyGraphicsPlaceholder ) {
		mKittyPlaceholderCell = Vector2i( mTerm.c.x, mTerm.c.y );
		const Uint32 placementId = IS_TRUECOL( mKittyUnderlineColor )
									   ? mKittyUnderlineColor & 0xFFFFFF
								   : mKittyUnderlineColor <= 255 ? mKittyUnderlineColor
																 : 0;
		mKittyPlaceholderMetadata[&mTerm.line[mTerm.c.y][mTerm.c.x]] =
			KittyPlaceholderMetadata{ placementId };
	}
	mTerm.lastc = u;

	if ( width == 2 ) {
		gp->mode |= ATTR_WIDE;
		if ( mTerm.c.x + 1 < mTerm.col ) {
			gp[1].u = '\0';
			gp[1].mode = ATTR_WDUMMY;
			setGlyphLinkId( gp[1], mActiveHyperlinkId );
		}
		if ( is_emoji( u ) ) {
			gp->mode |= ATTR_EMOJI;
		}
	}

	if ( mTerm.c.x + width < mTerm.col ) {
		tmoveto( mTerm.c.x + width, mTerm.c.y );
	} else {
		mTerm.c.state |= CURSOR_WRAPNEXT;
	}
}

bool TerminalEmulator::canPutPrintable() const {
	/* The excluded modes change what a printable character does to the line. */
	return !mTerm.esc && IS_SET( MODE_WRAP ) && !IS_SET( MODE_INSERT ) && !IS_SET( MODE_PRINT ) &&
		   mTerm.trantbl[mTerm.charset] != CS_GRAPHIC0;
}

namespace {

/* The cell properties tputc() derives per character: its width (codepointWidth() with negative
 * widths mapped as tputc() does, so 0, 1 or 2) and the emoji / box-drawing flags. */
struct GlyphProperties {
	static constexpr uint8_t WidthMask = 3;
	static constexpr uint8_t Emoji = 4;
	static constexpr uint8_t BoxDraw = 8;
	/* UAX #29 classes that only mode 2027 consults. Joins: may extend whatever precedes it
	 * (Extend, ZWJ, SpacingMark, Regional_Indicator, Hangul V and T). Attracts: may be extended
	 * by an otherwise ordinary codepoint (Prepend, ZWJ before an emoji, Hangul L). Any other pair
	 * is a grapheme boundary, so runs never need the full rules. */
	static constexpr uint8_t Joins = 16;
	static constexpr uint8_t Attracts = 32;
	/* Width 0: attaches to the previous cell instead of taking one (tattach()). */
	static constexpr uint8_t ZeroWidth = 64;
	/* A zero-width Extend that can join a mode-2027 burst without changing cell width. */
	static constexpr uint8_t PlainExtend = 128;

	static uint8_t compute( Rune u ) {
		bool emoji = false;
		int width = codepointWidth( u, &emoji );
		if ( width < 0 )
			width = width == -1 ? 0 : 1;
		uint8_t properties = static_cast<uint8_t>( width );
		if ( width == 0 )
			properties |= ZeroWidth;
		if ( width == 2 && emoji )
			properties |= Emoji;
		if ( isboxdraw( u ) )
			properties |= BoxDraw;
		using Break = String::GraphemeBreakProperty;
		switch ( String::graphemeBreakProperty( static_cast<String::StringBaseType>( u ) ) ) {
			case Break::Extend:
				properties |= Joins;
				if ( width == 0 && u != 0xFE0E && u != 0xFE0F )
					properties |= PlainExtend;
				break;
			case Break::SpacingMark:
			case Break::RegionalIndicator:
			case Break::V:
			case Break::T:
				properties |= Joins;
				break;
			case Break::ZWJ:
				properties |= Joins | Attracts;
				break;
			case Break::Prepend:
			case Break::L:
				properties |= Attracts;
				break;
			default:
				break;
		}
		return properties;
	}

	static uint8_t of( Rune u ) { return u < 0x10000 ? bmp()[u] : compute( u ); }

	/* Every BMP codepoint, where nearly all non-ASCII terminal text lives: one load instead of
	 * codepointWidth(), is_emoji() and isboxdraw() per character. Built on first use (65536
	 * compute() calls, well under a millisecond) so startup and ASCII-only sessions never pay for
	 * it; the function-local static makes that thread-safe across terminal workers. */
	static const uint8_t* bmp() {
		static const std::unique_ptr<uint8_t[]> table = [] {
			auto properties = std::make_unique<uint8_t[]>( 0x10000 );
			for ( Rune u = 0; u < 0x10000; ++u )
				properties[u] = compute( u );
			return properties;
		}();
		return table.get();
	}
};

/* Decoded text for TerminalEmulator::tputrun(): printable codepoints with their GlyphProperties,
 * from which the width tputc() uses (0, 1 or 2) and the mode bits it adds to the cell follow.
 * Left uninitialized; decodeUnicodeRun() fills it. */
struct UnicodeRun {
	static constexpr bool Narrow = false;
	// A 10 KiB stack buffer amortizes conversion/run setup on sustained Unicode output.
	static constexpr int Capacity = 2048;
	char32_t codepoints[Capacity];
	uint8_t properties[Capacity];

	Rune codepoint( int i ) const { return codepoints[i]; }

	int width( int i ) const { return properties[i] & GlyphProperties::WidthMask; }

	uint32_t mode( int i ) const {
		const uint8_t glyph = properties[i];
		// Width is 0, 1 or 2, and compute() only marks wide glyphs as emoji.
		static_assert( ( 2 << 8 ) == ATTR_WIDE &&
					   ( GlyphProperties::BoxDraw << 8 ) == ATTR_BOXDRAW &&
					   ( GlyphProperties::Emoji << 10 ) == ATTR_EMOJI );
		return ( ( glyph & ( 2 | GlyphProperties::BoxDraw ) ) << 8 ) |
			   ( ( glyph & GlyphProperties::Emoji ) << 10 );
	}
};

} // namespace

/* Shared by the run decoders; with two callers compilers stop inlining it, which cost the CJK run
 * decoder ~14%. */
#if defined( __GNUC__ ) || defined( __clang__ )
#define ETERM_ALWAYS_INLINE inline __attribute__( ( always_inline ) )
#define ETERM_NOINLINE __attribute__( ( noinline ) )
#elif defined( _MSC_VER )
#define ETERM_ALWAYS_INLINE __forceinline
#define ETERM_NOINLINE __declspec( noinline )
#else
#define ETERM_ALWAYS_INLINE inline
#define ETERM_NOINLINE
#endif

/* Decodes one well-formed multi-byte UTF-8 sequence at bytes[offset] as utf8decode() accepts it
 * (no overlongs, surrogates or values above U+10FFFF). Returns its size, or 0 when it is malformed
 * or incomplete before end. */
static ETERM_ALWAYS_INLINE int decodeUtf8Codepoint( const unsigned char* bytes, int offset, int end,
													Rune& u ) {
	const auto continuation = [bytes]( int at ) { return ( bytes[at] & 0xC0 ) == 0x80; };
	const unsigned char lead = bytes[offset];
	if ( lead < 0xC2 ) {
		return 0;
	} else if ( lead < 0xE0 ) {
		if ( offset + 1 >= end || !continuation( offset + 1 ) )
			return 0;
		u = ( ( lead & 0x1F ) << 6 ) | ( bytes[offset + 1] & 0x3F );
		return 2;
	} else if ( lead < 0xF0 ) {
		if ( offset + 2 >= end || !continuation( offset + 1 ) || !continuation( offset + 2 ) )
			return 0;
		u = ( ( lead & 0x0F ) << 12 ) | ( ( bytes[offset + 1] & 0x3F ) << 6 ) |
			( bytes[offset + 2] & 0x3F );
		return u < 0x800 || BETWEEN( u, 0xD800, 0xDFFF ) ? 0 : 3;
	} else if ( lead < 0xF5 ) {
		if ( offset + 3 >= end || !continuation( offset + 1 ) || !continuation( offset + 2 ) ||
			 !continuation( offset + 3 ) )
			return 0;
		u = ( ( lead & 0x07 ) << 18 ) | ( ( bytes[offset + 1] & 0x3F ) << 12 ) |
			( ( bytes[offset + 2] & 0x3F ) << 6 ) | ( bytes[offset + 3] & 0x3F );
		return BETWEEN( u, 0x10000, 0x10FFFF ) ? 4 : 0;
	}
	return 0;
}

/* Decodes the zero-width codepoints at [begin, end) (at most capacity) that tattachZeroWidth()
 * attaches in one go. Mode 2027 admits only width-preserving Extend codepoints; other zero-width
 * characters and width-changing selectors still take tputc(). Returns the decoded byte end. */
template <bool Grapheme>
static int decodeZeroWidthRun( const char* data, int begin, int end, char32_t* codepoints,
							   size_t capacity, size_t& count ) {
	constexpr uint8_t required =
		Grapheme ? GlyphProperties::PlainExtend : GlyphProperties::ZeroWidth;
	const auto* bytes = reinterpret_cast<const unsigned char*>( data );
	const uint8_t* bmp = GlyphProperties::bmp();
	int offset = begin;
	count = 0;
	while ( offset < end && count < capacity ) {
		Rune u;
		const int size = decodeUtf8Codepoint( bytes, offset, end, u );
		if ( size == 0 || u < 0xA0 || u == KittyGraphicsPlaceholder ||
			 !( ( u < 0x10000 ? bmp[u] : GlyphProperties::compute( u ) ) & required ) )
			break;
		codepoints[count++] = static_cast<char32_t>( u );
		offset += size;
	}
	return offset;
}

struct UnicodeSimdResult {
	int end;
	int count;
};

static_assert( sizeof( UnicodeSimdResult ) == 8 );

static constexpr int UnicodeRunMinimumSimdSpan = 64;

/* Convert only a bounded span after a scalar prefix established printable text.
 * An end of -1 retains the scalar decoder; otherwise return the accepted input byte end/count. */
template <bool Grapheme>
static ETERM_NOINLINE UnicodeSimdResult tryDecodeUnicodeSimd( const char* data, int begin, int end,
															  UnicodeRun& run, int count,
															  bool previousAttracts,
															  const uint8_t* bmp, int& span ) {
	int limit = begin + eemin( end - begin, eemin( span, UnicodeRun::Capacity - count ) );
	// Bound the common line/escape terminators before conversion. Other controls and grapheme
	// boundaries are checked below and never consumed past, even if conversion saw more text.
	for ( char stop : { '\n', '\033' } ) {
		if ( const auto* at =
				 static_cast<const char*>( memchr( data + begin, stop, limit - begin ) ) )
			limit = static_cast<int>( at - data );
	}
	if ( limit < end ) {
		while ( limit > begin && ( static_cast<unsigned char>( data[limit] ) & 0xC0 ) == 0x80 )
			--limit;
	}
	if ( limit - begin < UnicodeRunMinimumSimdSpan )
		return { -1, count };
	const int first = count;
	const size_t written =
		String::tryToUtf32( std::string_view( data + begin, limit - begin ), run.codepoints + first,
							UnicodeRun::Capacity - first );
	if ( written == 0 )
		return {
			-1, count }; // Ignore partial output on malformed input; the scalar path overwrites it.
	const int convertedEnd = first + static_cast<int>( written );
	constexpr uint8_t stops =
		GlyphProperties::ZeroWidth | ( Grapheme ? GlyphProperties::Joins : 0 );
	while ( count < convertedEnd ) {
		const Rune u = run.codepoints[count];
		if ( u < 0x80 ) {
			if ( !isPrintableAscii( static_cast<unsigned char>( u ) ) )
				break;
			run.properties[count++] = 1;
			continue;
		}
		if ( u < 0xA0 || u == KittyGraphicsPlaceholder )
			break;
		const uint8_t properties = u < 0x10000 ? bmp[u] : GlyphProperties::compute( u );
		if ( properties & stops )
			break;
		if constexpr ( Grapheme ) {
			if ( previousAttracts )
				break;
			previousAttracts = properties & GlyphProperties::Attracts;
		}
		run.properties[count++] = properties;
	}
	// A stop discards the rest of the conversion and the next run converts it again. Halve the
	// span when that wasted most of it, so text that stops all the time (combining marks, joiners)
	// converts little, while an occasional stop costs almost nothing.
	if ( count == convertedEnd ) {
		span = eemin( span * 2, UnicodeRun::Capacity );
		return { limit, count };
	}
	if ( ( count - first ) * 4 < span )
		span = eemax( span / 2, UnicodeRunMinimumSimdSpan );
	// Only the uncommon stopped prefix needs a codepoint-to-byte offset calculation.
	int consumed = 0;
	for ( int i = first; i < count; ++i ) {
		const Rune u = run.codepoints[i];
		consumed += 1 + ( u >= 0x80 ) + ( u >= 0x800 ) + ( u >= 0x10000 );
	}
	return { begin + consumed, count };
}

/* Decodes the text at [begin, end) that tputrun() can write directly: printable ASCII and the
 * well-formed UTF-8 sequences utf8decode() accepts. It stops before anything tputc() treats
 * specially (controls, C1, malformed or incomplete input, kitty placeholders) or when the run is
 * full. Returns the end of the decoded bytes. */
template <bool Grapheme>
static int decodeUnicodeRun( const char* data, int begin, int end, UnicodeRun& run, int& count,
							 int& simdSpan ) {
	/* One mask test per codepoint: zero-width codepoints always end the run, and under mode 2027
	 * so do codepoints that may extend a cluster. */
	constexpr uint8_t stops =
		GlyphProperties::ZeroWidth | ( Grapheme ? GlyphProperties::Joins : 0 );
	const auto* bytes = reinterpret_cast<const unsigned char*>( data );
	const uint8_t* bmpProperties = GlyphProperties::bmp();
	bool previousAttracts = false;
	int offset = begin;
	count = 0;
	while ( offset < end && count < UnicodeRun::Capacity ) {

		const unsigned char lead = bytes[offset];
		Rune u;
		if ( lead < 0x80 ) {
			if ( !isPrintableAscii( lead ) )
				break;
			run.codepoints[count] = lead;
			run.properties[count++] = 1;
			++offset;
			continue;
		}
		const int size = decodeUtf8Codepoint( bytes, offset, end, u );
		if ( size == 0 )
			break;
		if ( u < 0xA0 || u == KittyGraphicsPlaceholder )
			break;
		const uint8_t properties = u < 0x10000 ? bmpProperties[u] : GlyphProperties::compute( u );
		/* Zero-width codepoints attach to the previous cell (tattach()); so do codepoints that
		 * may extend a cluster under mode 2027 (ASCII never does, as in tattach()). */
		if ( properties & stops )
			break;
		if constexpr ( Grapheme ) {
			if ( count > 0 && previousAttracts )
				break;
			previousAttracts = properties & GlyphProperties::Attracts;
		}
		run.codepoints[count] = u;
		run.properties[count++] = properties;
		offset += size;
		if ( count == 4 && end - offset >= 64 ) {
			const auto bulk = tryDecodeUnicodeSimd<Grapheme>(
				data, offset, end, run, count, previousAttracts, bmpProperties, simdSpan );
			if ( bulk.end >= 0 ) {
				count = bulk.count;
				return bulk.end;
			}
		}
	}
	return offset;
}

template <typename Run> void TerminalEmulator::tputrun( const Run& run, int len ) {
	/* Equivalent to tputc() for each character, one row segment at a time. Glyph stores may alias
	 * the int fields of mTerm, so state read per cell is copied into locals first. */
	const int columns = mTerm.col;
	const TerminalGlyph attributes = mPrintAttributes;
	const auto glyphAt = [&run, &attributes]( int index ) {
		TerminalGlyph glyph = attributes;
		glyph.u = run.codepoint( index );
		glyph.mode |= run.mode( index );
		return glyph;
	};
	const bool checkPlaceholders = !mKittyPlaceholderMetadata.empty();
	/* selected() is false without a selection; skip it per cell then. */
	bool selectionActive = hasSelection();
	/* tsetchar() repairs both halves of an overwritten wide glyph and drops placeholder metadata;
	 * characters over those cells take the complete path. */
	const auto needsCompletePath = [checkPlaceholders]( const TerminalGlyph& glyph ) {
		return ( glyph.mode & ( ATTR_WIDE | ATTR_WDUMMY ) ) ||
			   ( checkPlaceholders && glyph.u == KittyGraphicsPlaceholder );
	};
	const auto fourNeedCompletePath = [checkPlaceholders]( const TerminalGlyph* glyphs ) {
		const uint32_t modes = glyphs[0].mode | glyphs[1].mode | glyphs[2].mode | glyphs[3].mode;
		return ( modes & ( ATTR_WIDE | ATTR_WDUMMY ) ) ||
			   ( checkPlaceholders && ( glyphs[0].u == KittyGraphicsPlaceholder ||
										glyphs[1].u == KittyGraphicsPlaceholder ||
										glyphs[2].u == KittyGraphicsPlaceholder ||
										glyphs[3].u == KittyGraphicsPlaceholder ) );
	};
	const auto clearSelectionAt = [this, &selectionActive]( int x, int y ) {
		if ( selectionActive && selected( x, y ) ) {
			selclear();
			selectionActive = false;
		}
	};

	int i = 0;
	while ( i < len ) {
		/* A pending kitty placeholder may take the next characters as diacritics. In origin mode
		 * tmoveto() clamps y into the scroll region, which would move a cursor outside it
		 * mid-segment; inside the region, tnewline() keeps it there. A wide character needs at
		 * least two columns to fit after a wrap. */
		if ( mKittyPlaceholderCell.x >= 0 ||
			 ( ( mTerm.c.state & CURSOR_ORIGIN ) && !BETWEEN( mTerm.c.y, mTerm.top, mTerm.bot ) ) ||
			 columns < 2 ) {
			tputc( run.codepoint( i++ ) );
			continue;
		}
		/* tputc() tests the selection at the cursor cell before wrapping, so after a wrap the
		 * first character's own cell is not tested. A pending wrap and a wide character that does
		 * not fit in the last column wrap the same way (the cursor is on that column). */
		int checkFrom = mTerm.c.x;
		if ( ( mTerm.c.state & CURSOR_WRAPNEXT ) || mTerm.c.x + run.width( i ) > columns ) {
			clearSelectionAt( mTerm.c.x, mTerm.c.y );
			auto& last = mTerm.line[mTerm.c.y][mTerm.c.x];
			last.mode |= ATTR_WRAP;
			/* Without a pending wrap, a wide character skips this column: as in tputc(). */
			if ( !( mTerm.c.state & CURSOR_WRAPNEXT ) && isWrapPaddingCandidate( last ) )
				last.mode |= ATTR_WRAP_PADDING;
			mTerm.dirty[mTerm.c.y] = 1;
			tnewline( 1 );
			checkFrom = mTerm.c.x + 1;
		}
		const int x = mTerm.c.x;
		const int y = mTerm.c.y;

		Line line = TLINE( y );
		const int first = i;
		int column = x;
		int lastColumn = x;
		bool completePath = false;
		/* Narrow runs stop at the row end by count and test the selection in one pass up front
		 * (clearing it earlier in the segment changes nothing else); others check each
		 * character's width and test the selection per cell. */
		const int segmentEnd = Run::Narrow ? i + eemin( len - i, columns - x ) : len;
		if constexpr ( Run::Narrow ) {
			for ( int cell = eemax( checkFrom, x ); selectionActive && cell < x + segmentEnd - i;
				  ++cell )
				clearSelectionAt( cell, y );
		}
		// Check four cells before writing any of them. A wide half or placeholder keeps the
		// existing per-cell path, which repairs it before continuing through the segment.
		while ( segmentEnd - i >= 4 ) {
			const int width = run.width( i );
			if constexpr ( !Run::Narrow ) {
				if ( ( width != 1 && width != 2 ) || columns - column < 4 * width ||
					 ( ( run.width( i + 1 ) ^ width ) | ( run.width( i + 2 ) ^ width ) |
					   ( run.width( i + 3 ) ^ width ) ) )
					break;
			}
			TerminalGlyph* gp = &line[column];
			if ( fourNeedCompletePath( gp ) || ( width == 2 && fourNeedCompletePath( gp + 4 ) ) )
				break;
			if constexpr ( !Run::Narrow ) {
				for ( int cell = column; selectionActive && cell < column + 4 * width;
					  cell += width ) {
					if ( cell >= checkFrom )
						clearSelectionAt( cell, y );
				}
			}
			gp[0] = glyphAt( i );
			gp[width] = glyphAt( i + 1 );
			gp[2 * width] = glyphAt( i + 2 );
			gp[3 * width] = glyphAt( i + 3 );
			if ( width == 2 ) {
				TerminalGlyph dummy{ 0, ATTR_WDUMMY };
				setGlyphLinkId( dummy, mActiveHyperlinkId );
				// As in the scalar writer, dummy cells retain their existing foreground/background.
				for ( int cell = 1; cell < 8; cell += 2 ) {
					gp[cell].u = dummy.u;
					gp[cell].mode = dummy.mode;
				}
			}
			lastColumn = column + 3 * width;
			column += 4 * width;
			i += 4;
		}
		while ( i < segmentEnd ) {
			const int width = run.width( i );
			if constexpr ( !Run::Narrow ) {
				if ( column + width > columns )
					break;
			}
			TerminalGlyph* gp = &line[column];
			if ( needsCompletePath( gp[0] ) || ( width == 2 && needsCompletePath( gp[1] ) ) ) {
				completePath = true;
				break;
			}
			if constexpr ( !Run::Narrow ) {
				if ( selectionActive && column >= checkFrom )
					clearSelectionAt( column, y );
			}
			*gp = glyphAt( i );
			if ( width == 2 ) {
				gp[1].u = '\0';
				gp[1].mode = ATTR_WDUMMY;
				setGlyphLinkId( gp[1], mActiveHyperlinkId );
			}
			lastColumn = column;
			column += width;
			++i;
			if constexpr ( !Run::Narrow ) {
				if ( column == columns )
					break;
			}
		}

		if ( i > first ) {
			mTerm.dirty[y] = 1;
			mDirty = true;
			mTerm.lastc = run.codepoint( i - 1 );
			/* tputc() moves past each character (a zero-width one stays put), or stays on the last
			 * one with a pending wrap. */
			if ( column < columns ) {
				tmoveto( column, y );
			} else {
				if ( lastColumn != x )
					tmoveto( lastColumn, y );
				mTerm.c.state |= CURSOR_WRAPNEXT;
			}
		}
		/* After a wrap onto such a cell, tputc() also tests the selection at the new cell; the
		 * only difference is clearing a selection that covers exactly that cell. */
		if ( completePath ) {
			tputc( run.codepoint( i++ ) );
			selectionActive = hasSelection();
		}
	}
}

int TerminalEmulator::tpututf8( const char* buf, int begin, int end ) {
	/* Kept out of twrite(): its per-byte loop still carries escape sequences, and inlining the
	 * decoder and its stack buffer there slowed CSI-heavy output by ~12%. */
	UnicodeRun run;
	int count;
	const bool grapheme = IS_SET( MODE_GRAPHEME );
	const int decodedEnd = grapheme
							   ? decodeUnicodeRun<true>( buf, begin, end, run, count, mSimdSpan )
							   : decodeUnicodeRun<false>( buf, begin, end, run, count, mSimdSpan );
	if ( count == 0 ) {
		/* With no kitty placeholder awaiting diacritics, attach compatible zero-width codepoints
		 * in one go. Mode 2027 limits the decoder to width-preserving Extend codepoints. */
		if ( mKittyPlaceholderCell.x < 0 ) {
			char32_t marks[MaxClusterCodepoints];
			size_t markCount;
			const int marksEnd = grapheme
									 ? decodeZeroWidthRun<true>( buf, begin, end, marks,
																 MaxClusterCodepoints, markCount )
									 : decodeZeroWidthRun<false>( buf, begin, end, marks,
																  MaxClusterCodepoints, markCount );
			if ( markCount > 0 ) {
				tattachZeroWidth( marks, markCount );
				return marksEnd;
			}
		}
		return begin;
	}
	/* Under mode 2027 the run's first codepoint may extend the previous cell's cluster. A single
	 * codepoint can only pull it in through its Attracts bit; a cluster can through context its
	 * last codepoint does not show (GB9c Indic conjuncts: consonant + linker [+ extend] +
	 * consonant), so after one the full UAX #29 rules decide. Most runs start a new cluster there:
	 * finding that here keeps the run, instead of discarding it for tputc() and decoding it again.
	 */
	if ( grapheme && run.codepoints[0] > 0xFF ) {
		const int x = tattachColumn();
		if ( x >= 0 ) {
			const TerminalGlyph& previous = TLINE( mTerm.c.y )[x];
			if ( isGlyphCluster( previous )
					 ? !isClusterBoundary( previous, run.codepoints[0] )
					 : previous.u > 0xFF &&
						   ( GlyphProperties::of( previous.u ) & GlyphProperties::Attracts ) )
				return begin;
		}
	}
	tputrun( run, count );
	return decodedEnd;
}

int TerminalEmulator::twrite( const char* buf, int buflen, int show_ctrl ) {
	size_t charsize;
	Rune u;
	int n;

	for ( n = 0; n < buflen; n += charsize ) {
		/* Each bulk path below consumes at least one byte, then restarts the loop with
		 * charsize 0 so the next byte can take any path. */
		charsize = 0;
		/* A string sequence (OSC, DCS, APC, PM) consumes every byte up to its terminator. Append
		 * runs of single-byte characters in bulk instead of routing each one through UTF-8
		 * decoding and the terminal character state machine. Terminators and the bytes that need
		 * decoding stay on the normal path (see isStringSequenceStop()), so fragmented ESC \\
		 * termination, malformed strings and multi-byte characters retain their exact behavior.
		 * The first APC byte also takes the normal path: it selects the kitty graphics size
		 * limit that strappend() applies to the rest. */
		if ( !show_ctrl && ( mTerm.esc & ESC_STR ) &&
			 ( mStrescseq.type != '_' || mStrescseq.len > 0 ) ) {
			const int end = findStringSequenceStop( buf, n, buflen, IS_SET( MODE_UTF8 ) );
			if ( end != n ) {
				const size_t bytes = static_cast<size_t>( end - n );
				if ( IS_SET( MODE_PRINT ) )
					tprinter( buf + n, bytes );
				strappend( buf + n, bytes );
				n = end;
				continue;
			}
		}
		/* CSI sequences are collected and dispatched here instead of through a tputc() call per
		 * byte, with tputc()'s exact steps: ESC [ from the ground state is what tcontrolcode()
		 * and eschandle() do for those bytes; parameter and intermediate bytes (0x20-0x3F) only
		 * accumulate; a final byte (0x40-0x7E) is appended and dispatched. Controls, other bytes
		 * and the byte that would fill the buffer (tputc() dispatches then) take tputc(). */
		if ( !IS_SET( MODE_PRINT ) ) {
			if ( !mTerm.esc && !show_ctrl && buf[n] == 033 && n + 1 < buflen &&
				 buf[n + 1] == '[' ) {
				csireset();
				mTerm.esc = ESC_START | ESC_CSI;
				n += 2;
				continue;
			}
			if ( ( mTerm.esc & ( ESC_START | ESC_CSI | ESC_STR ) ) == ( ESC_START | ESC_CSI ) ) {
				const int room = static_cast<int>( sizeof( mCsiescseq.buf ) ) - 2 -
								 static_cast<int>( mCsiescseq.len );
				const int limit = eemin( buflen, n + room );
				int end = n;
				while ( end < limit &&
						BETWEEN( static_cast<unsigned char>( buf[end] ), 0x20, 0x3F ) )
					mCsiescseq.buf[mCsiescseq.len++] = buf[end++];
				if ( end < buflen &&
					 BETWEEN( static_cast<unsigned char>( buf[end] ), 0x40, 0x7E ) &&
					 mCsiescseq.len < sizeof( mCsiescseq.buf ) - 1 ) {
					mCsiescseq.buf[mCsiescseq.len++] = buf[end++];
					mTerm.esc = 0;
					csiparse();
					csihandle();
					if ( mProcessingPtyInput && mPtyFrameComplete )
						return end;
				}
				if ( end != n ) {
					n = end;
					continue;
				}
			}
		}
		/* Printable text in the ground state is the hot path when large amounts of text stream
		 * through the terminal: write whole runs instead of dispatching every character through
		 * tputc(). The inline byte tests keep the run setup off control input. */
		const unsigned char lead = static_cast<unsigned char>( buf[n] );
		if ( isPrintableAscii( lead ) && canPutPrintable() ) {
			const int end = findPrintableAsciiEnd( buf, n + 1, buflen );
			tputrun( AsciiRun{ buf + n }, end - n );
			n = end;
			continue;
		}
		if ( lead >= 0xC2 && IS_SET( MODE_UTF8 ) && canPutPrintable() ) {
			const int end = tpututf8( buf, n, buflen );
			if ( end != n ) {
				n = end;
				continue;
			}
		}
		if ( IS_SET( MODE_UTF8 ) ) {
			/* process a complete utf8 char */
			charsize = utf8decode( buf + n, &u, buflen - n );
			if ( charsize == 0 )
				break;
		} else {
			u = buf[n] & 0xFF;
			charsize = 1;
		}

		if ( show_ctrl && ISCONTROL( u ) ) {
			if ( u & 0x80 ) {
				u &= 0x7f;
				tputc( '^' );
				tputc( '[' );
			} else if ( u != '\n' && u != '\r' && u != '\t' ) {
				u ^= 0x40;
				tputc( '^' );
			}
		}
		tputc( u );
		if ( mProcessingPtyInput && mPtyFrameComplete )
			return n + charsize;
	}
	return (int)n;
}

void TerminalEmulator::tresize( int col, int row ) {
	int i, j;
	int old_row = mTerm.row;
	int old_col = mTerm.col;
	int save_end = 0;
	int loaded = 0;
	bool is_alt = IS_SET( MODE_ALTSCREEN );
	std::vector<KittyPlaceholderMetadata> primaryPlaceholderMetadata;
	std::vector<KittyPlaceholderMetadata> alternatePlaceholderMetadata;
	auto collectPlaceholderMetadata = [&]( Line line, int columns,
										   std::vector<KittyPlaceholderMetadata>& output ) {
		if ( !line )
			return;
		for ( int column = 0; column < columns; ++column ) {
			if ( line[column].u != KittyGraphicsPlaceholder )
				continue;
			auto metadata = mKittyPlaceholderMetadata.find( &line[column] );
			if ( metadata != mKittyPlaceholderMetadata.end() )
				output.emplace_back( metadata->second );
		}
	};
	if ( mTerm.col > 0 ) {
		for ( int history = 0; history < mTerm.histlen; ++history ) {
			const int index =
				( mTerm.histi - mTerm.histlen + 1 + history + mTerm.histsize ) % mTerm.histsize;
			collectPlaceholderMetadata( mTerm.hist[index], mTerm.col, primaryPlaceholderMetadata );
		}
		Line* primaryLines = is_alt ? mTerm.alt : mTerm.line;
		Line* alternateLines = is_alt ? mTerm.line : mTerm.alt;
		for ( int line = 0; line < mTerm.row; ++line ) {
			collectPlaceholderMetadata( primaryLines[line], mTerm.col, primaryPlaceholderMetadata );
			collectPlaceholderMetadata( alternateLines[line], mTerm.col,
										alternatePlaceholderMetadata );
		}
	}
	mKittyPlaceholderMetadata.clear();
	mKittyPlaceholderCell = Vector2i( -1, -1 );

	if ( col < 1 || row < 1 ) {
		terminalDiagnostic( "tresize: error resizing to %dx%d\n", col, row );
		return;
	}

	bool has_sel = mSel.ob.x != -1;
	// Alt-screen selections are not reflowed.
	if ( has_sel && ( mSel.alt || is_alt ) ) {
		selclear();
		has_sel = false;
	}

	int old_histlen = mTerm.histlen;
	int old_scr = mTerm.scr;
	mTerm.scr = 0;
	int temp_histlen = 0;
	int bottom_dist = 0;
	bool needs_reflow = false;

	if ( has_sel ) {
		if ( mTerm.histsize < mTerm.row ) {
			// Back-conversion breaks when histsize < row because
			// loaded < save_end; safer to drop the selection.
			selclear();
			has_sel = false;
		} else {
			mSel.ob.y += old_histlen - old_scr;
			mSel.oe.y += old_histlen - old_scr;
		}
	}

	if ( is_alt )
		tswapscreen();

	save_end = mTerm.row;
	if ( mTerm.row != 0 && mTerm.col != 0 ) {
		// Prompt reflow clears the cursor tail only when the width changes. A height-only
		// resize must retain text and background cells that a TUI may not repaint.
		if ( !is_alt && col != mTerm.col ) {
			tclearregion( mTerm.c.x, mTerm.c.y, mTerm.col - 1, mTerm.c.y, true );
		}

		if ( !is_alt && mTerm.c.y > 0 && mTerm.c.y < mTerm.row )
			mTerm.line[mTerm.c.y - 1][mTerm.col - 1].mode &= ~ATTR_WRAP;

		for ( i = mTerm.row - 1; i >= 0; i-- ) {
			if ( tlinelen( mTerm.line[i], mTerm.col ) > 0 )
				break;
		}
		save_end = i + 1;
		if ( !is_alt && save_end < mTerm.c.y + 1 )
			save_end = mTerm.c.y + 1;
		if ( has_sel )
			save_end = mTerm.row;

		for ( i = 0; i < save_end; i++ )
			historyPush( mTerm.line[i], mTerm.col );

		temp_histlen = mTerm.histlen;
		bottom_dist = old_scr + save_end;
		if ( bottom_dist > temp_histlen )
			bottom_dist = temp_histlen;

		if ( has_sel && old_histlen + save_end > mTerm.histsize ) {
			int dropped = ( old_histlen + save_end ) - mTerm.histsize;
			if ( eemax( mSel.ob.y, mSel.oe.y ) < dropped ) {
				selclear();
				has_sel = false;
			} else {
				mSel.ob.y = eemax( 0, mSel.ob.y - dropped );
				mSel.oe.y = eemax( 0, mSel.oe.y - dropped );
			}
		}

		needs_reflow = false;
		if ( col > mTerm.col ) {
			needs_reflow = mTerm.max_width >= mTerm.col;
		} else if ( col < mTerm.col ) {
			if ( mTerm.max_width > col )
				needs_reflow = true;
		}

		if ( needs_reflow ) {
			historyReflow( mTerm.col, col );
		} else {
			for ( i = 0; i < mTerm.histcursize; i++ ) {
				if ( mTerm.hist[i] ) {
					mTerm.hist[i] = (Line)eeRealloc( mTerm.hist[i], col * sizeof( TerminalGlyph ) );
					if ( col > old_col ) {
						for ( j = old_col; j < col; j++ ) {
							mTerm.hist[i][j] = mTerm.c.attr;
							mTerm.hist[i][j].u = ' ';
							mTerm.hist[i][j].mode = 0;
						}
					}
				}
			}
			mTerm.histcapacity = eemax( mTerm.histcapacity, col );
			if ( has_sel ) {
				if ( mSel.ob.x >= col )
					mSel.ob.x = col - 1;
				if ( mSel.oe.x >= col )
					mSel.oe.x = col - 1;
			}
		}
	}

	for ( i = 0; i < mTerm.row; i++ ) {
		eeSAFE_FREE( mTerm.line[i] );
		eeSAFE_FREE( mTerm.alt[i] );
	}
	mAllDirty = true;
	eeSAFE_FREE( mTerm.line );
	eeSAFE_FREE( mTerm.alt );
	eeSAFE_FREE( mTerm.dirty );
	eeSAFE_FREE( mTerm.tabs );

	mTerm.col = col;
	mTerm.row = row;
	mTerm.line = (Line*)eeMalloc( mTerm.row * sizeof( Line ) );
	mTerm.alt = (Line*)eeMalloc( mTerm.row * sizeof( Line ) );
	mTerm.dirty = (int*)eeMalloc( mTerm.row * sizeof( int ) );
	mTerm.tabs = (int*)eeMalloc( mTerm.col * sizeof( int ) );

	for ( i = 0; i < mTerm.row; i++ ) {
		mTerm.line[i] = (Line)eeMalloc( mTerm.col * sizeof( TerminalGlyph ) );
		mTerm.alt[i] = (Line)eeMalloc( mTerm.col * sizeof( TerminalGlyph ) );
		mTerm.dirty[i] = 1;
		for ( j = 0; j < mTerm.col; j++ ) {
			mTerm.line[i][j] = mTerm.c.attr;
			mTerm.line[i][j].u = ' ';
			mTerm.line[i][j].mode = 0;
			mTerm.alt[i][j] = mTerm.c.attr;
			mTerm.alt[i][j].u = ' ';
			mTerm.alt[i][j].mode = 0;
		}
	}

	memset( mTerm.tabs, 0, mTerm.col * sizeof( int ) );
	for ( i = tabspaces; i < mTerm.col; i += tabspaces )
		mTerm.tabs[i] = 1;

	tsetscroll( 0, mTerm.row - 1 );

	if ( old_row > 0 ) {
		loaded = MIN( mTerm.histlen, mTerm.row );
		historyPopToScreen( loaded, col );
		if ( !is_alt )
			mTerm.c.y += ( loaded - save_end );
	}

	if ( is_alt )
		tswapscreen();

	if ( mTerm.row != 0 && mTerm.col != 0 ) {
		int reflowed_histlen = mTerm.histlen + loaded;
		int new_bottom_dist = bottom_dist;
		if ( needs_reflow && temp_histlen > 0 ) {
			new_bottom_dist = std::round( (double)bottom_dist * reflowed_histlen / temp_histlen );
		}
		if ( old_scr > 0 ) {
			int new_scr = new_bottom_dist - loaded;
			mTerm.scr = eemax( 0, new_scr );
		} else {
			mTerm.scr = 0;
		}
	}

	LIMIT( mTerm.scr, 0, mTerm.histlen );
	LIMIT( mTerm.c.y, 0, mTerm.row - 1 );
	LIMIT( mTerm.c.x, 0, mTerm.col - 1 );

	if ( has_sel ) {
		mSel.ob.y = mSel.ob.y - mTerm.histlen + mTerm.scr;
		mSel.oe.y = mSel.oe.y - mTerm.histlen + mTerm.scr;
		// Clamp to the full available range (history + screen)
		mSel.ob.y =
			eemax( mTerm.scr - mTerm.histlen, eemin( mTerm.scr + mTerm.row - 1, mSel.ob.y ) );
		mSel.oe.y =
			eemax( mTerm.scr - mTerm.histlen, eemin( mTerm.scr + mTerm.row - 1, mSel.oe.y ) );
		selnormalize();
	}
	auto restorePlaceholderMetadata = [&]( Line line, int columns,
										   const std::vector<KittyPlaceholderMetadata>& metadata,
										   size_t& index ) {
		if ( !line )
			return;
		for ( int column = 0; column < columns && index < metadata.size(); ++column ) {
			if ( line[column].u == KittyGraphicsPlaceholder )
				mKittyPlaceholderMetadata[&line[column]] = metadata[index++];
		}
	};
	size_t primaryMetadataIndex = 0;
	for ( int history = 0; history < mTerm.histlen; ++history ) {
		const int index =
			( mTerm.histi - mTerm.histlen + 1 + history + mTerm.histsize ) % mTerm.histsize;
		restorePlaceholderMetadata( mTerm.hist[index], mTerm.col, primaryPlaceholderMetadata,
									primaryMetadataIndex );
	}
	Line* primaryLines = is_alt ? mTerm.alt : mTerm.line;
	Line* alternateLines = is_alt ? mTerm.line : mTerm.alt;
	size_t alternateMetadataIndex = 0;
	for ( int line = 0; line < mTerm.row; ++line ) {
		restorePlaceholderMetadata( primaryLines[line], mTerm.col, primaryPlaceholderMetadata,
									primaryMetadataIndex );
		restorePlaceholderMetadata( alternateLines[line], mTerm.col, alternatePlaceholderMetadata,
									alternateMetadataIndex );
	}

	mDirty = true;
	onScrollPositionChange();
}

void TerminalEmulator::resettitle( void ) {
	auto dpy = mDpy.lock();
	if ( dpy ) {
		dpy->setTitle( NULL );
		mTerm.title = "";
	}
}

void TerminalEmulator::drawregion( ITerminalDisplay& dpy, int x1, int y1, int x2, int y2 ) {
	int y;

	for ( y = y1; y < y2; y++ ) {
		if ( !( mTerm.dirty[y] & RowDirty ) )
			continue;

		mTerm.dirty[y] &= ~RowDirty;

		dpy.drawLine( TLINE( y ), x1, y, x2 );
	}

	mDirty = false;
	mAllDirty = false;
}

void TerminalEmulator::draw() {
	// DEC private mode 2026 makes the bytes between DECSET and DECRST one presentation unit.
	// PTY parsing can also temporarily force scr to zero while updating the live screen. Neither
	// state is a stable presentation boundary, so no partial frame or viewport may reach the UI.
	if ( mTerm.is_syncing || mProcessingPtyInput )
		return;

	int cx = mTerm.c.x /*, ocx = term.ocx, ocy = term.ocy*/;

	{
		auto dpy = mDpy.lock();
		if ( !dpy )
			return;

		dpy->drawBegin( mTerm.col, mTerm.row );

		/* adjust cursor position */
		LIMIT( mTerm.ocx, 0, mTerm.col - 1 );
		LIMIT( mTerm.ocy, 0, mTerm.row - 1 );
		// A wide glyph's dummy half is drawn from its leading cell, unless the leading half was
		// deleted and the dummy is left in the first column.
		if ( mTerm.ocx > 0 && ( mTerm.line[mTerm.ocy][mTerm.ocx].mode & ATTR_WDUMMY ) )
			mTerm.ocx--;
		if ( cx > 0 && ( mTerm.line[mTerm.c.y][cx].mode & ATTR_WDUMMY ) )
			cx--;

		drawregion( *dpy, 0, 0, mTerm.col, mTerm.row );
		std::vector<TerminalGraphicsPlaceholderCell> placeholderCells;
		const bool scanPlaceholders = mKittyGraphics.hasVirtualPlacements();
		for ( int y = 0; scanPlaceholders && y < mTerm.row; ++y ) {
			const TerminalGlyph* previous = nullptr;
			Uint32 previousPlacementId = 0;
			Uint32 previousRow = 0;
			Uint32 previousColumn = 0;
			Uint8 previousMsb = 0;
			for ( int x = 0; x < mTerm.col; ++x ) {
				const auto& glyph = TLINE( y )[x];
				if ( glyph.u != KittyGraphicsPlaceholder ) {
					previous = nullptr;
					continue;
				}
				auto metadata = mKittyPlaceholderMetadata.find( &glyph );
				if ( metadata == mKittyPlaceholderMetadata.end() ) {
					previous = nullptr;
					continue;
				}
				Uint32 row = metadata->second.row;
				Uint32 column = metadata->second.column;
				Uint8 msb = metadata->second.imageIdMsb;
				const Uint32 placementId = metadata->second.placementId;
				const bool sameColors =
					previous && previous->fg == glyph.fg && previousPlacementId == placementId;
				if ( metadata->second.diacriticCount == 0 && sameColors ) {
					row = previousRow;
					column = previousColumn + 1;
					msb = previousMsb;
				} else if ( metadata->second.diacriticCount == 1 && sameColors &&
							row == previousRow ) {
					column = previousColumn + 1;
					msb = previousMsb;
				} else if ( metadata->second.diacriticCount == 2 && sameColors &&
							row == previousRow && column == previousColumn + 1 ) {
					msb = previousMsb;
				}
				if ( row == UINT16_MAX || column == UINT16_MAX ) {
					previous = nullptr;
					continue;
				}
				const Uint32 lowImageId = IS_TRUECOL( glyph.fg ) ? glyph.fg & 0xFFFFFF
										  : glyph.fg <= 255		 ? glyph.fg
																 : 0;
				placeholderCells.push_back( { lowImageId | ( static_cast<Uint32>( msb ) << 24 ),
											  placementId, Vector2i( x, y ), row, column } );
				previous = &glyph;
				previousRow = row;
				previousColumn = column;
				previousMsb = msb;
				previousPlacementId = placementId;
			}
		}
		mKittyGraphics.setPlaceholderCells( std::move( placeholderCells ) );
		auto graphicsUpdates = mKittyGraphics.takeUpdates();
		if ( !graphicsUpdates.empty() || mKittyGraphics.hasPendingPresentation() )
			dpy->drawGraphics( mKittyGraphics.takePresentation(), std::move( graphicsUpdates ) );

		if ( mTerm.scr == 0 )
			dpy->drawCursor( cx, mTerm.c.y, mTerm.line[mTerm.c.y][cx], mTerm.ocx, mTerm.ocy,
							 mTerm.line[mTerm.ocy][mTerm.ocx] );

		mTerm.ocx = cx;
		mTerm.ocy = mTerm.c.y;

		dpy->drawEnd();
		mPresentationClock.restart();
	}

	// if (ocx != term.ocx || ocy != term.ocy)
	//     xximspot(term.ocx, term.ocy);
}

void TerminalEmulator::redraw() {
	tfulldirt();
	draw();
}

void TerminalEmulator::reset() {
	mKittyGraphics.reset();
	mProgramStatus.reset();
	treset();
	redraw();
}

int TerminalEmulator::xsetcolorname( int x, const char* name ) {
	return resetColor( x, name );
}

void TerminalEmulator::xsetmousemode( int set, TerminalWinMode mode ) {
	// Mouse modes are mutually exclusive. Reasserting the active mode must not perform a
	// transient disable/re-enable, which would discard the fractional wheel remainder.
	if ( set && xgetmode( mode ) )
		return;
	xsetmode( 0, MODE_MOUSE );
	xsetmode( set, mode );
}

void TerminalEmulator::xsetmode( int set, unsigned int mode ) {
	auto dpy = mDpy.lock();
	if ( dpy ) {
		for ( const TerminalWinMode wheelMode :
			  { MODE_MOUSEX10, MODE_MOUSEBTN, MODE_MOUSEMOTION, MODE_MOUSEMANY, MODE_MOUSESGR,
				MODE_MOUSESGR_PIXELS, MODE_ALTSCRROLL } ) {
			if ( ( mode & wheelMode ) && dpy->getMode( wheelMode ) != ( set != 0 ) ) {
				mPendingWheel = Vector2f::Zero;
				break;
			}
		}
		dpy->setMode( (TerminalWinMode)mode, set );
	}
}

bool TerminalEmulator::xgetmode( const TerminalWinMode& mode ) {
	auto dpy = mDpy.lock();
	if ( dpy )
		return dpy->getMode( mode );
	return false;
}

int TerminalEmulator::xgetcolor( int x, unsigned char* r, unsigned char* g, unsigned char* b ) {
	auto dpy = mDpy.lock();
	if ( !dpy )
		return 1;

	return dpy->getColor( x, r, g, b ) ? 0 : 1;
}

void TerminalEmulator::osc_color_response( int num, int index, int is_osc4 ) {
	int n;
	char buf[32];
	unsigned char r, g, b;

	if ( xgetcolor( is_osc4 ? num : index, &r, &g, &b ) ) {
		terminalDiagnostic( "erresc: failed to fetch %s color %d\n", is_osc4 ? "osc4" : "osc",
							is_osc4 ? num : index );
		return;
	}

	n = snprintf( buf, sizeof buf, "\033]%s%d;rgb:%02x%02x/%02x%02x/%02x%02x\007",
				  is_osc4 ? "4;" : "", num, r, r, g, g, b, b );
	if ( n < 0 || n >= (int)sizeof( buf ) ) {
		terminalDiagnostic( "error: %s while printing %s response\n",
							n < 0 ? "snprintf failed" : "truncation occurred",
							is_osc4 ? "osc4" : "osc" );
	} else {
		ttyreply( buf, n, 1 );
	}
}

int TerminalEmulator::colorScheme() {
	unsigned char red, green, blue;
	if ( xgetcolor( GLYPH_COLOR_DEFAULT_BG, &red, &green, &blue ) )
		return 0;
	// The protocol describes the OS preference, which eterm does not store separately. The active
	// background is the useful equivalent for applications choosing contrasting colors.
	return red * 299 + green * 587 + blue * 114 < 128000 ? 1 : 2;
}

void TerminalEmulator::reportColorScheme() {
	const int scheme = colorScheme();
	if ( !scheme )
		return;
	char buf[16];
	const int len = snprintf( buf, sizeof( buf ), "\033[?997;%dn", scheme );
	ttyreply( buf, len, 0 );
}

void TerminalEmulator::mouseWheel( Vector2f offset, Vector2i cellPosition, Vector2i pixelPosition,
								   Uint32 modifiers ) {
	if ( !std::isfinite( offset.x ) || !std::isfinite( offset.y ) )
		return;
	if ( !xgetmode( static_cast<TerminalWinMode>( MODE_MOUSE ) ) &&
		 !( tisaltscr() && xgetmode( MODE_ALTSCRROLL ) ) ) {
		mPendingWheel = Vector2f::Zero;
		return;
	}
	const Vector2f pending = mPendingWheel + offset;
	const Vector2f whole( std::trunc( pending.x ), std::trunc( pending.y ) );
	mPendingWheel = pending - whole;
	// Bound the worker's writes for injected or abnormal events. Drop excess whole ticks,
	// retaining only the fractional remainder so no delayed scrolling backlog survives.
	constexpr Float maxTicksPerAxis = 128.f;
	const Vector2i ticks(
		static_cast<int>( eeclamp( whole.x, -maxTicksPerAxis, maxTicksPerAxis ) ),
		static_cast<int>( eeclamp( whole.y, -maxTicksPerAxis, maxTicksPerAxis ) ) );
	const auto report = [&]( int count, Uint32 positive, Uint32 negative ) {
		const Uint32 button = count > 0 ? positive : negative;
		for ( int i = 0; i < std::abs( count ); ++i ) {
			mousereport( TerminalMouseEventType::MouseButtonDown, cellPosition, pixelPosition,
						 button, modifiers );
		}
	};
	report( ticks.y, EE_BUTTON_WUMASK, EE_BUTTON_WDMASK );
	report( ticks.x, EE_BUTTON_WRMASK, EE_BUTTON_WLMASK );
}

void TerminalEmulator::mousereport( const TerminalMouseEventType& type,
									const Vector2i& cellPosition, const Vector2i& pixelPosition,
									const Uint32& flags, const Uint32& mod ) {
	const Vector2i& pos = xgetmode( MODE_MOUSESGR_PIXELS ) ? pixelPosition : cellPosition;
	if ( !xgetmode( (TerminalWinMode)MODE_MOUSE ) && !xgetmode( MODE_MOUSESGR ) &&
		 ( TerminalMouseEventType::MouseButtonDown == type ||
		   TerminalMouseEventType::MouseButtonRelease == type ) ) {
		/* If mouse mode is not enabled, we send arrow keys for scroll events */
		if ( type == TerminalMouseEventType::MouseButtonDown && xgetmode( MODE_ALTSCRROLL ) &&
			 ( flags & ( EE_BUTTON_WUMASK | EE_BUTTON_WDMASK ) ) && tisaltscr() ) {
			char buf[64];
			int len = 0;
			if ( flags & EE_BUTTON_WUMASK ) {
				len = snprintf( buf, sizeof( buf ), "%s",
								xgetmode( MODE_APPKEYPAD ) ? "\033OA" : "\033[A" );
			} else if ( flags & EE_BUTTON_WDMASK ) {
				len = snprintf( buf, sizeof( buf ), "%s",
								xgetmode( MODE_APPKEYPAD ) ? "\033OB" : "\033[B" );
			}
			if ( len > 0 )
				ttywrite( buf, len, 0 );
		}
		return;
	}

	int len, btn, code;
	char buf[40];
	for ( btn = 1; btn <= 31 && !( flags & ( 1 << ( btn - 1 ) ) ); btn++ )
		;

	/* Fix button numbers from ee to tty */
	switch ( btn ) {
		case 28:
			btn = 4;
			break;
		case 29:
			btn = 5;
			break;
		case 30:
			btn = 6;
			break;
		case 31:
			btn = 7;
			break;
		default: {
			if ( btn >= 4 && btn <= 7 )
				btn += 4;
			break;
		}
	}

	if ( type == TerminalMouseEventType::MouseMotion ) {
		if ( pos == mLastMousePosition )
			return;
		if ( !xgetmode( MODE_MOUSEMOTION ) && !xgetmode( MODE_MOUSEMANY ) )
			return;
		/* MODE_MOUSEMOTION: no reporting if no button is pressed */
		if ( xgetmode( MODE_MOUSEMOTION ) && flags == 0 )
			return;
		/* Set btn to lowest-numbered pressed button, or 12 if no
		 * buttons are pressed. */
		if ( flags == 0 )
			btn = 12;

		code = 32;
	} else {
		/* Only buttons 1 through 11 can be encoded */
		if ( btn < 1 || btn > 11 )
			return;
		if ( type == TerminalMouseEventType::MouseButtonRelease ) {
			/* MODE_MOUSEX10: no button release reporting */
			if ( xgetmode( MODE_MOUSEX10 ) )
				return;
			/* Don't send release events for the scroll wheel */
			if ( btn >= 4 && btn <= 7 )
				return;
		}
		code = 0;
	}

	mLastMousePosition = pos;

	/* Encode btn into code. If no button is pressed for a motion event in
	 * MODE_MOUSEMANY, then encode it as a release. */
	if ( ( !xgetmode( MODE_MOUSESGR ) && type == TerminalMouseEventType::MouseButtonRelease ) ||
		 btn == 12 )
		code += 3;
	else if ( btn >= 8 )
		code += 128 + btn - 8;
	else if ( btn >= 4 ) {
		code += 64 + btn - 4;
	} else
		code += btn - 1;

	if ( !xgetmode( MODE_MOUSEX10 ) ) {
		code += ( ( mod & KEYMOD_SHIFT ) ? 4 : 0 ) +
				( ( mod & KEYMOD_LALT ) ? 8 : 0 ) /* meta key: alt */
				+ ( ( mod & KEYMOD_CTRL ) ? 16 : 0 );
	}

	if ( xgetmode( MODE_MOUSESGR ) ) {
		len = snprintf( buf, sizeof( buf ), "\033[<%d;%d;%d%c", code, pos.x + 1, pos.y + 1,
						type == TerminalMouseEventType::MouseButtonRelease ? 'm' : 'M' );
	} else if ( pos.x < 223 && pos.y < 223 ) {
		len = snprintf( buf, sizeof( buf ), "\033[M%c%c%c", 32 + code, 32 + pos.x + 1,
						32 + pos.y + 1 );
	} else {
		return;
	}

	ttywrite( buf, len, 0 );
}

void TerminalEmulator::setPtyAndProcess( PtyPtr&& pty, ProcPtr&& process ) {
	setActiveHyperlink( 0 );
	mCurrentWorkingDirectory.clear();
	mKittyGraphics.reset();
	mProgramStatus.reset();
	mProgramStatusScanner.reset();
	resetKittyKeyboardProtocol();
	mKittyPlaceholderMetadata.clear();
	mKittyPlaceholderCell = Vector2i( -1, -1 );
	mBuflen = 0;
	mPtyFrameComplete = false;
	mPendingWheel = Vector2f::Zero;
	mStatus = STARTING;
	mExitCode = 1;
	mPty = std::move( pty );
	mProcess = std::move( process );
}

void TerminalEmulator::xsetpointermotion( int ) {
	// TODO: Figure something out
}

std::unique_ptr<TerminalEmulator>
TerminalEmulator::create( PtyPtr&& pty, ProcPtr&& process,
						  const std::shared_ptr<ITerminalDisplay>& display,
						  const size_t& historySize ) {
	if ( !pty || !process ) {
		fprintf( stderr, "Must provide valid pseudoterminal and process" );
		return nullptr;
	}

	return std::unique_ptr<TerminalEmulator>(
		new TerminalEmulator( std::move( pty ), std::move( process ), display, historySize ) );
}

TerminalEmulator::TerminalEmulator( PtyPtr&& pty, ProcPtr&& process,
									const std::shared_ptr<ITerminalDisplay>& display,
									const size_t& historySize ) :
	mDpy( display ),
	mPty( std::move( pty ) ),
	mProcess( std::move( process ) ),
	mExitCode( 1 ),
	mStatus( STARTING ),
	mBuflen( 0 ),
	mDefaultFg( GLYPH_COLOR_DEFAULT_FG ),
	mDefaultBg( GLYPH_COLOR_DEFAULT_BG ),
	mDefaultCs( 7 ),
	mDefaultRCs( 0 ),
	mAllowAltScreen( 1 ) {
	memset( mBuf, 0, sizeof( mBuf ) );
	memset( &mSel, 0, sizeof( mSel ) );
	memset( &mCsiescseq, 0, sizeof( mCsiescseq ) );
	memset( &mStrescseq, 0, sizeof( mStrescseq ) );

	int col = mPty->getNumColumns();
	int row = mPty->getNumRows();

	selinit();
	tnew( col, row, historySize );
	if ( display ) {
		display->setCursorMode( TerminalCursorMode::SteadyUnderline );
		display->attach( this );
		loadColors();
	}
	resettitle();
}

TerminalEmulator::~TerminalEmulator() {
	// Nothing can observe the registry anymore: skip clearHistory()'s collection scan.
	mHyperlinks.clear();
	clearHistory();
	for ( int i = 0; i < mTerm.row; i++ ) {
		eeSAFE_FREE( mTerm.line[i] );
		eeSAFE_FREE( mTerm.alt[i] );
	}
	eeSAFE_FREE( mTerm.dirty );
	eeSAFE_FREE( mTerm.tabs );
	eeSAFE_FREE( mStrescseq.buf );

	{
		auto dpy = mDpy.lock();
		if ( dpy )
			dpy->detach( this );
	}
	mProcess->terminate();
}

void TerminalEmulator::logError( const char* msg ) {
	fprintf( stderr, "%s\n", msg );
}

void TerminalEmulator::terminate() {
	if ( mStatus == STARTING || mStatus == RUNNING ) {
		mProcess->terminate();
		mExitCode = 1;
		mStatus = TERMINATED;
		mProgramStatus.onProcessExit();
	}
}

void TerminalEmulator::onProcessExit( int exitCode ) {
	// After the final PTY output, whose done or error must survive, and before the ordered exit
	// event: the UI must never see a stale working state after it.
	mProgramStatus.onProcessExit();
	publishProgramStatus();
	auto dpy = mDpy.lock();
	if ( dpy )
		dpy->onProcessExit( exitCode );
}

void TerminalEmulator::onScrollPositionChange() {
	mKittyGraphics.setViewport( mTerm.scr, mTerm.histlen, mTerm.row );
	auto dpy = mDpy.lock();
	if ( dpy )
		dpy->onScrollPositionChange();
}

void TerminalEmulator::setClipboard( const char* str ) {
	auto dpy = mDpy.lock();
	if ( dpy )
		dpy->setClipboard( str );
}

void TerminalEmulator::loadColors() {
	auto dpy = mDpy.lock();
	if ( dpy )
		dpy->resetColors();
}

int TerminalEmulator::resetColor( int i, const char* name ) {
	auto dpy = mDpy.lock();
	if ( !dpy )
		return 0;

	return dpy->resetColor( i, name );
}

bool TerminalEmulator::isStarting() const {
	return mStatus == STARTING;
}

bool TerminalEmulator::isRunning() const {
	return mStatus == RUNNING;
}

bool TerminalEmulator::hasExited() const {
	return mStatus == TERMINATED;
}

int TerminalEmulator::getExitCode() const {
	return mExitCode;
}

int TerminalEmulator::getHistorySize() const {
	return mTerm.histi;
}

int TerminalEmulator::write( const char* buf, size_t buflen ) {
	return mPty->write( buf, (int)buflen );
}

void TerminalEmulator::resize( int columns, int rows ) {
	resize( columns, rows, mPixelWidth, mPixelHeight );
}

void TerminalEmulator::setHostUIScale( Float scale ) {
	mHostUIScale = scale;
}

void TerminalEmulator::resize( int columns, int rows, int pixelWidth, int pixelHeight ) {
	mPixelWidth = eemax( 0, pixelWidth );
	mPixelHeight = eemax( 0, pixelHeight );
	mKittyGraphics.setCellPixelSize( columns > 0 ? mPixelWidth / columns : 0,
									 rows > 0 ? mPixelHeight / rows : 0 );
	bool is_alt = IS_SET( MODE_ALTSCREEN );

	// Alt doesn't need reflow, we can resize and redraw instantly which looks and feels better
	if ( is_alt ) {
		if ( !mPty->resize( columns, rows, mPixelWidth, mPixelHeight ) ) {
			_die( "Failed to resize pty!" );
			return;
		}
		tresize( columns, rows );
		if ( !mSearchQuery.text.empty() )
			setSearchQuery( mSearchQuery );
		redraw();
		return;
	}

	tresize( columns, rows );
	if ( !mSearchQuery.text.empty() )
		setSearchQuery( mSearchQuery );

	redraw();
	mPendingPtyColumns = columns;
	mPendingPtyRows = rows;
	mPendingPtyPixelWidth = mPixelWidth;
	mPendingPtyPixelHeight = mPixelHeight;
	mPendingPtyResize = true;
	mPendingPtyResizeClock.restart();
}

#define MAX_TTY_READS ( 1024 )

std::intptr_t TerminalEmulator::getPtyWaitHandle() const {
	return mPty ? mPty->getWaitHandle() : -1;
}

bool TerminalEmulator::hasPtyPendingWrites() const {
	return mPty && mPty->hasPendingWrites();
}

bool TerminalEmulator::hasPtyHungUp() const {
	return mPty && mPty->hasHungUp();
}

std::intptr_t TerminalEmulator::getProcessWaitHandle() const {
	return mProcess && isRunning() ? mProcess->getWaitHandle() : -1;
}

Time TerminalEmulator::getMaximumIdleWait() const {
	// Child exit is detected by waitpid() polling, and another process can keep the PTY open after
	// the child exits: bound every wait.
	Time wait = Milliseconds( 250 );
	const auto until = [&wait]( const Clock& clock, Time interval ) {
		wait = eemin( wait, eemax( Time::Zero, interval - clock.getElapsedTime() ) );
	};
	if ( mGlyphReferenceCollectionPending )
		until( mGlyphReferenceGcClock, Seconds( 5 ) );
	if ( mPendingPtyResize )
		until( mPendingPtyResizeClock, Milliseconds( 100 ) );
	if ( mTerm.is_syncing )
		until( mSynchronizedUpdateClock, Seconds( 1 ) );
	if ( mProgramStatus.isLegacyProgressActive() )
		until( mLegacyProgressClock, mLegacyProgressTimeout );
	return eemin( wait, mKittyGraphics.getNextAnimationDelay() );
}

bool TerminalEmulator::update() {
	// Reclaim erased/evicted links even if no further OSC 8 opens arrive. Never scan per frame,
	// and never rescan buffers that received no output since the previous collection.
	if ( mGlyphReferenceCollectionPending &&
		 mGlyphReferenceGcClock.getElapsedTime() >= Seconds( 5 ) )
		collectGlyphReferences();
	if ( mKittyGraphics.updateAnimations() )
		mDirty = true;
	if ( mPendingPtyResize && mPendingPtyResizeClock.getElapsedTime() >= Milliseconds( 100 ) ) {
		mPendingPtyResize = false;

		if ( !mPty->resize( mPendingPtyColumns, mPendingPtyRows, mPendingPtyPixelWidth,
							mPendingPtyPixelHeight ) ) {
			_die( "Failed to resize pty!" );
		}

		redraw();
	}

	// A client that fails to close a synchronized update must not freeze presentation forever.
	if ( mTerm.is_syncing && mSynchronizedUpdateClock.getElapsedTime() >= Seconds( 1 ) ) {
		mTerm.is_syncing = false;
		redraw();
	}

	if ( mProgramStatus.isLegacyProgressActive() &&
		 mLegacyProgressClock.getElapsedTime() >= mLegacyProgressTimeout )
		mProgramStatus.expireLegacyProgress();

	if ( mStatus == TerminalEmulator::STARTING ) {
		mStatus = TerminalEmulator::RUNNING;
	} else if ( mStatus != TerminalEmulator::RUNNING ) {
		if ( mDirty )
			draw();
		publishProgramStatus();

		return true;
	}

	int reads = 0;
	Clock readBudgetClock;
	bool presentationDeadlineReached = false;
	while ( reads < MAX_TTY_READS && ttyread() > 0 ) {
		++reads;
		if ( mPresentationClock.getElapsedTime() >= mPresentationInterval ) {
			presentationDeadlineReached = true;
			break;
		}
		if ( readBudgetClock.getElapsedTime() >= Milliseconds( 4 ) )
			break;
	}
	if ( reads > 0 && ( mHyperlinkBytes != 0 || mClusterCount != 0 ) )
		mGlyphReferenceCollectionPending = true;
	bool readBudgetSaturated =
		reads == MAX_TTY_READS || presentationDeadlineReached ||
		( reads > 0 && readBudgetClock.getElapsedTime() >= Milliseconds( 4 ) );
	if ( mPtyPresentationPending && TerminalSearch::isQuerySearchable( mSearchQuery ) )
		mSearchDirty = true;
	if ( mSearchDirty &&
		 ( !readBudgetSaturated || mSearchRefreshClock.getElapsedTime() >= Milliseconds( 100 ) ) )
		setSearchQuery( mSearchQuery );

	/* Keep presentation decoupled from every PTY read batch. Sustained output publishes on the
	 * host frame deadline, while a drained/idle burst still publishes immediately. */
	bool presentationDue = !readBudgetSaturated || presentationDeadlineReached;
	if ( presentationDue && ( mPtyPresentationPending || mDirty ) ) {
		draw();
		mPtyPresentationPending = false;
	}

	/* Status is published once per drained slice. A producer that never lets the PTY drain still
	 * publishes at about frame rate: a saturated update() returns without waiting, so a report
	 * held back here is never stranded. */
	if ( !readBudgetSaturated || mProgramStatusPublishClock.getElapsedTime() >= Milliseconds( 16 ) )
		publishProgramStatus();

	mProcess->checkExitStatus();

	/* A process may exit while the kernel still has unread PTY output. Keep the
	 * emulator running until a read slice reaches EOF; otherwise the time budget
	 * can truncate the final output of fast-exiting producers. */
	if ( mProcess->hasExited() && !readBudgetSaturated ) {
		mExitCode = mProcess->getExitCode();
		mStatus = TERMINATED;
		// Publish process state together with the final drained frame before the ordered exit
		// event.
		redraw();
		onProcessExit( mExitCode );
	}

	/* A non-blocking read can temporarily catch up with a producer that was blocked writing to the
	 * PTY. Do not enter the worker's 8 ms idle wait immediately after consuming data: give the
	 * producer a scheduling opportunity and probe the PTY once more. This matters for high-volume
	 * protocols such as Kitty graphics, where otherwise every transport chunk can pay one idle
	 * interval after the receiver becomes faster than the sender's wakeup latency. */
	if ( reads > 0 && !readBudgetSaturated ) {
		std::this_thread::yield();
		return false;
	}

	return !readBudgetSaturated;
}

Term::~Term() {
	eeSAFE_FREE( line );
	eeSAFE_FREE( alt );
}

}} // namespace eterm::Terminal
