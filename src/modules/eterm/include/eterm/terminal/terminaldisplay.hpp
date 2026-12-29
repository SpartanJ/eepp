#ifndef ETERM_TERMINALDISPLAY_HPP
#define ETERM_TERMINALDISPLAY_HPP

#include <eepp/core/small_vector.hpp>
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/keycodes.hpp>
#include <eepp/window/window.hpp>
#include <eterm/config.hpp>
#include <eterm/system/iprocessfactory.hpp>
#include <eterm/terminal/terminalcolorscheme.hpp>
#include <eterm/terminal/terminalsession.hpp>

#include <bitset>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

using namespace EE;
using namespace EE::Window;
using namespace EE::System;
using namespace eterm::System;
using namespace eterm::Terminal;

namespace EE { namespace Graphics {
class VertexBuffer;
}} // namespace EE::Graphics

namespace eterm { namespace Terminal {

class KittyGraphicsRenderer;

enum class TerminalShortcutAction {
	PASTE,
	PASTE_SELECTION,
	COPY,
	SCROLLUP_ROW,
	SCROLLDOWN_ROW,
	SCROLLUP_SCREEN,
	SCROLLDOWN_SCREEN,
	SCROLLUP_HISTORY,
	SCROLLDOWN_HISTORY,
	FONTSIZE_GROW,
	FONTSIZE_SHRINK
};

struct TerminalKey {
	Keycode keysym;
	Uint32 mask;
	const char* string;
	int appkey;
	int appcursor;
};

struct TerminalScancode {
	Scancode scancode;
	Uint32 mask;
	std::string string;
	int appkey;
	int appcursor;
};

struct TerminalShortcut {
	Keycode keysym;
	Uint32 mask;
	TerminalShortcutAction action;
	int appkey;
	int appcursor;
	int altscrn{ 0 }; /* 0: don't care, -1: not alt screen, 1: alt screen */
};

struct TerminalMouseShortcut {
	MouseButtonMask button;
	Uint32 mask;
	TerminalShortcutAction action;
	int appkey;
	int appcursor;
	int altscrn{ 0 }; /* 0: don't care, -1: not alt screen, 1: alt screen */
};

struct TerminalKeyMapEntry {
	Uint32 mask;
	std::string string;
	int appkey;
	int appcursor;
};

struct TerminalKeyMapShortcut {
	Uint32 mask;
	TerminalShortcutAction action;
	int appkey;
	int appcursor;
	int altscrn{ 0 }; /* 0: don't care, -1: not alt screen, 1: alt screen */
};

class EE_ETERM_API TerminalKeyMap {
  private:
	std::unordered_map<Keycode, std::vector<TerminalKeyMapEntry>> mKeyMap;
	std::unordered_map<Scancode, std::vector<TerminalKeyMapEntry>> mPlatformKeyMap;
	std::unordered_map<Keycode, std::vector<TerminalKeyMapShortcut>> mShortcuts;
	std::unordered_map<Uint32, std::vector<TerminalKeyMapShortcut>> mMouseShortcuts;

  public:
	TerminalKeyMap( const TerminalKey keys[], size_t keysLen, const TerminalScancode platformKeys[],
					size_t platformKeysLen, const TerminalShortcut shortcuts[], size_t shortcutsLen,
					const TerminalMouseShortcut mouseShortcuts[], size_t mouseShortcutsLen );

	inline const std::unordered_map<Keycode, std::vector<TerminalKeyMapEntry>>& KeyMap() const {
		return mKeyMap;
	}

	inline const std::unordered_map<Scancode, std::vector<TerminalKeyMapEntry>>&
	PlatformKeyMap() const {
		return mPlatformKeyMap;
	}

	inline const std::unordered_map<Keycode, std::vector<TerminalKeyMapShortcut>>&
	Shortcuts() const {
		return mShortcuts;
	}

	inline const std::unordered_map<Uint32, std::vector<TerminalKeyMapShortcut>>&
	MouseShortcuts() const {
		return mMouseShortcuts;
	}
};

extern TerminalKeyMap terminalKeyMap;

class EE_ETERM_API TerminalDisplay {
  public:
	enum class EventType {
		TITLE,
		ICON_TITLE,
		SCROLL_HISTORY,
		HISTORY_LENGTH_CHANGE,
		PROCESS_EXIT,
		BELL,
		CLIPBOARD,
		RESTART_FAILURE,
		WORKER_ERROR,
		PROGRAM_STATUS_CHANGE,
		UNKNOWN
	};

	struct Event {
		EventType type{ EventType::UNKNOWN };
		std::string eventData{};
	};

	typedef std::function<void( const TerminalDisplay::Event& event )> EventFunc;
	using DataFunc = std::function<void( const char*, size_t )>;
	using PromptStateChangedFunc = std::function<void( PromptState, std::string_view )>;

	static std::shared_ptr<TerminalDisplay>
	create( EE::Window::Window* window, Font* font, const Float& fontSize, const Sizef& pixelsSize,
			std::string program = "", std::vector<std::string> args = {},
			const std::string& workingDir = "", const size_t& historySize = 10000,
			IProcessFactory* processFactory = nullptr, bool useFrameBuffer = false,
			bool keepAlive = true, const std::unordered_map<std::string, std::string>& env = {} );

	/** Creates a session with its clipboard policy set before child output is parsed. */
	static std::shared_ptr<TerminalDisplay>
	create( EE::Window::Window* window, Font* font, const Float& fontSize, const Sizef& pixelsSize,
			std::string program, std::vector<std::string> args, const std::string& workingDir,
			const size_t& historySize, IProcessFactory* processFactory, bool useFrameBuffer,
			bool keepAlive, const std::unordered_map<std::string, std::string>& env,
			TerminalSessionOptions options );

	~TerminalDisplay();

	void resetColors();
	int resetColor( const Uint32& index, const char* name );
	bool getColor( const Uint32& index, unsigned char* r, unsigned char* g, unsigned char* b );

	void setClipboard( const char* text );
	const char* getClipboard() const;

	bool update( bool isMouseOverMe = true );

	Sizei getCellPixelSize() const;

	Sizei getGridPixelSize() const;

	void executeFile( const std::string& cmd );

	void executeBinary( const std::string& binaryPath, const std::string& args = "" );

	void action( TerminalShortcutAction action );

	bool hasTerminated() const;

	void draw();

	void onMouseDoubleClick( const Vector2i& pos, const Uint32& flags );

	void onMouseMove( const Vector2i& pos, const Uint32& flags );

	void onMouseDown( const Vector2i& pos, const Uint32& flags );

	void onMouseWheel( const Vector2f& offset );

	void onMouseUp( const Vector2i& pos, const Uint32& flags );

	/** Uses only the current immutable snapshot; pos has the same coordinates as mouse events. */
	std::optional<std::string> getHyperlinkAt( const Vector2i& pos );

	/** A link under the pointer: an OSC 8 hyperlink, or a URL or file path detected in the text
	 * (see TerminalLinks). */
	struct Link {
		std::string uri;	 // What opens.
		std::string address; // What the preview shows and copying copies.
		std::string location; // The ":line" or ":line:column" after a detected path, if any.
		bool detected{ false };
	};

	/** Like getHyperlinkAt(), falling back to a detected link; an OSC 8 hyperlink wins. */
	std::optional<Link> getLinkAt( const Vector2i& pos );

	/** Detect URLs and file paths in the text (on by default). */
	void setLinkDetectionEnabled( bool enabled );

	bool getLinkDetectionEnabled() const { return mDetectLinks; }

	/** UI-only hover feedback; no session command or worker lookup is performed. */
	void updateHyperlinkHover( const Vector2i& pos, bool active );

	void clearHyperlinkHover();

	/** Borrowed until the hover target changes or this display is destroyed. */
	std::string_view getHoveredHyperlink() const;

	/** Explicit URI policy for user-initiated OSC 8 navigation. */
	static bool isHyperlinkAllowed( const std::string& uri );

	void onTextInput( const Uint32& chr );

	void onTextEditing( const String& text, const Int32& start, const Int32& length );

	void onKeyDown( const Keycode& keyCode, const Uint32& chr, const Uint32& mod,
					const Scancode& scancode, bool repeat = false );

	void onKeyUp( const Keycode& keyCode, const Uint32& chr, const Uint32& mod,
				  const Scancode& scancode );

	void suppressKeyUp( const Scancode& scancode );

	void clearSuppressedKeys();

	bool isRegisteredShortcut( const Keycode& keyCode, const Uint32& mod ) const;

	Font* getFont() const;

	void setFont( Font* font );

	FontHinting getFontHinting() const;

	/** Updates the externally-owned font hinting policy and invalidates cached terminal glyphs. */
	void setFontHinting( FontHinting fontHinting );

	FontAntialiasing getFontAntialiasing() const;

	/** Updates the externally-owned antialiasing policy and selects the matching draw path. */
	void setFontAntialiasing( FontAntialiasing fontAntialiasing );

	const Float& getFontSize() const;

	void setFontSize( const Float& FontSize );

	const Vector2f& getPosition() const;

	void setPosition( const Vector2f& position );

	const Sizef& getSize() const;

	void setSize( const Sizef& size );

	/** Applies framebuffer geometry and font size together before resizing the terminal grid. */
	void setLayout( const Sizef& size, const Rectf& padding, Float fontSize );

	void setHostUIScale( Float scale );

	bool isDirty() const { return mDirty; }

	void invalidate();

	void invalidateCursor();

	void invalidateLine( const int& line );

	void invalidateLines();

	bool hasFocus() const { return mFocus; }

	void setFocus( bool focus );

	bool isBlinkingCursor();

	const Rectf& getPadding() const;

	void setPadding( const Rectf& padding );

	const std::shared_ptr<TerminalSession>& getSession() const;

	void setSearchQuery( TerminalSearchQuery query );

	void navigateSearch( int direction );

	void clearSearch();

	Uint32 getSearchMatchCount() const;

	Int32 getCurrentSearchMatch() const;

	bool getVisibleCurrentSearchMatch( Vector2i& start, Vector2i& end ) const;

	Uint64 getSearchRequestId() const;

	std::string getSelection();

	bool hasSelection() const;

	TerminalSelectionMode getSelectionMode() const;

	int getProcessId() const;

	int getExitCode() const;

	void terminate();

	void setAllowMemoryTrimming( bool allow );

	void setAllowOsc52ClipboardWrite( bool allow );

	void setOsc8HyperlinksEnabled( bool enabled );

	bool getOsc8HyperlinksEnabled() const { return mEnableOsc8Hyperlinks; }

	void setGraphemeClusteringEnabled( bool enabled );

	void setDataCallback( DataFunc callback );

	void setPromptStateChangedCallback( PromptStateChangedFunc callback );

	/** The latest status reported by the programs in this terminal (OSC 7501 and OSC 9;4), or
	 * nullptr if none ever was. Immutable, so it can be retained. PROGRAM_STATUS_CHANGE announces a
	 * new one, on the UI thread. */
	const std::shared_ptr<const ProgramStatusSnapshot>& getProgramStatus() const {
		return mProgramStatus;
	}

	void setCursorMode( TerminalCursorMode mode );

	TerminalCursorMode getCursorMode() const;

	int scrollSize() const;

	int rowCount() const;

	int scrollPosition() const;

	Uint64 scrollTo( int position );

	Uint64 lastAppliedScrollCommand() const;

	Uint32 pushEventCallback( const EventFunc& func );

	void popEventCallback( const Uint32& id );

	Float getLineHeight() const;

	const TerminalColorScheme& getColorScheme() const;

	void setColorScheme( const TerminalColorScheme& colorScheme );

	Float getBackgroundOpacity() const;

	/** Opacity of the default background, from 0 to 1. It only has an effect in a window created
	 * with WindowStyle::Transparent, where the terminal replaces the interface behind it. Text
	 * and explicitly colored cells stay opaque. */
	void setBackgroundOpacity( Float opacity );

	bool isAltScr() const;

	const Uint32& getClickStep() const;

	void setClickStep( const Uint32& clickStep );

	bool getKeepAlive() const;

	void setKeepAlive( bool keepAlive );

	bool useFrameBuffer() const;

	const std::string& getProgram() const { return mProgram; }

	const std::vector<std::string>& getArgs() const { return mArgs; }

	const std::unordered_map<std::string, std::string>& getEnv() { return mEnv; }

	bool isProgramResumeEnabled() const { return mProgramResumeEnabled; }

	const std::string& getWorkingDir() const { return mWorkingDir; }

	/** Last validated local OSC 7 path, or empty if the origin is unknown/remote. */
	std::string getCurrentWorkingDirectory() const;

	bool isAppCapturingMouse() const;

	std::size_t getHistorySize() const { return mHistorySize; }

  protected:
	EE::Window::Window* mWindow;
	std::vector<Color> mColors;
	std::shared_ptr<TerminalSession> mSession;
	std::shared_ptr<const TerminalSnapshot> mSnapshot;
	std::shared_ptr<const ProgramStatusSnapshot> mProgramStatus;
	std::unique_ptr<KittyGraphicsRenderer> mGraphicsRenderer;
	struct HyperlinkHover;
	std::unique_ptr<HyperlinkHover> mHyperlinkHover;
	mutable std::string mClipboardUtf8;
	Uint32 mNumCallBacks{ 0 };
	std::map<Uint32, EventFunc> mCallbacks;
	DataFunc mDataCallback;
	PromptStateChangedFunc mPromptStateChangedCallback;

	Font* mFont{ nullptr };
	Float mFontSize{ 12 };
	Rectf mPadding;
	Vector2f mPosition;
	Sizef mSize;
	std::vector<bool> mDirtyLines;
	std::bitset<SCANCODES_NUM> mSuppressedKeyUps;
	bool mDirty{ true };
	bool mDirtyCursor{ true };
	bool mDrawing{ false };
	bool mFullDirty{ false };
	Uint8 mBackgroundAlpha{ 255 };
	Vector2i mCursor;
	TerminalGlyph mCursorGlyph;
	bool mEnableOsc8Hyperlinks{ true };
	bool mDetectLinks{ true };
	bool mUseColorEmoji{ true };
	bool mPasteNewlineFix{ true };
	bool mFocus{ true };
	bool mUseFrameBuffer{ true };
	bool mAlreadyClickedLButton{ false };
	bool mAlreadyClickedMButton{ false };
	bool mKeepAlive{ true };
	bool mDraggingSel{ false };
	bool mSelectionChangedByMouse{ false };
	bool mSelectionOverridesMouseCapture{ false };
	bool mExtendingSelection{ false };
	int mMode{ MODE_VISIBLE | MODE_FOCUSED };
	TerminalCursorMode mCursorMode{ SteadyUnderline };
	Clock mClock;
	Clock mCursorActivity;
	/** Time without input (keys, text, clicks, focus) after which the cursor stops blinking and
	 * stays visible, as UICodeEditor does; lets an idle loop sleep. */
	Time mCursorBlinkStopDelay{ Seconds( 60 ) };
	/** The cursor stopped blinking (see mCursorBlinkStopDelay) and is drawn steadily. MODE_BLINK
	 * also sets the phase of blinking text, which is then left in its visible phase. */
	bool mCursorBlinkStopped{ false };

	/** @return Whether a blinking cursor is in its visible phase. */
	bool isBlinkingCursorVisible() const { return mCursorBlinkStopped || ( mMode & MODE_BLINK ); }
	Clock mLastDoubleClick;
	Uint32 mColumns{ 0 };
	Uint32 mRows{ 0 };
	Uint32 mClickStep{ 5 };
	Uint64 mSnapshotGeneration{ 0 };
	FontHinting mFontHinting{ FontHinting::Full };
	FontAntialiasing mFontAntialiasing{ FontAntialiasing::Grayscale };
	FrameBufferUniquePtr mFrameBuffer;
	VertexBufferUniquePtr mVBBackground;
	VertexBufferUniquePtr mVBForeground;
	std::vector<VertexBufferUniquePtr> mVBStyles;
	/* Per row: the shaped glyphs of grapheme clusters, which may need more quads than their cells.
	 */
	std::vector<VertexBufferUniquePtr> mVBClusters;
	TerminalColorScheme mColorScheme;
	TerminalColorScheme mInitialColorScheme;
	Uint32 mQuadVertex{ 6 };
	Primitives mPrimitives;
	Vector2u mCurGridPos;
	Clock mLastAutoScroll;
	std::size_t mHistorySize{ 0 };

	std::string mProgram;
	std::vector<std::string> mArgs;
	std::unordered_map<std::string, std::string> mEnv;
	std::string mWorkingDir;

	TerminalDisplay( EE::Window::Window* window, Font* font, const Float& fontSize,
					 const Sizef& pixelsSize, const bool& useFrameBuffer );

	void draw( const Vector2f& pos );

	void drawGrid( const Vector2f& pos );

	Color termColor( unsigned int color ) const;

	Color glyphForeground( const TerminalGlyph& glyph ) const;

	/* A run of link cells on one row, [first, end). */
	struct LinkSpan {
		int row;
		int first;
		int end;
	};

	bool gridCellAt( const Vector2i& pos, Vector2i& cell );

	const TerminalSnapshot::VisibleHyperlink* findHyperlinkAt( const Vector2i& pos );

	std::optional<Link> detectLinkAt( const Vector2i& pos, SmallVector<LinkSpan, 4>* spans );

	void detectLink( const Vector2i& cell );

	/* Stores the link at the cell when it is found in the joined text of rows [first, last]. */
	bool detectLinkInRows( const Vector2i& cell, int first, int last );

	/* The last detection, hit or miss: hovering asks again every frame, and a miss costs as
	 * much as a hit. Valid for one snapshot generation and cell. */
	struct LinkDetection {
		Uint64 generation{ 0 };
		Vector2i cell{ -1, -1 };
		std::optional<Link> link;
		SmallVector<LinkSpan, 4> spans;
	};
	LinkDetection mLinkDetection;

	std::string linkWorkingDirectory() const;

	void drawHyperlinkHover();

	Vector2i positionToGrid( const Vector2i& pos );

	Vector2i positionToPixel( const Vector2i& pos ) const;

	void onSizeChange( bool fontChanged = false );

	void onProcessExit( int exitCode );

	void consumeSnapshot();

	void drainGraphicsUpdates();

	/** @return Whether a SnapshotReady notification was drained. */
	bool drainSessionEvents();

	void publishPrimarySelection();

	void finishMouseSelection();

	TerminalColorPalette makeColorPalette() const;

	void sendEvent( const TerminalDisplay::Event& event );

	Sizei getFrameBufferSize();

	void createFrameBuffer();

	void drawFrameBuffer();

	void createVBO( VertexBufferUniquePtr& vbo, bool usesTexCoords );

	VertexBufferUniquePtr createRowVBO( bool usesTexCoords );

	void initVBOs();

	void drawbox( float x, float y, float w, float h, Color fg, Color bg, ushort bd );

	bool drawCluster( const TerminalGlyph& glyph, Float x, Float y, Float width, const Color& fg,
					  VertexBuffer* vbo );

	void drawrect( const Color& col, const float& x, const float& y, const float& w,
				   const float& h );

	void drawpoint( const Color& col, const float& x, const float& y, const float& w,
					const float& h );

	void drawboxlines( float x, float y, float w, float h, Color fg, ushort bd );

	Rectf updateIMELocation();

	bool isWindowTransparent() const;

	Color paintedBackground() const;

	void drawBg( bool toFBO = false );

	void sanitizeInput( std::string& input );

	bool mProgramResumeEnabled{ false };
};

}} // namespace eterm::Terminal

#endif // ETERM_TERMINALDISPLAY_HPP
