#include <eterm/terminal/terminaldisplay.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <eepp/core/small_vector.hpp>
#include <eepp/core/uri.hpp>
#include <eepp/graphics/fontservice.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/clippingmask.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/textlayout.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/math/math.hpp>
#include <eepp/system/color.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/window.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/input.hpp>
#include <eterm/system/processfactory.hpp>
#include <eterm/terminal/boxdrawdata.hpp>
#include <eterm/terminal/kittygraphicsrenderer.hpp>
#include <eterm/terminal/terminallinks.hpp>
#include <limits.h>

namespace eterm { namespace Terminal {

// Allocate presentation caches only after the first hover. Plain terminal output pays no
// per-cell metadata, text shaping, or hover-range allocation cost.
struct TerminalDisplay::HyperlinkHover {
	Text preview;
	SmallVector<LinkSpan, 4> spans;
	// The previewed address: the shared snapshot URI of an OSC 8 link, or a detected link's.
	std::shared_ptr<const std::string> uri;
	Uint64 generation{ 0 };
	Float previewWidth{ -1 };
	uint16_t id{ 0 }; // OSC 8 link ID; 0 for a detected link.
	bool active{ false };
	bool detected{ false };
};

#define BETWEEN( x, a, b ) ( ( a ) <= ( x ) && ( x ) <= ( b ) )
#define IS_SET( flag ) ( ( mMode & ( flag ) ) != 0 )
#define DIV( n, d ) ( ( ( n ) + ( d ) / 2.0f ) / ( d ) )
#define DIVI( n, d ) ( ( ( n ) + ( d ) / 2 ) / ( d ) )

static constexpr auto SELECTION_AUTO_SCROLL_INTERVAL = Milliseconds( 16 );

TerminalKeyMap::TerminalKeyMap( const TerminalKey keys[], size_t keysLen,
								const TerminalScancode platformKeys[], size_t platformKeysLen,
								const TerminalShortcut shortcuts[], size_t shortcutsLen,
								const TerminalMouseShortcut mouseShortcuts[],
								size_t mouseShortcutsLen ) {
	mKeyMap.reserve( keysLen );
	for ( size_t i = 0; i < keysLen; i++ ) {
		auto& e = mKeyMap[keys[i].keysym];
		e.push_back( { keys[i].mask, keys[i].string, keys[i].appkey, keys[i].appcursor } );
	}

	mPlatformKeyMap.reserve( platformKeysLen );
	for ( size_t i = 0; i < platformKeysLen; i++ ) {
		auto& e = mPlatformKeyMap[platformKeys[i].scancode];
		e.push_back( { platformKeys[i].mask, platformKeys[i].string, platformKeys[i].appkey,
					   platformKeys[i].appcursor } );
	}

	mShortcuts.reserve( shortcutsLen );
	for ( size_t i = 0; i < shortcutsLen; i++ ) {
		auto& e = mShortcuts[shortcuts[i].keysym];
		e.push_back( { shortcuts[i].mask, shortcuts[i].action, shortcuts[i].appkey,
					   shortcuts[i].appcursor, shortcuts[i].altscrn } );
	}

	mMouseShortcuts.reserve( mouseShortcutsLen );
	for ( size_t i = 0; i < mouseShortcutsLen; i++ ) {
		auto& e = mMouseShortcuts[mouseShortcuts[i].button];
		e.push_back( { mouseShortcuts[i].mask, mouseShortcuts[i].action, mouseShortcuts[i].appkey,
					   mouseShortcuts[i].appcursor, mouseShortcuts[i].altscrn } );
	}
}

static TerminalShortcut shortcuts[] = {
	{ KEY_INSERT, KEYMOD_SHIFT, TerminalShortcutAction::PASTE_SELECTION, 0, 0 },
	{ KEY_PAGEUP, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLUP_SCREEN, 0, 0, -1 },
	{ KEY_PAGEDOWN, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLDOWN_SCREEN, 0, 0, -1 },
	{ KEY_UP, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLUP_ROW, 0, 0, -1 },
	{ KEY_DOWN, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLDOWN_ROW, 0, 0, -1 },
	{ KEY_HOME, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLUP_HISTORY, 0, 0, -1 },
	{ KEY_END, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLDOWN_HISTORY, 0, 0, -1 },
};

static TerminalMouseShortcut mouseShortcuts[] = {
	{ EE_BUTTON_WUMASK, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLUP_SCREEN, 0, 0, -1 },
	{ EE_BUTTON_WDMASK, KEYMOD_SHIFT, TerminalShortcutAction::SCROLLDOWN_SCREEN, 0, 0, -1 },
	{ EE_BUTTON_WUMASK, 0, TerminalShortcutAction::SCROLLUP_ROW, 0, 0, -1 },
	{ EE_BUTTON_WDMASK, 0, TerminalShortcutAction::SCROLLDOWN_ROW, 0, 0, -1 },
	{ EE_BUTTON_WUMASK, KEYMOD_CTRL, TerminalShortcutAction::FONTSIZE_GROW, 0, 0, 0 },
	{ EE_BUTTON_WDMASK, KEYMOD_CTRL, TerminalShortcutAction::FONTSIZE_SHRINK, 0, 0, 0 },
	{ EE_BUTTON_MMASK, 0, TerminalShortcutAction::PASTE_SELECTION, 0, 0, -1 },
};

static TerminalKey keys[] = {
	/* keysym           mask            string      appkey appcursor */
	{ KEY_KP_ENTER, KEYMOD_CTRL_SHIFT_ALT_META, "\033OM", +2, 0 },
	{ KEY_KP_ENTER, KEYMOD_CTRL_SHIFT_ALT_META, "\r", -1, 0 },

	{ KEY_UP, KEYMOD_SHIFT, "\033[1;2A", 0, 0 },
	{ KEY_UP, KEYMOD_LALT, "\033[1;3A", 0, 0 },
	{ KEY_UP, KEYMOD_SHIFT | KEYMOD_LALT, "\033[1;4A", 0, 0 },
	{ KEY_UP, KEYMOD_CTRL, "\033[1;5A", 0, 0 },
	{ KEY_UP, KEYMOD_SHIFT | KEYMOD_CTRL, "\033[1;6A", 0, 0 },
	{ KEY_UP, KEYMOD_CTRL | KEYMOD_LALT, "\033[1;7A", 0, 0 },
	{ KEY_UP, KEYMOD_SHIFT | KEYMOD_CTRL | KEYMOD_LALT, "\033[1;8A", 0, 0 },
	{ KEY_UP, KEYMOD_CTRL_SHIFT_ALT_META, "\033[A", 0, -1 },
	{ KEY_UP, KEYMOD_CTRL_SHIFT_ALT_META, "\033OA", 0, +1 },
	{ KEY_DOWN, KEYMOD_SHIFT, "\033[1;2B", 0, 0 },
	{ KEY_DOWN, KEYMOD_LALT, "\033[1;3B", 0, 0 },
	{ KEY_DOWN, KEYMOD_SHIFT | KEYMOD_LALT, "\033[1;4B", 0, 0 },
	{ KEY_DOWN, KEYMOD_CTRL, "\033[1;5B", 0, 0 },
	{ KEY_DOWN, KEYMOD_SHIFT | KEYMOD_CTRL, "\033[1;6B", 0, 0 },
	{ KEY_DOWN, KEYMOD_CTRL | KEYMOD_LALT, "\033[1;7B", 0, 0 },
	{ KEY_DOWN, KEYMOD_SHIFT | KEYMOD_CTRL | KEYMOD_LALT, "\033[1;8B", 0, 0 },
	{ KEY_DOWN, KEYMOD_CTRL_SHIFT_ALT_META, "\033[B", 0, -1 },
	{ KEY_DOWN, KEYMOD_CTRL_SHIFT_ALT_META, "\033OB", 0, +1 },
	{ KEY_LEFT, KEYMOD_SHIFT, "\033[1;2D", 0, 0 },
	{ KEY_LEFT, KEYMOD_LALT, "\033[1;3D", 0, 0 },
	{ KEY_LEFT, KEYMOD_SHIFT | KEYMOD_LALT, "\033[1;4D", 0, 0 },
	{ KEY_LEFT, KEYMOD_CTRL, "\033[1;5D", 0, 0 },
	{ KEY_LEFT, KEYMOD_SHIFT | KEYMOD_CTRL, "\033[1;6D", 0, 0 },
	{ KEY_LEFT, KEYMOD_CTRL | KEYMOD_LALT, "\033[1;7D", 0, 0 },
	{ KEY_LEFT, KEYMOD_SHIFT | KEYMOD_CTRL | KEYMOD_LALT, "\033[1;8D", 0, 0 },
	{ KEY_LEFT, KEYMOD_CTRL_SHIFT_ALT_META, "\033[D", 0, -1 },
	{ KEY_LEFT, KEYMOD_CTRL_SHIFT_ALT_META, "\033OD", 0, +1 },
	{ KEY_RIGHT, KEYMOD_SHIFT, "\033[1;2C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_LALT, "\033[1;3C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_SHIFT | KEYMOD_LALT, "\033[1;4C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_CTRL, "\033[1;5C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_SHIFT | KEYMOD_CTRL, "\033[1;6C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_CTRL | KEYMOD_LALT, "\033[1;7C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_SHIFT | KEYMOD_CTRL | KEYMOD_LALT, "\033[1;8C", 0, 0 },
	{ KEY_RIGHT, KEYMOD_CTRL_SHIFT_ALT_META, "\033[C", 0, -1 },
	{ KEY_RIGHT, KEYMOD_CTRL_SHIFT_ALT_META, "\033OC", 0, +1 },
	{ KEY_TAB, KEYMOD_SHIFT, "\033[Z", 0, 0 },
	{ KEY_TAB, KEYMOD_CTRL_SHIFT_ALT_META, "\t", 0, 0 },
	{ KEY_RETURN, KEYMOD_LALT, "\033\r", 0, 0 },
	{ KEY_RETURN, KEYMOD_CTRL_SHIFT_ALT_META, "\r", 0, 0 },
	{ KEY_INSERT, KEYMOD_SHIFT, "\033[4l", -1, 0 },
	{ KEY_INSERT, KEYMOD_SHIFT, "\033[2;2~", +1, 0 },
	{ KEY_INSERT, KEYMOD_CTRL, "\033[L", -1, 0 },
	{ KEY_INSERT, KEYMOD_CTRL, "\033[2;5~", +1, 0 },
	{ KEY_INSERT, KEYMOD_CTRL_SHIFT_ALT_META, "\033[4h", -1, 0 },
	{ KEY_INSERT, KEYMOD_CTRL_SHIFT_ALT_META, "\033[2~", +1, 0 },
	{ KEY_DELETE, KEYMOD_CTRL, "\033[M", -1, 0 },
	{ KEY_DELETE, KEYMOD_CTRL, "\033[3;5~", +1, 0 },
	{ KEY_DELETE, KEYMOD_SHIFT, "\033[2K", -1, 0 },
	{ KEY_DELETE, KEYMOD_SHIFT, "\033[3;2~", +1, 0 },
	{ KEY_DELETE, KEYMOD_CTRL_SHIFT_ALT_META, "\033[3~", -1, 0 },
	{ KEY_DELETE, KEYMOD_CTRL_SHIFT_ALT_META, "\033[3~", +1, 0 },
	{ KEY_BACKSPACE, KEYMOD_NONE, "\177", 0, 0 },
	{ KEY_BACKSPACE, KEYMOD_LALT, "\033\177", 0, 0 },
	/* Ctrl+Backspace is ^H, as in xterm and Ghostty: line editors bind it to deleting a word. */
	{ KEY_BACKSPACE, KEYMOD_CTRL, "\010", 0, 0 },
	{ KEY_BACKSPACE, KEYMOD_CTRL | KEYMOD_SHIFT, "\010", 0, 0 },
	{ KEY_BACKSPACE, KEYMOD_CTRL | KEYMOD_LALT, "\033\010", 0, 0 },
	{ KEY_HOME, KEYMOD_SHIFT, "\033[2J", 0, -1 },
	{ KEY_HOME, KEYMOD_SHIFT, "\033[1;2H", 0, +1 },
	{ KEY_HOME, KEYMOD_CTRL_SHIFT_ALT_META, "\033[H", 0, -1 },
	{ KEY_HOME, KEYMOD_CTRL_SHIFT_ALT_META, "\033[1~", 0, +1 },
	{ KEY_END, KEYMOD_CTRL, "\033[J", -1, 0 },
	{ KEY_END, KEYMOD_CTRL, "\033[1;5F", +1, 0 },
	{ KEY_END, KEYMOD_SHIFT, "\033[K", -1, 0 },
	{ KEY_END, KEYMOD_SHIFT, "\033[1;2F", +1, 0 },
	{ KEY_END, KEYMOD_CTRL_SHIFT_ALT_META, "\033[4~", 0, 0 },
	{ KEY_ESCAPE, KEYMOD_CTRL_SHIFT_ALT_META, "\033", 0, 0 },

	{ KEY_PAGEUP, KEYMOD_NONE, "\033[5~", 0, 0 },
	{ KEY_PAGEDOWN, KEYMOD_NONE, "\033[6~", 0, 0 },
};

static TerminalScancode platformKeys[] = {
	{ SCANCODE_RETURN, KEYMOD_CTRL_SHIFT_ALT_META, "\r", 0, 0 },
	{ SCANCODE_PRIOR, KEYMOD_CTRL, "\033[5;5~", 0, 0 },

	{ SCANCODE_PRIOR, KEYMOD_CTRL, "\033[5;5~", 0, 0 },
	{ SCANCODE_PRIOR, KEYMOD_SHIFT, "\033[5;2~", 0, 0 },
	{ SCANCODE_PRIOR, KEYMOD_CTRL_SHIFT_ALT_META, "\033[5~", 0, 0 },

	{ SCANCODE_KP_BACKSPACE, KEYMOD_CTRL, "\033[M", -1, 0 },
	{ SCANCODE_KP_BACKSPACE, KEYMOD_CTRL, "\033[3;5~", +1, 0 },
	{ SCANCODE_KP_BACKSPACE, KEYMOD_SHIFT, "\033[2K", -1, 0 },
	{ SCANCODE_KP_BACKSPACE, KEYMOD_SHIFT, "\033[3;2~", +1, 0 },
	{ SCANCODE_KP_BACKSPACE, KEYMOD_CTRL_SHIFT_ALT_META, "\033[P", -1, 0 },
	{ SCANCODE_KP_BACKSPACE, KEYMOD_CTRL_SHIFT_ALT_META, "\033[3~", +1, 0 },

	{ SCANCODE_KP_MINUS, KEYMOD_CTRL_SHIFT_ALT_META, "\033Om", +2, 0 },
	{ SCANCODE_KP_DECIMAL, KEYMOD_CTRL_SHIFT_ALT_META, "\033On", +2, 0 },
	{ SCANCODE_KP_DIVIDE, KEYMOD_CTRL_SHIFT_ALT_META, "\033Oo", +2, 0 },
	{ SCANCODE_KP_MULTIPLY, KEYMOD_CTRL_SHIFT_ALT_META, "\033Oj", +2, 0 },
	{ SCANCODE_KP_PLUS, KEYMOD_CTRL_SHIFT_ALT_META, "\033Ok", +2, 0 },

	{ SCANCODE_F1, KEYMOD_NONE, "\033OP", 0, 0 },
	{ SCANCODE_F1, /* F13 */ KEYMOD_SHIFT, "\033[1;2P", 0, 0 },
	{ SCANCODE_F1, /* F25 */ KEYMOD_CTRL, "\033[1;5P", 0, 0 },
	{ SCANCODE_F1, /* F37 */ KEYMOD_META, "\033[1;6P", 0, 0 },
	{ SCANCODE_F1, /* F49 */ KEYMOD_LALT, "\033[1;3P", 0, 0 },
	{ SCANCODE_F1, /* F61 */ KEYMOD_RALT, "\033[1;4P", 0, 0 },
	{ SCANCODE_F2, KEYMOD_NONE, "\033OQ", 0, 0 },
	{ SCANCODE_F2, /* F14 */ KEYMOD_SHIFT, "\033[1;2Q", 0, 0 },
	{ SCANCODE_F2, /* F26 */ KEYMOD_CTRL, "\033[1;5Q", 0, 0 },
	{ SCANCODE_F2, /* F38 */ KEYMOD_META, "\033[1;6Q", 0, 0 },
	{ SCANCODE_F2, /* F50 */ KEYMOD_LALT, "\033[1;3Q", 0, 0 },
	{ SCANCODE_F2, /* F62 */ KEYMOD_RALT, "\033[1;4Q", 0, 0 },
	{ SCANCODE_F3, KEYMOD_NONE, "\033OR", 0, 0 },
	{ SCANCODE_F3, /* F15 */ KEYMOD_SHIFT, "\033[1;2R", 0, 0 },
	{ SCANCODE_F3, /* F27 */ KEYMOD_CTRL, "\033[1;5R", 0, 0 },
	{ SCANCODE_F3, /* F39 */ KEYMOD_META, "\033[1;6R", 0, 0 },
	{ SCANCODE_F3, /* F51 */ KEYMOD_LALT, "\033[1;3R", 0, 0 },
	{ SCANCODE_F3, /* F63 */ KEYMOD_RALT, "\033[1;4R", 0, 0 },
	{ SCANCODE_F4, KEYMOD_NONE, "\033OS", 0, 0 },
	{ SCANCODE_F4, /* F16 */ KEYMOD_SHIFT, "\033[1;2S", 0, 0 },
	{ SCANCODE_F4, /* F28 */ KEYMOD_CTRL, "\033[1;5S", 0, 0 },
	{ SCANCODE_F4, /* F40 */ KEYMOD_META, "\033[1;6S", 0, 0 },
	{ SCANCODE_F4, /* F52 */ KEYMOD_LALT, "\033[1;3S", 0, 0 },
	{ SCANCODE_F5, KEYMOD_NONE, "\033[15~", 0, 0 },
	{ SCANCODE_F5, /* F17 */ KEYMOD_SHIFT, "\033[15;2~", 0, 0 },
	{ SCANCODE_F5, /* F29 */ KEYMOD_CTRL, "\033[15;5~", 0, 0 },
	{ SCANCODE_F5, /* F41 */ KEYMOD_META, "\033[15;6~", 0, 0 },
	{ SCANCODE_F5, /* F53 */ KEYMOD_LALT, "\033[15;3~", 0, 0 },
	{ SCANCODE_F6, KEYMOD_NONE, "\033[17~", 0, 0 },
	{ SCANCODE_F6, /* F18 */ KEYMOD_SHIFT, "\033[17;2~", 0, 0 },
	{ SCANCODE_F6, /* F30 */ KEYMOD_CTRL, "\033[17;5~", 0, 0 },
	{ SCANCODE_F6, /* F42 */ KEYMOD_META, "\033[17;6~", 0, 0 },
	{ SCANCODE_F6, /* F54 */ KEYMOD_LALT, "\033[17;3~", 0, 0 },
	{ SCANCODE_F7, KEYMOD_NONE, "\033[18~", 0, 0 },
	{ SCANCODE_F7, /* F19 */ KEYMOD_SHIFT, "\033[18;2~", 0, 0 },
	{ SCANCODE_F7, /* F31 */ KEYMOD_CTRL, "\033[18;5~", 0, 0 },
	{ SCANCODE_F7, /* F43 */ KEYMOD_META, "\033[18;6~", 0, 0 },
	{ SCANCODE_F7, /* F55 */ KEYMOD_LALT, "\033[18;3~", 0, 0 },
	{ SCANCODE_F8, KEYMOD_NONE, "\033[19~", 0, 0 },
	{ SCANCODE_F8, /* F20 */ KEYMOD_SHIFT, "\033[19;2~", 0, 0 },
	{ SCANCODE_F8, /* F32 */ KEYMOD_CTRL, "\033[19;5~", 0, 0 },
	{ SCANCODE_F8, /* F44 */ KEYMOD_META, "\033[19;6~", 0, 0 },
	{ SCANCODE_F8, /* F56 */ KEYMOD_LALT, "\033[19;3~", 0, 0 },
	{ SCANCODE_F9, KEYMOD_NONE, "\033[20~", 0, 0 },
	{ SCANCODE_F9, /* F21 */ KEYMOD_SHIFT, "\033[20;2~", 0, 0 },
	{ SCANCODE_F9, /* F33 */ KEYMOD_CTRL, "\033[20;5~", 0, 0 },
	{ SCANCODE_F9, /* F45 */ KEYMOD_META, "\033[20;6~", 0, 0 },
	{ SCANCODE_F9, /* F57 */ KEYMOD_LALT, "\033[20;3~", 0, 0 },
	{ SCANCODE_F10, KEYMOD_NONE, "\033[21~", 0, 0 },
	{ SCANCODE_F10, /* F22 */ KEYMOD_SHIFT, "\033[21;2~", 0, 0 },
	{ SCANCODE_F10, /* F34 */ KEYMOD_CTRL, "\033[21;5~", 0, 0 },
	{ SCANCODE_F10, /* F46 */ KEYMOD_META, "\033[21;6~", 0, 0 },
	{ SCANCODE_F10, /* F58 */ KEYMOD_LALT, "\033[21;3~", 0, 0 },
	{ SCANCODE_F11, KEYMOD_NONE, "\033[23~", 0, 0 },
	{ SCANCODE_F11, /* F23 */ KEYMOD_SHIFT, "\033[23;2~", 0, 0 },
	{ SCANCODE_F11, /* F35 */ KEYMOD_CTRL, "\033[23;5~", 0, 0 },
	{ SCANCODE_F11, /* F47 */ KEYMOD_META, "\033[23;6~", 0, 0 },
	{ SCANCODE_F11, /* F59 */ KEYMOD_LALT, "\033[23;3~", 0, 0 },
	{ SCANCODE_F12, KEYMOD_NONE, "\033[24~", 0, 0 },
	{ SCANCODE_F12, /* F24 */ KEYMOD_SHIFT, "\033[24;2~", 0, 0 },
	{ SCANCODE_F12, /* F36 */ KEYMOD_CTRL, "\033[24;5~", 0, 0 },
	{ SCANCODE_F12, /* F48 */ KEYMOD_META, "\033[24;6~", 0, 0 },
	{ SCANCODE_F12, /* F60 */ KEYMOD_LALT, "\033[24;3~", 0, 0 },
	{ SCANCODE_F13, KEYMOD_NONE, "\033[1;2P", 0, 0 },
	{ SCANCODE_F14, KEYMOD_NONE, "\033[1;2Q", 0, 0 },
	{ SCANCODE_F15, KEYMOD_NONE, "\033[1;2R", 0, 0 },
	{ SCANCODE_F16, KEYMOD_NONE, "\033[1;2S", 0, 0 },
	{ SCANCODE_F17, KEYMOD_NONE, "\033[15;2~", 0, 0 },
	{ SCANCODE_F18, KEYMOD_NONE, "\033[17;2~", 0, 0 },
	{ SCANCODE_F19, KEYMOD_NONE, "\033[18;2~", 0, 0 },
	{ SCANCODE_F20, KEYMOD_NONE, "\033[19;2~", 0, 0 },
	{ SCANCODE_F21, KEYMOD_NONE, "\033[20;2~", 0, 0 },
	{ SCANCODE_F22, KEYMOD_NONE, "\033[21;2~", 0, 0 },
	{ SCANCODE_F23, KEYMOD_NONE, "\033[23;2~", 0, 0 },
	{ SCANCODE_F24, KEYMOD_NONE, "\033[24;2~", 0, 0 },

	{ SCANCODE_KP_0, KEYMOD_CTRL_SHIFT_ALT_META, "\033Op", +2, 0 },
	{ SCANCODE_KP_1, KEYMOD_CTRL_SHIFT_ALT_META, "\033Oq", +2, 0 },
	{ SCANCODE_KP_2, KEYMOD_CTRL_SHIFT_ALT_META, "\033Or", +2, 0 },
	{ SCANCODE_KP_3, KEYMOD_CTRL_SHIFT_ALT_META, "\033Os", +2, 0 },
	{ SCANCODE_KP_4, KEYMOD_CTRL_SHIFT_ALT_META, "\033Ot", +2, 0 },
	{ SCANCODE_KP_5, KEYMOD_CTRL_SHIFT_ALT_META, "\033Ou", +2, 0 },
	{ SCANCODE_KP_6, KEYMOD_CTRL_SHIFT_ALT_META, "\033Ov", +2, 0 },
	{ SCANCODE_KP_7, KEYMOD_CTRL_SHIFT_ALT_META, "\033Ow", +2, 0 },
	{ SCANCODE_KP_8, KEYMOD_CTRL_SHIFT_ALT_META, "\033Ox", +2, 0 },
	{ SCANCODE_KP_9, KEYMOD_CTRL_SHIFT_ALT_META, "\033Oy", +2, 0 } };

TerminalKeyMap terminalKeyMap{
	keys,	   eeARRAY_SIZE( keys ),	  platformKeys,	  eeARRAY_SIZE( platformKeys ),
	shortcuts, eeARRAY_SIZE( shortcuts ), mouseShortcuts, eeARRAY_SIZE( mouseShortcuts ) };

// This is the default Xterm palette
static const Color colormapped[256] = {
	Color( 0, 0, 0 ),		Color( 128, 0, 0 ),		Color( 0, 128, 0 ),
	Color( 128, 128, 0 ),	Color( 0, 0, 128 ),		Color( 128, 0, 128 ),
	Color( 0, 128, 128 ),	Color( 192, 192, 192 ), Color( 128, 128, 128 ),
	Color( 255, 0, 0 ),		Color( 0, 255, 0 ),		Color( 255, 255, 0 ),
	Color( 0, 0, 255 ),		Color( 255, 0, 255 ),	Color( 0, 255, 255 ),
	Color( 255, 255, 255 ), Color( 0, 0, 0 ),		Color( 0, 0, 95 ),
	Color( 0, 0, 135 ),		Color( 0, 0, 175 ),		Color( 0, 0, 215 ),
	Color( 0, 0, 255 ),		Color( 0, 95, 0 ),		Color( 0, 95, 95 ),
	Color( 0, 95, 135 ),	Color( 0, 95, 175 ),	Color( 0, 95, 215 ),
	Color( 0, 95, 255 ),	Color( 0, 135, 0 ),		Color( 0, 135, 95 ),
	Color( 0, 135, 135 ),	Color( 0, 135, 175 ),	Color( 0, 135, 215 ),
	Color( 0, 135, 255 ),	Color( 0, 175, 0 ),		Color( 0, 175, 95 ),
	Color( 0, 175, 135 ),	Color( 0, 175, 175 ),	Color( 0, 175, 215 ),
	Color( 0, 175, 255 ),	Color( 0, 215, 0 ),		Color( 0, 215, 95 ),
	Color( 0, 215, 135 ),	Color( 0, 215, 175 ),	Color( 0, 215, 215 ),
	Color( 0, 215, 255 ),	Color( 0, 255, 0 ),		Color( 0, 255, 95 ),
	Color( 0, 255, 135 ),	Color( 0, 255, 175 ),	Color( 0, 255, 215 ),
	Color( 0, 255, 255 ),	Color( 95, 0, 0 ),		Color( 95, 0, 95 ),
	Color( 95, 0, 135 ),	Color( 95, 0, 175 ),	Color( 95, 0, 215 ),
	Color( 95, 0, 255 ),	Color( 95, 95, 0 ),		Color( 95, 95, 95 ),
	Color( 95, 95, 135 ),	Color( 95, 95, 175 ),	Color( 95, 95, 215 ),
	Color( 95, 95, 255 ),	Color( 95, 135, 0 ),	Color( 95, 135, 95 ),
	Color( 95, 135, 135 ),	Color( 95, 135, 175 ),	Color( 95, 135, 215 ),
	Color( 95, 135, 255 ),	Color( 95, 175, 0 ),	Color( 95, 175, 95 ),
	Color( 95, 175, 135 ),	Color( 95, 175, 175 ),	Color( 95, 175, 215 ),
	Color( 95, 175, 255 ),	Color( 95, 215, 0 ),	Color( 95, 215, 95 ),
	Color( 95, 215, 135 ),	Color( 95, 215, 175 ),	Color( 95, 215, 215 ),
	Color( 95, 215, 255 ),	Color( 95, 255, 0 ),	Color( 95, 255, 95 ),
	Color( 95, 255, 135 ),	Color( 95, 255, 175 ),	Color( 95, 255, 215 ),
	Color( 95, 255, 255 ),	Color( 135, 0, 0 ),		Color( 135, 0, 95 ),
	Color( 135, 0, 135 ),	Color( 135, 0, 175 ),	Color( 135, 0, 215 ),
	Color( 135, 0, 255 ),	Color( 135, 95, 0 ),	Color( 135, 95, 95 ),
	Color( 135, 95, 135 ),	Color( 135, 95, 175 ),	Color( 135, 95, 215 ),
	Color( 135, 95, 255 ),	Color( 135, 135, 0 ),	Color( 135, 135, 95 ),
	Color( 135, 135, 135 ), Color( 135, 135, 175 ), Color( 135, 135, 215 ),
	Color( 135, 135, 255 ), Color( 135, 175, 0 ),	Color( 135, 175, 95 ),
	Color( 135, 175, 135 ), Color( 135, 175, 175 ), Color( 135, 175, 215 ),
	Color( 135, 175, 255 ), Color( 135, 215, 0 ),	Color( 135, 215, 95 ),
	Color( 135, 215, 135 ), Color( 135, 215, 175 ), Color( 135, 215, 215 ),
	Color( 135, 215, 255 ), Color( 135, 255, 0 ),	Color( 135, 255, 95 ),
	Color( 135, 255, 135 ), Color( 135, 255, 175 ), Color( 135, 255, 215 ),
	Color( 135, 255, 255 ), Color( 175, 0, 0 ),		Color( 175, 0, 95 ),
	Color( 175, 0, 135 ),	Color( 175, 0, 175 ),	Color( 175, 0, 215 ),
	Color( 175, 0, 255 ),	Color( 175, 95, 0 ),	Color( 175, 95, 95 ),
	Color( 175, 95, 135 ),	Color( 175, 95, 175 ),	Color( 175, 95, 215 ),
	Color( 175, 95, 255 ),	Color( 175, 135, 0 ),	Color( 175, 135, 95 ),
	Color( 175, 135, 135 ), Color( 175, 135, 175 ), Color( 175, 135, 215 ),
	Color( 175, 135, 255 ), Color( 175, 175, 0 ),	Color( 175, 175, 95 ),
	Color( 175, 175, 135 ), Color( 175, 175, 175 ), Color( 175, 175, 215 ),
	Color( 175, 175, 255 ), Color( 175, 215, 0 ),	Color( 175, 215, 95 ),
	Color( 175, 215, 135 ), Color( 175, 215, 175 ), Color( 175, 215, 215 ),
	Color( 175, 215, 255 ), Color( 175, 255, 0 ),	Color( 175, 255, 95 ),
	Color( 175, 255, 135 ), Color( 175, 255, 175 ), Color( 175, 255, 215 ),
	Color( 175, 255, 255 ), Color( 215, 0, 0 ),		Color( 215, 0, 95 ),
	Color( 215, 0, 135 ),	Color( 215, 0, 175 ),	Color( 215, 0, 215 ),
	Color( 215, 0, 255 ),	Color( 215, 95, 0 ),	Color( 215, 95, 95 ),
	Color( 215, 95, 135 ),	Color( 215, 95, 175 ),	Color( 215, 95, 215 ),
	Color( 215, 95, 255 ),	Color( 215, 135, 0 ),	Color( 215, 135, 95 ),
	Color( 215, 135, 135 ), Color( 215, 135, 175 ), Color( 215, 135, 215 ),
	Color( 215, 135, 255 ), Color( 215, 175, 0 ),	Color( 215, 175, 95 ),
	Color( 215, 175, 135 ), Color( 215, 175, 175 ), Color( 215, 175, 215 ),
	Color( 215, 175, 255 ), Color( 215, 215, 0 ),	Color( 215, 215, 95 ),
	Color( 215, 215, 135 ), Color( 215, 215, 175 ), Color( 215, 215, 215 ),
	Color( 215, 215, 255 ), Color( 215, 255, 0 ),	Color( 215, 255, 95 ),
	Color( 215, 255, 135 ), Color( 215, 255, 175 ), Color( 215, 255, 215 ),
	Color( 215, 255, 255 ), Color( 255, 0, 0 ),		Color( 255, 0, 95 ),
	Color( 255, 0, 135 ),	Color( 255, 0, 175 ),	Color( 255, 0, 215 ),
	Color( 255, 0, 255 ),	Color( 255, 95, 0 ),	Color( 255, 95, 95 ),
	Color( 255, 95, 135 ),	Color( 255, 95, 175 ),	Color( 255, 95, 215 ),
	Color( 255, 95, 255 ),	Color( 255, 135, 0 ),	Color( 255, 135, 95 ),
	Color( 255, 135, 135 ), Color( 255, 135, 175 ), Color( 255, 135, 215 ),
	Color( 255, 135, 255 ), Color( 255, 175, 0 ),	Color( 255, 175, 95 ),
	Color( 255, 175, 135 ), Color( 255, 175, 175 ), Color( 255, 175, 215 ),
	Color( 255, 175, 255 ), Color( 255, 215, 0 ),	Color( 255, 215, 95 ),
	Color( 255, 215, 135 ), Color( 255, 215, 175 ), Color( 255, 215, 215 ),
	Color( 255, 215, 255 ), Color( 255, 255, 0 ),	Color( 255, 255, 95 ),
	Color( 255, 255, 135 ), Color( 255, 255, 175 ), Color( 255, 255, 215 ),
	Color( 255, 255, 255 ), Color( 8, 8, 8 ),		Color( 18, 18, 18 ),
	Color( 28, 28, 28 ),	Color( 38, 38, 38 ),	Color( 48, 48, 48 ),
	Color( 58, 58, 58 ),	Color( 68, 68, 68 ),	Color( 78, 78, 78 ),
	Color( 88, 88, 88 ),	Color( 98, 98, 98 ),	Color( 108, 108, 108 ),
	Color( 118, 118, 118 ), Color( 128, 128, 128 ), Color( 138, 138, 138 ),
	Color( 148, 148, 148 ), Color( 158, 158, 158 ), Color( 168, 168, 168 ),
	Color( 178, 178, 178 ), Color( 188, 188, 188 ), Color( 198, 198, 198 ),
	Color( 208, 208, 208 ), Color( 218, 218, 218 ), Color( 228, 228, 228 ),
	Color( 238, 238, 238 ) };

static Sizei gridSizeFromTermDimensions( Font* font, const Float& fontSize,
										 const Sizef& pixelsSize ) {
	auto fontHeight = (Float)font->getFontHeight( fontSize );
	auto spaceCharAdvanceX = font->getGlyph( 'A', fontSize, false, false ).advance;
	auto clipColumns =
		(int)std::floor( std::max( 1.0f, pixelsSize.getWidth() / spaceCharAdvanceX ) );
	auto clipRows = (int)std::floor( std::max( 1.0f, pixelsSize.getHeight() / fontHeight ) );
	// Terminal widgets can start with a zero or placeholder size before layout. A one-row
	// PTY makes ps warn during fish startup; keep a usable default until the view is laid out.
	if ( clipColumns < 2 || clipRows < 2 )
		return { 80, 24 };
	return { clipColumns, clipRows };
}

static Uint32 presentationRateForWindow( EE::Window::Window* window ) {
	if ( !window )
		return 60;
	Uint32 presentationRate = window->getFrameRateLimit();
	if ( presentationRate == 0 && Engine::existsSingleton() &&
		 Engine::instance()->getDisplayManager() ) {
		if ( auto* display = Engine::instance()->getDisplayManager()->getDisplayIndex(
				 window->getCurrentDisplayIndex() ) )
			presentationRate = display->getRefreshRate();
	}
	return presentationRate > 0 ? presentationRate : 60;
}

std::shared_ptr<TerminalDisplay> TerminalDisplay::create(
	EE::Window::Window* window, Font* font, const Float& fontSize, const Sizef& pixelsSize,
	std::string program, std::vector<std::string> args, const std::string& workingDir,
	const size_t& historySize, IProcessFactory* processFactory, bool useFrameBuffer, bool keepAlive,
	const std::unordered_map<std::string, std::string>& env ) {
	return create( window, font, fontSize, pixelsSize, std::move( program ), std::move( args ),
				   workingDir, historySize, processFactory, useFrameBuffer, keepAlive, env,
				   TerminalSessionOptions{} );
}

std::shared_ptr<TerminalDisplay> TerminalDisplay::create(
	EE::Window::Window* window, Font* font, const Float& fontSize, const Sizef& pixelsSize,
	std::string program, std::vector<std::string> args, const std::string& workingDir,
	const size_t& historySize, IProcessFactory* processFactory, bool useFrameBuffer, bool keepAlive,
	const std::unordered_map<std::string, std::string>& env, TerminalSessionOptions options ) {
	if ( program.empty() ) {
		const char* shellenv = getenv( "SHELL" );
#ifdef _WIN32
		program = shellenv != nullptr ? shellenv : "powershell.exe";
#else
#if EE_PLATFORM == EE_PLATFORM_ANDROID
		program = shellenv != nullptr ? shellenv : "/bin/sh";
#else
		program = shellenv != nullptr ? shellenv : "/bin/bash";
#endif

#endif
	}

	if ( program.find_first_of( ' ' ) != std::string::npos && !FileSystem::fileExists( program ) ) {
		auto programSplit = String::split( program, ' ' );
		if ( !programSplit.empty() ) {
			program = programSplit[0];
			for ( size_t i = 1; i < programSplit.size(); ++i )
				args.push_back( programSplit[i] );
		}
	}

	bool freeProcessFactory = processFactory == nullptr;
	if ( processFactory == nullptr )
		processFactory = eeNew( ProcessFactory, () );

	Sizei termSize( gridSizeFromTermDimensions( font, fontSize, pixelsSize ) );
	std::unique_ptr<IPseudoTerminal> pseudoTerminal = nullptr;
	auto environment = env;
	auto resumeToken = options.programResume ? ProgramResume::createToken() : std::string{};
	if ( !resumeToken.empty() || environment.count( "OSC7577_TOKEN" ) ||
		 !Sys::getEnv( "OSC7577_TOKEN" ).empty() )
		environment["OSC7577_TOKEN"] = resumeToken;
	auto process = processFactory->createWithPseudoTerminal(
		program, args, workingDir, termSize.getWidth(), termSize.getHeight(), pseudoTerminal,
		environment );

	if ( !pseudoTerminal ) {
		fprintf( stderr, "Failed to create pseudo terminal\n" );
		Log::error( "Failed to create pseudo terminal" );
		if ( freeProcessFactory )
			eeSAFE_DELETE( processFactory );
		return nullptr;
	}

	if ( !process ) {
		fprintf( stderr, "Failed to spawn process\n" );
		Log::error( "Failed to spawn process" );
		if ( freeProcessFactory )
			eeSAFE_DELETE( processFactory );
		return nullptr;
	}

	std::shared_ptr<TerminalDisplay> terminal = std::shared_ptr<TerminalDisplay>(
		new TerminalDisplay( window, font, fontSize, pixelsSize, useFrameBuffer ) );

	if ( options.hostUIScale <= 0.f && window )
		options.hostUIScale = window->getPixelDensity();
	terminal->mProgramResumeEnabled = options.programResume;
	if ( const auto token = environment.find( "OSC7577_TOKEN" ); token != environment.end() )
		token->second.clear();
	// The request is for the first shell only. A process restart gets a new token but no
	// copy of the previous restore command.
	if ( const auto resume = environment.find( "ETERM_RESUME_SESSION" );
		 resume != environment.end() )
		resume->second.clear();
	ProgramResume::clearLaunch( environment );
	terminal->mSession =
		TerminalSession::create( std::move( pseudoTerminal ), std::move( process ), historySize,
								 terminal->makeColorPalette(), options, std::move( resumeToken ) );
	if ( !terminal->mSession ) {
		if ( freeProcessFactory )
			eeSAFE_DELETE( processFactory );
		return nullptr;
	}
	terminal->mSession->resize( termSize.getWidth(), termSize.getHeight(),
								terminal->getGridPixelSize().getWidth(),
								terminal->getGridPixelSize().getHeight() );
	terminal->mSession->setPresentationRate( presentationRateForWindow( window ) );
	// Output, bells and process exits must reach an idle (or sleeping) loop without polling.
	terminal->mSession->setEventNotifier( [] { EE::Window::Input::tryWakeUpEventLoop(); } );
	terminal->mProgram = std::move( program );
	terminal->mArgs = std::move( args );
	terminal->mEnv = std::move( environment );
	terminal->mWorkingDir = workingDir;
	terminal->mKeepAlive = keepAlive;
	terminal->mHistorySize = historySize;

	if ( freeProcessFactory )
		eeSAFE_DELETE( processFactory );

	return terminal;
}

TerminalDisplay::~TerminalDisplay() {
	Clipboard::clearEmulatedPrimarySelection( this );
	if ( mSession )
		mSession->shutdown();
}

TerminalDisplay::TerminalDisplay( EE::Window::Window* window, Font* font, const Float& fontSize,
								  const Sizef& pixelsSize, const bool& useFrameBuffer ) :
	mWindow( window ),
	mGraphicsRenderer( std::make_unique<KittyGraphicsRenderer>() ),
	mFont( font ),
	mFontSize( fontSize ),
	mSize( pixelsSize ),
	mUseFrameBuffer( useFrameBuffer ),
	mColorScheme( TerminalColorScheme::getDefault() ),
	mInitialColorScheme( mColorScheme ) {
	TerminalGlyph defaultGlyph;
	defaultGlyph.mode = ATTR_INVISIBLE;
	mCursorGlyph = defaultGlyph;
	mColors.resize( eeARRAY_SIZE( colormapped ), Color::Transparent );
	mMode |= MODE_FOCUSED;
	resetColors();

	Sizei gridSize( gridSizeFromTermDimensions( mFont, mFontSize, mSize - mPadding * 2.f ) );
	mColumns = gridSize.getWidth();
	mRows = gridSize.getHeight();
	mDirtyLines.resize( gridSize.getHeight(), 1 );

	mQuadVertex = GLi->quadVertex();

	if ( mUseFrameBuffer )
		createFrameBuffer();
	else
		initVBOs();
}

void TerminalDisplay::resetColors() {
	mColorScheme = mInitialColorScheme;
	for ( Uint32 i = 0; i < eeARRAY_SIZE( colormapped ); i++ )
		resetColor( i, i < mInitialColorScheme.getPaletteSize()
						   ? mInitialColorScheme.getPaletteIndex( i ).toHexString().c_str()
						   : nullptr );
}

int TerminalDisplay::resetColor( const Uint32& index, const char* name ) {
	if ( !name ) {
		if ( index < mColors.size() ) {
			const Color col = index < mInitialColorScheme.getPaletteSize()
								  ? mInitialColorScheme.getPaletteIndex( index )
								  : colormapped[index];

			mColors[index] = col;
			mColorScheme.setPaletteIndex( index, col );
			return 0;
		} else if ( index == 256 || index == 257 ) {
			mColorScheme.setCursor( mInitialColorScheme.getCursor() );
			return 0;
		} else if ( index == GLYPH_COLOR_DEFAULT_FG ) {
			mColorScheme.setForeground( mInitialColorScheme.getForeground() );
			return 0;
		} else if ( index == GLYPH_COLOR_DEFAULT_BG ) {
			mColorScheme.setBackground( mInitialColorScheme.getBackground() );
			return 0;
		}
		return 1;
	}

	Color col;
	bool colorParsed = false;

	if ( name && String::startsWith( name, "rgb:" ) ) {
		auto split = String::split( std::string( name ), ':' );
		if ( split.size() == 2 ) {
			auto splitRgb = String::split( split[1], '/' );
			if ( splitRgb.size() == 3 ) {
				char* pr = NULL;
				char* pg = NULL;
				char* pb = NULL;
				long r = 0, g = 0, b = 0;
				r = std::strtol( splitRgb[0].c_str(), &pr, 16 );
				g = std::strtol( splitRgb[1].c_str(), &pg, 16 );
				b = std::strtol( splitRgb[2].c_str(), &pb, 16 );
				if ( pr && pg && pb ) {
					col = Color( r, g, b );
					colorParsed = true;
				}
			}
		}
	} else if ( String::iequals( "default", name ) ) {
		return resetColor( index, nullptr );
	} else if ( Color::isColorString( std::string_view{ name }, true ) ) {
		col = Color::fromString( name );
		colorParsed = true;
	}

	if ( colorParsed ) {
		if ( index < mColors.size() ) {
			mColors[index] = col;
			mColorScheme.setPaletteIndex( index, col );
			return 0;
		} else if ( index == 256 || index == 257 ) {
			mColorScheme.setCursor( col );
			return 0;
		} else if ( index == GLYPH_COLOR_DEFAULT_FG ) {
			mColorScheme.setForeground( col );
			return 0;
		} else if ( index == GLYPH_COLOR_DEFAULT_BG ) {
			mColorScheme.setBackground( col );
			return 0;
		}
	}

	return 1;
}

bool TerminalDisplay::getColor( const Uint32& index, unsigned char* r, unsigned char* g,
								unsigned char* b ) {
	if ( index < mColors.size() ) {
		*r = mColors[index].r;
		*g = mColors[index].g;
		*b = mColors[index].b;
		return true;
	} else if ( index == 256 || index == 257 ) {
		*r = mColorScheme.getCursor().r;
		*g = mColorScheme.getCursor().g;
		*b = mColorScheme.getCursor().b;
		return true;
	} else if ( index == GLYPH_COLOR_DEFAULT_FG ) {
		*r = mColorScheme.getForeground().r;
		*g = mColorScheme.getForeground().g;
		*b = mColorScheme.getForeground().b;
		return true;
	} else if ( index == GLYPH_COLOR_DEFAULT_BG ) {
		*r = mColorScheme.getBackground().r;
		*g = mColorScheme.getBackground().g;
		*b = mColorScheme.getBackground().b;
		return true;
	}
	return false;
}

bool TerminalDisplay::isBlinkingCursor() {
	return mCursorMode == Terminal::BlinkingBlock ||
		   mCursorMode == Terminal::BlinkingBlockDefault ||
		   mCursorMode == Terminal::BlinkUnderline || mCursorMode == Terminal::BlinkBar;
}

const Rectf& TerminalDisplay::getPadding() const {
	return mPadding;
}

void TerminalDisplay::setPadding( const Rectf& padding ) {
	if ( mPadding != padding.ceil() ) {
		mPadding = padding.ceil();
		onSizeChange();
	}
}

const std::shared_ptr<TerminalSession>& TerminalDisplay::getSession() const {
	return mSession;
}

void TerminalDisplay::setSearchQuery( TerminalSearchQuery query ) {
	if ( mSession )
		mSession->setSearchQuery( std::move( query ) );
}

void TerminalDisplay::navigateSearch( int direction ) {
	if ( mSession )
		mSession->navigateSearch( direction );
}

void TerminalDisplay::clearSearch() {
	if ( mSession )
		mSession->clearSearch();
}

Uint32 TerminalDisplay::getSearchMatchCount() const {
	return mSnapshot ? mSnapshot->searchMatchCount : 0;
}

Int32 TerminalDisplay::getCurrentSearchMatch() const {
	return mSnapshot ? mSnapshot->currentSearchMatch : -1;
}

bool TerminalDisplay::getVisibleCurrentSearchMatch( Vector2i& start, Vector2i& end ) const {
	if ( !mSnapshot )
		return false;
	bool found = false;
	for ( const auto& match : mSnapshot->visibleSearchMatches ) {
		if ( match.active ) {
			if ( !found )
				start = match.start;
			end = match.end;
			found = true;
		}
	}
	return found;
}

Uint64 TerminalDisplay::getSearchRequestId() const {
	return mSnapshot ? mSnapshot->searchRequestId : 0;
}

int TerminalDisplay::scrollSize() const {
	return mSnapshot ? mSnapshot->historyLength : 0;
}

int TerminalDisplay::rowCount() const {
	return mSnapshot ? mSnapshot->rows : 0;
}

int TerminalDisplay::scrollPosition() const {
	return mSnapshot ? mSnapshot->scrollPosition : 0;
}

Uint64 TerminalDisplay::scrollTo( int position ) {
	return mSession ? mSession->scrollTo( position ) : 0;
}

Uint64 TerminalDisplay::lastAppliedScrollCommand() const {
	return mSnapshot ? mSnapshot->lastAppliedScrollCommand : 0;
}

void TerminalDisplay::sendEvent( const Event& event ) {
	std::vector<Uint32> callbacks;
	callbacks.reserve( mCallbacks.size() );
	for ( const auto& callback : mCallbacks )
		callbacks.emplace_back( callback.first );
	for ( const Uint32 callbackId : callbacks ) {
		auto callback = mCallbacks.find( callbackId );
		if ( callback != mCallbacks.end() )
			callback->second( event );
	}
}

Uint32 TerminalDisplay::pushEventCallback( const EventFunc& func ) {
	mCallbacks[++mNumCallBacks] = func;
	return mNumCallBacks;
}

void TerminalDisplay::popEventCallback( const Uint32& id ) {
	auto it = mCallbacks.find( id );
	if ( it != mCallbacks.end() )
		mCallbacks.erase( it );
}

Float TerminalDisplay::getLineHeight() const {
	return mFont->getFontHeight( mFontSize );
}

const TerminalColorScheme& TerminalDisplay::getColorScheme() const {
	return mColorScheme;
}

void TerminalDisplay::setColorScheme( const TerminalColorScheme& colorScheme ) {
	mInitialColorScheme = colorScheme;
	mColorScheme = colorScheme;
	resetColors();
	if ( mSession )
		mSession->setColorPalette( makeColorPalette() );
	invalidateLines();
}

Float TerminalDisplay::getBackgroundOpacity() const {
	return mBackgroundAlpha / 255.f;
}

void TerminalDisplay::setBackgroundOpacity( Float opacity ) {
	const auto alpha = static_cast<Uint8>( std::lround( std::clamp( opacity, 0.f, 1.f ) * 255.f ) );
	if ( alpha == mBackgroundAlpha )
		return;
	mBackgroundAlpha = alpha;
	invalidateLines();
}

bool TerminalDisplay::isAppCapturingMouse() const {
	return mSession &&
		   ( mMode & ( MODE_MOUSEX10 | MODE_MOUSEBTN | MODE_MOUSEMOTION | MODE_MOUSEMANY ) );
}

bool TerminalDisplay::isAltScr() const {
	return mSnapshot && mSnapshot->altScreen;
}

const Uint32& TerminalDisplay::getClickStep() const {
	return mClickStep;
}

void TerminalDisplay::setClickStep( const Uint32& clickStep ) {
	mClickStep = clickStep;
}

bool TerminalDisplay::getKeepAlive() const {
	return mKeepAlive;
}

void TerminalDisplay::setKeepAlive( bool keepAlive ) {
	mKeepAlive = keepAlive;
}

bool TerminalDisplay::update( bool isMouseOverMe ) {
	drainGraphicsUpdates();
	consumeSnapshot();
	drainGraphicsUpdates();
	// A snapshot published after consumeSnapshot() coalesces into a SnapshotReady that was already
	// queued (announced), so it woke nobody: drained here, it is applied now, not at the next wake.
	if ( drainSessionEvents() ) {
		consumeSnapshot();
		// Its image uploads may have been queued after the drain above.
		drainGraphicsUpdates();
	}
	if ( mFocus && isBlinkingCursor() ) {
		if ( mCursorBlinkStopDelay != Time::Zero &&
			 mCursorActivity.getElapsedTime() > mCursorBlinkStopDelay ) {
			// Stopped: the cursor is drawn steadily, and blinking text, whose phase follows
			// MODE_BLINK, stays visible.
			if ( !mCursorBlinkStopped ) {
				mCursorBlinkStopped = true;
				mMode &= ~MODE_BLINK;
				invalidateLines();
				invalidateCursor();
			}
		} else if ( mCursorBlinkStopped ) {
			mCursorBlinkStopped = false;
			mMode |= MODE_BLINK;
			mClock.restart();
			invalidateLines();
			invalidateCursor();
		} else if ( mClock.getElapsedTime().asSeconds() > 0.7 ) {
			mMode ^= MODE_BLINK;
			mClock.restart();
			invalidateCursor();
		}
	}
	if ( mAlreadyClickedLButton ) {
		const auto* input = mWindow->getInput();
		const auto buttons = input->getPressTrigger();
		if ( !( buttons & EE_BUTTON_LMASK ) ) {
			finishMouseSelection();
		} else {
			const auto position = input->getRelativeMousePos();
			if ( !isMouseOverMe ||
				 ( ( mDraggingSel || mSelectionChangedByMouse ) && position.y == 0 && !isAltScr() &&
				   mLastAutoScroll.getElapsedTime() >= SELECTION_AUTO_SCROLL_INTERVAL ) )
				onMouseMove( position, buttons );
		}
	}
	return true;
}

void TerminalDisplay::drainGraphicsUpdates() {
	if ( !mSession )
		return;
	auto updates = mSession->drainGraphicsUpdates();
	if ( !updates.empty() ) {
		mDirty = true;
		const auto result = mGraphicsRenderer->applyUpdates( updates );
		if ( result != KittyGraphicsRenderer::UpdateResult::Applied ) {
			// Keep the last displayed image while the worker republishes its current state.
			// Retrying the same failed upload immediately would keep both threads busy.
			if ( result == KittyGraphicsRenderer::UpdateResult::ResyncNeeded )
				mSession->requestGraphicsResync();
			return;
		}
		if ( mSnapshot && mSnapshot->graphics &&
			 mSnapshot->graphics->requiredUpdateSequence <=
				 mGraphicsRenderer->lastAppliedSequence() )
			mGraphicsRenderer->setPresentation( mSnapshot->graphics );
	}
}

void TerminalDisplay::consumeSnapshot() {
	if ( !mSession )
		return;
	auto snapshot = mSession->snapshot();
	if ( !snapshot || snapshot->generation == mSnapshotGeneration )
		return;

	const Vector2i previousCursor = mCursor;
	const int previousHistoryLength = mSnapshot ? mSnapshot->historyLength : 0;
	const int previousScrollPosition = mSnapshot ? mSnapshot->scrollPosition : 0;
	const bool dimensionsChanged = snapshot->columns != static_cast<int>( mColumns ) ||
								   snapshot->rows != static_cast<int>( mRows );
	if ( dimensionsChanged ) {
		mColumns = snapshot->columns;
		mRows = snapshot->rows;
		mDirtyLines.assign( mRows, true );
		if ( !mUseFrameBuffer )
			initVBOs();
		mFullDirty = true;
	} else if ( !snapshot->dirtyRowsFollow( mSnapshotGeneration ) ) {
		// Atomic publication intentionally allows the worker to lap the renderer. The latest
		// snapshot contains every cell, but its dirty rows only cover the immediately preceding
		// generation, so a skipped generation requires rebuilding every visible row.
		invalidateLines();
	} else {
		for ( size_t row = 0; row < snapshot->dirtyRows.size(); ++row ) {
			if ( snapshot->dirtyRows[row] )
				invalidateLine( row );
		}
	}

	if ( mSnapshot && mSnapshot->hasSelection && !snapshot->hasSelection )
		Clipboard::clearEmulatedPrimarySelection( this );
	mSnapshot = std::move( snapshot );
	mSnapshotGeneration = mSnapshot->generation;
	mCursor = mSnapshot->cursor;
	mCursorGlyph = mSnapshot->cursorGlyph;
	mCursorMode = mSnapshot->cursorMode;
	if ( mSnapshot->graphics &&
		 mSnapshot->graphics->requiredUpdateSequence <= mGraphicsRenderer->lastAppliedSequence() ) {
		mGraphicsRenderer->setPresentation( mSnapshot->graphics );
	}
	const int presentationBits = mMode & MODE_BLINK;
	mMode = mSnapshot->windowMode | presentationBits;
	if ( mFocus )
		mMode |= MODE_FOCUSED;
	else
		mMode &= ~MODE_FOCUSED;

	if ( previousCursor != mCursor ) {
		invalidateLine( previousCursor.y );
		invalidateCursor();
	}
	if ( isBlinkingCursor() && !mCursorBlinkStopped ) {
		mMode |= MODE_BLINK;
		mClock.restart();
	}
	// Scrollbar state must be announced only after the immutable state it describes has been
	// adopted. Worker events can otherwise race publication and make the UI feed an older absolute
	// position back into the session.
	if ( previousScrollPosition != mSnapshot->scrollPosition )
		sendEvent( { EventType::SCROLL_HISTORY } );
	if ( previousHistoryLength != mSnapshot->historyLength )
		sendEvent( { EventType::HISTORY_LENGTH_CHANGE } );
	mDirty = true;
}

bool TerminalDisplay::drainSessionEvents() {
	if ( !mSession )
		return false;
	bool snapshotReady = false;
	for ( auto& event : mSession->drainEvents() ) {
		switch ( event.type ) {
			case TerminalSession::EventType::Title:
				sendEvent( { EventType::TITLE, std::move( event.data ) } );
				break;
			case TerminalSession::EventType::IconTitle:
				sendEvent( { EventType::ICON_TITLE, std::move( event.data ) } );
				break;
			case TerminalSession::EventType::Bell:
				sendEvent( { EventType::BELL } );
				break;
			case TerminalSession::EventType::Clipboard:
				setClipboard( event.data.c_str() );
				sendEvent( { EventType::CLIPBOARD } );
				break;
			case TerminalSession::EventType::ProcessExit:
				onProcessExit( event.value );
				break;
			case TerminalSession::EventType::RestartFailure:
				sendEvent( { EventType::RESTART_FAILURE, std::move( event.data ) } );
				break;
			case TerminalSession::EventType::Data:
				if ( mDataCallback )
					mDataCallback( event.data.data(), event.data.size() );
				break;
			case TerminalSession::EventType::PromptState:
				if ( mPromptStateChangedCallback )
					mPromptStateChangedCallback( event.promptState, event.data );
				break;
			case TerminalSession::EventType::Color:
				if ( event.value < 0 )
					resetColors();
				else
					resetColor( event.value, event.data.empty() ? nullptr : event.data.c_str() );
				invalidateLines();
				break;
			case TerminalSession::EventType::Error:
				Log::error( "Terminal worker error: %s", event.data.c_str() );
				sendEvent( { EventType::WORKER_ERROR, std::move( event.data ) } );
				break;
			case TerminalSession::EventType::ProgramStatus:
				mProgramStatus = std::move( event.programStatus );
				sendEvent( { EventType::PROGRAM_STATUS_CHANGE } );
				break;
			case TerminalSession::EventType::SnapshotReady:
				snapshotReady = true;
				break;
		}
	}
	return snapshotReady;
}

TerminalColorPalette TerminalDisplay::makeColorPalette() const {
	TerminalColorPalette palette;
	palette.colors.reserve( mColors.size() );
	for ( const auto& color : mColors )
		palette.colors.emplace_back( color.getValue() );
	palette.cursor = mColorScheme.getCursor().getValue();
	palette.foreground = mColorScheme.getForeground().getValue();
	palette.background = mColorScheme.getBackground().getValue();
	return palette;
}

std::string TerminalDisplay::getSelection() {
	if ( mSession ) {
		if ( auto selection = mSession->requestSelection() )
			return std::move( *selection );
	}
	return mSnapshot ? mSnapshot->selection : std::string{};
}

bool TerminalDisplay::hasSelection() const {
	return mSnapshot && mSnapshot->hasSelection;
}

TerminalSelectionMode TerminalDisplay::getSelectionMode() const {
	return mSnapshot ? mSnapshot->selectionMode : SEL_IDLE;
}

int TerminalDisplay::getProcessId() const {
	return mSnapshot ? mSnapshot->processId : 0;
}

int TerminalDisplay::getExitCode() const {
	return mSnapshot ? mSnapshot->exitCode : 0;
}

void TerminalDisplay::terminate() {
	if ( mSession )
		mSession->terminate();
}

void TerminalDisplay::setAllowMemoryTrimming( bool allow ) {
	if ( mSession )
		mSession->setAllowMemoryTrimming( allow );
}

void TerminalDisplay::setAllowOsc52ClipboardWrite( bool allow ) {
	if ( mSession )
		mSession->setAllowOsc52ClipboardWrite( allow );
}

void TerminalDisplay::setOsc8HyperlinksEnabled( bool enabled ) {
	// Disable hit testing immediately, including a retained snapshot/menu while the command queues.
	mEnableOsc8Hyperlinks = enabled;
	if ( !enabled )
		clearHyperlinkHover();
	if ( mSession )
		mSession->setOsc8HyperlinksEnabled( enabled );
}

void TerminalDisplay::setGraphemeClusteringEnabled( bool enabled ) {
	if ( mSession )
		mSession->setGraphemeClusteringEnabled( enabled );
}

std::string TerminalDisplay::getCurrentWorkingDirectory() const {
	return mSnapshot ? mSnapshot->currentWorkingDirectory : std::string{};
}

void TerminalDisplay::setDataCallback( DataFunc callback ) {
	mDataCallback = std::move( callback );
	if ( mSession )
		mSession->setDataEventsEnabled( static_cast<bool>( mDataCallback ) );
}

void TerminalDisplay::setPromptStateChangedCallback( PromptStateChangedFunc callback ) {
	mPromptStateChangedCallback = std::move( callback );
	if ( mSession )
		mSession->setPromptEventsEnabled( static_cast<bool>( mPromptStateChangedCallback ) );
}

void TerminalDisplay::setCursorMode( TerminalCursorMode mode ) {
	if ( mCursorMode == mode )
		return;
	mCursorMode = mode;
	if ( mSession )
		mSession->setCursorMode( mode );
	invalidateCursor();
}

TerminalCursorMode TerminalDisplay::getCursorMode() const {
	return mCursorMode;
}

void TerminalDisplay::executeFile( const std::string& cmd ) {
	if ( mSession ) {
		std::string rcmd;
#if EE_PLATFORM != EE_PLATFORM_WIN
		rcmd.push_back( 0x15 );
#endif
		rcmd.append( cmd ).push_back( '\r' );
		mSession->write( std::move( rcmd ) );
	}
}

void TerminalDisplay::executeBinary( const std::string& binaryPath, const std::string& args ) {
	if ( mSession ) {
		std::string rcmd;
#if EE_PLATFORM != EE_PLATFORM_WIN
		rcmd.push_back( 0x15 );
#endif
		rcmd.append( "\"" ).append( binaryPath ).append( "\" " ).append( args ).push_back( '\r' );
		mSession->write( std::move( rcmd ) );
	}
}

void TerminalDisplay::action( TerminalShortcutAction action ) {
	if ( !mSession && action != TerminalShortcutAction::FONTSIZE_GROW &&
		 action != TerminalShortcutAction::FONTSIZE_SHRINK )
		return;
	switch ( action ) {
		case TerminalShortcutAction::PASTE:
		case TerminalShortcutAction::PASTE_SELECTION: {
			auto* clipboard = mWindow->getClipboard();
			if ( action == TerminalShortcutAction::PASTE_SELECTION ) {
				mClipboardUtf8 = clipboard->getPrimarySelectionPasteText();
				sanitizeInput( mClipboardUtf8 );
			} else {
				getClipboard();
			}
			if ( mClipboardUtf8.empty() )
				break;
			const bool bracketed = mMode & MODE_BRCKTPASTE;
			if ( bracketed )
				mSession->writeRaw( "\033[200~" );
			mSession->writeRaw( std::move( mClipboardUtf8 ) );
			if ( bracketed )
				mSession->writeRaw( "\033[201~" );
			break;
		}
		case TerminalShortcutAction::COPY: {
			auto selection = getSelection();
			if ( !selection.empty() )
				setClipboard( selection.c_str() );
			break;
		}
		case TerminalShortcutAction::SCROLLUP_SCREEN: {
			mSession->scrollUp( -(int)mClickStep );
			break;
		}
		case TerminalShortcutAction::SCROLLDOWN_SCREEN: {
			mSession->scrollDown( -(int)mClickStep );
			break;
		}
		case TerminalShortcutAction::SCROLLUP_ROW: {
			mSession->scrollUp( mClickStep );
			break;
		}
		case TerminalShortcutAction::SCROLLDOWN_ROW: {
			mSession->scrollDown( mClickStep );
			break;
		}
		case TerminalShortcutAction::SCROLLUP_HISTORY: {
			mSession->scrollUp( INT_MAX );
			break;
		}
		case TerminalShortcutAction::SCROLLDOWN_HISTORY: {
			mSession->scrollDown( INT_MAX );
			break;
		}
		case TerminalShortcutAction::FONTSIZE_GROW: {
			setFontSize( getFontSize() + 1 );
			break;
		}
		case TerminalShortcutAction::FONTSIZE_SHRINK: {
			setFontSize( getFontSize() - 1 );
			break;
		}
	}
}

bool TerminalDisplay::hasTerminated() const {
	return mSnapshot && mSnapshot->processExited;
}

void TerminalDisplay::setClipboard( const char* text ) {
	if ( text == nullptr )
		return;
	mWindow->getClipboard()->setText( text );
}

const char* TerminalDisplay::getClipboard() const {
	mClipboardUtf8 = mWindow->getClipboard()->getText();
	const_cast<TerminalDisplay*>( this )->sanitizeInput( mClipboardUtf8 );
	return mClipboardUtf8.c_str();
}

void TerminalDisplay::sanitizeInput( std::string& input ) {
	if ( !mPasteNewlineFix )
		return;

	// Replace isolated \n (not part of \r\n) with \r
	// This handles Unix-style clipboard text (\n) → simulate Enter as \r
	// Preserves \r\n (Windows) as a single line ending → \r
	// Keeps lone \r as-is

	size_t pos = 0;
	while ( ( pos = input.find( '\n', pos ) ) != std::string::npos ) {
		if ( pos == 0 || input[pos - 1] != '\r' ) {
			input.replace( pos, 1, "\r" );
		} else {
			// Part of \r\n: remove the \n, keep the preceding \r
			input.erase( pos, 1 );
			++pos; // Skip over the kept \r if needed
		}
		++pos;
	}
}

void TerminalDisplay::draw() {
	draw( nullptr != mFrameBuffer ? Vector2f( mPadding.Left, mPadding.Top )
								  : mPosition.floor() + Vector2f( mPadding.Left, mPadding.Top ) );
}

void TerminalDisplay::onMouseDoubleClick( const Vector2i& pos, const Uint32& flags ) {
	if ( flags & EE_BUTTON_LMASK )
		mLastDoubleClick.restart();

	if ( !isAppCapturingMouse() && ( flags & EE_BUTTON_LMASK ) &&
		 ( getSelectionMode() == SEL_EMPTY || getSelectionMode() == SEL_IDLE ) ) {
		auto gridPos{ positionToGrid( pos ) };
		mSession->selectionStart( gridPos.x, gridPos.y, SNAP_WORD );
		publishPrimarySelection();
	}
}

void TerminalDisplay::onMouseMove( const Vector2i& pos, const Uint32& flags ) {
	const Uint32 modifiers = mWindow->getInput()->getModState();
	const bool shiftPressed = ( modifiers & KEYMOD_SHIFT ) != 0;
	const bool appCapturingMouse = isAppCapturingMouse();
	const bool selectionOverride =
		mSelectionOverridesMouseCapture || ( appCapturingMouse && shiftPressed );
	const bool isCapturingMouse = appCapturingMouse && !selectionOverride;

	if ( !isAltScr() && !isCapturingMouse && ( flags & EE_BUTTON_LMASK ) &&
		 mAlreadyClickedLButton ) {
		// Selection auto-scroll follows the terminal's vertical bounds, including padding.
		const Float relativeY = pos.y - mPosition.y;

		if ( mLastAutoScroll.getElapsedTime() >= SELECTION_AUTO_SCROLL_INTERVAL ) {
			// At the top of the screen, the pointer can stop at window pixel zero.
			if ( relativeY < 0 || pos.y == 0 ) {
				action( TerminalShortcutAction::SCROLLUP_ROW );
				mLastAutoScroll.restart();
			} else if ( relativeY > mSize.getHeight() ) {
				action( TerminalShortcutAction::SCROLLDOWN_ROW );
				mLastAutoScroll.restart();
			}
		}
	}

	if ( !isCapturingMouse && ( flags & EE_BUTTON_LMASK ) &&
		 ( mDraggingSel || getSelectionMode() == SEL_EMPTY || getSelectionMode() == SEL_READY ) ) {
		auto gridPos{ positionToGrid( pos ) };
		const auto type =
			mExtendingSelection ? SEL_KEEP_TYPE : ( shiftPressed ? SEL_RECTANGULAR : SEL_REGULAR );
		mSession->selectionExtend( gridPos.x, gridPos.y, type, false );
		mSelectionChangedByMouse = true;
	}
	// Shift overrides application mouse capture so the user can select terminal text. Sending the
	// same event to the application would make the override ineffective.
	if ( !selectionOverride ) {
		mSession->mouseReport( TerminalMouseEventType::MouseMotion, positionToGrid( pos ),
							   positionToPixel( pos ), flags, modifiers );
	}
}

void TerminalDisplay::onMouseDown( const Vector2i& pos, const Uint32& flags ) {
	mCursorActivity.restart();
	const Uint32 modifiers = mWindow->getInput()->getModState();
	const bool shiftPressed = ( modifiers & KEYMOD_SHIFT ) != 0;
	const bool appCapturingMouse = isAppCapturingMouse();
	const bool selectionOverride = appCapturingMouse && shiftPressed;
	const bool isCapturingMouse = appCapturingMouse && !selectionOverride;

	if ( ( flags & EE_BUTTON_LMASK ) && mDraggingSel )
		return;

	auto gridPos{ positionToGrid( pos ) };

	if ( !isCapturingMouse && ( flags & EE_BUTTON_LMASK ) && !mAlreadyClickedLButton ) {
		// The worker may already have published the selection from the previous mouse gesture.
		const auto snapshot = shiftPressed ? mSession->snapshot() : nullptr;
		mExtendingSelection = snapshot && snapshot->hasSelection;
		const bool snapLine =
			!mExtendingSelection && mLastDoubleClick.getElapsedTime() < Milliseconds( 300.f );
		if ( mExtendingSelection ) {
			mSession->selectionExtend( gridPos.x, gridPos.y, SEL_KEEP_TYPE, false );
			mSelectionChangedByMouse = true;
		} else if ( snapLine ) {
			mSession->selectionStart( gridPos.x, gridPos.y, SNAP_LINE );
			mSelectionChangedByMouse = true;
		} else {
			Clipboard::clearEmulatedPrimarySelection( this );
			mSession->selectionStart( gridPos.x, gridPos.y, 0 );
			invalidateLines();
		}
		if ( !snapLine ) {
			mDraggingSel = true;
			mSelectionOverridesMouseCapture = selectionOverride;
			mWindow->getInput()->captureMouse( true );
		}
	}

	if ( ( flags & EE_BUTTON_LMASK ) ) {
		if ( !mAlreadyClickedLButton ) {
			mAlreadyClickedLButton = true;
		} else {
			return;
		}
	}

	if ( ( flags & EE_BUTTON_MMASK ) ) {
		if ( !mAlreadyClickedMButton ) {
			mAlreadyClickedMButton = true;
		} else {
			return;
		}
	}

	if ( !selectionOverride ) {
		mSession->mouseReport( TerminalMouseEventType::MouseButtonDown, positionToGrid( pos ),
							   positionToPixel( pos ), flags, modifiers );
	}
}

void TerminalDisplay::onMouseWheel( const Vector2f& offset ) {
	if ( mSession ) {
		const auto position = mWindow->getInput()->getRelativeMousePos();
		mSession->mouseWheel( offset, positionToGrid( position ), positionToPixel( position ),
							  mWindow->getInput()->getModState() );
	}
}

void TerminalDisplay::onMouseUp( const Vector2i& pos, const Uint32& flags ) {
	const Uint32 modifiers = mWindow->getInput()->getModState();
	const bool shiftPressed = ( modifiers & KEYMOD_SHIFT ) != 0;
	const bool appCapturingMouse = isAppCapturingMouse();
	const bool selectionOverride =
		mSelectionOverridesMouseCapture || ( appCapturingMouse && shiftPressed );
	Uint32 smod = Input::sanitizeMod( modifiers );

	if ( flags & EE_BUTTON_LMASK )
		finishMouseSelection();

	if ( flags & EE_BUTTON_MMASK )
		mAlreadyClickedMButton = false;

	auto scIt = terminalKeyMap.MouseShortcuts().find( flags );
	if ( scIt != terminalKeyMap.MouseShortcuts().end() ) {
		for ( auto& k : scIt->second ) {
			Uint32 kmask = Input::sanitizeMod( k.mask );

			if ( kmask != smod )
				continue;

			if ( IS_SET( MODE_APPKEYPAD ) ? k.appkey < 0 : k.appkey > 0 )
				continue;

			if ( IS_SET( MODE_NUMLOCK ) && k.appkey == 2 )
				continue;

			if ( IS_SET( MODE_APPCURSOR ) ? k.appcursor < 0 : k.appcursor > 0 )
				continue;

			if ( !k.altscrn || ( k.altscrn == ( isAltScr() ? 1 : -1 ) ) ) {
				action( k.action );
				return;
			}
		}
	}

	if ( !selectionOverride ) {
		mSession->mouseReport( TerminalMouseEventType::MouseButtonRelease, positionToGrid( pos ),
							   positionToPixel( pos ), flags, modifiers );
	}
}

void TerminalDisplay::publishPrimarySelection() {
	auto selection = getSelection();
	if ( !selection.empty() )
		mWindow->getClipboard()->publishPrimarySelection( selection, this );
	else
		Clipboard::clearEmulatedPrimarySelection( this );
}

void TerminalDisplay::finishMouseSelection() {
	if ( mSelectionChangedByMouse )
		publishPrimarySelection();
	mSelectionChangedByMouse = false;
	mDraggingSel = false;
	mExtendingSelection = false;
	mAlreadyClickedLButton = false;
	mWindow->getInput()->captureMouse( false );
	mSelectionOverridesMouseCapture = false;
}

Color TerminalDisplay::termColor( unsigned int terminalColor ) const {
	if ( terminalColor == GLYPH_COLOR_DEFAULT_FG )
		return mColorScheme.getForeground();
	if ( terminalColor == GLYPH_COLOR_DEFAULT_BG )
		return mColorScheme.getBackground();
	if ( ( terminalColor & ( 1 << 24 ) ) == 0 ) {
		return mColors[terminalColor & 0xFF];
	}
	return Color( ( terminalColor >> 16 ) & 0xFF, ( terminalColor >> 8 ) & 0xFF,
				  terminalColor & 0xFF, ( ~( ( terminalColor >> 25 ) & 0xFF ) ) & 0xFF );
}

static inline void applySearchHighlight( Int32 mode, const std::vector<Color>& colors, Color& fg,
										 Color& bg ) {
	if ( mode & ATTR_SEARCH_ACTIVE ) {
		fg = colors[0];
		bg = colors[3];
	} else if ( mode & ATTR_SEARCH_MATCH ) {
		Color highlight = colors[3];
		highlight.a = 90;
		bg = Color::blend( highlight, bg );
	}
}

// The displayed text color of a cell, following drawGrid()'s attribute order. Used for
// decorations that must match the glyph they sit under.
Color TerminalDisplay::glyphForeground( const TerminalGlyph& glyph ) const {
	const auto defaultFg = mColorScheme.getForeground();
	const auto defaultBg = mColorScheme.getBackground();
	auto fg = termColor( glyph.fg );
	auto bg = termColor( glyph.bg );
	if ( ( glyph.mode & ATTR_BOLD_FAINT ) == ATTR_BOLD && glyph.fg <= 7 )
		fg = termColor( glyph.fg + 8 );
	if ( IS_SET( MODE_REVERSE ) ) {
		fg = glyph.fg == GLYPH_COLOR_DEFAULT_FG ? defaultBg : fg.invert();
		bg = glyph.bg == GLYPH_COLOR_DEFAULT_BG ? defaultFg : bg.invert();
	}
	if ( ( glyph.mode & ATTR_BOLD_FAINT ) == ATTR_FAINT )
		fg = fg.div( 2 );
	if ( glyph.mode & ATTR_REVERSE )
		fg = bg;
	applySearchHighlight( glyph.mode, mColors, fg, bg );
	return fg;
}

void TerminalDisplay::drawrect( const Color& col, const float& x, const float& y, const float& w,
								const float& h ) {
	if ( mVBStyles.empty() ) {
		mPrimitives.setColor( col );
		mPrimitives.drawRectangle(
			{ { eefloor( x ), eefloor( y ) }, { eeceil( w ), eeceil( h ) } } );
	} else {
		mVBStyles[mCurGridPos.y]->addQuad( { eefloor( x ), eefloor( y ) },
										   { eeceil( w ), eeceil( h ) }, col );
	}
}

void TerminalDisplay::drawpoint( const Color& col, const float& x, const float& y, const float& w,
								 const float& h ) {
	if ( mVBStyles.empty() ) {
		mPrimitives.setColor( col );
		mPrimitives.drawPoint( { eefloor( x ), eefloor( y ) }, eemin( w / 2.f, h / 2.f ) );
	} else {
		Float s = eemin( w / 2.f, h / 2.f );
		mVBStyles[mCurGridPos.y]->addQuad( { eefloor( x ), eefloor( y ) },
										   { eefloor( s ), eefloor( s ) }, col );
	}
}

void TerminalDisplay::drawboxlines( float x, float y, float w, float h, Color fg, ushort bd ) {
	/* s: stem thickness. width/8 roughly matches underscore thickness. */
	/* We draw bold as 1.5 * normal-stem and at least 1px thicker.      */
	/* doubles draw at least 3px, even when w or h < 3. bold needs 6px. */
	float mwh = eemin( w, h );
	float base_s = eemin( 1.0f, DIV( mwh, 8.0f ) );
	int bold = ( bd & BDB ) && mwh >= 6.0f; /* possibly ignore boldness */
	float s = bold ? eemax( base_s + 1.0f, DIV( 3.0f * base_s, 2.0f ) ) : base_s;
	float w2 = DIV( w - s, 2.0f ), h2 = DIV( h - s, 2.0f );
	/* the s-by-s square (x + w2, y + h2, s, s) is the center texel.    */
	/* The base length (per direction till edge) includes this square.  */

	int light = bd & ( LL | LU | LR | LD );
	int double_ = bd & ( DL | DU | DR | DD );

	if ( light ) {
		/* d: additional (negative) length to not-draw the center   */
		/* texel - at arcs and avoid drawing inside (some) doubles  */
		int arc = bd & BDA;
		int multi_light = light & ( light - 1 );
		int multi_double = double_ & ( double_ - 1 );
		/* light crosses double only at DH+LV, DV+LH (ref. shapes)  */
		float d = arc || ( multi_double && !multi_light ) ? -s : 0.0f;

		if ( bd & LL )
			drawrect( fg, x, y + h2, w2 + s + d, s );
		if ( bd & LU )
			drawrect( fg, x + w2, y, s, h2 + s + d );
		if ( bd & LR )
			drawrect( fg, x + w2 - d, y + h2, w - w2 + d, s );
		if ( bd & LD )
			drawrect( fg, x + w2, y + h2 - d, s, h - h2 + d );
	}

	/* double lines - also align with light to form heavy when combined */
	if ( double_ ) {
		/*
		 * going clockwise, for each double-ray: p is additional length
		 * to the single-ray nearer to the previous direction, and n to
		 * the next. p and n adjust from the base length to lengths
		 * which consider other doubles - shorter to avoid intersections
		 * (p, n), or longer to draw the far-corner texel (n).
		 */
		int dl = bd & DL, du = bd & DU, dr = bd & DR, dd = bd & DD;
		if ( dl ) {
			float p = dd ? -s : 0.0f, n = du ? -s : dd ? s : 0.0f;
			drawrect( fg, x, y + h2 + s, w2 + s + p, s );
			drawrect( fg, x, y + h2 - s, w2 + s + n, s );
		}
		if ( du ) {
			float p = dl ? -s : 0.0f, n = dr ? -s : dl ? s : 0.0f;
			drawrect( fg, x + w2 - s, y, s, h2 + s + p );
			drawrect( fg, x + w2 + s, y, s, h2 + s + n );
		}
		if ( dr ) {
			float p = du ? -s : 0.0f, n = dd ? -s : du ? s : 0.0f;
			drawrect( fg, x + w2 - p, y + h2 - s, w - w2 + p, s );
			drawrect( fg, x + w2 - n, y + h2 + s, w - w2 + n, s );
		}
		if ( dd ) {
			float p = dr ? -s : 0.0f, n = dl ? -s : dr ? s : 0.0f;
			drawrect( fg, x + w2 + s, y + h2 - p, s, h - h2 + p );
			drawrect( fg, x + w2 - s, y + h2 - n, s, h - h2 + n );
		}
	}
}

void TerminalDisplay::drawbox( float x, float y, float w, float h, Color fg, Color bg, ushort bd ) {
	ushort cat = bd & ~( BDB | 0xff ); /* mask out bold and data */
	if ( bd & ( BDL | BDA ) ) {
		/* lines (light/double/heavy/arcs) */
		drawboxlines( x, y, w, h, fg, bd );
	} else if ( cat == BBD ) {
		/* lower (8-X)/8 block */
		float d = DIV( ( bd & 0xFF ) * h, 8.0f );
		drawrect( fg, x, y + d, w, h - d );
	} else if ( cat == BBU ) {
		/* upper X/8 block */
		drawrect( fg, x, y, w, DIV( ( bd & 0xFF ) * h, 8 ) );
	} else if ( cat == BBL ) {
		/* left X/8 block */
		drawrect( fg, x, y, DIV( ( bd & 0xFF ) * w, 8 ), h );
	} else if ( cat == BBR ) {
		/* right (8-X)/8 block */
		float d = DIV( ( bd & 0xFF ) * w, 8.0f );
		drawrect( fg, x + d, y, w - d, h );
	} else if ( cat == BBQ ) {
		/* Quadrants */
		float w2 = DIV( w, 2.0f ), h2 = DIV( h, 2.0f );
		if ( bd & TL )
			drawrect( fg, x, y, w2, h2 );
		if ( bd & TR )
			drawrect( fg, x + w2, y, w - w2, h2 );
		if ( bd & BL )
			drawrect( fg, x, y + h2, w2, h - h2 );
		if ( bd & BR )
			drawrect( fg, x + w2, y + h2, w - w2, h - h2 );
	} else if ( bd & BBS ) {
		/* Shades - data is 1/2/3 for 25%/50%/75% alpha, respectively */
		int d = ( bd & 0xFF );

		Uint8 red = DIVI( ( ( fg.getValue() >> 24 ) & 0xFF ) * d +
							  ( ( bg.getValue() >> 24 ) & 0xFF ) * ( 4 - d ),
						  4 );
		Uint8 green = DIVI( ( ( fg.getValue() >> 16 ) & 0xFF ) * d +
								( ( bg.getValue() >> 16 ) & 0xFF ) * ( 4 - d ),
							4 );
		Uint8 blue = DIVI( ( ( fg.getValue() >> 8 ) & 0xFF ) * d +
							   ( ( bg.getValue() >> 8 ) & 0xFF ) * ( 4 - d ),
						   4 );
		Color drawcol = Color( red, green, blue, 0xFF );

		drawrect( drawcol, x, y, w, h );
	} else if ( cat == BRL ) {
		/* braille, each data bit corresponds to one dot at 2x4 grid */
		float w1 = DIV( w, 2.0f );
		float h1 = DIV( h, 4.0f ), h2 = DIV( h, 2.0f ), h3 = DIV( 3.0f * h, 4.0f );

		if ( bd & 1 )
			drawpoint( fg, x, y, w1, h1 );
		if ( bd & 2 )
			drawpoint( fg, x, y + h1, w1, h2 - h1 );
		if ( bd & 4 )
			drawpoint( fg, x, y + h2, w1, h3 - h2 );
		if ( bd & 8 )
			drawpoint( fg, x + w1, y, w - w1, h1 );
		if ( bd & 16 )
			drawpoint( fg, x + w1, y + h1, w - w1, h2 - h1 );
		if ( bd & 32 )
			drawpoint( fg, x + w1, y + h2, w - w1, h3 - h2 );
		if ( bd & 64 )
			drawpoint( fg, x, y + h3, w1, h - h3 );
		if ( bd & 128 )
			drawpoint( fg, x + w1, y + h3, w - w1, h - h3 );
	}
}

// Overwrites the destination with a straight color, stored premultiplied. The cached rows are
// repainted over their previous content, which a translucent background would not cover.
static constexpr BlendMode ReplaceBlend( BlendMode::Factor::SrcAlpha, BlendMode::Factor::Zero,
										 BlendMode::Equation::Add, BlendMode::Factor::One,
										 BlendMode::Factor::Zero, BlendMode::Equation::Add );

// Vertex buffers draw with the blend mode in use, so a different one cannot outlive its draws.
static void flushAndRestoreBlend() {
	GlobalBatchRenderer::instance()->draw();
	BlendMode::setMode( BlendMode::Alpha() );
}

bool TerminalDisplay::isWindowTransparent() const {
	return mWindow->getWindowInfo()->WindowConfig.Style & WindowStyle::Transparent;
}

Color TerminalDisplay::paintedBackground() const {
	Color background = mColorScheme.getBackground();
	if ( isWindowTransparent() )
		background.a = mBackgroundAlpha;
	return background;
}

void TerminalDisplay::drawGrid( const Vector2f& pos ) {
	const bool transparent = isWindowTransparent();
	const bool subpixelFont = mFontAntialiasing == FontAntialiasing::Subpixel;
	VertexBuffer* foregroundVBO = subpixelFont ? nullptr : mVBForeground.get();

	std::vector<Rectf> scissors;
	if ( mFrameBuffer ) {
		// The clip of the pane is in window coordinates. It applies when the cache is drawn, while
		// the cache itself needs its whole content.
		auto* clippingMask = GLi->getClippingMask();
		if ( clippingMask->isScissorsClipEnabled() ) {
			scissors = clippingMask->getScissorsClipped();
			clippingMask->setScissorsClipped( {} );
		}
		mFrameBuffer->setPosition( mPosition.floor() + Vector2f( mPadding.Left, mPadding.Top ) );
		mFrameBuffer->bind();

		if ( mFullDirty )
			drawBg( true );
	}

	auto fontSize = mFont->getFontHeight( mFontSize );
	auto spaceCharAdvanceX = mFont->getGlyph( 'A', mFontSize, false, false ).advance;
	const Sizef cellSize( spaceCharAdvanceX, fontSize );

	float x = 0.0f;
	float y = pos.y;
	const float lineHeight = fontSize;
	auto defaultFg = mColorScheme.getForeground();
	auto defaultBg = mColorScheme.getBackground();
	const Color background = paintedBackground();
	auto cursorThickness = Math::roundDown( PixelDensity::dpToPx( 1.f ) );
	Rectf xBounds = mFont->getGlyph( L'x', mFontSize, false, false ).bounds;
	Float strikeThroughOffset = lineHeight + xBounds.Top + cursorThickness;

	mPrimitives.setForceDraw( false );
	if ( transparent && mFrameBuffer )
		mPrimitives.setBlendMode( ReplaceBlend );

	bool dirtyBG = false;
	if ( mVBBackground )
		mVBBackground->bind();

	for ( Uint32 j = 0; j < mRows; j++ ) {
		x = std::floor( pos.x );

		if ( pos.y + lineHeight * j > pos.y + mSize.getHeight() )
			break;

		if ( !mDirtyLines[j] ) {
			y += lineHeight;
			continue;
		}

		for ( Uint32 i = 0; i < mColumns; i++ ) {
			mCurGridPos = { i, j };
			const auto& glyph = mSnapshot->cells[j * mColumns + i];
			auto fg = termColor( glyph.fg );
			auto bg = termColor( glyph.bg );

			if ( IS_SET( MODE_REVERSE ) ) {
				fg = glyph.fg == GLYPH_COLOR_DEFAULT_FG ? defaultBg : fg.invert();
				bg = glyph.bg == GLYPH_COLOR_DEFAULT_BG ? defaultFg : bg.invert();
			}

			if ( ( glyph.mode & ATTR_BOLD_FAINT ) == ATTR_FAINT )
				fg = fg.div( 2 );

			if ( glyph.mode & ATTR_REVERSE )
				bg = fg;
			applySearchHighlight( glyph.mode, mColors, fg, bg );
			// Without the cache, drawBg() already painted the default background.
			if ( transparent && bg == defaultBg )
				bg = mFrameBuffer ? background : Color::Transparent;

			bool isWide = glyph.mode & ATTR_WIDE;

			auto advanceX = spaceCharAdvanceX * ( isWide ? 2.0f : 1.0f );

			if ( glyph.mode & ATTR_WDUMMY ) {
				if ( mVBBackground )
					mVBBackground->setQuad( mCurGridPos, { x, y }, { advanceX, lineHeight },
											Color::Transparent );
				continue;
			}

			if ( mVBBackground ) {
				mVBBackground->setQuad( mCurGridPos, { x, y }, { advanceX, lineHeight }, bg );
				dirtyBG = true;
			} else {
				mPrimitives.setColor( bg );
				mPrimitives.drawRectangle( Rectf( { x, y }, { advanceX, lineHeight } ) );
			}

			x += advanceX;
		}

		y += lineHeight;

		if ( j == (Uint32)mCursor.y )
			invalidateCursor();
	}

	if ( transparent && mFrameBuffer ) {
		mPrimitives.setBlendMode( BlendMode::Alpha() );
		flushAndRestoreBlend();
	}

	if ( mVBBackground ) {
		if ( dirtyBG )
			mVBBackground->update( VERTEX_FLAGS_PRIMITIVE, false );
		mVBBackground->draw();
		mVBBackground->unbind();
	}
	const Sizef graphicsGridSize( mColumns * cellSize.getWidth(), mRows * cellSize.getHeight() );
	mGraphicsRenderer->draw( KittyGraphicsRenderer::Pass::VeryNegative, pos, cellSize,
							 graphicsGridSize );
	if ( mGraphicsRenderer->hasPlacements( KittyGraphicsRenderer::Pass::VeryNegative ) ) {
		y = std::floor( pos.y );
		for ( Uint32 row = 0; row < mRows; ++row ) {
			x = std::floor( pos.x );
			for ( Uint32 column = 0; column < mColumns; ++column ) {
				const auto& glyph = mSnapshot->cells[row * mColumns + column];
				if ( glyph.mode & ATTR_WDUMMY )
					continue;
				auto foreground = termColor( glyph.fg );
				auto background = termColor( glyph.bg );
				if ( IS_SET( MODE_REVERSE ) ) {
					foreground =
						glyph.fg == GLYPH_COLOR_DEFAULT_FG ? defaultBg : foreground.invert();
					background =
						glyph.bg == GLYPH_COLOR_DEFAULT_BG ? defaultFg : background.invert();
				}
				if ( glyph.mode & ATTR_REVERSE )
					background = foreground;
				applySearchHighlight( glyph.mode, mColors, foreground, background );
				const bool wide = glyph.mode & ATTR_WIDE;
				const Float advance = spaceCharAdvanceX * ( wide ? 2.0f : 1.0f );
				if ( background != defaultBg ) {
					mPrimitives.setColor( background );
					mPrimitives.drawRectangle( Rectf( { x, y }, { advance, lineHeight } ) );
				}
				x += advance;
			}
			y += lineHeight;
		}
	}
	mGraphicsRenderer->draw( KittyGraphicsRenderer::Pass::Negative, pos, cellSize,
							 graphicsGridSize );

	y = std::floor( pos.y );

	bool dirtyFG = false;

	for ( Uint32 j = 0; j < mRows; j++ ) {
		x = std::floor( pos.x );

		if ( pos.y + lineHeight * j > pos.y + mSize.getHeight() )
			break;

		if ( ( mFrameBuffer || foregroundVBO ) && !mDirtyLines[j] ) {
			y += lineHeight;
			continue;
		}

		mDirtyLines[j] = false;

		if ( !mVBStyles.empty() )
			mVBStyles[j]->clearData();
		VertexBuffer* clusterVBO =
			foregroundVBO && !mVBClusters.empty() ? mVBClusters[j].get() : nullptr;
		if ( clusterVBO )
			clusterVBO->clearData();

		for ( Uint32 i = 0; i < mColumns; i++ ) {
			mCurGridPos = { i, j };
			const auto& glyph = mSnapshot->cells[j * mColumns + i];
			auto fg = termColor( glyph.fg );
			auto bg = termColor( glyph.bg );
			Color temp{ Color::Transparent };

			if ( ( glyph.mode & ATTR_BOLD_FAINT ) == ATTR_BOLD && BETWEEN( glyph.fg, 0, 7 ) )
				fg = termColor( glyph.fg + 8 );

			if ( IS_SET( MODE_REVERSE ) ) {
				fg = glyph.fg == GLYPH_COLOR_DEFAULT_FG ? defaultBg : fg.invert();
				bg = glyph.bg == GLYPH_COLOR_DEFAULT_BG ? defaultFg : bg.invert();
			}

			if ( ( glyph.mode & ATTR_BOLD_FAINT ) == ATTR_FAINT )
				fg = fg.div( 2 );

			if ( glyph.mode & ATTR_REVERSE ) {
				temp = fg;
				fg = bg;
				bg = temp;
			}
			applySearchHighlight( glyph.mode, mColors, fg, bg );

			/* Concealed text and blinking text in its off phase take the background color; color
			 * glyphs ignore that color, so a hidden cell draws no glyph at all. */
			const bool hidden = ( glyph.mode & ATTR_INVISIBLE ) ||
								( ( glyph.mode & ATTR_BLINK ) && ( mMode & MODE_BLINK ) );
			if ( hidden )
				fg = bg;

			bool isWide = glyph.mode & ATTR_WIDE;

			auto advanceX = spaceCharAdvanceX * ( isWide ? 2.0f : 1.0f );

			if ( glyph.mode & ATTR_WDUMMY ) {
				if ( foregroundVBO ) {
					foregroundVBO->setQuadColor( mCurGridPos, Color::Transparent );
					dirtyFG = true;
				}
				continue;
			}

			if ( glyph.u == 32 && !( glyph.mode & ( ATTR_UNDERLINE | ATTR_STRUCK ) ) ) {
				x += advanceX;
				if ( foregroundVBO ) {
					foregroundVBO->setQuadColor( mCurGridPos, Color::Transparent );
					dirtyFG = true;
				}
				continue;
			}

			if ( glyph.mode & ATTR_BOXDRAW ) {
				auto bd = TerminalEmulator::boxdrawindex( &glyph );
				drawbox( x, y, advanceX, lineHeight, fg, bg, bd );
				if ( foregroundVBO ) {
					foregroundVBO->setQuadColor( mCurGridPos, Color::Transparent );
					dirtyFG = true;
				}
			} else {
				if ( hidden || ( isGlyphCluster( glyph ) &&
								 drawCluster( glyph, x, y, advanceX, fg, clusterVBO ) ) ) {
					if ( foregroundVBO )
						foregroundVBO->setQuadColor( mCurGridPos, Color::Transparent );
				} else {
					// A cluster the font cannot show in its cells draws its base codepoint.
					auto* gd = mFont->getGlyphDrawable( mSnapshot->glyphBaseCodepoint( glyph ),
														mFontSize, glyph.mode & ATTR_BOLD,
														glyph.mode & ATTR_ITALIC, 0 );

					FontService* fontService =
						mFont->getType() == FontType::TTF
							? static_cast<FontTrueType*>( mFont )->getFontService()
							: nullptr;
					if ( ( glyph.mode & ATTR_EMOJI ) && fontService &&
						 fontService->getColorEmojiFont() ) {
						gd->setColor( Color::White );
					} else {
						gd->setColor( fg );
					}

					gd->setDrawMode( glyph.mode & ATTR_ITALIC ? GlyphDrawable::DrawMode::TextItalic
															  : GlyphDrawable::DrawMode::Text );

					if ( foregroundVBO ) {
						gd->drawIntoVertexBuffer( foregroundVBO, mCurGridPos, { x, y } );
					} else {
						gd->draw( { x, y } );
					}
				}
				dirtyFG = true;

				if ( mVBStyles.empty() ) {
					if ( glyph.mode & ATTR_UNDERLINE ) {
						mPrimitives.setColor( fg );
						mPrimitives.drawRectangle( Rectf( { x, y + lineHeight - cursorThickness },
														  { advanceX, cursorThickness } ) );
					} else if ( glyph.mode & ATTR_STRUCK ) {
						mPrimitives.setColor( fg );
						mPrimitives.drawRectangle( Rectf( { x, y + strikeThroughOffset },
														  { advanceX, cursorThickness } ) );
					}
				} else {
					if ( glyph.mode & ATTR_UNDERLINE ) {
						mVBStyles[j]->addQuad( { x, y + lineHeight - cursorThickness },
											   { advanceX, cursorThickness }, fg );
					} else if ( glyph.mode & ATTR_STRUCK ) {
						mVBStyles[j]->addQuad( { x, y + strikeThroughOffset },
											   { advanceX, cursorThickness }, fg );
					}
				}
			}

			x += advanceX;
		}

		y += lineHeight;

		if ( j == (Uint32)mCursor.y )
			invalidateCursor();
	}

	bool redrawCursor = mSnapshot && mSnapshot->cursorVisible && !IS_SET( MODE_HIDE ) &&
						( !mUseFrameBuffer || mDirtyCursor );
	bool mustRenderUnderline = false;

	if ( redrawCursor ) {
		mDirtyCursor = false;
		Color drawcol;

		if ( IS_SET( MODE_REVERSE ) ) {
			if ( mSnapshot->cursorSelected ) {
				drawcol = mColorScheme.getCursor();
			} else {
				drawcol = mColorScheme.getBackground();
			}
		} else {
			drawcol =
				mSnapshot->cursorSelected ? mColorScheme.getBackground() : mColorScheme.getCursor();
		}

		mPrimitives.setColor( drawcol );

		/* draw the new one */
		if ( IS_SET( MODE_FOCUSED ) ) {
			switch ( mCursorMode ) {
				case StExtension: {
					auto* gd = mFont->getGlyphDrawable(
						mCursorMode == StExtension ? 0xFB04 /* TUX */ : mCursorGlyph.u, mFontSize );
					gd->setColor( termColor( mCursorGlyph.fg ) );
					gd->setDrawMode( GlyphDrawable::DrawMode::Text );
					gd->draw(
						{ pos.x + mCursor.x * spaceCharAdvanceX, pos.y + mCursor.y * lineHeight } );
					break;
				}
				case BlinkUnderline: {
					if ( !isBlinkingCursorVisible() )
						break;
				}
				case SteadyUnderline: {
					mustRenderUnderline = true;
					break;
				}
				case BlinkBar: {
					if ( !isBlinkingCursorVisible() )
						break;
				}
				case SteadyBar: {
					mPrimitives.drawRectangle( Rectf(
						{ pos.x + mCursor.x * spaceCharAdvanceX, pos.y + mCursor.y * lineHeight },
						{ std::ceil( PixelDensity::dpToPx( 1 ) ), lineHeight } ) );
					break;
				}
				case BlinkingBlock:
				case BlinkingBlockDefault: {
					if ( !isBlinkingCursorVisible() )
						break;
				}
				case SteadyBlock:
				case TerminalCursorMode::MAX_CURSOR: {
					mPrimitives.drawRectangle( Rectf(
						{ pos.x + mCursor.x * spaceCharAdvanceX, pos.y + mCursor.y * lineHeight },
						{ spaceCharAdvanceX, lineHeight } ) );
					break;
				}
			}
		} else {
			Vector2f cpos{ pos.x + mCursor.x * spaceCharAdvanceX, pos.y + mCursor.y * lineHeight };
			mPrimitives.setColor( drawcol );
			mPrimitives.drawRectangle(
				Rectf( Vector2f( cpos.x, cpos.y ), { spaceCharAdvanceX, cursorThickness } ) );
			mPrimitives.drawRectangle(
				Rectf( Vector2f( cpos.x, cpos.y ), { cursorThickness, lineHeight } ) );
			mPrimitives.drawRectangle( Rectf( Vector2f( cpos.x + spaceCharAdvanceX, cpos.y ),
											  { cursorThickness, lineHeight } ) );
			mPrimitives.drawRectangle(
				Rectf( Vector2f( cpos.x, cpos.y + lineHeight - cursorThickness ),
					   { spaceCharAdvanceX, cursorThickness } ) );
		}
	}

	if ( foregroundVBO ) {
		mFont->getTexture( mFontSize )->bind();
		if ( dirtyFG )
			foregroundVBO->update( VERTEX_FLAGS_DEFAULT, false );
		foregroundVBO->bind();
		foregroundVBO->draw();
		foregroundVBO->unbind();
	}

	if ( foregroundVBO && !mVBClusters.empty() ) {
		bool textureBound = false;
		for ( const auto& vbo : mVBClusters ) {
			if ( vbo->getVertexCount() == 0 )
				continue;
			if ( !textureBound ) {
				mFont->getTexture( mFontSize )->bind();
				textureBound = true;
			}
			if ( dirtyFG )
				vbo->update( VERTEX_FLAGS_DEFAULT, false );
			vbo->bind();
			vbo->draw();
			vbo->unbind();
		}
	}

	if ( !mVBStyles.empty() ) {
		if ( dirtyFG ) {
			for ( const auto& vbo : mVBStyles ) {
				if ( vbo->getVertexCount() )
					vbo->update( VERTEX_FLAGS_PRIMITIVE, false );
			}
		}
		for ( const auto& vbo : mVBStyles ) {
			if ( vbo->getVertexCount() == 0 )
				continue;
			vbo->bind();
			vbo->draw();
			vbo->unbind();
		}
	}
	mGraphicsRenderer->draw( KittyGraphicsRenderer::Pass::NonNegative, pos, cellSize,
							 graphicsGridSize );

	// Underline is rendered after foreground render because it usually clashes with the underlines
	// decorations and ends up being not visible, I prefer to do this even it it's not standard.
	if ( mustRenderUnderline ) {
		mPrimitives.drawRectangle(
			Rectf( { pos.x + mCursor.x * spaceCharAdvanceX,
					 pos.y + mCursor.y * lineHeight + lineHeight - cursorThickness },
				   { spaceCharAdvanceX, cursorThickness } ) );
	}

	if ( mFrameBuffer && pos.y + lineHeight * mRows < mSize.getHeight() ) {
		mPrimitives.setColor( background );
		if ( transparent )
			mPrimitives.setBlendMode( ReplaceBlend );
		mPrimitives.drawRectangle(
			{ { pos.x, pos.y + lineHeight * mRows },
			  { mSize.getWidth(), mSize.getHeight() - pos.y + lineHeight * mRows } } );
		if ( transparent ) {
			mPrimitives.setBlendMode( BlendMode::Alpha() );
			flushAndRestoreBlend();
		}
	}

	if ( mFrameBuffer ) {
		mFrameBuffer->unbind();
		if ( !scissors.empty() )
			GLi->getClippingMask()->setScissorsClipped( scissors );
	}
}

/* Joiners, variation selectors and tags: shaping hides them when the font lacks them. */
static bool isInvisibleInCluster( char32_t codepoint ) {
	return codepoint == 0x200C || codepoint == 0x200D ||
		   ( codepoint >= 0xFE00 && codepoint <= 0xFE0F ) ||
		   ( codepoint >= 0xE0000 && codepoint <= 0xE01EF );
}

bool TerminalDisplay::drawCluster( const TerminalGlyph& glyph, Float x, Float y, Float width,
								   const Color& fg, VertexBuffer* vbo ) {
	if ( !Text::TextShaperEnabled || mFont->getType() != FontType::TTF )
		return false;
	const std::u32string* cluster = mSnapshot->findCluster( glyphClusterId( glyph ) );
	if ( !cluster || cluster->empty() )
		return false;
	const bool bold = glyph.mode & ATTR_BOLD;
	const bool italic = glyph.mode & ATTR_ITALIC;
	FontTrueType* font = static_cast<FontTrueType*>( mFont );
	const auto layout =
		TextLayout::layout( String::View( cluster->data(), cluster->size() ), font, mFontSize,
							( bold ? Text::Bold : 0 ) | ( italic ? Text::Italic : 0 ) );
	if ( layout->paragraphs.empty() || layout->paragraphs.front().shapedGlyphs.empty() )
		return false;
	const auto& glyphs = layout->paragraphs.front().shapedGlyphs;

	/* Joiners and selectors left unligated draw nothing and take no width, whether the font
	 * lacks them (glyph 0) or maps them to a visible glyph. */
	const auto isInvisible = [cluster]( const ShapedGlyph& shaped ) {
		return shaped.stringIndex < cluster->size() &&
			   isInvisibleInCluster( ( *cluster )[shaped.stringIndex] );
	};

	/* A font without a ligature for the whole cluster (a ZWJ sequence it does not know) lays it
	 * out as separate glyphs that would cover the neighbor cells; draw the base codepoint then, as
	 * for a missing glyph. */
	Float advance = 0;
	for ( const ShapedGlyph& shaped : glyphs ) {
		if ( isInvisible( shaped ) )
			continue;
		if ( shaped.glyphIndex == 0 )
			return false;
		advance = eemax( advance, shaped.position.x + shaped.advance.x );
	}
	if ( advance > width * 1.5f )
		return false;

	const Float offset = advance < width ? std::floor( ( width - advance ) * 0.5f ) : 0.f;
	for ( const ShapedGlyph& shaped : glyphs ) {
		if ( isInvisible( shaped ) )
			continue;
		GlyphDrawable* gd = font->getShapedGlyphDrawable( shaped, mFontSize, bold, italic );
		if ( !gd )
			continue;
		gd->setColor( gd->getGlyphRenderMode() == GlyphRenderMode::Color ? Color::White : fg );
		gd->setDrawMode( italic ? GlyphDrawable::DrawMode::TextItalic
								: GlyphDrawable::DrawMode::Text );
		const Vector2f position = ( Vector2f( x + offset, y ) + shaped.position ).trunc();
		if ( vbo ) {
			gd->appendToVertexBuffer( vbo, position );
		} else {
			gd->draw( position );
		}
	}
	return true;
}

void TerminalDisplay::drawBg( bool toFBO ) {
	const bool transparent = isWindowTransparent();
	Primitives p;
	p.setForceDraw( toFBO );
	p.setColor( paintedBackground() );
	// The terminal replaces the opaque interface behind it, so that the desktop shows through.
	if ( transparent )
		p.setBlendMode( ReplaceBlend );

	if ( toFBO ) {
		p.drawRectangle( Rectf( Vector2f::Zero, mFrameBuffer->getSize().asFloat() ) );
	} else {
		p.drawRectangle( Rectf( mPosition.floor().asFloat(), mSize.asFloat() ) );
	}
	if ( transparent )
		flushAndRestoreBlend();
}

void TerminalDisplay::draw( const Vector2f& pos ) {
	if ( !mSession || !mSnapshot )
		return;

	mDrawing = true;

	// In a transparent window the cache, which holds the background too, replaces this area.
	if ( !mFrameBuffer || !isWindowTransparent() )
		drawBg();

	if ( !mFrameBuffer || mDirty )
		drawGrid( pos );

	if ( mFrameBuffer )
		drawFrameBuffer();

	// Hover decorations stay outside the framebuffer and never modify terminal cells/SGR.
	drawHyperlinkHover();

	if ( hasFocus() && mWindow->getIME().isEditing() ) {
		Rectf r = updateIMELocation();
		FontStyleConfig config;
		config.Font = mFont;
		config.CharacterSize = mFontSize;
		config.FontColor = termColor( mCursorGlyph.bg );
		mWindow->getIME().draw( r.getPosition(), r.getHeight(), config, config.FontColor,
								termColor( mCursorGlyph.fg ), true );
	}

	mDrawing = false;
	mDirty = false;
	mFullDirty = false;
}

const TerminalSnapshot::VisibleHyperlink* TerminalDisplay::findHyperlinkAt( const Vector2i& pos ) {
	Vector2i cell;
	if ( !mEnableOsc8Hyperlinks || !mSnapshot || mSnapshot->visibleHyperlinks.empty() ||
		 !gridCellAt( pos, cell ) )
		return nullptr;
	const auto offset = cell.y * mSnapshot->columns + cell.x;
	const auto& glyph = mSnapshot->cells[offset];
	const auto id = glyphLinkId( glyph );
	if ( id == 0 )
		return nullptr;
	if ( glyph.mode & ATTR_WDUMMY ) {
		// Character insertion/deletion can split a wide pair. An orphan dummy has no target.
		if ( cell.x == 0 || !( mSnapshot->cells[offset - 1].mode & ATTR_WIDE ) ||
			 glyphLinkId( mSnapshot->cells[offset - 1] ) != id )
			return nullptr;
	}
	const auto& links = mSnapshot->visibleHyperlinks;
	const auto found =
		std::lower_bound( links.begin(), links.end(), id,
						  []( const auto& link, uint16_t value ) { return link.id < value; } );
	if ( found == links.end() || found->id != id )
		return nullptr;
	return &*found;
}

bool TerminalDisplay::gridCellAt( const Vector2i& pos, Vector2i& cell ) {
	if ( !mSnapshot )
		return false;
	const Float x = pos.x - mPosition.x - mPadding.Left;
	const Float y = pos.y - mPosition.y - mPadding.Top;
	const Float cellWidth = mFont->getGlyph( 'A', mFontSize, false, false ).advance;
	const Float cellHeight = mFont->getFontHeight( mFontSize );
	if ( x < 0 || y < 0 || cellWidth <= 0 || cellHeight <= 0 ||
		 x >= mSnapshot->columns * cellWidth || y >= mSnapshot->rows * cellHeight )
		return false;
	cell = positionToGrid( pos );
	return cell.x >= 0 && cell.y >= 0 && cell.x < mSnapshot->columns && cell.y < mSnapshot->rows;
}

std::string TerminalDisplay::linkWorkingDirectory() const {
	// The shell's reported directory (OSC 7), else where the terminal started.
	if ( mSnapshot && !mSnapshot->currentWorkingDirectory.empty() )
		return mSnapshot->currentWorkingDirectory;
	return !mWorkingDir.empty() ? mWorkingDir : FileSystem::getCurrentWorkingDirectory();
}

static bool isBlankCell( const TerminalGlyph& glyph ) {
	return !( glyph.mode & ATTR_WDUMMY ) &&
		   ( glyph.u == 0 || glyph.u == ' ' || glyph.u == 0x10EEEE /* kitty placeholder */ );
}

/* The terminal wrapped this row into the next one. */
static bool isSoftWrapped( const TerminalSnapshot& snapshot, int row ) {
	return ( snapshot.cells[( row + 1 ) * snapshot.columns - 1].mode & ATTR_WRAP ) != 0;
}

/* The columns [first, second) between a row's indentation and its trailing blanks. */
static std::pair<int, int> rowTextBounds( const TerminalSnapshot& snapshot, int row ) {
	const auto* cells = snapshot.cells.data() + row * snapshot.columns;
	int begin = 0;
	int end = snapshot.columns;
	while ( end > 0 && isBlankCell( cells[end - 1] ) )
		--end;
	while ( begin < end && isBlankCell( cells[begin] ) )
		++begin;
	return { begin, end };
}

/* The first blank column in [begin, end), or end. */
static int findBlankColumn( const TerminalSnapshot& snapshot, int row, int begin, int end ) {
	const auto* cells = snapshot.cells.data() + row * snapshot.columns;
	while ( begin < end && !isBlankCell( cells[begin] ) )
		++begin;
	return begin;
}

/* Whether the application may have broken a word between this row and the next: full-screen
 * programs lay out their own lines, so nothing marks the wrap. Only a word that would not have fit
 * after this row's text qualifies, allowing for the margin such programs keep on the right. */
static bool mayBeHardWrapped( const TerminalSnapshot& snapshot, int row ) {
	constexpr int RightMargin = 4;
	if ( row + 1 >= snapshot.rows || isSoftWrapped( snapshot, row ) )
		return false;
	const int textEnd = rowTextBounds( snapshot, row ).second;
	const auto [begin, end] = rowTextBounds( snapshot, row + 1 );
	if ( textEnd == 0 || begin == end )
		return false;
	const int wordLength = findBlankColumn( snapshot, row + 1, begin, end ) - begin;
	return textEnd + wordLength > snapshot.columns - RightMargin;
}

std::optional<TerminalDisplay::Link>
TerminalDisplay::detectLinkAt( const Vector2i& pos, SmallVector<LinkSpan, 4>* spans ) {
	Vector2i cell;
	if ( !mDetectLinks || !gridCellAt( pos, cell ) )
		return std::nullopt;
	auto& cache = mLinkDetection;
	if ( cache.generation != mSnapshotGeneration || cache.cell != cell ) {
		cache.generation = mSnapshotGeneration;
		cache.cell = cell;
		cache.link.reset();
		cache.spans.clear();
		detectLink( cell );
	}
	if ( spans )
		*spans = cache.spans;
	return cache.link;
}

void TerminalDisplay::detectLink( const Vector2i& cell ) {
	// Match within the logical line: the rows soft-wrapped into the hovered one.
	const auto& snapshot = *mSnapshot;
	const auto firstRowOf = [&]( int row ) {
		while ( row > 0 && isSoftWrapped( snapshot, row - 1 ) )
			--row;
		return row;
	};
	const auto lastRowOf = [&]( int row ) {
		while ( row + 1 < snapshot.rows && isSoftWrapped( snapshot, row ) )
			++row;
		return row;
	};
	const auto isSingleWord = [&]( int first, int last ) {
		for ( int row = first; row <= last; ++row ) {
			const auto [begin, end] = rowTextBounds( snapshot, row );
			if ( findBlankColumn( snapshot, row, begin, end ) != end )
				return false;
		}
		return true;
	};

	// The application may have wrapped the lines around it too. A path continues past a neighbor
	// line only when that line is a single word, which keeps the candidates few in prose.
	constexpr std::size_t MaxHardWraps = 3;
	SmallVector<int, MaxHardWraps + 1> firsts;
	SmallVector<int, MaxHardWraps + 1> lasts;
	firsts.push_back( firstRowOf( cell.y ) );
	lasts.push_back( lastRowOf( cell.y ) );
	while ( firsts.size() <= MaxHardWraps && firsts.back() > 0 &&
			mayBeHardWrapped( snapshot, firsts.back() - 1 ) ) {
		const int last = firsts.back() - 1;
		firsts.push_back( firstRowOf( last ) );
		if ( !isSingleWord( firsts.back(), last ) )
			break;
	}
	while ( lasts.size() <= MaxHardWraps && mayBeHardWrapped( snapshot, lasts.back() ) ) {
		const int first = lasts.back() + 1;
		lasts.push_back( lastRowOf( first ) );
		if ( !isSingleWord( first, lasts.back() ) )
			break;
	}

	// Longest first: the start of a wrapped path can be an existing directory by itself.
	for ( std::size_t up = firsts.size(); up-- > 0; ) {
		for ( std::size_t down = lasts.size(); down-- > 0; ) {
			if ( detectLinkInRows( cell, firsts[up], lasts[down] ) )
				return;
		}
	}
}

bool TerminalDisplay::detectLinkInRows( const Vector2i& cell, int first, int last ) {
	const auto& snapshot = *mSnapshot;
	const int columns = snapshot.columns;
	const auto& cells = snapshot.cells;
	// At a hard wrap, the trailing blanks and the next row's indentation are layout, not text.
	const auto textBounds = [&]( int row ) {
		std::pair<int, int> bounds( 0, columns );
		if ( row > first && !isSoftWrapped( snapshot, row - 1 ) )
			bounds.first = rowTextBounds( snapshot, row ).first;
		if ( row < last && !isSoftWrapped( snapshot, row ) )
			bounds.second = rowTextBounds( snapshot, row ).second;
		return bounds;
	};
	const auto hoveredBounds = textBounds( cell.y );
	if ( cell.x < hoveredBounds.first || cell.x >= hoveredBounds.second )
		return false;

	const std::size_t base = static_cast<std::size_t>( first ) * columns;
	const std::size_t count = static_cast<std::size_t>( last - first + 1 ) * columns;
	std::string text;
	std::vector<std::size_t> offsets( count );
	std::pair<int, int> bounds;
	for ( std::size_t i = 0; i < count; ++i ) {
		const auto& glyph = cells[base + i];
		const int column = static_cast<int>( i % columns );
		if ( column == 0 )
			bounds = textBounds( first + static_cast<int>( i / columns ) );
		offsets[i] = text.size();
		if ( column < bounds.first || column >= bounds.second || ( glyph.mode & ATTR_WDUMMY ) )
			continue;
		// A wide character that does not fit in the last column wraps and leaves that column
		// blank: padding, not text.
		if ( ( glyph.mode & ( ATTR_WRAP | ATTR_WRAP_PADDING ) ) ==
			 ( ATTR_WRAP | ATTR_WRAP_PADDING ) )
			continue;
		if ( isGlyphCluster( glyph ) ) {
			if ( const auto* cluster = snapshot.findCluster( glyphClusterId( glyph ) ) ) {
				String::appendUtf8( String::View( cluster->data(), cluster->size() ), text );
				continue;
			}
		}
		const String::StringBaseType codepoint =
			glyph.u == 0 || glyph.u == 0x10EEEE /* kitty placeholder */ || glyph.u > 0x10FFFF
				? U' '
				: static_cast<String::StringBaseType>( glyph.u );
		String::appendUtf8( String::View( &codepoint, 1 ), text );
	}

	std::size_t hovered = static_cast<std::size_t>( cell.y - first ) * columns + cell.x;
	if ( ( cells[base + hovered].mode & ATTR_WDUMMY ) && cell.x > 0 )
		--hovered;

	// Match only within whole cells around the pointer: the pattern's cost grows with the square
	// of a long run without a match. A match reaching a cut edge would be truncated: no link.
	constexpr std::size_t WindowBytes = 512;
	std::size_t lo = hovered;
	std::size_t hi = hovered + 1;
	while ( lo > 0 && offsets[hovered] - offsets[lo - 1] <= WindowBytes )
		--lo;
	while ( hi < count && offsets[hi] - offsets[hovered] <= WindowBytes )
		++hi;
	const std::size_t windowStart = offsets[lo];
	const std::size_t windowEnd = hi < count ? offsets[hi] : text.size();
	const std::string_view window( text.data() + windowStart, windowEnd - windowStart );
	// The line also continues past the viewport when its last visible row still wraps. Where text
	// was cut, more of it could have extended the match, even when it stops short of the cut
	// (the pattern trims trailing punctuation): only whitespace before the cut ends a link.
	const bool cutBefore = lo > 0;
	const bool cutAfter = hi < count || isSoftWrapped( snapshot, last );
	auto match = TerminalLinks::findAt( window, offsets[hovered] - windowStart );
	const auto separated = []( std::string_view text ) {
		return text.find_first_of( " \t" ) != std::string_view::npos;
	};
	if ( !match || ( cutBefore && !separated( window.substr( 0, match->start ) ) ) ||
		 ( cutAfter && !separated( window.substr( match->end ) ) ) )
		return false;
	const std::size_t start = windowStart + match->start;
	const std::size_t end = windowStart + match->end;
	// Rows joined at a hard wrap are a guess: the link must cross every one of them.
	bool hardWrapped = false;
	for ( int row = first; row < last; ++row ) {
		if ( isSoftWrapped( snapshot, row ) )
			continue;
		hardWrapped = true;
		const std::size_t join = offsets[static_cast<std::size_t>( row + 1 - first ) * columns];
		if ( start >= join || end <= join )
			return false;
	}
	const std::string_view linkText( text.data() + start, end - start );
	std::string path;
	std::string location;
	std::string uri = TerminalLinks::resolve( linkText, linkWorkingDirectory(), &path, &location );
	// Only an existing path confirms that guess; nothing does it for a URL.
	if ( uri.empty() || ( hardWrapped && path.empty() ) )
		return false;

	auto& spans = mLinkDetection.spans;
	bool previousInLink = false;
	for ( std::size_t i = 0; i < count; ++i ) {
		const int row = first + static_cast<int>( i / columns );
		const int column = static_cast<int>( i % columns );
		if ( column == 0 )
			bounds = textBounds( row );
		if ( column < bounds.first || column >= bounds.second )
			continue;
		// A wide character's dummy half belongs to the link with its first half.
		const bool inLink = ( cells[base + i].mode & ATTR_WDUMMY )
								? previousInLink && column > 0
								: offsets[i] >= start && offsets[i] < end;
		previousInLink = inLink;
		if ( !inLink )
			continue;
		if ( !spans.empty() && spans.back().row == row && spans.back().end == column )
			++spans.back().end;
		else
			spans.push_back( { row, column, column + 1 } );
	}
	mLinkDetection.link =
		Link{ std::move( uri ), path.empty() ? std::string( linkText ) : std::move( path ),
			  std::move( location ), true };
	return true;
}

std::optional<TerminalDisplay::Link> TerminalDisplay::getLinkAt( const Vector2i& pos ) {
	if ( const auto* link = findHyperlinkAt( pos ) )
		return Link{ *link->uri, *link->uri, {}, false };
	return detectLinkAt( pos, nullptr );
}

void TerminalDisplay::setLinkDetectionEnabled( bool enabled ) {
	mDetectLinks = enabled;
	mLinkDetection = {};
	if ( !enabled && mHyperlinkHover && mHyperlinkHover->detected )
		clearHyperlinkHover();
}

std::optional<std::string> TerminalDisplay::getHyperlinkAt( const Vector2i& pos ) {
	if ( const auto* link = findHyperlinkAt( pos ) )
		return *link->uri;
	return std::nullopt;
}

void TerminalDisplay::updateHyperlinkHover( const Vector2i& pos, bool active ) {
	if ( !active ) {
		clearHyperlinkHover();
		return;
	}
	if ( const auto* link = findHyperlinkAt( pos ) ) {
		if ( mHyperlinkHover && mHyperlinkHover->active && mHyperlinkHover->id == link->id &&
			 mHyperlinkHover->generation == mSnapshotGeneration )
			return;
		if ( !isHyperlinkAllowed( *link->uri ) ) {
			clearHyperlinkHover();
			return;
		}
		if ( !mHyperlinkHover )
			mHyperlinkHover = std::make_unique<HyperlinkHover>();
		auto& hover = *mHyperlinkHover;
		if ( !hover.uri || *hover.uri != *link->uri ) {
			hover.uri = link->uri;
			hover.previewWidth = -1;
		}
		hover.id = link->id;
		hover.active = true;
		hover.detected = false;
		hover.generation = mSnapshotGeneration;
		hover.spans.clear();
		for ( int row = 0; row < mSnapshot->rows; ++row ) {
			const auto* cells = mSnapshot->cells.data() + row * mSnapshot->columns;
			for ( int column = 0; column < mSnapshot->columns; ) {
				if ( glyphLinkId( cells[column] ) != hover.id ) {
					++column;
					continue;
				}
				const int first = column++;
				while ( column < mSnapshot->columns && glyphLinkId( cells[column] ) == hover.id )
					++column;
				hover.spans.push_back( { row, first, column } );
			}
		}
		invalidate();
		return;
	}

	// A detected link keeps its hover while the pointer stays on it in the same snapshot.
	Vector2i cell;
	if ( mHyperlinkHover && mHyperlinkHover->active && mHyperlinkHover->detected &&
		 mHyperlinkHover->generation == mSnapshotGeneration && gridCellAt( pos, cell ) ) {
		for ( const auto& span : mHyperlinkHover->spans )
			if ( span.row == cell.y && cell.x >= span.first && cell.x < span.end )
				return;
	}
	SmallVector<LinkSpan, 4> spans;
	auto link = detectLinkAt( pos, &spans );
	if ( !link ) {
		clearHyperlinkHover();
		return;
	}
	if ( !mHyperlinkHover )
		mHyperlinkHover = std::make_unique<HyperlinkHover>();
	auto& hover = *mHyperlinkHover;
	if ( !hover.uri || *hover.uri != link->address ) {
		hover.uri = std::make_shared<const std::string>( std::move( link->address ) );
		hover.previewWidth = -1;
	}
	hover.id = 0;
	hover.active = true;
	hover.detected = true;
	hover.generation = mSnapshotGeneration;
	hover.spans = std::move( spans );
	invalidate();
}

void TerminalDisplay::clearHyperlinkHover() {
	if ( mHyperlinkHover && mHyperlinkHover->active ) {
		mHyperlinkHover->active = false;
		mHyperlinkHover->detected = false;
		mHyperlinkHover->id = 0;
		invalidate();
	}
}

std::string_view TerminalDisplay::getHoveredHyperlink() const {
	return mHyperlinkHover && mHyperlinkHover->active &&
				   mHyperlinkHover->generation == mSnapshotGeneration
			   ? std::string_view( *mHyperlinkHover->uri )
			   : std::string_view{};
}

void TerminalDisplay::drawHyperlinkHover() {
	if ( !mHyperlinkHover || !mHyperlinkHover->active || !mSnapshot ||
		 mHyperlinkHover->generation != mSnapshotGeneration )
		return;
	auto& hover = *mHyperlinkHover;
	const Float cellWidth = mFont->getGlyph( 'A', mFontSize, false, false ).advance;
	const Float cellHeight = mFont->getFontHeight( mFontSize );
	const Float thickness = eemax( 1.f, Math::roundDown( PixelDensity::dpToPx( 1.f ) ) );
	const Vector2f grid = mPosition.floor() + Vector2f( mPadding.Left, mPadding.Top );
	Primitives primitives;
	for ( const auto& span : hover.spans ) {
		const auto row = span.row * mSnapshot->columns;
		const Float bottom = grid.y + ( span.row + 1 ) * cellHeight;
		for ( auto first = span.first; first < span.end; ) {
			const auto& glyph = mSnapshot->cells[row + first];
			const bool underlined = glyph.mode & ATTR_UNDERLINE;
			auto end = first + 1;
			while ( end < span.end ) {
				const auto mode = mSnapshot->cells[row + end].mode;
				// A wide glyph's trailing cell shares its leading cell's decoration.
				if ( !( mode & ATTR_WDUMMY ) && bool( mode & ATTR_UNDERLINE ) != underlined )
					break;
				++end;
			}
			primitives.setColor( glyphForeground( glyph ) );
			// Plain links use the normal underline position. Already underlined text gets a
			// separate line below it, with a one-pixel gap instead of a thicker underline.
			const Float top = underlined ? bottom + 1.f : bottom - thickness;
			primitives.drawRectangle( Rectf( { grid.x + first * cellWidth, top },
											 { ( end - first ) * cellWidth, thickness } ) );
			first = end;
		}
	}
	const Float padding = PixelDensity::dpToPx( 4.f );
	const Float width = mSize.getWidth();
	if ( width <= 2 * padding || mSize.getHeight() < cellHeight + 2 * padding )
		return;
	const Float available = width - 2 * padding;
	if ( hover.previewWidth != available || hover.preview.getFont() != mFont ||
		 hover.preview.getCharacterSize() != static_cast<unsigned int>( mFontSize ) ) {
		hover.preview.setFont( mFont );
		hover.preview.setFontSize( mFontSize );
		hover.preview.setDirection( TextDirection::LeftToRight );
		auto text = String::fromUtf8( *hover.uri );
		const auto count =
			Text::findLastCharPosWithinLength( mFont, mFontSize, text, available, 0 );
		if ( count < text.size() ) {
			const String ellipsis( "…" );
			const Float suffix = Text::getTextWidth( mFont, mFontSize, ellipsis, 0 );
			text.resize( Text::findLastCharPosWithinLength( mFont, mFontSize, text,
															eemax( 0.f, available - suffix ), 0 ) );
			text += ellipsis;
		}
		hover.preview.setString( std::move( text ) );
		hover.previewWidth = available;
	}
	const Sizef size( eemin( width, hover.preview.getTextWidth() + 2 * padding ),
					  cellHeight + 2 * padding );
	const Vector2f position =
		mPosition.floor() + Vector2f( 0, mSize.getHeight() - size.getHeight() );
	const auto foreground = mColorScheme.getForeground();
	auto background = mColorScheme.getBackground();
	background.a = 255;
	const Float border = 1.f;
	const Float radius = eemin( PixelDensity::dpToPx( 4.f ), size.getHeight() * 0.5f );
	const Vector2f corner( position.x + size.getWidth() - radius, position.y + radius );
	// Inset only the top and right edges: the preview meets the pane's left/bottom edges
	// without a border. Filled quadrants keep the rounded corner independent of GL line widths.
	const auto fillPreview = [&]( const Color& color, Float inset ) {
		primitives.setColor( color );
		primitives.drawRectangle( Rectf( { position.x, position.y + inset },
										 { size.getWidth() - radius, size.getHeight() - inset } ) );
		primitives.drawRectangle( Rectf( corner, { radius - inset, size.getHeight() - radius } ) );
		primitives.drawArc( corner, radius - inset, 32, 90, 90 );
	};
	fillPreview( foreground, 0 );
	fillPreview( background, border );
	hover.preview.setFillColor( foreground );
	hover.preview.draw( eefloor( position.x + padding ), eefloor( position.y + padding ) );
}

bool TerminalDisplay::isHyperlinkAllowed( const std::string& uri ) {
	if ( uri.empty() || uri.size() > 8192 )
		return false;
	for ( size_t i = 0; i < uri.size(); ++i ) {
		const auto c = static_cast<unsigned char>( uri[i] );
		if ( c <= 0x20 || c == 0x7F || c == '\\' )
			return false;
		if ( c == '%' ) {
			if ( i + 2 >= uri.size() ||
				 !std::isxdigit( static_cast<unsigned char>( uri[i + 1] ) ) ||
				 !std::isxdigit( static_cast<unsigned char>( uri[i + 2] ) ) )
				return false;
			i += 2;
		}
	}
	URI parsed( uri );
	const auto& scheme = parsed.getScheme();
	return ( ( scheme == "http" || scheme == "https" ) && !parsed.getHost().empty() ) ||
		   ( scheme == "mailto" && !parsed.getPath().empty() );
}

Vector2i TerminalDisplay::positionToGrid( const Vector2i& pos ) {
	const Vector2f relPos = { pos.x - mPosition.x - mPadding.Left,
							  pos.y - mPosition.y - mPadding.Top };
	const Float cellWidth = mFont->getGlyph( 'A', mFontSize, false, false ).advance;
	const Float cellHeight = mFont->getFontHeight( mFontSize );
	const int columns = mSnapshot ? mSnapshot->columns : 0;
	const int rows = mSnapshot ? mSnapshot->rows : 0;

	// Clamp each axis independently so leaving a horizontal edge preserves the selected row.
	return { eeclamp( static_cast<int>( std::floor( relPos.x / cellWidth ) ), 0, columns ),
			 eeclamp( static_cast<int>( std::floor( relPos.y / cellHeight ) ), 0,
					  eemax( 0, rows - 1 ) ) };
}

Vector2i TerminalDisplay::positionToPixel( const Vector2i& pos ) const {
	const Sizei gridPixels = getGridPixelSize();
	const int x = static_cast<int>( std::floor( pos.x - mPosition.x - mPadding.Left ) );
	const int y = static_cast<int>( std::floor( pos.y - mPosition.y - mPadding.Top ) );
	return { eeclamp( x, 0, eemax( 0, gridPixels.getWidth() - 1 ) ),
			 eeclamp( y, 0, eemax( 0, gridPixels.getHeight() - 1 ) ) };
}

Sizei TerminalDisplay::getCellPixelSize() const {
	return {
		static_cast<int>( std::round( mFont->getGlyph( 'A', mFontSize, false, false ).advance ) ),
		static_cast<int>( std::round( mFont->getFontHeight( mFontSize ) ) ) };
}

Sizei TerminalDisplay::getGridPixelSize() const {
	const Sizei cell = getCellPixelSize();
	const int columns = mSnapshot ? mSnapshot->columns : static_cast<int>( mColumns );
	const int rows = mSnapshot ? mSnapshot->rows : static_cast<int>( mRows );
	return { columns * cell.getWidth(), rows * cell.getHeight() };
}

void TerminalDisplay::onSizeChange( bool fontChanged ) {
	Sizei gridSize( gridSizeFromTermDimensions(
		mFont, mFontSize,
		mSize - Vector2f( mPadding.Left + mPadding.Right, mPadding.Top + mPadding.Bottom ) ) );

	if ( mSession && ( fontChanged || !mSnapshot || gridSize.getWidth() != mSnapshot->columns ||
					   gridSize.getHeight() != mSnapshot->rows ) ) {
		const Sizei cellSize = getCellPixelSize();
		mSession->resize( gridSize.getWidth(), gridSize.getHeight(),
						  gridSize.getWidth() * cellSize.getWidth(),
						  gridSize.getHeight() * cellSize.getHeight() );
		// Rendering must continue using the currently published snapshot until the worker
		// publishes the resized grid. consumeSnapshot() updates mRows and mDirtyLines together;
		// shrinking the dirty vector here leaves drawGrid() indexing it with the old mRows.
		mDirtyLines.resize( std::max<std::size_t>( mRows, gridSize.getHeight() ), true );
	}

	if ( mFrameBuffer && ( mFrameBuffer->getWidth() < mSize.getWidth() ||
						   mFrameBuffer->getHeight() < mSize.getHeight() ) ) {
		if ( nullptr == mFrameBuffer ) {
			createFrameBuffer();
		} else {
			Sizei fboSize( getFrameBufferSize() );
			mFrameBuffer->resize( fboSize.getWidth(), fboSize.getHeight() );
		}
	}
	invalidateLines();
}

void TerminalDisplay::onProcessExit( int exitCode ) {
	sendEvent( { EventType::PROCESS_EXIT, String::toString( exitCode ) } );

	if ( !mSession || mProgram.empty() || exitCode != 0 || !mKeepAlive )
		return;

	auto processFactory = eeNew( ProcessFactory, () );

	Sizei termSize( mColumns, mRows );
	std::unique_ptr<IPseudoTerminal> pseudoTerminal = nullptr;
	std::string resumeToken;
	if ( mProgramResumeEnabled ) {
		resumeToken = ProgramResume::createToken();
		mEnv["OSC7577_TOKEN"] = resumeToken;
	}

	auto process =
		processFactory->createWithPseudoTerminal( mProgram, mArgs, mWorkingDir, termSize.getWidth(),
												  termSize.getHeight(), pseudoTerminal, mEnv );
	if ( mProgramResumeEnabled )
		mEnv["OSC7577_TOKEN"].clear();

	if ( !pseudoTerminal ) {
		eeSAFE_DELETE( processFactory );
		fprintf( stderr, "TerminalDisplay::onProcessExit: Failed to create pseudo terminal\n" );
		sendEvent( { EventType::RESTART_FAILURE, "Failed to create pseudo terminal" } );
		return;
	}

	if ( !process ) {
		eeSAFE_DELETE( processFactory );
		fprintf( stderr, "TerminalDisplay::onProcessExit: Failed to spawn process\n" );
		sendEvent( { EventType::RESTART_FAILURE, "Failed to spawn process" } );
		return;
	}

	mSession->restart( std::move( pseudoTerminal ), std::move( process ),
					   std::move( resumeToken ) );

	eeSAFE_DELETE( processFactory );
}

void TerminalDisplay::onTextInput( const Uint32& chr ) {
	mCursorActivity.restart();
	if ( !mSession )
		return;
	mSession->textInput( chr );
	mDirty = true;
}

void TerminalDisplay::onTextEditing( const String&, const Int32&, const Int32& ) {
	if ( !mSession )
		return;
	invalidateCursor();
	updateIMELocation();
}

bool TerminalDisplay::isRegisteredShortcut( const Keycode& keyCode, const Uint32& mod ) const {
	Uint32 smod = Input::sanitizeMod( mod );
	auto scIt = terminalKeyMap.Shortcuts().find( keyCode );
	if ( scIt != terminalKeyMap.Shortcuts().end() ) {
		for ( auto& k : scIt->second ) {
			if ( k.mask == KEYMOD_CTRL_SHIFT_ALT_META || k.mask == smod ) {
				if ( IS_SET( MODE_APPKEYPAD ) ? k.appkey < 0 : k.appkey > 0 )
					continue;

				if ( IS_SET( MODE_NUMLOCK ) && k.appkey == 2 )
					continue;

				if ( IS_SET( MODE_APPCURSOR ) ? k.appcursor < 0 : k.appcursor > 0 )
					continue;

				if ( !k.altscrn || ( k.altscrn == ( isAltScr() ? 1 : -1 ) ) ) {
					return true;
				}
			}
		}
	}
	return false;
}

void TerminalDisplay::onKeyDown( const Keycode& keyCode, const Uint32& chr, const Uint32& mod,
								 const Scancode& scancode, bool repeat ) {
	mCursorActivity.restart();
	if ( mWindow->getIME().isEditing() )
		return;
	Uint32 smod = Input::sanitizeMod( mod );

	auto scIt = terminalKeyMap.Shortcuts().find( keyCode );
	if ( scIt != terminalKeyMap.Shortcuts().end() ) {
		for ( auto& k : scIt->second ) {
			if ( k.mask == KEYMOD_CTRL_SHIFT_ALT_META || k.mask == smod ) {
				if ( IS_SET( MODE_APPKEYPAD ) ? k.appkey < 0 : k.appkey > 0 )
					continue;

				if ( IS_SET( MODE_NUMLOCK ) && k.appkey == 2 )
					continue;

				if ( IS_SET( MODE_APPCURSOR ) ? k.appcursor < 0 : k.appcursor > 0 )
					continue;

				if ( !k.altscrn || ( k.altscrn == ( isAltScr() ? 1 : -1 ) ) ) {
					suppressKeyUp( scancode );
					action( k.action );
					return;
				}
			}
		}
	}

	mSession->keyEvent( { keyCode, scancode, chr, mod,
						  repeat ? KittyKeyEventType::Repeat : KittyKeyEventType::Press } );
}

void TerminalDisplay::onKeyUp( const Keycode& keyCode, const Uint32& chr, const Uint32& mod,
							   const Scancode& scancode ) {
	if ( scancode >= 0 && static_cast<size_t>( scancode ) < mSuppressedKeyUps.size() &&
		 mSuppressedKeyUps.test( static_cast<size_t>( scancode ) ) ) {
		mSuppressedKeyUps.reset( static_cast<size_t>( scancode ) );
		return;
	}
	if ( mSession )
		mSession->keyEvent( { keyCode, scancode, chr, mod, KittyKeyEventType::Release } );
}

void TerminalDisplay::suppressKeyUp( const Scancode& scancode ) {
	if ( scancode >= 0 && static_cast<size_t>( scancode ) < mSuppressedKeyUps.size() )
		mSuppressedKeyUps.set( static_cast<size_t>( scancode ) );
}

void TerminalDisplay::clearSuppressedKeys() {
	mSuppressedKeyUps.reset();
}

Font* TerminalDisplay::getFont() const {
	return mFont;
}

void TerminalDisplay::setFont( Font* font ) {
	if ( mFont != font ) {
		mFont = font;
		onSizeChange( true );
	}
}

FontHinting TerminalDisplay::getFontHinting() const {
	return mFontHinting;
}

void TerminalDisplay::setFontHinting( FontHinting fontHinting ) {
	if ( mFontHinting != fontHinting ) {
		mFontHinting = fontHinting;
		invalidateLines();
	}
}

FontAntialiasing TerminalDisplay::getFontAntialiasing() const {
	return mFontAntialiasing;
}

void TerminalDisplay::setFontAntialiasing( FontAntialiasing fontAntialiasing ) {
	if ( mFontAntialiasing != fontAntialiasing ) {
		mFontAntialiasing = fontAntialiasing;
		invalidateLines();
	}
}

const Float& TerminalDisplay::getFontSize() const {
	return mFontSize;
}

void TerminalDisplay::setFontSize( const Float& fontSize ) {
	Float fontSizeClamp = eeclamp( fontSize, 4.f, 120.f );
	if ( mFontSize != fontSizeClamp ) {
		mFontSize = fontSizeClamp;
		onSizeChange( true );
	}
}

const Vector2f& TerminalDisplay::getPosition() const {
	return mPosition;
}

void TerminalDisplay::setPosition( const Vector2f& position ) {
	mPosition = position;
	invalidate();
}

const Sizef& TerminalDisplay::getSize() const {
	return mSize;
}

void TerminalDisplay::setSize( const Sizef& size ) {
	if ( mSize != size ) {
		mSize = size;
		onSizeChange();
	}
}

void TerminalDisplay::setLayout( const Sizef& size, const Rectf& padding, Float fontSize ) {
	const Rectf pixelsPadding = padding.ceil();
	const bool fontChanged = mFontSize != fontSize;
	if ( fontChanged || mSize != size || mPadding != pixelsPadding ) {
		mFontSize = fontSize;
		mSize = size;
		mPadding = pixelsPadding;
		onSizeChange( fontChanged );
	}
}

void TerminalDisplay::setHostUIScale( Float scale ) {
	if ( mSession )
		mSession->setHostUIScale( scale );
}

void TerminalDisplay::invalidate() {
	mDirty = true;
}

void TerminalDisplay::invalidateCursor() {
	invalidateLine( mCursor.y );
	mDirtyCursor = true;
	mDirty = true;
	updateIMELocation();
}

void TerminalDisplay::invalidateLine( const int& line ) {
	if ( line >= (int)mDirtyLines.size() ) {
		mDirtyLines.resize( line + 1 );
	}
	mDirtyLines[line] = true;
	mDirty = true;
}

void TerminalDisplay::invalidateLines() {
	mDirtyLines.assign( mDirtyLines.size(), 1 );
	mDirty = true;
	mFullDirty = true;
}

void TerminalDisplay::setFocus( bool focus ) {
	if ( focus )
		updateIMELocation();

	if ( focus == mFocus )
		return;

	// focus loss
	if ( mFocus && !focus && mAlreadyClickedMButton ) {
		mWindow->getInput()->captureMouse( false );
	}

	mFocus = focus;
	if ( mFocus ) {
		mCursorActivity.restart();
		mMode |= MODE_FOCUSED;
		mWindow->startTextInput();
	} else {
		mMode &= ~MODE_FOCUSED;
	}
	if ( mSession )
		mSession->setFocus( focus );
	invalidateCursor();
}

Sizei TerminalDisplay::getFrameBufferSize() {
	return Sizei( Math::nextPowOfTwo( (int)mSize.getWidth() ),
				  Math::nextPowOfTwo( (int)mSize.getHeight() ) );
}

void TerminalDisplay::createFrameBuffer() {
	mFrameBuffer.reset();
	Sizei fboSize( getFrameBufferSize() );
	if ( fboSize.getWidth() < 1 )
		fboSize.setWidth( 1 );
	if ( fboSize.getHeight() < 1 )
		fboSize.setHeight( 1 );
	// Terminal content clips with scissors only (kitty images included), so the cache needs no
	// stencil, which would add a packed depth/stencil buffer the size of the texture.
	mFrameBuffer = FrameBuffer::New( fboSize.getWidth(), fboSize.getHeight(), false );

	// Frame buffer failed to create?
	if ( !mFrameBuffer || !mFrameBuffer->created() )
		mFrameBuffer.reset();
}

void TerminalDisplay::drawFrameBuffer() {
	if ( mFrameBuffer ) {
		Rect r( 0, 0, mSize.getWidth(), mSize.getHeight() );
		TextureRegion textureRegion( mFrameBuffer->getTexture(), r, r.getSize().asFloat() );
		// The cache of a transparent window is premultiplied, and replaces what is behind it.
		const bool transparent = isWindowTransparent();
		textureRegion.draw( mPosition.floor().x, mPosition.floor().y, Color::White, 0.f,
							Vector2f::One, transparent ? BlendMode::None() : BlendMode::Alpha() );
		if ( transparent )
			flushAndRestoreBlend();
	}
}

VertexBufferUniquePtr TerminalDisplay::createRowVBO( bool usesTexCoords ) {
	auto VBO = VertexBuffer::NewVertexArray(
		usesTexCoords ? VERTEX_FLAGS_DEFAULT : VERTEX_FLAGS_PRIMITIVE,
		mQuadVertex == 6 ? EE::Graphics::PRIMITIVE_TRIANGLES : EE::Graphics::PRIMITIVE_QUADS,
		mColumns * mQuadVertex, 0, VertexBufferUsageType::Stream );
	VBO->setGridSize( Sizei( mColumns, 1 ) );
	return VBO;
}

void TerminalDisplay::createVBO( VertexBufferUniquePtr& vbo, bool usesTexCoords ) {
	vbo = VertexBuffer::New( usesTexCoords ? VERTEX_FLAGS_DEFAULT : VERTEX_FLAGS_PRIMITIVE,
							 mQuadVertex == 6 ? EE::Graphics::PRIMITIVE_TRIANGLES
											  : EE::Graphics::PRIMITIVE_QUADS,
							 mRows * mColumns * mQuadVertex, 0, VertexBufferUsageType::Stream );
	vbo->resizeArray( VERTEX_FLAG_POSITION, mRows * mColumns * mQuadVertex );
	vbo->resizeArray( VERTEX_FLAG_COLOR, mRows * mColumns * mQuadVertex );
	vbo->setGridSize( Sizei( mColumns, mRows ) );
	if ( usesTexCoords )
		vbo->resizeArray( VERTEX_FLAG_TEXTURE0, mRows * mColumns * mQuadVertex );
}

void TerminalDisplay::initVBOs() {
	createVBO( mVBBackground, false );
	createVBO( mVBForeground, true );
	mVBStyles.clear();
	mVBClusters.clear();
	for ( Uint32 i = 0; i < mRows; ++i ) {
		mVBStyles.emplace_back( createRowVBO( false ) );
		mVBClusters.emplace_back( createRowVBO( true ) );
	}
}

Rectf TerminalDisplay::updateIMELocation() {
	if ( !Engine::isMainThread() || !hasFocus() )
		return {};
	Float fontSize = mFont->getFontHeight( mFontSize );
	Float spaceCharAdvanceX = mFont->getGlyph( 'A', mFontSize, false, false ).advance;
	auto pos = mPosition.floor() + Vector2f( mPadding.Left, mPadding.Top );
	Rectf r( { pos.x + mCursor.x * spaceCharAdvanceX, pos.y + mCursor.y * fontSize },
			 { spaceCharAdvanceX, fontSize } );
	mWindow->getIME().setLocation( r.asInt() );
	return r;
}

bool TerminalDisplay::useFrameBuffer() const {
	return mUseFrameBuffer;
}

}} // namespace eterm::Terminal
