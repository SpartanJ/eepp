#ifndef ETERM_TERMINALTYPES_HPP
#define ETERM_TERMINALTYPES_HPP
// The MIT License (MIT)

// Copyright (c) 2020 Fredrik A. Kristiansen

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
#pragma once

#include <memory>
#include <stdint.h>
#include <string.h>
#include <string>
#include <string_view>
#include <unordered_map>

using namespace std::literals;

namespace eterm { namespace Terminal {

enum TerminalCursorMode {
	BlinkingBlock = 0,
	BlinkingBlockDefault = 1,
	SteadyBlock = 2,
	BlinkUnderline = 3,
	SteadyUnderline = 4,
	BlinkBar = 5,
	SteadyBar = 6,
	StExtension = 7,
	MAX_CURSOR
};

struct TerminalCursorHelper {
	static TerminalCursorMode modeFromString( std::string_view str ) {
		if ( str == "blinking_block" )
			return TerminalCursorMode::BlinkingBlock;
		if ( str == "steady_block" )
			return TerminalCursorMode::SteadyBlock;
		if ( str == "blink_underline" )
			return TerminalCursorMode::BlinkUnderline;
		if ( str == "steady_underline" )
			return TerminalCursorMode::SteadyUnderline;
		if ( str == "blink_bar" )
			return TerminalCursorMode::BlinkBar;
		if ( str == "steady_bar" )
			return TerminalCursorMode::SteadyBar;
		return TerminalCursorMode::SteadyUnderline;
	}

	static std::string modeToString( TerminalCursorMode mode ) {
		switch ( mode ) {
			case BlinkingBlock:
			case BlinkingBlockDefault:
				return "blinking_block";
			case SteadyBlock:
				return "steady_block";
			case BlinkUnderline:
				return "blink_underline";
			case SteadyUnderline:
				return "steady_underline";
			case BlinkBar:
				return "blink_bar";
			case SteadyBar:
				return "steady_bar";
			case StExtension:
			case MAX_CURSOR:
				break;
		}
		return "steady_underline";
	}

	static std::unordered_map<std::string, TerminalCursorMode> getTerminalCursorModeMap() {
		return {
			{ "blinking_block", TerminalCursorMode::BlinkingBlock },
			{ "steady_block", TerminalCursorMode::SteadyBlock },
			{ "blink_underline", TerminalCursorMode::BlinkUnderline },
			{ "steady_underline", TerminalCursorMode::SteadyUnderline },
			{ "blink_bar", TerminalCursorMode::BlinkBar },
			{ "steady_bar", TerminalCursorMode::SteadyBar },
		};
	}
};

enum TerminalWinMode {
	MODE_VISIBLE = 1 << 0,
	MODE_FOCUSED = 1 << 1,
	MODE_APPKEYPAD = 1 << 2,
	MODE_MOUSEBTN = 1 << 3,
	MODE_MOUSEMOTION = 1 << 4,
	MODE_REVERSE = 1 << 5,
	MODE_KBDLOCK = 1 << 6,
	MODE_HIDE = 1 << 7,
	MODE_APPCURSOR = 1 << 8,
	MODE_MOUSESGR = 1 << 9,
	MODE_8BIT = 1 << 10,
	MODE_BLINK = 1 << 11,
	MODE_FBLINK = 1 << 12,
	MODE_FOCUS = 1 << 13,
	MODE_MOUSEX10 = 1 << 14,
	MODE_MOUSEMANY = 1 << 15,
	MODE_BRCKTPASTE = 1 << 16,
	MODE_NUMLOCK = 1 << 17,
	MODE_ALTSCRROLL = 1 << 18,
	MODE_MOUSESGR_PIXELS = 1 << 19,
	MODE_MOUSE = MODE_MOUSEBTN | MODE_MOUSEMOTION | MODE_MOUSEX10 | MODE_MOUSEMANY,
};

enum TerminalGlyphAttribute {
	ATTR_NULL = 0,
	ATTR_BOLD = 1 << 0,
	ATTR_FAINT = 1 << 1,
	ATTR_ITALIC = 1 << 2,
	ATTR_UNDERLINE = 1 << 3,
	ATTR_BLINK = 1 << 4,
	ATTR_REVERSE = 1 << 5,
	ATTR_INVISIBLE = 1 << 6,
	ATTR_STRUCK = 1 << 7,
	ATTR_WRAP = 1 << 8,
	ATTR_WIDE = 1 << 9,
	ATTR_WDUMMY = 1 << 10,
	ATTR_BOXDRAW = 1 << 11,
	ATTR_EMOJI = 1 << 12,
	ATTR_SEARCH_MATCH = 1 << 13,
	ATTR_SEARCH_ACTIVE = 1 << 14,
	/* With ATTR_WRAP: the last column left blank when a wide character (or a cluster that widens)
	 * moved to the next row. Not text: link detection skips it. */
	ATTR_WRAP_PADDING = 1 << 15,
	ATTR_BOLD_FAINT = ATTR_BOLD | ATTR_FAINT,
};

enum TerminalSelectionMode { SEL_IDLE = 0, SEL_EMPTY = 1, SEL_READY = 2 };

enum TerminalSelectionType { SEL_KEEP_TYPE = 0, SEL_REGULAR = 1, SEL_RECTANGULAR = 2 };

enum TerminalSelectionSnap { SNAP_WORD = 1, SNAP_LINE = 2 };

typedef unsigned char uchar;
typedef unsigned int uint;
typedef unsigned long ulong;
typedef unsigned short ushort;

typedef uint_least32_t Rune;

struct TerminalGlyph {
	Rune u{ 0 };		/* character code */
	uint32_t mode{ 0 }; /* attribute flags */
	uint32_t fg{ 0 };	/* foreground  */
	uint32_t bg{ 0 };	/* background  */

	bool operator==( const TerminalGlyph& r ) {
		return u == r.u && mode == r.mode && fg == r.fg && bg == r.bg;
	}

	bool operator!=( const TerminalGlyph& r ) { return !( *this == r ); }
};

// Bits 0..15 belong to attributes. Keep bit 31 clear for legacy
// signed mode consumers. Hyperlink identity travels with glyph copies, history and reflow.
constexpr uint32_t GLYPH_LINK_SHIFT = 16;
constexpr uint32_t GLYPH_LINK_MAX = 0x7FFFu;
constexpr uint32_t GLYPH_LINK_MASK = GLYPH_LINK_MAX << GLYPH_LINK_SHIFT;
constexpr uint32_t GLYPH_ATTRIBUTE_MASK = 0xFFFFu;
// Default colors must remain distinct from explicit ANSI palette entries 7 and 0.
constexpr uint32_t GLYPH_COLOR_DEFAULT_FG = 258;
constexpr uint32_t GLYPH_COLOR_DEFAULT_BG = 259;
static_assert( sizeof( TerminalGlyph ) == 16, "Terminal glyphs must remain 16 bytes" );
static_assert( ( GLYPH_LINK_MASK & GLYPH_ATTRIBUTE_MASK ) == 0 );
static_assert( ( ATTR_WRAP_PADDING & ~GLYPH_ATTRIBUTE_MASK ) == 0 );

inline uint16_t glyphLinkId( const TerminalGlyph& glyph ) {
	return static_cast<uint16_t>( ( glyph.mode & GLYPH_LINK_MASK ) >> GLYPH_LINK_SHIFT );
}

inline void setGlyphLinkId( TerminalGlyph& glyph, uint16_t id ) {
	glyph.mode = ( glyph.mode & ~GLYPH_LINK_MASK ) |
				 ( ( static_cast<uint32_t>( id ) << GLYPH_LINK_SHIFT ) & GLYPH_LINK_MASK );
}

/* Grapheme clusters. A cell whose codepoint is GLYPH_CLUSTER_BASE + id shows the cluster with that
 * ID: its codepoints, base first, are in the worker's registry (TerminalEmulator::getCluster()) and
 * in snapshots (TerminalSnapshot::findCluster()). Values above U+10FFFF are never codepoints. */
constexpr Rune GLYPH_CLUSTER_BASE = 0x110000;

inline bool isGlyphCluster( const TerminalGlyph& glyph ) {
	return glyph.u >= GLYPH_CLUSTER_BASE;
}

inline uint32_t glyphClusterId( const TerminalGlyph& glyph ) {
	return glyph.u - GLYPH_CLUSTER_BASE;
}

// A cluster's codepoints, base first. Shared with snapshots like hyperlink URIs: the worker can
// reclaim and reuse an ID while the UI still displays it.
using TerminalCluster = std::shared_ptr<const std::u32string>;

struct TerminalHyperlink {
	// Shared with snapshots: the worker can reclaim and reuse an ID while the UI still displays it.
	std::shared_ptr<const std::string> uri;
	std::string externalId;
};

typedef TerminalGlyph* Line;

union TerminalArg {
	int i;
	uint ui;
	float f;
	const void* v;
	const char* s;

	TerminalArg() { memset( this, 0, sizeof( *this ) ); }
	TerminalArg( int x ) { i = x; }
	TerminalArg( uint x ) { ui = x; }
	TerminalArg( float x ) { f = x; }
	TerminalArg( const void* x ) { v = x; }
	TerminalArg( const char* x ) { s = x; }
};

enum TermMode {
	MODE_WRAP = 1 << 0,
	MODE_INSERT = 1 << 1,
	MODE_ALTSCREEN = 1 << 2,
	MODE_CRLF = 1 << 3,
	MODE_ECHO = 1 << 4,
	MODE_PRINT = 1 << 5,
	MODE_UTF8 = 1 << 6,
	MODE_GRAPHEME = 1 << 7, /* DEC mode 2027: Unicode grapheme clustering and widths */
};

enum TerminalCursorMovement { CURSOR_SAVE, CURSOR_LOAD };

enum TerminalCursorState { CURSOR_DEFAULT = 0, CURSOR_WRAPNEXT = 1, CURSOR_ORIGIN = 2 };

enum TerminalCharset { CS_GRAPHIC0, CS_GRAPHIC1, CS_UK, CS_USA, CS_MULTI, CS_GER, CS_FIN };

enum TerminalEscapeState {
	ESC_START = 1,
	ESC_CSI = 2,
	ESC_STR = 4, /* DCS, OSC, PM, APC */
	ESC_ALTCHARSET = 8,
	ESC_STR_END = 16, /* a final string was encountered */
	ESC_TEST = 32,	  /* Enter in test mode */
	ESC_UTF8 = 64,
};

struct TerminalCursor {
	TerminalGlyph attr; /* current char attributes */
	int x{ 0 };
	int y{ 0 };
	char state{ 0 };
};

struct TerminalSelection {
	int mode;
	int type;
	int snap;
	/*
	 * Selection variables:
	 * nb – normalized coordinates of the beginning of the selection
	 * ne – normalized coordinates of the end of the selection
	 * ob – original coordinates of the beginning of the selection
	 * oe – original coordinates of the end of the selection
	 */
	struct {
		int x, y;
	} nb, ne, ob, oe;

	int alt;
};

}} // namespace eterm::Terminal

#endif
