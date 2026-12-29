#include "utest.hpp"
#include <algorithm>
#include <atomic>
#include <climits>
#include <cstdlib>
#include <deque>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/glyphdrawable.hpp>
#include <eepp/graphics/renderer/clippingmask.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/textlayout.hpp>
#include <eepp/system/base64.hpp>
#include <eepp/system/compression.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostreammemory.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/time.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/cursormanager.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/runtime.hpp>
#include <eepp/window/terminal/private/kittyuiscale.hpp>
#include <eterm/system/iprocess.hpp>
#include <eterm/system/processfactory.hpp>
#include <eterm/terminal/ipseudoterminal.hpp>
#include <eterm/terminal/iterminaldisplay.hpp>
#include <eterm/terminal/kittygraphicsrenderer.hpp>
#include <eterm/terminal/programstatusalerts.hpp>
#include <eterm/terminal/pseudoterminal.hpp>
#include <eterm/terminal/ptyoutputqueue.hpp>
#include <eterm/terminal/terminaldisplay.hpp>
#include <eterm/terminal/terminalemulator.hpp>
#include <eterm/terminal/terminalgraphics.hpp>
#include <eterm/terminal/terminallinks.hpp>
#include <eterm/terminal/terminalsearch.hpp>
#include <eterm/terminal/terminalsession.hpp>
#include <eterm/ui/uiterminal.hpp>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <thread>

#if EE_PLATFORM != EE_PLATFORM_WIN
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#endif

using namespace eterm::Terminal;
using namespace eterm::System;
using namespace EE::System;
using EE::Window::Private::KittyUIScale;

class MockPty : public IPseudoTerminal {
  public:
	std::string mBuffer;
	std::string mWrites;
	bool mLoopWrites{ true };
	size_t mMaxRead{ std::numeric_limits<size_t>::max() };
	std::deque<size_t> mReadSizes;
	size_t mReadOffset{ 0 };
	std::atomic<size_t> mBytesRead{ 0 };
	bool mAcceptReplies{ true };
	int mRefusedReplies{ 0 };
	int mOpenReplies{ 0 };
	int mCols = 80;
	int mRows = 24;
	int mPixelWidth = 0;
	int mPixelHeight = 0;
	int getNumColumns() const override { return mCols; }
	int getNumRows() const override { return mRows; }
	bool resize( int columns, int rows, int pixelWidth, int pixelHeight ) override {
		mCols = columns;
		mRows = rows;
		mPixelWidth = pixelWidth;
		mPixelHeight = pixelHeight;
		return true;
	}
	bool isTTY() const override { return true; }
	int write( const char* s, size_t n ) override {
		mWrites.append( s, n );
		if ( mLoopWrites )
			mBuffer.append( s, n );
		return n;
	}
	bool beginReply( size_t ) override {
		if ( !mAcceptReplies ) {
			++mRefusedReplies;
			return false;
		}
		++mOpenReplies;
		return true;
	}
	void endReply() override { --mOpenReplies; }
	int read( char* buf, size_t n, bool ) override {
		if ( mReadOffset == mBuffer.size() )
			return 0;
		size_t readLimit = mMaxRead;
		if ( !mReadSizes.empty() ) {
			readLimit = mReadSizes.front();
			mReadSizes.pop_front();
		}
		size_t toRead = std::min( { n, mBuffer.size() - mReadOffset, readLimit } );
		memcpy( buf, mBuffer.data() + mReadOffset, toRead );
		mReadOffset += toRead;
		mBytesRead.fetch_add( toRead, std::memory_order_relaxed );
		return toRead;
	}
};

class MockProcess : public IProcess {
  public:
	std::atomic<bool> mExited{ false };
	void checkExitStatus() override {}
	bool hasExited() const override { return mExited.load(); }
	int getExitCode() const override { return 0; }
	void terminate() override {}
	void waitForExit() override {}
	int pid() override { return 123; }
};

class SizingProcessFactory : public ProcessFactory {
  public:
	int columns{ 0 };
	int rows{ 0 };

	std::unique_ptr<IProcess>
	createWithPseudoTerminal( const std::string&, const std::vector<std::string>&,
							  const std::string&, int numColumns, int numRows,
							  std::unique_ptr<IPseudoTerminal>& outPseudoTerminal,
							  const std::unordered_map<std::string, std::string>& ) override {
		columns = numColumns;
		rows = numRows;
		auto pty = std::make_unique<MockPty>();
		pty->mCols = columns;
		pty->mRows = rows;
		outPseudoTerminal = std::move( pty );
		return std::make_unique<MockProcess>();
	}
};

static std::shared_ptr<const TerminalSnapshot>
waitForSnapshot( const std::shared_ptr<TerminalSession>& session,
				 const std::function<bool( const TerminalSnapshot& )>& predicate,
				 Time timeout = Milliseconds( 1000 ) ) {
	const auto deadline = MonotonicClock::now() + timeout;
	while ( MonotonicClock::now() < deadline ) {
		auto snapshot = session->snapshot();
		if ( snapshot && predicate( *snapshot ) )
			return snapshot;
		Sys::sleep( Milliseconds( 1 ) );
	}
	return nullptr;
}

static std::vector<TerminalSession::Event>
waitForProcessExitEvents( const std::shared_ptr<TerminalSession>& session ) {
	std::vector<TerminalSession::Event> events;
	const auto deadline = MonotonicClock::now() + Seconds( 1 );
	// The final snapshot can be visible before the worker queues the ordered exit event.
	while ( MonotonicClock::now() < deadline ) {
		bool exited = false;
		for ( auto& event : session->drainEvents() ) {
			exited |= event.type == TerminalSession::EventType::ProcessExit;
			events.emplace_back( std::move( event ) );
		}
		if ( exited )
			break;
		Sys::sleep( Milliseconds( 1 ) );
	}
	return events;
}

UTEST( eterm_display, startup_uses_default_grid_before_layout ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm startup dimensions", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto* font = app.getUI()->getUIThemeManager()->getDefaultFont();
	SizingProcessFactory factory;
	for ( const Sizef& size :
		  { Sizef{ 0, 0 }, Sizef{ 16, 16 }, Sizef{ 640, 0 }, Sizef{ 0, 480 } } ) {
		auto display = TerminalDisplay::create( app.getWindow(), font, 12, size, "shell", {}, "",
												100, &factory, false );
		ASSERT_TRUE( display != nullptr );
		EXPECT_EQ( 80, factory.columns );
		EXPECT_EQ( 24, factory.rows );
		ASSERT_TRUE(
			waitForSnapshot( display->getSession(), []( const TerminalSnapshot& snapshot ) {
				return snapshot.columns == 80 && snapshot.rows == 24;
			} ) != nullptr );
		display->update( false );
		EXPECT_EQ( 24, display->rowCount() );
	}
}

UTEST( eterm_display, cache_is_filled_whole_when_the_pane_is_clipped ) {
	using namespace EE::UI;
	using namespace EE::Window;
	UIApplication app( WindowSettings( 320, 240, "eterm clipped cache", WindowStyle::Hidden ),
					   UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto* window = app.getWindow();
	ASSERT_TRUE( window && window->isOpen() );
	auto* font = app.getUI()->getUIThemeManager()->getDefaultFont();
	auto scheme = TerminalColorScheme::getDefault();
	scheme.setBackground( Color( 200, 100, 50 ) );
	// Below a tab bar, as in eterm.
	const Rectf pane( 0, 24, window->getWidth(), window->getHeight() );
	SizingProcessFactory factory;
	auto display = TerminalDisplay::create( window, font, 12, pane.getSize(), "shell", {}, "", 100,
											&factory, true );
	ASSERT_TRUE( display != nullptr );
	display->setColorScheme( scheme );
	display->setPosition( pane.getPosition() );
	display->update( false );
	// An inverted first row differs from the plain background painted behind the cache.
	display->getSession()->write( "\033[41m\033[2K", true );
	// Wait for the row itself: the new color scheme publishes a snapshot of its own.
	ASSERT_TRUE( waitForSnapshot( display->getSession(), []( const TerminalSnapshot& next ) {
					 return !next.cells.empty() && next.cells.front().bg == 1;
				 } ) != nullptr );
	display->update( false );
	window->clear();
	auto* clippingMask = GLi->getClippingMask();
	clippingMask->clipEnable( pane.Left, pane.Top, pane.getWidth(), pane.getHeight() );
	display->draw();
	GlobalBatchRenderer::instance()->draw();
	clippingMask->clipDisable();
	const Color first = window->getFrontBufferImage().getPixel( pane.getWidth() / 2, 28 );
	EXPECT_TRUE( first != Color( 200, 100, 50 ) );
	EXPECT_GT( first.r, first.g + 50 );
}

UTEST( eterm_display, translucent_background_replaces_the_interface_behind ) {
	using namespace EE::UI;
	using namespace EE::Window;
	UIApplication app( WindowSettings( 320, 240, "eterm translucent background",
									   WindowStyle::Hidden | WindowStyle::Transparent ),
					   UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto* window = app.getWindow();
	ASSERT_TRUE( window != nullptr );
	if ( !( window->getWindowInfo()->WindowConfig.Style & WindowStyle::Transparent ) )
		UTEST_SKIP( "Transparent windows are not available" );
	const auto size = window->getSize();
	// The default framebuffer of a hidden window can discard draws on native Windows OpenGL.
	auto target = FrameBuffer::New( size.x, size.y, false, false, true, 4, window );
	ASSERT_TRUE( target && target->created() );
	auto* font = app.getUI()->getUIThemeManager()->getDefaultFont();
	auto scheme = TerminalColorScheme::getDefault();
	scheme.setBackground( Color( 200, 100, 50 ) );
	target->setClearColor( ColorAf( 0.f, 0.f, 1.f, 1.f ) );
	for ( const bool cached : { false, true } ) {
		SizingProcessFactory factory;
		auto display = TerminalDisplay::create( window, font, 12, size.asFloat(), "shell", {}, "",
												100, &factory, cached );
		ASSERT_TRUE( display != nullptr );
		display->setColorScheme( scheme );
		const auto expectBackground = [&]( const Color& expected ) {
			target->bind();
			target->clear();
			display->draw();
			GlobalBatchRenderer::instance()->draw();
			// The first row, repainted after each write, and the strip below the last row.
			for ( const int y : { 4, size.y - 1 } ) {
				Uint8 pixel[4]{};
				GLi->readPixels( size.x / 2, y, 1, 1, pixel );
				EXPECT_NEAR( expected.r, pixel[0], 2 );
				EXPECT_NEAR( expected.g, pixel[1], 2 );
				EXPECT_NEAR( expected.b, pixel[2], 2 );
				EXPECT_NEAR( expected.a, pixel[3], 2 );
			}
			target->unbind();
			// Interface shapes drawn later depend on it.
			EXPECT_TRUE( BlendMode::getPreBlendFunc() == BlendMode::Alpha() );
		};
		const Color translucent( 100, 50, 25, 128 );
		display->update( false );
		expectBackground( Color( 200, 100, 50 ) );
		display->setBackgroundOpacity( 0.5f );
		display->update( false );
		expectBackground( translucent );
		for ( const char* text : { "a", "b", "c" } ) {
			const auto snapshot = display->getSession()->snapshot();
			const auto generation = snapshot ? snapshot->generation : 0;
			display->getSession()->write( text, 1 );
			ASSERT_TRUE( waitForSnapshot( display->getSession(),
										  [generation]( const TerminalSnapshot& next ) {
											  return next.generation > generation;
										  } ) != nullptr );
			display->update( false );
			expectBackground( translucent );
		}
	}
}

UTEST( eterm_display, scene_fonts_fall_back_to_the_application_emoji_font ) {
	EE::UI::UIApplication app(
		WindowSettings( 320, 240, "eterm emoji fallback", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	// eterm loads its terminal font into the UI scene's scope; that scope's FontService must find
	// the emoji font UIApplication loads into the default scope, or emoji render blank.
	auto font = FontTrueType::New( "eterm-test-monospace", *app.getUI()->getResourceScope() );
	ASSERT_TRUE( font->loadFromFile( "assets/fonts/DejaVuSansMono.ttf" ) );
	ASSERT_TRUE( font->getFontService() != nullptr );
	EXPECT_TRUE( font->getFontService()->getColorEmojiFont() != nullptr ||
				 font->getFontService()->getEmojiFont() != nullptr );
	const Glyph emoji = font->getGlyph( 0x1F600, 24, false, false );
	EXPECT_TRUE( emoji.bounds.getWidth() > 0 && emoji.bounds.getHeight() > 0 );
}

UTEST( eterm_display, shaped_cluster_glyphs_share_the_terminal_font_texture ) {
	EE::UI::UIApplication app(
		WindowSettings( 320, 240, "eterm cluster shaping", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto font = FontTrueType::New( "eterm-test-clusters", *app.getUI()->getResourceScope() );
	ASSERT_TRUE( font->loadFromFile( "assets/fonts/DejaVuSansMono.ttf" ) );
	if ( !Text::TextShaperEnabled )
		UTEST_SKIP( "Built without the text shaper" );
	// The display draws every cluster glyph with the terminal font's texture bound, including
	// glyphs that shaping took from a fallback font such as the emoji font.
	const std::u32string clusters[] = { U"e\u0301", U"\u2764\uFE0F", U"\U0001F1E6\U0001F1F7" };
	bool usedFallbackFont = false;
	for ( const auto& cluster : clusters ) {
		auto layout = TextLayout::layout( String::View( cluster.data(), cluster.size() ),
										  font.get(), 24, Text::Regular );
		ASSERT_FALSE( layout->paragraphs.empty() );
		ASSERT_FALSE( layout->paragraphs.front().shapedGlyphs.empty() );
		for ( const ShapedGlyph& shaped : layout->paragraphs.front().shapedGlyphs ) {
			EXPECT_NE( 0u, shaped.glyphIndex );
			usedFallbackFont = usedFallbackFont || shaped.font != font.get();
			GlyphDrawable* drawable = font->getShapedGlyphDrawable( shaped, 24 );
			ASSERT_TRUE( drawable != nullptr );
			EXPECT_TRUE( drawable->getTexture().get() == font->getTexture( 24 ).get() );
		}
	}
	EXPECT_TRUE( usedFallbackFont );

	// An emoji sequence is shaped by the emoji font as a whole, even when the terminal font has
	// some of its codepoints (DejaVu has U+2764 and the digits), so it forms one glyph.
	if ( !font->getFontService()->getColorEmojiFont() )
		return;
	const std::u32string sequences[] = { U"\U0001F469\u200D\u2764\uFE0F\u200D\U0001F468",
										 U"1\uFE0F\u20E3", U"\u2764\uFE0F" };
	for ( const auto& sequence : sequences ) {
		auto layout = TextLayout::layout( String::View( sequence.data(), sequence.size() ),
										  font.get(), 24, Text::Regular );
		ASSERT_FALSE( layout->paragraphs.empty() );
		const auto& glyphs = layout->paragraphs.front().shapedGlyphs;
		ASSERT_EQ( static_cast<size_t>( 1 ), glyphs.size() );
		EXPECT_NE( 0u, glyphs[0].glyphIndex );
		EXPECT_TRUE( glyphs[0].font == font->getFontService()->getColorEmojiFont() );
	}
	// Text presentation keeps the terminal font.
	const std::u32string text = U"\u2764\uFE0E";
	auto layout = TextLayout::layout( String::View( text.data(), text.size() ), font.get(), 24, 0 );
	ASSERT_FALSE( layout->paragraphs.front().shapedGlyphs.empty() );
	EXPECT_TRUE( layout->paragraphs.front().shapedGlyphs[0].font == font.get() );
}

UTEST( eterm_display, startup_uses_grid_from_available_pixels ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm startup dimensions", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto* font = app.getUI()->getUIThemeManager()->getDefaultFont();
	const Float cellWidth = font->getGlyph( 'A', 12, false, false ).advance;
	const Float cellHeight = font->getFontHeight( 12 );
	SizingProcessFactory factory;
	auto display =
		TerminalDisplay::create( app.getWindow(), font, 12, { cellWidth * 100, cellHeight * 30 },
								 "shell", {}, "", 100, &factory, false );
	ASSERT_TRUE( display != nullptr );
	EXPECT_EQ( 100, factory.columns );
	EXPECT_EQ( 30, factory.rows );
}

UTEST( eterm_display, placeholder_grid_resizes_after_layout ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm layout dimensions", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto* font = app.getUI()->getUIThemeManager()->getDefaultFont();
	SizingProcessFactory factory;
	auto display = TerminalDisplay::create( app.getWindow(), font, 12, { 16, 16 }, "shell", {}, "",
											100, &factory, false );
	ASSERT_TRUE( display != nullptr );
	ASSERT_TRUE( waitForSnapshot( display->getSession(), []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 80 && snapshot.rows == 24;
				 } ) != nullptr );
	display->update( false );

	const Float cellWidth = font->getGlyph( 'A', 12, false, false ).advance;
	const Float cellHeight = font->getFontHeight( 12 );
	display->setSize( { cellWidth * 100, cellHeight * 30 } );
	ASSERT_TRUE( waitForSnapshot( display->getSession(), []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 100 && snapshot.rows == 30;
				 } ) != nullptr );
	display->update( false );
	EXPECT_EQ( 30, display->rowCount() );

	// Collapsed or not-yet-laid-out views must not send a one-row resize to the shell either.
	display->setSize( { 0, 0 } );
	ASSERT_TRUE( waitForSnapshot( display->getSession(), []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 80 && snapshot.rows == 24;
				 } ) != nullptr );
}

UTEST( eterm_display, widget_reflows_display_metrics_at_the_new_density ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm density reflow", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto* scene = app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	SizingProcessFactory factory;
	auto display =
		TerminalDisplay::create( app.getWindow(), scene->getUIThemeManager()->getDefaultFont(), 13,
								 { 300, 180 }, "shell", {}, "", 100, &factory, false );
	ASSERT_TRUE( display != nullptr );
	auto* terminal = eterm::UI::UITerminal::New( display );
	terminal->setSize( 300, 180 );
	terminal->setPadding( { 4, 2, 4, 2 } );
	for ( Float density : { 2.f, 1.5f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( 13.f * density, display->getFontSize() );
		EXPECT_EQ( 300.f * density, display->getSize().x );
		EXPECT_EQ( 180.f * density, display->getSize().y );
		EXPECT_EQ( 4.f * density, display->getPadding().Left );
		EXPECT_EQ( 2.f * density, display->getPadding().Top );
	}
}

class SelectionTestDisplay : public TerminalDisplay {
  public:
	SelectionTestDisplay( EE::Window::Window* window, Font* font,
						  std::shared_ptr<TerminalSession> session ) :
		TerminalDisplay( window, font, 12, { 400, 200 }, false ) {
		mPadding = { 10, 10, 10, 10 };
		mSession = std::move( session );
		consumeSnapshot();
	}

	using TerminalDisplay::glyphForeground;
	using TerminalDisplay::positionToGrid;
	using TerminalDisplay::termColor;

	void reverseScreen() { mMode |= MODE_REVERSE; }
};

UTEST( eterm_display, default_colors_follow_the_scheme_without_changing_ansi_colors ) {
	EE::UI::UIApplication app(
		WindowSettings( 320, 240, "eterm default colors", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), nullptr );
	std::vector<Color> palette( 16, Color::White );
	palette[0] = Color( "#21222c" );
	display.setColorScheme(
		{ "Dracula", Color( "#f8f8f2" ), Color( "#282a36" ), Color( "#f8f8f2" ), palette } );
	EXPECT_TRUE( display.termColor( GLYPH_COLOR_DEFAULT_BG ) == Color( "#282a36" ) );
	EXPECT_TRUE( display.termColor( GLYPH_COLOR_DEFAULT_FG ) == Color( "#f8f8f2" ) );
	EXPECT_TRUE( display.termColor( 0 ) == Color( "#21222c" ) );
	EXPECT_TRUE( display.termColor( 7 ) == Color::White );
	// OSC 10/11 and their resets change default-colored cells, independently of the palette.
	ASSERT_EQ( 0, display.resetColor( GLYPH_COLOR_DEFAULT_BG, "#123456" ) );
	ASSERT_EQ( 0, display.resetColor( GLYPH_COLOR_DEFAULT_FG, "#abcdef" ) );
	EXPECT_TRUE( display.termColor( GLYPH_COLOR_DEFAULT_BG ) == Color( "#123456" ) );
	EXPECT_TRUE( display.termColor( GLYPH_COLOR_DEFAULT_FG ) == Color( "#abcdef" ) );
	EXPECT_TRUE( display.termColor( 0 ) == Color( "#21222c" ) );
	EXPECT_TRUE( display.termColor( 7 ) == Color::White );
	ASSERT_EQ( 0, display.resetColor( GLYPH_COLOR_DEFAULT_BG, nullptr ) );
	EXPECT_TRUE( display.termColor( GLYPH_COLOR_DEFAULT_BG ) == Color( "#282a36" ) );
	ASSERT_EQ( 0, display.resetColor( GLYPH_COLOR_DEFAULT_FG, nullptr ) );
	ASSERT_EQ( 0, display.resetColor( 7, "#f8f8f2" ) );
	display.reverseScreen();
	TerminalGlyph glyph;
	glyph.fg = GLYPH_COLOR_DEFAULT_FG;
	glyph.bg = GLYPH_COLOR_DEFAULT_BG;
	EXPECT_TRUE( display.glyphForeground( glyph ) == Color( "#282a36" ) );
	glyph.fg = 7; // Same RGB as the scheme foreground, but explicitly selected.
	EXPECT_TRUE( display.glyphForeground( glyph ) == Color( "#f8f8f2" ).invert() );
}

UTEST( eterm_ui, applicationWheelDoesNotScrollHistoryOrAncestor ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm wheel propagation", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
										 1 ) );
	for ( bool alternateScreen : { false, true } ) {
		auto pty = std::make_unique<MockPty>();
		for ( int line = 0; line < 80; ++line )
			pty->mBuffer += "wheel history\r\n";
		pty->mBuffer += alternateScreen ? "\033[?1049h" : "\033[?1000h";
		pty->mLoopWrites = false;
		auto session =
			TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
		ASSERT_TRUE(
			waitForSnapshot( session, [alternateScreen]( const TerminalSnapshot& snapshot ) {
				return alternateScreen ? snapshot.altScreen
									   : ( snapshot.windowMode & MODE_MOUSEBTN ) != 0;
			} ) != nullptr );
		auto display = std::make_shared<SelectionTestDisplay>(
			app.getWindow(), app.getUI()->getUIThemeManager()->getDefaultFont(), session );
		EXPECT_EQ( alternateScreen, display->isAltScr() );
		EXPECT_EQ( !alternateScreen, display->isAppCapturingMouse() );
		auto* scroll = EE::UI::UIScrollView::New();
		scroll->setPixelsSize( 500, 300 );
		scroll->setParent( app.getUI()->getRoot() );
		auto* content = EE::UI::UIWidget::New();
		content->setPixelsSize( 450, 900 );
		content->setParent( scroll );
		int propagatedWheelEvents = 0;
		content->on( EE::Scene::Event::MouseWheel,
					 [&]( const EE::Scene::Event* ) { ++propagatedWheelEvents; } );
		auto* terminal = eterm::UI::UITerminal::New( display );
		terminal->setPixelsSize( 400, 200 );
		terminal->setParent( content );
		app.getUI()->flushDirtyStyleAndLayout();
		ASSERT_TRUE( scroll->getVerticalScrollBar()->isEnabled() );
		auto* input = app.getWindow()->getInput();
		input->setMousePos( terminal->convertToWorldSpace( { 40.f, 40.f } ).asInt() );
		app.getUI()->update( Milliseconds( 16 ) );
		const Float previousValue = terminal->getVerticalScrollBar()->getValue();
		InputEvent wheel{};
		wheel.Type = InputEvent::MouseWheel;
		wheel.WinID = app.getWindow()->getWindowID();
		wheel.wheel = { 0, 0.f, 1.f, InputEvent::WheelEvent::Normal };
		input->processEventForWindow( &wheel );
		app.getUI()->update( Milliseconds( 16 ) );
		EXPECT_NEAR( previousValue, terminal->getVerticalScrollBar()->getValue(), 0.0001f );
		wheel.wheel.y = 0.f;
		wheel.wheel.x = 1.f;
		input->processEventForWindow( &wheel );
		app.getUI()->update( Milliseconds( 16 ) );
		EXPECT_EQ( 0, propagatedWheelEvents );
		EXPECT_NEAR( 0.f, scroll->getVerticalScrollBar()->getValue(), 0.0001f );
		eeDelete( scroll );
	}
}

UTEST( eterm_ui, precise_wheel_burst_preserves_distance_without_duplicate_buttons ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm precise wheel", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	auto* source = pty.get();
	pty->mLoopWrites = false;
	pty->mBuffer = "\033[?1049h\033[?1000h\033[?1006h";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& s ) {
					 return s.altScreen && ( s.windowMode & MODE_MOUSEBTN );
				 } ) != nullptr );
	auto display = std::make_shared<SelectionTestDisplay>(
		app.getWindow(), app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	auto* terminal = eterm::UI::UITerminal::New( display );
	terminal->setParent( app.getUI()->getRoot() );
	terminal->setPixelsSize( 400, 200 );
	app.getUI()->flushDirtyStyleAndLayout();
	auto* input = app.getWindow()->getInput();
	for ( Float delta : { .25f, .25f, .25f, .25f, 3.f } ) {
		InputEvent wheel( InputEvent::MouseWheel );
		wheel.WinID = app.getWindow()->getWindowID();
		wheel.wheel = { 0, 0, delta, InputEvent::WheelEvent::Normal };
		ASSERT_TRUE( input->pushEvent( wheel ) );
	}
	input->setMousePos( terminal->convertToWorldSpace( { 40.f, 40.f } ).asInt() );
	app.getUI()->update( Milliseconds( 16 ) );
	const auto barrier = session->scrollTo( 0 );
	ASSERT_TRUE( waitForSnapshot( session, [barrier]( const TerminalSnapshot& s ) {
					 return s.lastAppliedScrollCommand >= barrier;
				 } ) != nullptr );
	EXPECT_EQ(
		static_cast<size_t>( 4 ),
		static_cast<size_t>( std::count( source->mWrites.begin(), source->mWrites.end(), 'M' ) ) );
	EXPECT_EQ(
		static_cast<size_t>( 4 ),
		static_cast<size_t>( std::count( source->mWrites.begin(), source->mWrites.end(), '<' ) ) );
	auto* dispatcher = app.getUI()->getUIEventDispatcher();
	dispatcher->setNodeDragging( terminal );
	dispatcher->sendMouseWheel( { 0.f, 1.f }, false );
	dispatcher->setNodeDragging( nullptr );
	const auto dragBarrier = session->scrollTo( 0 );
	ASSERT_TRUE( waitForSnapshot( session, [dragBarrier]( const TerminalSnapshot& s ) {
					 return s.lastAppliedScrollCommand >= dragBarrier;
				 } ) != nullptr );
	EXPECT_EQ(
		static_cast<size_t>( 4 ),
		static_cast<size_t>( std::count( source->mWrites.begin(), source->mWrites.end(), 'M' ) ) );

	eeDelete( terminal );
}

UTEST( eterm_display, selection_clamps_each_axis_independently ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm selection bounds", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto session = TerminalSession::create( std::make_unique<MockPty>(),
											std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 80 && snapshot.rows == 24;
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const Vector2i inside{ 110 + 3 * cell.getWidth(), 110 + 4 * cell.getHeight() };
	const auto grid = display.positionToGrid( inside );
	ASSERT_GT( grid.x, 0 );
	ASSERT_GT( grid.y, 0 );

	for ( int x : { -50, 0, 90, 10000 } ) {
		const auto outside = display.positionToGrid( { x, inside.y } );
		EXPECT_EQ( grid.y, outside.y );
		EXPECT_EQ( x < 110 ? 0 : 80, outside.x );
	}
	for ( int y : { -50, 0, 90, 10000 } ) {
		const auto outside = display.positionToGrid( { inside.x, y } );
		EXPECT_EQ( grid.x, outside.x );
		EXPECT_EQ( y < 110 ? 0 : 23, outside.y );
	}
}

UTEST( eterm_display, selection_released_outside_publishes_primary ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm outside selection release", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "outside drag";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.cells.empty() && snapshot.cells.front().u == 'o';
				 } ) != nullptr );

	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	auto* clipboard = app.getWindow()->getClipboard();
	ASSERT_FALSE( clipboard->supportsPrimarySelection() );
	EXPECT_FALSE( clipboard->hasPrimarySelection() );
	auto* input = app.getWindow()->getInput();
	const auto cell = display.getCellPixelSize();
	const Vector2i start{ 11, 11 };
	const Vector2i end{ 11 + 6 * cell.getWidth(), 11 };
	input->injectButtonPress( EE_BUTTON_LEFT );
	display.onMouseDown( start, EE_BUTTON_LMASK );
	display.onMouseMove( end, EE_BUTTON_LMASK );
	const auto selected = display.getSelection();
	ASSERT_FALSE( selected.empty() );
	EXPECT_FALSE( clipboard->hasPrimarySelection() );

	input->injectButtonRelease( EE_BUTTON_LEFT );
	display.update( false );
	EXPECT_TRUE( clipboard->hasPrimarySelection() );
	EXPECT_STDSTREQ( selected, clipboard->getPrimarySelectionText() );

	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.hasSelection;
				 } ) != nullptr );
	display.update();
	session->selectionClear();
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.hasSelection;
				 } ) != nullptr );
	display.update();
	EXPECT_FALSE( clipboard->hasPrimarySelection() );
}

UTEST( eterm_display, selection_shift_click_keeps_the_original_anchor ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm Shift-click selection", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "abcdefghij\r\nklmnopqrst\r\nuvwxyz";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.cells.empty() && snapshot.cells.front().u == 'a';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	session->selectionStart( 3, 1, 0 );
	session->selectionExtend( 5, 1, SEL_REGULAR, false );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.selection == "nop";
				 } ) != nullptr );

	auto* input = app.getWindow()->getInput();
	InputEvent shift( InputEvent::KeyDown );
	shift.key = {};
	shift.key.keysym.sym = KEY_LSHIFT;
	shift.key.keysym.scancode = input->getScancodeFromKey( KEY_LSHIFT );
	shift.key.keysym.mod = KEYMOD_LSHIFT;
	input->processEvent( &shift );
	const auto cell = display.getCellPixelSize();
	const Vector2i below{ 11 + 2 * cell.getWidth(), 11 + 2 * cell.getHeight() };
	display.onMouseDown( below, EE_BUTTON_LMASK );
	display.onMouseUp( below, EE_BUTTON_LMASK );
	EXPECT_STDSTREQ( "nopqrst\nuvw", display.getSelection() );

	const Vector2i above{ 11 + cell.getWidth(), 11 };
	display.onMouseDown( above, EE_BUTTON_LMASK );
	display.onMouseUp( above, EE_BUTTON_LMASK );
	EXPECT_STDSTREQ( "bcdefghij\nklmn", display.getSelection() );
	EXPECT_STDSTREQ( "bcdefghij\nklmn",
					 app.getWindow()->getClipboard()->getPrimarySelectionText() );
}

UTEST( eterm_display, selection_auto_scroll_uses_only_vertical_widget_bounds ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm selection auto-scroll", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	for ( int line = 0; line < 80; ++line )
		pty->mBuffer += "selection history\r\n";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.historyLength > 40;
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	display.setClickStep( 1 );
	auto* input = app.getWindow()->getInput();
	input->injectButtonPress( EE_BUTTON_LEFT );
	display.onMouseDown( { 150, 150 }, EE_BUTTON_LMASK );

	// Keep the auto-scroll timer eligible and leave the input position stale deliberately.
	Sys::sleep( Milliseconds( 20 ) );
	for ( const Vector2i& point :
		  { Vector2i{ -50, 150 }, Vector2i{ 700, 150 }, Vector2i{ -50, 100 }, Vector2i{ 700, 105 },
			Vector2i{ -50, 295 }, Vector2i{ 700, 300 } } ) {
		display.onMouseMove( point, EE_BUTTON_LMASK );
		session->requestSelection(); // Wait for the worker to process the motion.
		EXPECT_EQ( 0, session->snapshot()->scrollPosition );
	}

	// Crossing the top and bottom must still scroll even when X is outside the widget.
	display.onMouseMove( { -50, 99 }, EE_BUTTON_LMASK );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.scrollPosition == 1;
				 } ) != nullptr );
	Sys::sleep( Milliseconds( 20 ) );
	display.onMouseMove( { 700, 301 }, EE_BUTTON_LMASK );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.scrollPosition == 0;
				 } ) != nullptr );

	// The pointer can stay at y=0 while dragging above the first row in Quake mode.
	display.setPosition( { 100, 0 } );
	EE::Window::InputEvent motion( EE::Window::InputEvent::MouseMotion );
	motion.motion = {};
	motion.motion.x = 150;
	input->processEvent( &motion );
	for ( int scrollPosition : { 1, 2 } ) {
		Sys::sleep( Milliseconds( 20 ) );
		display.update( true );
		ASSERT_TRUE(
			waitForSnapshot( session, [scrollPosition]( const TerminalSnapshot& snapshot ) {
				return snapshot.scrollPosition == scrollPosition;
			} ) != nullptr );
	}

	// Periodic updates must also retain the unclamped Y coordinate outside the window.
	motion.motion.x = -50;
	motion.motion.y = -1;
	input->processEvent( &motion );
	Sys::sleep( Milliseconds( 20 ) );
	display.update( false );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.scrollPosition == 3;
				 } ) != nullptr );
	input->injectButtonRelease( EE_BUTTON_LEFT );
	display.onMouseUp( { 150, 150 }, EE_BUTTON_LMASK );
}

UTEST( eterm_session, command_wakeup_and_snapshot_immutability ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	ASSERT_TRUE( session != nullptr );

	session->writeRaw( "ABC" );
	auto first = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return snapshot.cells.size() >= 3 && snapshot.cells[0].u == 'A' &&
			   snapshot.cells[1].u == 'B' && snapshot.cells[2].u == 'C';
	} );
	ASSERT_TRUE( first != nullptr );
	ASSERT_TRUE( first->graphics != nullptr );
	EXPECT_EQ( static_cast<Uint64>( 0 ), first->graphics->requiredUpdateSequence );
	const Uint64 firstGeneration = first->generation;

	session->writeRaw( "\rXYZ" );
	auto second = waitForSnapshot( session, [firstGeneration]( const TerminalSnapshot& snapshot ) {
		return snapshot.generation > firstGeneration && snapshot.cells[0].u == 'X';
	} );
	ASSERT_TRUE( second != nullptr );
	EXPECT_EQ( static_cast<Rune>( 'A' ), first->cells[0].u );
	EXPECT_TRUE( second->generation > first->generation );
}

UTEST( eterm_session, skipped_snapshot_generation_requires_full_redraw ) {
	TerminalSnapshot snapshot;
	snapshot.generation = 42;
	EXPECT_TRUE( snapshot.dirtyRowsFollow( 41 ) );
	EXPECT_FALSE( snapshot.dirtyRowsFollow( 40 ) );
}

UTEST( eterm_session, graphics_update_queue_preserves_order_and_payloads ) {
	TerminalGraphicsUpdateQueue queue;
	auto pixels = std::make_shared<const std::vector<Uint8>>( 16, 0x7F );
	TerminalGraphicsUpdate create;
	create.type = TerminalGraphicsUpdateType::CreateImage;
	create.imageId = 7;
	create.pixels = pixels;
	TerminalGraphicsUpdate patch;
	patch.type = TerminalGraphicsUpdateType::UpdateRegion;
	patch.imageId = 7;
	patch.pixels = pixels;

	EXPECT_EQ( static_cast<Uint64>( 1 ), queue.enqueue( std::move( create ) ) );
	EXPECT_EQ( static_cast<Uint64>( 2 ), queue.enqueue( std::move( patch ) ) );
	EXPECT_EQ( static_cast<size_t>( 32 ), queue.queuedBytes() );
	auto updates = queue.drain();
	ASSERT_EQ( static_cast<size_t>( 2 ), updates.size() );
	EXPECT_EQ( static_cast<Uint64>( 1 ), updates[0].sequence );
	EXPECT_EQ( static_cast<Uint64>( 2 ), updates[1].sequence );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[0].type );
	EXPECT_EQ( TerminalGraphicsUpdateType::UpdateRegion, updates[1].type );
	EXPECT_TRUE( pixels == updates[0].pixels );
}

UTEST( eterm_session, graphics_update_queue_overflow_requires_resync ) {
	TerminalGraphicsUpdateQueue queue( 2, 8 );
	TerminalGraphicsUpdate update;
	update.type = TerminalGraphicsUpdateType::UpdateRegion;
	update.pixels = std::make_shared<const std::vector<Uint8>>( 8, 0xFF );
	queue.enqueue( update );
	queue.enqueue( std::move( update ) );

	EXPECT_TRUE( queue.needsResync() );
	auto updates = queue.drain();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::Resync, updates[0].type );
	EXPECT_EQ( static_cast<Uint64>( 2 ), updates[0].sequence );
	EXPECT_EQ( static_cast<size_t>( 0 ), queue.queuedBytes() );
}

UTEST( eterm_session, graphics_renderer_keeps_presentation_while_waiting_for_resync ) {
	KittyGraphicsRenderer renderer;
	auto presentation = std::make_shared<TerminalGraphicsPresentation>();
	presentation->placements.emplace_back();
	renderer.setPresentation( presentation );
	ASSERT_TRUE( renderer.hasPlacements( KittyGraphicsRenderer::Pass::NonNegative ) );
	TerminalGraphicsUpdate overflow;
	overflow.type = TerminalGraphicsUpdateType::Resync;
	EXPECT_EQ( KittyGraphicsRenderer::UpdateResult::ResyncNeeded,
			   renderer.applyUpdates( { overflow } ) );
	EXPECT_TRUE( renderer.hasPlacements( KittyGraphicsRenderer::Pass::NonNegative ) );
}

UTEST( eterm_session, graphics_renderer_commits_recovery_only_after_all_uploads ) {
	using namespace EE::UI;
	using namespace EE::Window;
	using Result = KittyGraphicsRenderer::UpdateResult;
	UIApplication app( WindowSettings( 160, 120, "Graphics recovery" ),
					   UIApplication::Settings( Sys::getProcessPath() + "../" ),
					   ContextSettings( false, 0 ) );
	ASSERT_TRUE( app.getWindow() );
	auto* window = app.getWindow();
	const auto size = window->getSize();
	// The default framebuffer of a hidden window can discard draws on native Windows OpenGL.
	auto target = FrameBuffer::New( size.x, size.y, false, false, true, 4, window );
	ASSERT_TRUE( target && target->created() );
	KittyGraphicsRenderer renderer;
	TerminalGraphicsUpdate image;
	image.imageId = 7;
	image.imageSize = Sizei( 1, 1 );
	image.pixels = std::make_shared<const std::vector<Uint8>>( 4, 0xFF );
	image.type = TerminalGraphicsUpdateType::CreateImage;
	image.sequence = 1;
	ASSERT_EQ( Result::Applied, renderer.applyUpdates( { image } ) );
	const auto presentationFor = []( KittyImageId imageId, Uint64 sequence ) {
		auto presentation = std::make_shared<TerminalGraphicsPresentation>();
		presentation->requiredUpdateSequence = sequence;
		auto& placement = presentation->placements.emplace_back();
		placement.imageId = imageId;
		placement.sourcePixels = Rect( 0, 0, 1, 1 );
		placement.columns = placement.rows = 1;
		return presentation;
	};
	const auto expectImage = [&]( const Color& expected ) {
		target->bind();
		target->clear();
		renderer.draw( KittyGraphicsRenderer::Pass::NonNegative, {}, size.asFloat(),
					   size.asFloat() );
		GlobalBatchRenderer::instance()->draw();
		Uint8 pixel[4]{};
		GLi->readPixels( size.x / 2, size.y / 2, 1, 1, pixel );
		target->unbind();
		EXPECT_EQ( expected.r, pixel[0] );
		EXPECT_EQ( expected.g, pixel[1] );
		EXPECT_EQ( expected.b, pixel[2] );
	};
	const auto oldPresentation = presentationFor( image.imageId, 1 );
	renderer.setPresentation( oldPresentation );
	expectImage( Color::White );

	TerminalGraphicsUpdate reset;
	reset.type = TerminalGraphicsUpdateType::ResetAll;
	reset.sequence = 3;
	auto replacement = image;
	replacement.imageId = 8;
	replacement.sequence = 4;
	replacement.pixels = std::make_shared<const std::vector<Uint8>>(
		std::initializer_list<Uint8>{ 0, 0, 255, 255 } );
	reset.recoveryPresentation = presentationFor( replacement.imageId, 5 );
	ASSERT_EQ( Result::Applied, renderer.applyUpdates( { reset, replacement } ) );
	EXPECT_EQ( Uint64{ 1 }, renderer.lastAppliedSequence() );
	expectImage( Color::White );
	auto incompleteImage = replacement;
	incompleteImage.sequence = 5;
	incompleteImage.pixels.reset();
	EXPECT_EQ( Result::RecoveryFailed, renderer.applyUpdates( { incompleteImage } ) );
	EXPECT_EQ( Uint64{ 1 }, renderer.lastAppliedSequence() );
	expectImage( Color::White );

	reset.sequence = 6;
	reset.recoveryPresentation = presentationFor( replacement.imageId, 7 );
	replacement.sequence = 7;
	EXPECT_EQ( Result::Applied, renderer.applyUpdates( { reset } ) );
	EXPECT_EQ( Uint64{ 1 }, renderer.lastAppliedSequence() );
	EXPECT_EQ( Result::Applied, renderer.applyUpdates( { replacement } ) );
	EXPECT_EQ( Uint64{ 7 }, renderer.lastAppliedSequence() );
	// A stale text snapshot cannot replace the newly committed placement metadata.
	renderer.setPresentation( oldPresentation );
	expectImage( Color::Blue );
}

UTEST( eterm_session, graphics_update_queue_accepts_one_frame_above_backlog_budget ) {
	TerminalGraphicsUpdateQueue queue( 4, 8 );
	TerminalGraphicsUpdate frame;
	frame.type = TerminalGraphicsUpdateType::CreateImage;
	frame.imageId = 7;
	frame.pixels = std::make_shared<const std::vector<Uint8>>( 12, 1 );
	EXPECT_EQ( static_cast<Uint64>( 1 ), queue.enqueue( frame ) );
	EXPECT_FALSE( queue.needsResync() );
	frame.type = TerminalGraphicsUpdateType::ReplaceImage;
	frame.pixels = std::make_shared<const std::vector<Uint8>>( 16, 2 );
	EXPECT_EQ( static_cast<Uint64>( 1 ), queue.enqueue( std::move( frame ) ) );
	EXPECT_EQ( static_cast<size_t>( 16 ), queue.queuedBytes() );
	auto updates = queue.drain();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[0].type );
	EXPECT_EQ( static_cast<Uint8>( 2 ), updates[0].pixels->front() );
}

UTEST( eterm_session, graphics_update_queue_keeps_recovery_across_another_overflow ) {
	TerminalGraphicsUpdateQueue queue( 4, 8 );
	TerminalGraphicsUpdate patch;
	patch.type = TerminalGraphicsUpdateType::UpdateRegion;
	patch.pixels = std::make_shared<const std::vector<Uint8>>( 8, 1 );
	queue.enqueue( patch );
	queue.enqueue( patch );
	ASSERT_TRUE( queue.needsResync() );
	queue.drain();

	TerminalGraphicsUpdate reset;
	reset.type = TerminalGraphicsUpdateType::ResetAll;
	TerminalGraphicsUpdate image;
	image.type = TerminalGraphicsUpdateType::CreateImage;
	image.pixels = std::make_shared<const std::vector<Uint8>>( 12, 2 );
	image.imageId = 7;
	TerminalGraphicsUpdate secondImage = image;
	secondImage.imageId = 8;
	auto presentation = std::make_shared<TerminalGraphicsPresentation>();
	queue.replace( { reset, image, secondImage }, presentation );
	EXPECT_EQ( Uint64{ 5 }, presentation->requiredUpdateSequence );
	EXPECT_FALSE( queue.needsResync() );
	queue.enqueue( patch );
	queue.enqueue( std::move( patch ) );
	EXPECT_TRUE( queue.needsResync() );
	EXPECT_EQ( static_cast<size_t>( 24 ), queue.queuedBytes() );
	auto updates = queue.drain();
	ASSERT_EQ( static_cast<size_t>( 2 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::ResetAll, updates[0].type );
	EXPECT_EQ( static_cast<Uint64>( 3 ), updates[0].sequence );
	EXPECT_TRUE( updates[0].recoveryPresentation == presentation );
	EXPECT_EQ( static_cast<Uint64>( 4 ), updates[1].sequence );
	EXPECT_EQ( static_cast<size_t>( 12 ), queue.queuedBytes() );
	updates = queue.drain();
	ASSERT_EQ( static_cast<size_t>( 2 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[0].type );
	EXPECT_EQ( static_cast<Uint64>( 5 ), updates[0].sequence );
	EXPECT_EQ( TerminalGraphicsUpdateType::Resync, updates[1].type );
	EXPECT_EQ( static_cast<Uint64>( 7 ), updates[1].sequence );
	EXPECT_EQ( static_cast<size_t>( 0 ), queue.queuedBytes() );
}

UTEST( eterm_session, graphics_update_queue_coalesces_superseded_video_frames ) {
	TerminalGraphicsUpdateQueue queue( 4, 8 );
	TerminalGraphicsUpdate create;
	create.type = TerminalGraphicsUpdateType::CreateImage;
	create.imageId = 7;
	create.pixels = std::make_shared<const std::vector<Uint8>>( 8, 1 );
	EXPECT_EQ( static_cast<Uint64>( 1 ), queue.enqueue( std::move( create ) ) );
	for ( Uint8 frame = 2; frame < 20; ++frame ) {
		TerminalGraphicsUpdate replacement;
		replacement.type = TerminalGraphicsUpdateType::ReplaceImage;
		replacement.imageId = 7;
		replacement.pixels = std::make_shared<const std::vector<Uint8>>( 8, frame );
		EXPECT_EQ( static_cast<Uint64>( 1 ), queue.enqueue( std::move( replacement ) ) );
	}
	EXPECT_FALSE( queue.needsResync() );
	EXPECT_EQ( static_cast<size_t>( 8 ), queue.queuedBytes() );
	auto updates = queue.drain();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[0].type );
	EXPECT_EQ( static_cast<Uint8>( 19 ), updates[0].pixels->front() );
}

UTEST( eterm_session, ordered_selection_request ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "ordered selection";
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.cells.empty() && snapshot.cells[0].u == 'o';
				 } ) != nullptr );

	session->selectionStart( 0, 0, 0 );
	session->selectionExtend( 6, 0, SEL_REGULAR, false );
	auto selection = session->requestSelection();
	ASSERT_TRUE( selection.has_value() );
	EXPECT_STDSTREQ( "ordered", *selection );
}

UTEST( eterm_session, loaded_command_latency_stays_bounded ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer.assign( 32 * 1024 * 1024, 'L' );
	pty->mMaxRead = 64;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	const auto readDeadline = MonotonicClock::now() + Milliseconds( 100 );
	while ( ptyPtr->mBytesRead.load( std::memory_order_relaxed ) == 0 &&
			MonotonicClock::now() < readDeadline )
		std::this_thread::yield();
	ASSERT_TRUE( ptyPtr->mBytesRead.load( std::memory_order_relaxed ) > 0 );

	const auto start = MonotonicClock::now();
	auto selection = session->requestSelection();
	const auto latency = MonotonicClock::now() - start;
	EXPECT_TRUE( selection.has_value() );
	EXPECT_TRUE( latency < Milliseconds( 50 ) );
}

UTEST( eterm_session, resize_and_output_are_serialized ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	session->resize( 40, 12 );
	session->writeRaw( "after resize" );
	auto snapshot = waitForSnapshot( session, []( const TerminalSnapshot& value ) {
		return value.columns == 40 && value.rows == 12 && !value.cells.empty() &&
			   value.cells[0].u == 'a';
	} );
	ASSERT_TRUE( snapshot != nullptr );
	EXPECT_EQ( static_cast<size_t>( 40 * 12 ), snapshot->cells.size() );
}

UTEST( eterm_session, closing_a_tab_resize_keeps_surviving_session_alive ) {
	auto survivorPty = std::make_unique<MockPty>();
	survivorPty->mCols = 151;
	survivorPty->mRows = 52;
	for ( int line = 0; line < 200; ++line )
		survivorPty->mBuffer += "survivor history " + std::to_string( line ) + "\r\n";
	auto survivorProcess = std::make_unique<MockProcess>();
	auto survivor =
		TerminalSession::create( std::move( survivorPty ), std::move( survivorProcess ), 1000 );
	ASSERT_TRUE( waitForSnapshot( survivor, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 151 && snapshot.rows == 52 &&
							snapshot.historyLength >= 100;
				 } ) != nullptr );

	auto temporaryPty = std::make_unique<MockPty>();
	temporaryPty->mCols = 151;
	temporaryPty->mRows = 52;
	auto temporaryProcess = std::make_unique<MockProcess>();
	auto temporary =
		TerminalSession::create( std::move( temporaryPty ), std::move( temporaryProcess ), 1000 );

	survivor->resize( 151, 50 );
	temporary->resize( 151, 50 );
	ASSERT_TRUE( waitForSnapshot( survivor, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 151 && snapshot.rows == 50;
				 } ) != nullptr );
	ASSERT_TRUE( waitForSnapshot( temporary, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 151 && snapshot.rows == 50;
				 } ) != nullptr );

	/* Queue the surviving resize before closing the temporary session so both workers can release
	 * and reallocate equal-sized terminal rows concurrently. */
	survivor->resize( 151, 52 );
	temporary.reset();
	ASSERT_TRUE( waitForSnapshot( survivor, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 151 && snapshot.rows == 52 &&
							snapshot.historyLength >= 100;
				 } ) != nullptr );
}

UTEST( eterm_session, scroll_snapshots_acknowledge_the_latest_ordered_command ) {
	auto pty = std::make_unique<MockPty>();
	for ( int line = 0; line < 80; ++line )
		pty->mBuffer += "history " + std::to_string( line ) + "\r\n";
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.historyLength >= 25;
				 } ) != nullptr );

	const Uint64 firstCommand = session->scrollTo( 10 );
	const Uint64 secondCommand = session->scrollTo( 25 );
	EXPECT_EQ( firstCommand + 1, secondCommand );
	auto acknowledged =
		waitForSnapshot( session, [secondCommand]( const TerminalSnapshot& snapshot ) {
			return snapshot.lastAppliedScrollCommand == secondCommand;
		} );
	ASSERT_TRUE( acknowledged != nullptr );
	EXPECT_EQ( 25, acknowledged->scrollPosition );
}

UTEST( eterm_session, presentation_rate_is_applied_on_the_worker ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	session->setPresentationRate( 120 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.presentationRate == 120;
				 } ) != nullptr );
}

UTEST( eterm_session, focus_reporting_is_ordered_on_worker ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[?1004h";
	for ( int line = 0; line < 40; ++line )
		pty->mBuffer += "Line " + std::to_string( line ) + "\r\n";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	auto enabled = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return snapshot.windowMode & MODE_FOCUS && snapshot.historyLength >= 5;
	} );
	ASSERT_TRUE( enabled != nullptr );
	const Uint64 scrollCommand = session->scrollTo( 5 );
	auto scrolled = waitForSnapshot( session, [scrollCommand]( const TerminalSnapshot& snapshot ) {
		return snapshot.lastAppliedScrollCommand == scrollCommand;
	} );
	ASSERT_TRUE( scrolled != nullptr );
	ASSERT_EQ( 5, scrolled->scrollPosition );

	session->setFocus( false );
	auto unfocused = waitForSnapshot( session, [scrolled]( const TerminalSnapshot& snapshot ) {
		return snapshot.generation > scrolled->generation &&
			   !( snapshot.windowMode & MODE_FOCUSED );
	} );
	ASSERT_TRUE( unfocused != nullptr );
	EXPECT_EQ( 5, unfocused->scrollPosition );
	ASSERT_TRUE( ptyPtr->mWrites.size() >= 3 );
	EXPECT_STDSTREQ( "\033[O", ptyPtr->mWrites.substr( ptyPtr->mWrites.size() - 3 ) );

	session->setFocus( true );
	auto refocused = waitForSnapshot( session, [unfocused]( const TerminalSnapshot& snapshot ) {
		return snapshot.generation > unfocused->generation && snapshot.windowMode & MODE_FOCUSED;
	} );
	ASSERT_TRUE( refocused != nullptr );
	EXPECT_EQ( 5, refocused->scrollPosition );
	ASSERT_TRUE( ptyPtr->mWrites.size() >= 3 );
	EXPECT_STDSTREQ( "\033[I", ptyPtr->mWrites.substr( ptyPtr->mWrites.size() - 3 ) );
}

UTEST( eterm_session, focus_commands_do_not_clear_selection ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "persistent selection";
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.cells.empty() && snapshot.cells[0].u == 'p';
				 } ) != nullptr );

	session->selectionStart( 0, 0, 0 );
	session->selectionExtend( 9, 0, SEL_REGULAR, false );
	auto selected = session->requestSelection();
	ASSERT_TRUE( selected.has_value() );
	ASSERT_STDSTREQ( "persistent", *selected );

	session->setFocus( false );
	session->setFocus( true );
	auto afterFocusChange = session->requestSelection();
	ASSERT_TRUE( afterFocusChange.has_value() );
	EXPECT_STDSTREQ( "persistent", *afterFocusChange );
}

UTEST( eterm_session, replaceable_events_coalesce_without_losing_ordered_events ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	session->drainEvents();
	session->writeRaw( "\033]0;first\a\033]0;second\a" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.title == "second";
				 } ) != nullptr );

	int titleEvents = 0;
	std::string title;
	for ( auto& event : session->drainEvents() ) {
		if ( event.type == TerminalSession::EventType::Title ) {
			++titleEvents;
			title = std::move( event.data );
		}
	}
	EXPECT_EQ( 1, titleEvents );
	EXPECT_STDSTREQ( "second", title );
}

UTEST( eterm_session, ordered_events_are_coalescing_barriers ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	session->drainEvents();
	session->writeRaw( "\033]0;before\a\a\033]0;after\a" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.title == "after";
				 } ) != nullptr );

	std::vector<TerminalSession::EventType> semanticEvents;
	for ( const auto& event : session->drainEvents() ) {
		if ( event.type == TerminalSession::EventType::Title ||
			 event.type == TerminalSession::EventType::Bell )
			semanticEvents.emplace_back( event.type );
	}
	ASSERT_EQ( static_cast<size_t>( 3 ), semanticEvents.size() );
	EXPECT_EQ( TerminalSession::EventType::Title, semanticEvents[0] );
	EXPECT_EQ( TerminalSession::EventType::Bell, semanticEvents[1] );
	EXPECT_EQ( TerminalSession::EventType::Title, semanticEvents[2] );
}

UTEST( eterm_session, reset_is_ordered_and_publishes_immediately ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "content";
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	auto populated = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return !snapshot.cells.empty() && snapshot.cells[0].u == 'c';
	} );
	ASSERT_TRUE( populated != nullptr );
	session->reset();
	auto reset = waitForSnapshot( session, [populated]( const TerminalSnapshot& snapshot ) {
		return snapshot.generation > populated->generation && !snapshot.cells.empty() &&
			   snapshot.cells[0].u == ' ';
	} );
	ASSERT_TRUE( reset != nullptr );
}

UTEST( eterm_session, process_exit_follows_buffered_output_and_final_snapshot ) {
	auto pty = std::make_unique<MockPty>();
	pty->mMaxRead = 1;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	MockProcess* processPtr = process.get();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	session->setDataEventsEnabled( true );
	session->writeRaw( std::string( 3 * 1024, 'Q' ) );
	const auto readDeadline = MonotonicClock::now() + Milliseconds( 100 );
	while ( ptyPtr->mBytesRead.load( std::memory_order_relaxed ) == 0 &&
			MonotonicClock::now() < readDeadline )
		std::this_thread::yield();
	ASSERT_TRUE( ptyPtr->mBytesRead.load( std::memory_order_relaxed ) > 0 );
	processPtr->mExited.store( true );

	size_t bytesRead = 0;
	bool sawExit = false;
	for ( const auto& event : waitForProcessExitEvents( session ) ) {
		if ( event.type == TerminalSession::EventType::Data )
			bytesRead += event.data.size();
		else if ( event.type == TerminalSession::EventType::ProcessExit )
			sawExit = true;
	}
	auto finalSnapshot = session->snapshot();
	ASSERT_TRUE( finalSnapshot && finalSnapshot->processExited );
	EXPECT_EQ( 0, finalSnapshot->exitCode );
	EXPECT_EQ( static_cast<size_t>( 3 * 1024 ), bytesRead );
	EXPECT_TRUE( sawExit );
}

UTEST( eterm_session, repeated_create_destroy_and_concurrent_workers ) {
	for ( int iteration = 0; iteration < 16; ++iteration ) {
		std::vector<std::shared_ptr<TerminalSession>> sessions;
		for ( int terminal = 0; terminal < 4; ++terminal ) {
			auto pty = std::make_unique<MockPty>();
			auto process = std::make_unique<MockProcess>();
			auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
			session->writeRaw( "worker" + std::to_string( terminal ) );
			sessions.emplace_back( std::move( session ) );
		}
		for ( const auto& session : sessions ) {
			EXPECT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
							 return !snapshot.cells.empty() && snapshot.cells[0].u == 'w';
						 } ) != nullptr );
		}
	}
}

UTEST( eterm_session, concurrent_shutdown_is_idempotent ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	std::vector<std::thread> shutdownThreads;
	for ( int thread = 0; thread < 4; ++thread )
		shutdownThreads.emplace_back( [session] { session->shutdown(); } );
	for ( auto& thread : shutdownThreads )
		thread.join();
	session->shutdown();
}

class MockDisplay : public ITerminalDisplay {
  public:
	std::vector<std::string> mClipboardWrites;

	void setClipboard( const char* text ) override { mClipboardWrites.emplace_back( text ); }

	std::vector<TerminalGlyph> mCells;
	int mColumns{ 0 };
	int mDrawLines{ 0 };
	int mDrawEnds{ 0 };
	std::vector<int> mPublishedScrollPositions;
	std::string mTitle;
	uint32_t mFirstMode{ 0 };
	uint32_t mSecondMode{ 0 };
	TerminalGlyph mFirstGlyph;
	TerminalGlyph mSecondGlyph;
	std::vector<Uint32> mResetColorIndices;
	int mResetColorsCount{ 0 };
	Uint32 mBackground{ 0x101010FF };
	std::shared_ptr<TerminalGraphicsPresentation> mGraphics;
	bool drawBegin( Uint32 columns, Uint32 rows ) override {
		mColumns = columns;
		mCells.resize( columns * rows );
		return true;
	}
	void drawLine( Line line, int x1, int y, int x2 ) override {
		std::copy( line + x1, line + x2, mCells.begin() + y * mColumns + x1 );
		++mDrawLines;
		if ( y == 0 ) {
			mFirstMode = line[0].mode;
			mSecondMode = line[1].mode;
			mFirstGlyph = line[0];
			mSecondGlyph = line[1];
		}
	}
	void drawCursor( int, int, TerminalGlyph, int, int, TerminalGlyph ) override {}
	void drawEnd() override {
		++mDrawEnds;
		if ( mEmulator )
			mPublishedScrollPositions.emplace_back( mEmulator->scrollPos() );
	}
	void setTitle( const char* title ) override { mTitle = title ? title : ""; }
	void resetColors() override { ++mResetColorsCount; }
	void drawGraphics( std::shared_ptr<TerminalGraphicsPresentation> presentation,
					   std::vector<TerminalGraphicsUpdate> ) override {
		mGraphics = std::move( presentation );
	}
	int resetColor( const Uint32& index, const char* ) override {
		mResetColorIndices.emplace_back( index );
		return 0;
	}
	bool getColor( const Uint32& index, unsigned char* r, unsigned char* g,
				   unsigned char* b ) override {
		if ( index == 259 ) {
			*r = static_cast<unsigned char>( mBackground >> 24 );
			*g = static_cast<unsigned char>( mBackground >> 16 );
			*b = static_cast<unsigned char>( mBackground >> 8 );
			return true;
		}
		if ( index > 1 )
			return false;
		*r = static_cast<unsigned char>( 1 + index * 3 );
		*g = static_cast<unsigned char>( 2 + index * 3 );
		*b = static_cast<unsigned char>( 3 + index * 3 );
		return true;
	}
};

UTEST( eterm, wheel_accumulates_fractions_reversals_and_both_axes ) {
	auto pty = std::make_unique<MockPty>();
	auto* source = pty.get();
	pty->mLoopWrites = false;
	pty->mBuffer = "\033[?1049h\033[?1000h\033[?1006h";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->update();
	term->mouseWheel( { .25f, .25f }, { 2, 3 }, { 20, 30 }, 0 );
	term->mouseWheel( { .25f, .25f }, { 2, 3 }, { 20, 30 }, 0 );
	EXPECT_TRUE( source->mWrites.empty() );
	term->mouseWheel( { .5f, .5f }, { 2, 3 }, { 20, 30 }, 0 );
	EXPECT_STDSTREQ( "\033[<64;3;4M\033[<67;3;4M", source->mWrites );
	source->mWrites.clear();
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	term->mouseWheel( { 0, -.5f }, {}, {}, 0 );
	term->mouseWheel( { 0, -.75f }, {}, {}, 0 );
	EXPECT_TRUE( source->mWrites.empty() );
	term->mouseWheel( { 0, -.5f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[<65;1;1M", source->mWrites );
	source->mWrites.clear();
	term->mouseWheel( { -2.5f, 3.25f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[<64;1;1M\033[<64;1;1M\033[<64;1;1M\033[<66;1;1M\033[<66;1;1M",
					 source->mWrites );
	source->mWrites.clear();
	term->mouseWheel( { -.5f, .75f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[<64;1;1M\033[<66;1;1M", source->mWrites );
	source->mWrites.clear();
	term->mouseWheel( { 0, 1 }, {}, {}, KEYMOD_LCTRL );
	EXPECT_STDSTREQ( "\033[<80;1;1M", source->mWrites );
}

UTEST( eterm, wheel_fraction_resets_on_focus_and_mode_changes_and_alternate_scroll_uses_arrows ) {
	auto pty = std::make_unique<MockPty>();
	auto* source = pty.get();
	pty->mLoopWrites = false;
	pty->mBuffer = "\033[?1049h";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->update();
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	term->reportFocus( false );
	term->mouseWheel( { 0, .25f }, {}, {}, 0 );
	EXPECT_TRUE( source->mWrites.empty() );
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[A", source->mWrites );
	source->mWrites.clear();
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	source->mBuffer += "\033[?1000h\033[?1006h";
	term->update();
	term->mouseWheel( { 0, .25f }, {}, {}, 0 );
	EXPECT_TRUE( source->mWrites.empty() );
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[<64;1;1M", source->mWrites );
	source->mWrites.clear();
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	source->mBuffer += "\033[?1049l\033[?1049h";
	term->update();
	term->mouseWheel( { 0, .25f }, {}, {}, 0 );
	EXPECT_TRUE( source->mWrites.empty() );
	term->mouseWheel( { 0, .75f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[<64;1;1M", source->mWrites );
}

UTEST( eterm, wheel_bounds_reports_and_keeps_only_fractional_remainder ) {
	auto pty = std::make_unique<MockPty>();
	auto* source = pty.get();
	pty->mLoopWrites = false;
	pty->mBuffer = "\033[?1000h\033[?1006h";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->update();
	term->mouseWheel( { 1000000.5f, -1000000.25f }, {}, {}, 0 );
	EXPECT_EQ(
		static_cast<size_t>( 256 ),
		static_cast<size_t>( std::count( source->mWrites.begin(), source->mWrites.end(), 'M' ) ) );
	source->mWrites.clear();
	term->mouseWheel( { .5f, -.75f }, {}, {}, 0 );
	EXPECT_STDSTREQ( "\033[<65;1;1M\033[<67;1;1M", source->mWrites );

	source->mWrites.clear();
	// Reasserting either the tracking mode or encoding must preserve the pending fraction.
	for ( const char* mode : { "\033[?9h", "\033[?1000h", "\033[?1002h", "\033[?1003h" } ) {
		source->mBuffer += mode;
		term->update();
		term->mouseWheel( { 0, .75f }, {}, {}, 0 );
		source->mBuffer += mode;
		source->mBuffer += "\033[?1006h";
		term->update();
		term->mouseWheel( { 0, .25f }, {}, {}, 0 );
		EXPECT_STDSTREQ( "\033[<64;1;1M", source->mWrites );
		source->mWrites.clear();
	}
}

UTEST( eterm, default_colors_are_distinct_from_ansi_black_and_white ) {
	auto pty = std::make_unique<MockPty>();
	pty->mLoopWrites = false;
	pty->mBuffer = "a\033[30;40mb\033[39;49mc\033[31;41md\033[0me";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	term->update();
	for ( size_t column : { 0u, 2u, 4u } ) {
		EXPECT_EQ( GLYPH_COLOR_DEFAULT_FG, display->mCells[column].fg );
		EXPECT_EQ( GLYPH_COLOR_DEFAULT_BG, display->mCells[column].bg );
	}
	EXPECT_EQ( 0u, display->mCells[1].fg );
	EXPECT_EQ( 0u, display->mCells[1].bg );
	EXPECT_EQ( 1u, display->mCells[3].fg );
	EXPECT_EQ( 1u, display->mCells[3].bg );
}

UTEST( eterm, kitty_graphics_parser_preserves_payload_and_types_action ) {
	auto result = KittyGraphicsProtocol::parse(
		"a=T,f=32,s=2,v=1,i=7,p=9,q=1,C=1,z=-3,future=value;AAAA;BBBB" );
	ASSERT_TRUE( result.command.has_value() );
	auto* transmit = std::get_if<KittyTransmitCommand>( &*result.command );
	ASSERT_TRUE( transmit != nullptr );
	EXPECT_TRUE( transmit->display );
	EXPECT_EQ( static_cast<Uint32>( 32 ), *transmit->data.format );
	EXPECT_EQ( static_cast<Uint32>( 2 ), *transmit->data.width );
	EXPECT_EQ( static_cast<Uint32>( 1 ), *transmit->data.height );
	EXPECT_EQ( static_cast<Int32>( -3 ), *transmit->data.zIndex );
	EXPECT_STDSTREQ( "AAAA;BBBB", std::string( transmit->data.payload ) );
}

UTEST( eterm, kitty_graphics_parser_rejects_invalid_control_data ) {
	EXPECT_EQ( KittyGraphicsError::InvalidArgument,
			   KittyGraphicsProtocol::parse( "a=T,m=2;AAAA" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidArgument,
			   KittyGraphicsProtocol::parse( "a=T,i=1,I=2;AAAA" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidArgument,
			   KittyGraphicsProtocol::parse( "a=T,s=4294967296;AAAA" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidArgument,
			   KittyGraphicsProtocol::parse( "a=unknown;AAAA" ).error );
}

UTEST( eterm, kitty_graphics_parser_fuzz_corpus_is_bounded_and_total ) {
	Uint32 state = 0xC0FFEEu;
	for ( size_t iteration = 0; iteration < 5000; ++iteration ) {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		const size_t length = state % 512;
		std::string input( length, '\0' );
		for ( char& character : input ) {
			state ^= state << 13;
			state ^= state >> 17;
			state ^= state << 5;
			character = static_cast<char>( state & 0x7F );
		}
		const auto result = KittyGraphicsProtocol::parse( input );
		EXPECT_TRUE( result.command.has_value() || result.error != KittyGraphicsError::None );
	}
}

UTEST( eterm, kitty_graphics_direct_rgba_chunks_create_worker_image ) {
	KittyGraphicsProtocol protocol;
	auto first = protocol.handle( "a=t,f=32,s=1,v=1,i=7,m=1;AQID" );
	EXPECT_EQ( KittyGraphicsError::None, first.error );
	EXPECT_FALSE( first.changed );
	auto final = protocol.handle( "m=0;BA==" );
	EXPECT_EQ( KittyGraphicsError::None, final.error );
	EXPECT_TRUE( final.changed );
	EXPECT_STDSTREQ( "\033_Gi=7;OK\033\\", final.response );

	auto pixels = protocol.imagePixels( 7 );
	ASSERT_TRUE( pixels != nullptr );
	ASSERT_EQ( static_cast<size_t>( 4 ), pixels->size() );
	EXPECT_EQ( static_cast<Uint8>( 1 ), ( *pixels )[0] );
	EXPECT_EQ( static_cast<Uint8>( 4 ), ( *pixels )[3] );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[0].type );
}

UTEST( eterm, kitty_graphics_chunk_continuations_reject_metadata_and_wrong_action ) {
	KittyGraphicsProtocol protocol;
	EXPECT_EQ( KittyGraphicsError::None, protocol.handle( "a=t,f=32,s=1,v=1,i=8,m=1;AQID" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidArgument, protocol.handle( "m=0,s=1;BA==" ).error );
	EXPECT_EQ( static_cast<size_t>( 0 ), protocol.imageCount() );
	EXPECT_EQ( KittyGraphicsError::None, protocol.handle( "a=t,f=32,s=1,v=1,i=8,m=1;AQID" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidArgument, protocol.handle( "a=p,i=8" ).error );
	EXPECT_EQ( static_cast<size_t>( 0 ), protocol.imageCount() );

	protocol.handle( "a=t,f=32,s=1,v=1,i=8;AQIDBA==" );
	EXPECT_EQ( KittyGraphicsError::None, protocol.handle( "a=f,i=8,f=32,s=1,v=1,m=1;AQID" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidArgument, protocol.handle( "m=0;BA==" ).error );
}

UTEST( eterm, kitty_graphics_frame_chunks_repeat_frame_action ) {
	KittyGraphicsProtocol protocol;
	ASSERT_EQ( KittyGraphicsError::None, protocol.handle( "a=t,f=32,s=1,v=1,i=8;AQIDBA==" ).error );
	protocol.takeUpdates();
	EXPECT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=f,i=8,r=1,f=32,s=1,v=1,X=1,m=1;BQYH" ).error );
	const auto final = protocol.handle( "a=f,m=0;CA==" );
	EXPECT_EQ( KittyGraphicsError::None, final.error );
	EXPECT_TRUE( final.changed );
	const std::vector<Uint8> expected{ 5, 6, 7, 8 };
	ASSERT_TRUE( protocol.imagePixels( 8 ) != nullptr );
	EXPECT_TRUE( expected == *protocol.imagePixels( 8 ) );
}

UTEST( eterm, kitty_graphics_image_number_allocates_id_and_echoes_number ) {
	KittyGraphicsProtocol protocol;
	auto created = protocol.handle( "a=t,f=32,s=1,v=1,I=77;AQIDBA==" );
	EXPECT_TRUE( created.changed );
	EXPECT_TRUE( created.response.find( ",I=77;OK" ) != std::string::npos );
	auto placed = protocol.handle( "a=p,I=77,p=3" );
	EXPECT_EQ( KittyGraphicsError::None, placed.error );
	ASSERT_EQ( static_cast<size_t>( 1 ), protocol.takePresentation()->placements.size() );
}

UTEST( eterm, kitty_graphics_rgb_and_zlib_preserve_rgb24 ) {
	const std::vector<Uint8> rgb{ 10, 20, 30, 40, 50, 60 };
	std::vector<Uint8> compressed( Compression::getMaxCompressedBufferSize( rgb.size() ) );
	IOStreamMemory source( reinterpret_cast<const char*>( rgb.data() ), rgb.size() );
	IOStreamMemory destination( reinterpret_cast<char*>( compressed.data() ), compressed.size() );
	ASSERT_EQ( Compression::OK, Compression::compress( destination, source ) );
	compressed.resize( destination.tell() );
	std::string encoded;
	ASSERT_TRUE( Base64::encode(
		std::string_view( reinterpret_cast<const char*>( compressed.data() ), compressed.size() ),
		encoded ) );

	KittyGraphicsProtocol protocol;
	auto result = protocol.handle( "a=t,f=24,s=2,v=1,i=9,o=z;" + encoded );
	EXPECT_TRUE( result.changed );
	auto pixels = protocol.imagePixels( 9 );
	ASSERT_TRUE( pixels != nullptr );
	const std::vector<Uint8> expected{ 10, 20, 30, 40, 50, 60 };
	EXPECT_TRUE( expected == *pixels );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( static_cast<Uint8>( 3 ), updates.front().channels );
	EXPECT_TRUE( updates.front().pixels && expected == *updates.front().pixels );
}

UTEST( eterm, memory_stream_supports_multichunk_compression_output ) {
	std::vector<Uint8> sourcePixels( 128 * 1024 );
	Uint32 state = 0x12345678;
	for ( Uint8& pixel : sourcePixels ) {
		state ^= state << 13;
		state ^= state >> 17;
		state ^= state << 5;
		pixel = static_cast<Uint8>( state );
	}
	std::vector<Uint8> compressed( Compression::getMaxCompressedBufferSize( sourcePixels.size() ) );
	IOStreamMemory source( reinterpret_cast<const char*>( sourcePixels.data() ),
						   sourcePixels.size() );
	IOStreamMemory destination( reinterpret_cast<char*>( compressed.data() ), compressed.size() );
	EXPECT_EQ( Compression::OK, Compression::compress( destination, source ) );
	EXPECT_TRUE( destination.tell() > 16 * 1024 );
}

UTEST( eterm, kitty_graphics_png_decodes_to_rgba ) {
	KittyGraphicsProtocol protocol;
	const auto result = protocol.handle( "a=t,f=100,i=10;"
										 "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42"
										 "mNk+A8AAQUBAScY42YAAAAASUVORK5CYII=" );
	EXPECT_EQ( KittyGraphicsError::None, result.error );
	EXPECT_TRUE( result.changed );
	const auto* pixels = protocol.imagePixels( 10 );
	ASSERT_TRUE( pixels != nullptr );
	EXPECT_EQ( static_cast<size_t>( 4 ), pixels->size() );
}

UTEST( eterm, kitty_graphics_placement_uses_final_cursor_and_geometry ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=T,f=32,s=1,v=1,i=21,p=4,c=2,r=3,C=1,x=0,y=0,w=1,h=1;AQIDBA==",
					 Vector2i( 5, 6 ) );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	const auto& placement = presentation->placements.front();
	EXPECT_EQ( static_cast<KittyImageId>( 21 ), placement.imageId );
	EXPECT_EQ( static_cast<KittyPlacementId>( 4 ), placement.placementId );
	EXPECT_EQ( 5, placement.visibleAnchorCell.x );
	EXPECT_EQ( 6, placement.visibleAnchorCell.y );
	EXPECT_EQ( static_cast<Uint32>( 2 ), placement.columns );
	EXPECT_EQ( static_cast<Uint32>( 3 ), placement.rows );

	auto put = protocol.handle( "a=p,i=21,p=5,c=4,r=2", Vector2i( 1, 2 ) );
	EXPECT_EQ( 4, put.cursorMovement.x );
	EXPECT_EQ( 2, put.cursorMovement.y );
	presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 2 ), presentation->placements.size() );
}

UTEST( eterm, kitty_graphics_placement_derives_missing_cell_geometry ) {
	KittyGraphicsProtocol protocol;
	protocol.setCellPixelSize( 10, 20 );
	protocol.handle( "a=t,f=32,s=2,v=2,i=22;AAAAAAAAAAAAAAAAAAAAAA==" );
	auto result = protocol.handle( "a=p,i=22,X=9,Y=19,C=1" );
	EXPECT_TRUE( result.changed );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	EXPECT_EQ( static_cast<Uint32>( 2 ), presentation->placements[0].columns );
	EXPECT_EQ( static_cast<Uint32>( 2 ), presentation->placements[0].rows );
}

UTEST( eterm, kitty_graphics_retransmit_removes_old_placements_and_crop_intersects ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=T,f=32,s=2,v=2,i=23,p=4;AAAAAAAAAAAAAAAAAAAAAA==" );
	ASSERT_EQ( static_cast<size_t>( 1 ), protocol.takePresentation()->placements.size() );
	protocol.handle( "a=t,f=32,s=1,v=1,i=23;AQIDBA==" );
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
	protocol.handle( "a=t,f=32,s=2,v=2,i=24;AAAAAAAAAAAAAAAAAAAAAA==" );
	auto placed = protocol.handle( "a=p,i=24,p=5,x=1,y=1,w=99,h=99" );
	EXPECT_STDSTREQ( "\033_Gi=24,p=5;OK\033\\", placed.response );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	EXPECT_EQ( 2, presentation->placements[0].sourcePixels.Right );
	EXPECT_EQ( 2, presentation->placements[0].sourcePixels.Bottom );
}

UTEST( eterm, kitty_graphics_resync_republishes_authoritative_images ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=t,f=32,s=1,v=1,i=27;AQIDBA==" );
	protocol.takeUpdates();
	protocol.resync();
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 2 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::ResetAll, updates[0].type );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[1].type );
	EXPECT_EQ( static_cast<KittyImageId>( 27 ), updates[1].imageId );
	ASSERT_TRUE( updates[1].pixels != nullptr );
	EXPECT_EQ( static_cast<size_t>( 4 ), updates[1].pixels->size() );
}

UTEST( eterm, kitty_graphics_resync_shares_animation_pixels_until_modified ) {
	KittyGraphicsProtocol protocol;
	ASSERT_TRUE( protocol.handle( "a=t,f=32,s=1,v=1,i=27;AQIDBA==" ).changed );
	ASSERT_TRUE( protocol.handle( "a=f,f=32,s=1,v=1,i=27,r=2,X=1;BQYHCA==" ).changed );
	auto initial = protocol.takeUpdates();
	ASSERT_EQ( size_t{ 2 }, initial.size() );
	protocol.resync();
	auto replay = protocol.takeUpdates();
	ASSERT_EQ( size_t{ 3 }, replay.size() );
	EXPECT_TRUE( initial.back().pixels == replay.back().pixels );

	ASSERT_TRUE( protocol.handle( "a=f,f=32,s=1,v=1,i=27,r=2,X=1;CQoLDA==" ).changed );
	EXPECT_EQ( Uint8{ 5 }, replay.back().pixels->front() );
	protocol.resync();
	auto refreshed = protocol.takeUpdates();
	ASSERT_EQ( size_t{ 3 }, refreshed.size() );
	EXPECT_EQ( Uint8{ 9 }, refreshed.back().pixels->front() );
}

UTEST( eterm, kitty_graphics_root_frame_patch_publishes_only_changed_rectangle ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=t,f=32,s=2,v=1,i=29;AQIDBAUGBwg=" );
	protocol.takeUpdates();
	auto result = protocol.handle( "a=f,i=29,r=1,f=32,s=1,v=1,x=1,y=0,X=1;CQoLDA==" );
	EXPECT_TRUE( result.changed );
	const auto* pixels = protocol.imagePixels( 29 );
	ASSERT_TRUE( pixels != nullptr );
	const std::vector<Uint8> expected{ 1, 2, 3, 4, 9, 10, 11, 12 };
	EXPECT_TRUE( expected == *pixels );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::UpdateRegion, updates[0].type );
	EXPECT_EQ( 1, updates[0].region.Left );
	EXPECT_EQ( 0, updates[0].region.Top );
	EXPECT_EQ( 2, updates[0].region.Right );
	EXPECT_EQ( 1, updates[0].region.Bottom );
	ASSERT_TRUE( updates[0].pixels != nullptr );
	EXPECT_EQ( static_cast<size_t>( 4 ), updates[0].pixels->size() );
}

UTEST( eterm, kitty_graphics_rgb24_root_converts_only_when_mutated ) {
	KittyGraphicsProtocol protocol;
	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=t,f=24,s=2,v=1,i=92;AQIDBAUG" ).error );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( static_cast<Uint8>( 3 ), updates[0].channels );

	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=f,i=92,r=1,f=32,s=1,v=1,x=1,y=0,X=1;BwgJCg==" ).error );
	const std::vector<Uint8> expected{ 1, 2, 3, 255, 7, 8, 9, 10 };
	ASSERT_TRUE( protocol.imagePixels( 92 ) != nullptr );
	EXPECT_TRUE( expected == *protocol.imagePixels( 92 ) );
	updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 2 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::ReplaceImage, updates[0].type );
	EXPECT_EQ( static_cast<Uint8>( 4 ), updates[0].channels );
	EXPECT_EQ( TerminalGraphicsUpdateType::UpdateRegion, updates[1].type );
}

UTEST( eterm, kitty_graphics_animation_delay_waits_for_frames_while_loading ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=T,f=32,s=2,v=1,i=40;AQIDBAUGBwg=" );
	protocol.handle( "a=f,i=40,c=1,f=32,s=1,v=1,x=1,y=0,X=1,z=1;CQoLDA==" );
	// Loading (s=2) on the last frame: nothing advances until another frame is uploaded, so the
	// worker gets no deadline even after the frame's 1 ms gap expires.
	EXPECT_TRUE( protocol.handle( "a=a,i=40,c=2,s=2" ).changed );
	Sys::sleep( Milliseconds( 5 ) );
	EXPECT_FALSE( protocol.updateAnimations() );
	EXPECT_GE( protocol.getNextAnimationDelay().asMilliseconds(), 1000.0 );
	// Looping (s=3) wraps to the first frame, so the frame's gap is a deadline again.
	EXPECT_TRUE( protocol.handle( "a=a,i=40,s=3" ).changed );
	EXPECT_LE( protocol.getNextAnimationDelay().asMilliseconds(), 1.0 );
	Sys::sleep( Milliseconds( 5 ) );
	EXPECT_TRUE( protocol.updateAnimations() );
}

UTEST( eterm, kitty_graphics_animation_frame_create_control_and_compose ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=T,f=32,s=2,v=1,i=30;AQIDBAUGBwg=" );
	protocol.takeUpdates();
	protocol.takePresentation();
	auto frame = protocol.handle( "a=f,i=30,c=1,f=32,s=1,v=1,x=1,y=0,X=1,z=25;CQoLDA==" );
	EXPECT_EQ( KittyGraphicsError::None, frame.error );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateFrame, updates[0].type );
	EXPECT_EQ( static_cast<Uint32>( 2 ), updates[0].frameNumber );
	ASSERT_TRUE( updates[0].pixels != nullptr );
	const std::vector<Uint8> expectedFrame{ 1, 2, 3, 4, 9, 10, 11, 12 };
	EXPECT_TRUE( expectedFrame == *updates[0].pixels );

	auto control = protocol.handle( "a=a,i=30,c=2" );
	EXPECT_TRUE( control.changed );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	EXPECT_EQ( static_cast<Uint32>( 2 ), presentation->placements[0].frameNumber );

	auto compose = protocol.handle( "a=c,i=30,r=1,c=2,X=1,Y=0,x=0,y=0,w=1,h=1,C=1" );
	EXPECT_EQ( KittyGraphicsError::None, compose.error );
	updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::UpdateFrameRegion, updates[0].type );
	ASSERT_TRUE( updates[0].pixels != nullptr );
	const std::vector<Uint8> expectedPatch{ 5, 6, 7, 8 };
	EXPECT_TRUE( expectedPatch == *updates[0].pixels );
	EXPECT_TRUE( protocol.handle( "a=a,i=30,c=1,r=1,z=-1,s=3" ).changed );
	EXPECT_TRUE( protocol.updateAnimations() );
	presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	EXPECT_EQ( static_cast<Uint32>( 2 ), presentation->placements[0].frameNumber );
	EXPECT_TRUE( protocol.handle( "a=d,d=f,i=30" ).changed );
	updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::DeleteFrame, updates[0].type );
}

UTEST( eterm, kitty_graphics_animation_fills_background_in_rgba_order ) {
	KittyGraphicsProtocol protocol;
	constexpr size_t width = 17;
	std::string encoded;
	ASSERT_TRUE( Base64::encode( std::string( width * 4, '\0' ), encoded ) );
	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=t,f=32,s=17,v=1,i=30;" + encoded ).error );
	protocol.takeUpdates();

	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=f,i=30,f=32,s=1,v=1,X=1,Y=305419896;AQIDBA==" ).error );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( size_t{ 1 }, updates.size() );
	ASSERT_EQ( TerminalGraphicsUpdateType::CreateFrame, updates[0].type );
	ASSERT_TRUE( updates[0].pixels != nullptr );
	std::vector<Uint8> expected{ 1, 2, 3, 4 };
	for ( size_t pixel = 1; pixel < width; ++pixel )
		expected.insert( expected.end(), { 0x12, 0x34, 0x56, 0x78 } );
	EXPECT_TRUE( expected == *updates[0].pixels );
}

UTEST( eterm, kitty_graphics_delete_placements_and_uppercase_frees_data ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=T,f=32,s=1,v=1,i=31,p=1,c=2,r=2;AQIDBA==", Vector2i( 3, 4 ) );
	protocol.handle( "a=p,i=31,p=2,c=1,r=1", Vector2i( 8, 9 ) );
	protocol.takeUpdates();

	auto result = protocol.handle( "a=d,d=c", Vector2i( 4, 5 ) );
	EXPECT_TRUE( result.changed );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	EXPECT_EQ( static_cast<KittyPlacementId>( 2 ), presentation->placements[0].placementId );
	EXPECT_TRUE( protocol.imagePixels( 31 ) != nullptr );

	result = protocol.handle( "a=d,d=I,i=31,p=2" );
	EXPECT_TRUE( result.changed );
	EXPECT_TRUE( protocol.imagePixels( 31 ) == nullptr );
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::DeleteImage, updates[0].type );
	EXPECT_EQ( static_cast<KittyImageId>( 31 ), updates[0].imageId );
}

UTEST( eterm, kitty_graphics_storage_quota_evicts_oldest_unplaced_image ) {
	KittyGraphicsProtocol protocol( 8, 2, 2 );
	EXPECT_TRUE( protocol.handle( "a=t,f=32,s=1,v=1,i=41;AQIDBA==" ).changed );
	EXPECT_TRUE( protocol.handle( "a=t,f=32,s=1,v=1,i=42,N=1;BQYHCA==" ).changed );
	protocol.takeUpdates();
	EXPECT_TRUE( protocol.handle( "a=t,f=32,s=1,v=1,i=43;CQoLDA==" ).changed );
	EXPECT_TRUE( protocol.imagePixels( 41 ) != nullptr );
	EXPECT_TRUE( protocol.imagePixels( 42 ) == nullptr );
	EXPECT_TRUE( protocol.imagePixels( 43 ) != nullptr );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 2 ), updates.size() );
	EXPECT_EQ( TerminalGraphicsUpdateType::DeleteImage, updates[0].type );
	EXPECT_EQ( static_cast<KittyImageId>( 42 ), updates[0].imageId );
	EXPECT_EQ( TerminalGraphicsUpdateType::CreateImage, updates[1].type );
}

UTEST( eterm, kitty_graphics_screen_lifecycle_restores_primary_and_resets_gpu ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=T,f=32,s=1,v=1,i=51;AQIDBA==" );
	protocol.takeUpdates();
	protocol.takePresentation();
	protocol.setAlternateScreen( true );
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
	protocol.handle( "a=p,i=51,p=2" );
	ASSERT_EQ( static_cast<size_t>( 1 ), protocol.takePresentation()->placements.size() );
	protocol.setAlternateScreen( false );
	auto primary = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), primary->placements.size() );
	EXPECT_EQ( static_cast<KittyPlacementId>( 0 ), primary->placements[0].placementId );
	protocol.clearScreen();
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
	EXPECT_TRUE( protocol.imagePixels( 51 ) != nullptr );
	protocol.reset();
	EXPECT_TRUE( protocol.imagePixels( 51 ) == nullptr );
	auto updates = protocol.takeUpdates();
	ASSERT_TRUE( !updates.empty() );
	EXPECT_EQ( TerminalGraphicsUpdateType::ResetAll, updates.back().type );
}

UTEST( eterm, kitty_graphics_scrolling_tracks_history_and_scrollback ) {
	KittyGraphicsProtocol protocol;
	protocol.setViewport( 0, 0, 4 );
	protocol.handle( "a=T,f=32,s=1,v=1,i=61,r=1;AQIDBA==", Vector2i( 0, 0 ) );
	protocol.takePresentation();
	protocol.scrollScreen( 0, 3, -1, true );
	protocol.setViewport( 0, 1, 4 );
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
	protocol.setViewport( 1, 1, 4 );
	auto history = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), history->placements.size() );
	EXPECT_EQ( 0, history->placements[0].visibleAnchorCell.y );
	protocol.setViewport( 0, 0, 4 );
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
}

UTEST( eterm, kitty_graphics_margin_scroll_discards_only_scrolled_out_placements ) {
	KittyGraphicsProtocol protocol;
	protocol.setViewport( 0, 0, 6 );
	protocol.handle( "a=T,f=32,s=1,v=1,i=62,p=1;AQIDBA==", Vector2i( 0, 0 ) );
	protocol.handle( "a=p,i=62,p=2", Vector2i( 0, 2 ) );
	protocol.handle( "a=p,i=62,p=3", Vector2i( 0, 5 ) );
	protocol.scrollScreen( 1, 4, -2, false );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 2 ), presentation->placements.size() );
	EXPECT_EQ( static_cast<KittyPlacementId>( 1 ), presentation->placements[0].placementId );
	EXPECT_EQ( static_cast<KittyPlacementId>( 3 ), presentation->placements[1].placementId );
}

UTEST( eterm, kitty_graphics_margin_scroll_clips_partially_visible_placements ) {
	KittyGraphicsProtocol protocol;
	protocol.setViewport( 0, 0, 6 );
	protocol.handle( "a=T,f=32,s=1,v=4,i=63,p=1,c=1,r=4;AAAAAAAAAAAAAAAAAAAAAA==",
					 Vector2i( 0, 1 ) );
	protocol.scrollScreen( 1, 4, -2, false );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 1 ), presentation->placements.size() );
	EXPECT_EQ( 1, presentation->placements[0].visibleAnchorCell.y );
	EXPECT_EQ( static_cast<Uint32>( 2 ), presentation->placements[0].rows );
	EXPECT_EQ( 2, presentation->placements[0].sourcePixels.Top );
	EXPECT_EQ( 4, presentation->placements[0].sourcePixels.Bottom );
}

UTEST( eterm, kitty_graphics_virtual_and_relative_placements_follow_protocol_rules ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=t,f=32,s=1,v=1,i=71;AQIDBA==" );
	auto virtualPlacement = protocol.handle( "a=p,i=71,p=10,U=1,c=2,r=2", Vector2i( 2, 3 ) );
	EXPECT_TRUE( virtualPlacement.changed );
	EXPECT_EQ( 0, virtualPlacement.cursorMovement.x );
	EXPECT_TRUE( protocol.takePresentation()->placements.empty() );
	auto relative = protocol.handle( "a=p,i=71,p=11,P=71,Q=10,H=4,V=-1,c=1,r=1" );
	EXPECT_TRUE( relative.changed );
	EXPECT_EQ( 0, relative.cursorMovement.x );
	protocol.setPlaceholderCells( { { 71, 10, Vector2i( 2, 3 ), 0, 0 } } );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 2 ), presentation->placements.size() );
	auto child = std::find_if(
		presentation->placements.begin(), presentation->placements.end(),
		[]( const TerminalVisiblePlacement& placement ) { return placement.placementId == 11; } );
	ASSERT_TRUE( child != presentation->placements.end() );
	EXPECT_EQ( 6, child->visibleAnchorCell.x );
	EXPECT_EQ( 2, child->visibleAnchorCell.y );
	protocol.handle( "a=d,d=a" );
	ASSERT_EQ( static_cast<size_t>( 1 ), protocol.takePresentation()->placements.size() );
	auto replacement = protocol.handle( "a=p,i=71,p=11,P=71,Q=10,H=1,V=1" );
	EXPECT_TRUE( replacement.changed );
}

UTEST( eterm, kitty_graphics_relative_placements_report_missing_parents_and_cycles ) {
	KittyGraphicsProtocol protocol;
	protocol.handle( "a=t,f=32,s=1,v=1,i=72;AQIDBA==" );
	EXPECT_EQ( KittyGraphicsError::NoParent, protocol.handle( "a=p,i=72,p=2,P=72,Q=99" ).error );
	EXPECT_TRUE( protocol.handle( "a=p,i=72,p=1", Vector2i( 1, 1 ) ).changed );
	EXPECT_TRUE( protocol.handle( "a=p,i=72,p=2,P=72,Q=1,H=1,V=0" ).changed );
	EXPECT_EQ( KittyGraphicsError::Cycle,
			   protocol.handle( "a=p,i=72,p=1,P=72,Q=2,H=1,V=0" ).error );
}

UTEST( eterm, kitty_graphics_independent_client_namespaces_coexist ) {
	KittyGraphicsProtocol protocol;
	auto first = protocol.handle( "a=T,f=32,s=1,v=1,I=101,p=1;AQIDBA==" );
	auto second = protocol.handle( "a=T,f=32,s=1,v=1,I=202,p=1;BQYHCA==", Vector2i( 2, 0 ) );
	EXPECT_EQ( KittyGraphicsError::None, first.error );
	EXPECT_EQ( KittyGraphicsError::None, second.error );
	ASSERT_EQ( static_cast<size_t>( 2 ), protocol.imageCount() );
	auto presentation = protocol.takePresentation();
	ASSERT_EQ( static_cast<size_t>( 2 ), presentation->placements.size() );
	EXPECT_NE( presentation->placements[0].imageId, presentation->placements[1].imageId );
	EXPECT_TRUE( protocol.handle( "a=d,d=n,I=101" ).changed );
	ASSERT_EQ( static_cast<size_t>( 1 ), protocol.takePresentation()->placements.size() );
	EXPECT_EQ( static_cast<size_t>( 2 ), protocol.imageCount() );
}

UTEST( eterm_session, kitty_graphics_update_and_metadata_cross_worker_boundary ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_Ga=t,f=32,s=1,v=1,i=13;AQIDBA==\033\\";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	auto snapshot = waitForSnapshot( session, []( const TerminalSnapshot& value ) {
		return value.graphics && value.graphics->requiredUpdateSequence > 0;
	} );
	ASSERT_TRUE( snapshot != nullptr );
	EXPECT_EQ( static_cast<Uint64>( 1 ), snapshot->graphics->requiredUpdateSequence );
	auto updates = session->drainGraphicsUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	EXPECT_EQ( static_cast<Uint64>( 1 ), updates[0].sequence );
	EXPECT_EQ( static_cast<KittyImageId>( 13 ), updates[0].imageId );
	EXPECT_STDSTREQ( "\033_Gi=13;OK\033\\", ptyPtr->mWrites );
}

UTEST( eterm_session, graphics_drain_asks_for_another_until_empty ) {
	// The drain is bounded and queued uploads announce nothing: a drain that took some asks the
	// host for another, which finds the rest or none.
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_Ga=t,f=32,s=1,v=1,i=13;AQIDBA==\033\\";
	pty->mLoopWrites = false;
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& value ) {
					 return value.graphics && value.graphics->requiredUpdateSequence > 0;
				 } ) != nullptr );
	// The worker may still announce that snapshot: stopped first, only the drain notifies.
	session->shutdown();
	session->drainEvents();
	std::atomic<int> notified{ 0 };
	session->setEventNotifier( [&] { ++notified; } );
	EXPECT_EQ( static_cast<size_t>( 1 ), session->drainGraphicsUpdates().size() );
	EXPECT_EQ( 1, notified.load() );
	EXPECT_TRUE( session->drainGraphicsUpdates().empty() );
	EXPECT_EQ( 1, notified.load() );
	session->setEventNotifier( {} );
}

UTEST( eterm, kitty_keyboard_state_stack_and_modes ) {
	KittyKeyboardState state;
	state.push( 1 );
	EXPECT_EQ( static_cast<Uint32>( 1 ), state.flags );
	state.push( 7 );
	EXPECT_EQ( static_cast<Uint32>( 7 ), state.flags );
	state.pop();
	EXPECT_EQ( static_cast<Uint32>( 1 ), state.flags );
	state.set( 8, 2 );
	EXPECT_EQ( static_cast<Uint32>( 9 ), state.flags );
	state.set( 1, 3 );
	EXPECT_EQ( static_cast<Uint32>( 8 ), state.flags );
	state.set( 8, 1 );
	EXPECT_EQ( static_cast<Uint32>( 8 ), state.flags );
	state.set( 1, 99 );
	EXPECT_EQ( static_cast<Uint32>( 8 ), state.flags );
	state.pop( 1000000 );
	EXPECT_EQ( static_cast<Uint32>( 0 ), state.flags );
	EXPECT_TRUE( state.stack.empty() );
}

UTEST( eterm, kitty_keyboard_encoder_modifiers_and_enter ) {
	EXPECT_EQ( static_cast<Uint32>( 1 ), KittyKeyboardEncoder::encodeModifiers( KEYMOD_NONE ) );
	EXPECT_EQ( static_cast<Uint32>( 2 ), KittyKeyboardEncoder::encodeModifiers( KEYMOD_SHIFT ) );
	EXPECT_EQ( static_cast<Uint32>( 3 ), KittyKeyboardEncoder::encodeModifiers( KEYMOD_ALT ) );
	EXPECT_EQ( static_cast<Uint32>( 5 ), KittyKeyboardEncoder::encodeModifiers( KEYMOD_CTRL ) );
	EXPECT_EQ( static_cast<Uint32>( 6 ),
			   KittyKeyboardEncoder::encodeModifiers( KEYMOD_CTRL | KEYMOD_SHIFT ) );

	KittyKeyEvent enter{ KEY_RETURN, SCANCODE_RETURN, '\r', KEYMOD_CTRL, KittyKeyEventType::Press };
	EXPECT_STDSTREQ( "\033[13;5u", KittyKeyboardEncoder::encode( enter, 1 ).bytes );
	EXPECT_STDSTREQ( "\033[13;5u", KittyKeyboardEncoder::encode( enter, 8 ).bytes );
	EXPECT_STDSTREQ( "\033[13;5:1u", KittyKeyboardEncoder::encode( enter, 10 ).bytes );
	enter.type = KittyKeyEventType::Repeat;
	EXPECT_STDSTREQ( "\033[13;5:2u", KittyKeyboardEncoder::encode( enter, 10 ).bytes );
	enter.type = KittyKeyEventType::Release;
	EXPECT_STDSTREQ( "\033[13;5:3u", KittyKeyboardEncoder::encode( enter, 10 ).bytes );
	EXPECT_STDSTREQ( "\033[97;5u",
					 KittyKeyboardEncoder::encode(
						 { KEY_A, SCANCODE_A, 0, KEYMOD_CTRL, KittyKeyEventType::Press }, 1 )
						 .bytes );
	EXPECT_FALSE( KittyKeyboardEncoder::encode(
					  { KEY_A, SCANCODE_A, 0, KEYMOD_SHIFT, KittyKeyEventType::Press }, 1 )
					  .handled );
	EXPECT_FALSE( KittyKeyboardEncoder::encode(
					  { KEY_1, SCANCODE_1, 0, KEYMOD_SHIFT, KittyKeyEventType::Press }, 7 )
					  .handled );
	EXPECT_STDSTREQ( "\033[97:65;2u",
					 KittyKeyboardEncoder::encode(
						 { KEY_A, SCANCODE_A, 'A', KEYMOD_SHIFT, KittyKeyEventType::Press }, 12 )
						 .bytes );
	EXPECT_STDSTREQ( "\033[13;1:1~",
					 KittyKeyboardEncoder::encode(
						 { KEY_F3, SCANCODE_F3, 0, KEYMOD_NONE, KittyKeyEventType::Press }, 31 )
						 .bytes );
	EXPECT_STDSTREQ(
		"\033[57414;1:1u",
		KittyKeyboardEncoder::encode(
			{ KEY_KP_ENTER, SCANCODE_KP_ENTER, 0, KEYMOD_NONE, KittyKeyEventType::Press }, 31 )
			.bytes );
	EXPECT_STDSTREQ(
		"\033[57442;5:1u",
		KittyKeyboardEncoder::encode(
			{ KEY_LCTRL, SCANCODE_LCTRL, 0, KEYMOD_CTRL, KittyKeyEventType::Press }, 31 )
			.bytes );
}

UTEST( eterm, kitty_keyboard_protocol_keeps_screen_state_independent ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[=1u\033[?1049h\033[?u\033[=3u\033[?1049l\033[?u";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();
	EXPECT_STDSTREQ( "\033[?0u\033[?1u", ptyPtr->mWrites );
}

UTEST( eterm, kitty_keyboard_protocol_negotiates_and_reports_active_state ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[?u\033[>7u\033[?u\033[<u\033[?u";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();

	EXPECT_STDSTREQ( "\033[?0u\033[?7u\033[?0u", ptyPtr->mWrites );
}

UTEST( eterm, kitty_keyboard_protocol_encodes_worker_key_without_duplicate_text ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[>8u";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();
	term->keyEvent( { KEY_A, SCANCODE_A, 0, KEYMOD_NONE, KittyKeyEventType::Press } );
	term->textInput( 'a' );
	term->keyEvent( { KEY_RETURN, SCANCODE_RETURN, '\r', KEYMOD_CTRL, KittyKeyEventType::Press } );
	EXPECT_STDSTREQ( "\033[97;1u\033[13;5u", ptyPtr->mWrites );
}

UTEST( eterm, kitty_modifier_key_does_not_scroll_to_bottom ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[>8u";
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();

	for ( int i = 0; i < 40; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}
	ptyPtr->mLoopWrites = false;

	TerminalArg scroll( 5 );
	term->kscrollup( &scroll );
	ptyPtr->mWrites.clear();

	term->keyEvent( { KEY_LCTRL, SCANCODE_LCTRL, 0, KEYMOD_LCTRL, KittyKeyEventType::Press } );
	EXPECT_FALSE( ptyPtr->mWrites.empty() );
	EXPECT_EQ( 5, term->scrollPos() );

	term->keyEvent( { KEY_A, SCANCODE_A, 0, KEYMOD_LCTRL, KittyKeyEventType::Press } );
	EXPECT_EQ( 0, term->scrollPos() );
}

UTEST( eterm, tab_and_backtab_preserve_physical_modifiers ) {
	const Uint32 modifierCases[] = { KEYMOD_NONE, KEYMOD_LSHIFT, KEYMOD_RSHIFT, KEYMOD_SHIFT };
	for ( Uint32 flags : { 0u, 1u, 3u, 7u, 8u, 11u } ) {
		for ( Uint32 modifiers : modifierCases ) {
			auto pty = std::make_unique<MockPty>();
			pty->mBuffer = "\033[>" + std::to_string( flags ) + "u";
			pty->mLoopWrites = false;
			MockPty* ptyPtr = pty.get();
			auto term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(),
												  std::make_shared<MockDisplay>(), 100 );
			term->update();

			const bool shifted = modifiers & KEYMOD_SHIFT;
			const bool reportAll = flags & 8;
			// Disambiguation encodes a modified Tab (Shift+Tab is ESC [9;2u, as in Ghostty); an
			// unmodified Tab and its release stay legacy unless every key is reported.
			const bool encoded = reportAll || ( ( flags & 1 ) && shifted );
			const bool events = flags & 2;
			const std::string prefix = shifted ? "\033[9;2" : "\033[9;1";
			const std::string press = encoded	? prefix + ( events ? ":1u" : "u" )
									  : shifted ? "\033[Z"
												: "\t";
			const std::string release = reportAll && events ? prefix + ":3u" : "";
			KittyKeyEvent event{ KEY_TAB, SCANCODE_TAB, 0, modifiers, KittyKeyEventType::Press };
			term->keyEvent( event );
			EXPECT_STDSTREQ( press, ptyPtr->mWrites );
			event.type = KittyKeyEventType::Release;
			term->keyEvent( event );
			EXPECT_STDSTREQ( press + release, ptyPtr->mWrites );
			if ( encoded && !reportAll ) {
				// A repeat is encoded like the press.
				ptyPtr->mWrites.clear();
				event.type = KittyKeyEventType::Repeat;
				term->keyEvent( event );
				EXPECT_STDSTREQ( prefix + ( events ? ":2u" : "u" ), ptyPtr->mWrites );
			}
			// Lock bits must not prevent a legacy keymap match.
			if ( !encoded ) {
				ptyPtr->mWrites.clear();
				event.type = KittyKeyEventType::Repeat;
				term->keyEvent( event );
				EXPECT_STDSTREQ( press, ptyPtr->mWrites );
				ptyPtr->mWrites.clear();
				event.type = KittyKeyEventType::Press;
				event.modifiers |= KEYMOD_CAPS | KEYMOD_NUM;
				term->keyEvent( event );
				EXPECT_STDSTREQ( press, ptyPtr->mWrites );
			}
		}
	}
}

UTEST( eterm, legacy_keymap_normalizes_sides_and_preserves_altgr ) {
	auto pty = std::make_unique<MockPty>();
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(),
										  std::make_shared<MockDisplay>(), 100 );
	const struct {
		Keycode key;
		Scancode scancode;
		Uint32 modifiers;
		const char* bytes;
	} cases[] = {
		{ KEY_UP, SCANCODE_UP, KEYMOD_LSHIFT, "\033[1;2A" },
		{ KEY_UP, SCANCODE_UP, KEYMOD_RSHIFT, "\033[1;2A" },
		{ KEY_UP, SCANCODE_UP, KEYMOD_LCTRL, "\033[1;5A" },
		{ KEY_UP, SCANCODE_UP, KEYMOD_RCTRL, "\033[1;5A" },
		{ KEY_UP, SCANCODE_UP, KEYMOD_RCTRL | KEYMOD_RSHIFT | KEYMOD_LALT, "\033[1;8A" },
		{ KEY_F1, SCANCODE_F1, KEYMOD_LMETA, "\033[1;6P" },
		{ KEY_F1, SCANCODE_F1, KEYMOD_RMETA, "\033[1;6P" },
		{ KEY_F1, SCANCODE_F1, KEYMOD_LALT, "\033[1;3P" },
		{ KEY_F1, SCANCODE_F1, KEYMOD_RALT, "\033[1;4P" },
	};
	for ( const auto& entry : cases ) {
		ptyPtr->mWrites.clear();
		term->keyEvent(
			{ entry.key, entry.scancode, 0, entry.modifiers, KittyKeyEventType::Press } );
		EXPECT_STDSTREQ( entry.bytes, ptyPtr->mWrites );
	}
}

UTEST( eterm, application_cursor_keys_are_written_to_pty ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[?1h";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();

	term->keyEvent( { KEY_UP, SCANCODE_UP, 0, KEYMOD_NONE, KittyKeyEventType::Press } );
	term->keyEvent( { KEY_DOWN, SCANCODE_DOWN, 0, KEYMOD_NONE, KittyKeyEventType::Press } );

	EXPECT_STDSTREQ( "\033OA\033OB", ptyPtr->mWrites );
}

UTEST( eterm, kitty_keyboard_protocol_preserves_altgr_text ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[>15u";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();

	// Spanish AltGr+2 produces '@'. Windows may include a synthetic Ctrl modifier for AltGr.
	term->keyEvent(
		{ KEY_2, SCANCODE_2, '@', KEYMOD_RALT | KEYMOD_LCTRL, KittyKeyEventType::Press } );
	term->textInput( '@' );

	EXPECT_STDSTREQ( "\033[64::50;1:1u", ptyPtr->mWrites );
	EXPECT_FALSE( KittyKeyboardEncoder::encode(
					  { KEY_2, SCANCODE_2, 0, KEYMOD_RALT, KittyKeyEventType::Press }, 7 )
					  .handled );
}

UTEST( eterm, kitty_graphics_unicode_placeholder_uses_color_and_diacritics ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_Ga=t,f=32,s=2,v=2,i=72,q=2;AAAAAAAAAAAAAAAAAAAAAA==\033\\"
				   "\033_Ga=p,i=72,p=3,U=1,c=2,r=2,q=2\033\\"
				   "\033[38;5;72m\033[58;5;3m\xF4\x8E\xBB\xAE\xCC\x85\xCC\x85";
	pty->mLoopWrites = false;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();
	ASSERT_TRUE( display->mGraphics != nullptr );
	ASSERT_EQ( static_cast<size_t>( 1 ), display->mGraphics->placements.size() );
	const auto& placement = display->mGraphics->placements[0];
	EXPECT_EQ( static_cast<KittyImageId>( 72 ), placement.imageId );
	EXPECT_EQ( static_cast<KittyPlacementId>( 3 ), placement.placementId );
	EXPECT_EQ( 0, placement.visibleAnchorCell.x );
	EXPECT_EQ( 0, placement.visibleAnchorCell.y );
	EXPECT_EQ( 0, placement.sourcePixels.Left );
	EXPECT_EQ( 0, placement.sourcePixels.Top );
	EXPECT_EQ( 1, placement.sourcePixels.Right );
	EXPECT_EQ( 1, placement.sourcePixels.Bottom );
	term->resize( 100, 30, 1000, 600 );
	ASSERT_TRUE( display->mGraphics != nullptr );
	ASSERT_EQ( static_cast<size_t>( 1 ), display->mGraphics->placements.size() );
	EXPECT_EQ( static_cast<KittyImageId>( 72 ), display->mGraphics->placements[0].imageId );
}

UTEST( eterm, printable_runs_replace_kitty_placeholders ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_Ga=t,f=32,s=2,v=2,i=72,q=2;AAAAAAAAAAAAAAAAAAAAAA==\033\\"
				   "\033_Ga=p,i=72,p=3,U=1,c=2,r=2,q=2\033\\"
				   "\033[38;5;72m\033[58;5;3m\xF4\x8E\xBB\xAE\xCC\x85\xCC\x85";
	pty->mLoopWrites = false;
	MockPty* input = pty.get();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->update();
	ASSERT_TRUE( display->mGraphics != nullptr );
	ASSERT_EQ( static_cast<size_t>( 1 ), display->mGraphics->placements.size() );

	input->mBuffer += "\033[m\rXYab";
	term->update();
	ASSERT_TRUE( display->mGraphics != nullptr );
	EXPECT_EQ( static_cast<size_t>( 0 ), display->mGraphics->placements.size() );
	EXPECT_EQ( static_cast<Rune>( 'X' ), display->mFirstGlyph.u );
	EXPECT_EQ( static_cast<Rune>( 'Y' ), display->mSecondGlyph.u );
}

UTEST( eterm, kitty_graphics_scale_probe_is_read_only_and_reports_host_scale ) {
	auto pty = std::make_unique<MockPty>();
	auto* input = pty.get();
	input->mLoopWrites = false;
	input->mMaxRead = 1;
	input->mBuffer = KittyUIScale::Query;
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	term->setHostUIScale( 1.375f );
	term->update();
	EXPECT_STDSTREQ( input->mWrites, "\033_Gi=1162170449,eepp-scale=1375000;OK\033\\" );

	input->mWrites.clear();
	input->mBuffer += "\033_Ga=p,i=1162170449;\033\\";
	term->update();
	EXPECT_STDSTREQ( input->mWrites, "\033_Gi=1162170449;ENOENT\033\\" );

	input->mWrites.clear();
	input->mBuffer += "\033_Ga=q,i=1162170449,t=d,f=24,s=2,v=1;AAAAAAAA\033\\";
	term->update();
	EXPECT_STDSTREQ( input->mWrites, "\033_Gi=1162170449;OK\033\\" );

	input->mWrites.clear();
	input->mBuffer += KittyUIScale::Query;
	term->setHostUIScale( 2.25f );
	term->update();
	EXPECT_STDSTREQ( input->mWrites, "\033_Gi=1162170449,eepp-scale=2250000;OK\033\\" );

	input->mWrites.clear();
	input->mBuffer += KittyUIScale::Query;
	term->setHostUIScale( 0.f );
	term->update();
	EXPECT_STDSTREQ( input->mWrites, "\033_Gi=1162170449;OK\033\\" );
}

UTEST( eterm, kitty_graphics_scale_reply_validates_id_status_and_range ) {
	const auto expected = KittyUIScale::parseReply( "Gi=1162170449,eepp-scale=1333333;OK" );
	ASSERT_TRUE( expected.has_value() );
	EXPECT_EQ( *expected, 1.333333f );
	for ( const char* reply :
		  { "Gi=1162170449;OK", "Gi=1162170449,eepp-scale=1375000;EINVAL",
			"Gi=1162170449,eepp-scale=16000001;OK", "Gi=1162170449,eepp-scale=249999;OK",
			"Gi=1162170449,eepp-scale=1375000extra;OK", "Gi=1162170449,eepp-scale=1375000,;OK",
			"Gi=1162170449,eepp-scale=1375000,eepp-scale=1500000;OK" } ) {
		const auto fallback = KittyUIScale::parseReply( reply );
		ASSERT_TRUE( fallback.has_value() );
		EXPECT_EQ( *fallback, 0.f );
	}
	EXPECT_FALSE( KittyUIScale::parseReply( "Gi=31,eepp-scale=1375000;OK" ).has_value() );
	EXPECT_FALSE(
		KittyUIScale::parseReply( "Geepp-scale=1375000,eepp-scale=1500000;OK" ).has_value() );
}

UTEST( eterm, kitty_graphics_apc_is_fragmentation_safe_and_not_terminal_text ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_Ga=q,i=31,f=32,s=1,v=1;AAAAAA==\033\\OK";
	pty->mLoopWrites = false;
	pty->mMaxRead = 1;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	while ( !term->update() ) {
	}

	EXPECT_EQ( static_cast<Rune>( 'O' ), display->mFirstGlyph.u );
	EXPECT_EQ( static_cast<Rune>( 'K' ), display->mSecondGlyph.u );
}

UTEST( eterm, kitty_graphics_bulk_apc_accepts_every_input_split_boundary ) {
	const std::string stream = "\033_Ga=T,f=32,s=1,v=1,q=2;AQIDBA==\033\\";
	for ( size_t split = 1; split < stream.size(); ++split ) {
		auto pty = std::make_unique<MockPty>();
		pty->mBuffer = stream;
		pty->mLoopWrites = false;
		pty->mReadSizes = { split, stream.size() - split };
		auto process = std::make_unique<MockProcess>();
		auto display = std::make_shared<MockDisplay>();
		auto term =
			TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
		term->update();
		while ( !term->update() ) {
		}
		ASSERT_TRUE( display->mGraphics != nullptr );
		ASSERT_EQ( static_cast<size_t>( 1 ), display->mGraphics->placements.size() );
	}
}

UTEST( eterm, kitty_graphics_strict_base64_rejects_invalid_payload_bytes ) {
	KittyGraphicsProtocol protocol;
	EXPECT_EQ( KittyGraphicsError::InvalidData,
			   protocol.handle( "a=t,f=32,s=1,v=1;AQI BA==" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidData,
			   protocol.handle( "a=t,f=32,s=1,v=1;AQIDBA=$" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidData,
			   protocol.handle( "a=t,f=32,s=1,v=1;AQ=DBA==" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidData, protocol.handle( "a=t,f=32,s=1,v=1;AB==" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidData,
			   protocol.handle( "a=t,f=32,s=1,v=1,m=1;AQ==" ).error );
	EXPECT_EQ( KittyGraphicsError::InvalidData,
			   protocol.handle( "a=t,f=32,s=1,v=1,m=1;AQI!" ).error );
}

UTEST( eterm, kitty_graphics_strict_base64_validates_final_quantum ) {
	auto decode = []( std::string_view encoded ) {
		std::vector<Uint8> output( Base64::decodeSafeOutLen( encoded.size() ) );
		return Base64::decode( encoded.size(), encoded.data(), output.size(), output.data(),
							   Base64::DecodeMode::NoWhitespaceStrict );
	};
	EXPECT_EQ( static_cast<size_t>( 1 ), decode( "AA" ) );
	EXPECT_EQ( static_cast<size_t>( 2 ), decode( "AAA" ) );
	EXPECT_EQ( static_cast<size_t>( 1 ), decode( "AA==" ) );
	EXPECT_EQ( static_cast<size_t>( 2 ), decode( "AAA=" ) );
	for ( std::string_view invalid :
		  { "A", "AB", "AAB", "AB==", "AAB=", "====", "A===", "AA=A", "AAAA=", "AAAA====" } )
		EXPECT_EQ( static_cast<size_t>( -1 ), decode( invalid ) );
}

UTEST( eterm, kitty_graphics_strict_base64_decodes_boundaries_and_large_payloads ) {
	for ( size_t length = 1; length <= 257; ++length ) {
		std::vector<Uint8> boundarySource( length );
		for ( size_t i = 0; i < boundarySource.size(); ++i )
			boundarySource[i] = static_cast<Uint8>( ( i * 197 + length ) & 0xFF );
		std::string boundaryEncoded;
		ASSERT_TRUE( Base64::encode(
			std::string_view( reinterpret_cast<const char*>( boundarySource.data() ),
							  boundarySource.size() ),
			boundaryEncoded ) );
		std::vector<Uint8> boundaryDecoded( Base64::decodeSafeOutLen( boundaryEncoded.size() ) );
		const size_t boundaryDecodedSize =
			Base64::decode( boundaryEncoded.size(), boundaryEncoded.data(), boundaryDecoded.size(),
							boundaryDecoded.data(), Base64::DecodeMode::NoWhitespaceStrict );
		ASSERT_EQ( boundarySource.size(), boundaryDecodedSize );
		boundaryDecoded.resize( boundaryDecodedSize );
		EXPECT_TRUE( boundarySource == boundaryDecoded );
	}

	std::vector<Uint8> source( 65537 );
	for ( size_t i = 0; i < source.size(); ++i )
		source[i] = static_cast<Uint8>( ( i * 131 + i / 7 ) & 0xFF );
	std::string encoded;
	ASSERT_TRUE( Base64::encode(
		std::string_view( reinterpret_cast<const char*>( source.data() ), source.size() ),
		encoded ) );
	std::vector<Uint8> decoded( Base64::decodeSafeOutLen( encoded.size() ) );
	const size_t decodedSize =
		Base64::decode( encoded.size(), encoded.data(), decoded.size(), decoded.data(),
						Base64::DecodeMode::NoWhitespaceStrict );
	ASSERT_EQ( source.size(), decodedSize );
	decoded.resize( decodedSize );
	EXPECT_TRUE( source == decoded );

	encoded[encoded.size() / 2] = '!';
	EXPECT_EQ( static_cast<size_t>( -1 ),
			   Base64::decode( encoded.size(), encoded.data(), decoded.size(), decoded.data(),
							   Base64::DecodeMode::NoWhitespaceStrict ) );
}

UTEST( eterm, kitty_graphics_reuses_unreferenced_replacement_pixel_storage ) {
	KittyGraphicsProtocol protocol;
	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=t,f=24,s=2,v=1,i=91,q=2;AQIDBAUG" ).error );
	auto updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	updates.clear();
	const auto* storage = protocol.imagePixels( 91 );
	ASSERT_TRUE( storage != nullptr );
	const auto* firstAllocation = storage->data();

	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=t,f=24,s=2,v=1,i=91,q=2;BwgJCgsM" ).error );
	EXPECT_TRUE( storage == protocol.imagePixels( 91 ) );
	const std::vector<Uint8> expected{ 7, 8, 9, 10, 11, 12 };
	EXPECT_TRUE( expected == *protocol.imagePixels( 91 ) );
	ASSERT_TRUE( firstAllocation != protocol.imagePixels( 91 )->data() );
	updates = protocol.takeUpdates();
	ASSERT_EQ( static_cast<size_t>( 1 ), updates.size() );
	updates.clear();

	ASSERT_EQ( KittyGraphicsError::None,
			   protocol.handle( "a=t,f=24,s=2,v=1,i=91,q=2;DQ4PEBES" ).error );
	EXPECT_TRUE( storage == protocol.imagePixels( 91 ) );
	const std::vector<Uint8> recycledExpected{ 13, 14, 15, 16, 17, 18 };
	EXPECT_TRUE( recycledExpected == *protocol.imagePixels( 91 ) );
	EXPECT_TRUE( firstAllocation == protocol.imagePixels( 91 )->data() );
}

UTEST( eterm, kitty_graphics_rejects_shared_memory_transmission ) {
	KittyGraphicsProtocol protocol;
	EXPECT_EQ( KittyGraphicsError::Unsupported,
			   protocol.handle( "a=T,t=s,f=24,s=1,v=1,q=2;L2VlcHAtc2ht" ).error );
}

UTEST( eterm, kitty_graphics_accepts_unchunked_direct_image_larger_than_eight_kibibytes ) {
	std::vector<Uint8> rgb( 64 * 64 * 3 );
	for ( size_t offset = 0; offset < rgb.size(); offset += 3 )
		rgb[offset] = 255;
	std::string encoded;
	ASSERT_TRUE( Base64::encode(
		std::string_view( reinterpret_cast<const char*>( rgb.data() ), rgb.size() ), encoded ) );
	const std::string command = "a=T,f=24,s=64,v=64,c=10,r=5,C=1;" + encoded;
	ASSERT_TRUE( KittyGraphicsProtocol::parse( command ).command.has_value() );
	KittyGraphicsProtocol directProtocol;
	EXPECT_EQ( KittyGraphicsError::None, directProtocol.handle( command ).error );

	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_G" + command + "\033\\";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	while ( !term->update() ) {
	}

	EXPECT_TRUE( ptyPtr->mWrites.empty() );
	ASSERT_TRUE( display->mGraphics != nullptr );
	ASSERT_EQ( static_cast<size_t>( 1 ), display->mGraphics->placements.size() );
	EXPECT_EQ( static_cast<Uint32>( 10 ), display->mGraphics->placements[0].columns );
	EXPECT_EQ( static_cast<Uint32>( 5 ), display->mGraphics->placements[0].rows );
}

UTEST( eterm, kitty_graphics_anonymous_video_frames_replace_at_same_anchor ) {
	KittyGraphicsProtocol protocol( 8, 8, 8 );
	for ( int frame = 0; frame < 20; ++frame ) {
		const char* pixels = frame % 2 == 0 ? "AQIDBA==" : "BQYHCA==";
		auto result =
			protocol.handle( std::string( "a=T,f=32,s=1,v=1,q=2;" ) + pixels, Vector2i( 3, 4 ) );
		EXPECT_EQ( KittyGraphicsError::None, result.error );
		EXPECT_TRUE( result.changed );
		EXPECT_EQ( static_cast<size_t>( 1 ), protocol.imageCount() );
		ASSERT_EQ( static_cast<size_t>( 1 ), protocol.takePresentation()->placements.size() );
	}
	const auto* pixels = protocol.imagePixels( 1 );
	ASSERT_TRUE( pixels != nullptr );
	EXPECT_EQ( static_cast<Uint8>( 5 ), ( *pixels )[0] );
}

UTEST( eterm, oversized_kitty_graphics_apc_is_discarded_until_terminator ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033_Ga=t;" + std::string( MAX_KITTY_GRAPHICS_APC_SIZE, 'A' ) + "\033\\OK";
	pty->mLoopWrites = false;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	while ( !term->update() ) {
	}

	EXPECT_EQ( static_cast<Rune>( 'O' ), display->mFirstGlyph.u );
	EXPECT_EQ( static_cast<Rune>( 'K' ), display->mSecondGlyph.u );
}

UTEST( eterm, string_sequence_bodies_survive_fragmented_reads_and_terminators ) {
	std::string clipboard( 150000, '\0' );
	for ( size_t i = 0; i < clipboard.size(); ++i )
		clipboard[i] = static_cast<char>( 'a' + i % 26 );
	std::string encoded;
	ASSERT_TRUE( Base64::encode( clipboard, encoded ) );
	// The title ends with U+009C (ST), a C1 control that only exists after UTF-8 decoding;
	// missing it would swallow the trailing text into the title.
	const std::string prefix = "\033]52;c;" + encoded + "\033";
	const std::string stream = prefix + "\\\033]2;h\xC3\xA9llo\xC2\x9COK";

	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = stream;
	pty->mLoopWrites = false;
	// Irregular reads, with one boundary between the ESC and the backslash of ST.
	for ( size_t offset = 0; offset < prefix.size(); offset += 997 )
		pty->mReadSizes.emplace_back( std::min<size_t>( 997, prefix.size() - offset ) );
	for ( size_t offset = prefix.size(); offset < stream.size(); offset += 3 )
		pty->mReadSizes.emplace_back( 3 );
	MockPty* input = pty.get();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	while ( !term->update() ) {
	}

	ASSERT_EQ( static_cast<size_t>( 1 ), display->mClipboardWrites.size() );
	EXPECT_TRUE( clipboard == display->mClipboardWrites[0] );
	EXPECT_STDSTREQ( "h\xC3\xA9llo", display->mTitle );
	EXPECT_EQ( static_cast<Rune>( 'O' ), display->mFirstGlyph.u );
	EXPECT_EQ( static_cast<Rune>( 'K' ), display->mSecondGlyph.u );
}

UTEST( eterm, oversized_osc_hyperlink_clears_the_active_link ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;;https://example.com/\aX\033]8;;https://example.com/" +
				   std::string( MAX_GENERIC_STRING_SEQUENCE_SIZE, 'x' ) + "\aY";
	pty->mLoopWrites = false;
	MockPty* input = pty.get();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	while ( !term->update() ) {
	}

	EXPECT_EQ( static_cast<Rune>( 'X' ), display->mFirstGlyph.u );
	EXPECT_NE( 0, glyphLinkId( display->mFirstGlyph ) );
	EXPECT_EQ( static_cast<Rune>( 'Y' ), display->mSecondGlyph.u );
	EXPECT_EQ( 0, glyphLinkId( display->mSecondGlyph ) );
}

UTEST( eterm, cursor_style_and_xterm_version_queries ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[0 q\033[6 q\033[>0q";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();

	EXPECT_EQ( TerminalCursorMode::SteadyBar, display->getCursorMode() );
	EXPECT_EQ( static_cast<size_t>( 0 ), ptyPtr->mWrites.find( "\033P>|eterm " ) );
	ASSERT_TRUE( ptyPtr->mWrites.size() >= 2 );
	EXPECT_STDSTREQ( "\033\\", ptyPtr->mWrites.substr( ptyPtr->mWrites.size() - 2 ) );
}

UTEST( eterm, pixel_geometry_queries_use_latest_worker_resize ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[14t\033[16t";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->resize( 40, 20, 400, 300 );

	term->update();

	EXPECT_TRUE( ptyPtr->mWrites.find( "\033[4;300;400t" ) != std::string::npos );
	EXPECT_TRUE( ptyPtr->mWrites.find( "\033[6;15;10t" ) != std::string::npos );
}

UTEST( eterm, sgr_pixel_mouse_mode_uses_grid_relative_pixels ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[?1000h\033[?1016h";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->update();
	term->mousereport( TerminalMouseEventType::MouseButtonDown, { 2, 3 }, { 20, 30 },
					   EE_BUTTON_LMASK, 0 );
	term->mousereport( TerminalMouseEventType::MouseButtonDown, { 2, 3 }, { 20, 30 },
					   EE_BUTTON_RMASK, 0 );
	term->mousereport( TerminalMouseEventType::MouseButtonRelease, { 2, 3 }, { 20, 30 },
					   EE_BUTTON_RMASK, 0 );

	EXPECT_STDSTREQ( "\033[<0;21;31M\033[<2;21;31M\033[<2;21;31m", ptyPtr->mWrites );
}

UTEST( eterm, cursor_style_zero_uses_blinking_configured_shape ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[2 q\033[0 q";
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	term->setDefaultCursorMode( TerminalCursorMode::SteadyUnderline );

	term->update();

	EXPECT_EQ( TerminalCursorMode::BlinkUnderline, display->getCursorMode() );
}

UTEST( eterm, osc_hyperlink_markers_are_recognized ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;id=codex;https://example.com/\033\\OK\033]8;;\033\\";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();

	EXPECT_EQ( static_cast<Rune>( 'O' ), display->mFirstGlyph.u );
	EXPECT_EQ( static_cast<Rune>( 'K' ), display->mSecondGlyph.u );
	EXPECT_TRUE( ptyPtr->mWrites.empty() );
	const auto id = glyphLinkId( display->mFirstGlyph );
	ASSERT_NE( 0, id );
	EXPECT_EQ( id, glyphLinkId( display->mSecondGlyph ) );
	ASSERT_TRUE( term->getHyperlink( id ) != nullptr );
	EXPECT_STDSTREQ( "https://example.com/", *term->getHyperlink( id )->uri );
	EXPECT_STDSTREQ( "codex", term->getHyperlink( id )->externalId );
}

UTEST( eterm, packed_hyperlinks_preserve_glyph_layout_and_attributes ) {
	EXPECT_EQ( static_cast<size_t>( 16 ), sizeof( TerminalGlyph ) );
	TerminalGlyph glyph{ 'x', ATTR_BOLD | ATTR_SEARCH_ACTIVE | ATTR_WIDE, 42, 7 };
	for ( uint16_t id : { uint16_t{ 1 }, uint16_t{ GLYPH_LINK_MAX }, uint16_t{ 0 } } ) {
		setGlyphLinkId( glyph, id );
		EXPECT_EQ( id, glyphLinkId( glyph ) );
		EXPECT_EQ( static_cast<uint32_t>( ATTR_BOLD | ATTR_SEARCH_ACTIVE | ATTR_WIDE ),
				   glyph.mode & GLYPH_ATTRIBUTE_MASK );
		EXPECT_EQ( static_cast<uint32_t>( 42 ), glyph.fg );
		EXPECT_EQ( static_cast<uint32_t>( 7 ), glyph.bg );
	}
}

UTEST( eterm, osc_hyperlinks_parse_fragments_parameters_and_uri_remainder ) {
	auto pty = std::make_unique<MockPty>();
	pty->mMaxRead = 1;
	pty->mBuffer = "a\033]8;other=yes:id=one:future=x;https://example.com/a;b?q=%20é\a"
				   "B\033[0mC\033]8;;\033\\d"
				   "\033]8;id=two;https://example.com/\033\\E"
				   "\033]8;id=two;https://example.com/\aF"
				   "\033]8;;https://example.com/\aG"
				   "\033]8;;https://example.com/\aH\033]8;;\aI";
	MockPty* input = pty.get();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	term->redraw();
	const auto& cells = display->mCells;
	EXPECT_EQ( 0, glyphLinkId( cells[0] ) );
	const auto first = glyphLinkId( cells[1] );
	ASSERT_NE( 0, first );
	EXPECT_EQ( first, glyphLinkId( cells[2] ) ); // SGR 0 does not close OSC 8.
	EXPECT_EQ( 0, glyphLinkId( cells[3] ) );
	ASSERT_TRUE( term->getHyperlink( first ) != nullptr );
	EXPECT_STDSTREQ( "https://example.com/a;b?q=%20é", *term->getHyperlink( first )->uri );
	EXPECT_STDSTREQ( "one", term->getHyperlink( first )->externalId );
	EXPECT_EQ( glyphLinkId( cells[4] ), glyphLinkId( cells[5] ) );
	EXPECT_NE( glyphLinkId( cells[5] ), glyphLinkId( cells[6] ) );
	EXPECT_NE( glyphLinkId( cells[6] ), glyphLinkId( cells[7] ) );
	EXPECT_EQ( 0, glyphLinkId( cells[8] ) );
}

UTEST( eterm, osc_hyperlinks_replace_invalid_runs_without_leaking_to_text ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;;https://old.example/\aA\033]8;malformed\aB"
				   "\033]8;;relative/path\aC\033]8;;\aD\033]8;;https://example.com/" +
				   std::string( 8192, 'x' ) + "\aE";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	term->update();
	ASSERT_NE( 0, glyphLinkId( display->mCells[0] ) );
	for ( int x = 1; x <= 4; ++x )
		EXPECT_EQ( 0, glyphLinkId( display->mCells[x] ) );
}

UTEST( eterm, osc_hyperlinks_follow_edits_and_clear_wide_cell_remnants ) {
	auto pty = std::make_unique<MockPty>();
	MockPty* input = pty.get();
	input->mBuffer = "\033]8;;https://example.com/\aAB界\033]8;;\a";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	term->update();
	const auto id = glyphLinkId( display->mCells[0] );
	ASSERT_NE( 0, id );
	EXPECT_EQ( id, glyphLinkId( display->mCells[2] ) );
	EXPECT_EQ( id, glyphLinkId( display->mCells[3] ) );
	input->mBuffer += "\033[H\033[@";
	term->update();
	EXPECT_EQ( 0, glyphLinkId( display->mCells[0] ) );
	EXPECT_EQ( id, glyphLinkId( display->mCells[1] ) );
	input->mBuffer += "\033[P\033[1;4HX"; // Delete the inserted blank, overwrite the wide dummy.
	term->update();
	EXPECT_EQ( id, glyphLinkId( display->mCells[0] ) );
	EXPECT_EQ( 0, glyphLinkId( display->mCells[2] ) );
	EXPECT_EQ( 0, glyphLinkId( display->mCells[3] ) );
	input->mBuffer += "\033[1;3H\033]8;;https://example.com/\a界\033]8;;\a\033[1;3H\033[X";
	term->update();
	EXPECT_EQ( 0, glyphLinkId( display->mCells[2] ) );
	EXPECT_EQ( 0, glyphLinkId( display->mCells[3] ) );
	input->mBuffer += "\033[2J";
	term->update();
	for ( const auto& glyph : display->mCells )
		EXPECT_EQ( 0, glyphLinkId( glyph ) );
}

UTEST( eterm, osc_hyperlinks_survive_history_reflow_and_registry_churn ) {
	auto pty = std::make_unique<MockPty>();
	MockPty* input = pty.get();
	input->mCols = 20;
	input->mRows = 4;
	input->mBuffer = "\033]8;id=pinned;https://pinned.example/\a";
	for ( int line = 0; line < 10020; ++line )
		input->mBuffer += "linked history  \r\n";
	input->mBuffer += "\033]8;;\a";
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(),
										  display, 10000 );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	term->redraw();
	const auto pinned = glyphLinkId( display->mCells[0] );
	ASSERT_NE( 0, pinned );
	input->mBuffer += "\033[?1049h";
	for ( int link = 0; link < 34000; ++link ) {
		input->mBuffer +=
			"\033[H\033]8;;https://churn.example/" + std::to_string( link ) + "\aX\033]8;;\a";
	}
	input->mBuffer += "\033[?1049l";
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	ASSERT_TRUE( term->getHyperlink( pinned ) != nullptr );
	EXPECT_STDSTREQ( "https://pinned.example/", *term->getHyperlink( pinned )->uri );
	for ( int columns : { 10, 40, 20 } ) {
		term->resize( columns, 4 );
		TerminalArg amount( term->scrollSize() );
		term->kscrollup( &amount );
		term->redraw();
		ASSERT_NE( 0, glyphLinkId( display->mCells[0] ) );
		for ( const auto& glyph : display->mCells ) {
			if ( auto id = glyphLinkId( glyph ) ) {
				ASSERT_TRUE( term->getHyperlink( id ) != nullptr );
				EXPECT_STDSTREQ( "https://pinned.example/", *term->getHyperlink( id )->uri );
			}
		}
	}
	term->reset(); // Scrollback remains live across RIS.
	ASSERT_TRUE( term->getHyperlink( pinned ) != nullptr );
	term->clearHistory();
	EXPECT_FALSE( term->hasHyperlinks() );
}

UTEST( eterm, osc_hyperlink_collection_scans_history_at_its_narrowed_width ) {
	auto pty = std::make_unique<MockPty>();
	MockPty* input = pty.get();
	input->mCols = 40;
	input->mRows = 4;
	input->mBuffer = "\033]8;;https://short.example/\aab\033]8;;\a\r\n";
	for ( int line = 0; line < 8; ++line )
		input->mBuffer += "cd\r\n";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	// Short history narrows without reflow: each line shrinks to 20 columns while the history
	// capacity remains 40. Collection must not read the released tail (ASan regression).
	term->resize( 20, 4 );
	term->reset();
	TerminalArg amount( term->scrollSize() );
	term->kscrollup( &amount );
	term->redraw();
	const auto id = glyphLinkId( display->mCells[0] );
	ASSERT_NE( 0, id );
	ASSERT_TRUE( term->getHyperlink( id ) != nullptr );
	EXPECT_STDSTREQ( "https://short.example/", *term->getHyperlink( id )->uri );
}

UTEST( eterm_session, osc_hyperlinks_are_owned_by_each_snapshot_after_id_reuse ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;;https://original.example/\aOLD\033]8;;\a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	auto original = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return !snapshot.visibleHyperlinks.empty() && snapshot.cells[0].u == 'O';
	} );
	ASSERT_TRUE( original != nullptr );
	session->reset();
	session->writeRaw( "\033]8;;https://replacement.example/\aNEW\033]8;;\a" );
	auto replacement = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return !snapshot.visibleHyperlinks.empty() && snapshot.cells[0].u == 'N';
	} );
	ASSERT_TRUE( replacement != nullptr );
	EXPECT_EQ( glyphLinkId( original->cells[0] ), glyphLinkId( replacement->cells[0] ) );
	EXPECT_STDSTREQ( "https://original.example/", *original->visibleHyperlinks[0].uri );
	EXPECT_STDSTREQ( "https://replacement.example/", *replacement->visibleHyperlinks[0].uri );
}

UTEST( eterm, linked_trailing_spaces_survive_narrow_and_wide_reflow ) {
	auto pty = std::make_unique<MockPty>();
	pty->mCols = 20;
	pty->mRows = 4;
	pty->mBuffer = "\033]8;;https://example.com/\aAB            \033]8;;\a";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	term->update();
	for ( int columns : { 10, 30, 20 } ) {
		term->resize( columns, 4 );
		term->redraw();
		EXPECT_EQ( static_cast<std::ptrdiff_t>( 14 ),
				   std::count_if( display->mCells.begin(), display->mCells.end(),
								  []( const auto& glyph ) { return glyphLinkId( glyph ) != 0; } ) );
	}
}

UTEST( eterm, full_hyperlink_id_pool_omits_new_links_without_aliasing_live_cells ) {
	auto pty = std::make_unique<MockPty>();
	auto* input = pty.get();
	pty->mCols = 256;
	pty->mRows = 128;
	for ( uint32_t id = 0; id <= GLYPH_LINK_MAX; ++id )
		pty->mBuffer += "\033]8;;https://example.com/" + std::to_string( id ) + "\aX";
	pty->mBuffer += "\033]8;;\a";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 0 );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	term->redraw();
	ASSERT_TRUE( term->getHyperlink( glyphLinkId( display->mCells.front() ) ) != nullptr );
	EXPECT_STDSTREQ( "https://example.com/0",
					 *term->getHyperlink( glyphLinkId( display->mCells.front() ) )->uri );
	EXPECT_EQ( 0, glyphLinkId( display->mCells.back() ) );
	EXPECT_EQ( static_cast<Rune>( 'X' ), display->mCells.back().u );
	EXPECT_EQ( static_cast<std::ptrdiff_t>( GLYPH_LINK_MAX ),
			   std::count_if( display->mCells.begin(), display->mCells.end(),
							  []( const auto& glyph ) { return glyphLinkId( glyph ) != 0; } ) );
	term->reset();
	EXPECT_FALSE( term->hasHyperlinks() );
}

UTEST( eterm_session, osc8_policy_disables_existing_links_and_future_output ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;;https://example.com/\aA\033]8;;\a";
	auto session = TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100,
											{}, TerminalSessionOptions{ true, false } );
	auto disabled = waitForSnapshot( session, []( const TerminalSnapshot& value ) {
		return !value.cells.empty() && value.cells[0].u == 'A';
	} );
	ASSERT_TRUE( disabled != nullptr );
	EXPECT_TRUE( disabled->visibleHyperlinks.empty() );
	EXPECT_EQ( 0, glyphLinkId( disabled->cells[0] ) );
	session->setOsc8HyperlinksEnabled( true );
	session->writeRaw( "\033]8;;https://example.com/\aB\033]8;;\a" );
	auto enabled = waitForSnapshot( session, []( const TerminalSnapshot& value ) {
		return !value.visibleHyperlinks.empty() && value.cells[1].u == 'B';
	} );
	ASSERT_TRUE( enabled != nullptr );
	session->setOsc8HyperlinksEnabled( false );
	session->writeRaw( "\033]8;;https://example.com/\aC\033]8;;\a" );
	auto again = waitForSnapshot( session, []( const TerminalSnapshot& value ) {
		return !value.cells.empty() && value.cells[2].u == 'C';
	} );
	ASSERT_TRUE( again != nullptr );
	EXPECT_TRUE( again->visibleHyperlinks.empty() );
	EXPECT_EQ( 0, glyphLinkId( again->cells[2] ) );
	EXPECT_FALSE( enabled->visibleHyperlinks.empty() ); // Retained snapshots remain immutable.
}

UTEST( eterm_display, osc_hyperlink_lookup_rejects_padding_and_grid_edges ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm hyperlink bounds", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;;https://example.com/\a界\033]8;;\a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.visibleHyperlinks.empty();
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	EXPECT_TRUE( display.getHyperlinkAt( { 111, 111 } ) == "https://example.com/" );
	EXPECT_TRUE( display.getHyperlinkAt( { 111, 111 } ) ==
				 display.getHyperlinkAt( { 111 + cell.getWidth(), 111 } ) );
	for ( const Vector2i& point :
		  { Vector2i{ 109, 111 }, Vector2i{ 111, 109 }, Vector2i{ 110 + 80 * cell.getWidth(), 111 },
			Vector2i{ 111, 110 + 24 * cell.getHeight() } } )
		EXPECT_FALSE( display.getHyperlinkAt( point ).has_value() );
	const auto generation = session->snapshot()->generation;
	session->writeRaw( "\033[H\033[P" ); // Delete only the leading half of the wide glyph.
	ASSERT_TRUE( waitForSnapshot( session, [generation]( const TerminalSnapshot& value ) {
					 return value.generation > generation;
				 } ) != nullptr );
	display.update( false );
	EXPECT_FALSE( display.getHyperlinkAt( { 111, 111 } ).has_value() );
}

UTEST( eterm_display, osc_hyperlinks_only_allow_explicit_safe_uri_schemes ) {
	for ( const auto* uri :
		  { "https://example.com/a;b?q=%20", "HTTP://example.com/", "mailto:user@example.com" } )
		EXPECT_TRUE( TerminalDisplay::isHyperlinkAllowed( uri ) );
	for ( const auto* uri :
		  { "file:///tmp/file", "ssh://host/", "javascript:alert(1)", "https:///",
			"https://example.com/%", "https://example.com/%GG", "https://example.com/\n" } )
		EXPECT_FALSE( TerminalDisplay::isHyperlinkAllowed( uri ) );
	EXPECT_FALSE(
		TerminalDisplay::isHyperlinkAllowed( std::string( "https://example.com/\0x", 22 ) ) );
}

UTEST( eterm_display, hyperlink_hover_tracks_snapshot_policy_and_pointer_bounds ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm hyperlink hover", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;id=group;https://example.com/target\a\033[4mFirst\033[0m"
				   "\033]8;;\a plain\r\n\033]8;id=group;https://example.com/target\a界"
				   "\033]8;;\a\033]8;;file:///tmp/file\aF\033]8;;\a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.visibleHyperlinks.size() == 2 && snapshot.cells[82].u == 'F';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const Vector2i first{ 111, 111 };
	display.updateHyperlinkHover( first, false );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );
	display.updateHyperlinkHover( first, true );
	EXPECT_TRUE( display.getHoveredHyperlink() == "https://example.com/target" );
	// Moving within the same logical link retains the owned URI/cache rather than copying per
	// event.
	const char* target = display.getHoveredHyperlink().data();
	display.updateHyperlinkHover( { first.x + cell.getWidth(), first.y }, true );
	EXPECT_TRUE( target == display.getHoveredHyperlink().data() );
	display.updateHyperlinkHover( { first.x + cell.getWidth(), first.y + cell.getHeight() }, true );
	EXPECT_TRUE( display.getHoveredHyperlink() == "https://example.com/target" );
	for ( const Vector2i& point :
		  { Vector2i{ 109, 111 }, Vector2i{ 111, 109 }, Vector2i{ 111 + 6 * cell.getWidth(), 111 },
			Vector2i{ 111 + 2 * cell.getWidth(), 111 + cell.getHeight() } } ) {
		display.updateHyperlinkHover( point, true );
		EXPECT_TRUE( display.getHoveredHyperlink().empty() );
	}
	display.updateHyperlinkHover( first, true );
	display.setOsc8HyperlinksEnabled( false );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );
	display.updateHyperlinkHover( first, true );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );
	display.setOsc8HyperlinksEnabled( true );
	session->reset();
	// Toggling the policy also publishes a snapshot without links, but it still holds the text.
	// The worker runs commands in order, so the cleared screen is the reset's, with nothing
	// queued after it (a slow worker let the toggle's snapshot pass for it on CI).
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.visibleHyperlinks.empty() && snapshot.cells[0].u != 'F';
				 } ) != nullptr );
	display.update( false );
	display.updateHyperlinkHover( first, true );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );
}

class HyperlinkTestWidget : public eterm::UI::UITerminal {
  public:
	explicit HyperlinkTestWidget( const std::shared_ptr<TerminalDisplay>& display ) :
		UITerminal( display ) {}

	using UITerminal::isHyperlinkModifierPressed;
	using UITerminal::onCreateContextMenu;
	using UITerminal::onMouseDown;
	using UITerminal::onMouseMove;
	using UITerminal::onMouseUp;
	using UITerminal::updateHyperlinkHover;

	const std::string& contextHyperlink() const { return mContextLink.uri; }

	EE::UI::UIPopUpMenu* getContextMenu() const { return mCurrentMenu; }

	void destroyMenu() {
		auto* menu = mCurrentMenu;
		eeDelete( menu );
	}
};

UTEST( eterm_ui, hyperlink_hover_updates_when_modifiers_change_over_a_stationary_pointer ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm stationary hover", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]8;;https://example.com/\aLink\033]8;;\a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.visibleHyperlinks.empty();
				 } ) != nullptr );
	auto display = std::make_shared<SelectionTestDisplay>(
		app.getWindow(), app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	auto* terminal = eeNew( HyperlinkTestWidget, ( display ) );
	terminal->setParent( app.getUI()->getRoot() );
	terminal->setPixelsSize( 400, 200 );
	app.getUI()->flushDirtyStyleAndLayout();
	const auto point = terminal->convertToWorldSpace( { 5, 5 } ).asInt();
	ASSERT_TRUE( display->getHyperlinkAt( point ).has_value() );
	terminal->getEventDispatcher()->setMouseOverNode( terminal );
	auto* input = app.getWindow()->getInput();
	InputEvent key( InputEvent::KeyDown );
	key.key = {};
	const auto defaultModifier = KeyMod::getDefaultModifier();
	const auto modifierKeys = KeyMod::getKeyCodesFromModifier( defaultModifier );
	ASSERT_FALSE( modifierKeys.empty() );
	key.key.keysym.sym = modifierKeys.front();
	key.key.keysym.scancode = input->getScancodeFromKey( modifierKeys.front() );
	key.key.keysym.mod = defaultModifier;
	input->processEvent( &key );
	terminal->updateHyperlinkHover( point );
	// Hidden native hosts have no input focus. Offscreen inspection supports logical input;
	// validate both behaviors with native and headless focused runs.
	const bool active = app.getWindow()->hasInputFocus() || Runtime::isOffscreen();
	EXPECT_EQ( active, !display->getHoveredHyperlink().empty() );
	if ( active )
		EXPECT_EQ( Cursor::SysHand, app.getWindow()->getCursorManager()->getCurrentSysCursor() );
	key.Type = InputEvent::KeyUp;
	key.key.keysym.mod = 0;
	input->processEvent( &key );
	terminal->updateHyperlinkHover( point );
	EXPECT_TRUE( display->getHoveredHyperlink().empty() );
	EXPECT_NE( Cursor::SysHand, app.getWindow()->getCursorManager()->getCurrentSysCursor() );
	key.Type = InputEvent::KeyDown;
	key.key.keysym.mod = defaultModifier;
	input->processEvent( &key );
	terminal->updateHyperlinkHover( point );
	terminal->updateHyperlinkHover( { -1, -1 } );
	EXPECT_TRUE( display->getHoveredHyperlink().empty() );
	EXPECT_NE( Cursor::SysHand, app.getWindow()->getCursorManager()->getCurrentSysCursor() );
	key.Type = InputEvent::KeyUp;
	key.key.keysym.mod = 0;
	input->processEvent( &key );
	eeDelete( terminal );
}

UTEST( eterm_ui, hyperlink_gestures_balance_mouse_reports_and_retain_menu_context ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm hyperlink input", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	auto* inputPty = pty.get();
	pty->mLoopWrites = false;
	pty->mBuffer = "\033[?1000h\033[?1006h\033]8;;https://example.com/\a" + std::string( 40, 'X' ) +
				   "\033]8;;\a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& value ) {
					 return !value.visibleHyperlinks.empty();
				 } ) != nullptr );
	auto display = std::make_shared<SelectionTestDisplay>(
		app.getWindow(), app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	auto* terminal = eeNew( HyperlinkTestWidget, ( display ) );
	terminal->setParent( app.getUI()->getRoot() );
	terminal->setPixelsSize( 400, 200 );
	app.getUI()->flushDirtyStyleAndLayout();
	const auto point = terminal->convertToWorldSpace( { 20, 5 } ).asInt();
	ASSERT_TRUE( display->getHyperlinkAt( point ).has_value() );
	auto* input = app.getWindow()->getInput();
	InputEvent key( InputEvent::KeyDown );
	key.key = {};
	const auto defaultModifier = KeyMod::getDefaultModifier();
	const auto modifierKeys = KeyMod::getKeyCodesFromModifier( defaultModifier );
	ASSERT_FALSE( modifierKeys.empty() );
	key.key.keysym.sym = modifierKeys.front();
	key.key.keysym.scancode = input->getScancodeFromKey( modifierKeys.front() );
	key.key.keysym.mod = defaultModifier;
	input->processEvent( &key );
	EXPECT_TRUE( terminal->isHyperlinkModifierPressed() );
	key.key.keysym.mod = defaultModifier | KeyMod::getDefaultSecondaryModifier();
	input->processEvent( &key );
	EXPECT_FALSE( terminal->isHyperlinkModifierPressed() );
	key.key.keysym.mod = KeyMod::getDefaultSecondaryModifier();
	input->processEvent( &key );
	EXPECT_FALSE( terminal->isHyperlinkModifierPressed() );
	key.key.keysym.mod = defaultModifier;
	input->processEvent( &key );
	terminal->onMouseDown( point, EE_BUTTON_LMASK );
	terminal->onMouseMove( point, EE_BUTTON_LMASK );
	key.Type = InputEvent::KeyUp;
	key.key.keysym.mod = 0;
	input->processEvent( &key );
	terminal->onMouseUp( { -100, -100 },
						 EE_BUTTON_LMASK ); // Cancel navigation; never launch a browser.
	session->requestSelection();			// Ordered barrier after mouse commands.
	EXPECT_TRUE( inputPty->mWrites.empty() );
	// The button really is held: a forwarded press is forgotten once Input reports a release.
	InputEvent button;
	button.Type = InputEvent::MouseButtonDown;
	button.button.button = EE_BUTTON_LEFT;
	input->processEvent( &button );
	terminal->onMouseDown( point, EE_BUTTON_LMASK );
	key.Type = InputEvent::KeyDown;
	key.key.keysym.mod = defaultModifier;
	input->processEvent( &key );
	// Held buttons can produce repeated downs. Adding the modifier must not turn an existing app
	// press into a hyperlink gesture and steal its release.
	terminal->onMouseDown( point, EE_BUTTON_LMASK );
	button.Type = InputEvent::MouseButtonUp;
	input->processEvent( &button );
	terminal->onMouseUp( { -100, -100 }, EE_BUTTON_LMASK );
	session->requestSelection();
	EXPECT_EQ( static_cast<std::ptrdiff_t>( 2 ),
			   std::count( inputPty->mWrites.begin(), inputPty->mWrites.end(), '\033' ) );
	EXPECT_NE( std::string::npos, inputPty->mWrites.find( 'M' ) );
	EXPECT_NE( std::string::npos, inputPty->mWrites.find( 'm' ) );
	terminal->setFocus();
	ASSERT_TRUE( terminal->onCreateContextMenu( point, EE_BUTTON_RMASK ) );
	EXPECT_EQ( terminal->getContextMenu(), terminal->getEventDispatcher()->getFocusNode() );
	EXPECT_STDSTREQ( "https://example.com/", terminal->contextHyperlink() );
	session->reset();
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& value ) {
					 return value.visibleHyperlinks.empty();
				 } ) != nullptr );
	display->update( false );
	EXPECT_FALSE( display->getHyperlinkAt( point ).has_value() );
	EXPECT_STDSTREQ( "https://example.com/", terminal->contextHyperlink() );
	key.Type = InputEvent::KeyUp;
	key.key.keysym.mod = 0;
	input->processEvent( &key );
	auto* item = terminal->getContextMenu()->find<EE::UI::UIMenuItem>( "terminal-copy-hyperlink" );
	ASSERT_TRUE( item != nullptr );
	item->activate();
	EXPECT_EQ( terminal, terminal->getEventDispatcher()->getFocusNode() );
	terminal->destroyMenu();
	eeDelete( terminal );
}

UTEST( eterm, osc7_only_publishes_valid_local_directories ) {
	auto pty = std::make_unique<MockPty>();
	auto* input = pty.get();
	input->mMaxRead = 1;
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	const auto path = Sys::getTempPath() + "eterm spaces;é";
	auto uri = URI::fromFSPath( path );
	uri.setHost( "localhost" );
	input->mBuffer = "\033]7;" + uri.toString() + "\033\\";
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	EXPECT_STDSTREQ( uri.getFSPath(), term->getCurrentWorkingDirectory() );
	for ( const auto* value :
		  { "file://remote.invalid/tmp/", "file://localhost/abc%00def", "file://localhost/abc%GG",
			"file://localhost/abc%", "https://localhost/tmp/", "file:relative", "file://localhost",
			"file://localhost/tmp/?query", "file://localhost/tmp/#fragment",
			"file://localhost:123/tmp/", "file://user@localhost/tmp/" } ) {
		input->mBuffer += "\033]7;" + uri.toString() + "\a\033]7;" + value + "\a";
		while ( input->mReadOffset < input->mBuffer.size() )
			term->update();
		EXPECT_TRUE( term->getCurrentWorkingDirectory().empty() );
	}
	uri.setHost( "" );
	input->mBuffer += "\033]7;" + uri.toString() + "\a";
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	EXPECT_STDSTREQ( uri.getFSPath(), term->getCurrentWorkingDirectory() );
	term->reset();
	EXPECT_TRUE( term->getCurrentWorkingDirectory().empty() );
}

UTEST( eterm, device_status_reports_operating_status_and_cursor_position ) {
	auto pty = std::make_unique<MockPty>();
	// Benchmarks such as `kitten __benchmark__` wait for DSR 5 replies as a parse barrier.
	pty->mBuffer = "ab\033[5n\033[6n\033[5n";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(),
										  std::make_shared<MockDisplay>(), 100 );
	term->update();
	EXPECT_STDSTREQ( "\033[0n\033[1;3R\033[0n", ptyPtr->mWrites );
}

UTEST( eterm, osc52_validates_payload_selection_and_terminators ) {
	auto pty = std::make_unique<MockPty>();
	auto* input = pty.get();
	input->mMaxRead = 1;
	input->mLoopWrites = false;
	input->mBuffer = "\033]52;c;SGVsbG8=\a\033]52;;V29ybGQ=\033\\\033]52;c;\a";
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display );
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	ASSERT_EQ( static_cast<size_t>( 3 ), display->mClipboardWrites.size() );
	EXPECT_STDSTREQ( "Hello", display->mClipboardWrites[0] );
	EXPECT_STDSTREQ( "World", display->mClipboardWrites[1] );
	EXPECT_TRUE( display->mClipboardWrites[2].empty() );
	for ( const auto* value : { "c;?", "x;SGVsbG8=", "cx;SGVsbG8=", "c;!!!!", "c;SGVsbG8=;ignored",
								"c;SGVs bG8=", "c;SGVsbG8===", "c;AA==", "c;SGVsbG8=AA" } )
		input->mBuffer += std::string( "\033]52;" ) + value + "\a";
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	EXPECT_EQ( static_cast<size_t>( 3 ), display->mClipboardWrites.size() );
	// Every xterm target writes the single system clipboard (Neovim sends `s` for "*).
	for ( const auto* value : { "p;cA==", "s;cw==", "pc;cGM=", "0;MA==" } )
		input->mBuffer += std::string( "\033]52;" ) + value + "\a";
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	ASSERT_EQ( static_cast<size_t>( 7 ), display->mClipboardWrites.size() );
	EXPECT_STDSTREQ( "p", display->mClipboardWrites[3] );
	EXPECT_STDSTREQ( "s", display->mClipboardWrites[4] );
	EXPECT_STDSTREQ( "pc", display->mClipboardWrites[5] );
	EXPECT_STDSTREQ( "0", display->mClipboardWrites[6] );
	EXPECT_TRUE( input->mWrites.empty() ); // Queries cannot disclose clipboard contents.
	input->mMaxRead = std::numeric_limits<size_t>::max();
	input->mBuffer += "\033]52;c;" + std::string( 350000, 'A' ) + "\a";
	while ( input->mReadOffset < input->mBuffer.size() )
		term->update();
	EXPECT_EQ( static_cast<size_t>( 7 ), display->mClipboardWrites.size() );
}

UTEST( eterm_session, osc7_reports_publish_without_following_printable_output ) {
	auto pty = std::make_unique<MockPty>();
	const auto uri = URI::fromFSPath( Sys::getTempPath() );
	pty->mBuffer = "\033]7;" + uri.toString() + "\a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	auto local = waitForSnapshot( session, []( const TerminalSnapshot& value ) {
		return !value.currentWorkingDirectory.empty();
	} );
	ASSERT_TRUE( local != nullptr );
	EXPECT_STDSTREQ( uri.getFSPath(), local->currentWorkingDirectory );
	session->writeRaw( "\033]7;file://remote.invalid/tmp/\a" );
	auto remote = waitForSnapshot(
		session, [generation = local->generation]( const TerminalSnapshot& value ) {
			return value.generation > generation && value.currentWorkingDirectory.empty();
		} );
	ASSERT_TRUE( remote != nullptr );
}

UTEST( eterm_session, osc52_policy_applies_before_startup_and_hot_updates_on_worker ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]52;c;SGVsbG8=\aA";
	auto session = TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100,
											{}, TerminalSessionOptions{ false, true } );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& value ) {
					 return !value.cells.empty() && value.cells[0].u == 'A';
				 } ) != nullptr );
	for ( const auto& event : session->drainEvents() )
		EXPECT_NE( TerminalSession::EventType::Clipboard, event.type );
	session->setAllowOsc52ClipboardWrite( true );
	session->writeRaw( "\033]52;c;SGVsbG8=\033\\B" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& value ) {
					 return !value.cells.empty() && value.cells[1].u == 'B';
				 } ) != nullptr );
	int clipboardEvents = 0;
	for ( const auto& event : session->drainEvents() ) {
		if ( event.type == TerminalSession::EventType::Clipboard ) {
			++clipboardEvents;
			EXPECT_STDSTREQ( "Hello", event.data );
		}
	}
	EXPECT_EQ( 1, clipboardEvents );
	session->setAllowOsc52ClipboardWrite( false );
	session->reset();
	session->writeRaw( "\033]52;c;SGVsbG8=\aC" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& value ) {
					 return !value.cells.empty() && value.cells[0].u == 'C';
				 } ) != nullptr );
	for ( const auto& event : session->drainEvents() )
		EXPECT_NE( TerminalSession::EventType::Clipboard, event.type );
}

UTEST( eterm, alternate_scroll_mode_controls_wheel_key_translation ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[?1049h\033[?1007l";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	term->mousereport( TerminalMouseEventType::MouseButtonDown, { 0, 0 }, { 0, 0 },
					   EE_BUTTON_WUMASK, 0 );
	EXPECT_TRUE( ptyPtr->mWrites.empty() );

	ptyPtr->mBuffer += "\033[?1007h";
	term->update();
	term->mousereport( TerminalMouseEventType::MouseButtonDown, { 0, 0 }, { 0, 0 },
					   EE_BUTTON_WUMASK, 0 );
	EXPECT_STDSTREQ( "\033[A", ptyPtr->mWrites );
}

UTEST( eterm, color_scheme_query_and_change_notification ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033[?996n\033[?2031h";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	EXPECT_STDSTREQ( "\033[?997;1n", ptyPtr->mWrites );

	display->mBackground = 0xF0F0F0FF;
	term->notifyColorSchemeChanged();
	EXPECT_STDSTREQ( "\033[?997;1n\033[?997;2n", ptyPtr->mWrites );

	ptyPtr->mBuffer += "\033[?2031l";
	term->update();
	display->mBackground = 0x101010FF;
	term->notifyColorSchemeChanged();
	EXPECT_STDSTREQ( "\033[?997;1n\033[?997;2n", ptyPtr->mWrites );
}

UTEST( eterm, basic_write ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "ABC", 3 );
	term->update();

	term->selstart( 0, 0, 0 );
	term->selextend( 2, 0, 1, 0 );
	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( "ABC", term->getSelection() );
}

UTEST( eterm, printable_runs_clear_only_overwritten_selections ) {
	auto pty = std::make_unique<MockPty>();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->write( "ABCDEFGH", 8 );
	term->update();

	term->selstart( 5, 0, 0 );
	term->selextend( 7, 0, SEL_REGULAR, false );
	term->write( "\r1234", 5 );
	term->update();
	EXPECT_STDSTREQ( "FGH", term->getSelection() );

	term->write( "\r\033[4Cwxyz", 9 );
	term->update();
	EXPECT_FALSE( term->hasSelection() );

	// A full row leaves the cursor pending a wrap on the last column; the next character tests
	// the selection there before wrapping, as tputc() does.
	const std::string row = "\r\n" + std::string( 80, 'a' );
	term->write( row.data(), row.size() );
	term->update();
	term->selstart( 79, 1, 0 );
	term->selextend( 79, 1, SEL_REGULAR, false );
	EXPECT_TRUE( term->hasSelection() );
	term->write( "bcde", 4 );
	term->update();
	EXPECT_FALSE( term->hasSelection() );
	EXPECT_EQ( static_cast<Rune>( 'b' ), display->mCells[2 * display->mColumns].u );
}

namespace {

struct ClusterTerminal {
	MockPty* input{ nullptr };
	std::shared_ptr<MockDisplay> display{ std::make_shared<MockDisplay>() };
	std::shared_ptr<TerminalEmulator> term;

	ClusterTerminal() {
		auto pty = std::make_unique<MockPty>();
		pty->mLoopWrites = false;
		input = pty.get();
		term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display,
										 100 );
	}

	void feed( const std::string& text ) {
		input->mBuffer += text;
		while ( input->mReadOffset < input->mBuffer.size() )
			term->update();
		// A time-limited read can leave a frame pending even after consuming the input.
		term->update();
	}

	const TerminalGlyph& cell( int x, int y = 0 ) const {
		return display->mCells[y * display->mColumns + x];
	}

	std::u32string text( int x, int y = 0 ) const {
		std::u32string codepoints;
		term->visitGlyphCodepoints( cell( x, y ), [&]( Rune codepoint ) {
			codepoints += static_cast<char32_t>( codepoint );
		} );
		return codepoints;
	}
};

} // namespace

UTEST( eterm, unicode_runs_keep_wide_cell_and_wrap_semantics ) {
	ClusterTerminal t;
	// 79 narrow cells leave one column: the wide character wraps and marks the row as wrapped.
	t.feed( std::string( 79, 'a' ) + "\xE7\x95\x8C\xF0\x9F\x98\x80\xE2\x94\x80"
									 "b" );
	ASSERT_EQ( 80, t.display->mColumns );
	ASSERT_GE( t.display->mCells.size(), size_t{ 160 } );

	EXPECT_TRUE( ( t.cell( 79, 0 ).mode & ATTR_WRAP ) != 0 );
	EXPECT_EQ( static_cast<Rune>( 0x754C ), t.cell( 0, 1 ).u );
	EXPECT_TRUE( ( t.cell( 0, 1 ).mode & ATTR_WIDE ) != 0 );
	EXPECT_TRUE( ( t.cell( 1, 1 ).mode & ATTR_WDUMMY ) != 0 );
	EXPECT_EQ( static_cast<Rune>( 0x1F600 ), t.cell( 2, 1 ).u );
	EXPECT_TRUE( ( t.cell( 2, 1 ).mode & ( ATTR_WIDE | ATTR_EMOJI ) ) ==
				 ( ATTR_WIDE | ATTR_EMOJI ) );
	EXPECT_EQ( static_cast<Rune>( 0x2500 ), t.cell( 4, 1 ).u );
	EXPECT_TRUE( ( t.cell( 4, 1 ).mode & ATTR_BOXDRAW ) != 0 );
	EXPECT_EQ( static_cast<Rune>( 'b' ), t.cell( 5, 1 ).u );

	// Overwriting the second half of a wide character clears its first half.
	t.feed( "\033[2;2Hx" );
	EXPECT_EQ( static_cast<Rune>( ' ' ), t.cell( 0, 1 ).u );
	EXPECT_TRUE( ( t.cell( 0, 1 ).mode & ATTR_WIDE ) == 0 );
	EXPECT_EQ( static_cast<Rune>( 'x' ), t.cell( 1, 1 ).u );
}

UTEST( eterm, height_only_resize_preserves_cursor_row_contents ) {
	ClusterTerminal t;
	// Codex keeps a colored input row, then parks the cursor inside it with default SGR.
	t.feed( "\033[48;2;57;59;64m\033[2Kinput text after cursor\033[0m\r\033[2C" );
	for ( int rows : { 26, 24, 26 } ) {
		t.term->resize( 80, rows );
		t.term->redraw();
		for ( int x = 0; x < 80; ++x ) {
			EXPECT_EQ( static_cast<uint32_t>( ( 1u << 24 ) | ( 57u << 16 ) | ( 59u << 8 ) | 64u ),
					   t.cell( x ).bg );
		}
		EXPECT_EQ( static_cast<Rune>( 'p' ), t.cell( 2 ).u );
	}
}

UTEST( eterm, unicode_batches_match_fragmented_reads ) {
	for ( bool grapheme : { false, true } ) {
		for ( int columns : { 8, 9 } ) {
			for ( bool selectDummy : { false, true } ) {
				ClusterTerminal bulk;
				ClusterTerminal fragmented;
				for ( auto* terminal : { &bulk, &fragmented } ) {
					terminal->term->resize( columns, 4 );
					terminal->term->setGraphemeClusteringEnabled( grapheme );
					// Keep the selection on text before that cell becomes a wide-glyph dummy.
					terminal->feed( "\033[44m\033[2J\033[Hxx\r\nxx\033[H" );
					terminal->term->selstart( 1, selectDummy ? 1 : 0, 0 );
					terminal->term->selextend( selectDummy ? 1 : 2, selectDummy ? 1 : 0,
											   SEL_REGULAR, false );
				}
				// Four narrow glyphs (including box drawing), then four wide glyphs (including
				// emoji). The fifth wide glyph wraps, with padding only in the nine-column case.
				const std::string text =
					"\033[41m\033]8;;https://example.test/\033\\"
					"\xC3\xA9\xC3\x9F\xE2\x94\x80\xE2\x94\x82\r\n"
					"\xE7\x95\x8C\xF0\x9F\x9A\x80\xE6\xBC\xA2\xF0\x9F\x98\x80\xE8\xAA\x9E"
					"\033]8;;\033\\";
				bulk.feed( text );
				for ( char byte : text )
					fragmented.feed( std::string( 1, byte ) );
				EXPECT_EQ( selectDummy, bulk.term->hasSelection() );
				EXPECT_EQ( selectDummy, fragmented.term->hasSelection() );
				for ( int y = 0; y < 4; ++y ) {
					for ( int x = 0; x < columns; ++x ) {
						auto actual = bulk.cell( x, y );
						EXPECT_TRUE( actual == fragmented.cell( x, y ) );
					}
				}
				// Dummy colors are retained from the erased row, independently of the new style.
				EXPECT_EQ( 1u, bulk.cell( 0, 1 ).bg );
				EXPECT_EQ( 4u, bulk.cell( 1, 1 ).bg );
			}
		}
	}
}

UTEST( eterm, unicode_bulk_decoding_matches_fragmented_reads ) {
	for ( bool grapheme : { false, true } ) {
		ClusterTerminal bulk;
		ClusterTerminal fragmented;
		bulk.term->setGraphemeClusteringEnabled( grapheme );
		fragmented.term->setGraphemeClusteringEnabled( grapheme );
		std::string text = "\033[38;2;7;11;17m\033]8;;https://example.test/\033\\";
		// Mix narrow and wide groups in the same row, retaining colors and link metadata.
		text += "\xC3\xA9";
		for ( int i = 0; i < 8; ++i )
			text += "\xE7\x95\x8C";
		text += "abcdefgh";
		// Cross the 2,048-byte SIMD limit with mixed two-, three- and four-byte codepoints.
		for ( int i = 0; i < 250; ++i )
			text += "\xE7\x95\x8C\xC3\xA9\xF0\x9F\x9A\x80";
		text += "\t";
		for ( int i = 0; i < 40; ++i )
			text += "\xC3\xA9";
		// A combining mark and a ZWJ sequence must stop the printable run at the right byte.
		text += "\xCC\x81\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB";
		text += "\xC2\x85"; // UTF-8 C1 NEL, which conversion accepts but the terminal handles.
		for ( int i = 0; i < 40; ++i )
			text += "\xE6\xBC\xA2";
		text += "\xED\xA0\x80";				  // Invalid surrogate encoding: retain scalar recovery.
		text += "\033]8;;\033\\\r\n\xE7\x95"; // End with an incomplete character.
		bulk.feed( text );
		for ( char byte : text )
			fragmented.feed( std::string( 1, byte ) );
		bulk.feed( "\x8C!" );
		fragmented.feed( "\x8C" );
		fragmented.feed( "!" );
		bulk.term->redraw();
		fragmented.term->redraw();
		for ( int y = 0; y < 24; ++y ) {
			for ( int x = 0; x < 80; ++x ) {
				EXPECT_TRUE( bulk.text( x, y ) == fragmented.text( x, y ) );
				EXPECT_EQ( bulk.cell( x, y ).mode, fragmented.cell( x, y ).mode );
				EXPECT_EQ( bulk.cell( x, y ).fg, fragmented.cell( x, y ).fg );
				EXPECT_EQ( bulk.cell( x, y ).bg, fragmented.cell( x, y ).bg );
			}
		}
	}
}

UTEST( eterm, zero_width_codepoints_attach_to_the_previous_cell ) {
	ClusterTerminal t;
	// The wcwidth() widths used with grapheme clustering turned off.
	t.term->setGraphemeClusteringEnabled( false );
	// e + COMBINING ACUTE ACCENT, x; then a mark with nothing before it on a new row.
	t.feed( "e\xCC\x81x\r\n\xCC\x81"
			"a" );
	EXPECT_TRUE( isGlyphCluster( t.cell( 0 ) ) );
	EXPECT_TRUE( t.text( 0 ) == U"é" );
	EXPECT_EQ( static_cast<Rune>( 'x' ), t.cell( 1 ).u );
	EXPECT_EQ( static_cast<Rune>( 'a' ), t.cell( 0, 1 ).u );
	t.term->selstart( 0, 0, 0 );
	t.term->selextend( 1, 0, SEL_REGULAR, false );
	EXPECT_STDSTREQ( "e\xCC\x81x", t.term->getSelection() );

	// Without mode 2027 a variation selector attaches only to a pictograph and changes no width.
	t.feed( "\033[2J\033[Ha\xEF\xB8\x8F"
			"b\xE2\x9D\xA4\xEF\xB8\x8F"
			"c" );
	EXPECT_EQ( static_cast<Rune>( 'a' ), t.cell( 0 ).u );
	EXPECT_EQ( static_cast<Rune>( 'b' ), t.cell( 1 ).u );
	EXPECT_TRUE( t.text( 2 ) == U"❤️" );
	EXPECT_EQ( static_cast<Rune>( 'c' ), t.cell( 3 ).u );

	// The selector is checked against the character's base, not its last mark.
	t.feed( "\r\n\xE2\x9D\xA4\xCC\x81\xEF\xB8\x8F" );
	EXPECT_TRUE( t.text( 0, 1 ) == U"❤́️" );
}

UTEST( eterm, mode_2027_zero_width_bursts_match_fragmented_reads ) {
	ClusterTerminal bulk;
	ClusterTerminal fragmented;
	// Feed the same text one byte at a time. Incomplete UTF-8 waits for its remaining bytes, so
	// the fragmented terminal attaches every burst one codepoint at a time; this checks that the
	// result does not depend on burst size. The expectations below pin the attached text itself.
	const auto feed = [&]( const std::string& text ) {
		bulk.feed( text );
		for ( char byte : text )
			fragmented.feed( std::string( 1, byte ) );
	};
	// Explicit, so the test keeps covering mode 2027 if the default changes.
	feed( "\033[?2027h" );
	feed( "e" );
	for ( const auto& term : { bulk.term, fragmented.term } ) {
		term->selstart( 0, 0, 0 );
		term->selextend( 0, 0, SEL_REGULAR, false );
	}
	feed( "\xCC\x81\xCC\x82\xCC\x83" );
	EXPECT_FALSE( bulk.term->hasSelection() );
	EXPECT_FALSE( fragmented.term->hasSelection() );
	EXPECT_TRUE( bulk.text( 0 ) == U"e\u0301\u0302\u0303" );

	// GB4 overrides GB9 after a Control base (soft hyphen); a burst cannot attach there.
	feed( "\r\n\xC2\xAD\xCC\x81\xCC\x82x" );
	EXPECT_TRUE( bulk.text( 0, 1 ) == U"\u00AD" );
	EXPECT_EQ( static_cast<Rune>( 'x' ), bulk.cell( 1, 1 ).u );

	std::string full = "\r\ne";
	for ( int mark = 0; mark < 40; ++mark )
		full += "\xCC\x81";
	feed( full + "\xF0\x9F\x87\xA6x" );
	EXPECT_EQ( static_cast<size_t>( 32 ), bulk.text( 0, 2 ).size() );
	EXPECT_TRUE( bulk.text( 1, 2 ) == U"\U0001F1E6" );

	// Width-changing selectors, ZWJ, Indic linkers and a pending wrap retain their scalar rules.
	feed( "\r\n\xE2\x9D\xA4\xEF\xB8\x8F\xCC\x81\xCC\x82\xEF\xB8\x8E"
		  "\xE2\x80\x8D\xF0\x9F\x91\xA9"
		  "\r\n\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\x95\xCC\x81"
		  "\033[6;80He\xCC\x81\xCC\x82x"
		  "\r\n\xCC\x81x\x80\xCC\x82"
		  "\r\n\033[38;5;72m\xF4\x8E\xBB\xAE\xCC\x85\xCC\x85\033[m"
		  "\033[6n" );
	EXPECT_TRUE( bulk.input->mWrites == fragmented.input->mWrites );
	// Publish every row to compare the final parser state across different read boundaries.
	bulk.term->redraw();
	fragmented.term->redraw();
	ASSERT_EQ( bulk.display->mCells.size(), fragmented.display->mCells.size() );
	for ( int y = 0; y < 24; ++y ) {
		for ( int x = 0; x < 80; ++x ) {
			EXPECT_TRUE( bulk.text( x, y ) == fragmented.text( x, y ) );
			EXPECT_EQ( bulk.cell( x, y ).mode, fragmented.cell( x, y ).mode );
			EXPECT_EQ( bulk.cell( x, y ).fg, fragmented.cell( x, y ).fg );
			EXPECT_EQ( bulk.cell( x, y ).bg, fragmented.cell( x, y ).bg );
		}
	}
}

UTEST( eterm, mode_2027_clusters_change_widths ) {
	ClusterTerminal t;
	t.feed( "\033[?2027h" );
	// HEAVY BLACK HEART + VS16 becomes wide; GRINNING FACE + VS15 becomes narrow.
	t.feed( "\xE2\x9D\xA4\xEF\xB8\x8F"
			"a\xF0\x9F\x98\x80\xEF\xB8\x8E"
			"b" );
	EXPECT_TRUE( t.text( 0 ) == U"❤️" );
	EXPECT_TRUE( ( t.cell( 0 ).mode & ATTR_WIDE ) != 0 );
	EXPECT_TRUE( ( t.cell( 1 ).mode & ATTR_WDUMMY ) != 0 );
	EXPECT_EQ( static_cast<Rune>( 'a' ), t.cell( 2 ).u );
	EXPECT_TRUE( t.text( 3 ) == U"\U0001F600︎" );
	EXPECT_TRUE( ( t.cell( 3 ).mode & ATTR_WIDE ) == 0 );
	EXPECT_EQ( static_cast<Rune>( 'b' ), t.cell( 4 ).u );

	// A ZWJ family and a flag are one wide cluster each.
	t.feed( "\r\n\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7"
			"c\xF0\x9F\x87\xA6\xF0\x9F\x87\xB7"
			"d" );
	EXPECT_TRUE( t.text( 0, 1 ) == U"\U0001F468‍\U0001F469‍\U0001F467" );
	EXPECT_EQ( static_cast<Rune>( 'c' ), t.cell( 2, 1 ).u );
	EXPECT_TRUE( t.text( 3, 1 ) == U"\U0001F1E6\U0001F1F7" );
	EXPECT_EQ( static_cast<Rune>( 'd' ), t.cell( 5, 1 ).u );

	// A cluster that becomes wide in the last column moves to the next row.
	t.feed( "\033[3;80H\xE2\x9D\xA4\xEF\xB8\x8F"
			"e" );
	EXPECT_TRUE( ( t.cell( 79, 2 ).mode & ATTR_WRAP ) != 0 );
	EXPECT_EQ( static_cast<Rune>( ' ' ), t.cell( 79, 2 ).u );
	EXPECT_TRUE( t.text( 0, 3 ) == U"❤️" );
	EXPECT_EQ( static_cast<Rune>( 'e' ), t.cell( 2, 3 ).u );

	// An Indic conjunct (GB9c: consonant + virama + consonant) is one cluster, even though the
	// second consonant arrives as the start of a new run.
	t.feed( "\033[2J\033[H\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\x95"
			"f" );
	EXPECT_TRUE( t.text( 0 ) == U"क्क" );
	EXPECT_EQ( static_cast<Rune>( 'f' ), t.cell( 2 ).u );

	// A full cluster drops only its own extensions: a codepoint that starts a new cluster prints.
	std::string full = "\r\ne";
	for ( int mark = 0; mark < 31; ++mark )
		full += "\xCC\x81";
	t.feed( full + "\xCC\x81\xF0\x9F\x87\xA6" );
	EXPECT_EQ( static_cast<size_t>( 32 ), t.text( 0, 1 ).size() );
	EXPECT_TRUE( t.text( 1, 1 ) == U"\U0001F1E6" );

	// Without the mode the same ZWJ sequence keeps per-codepoint widths.
	t.feed( "\033[?2027l\033[2J\033[H\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9" );
	EXPECT_TRUE( t.text( 0 ) == U"\U0001F468‍" );
	EXPECT_TRUE( t.text( 2 ) == U"\U0001F469" );
}

UTEST( eterm, decrqm_reports_mode_2027_and_ansi_modes ) {
	ClusterTerminal t;
	// Grapheme clustering is on by default.
	t.feed( "\033[?2027$p\033[?2027l\033[?2027$p\033[4$p\033[?9999$p" );
	EXPECT_STDSTREQ( "\033[?2027;1$y\033[?2027;2$y\033[4;2$y\033[?9999;0$y", t.input->mWrites );
}

UTEST( eterm, grapheme_clustering_setting_is_the_mode_after_reset ) {
	ClusterTerminal t;
	// A reset restores the configured mode, not whatever the last program left.
	t.feed( "\033[?2027l\033c\033[?2027$p" );
	EXPECT_STDSTREQ( "\033[?2027;1$y", t.input->mWrites );
	t.input->mWrites.clear();

	// Turning the setting off applies to the current mode and to resets.
	t.term->setGraphemeClusteringEnabled( false );
	t.feed( "\033[?2027$p\033[?2027h\033c\033[?2027$p" );
	EXPECT_STDSTREQ( "\033[?2027;2$y\033[?2027;2$y", t.input->mWrites );
	t.feed( "\033[2J\033[H\xF0\x9F\x87\xA6\xF0\x9F\x87\xB7" );
	EXPECT_TRUE( t.text( 0 ) == U"\U0001F1E6" );
	EXPECT_TRUE( t.text( 1 ) == U"\U0001F1F7" );

	// Turned back on, a flag is one wide cluster.
	t.term->setGraphemeClusteringEnabled( true );
	t.feed( "\033[2J\033[H\xF0\x9F\x87\xA6\xF0\x9F\x87\xB7" );
	EXPECT_TRUE( t.text( 0 ) == U"\U0001F1E6\U0001F1F7" );
	EXPECT_TRUE( ( t.cell( 0 ).mode & ATTR_WIDE ) != 0 );
}

UTEST( eterm, clusters_are_reclaimed_and_published_in_snapshots ) {
	ClusterTerminal t;
	t.feed( "e\xCC\x81" );
	EXPECT_TRUE( t.term->hasClusters() );
	t.feed( "\033c" );
	EXPECT_FALSE( t.term->hasClusters() );

	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "o\xCC\x88";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	auto snapshot = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return !snapshot.cells.empty() && isGlyphCluster( snapshot.cells[0] );
	} );
	ASSERT_TRUE( snapshot != nullptr );
	const auto* cluster = snapshot->findCluster( glyphClusterId( snapshot->cells[0] ) );
	ASSERT_TRUE( cluster != nullptr );
	EXPECT_TRUE( *cluster == U"ö" );
	EXPECT_EQ( static_cast<Rune>( 'o' ), snapshot->glyphBaseCodepoint( snapshot->cells[0] ) );
}

UTEST( eterm, rep_ignores_negative_counts_and_defaults_zero ) {
	auto pty = std::make_unique<MockPty>();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->write( "A\033[-1bB\033[0bC", 13 );
	term->update();
	const std::string expected = "ABBC ";
	for ( size_t x = 0; x < expected.size(); ++x )
		EXPECT_EQ( static_cast<Rune>( expected[x] ), display->mCells[x].u );
}

UTEST( eterm, csi_numbers_parse_like_strtol_for_this_platforms_long ) {
	auto pty = std::make_unique<MockPty>();
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	// Values around 9 digits (32-bit long, as on Windows) and 18 digits (64-bit long), where the
	// hand-written parser hands over to strtol(). CHA moves to the parsed column, clamped.
	for ( const char* number :
		  { "7", "999999999", "1000000000", "9999999999", "4294967296", "4294967297",
			"999999999999999999", "1000000000000000000", "9999999999999999999",
			"0000000000000000000000005", "99999999999999999999999999" } ) {
		long value = std::strtol( number, nullptr, 10 );
		if ( value == LONG_MAX || value == LONG_MIN )
			value = -1;
		int argument = static_cast<int>( value );
		if ( argument == 0 )
			argument = 1;
		const int expectedColumn = std::clamp( argument - 1, 0, 79 );
		const std::string sequence = std::string( "\033[2J\033[H\033[" ) + number + "GX";
		term->write( sequence.data(), sequence.size() );
		term->update();
		int column = -1;
		for ( int x = 0; x < 80; ++x )
			if ( display->mCells[x].u == 'X' )
				column = x;
		EXPECT_EQ( expectedColumn, column );
	}
}

UTEST( eterm, synchronized_updates_publish_only_complete_frames ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	display->mDrawEnds = 0;
	const char partialFrame[] = "\033[?2026h\033[2Jpartial";
	term->write( partialFrame, sizeof( partialFrame ) - 1 );
	term->update();

	EXPECT_EQ( 0, display->mDrawEnds );

	const char completeFrame[] = "\033[Hcomplete\033[?2026l";
	term->write( completeFrame, sizeof( completeFrame ) - 1 );
	term->update();

	EXPECT_TRUE( display->mDrawEnds > 0 );
	term->selstart( 0, 0, 0 );
	term->selextend( 7, 0, SEL_REGULAR, false );
	EXPECT_STDSTREQ( "complete", term->getSelection() );
}

UTEST( eterm, synchronized_frame_is_published_before_next_frame_in_same_pty_read ) {
	auto pty = std::make_unique<MockPty>();
	auto* source = pty.get();
	pty->mLoopWrites = false;
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	term->update();
	display->mDrawEnds = 0;
	// The second frame starts in the same read that finishes the first. Only A is complete.
	source->mBuffer += "\033[?1049h\033[?2026h\033[HA\033[?2026l\033[?2026h\033[HB";
	term->update();
	EXPECT_TRUE( display->mDrawEnds > 0 );
	EXPECT_EQ( static_cast<Rune>( 'A' ), display->mCells[0].u );

	// A fragmented end marker still publishes B before parsing the following partial frame.
	source->mBuffer += "\033[?20";
	term->update();
	EXPECT_EQ( static_cast<Rune>( 'A' ), display->mCells[0].u );
	source->mBuffer += "26l\033[?2026h\033[HC";
	term->update();
	EXPECT_EQ( static_cast<Rune>( 'B' ), display->mCells[0].u );

	// Buffered bytes must be drained without waiting for another PTY write, including UTF-8.
	source->mBuffer += "\033[?2026l\033[?2026h\033[H\xC3";
	term->update();
	EXPECT_EQ( static_cast<Rune>( 'C' ), display->mCells[0].u );
	source->mBuffer += "\xA9\033[?2026l";
	term->update();
	EXPECT_EQ( static_cast<Rune>( 0xE9 ), display->mCells[0].u );
}

UTEST( eterm, pty_parsing_does_not_publish_temporary_bottom_viewport ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	for ( int line = 0; line < 40; ++line ) {
		const std::string output = "history " + std::to_string( line ) + "\r\n";
		term->write( output.data(), output.size() );
		term->update();
	}

	TerminalArg scroll( 5 );
	term->kscrollup( &scroll );
	ASSERT_EQ( 5, term->scrollPos() );
	display->mPublishedScrollPositions.clear();

	const char synchronizedOutput[] =
		"\033[?2026hnew output\r\n\033[?2026l\033[?2026hmore output\r\n\033[?2026l";
	term->write( synchronizedOutput, sizeof( synchronizedOutput ) - 1 );
	term->update();

	ASSERT_TRUE( display->mPublishedScrollPositions.size() >= 2 );
	for ( int scrollPosition : display->mPublishedScrollPositions )
		EXPECT_TRUE( scrollPosition > 0 );
	EXPECT_EQ( 6, display->mPublishedScrollPositions.front() );
	EXPECT_EQ( 7, display->mPublishedScrollPositions.back() );
}

UTEST( eterm, sgr_colon_subparameters_preserve_groups_and_optional_color_space ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	const char sequence[] = "\033[58:2::255:192:185;59;1;38:2::12:34:56;48:5:42mX";
	term->write( sequence, sizeof( sequence ) - 1 );
	term->update();

	EXPECT_TRUE( display->mFirstGlyph.mode & ATTR_BOLD );
	EXPECT_EQ( 0x010C2238u, display->mFirstGlyph.fg );
	EXPECT_EQ( 42u, display->mFirstGlyph.bg );
}

UTEST( eterm, invalid_indexed_color_keeps_the_previous_color ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	const char sequence[] = "\033[31mA\033[38;5;283mB";
	term->write( sequence, sizeof( sequence ) - 1 );
	term->update();

	EXPECT_EQ( 1u, display->mFirstGlyph.fg );
	EXPECT_EQ( 1u, display->mSecondGlyph.fg );
}

struct EraseFixture {
	EraseFixture() {
		auto pty = std::make_unique<MockPty>();
		mock = pty.get();
		mock->mLoopWrites = false;
		display = std::make_shared<MockDisplay>();
		term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display,
										 100 );
	}

	void feed( const std::string& text ) {
		mock->mBuffer += text;
		term->update();
	}

	/** Whether every cell shown equals the blank of a cleared default-colored screen. */
	bool screenIsBlank() const {
		const TerminalGlyph blank = display->mCells.front();
		if ( blank.u != ' ' )
			return false;
		for ( const auto& cell : display->mCells ) {
			if ( std::memcmp( &cell, &blank, sizeof( blank ) ) != 0 )
				return false;
		}
		return true;
	}

	MockPty* mock{ nullptr };
	std::shared_ptr<MockDisplay> display;
	std::shared_ptr<TerminalEmulator> term;
};

UTEST( eterm, erasing_again_clears_whatever_wrote_to_a_blank_row ) {
	const std::vector<std::string> writers = {
		"\033[5;1Htext",
		"\033[5;1H\xe7\x95\x8c",
		"\033]8;;https://e.com/\033\\\033[5;1Hx\033]8;;\033\\",
		std::string( 200, 'x' ),
		"\033#8",
		"\033[5;1Hx\033[24;1H\n\n\n",
		"\033[5;1Hx\033[3;1H\033[2L",
		"\033[5;1Hx\033[3;1H\033[2M",
		"\033[5;1Hx\033[2S",
		"\033[5;1Hx\033[2T",
		"\033[5;1Hx\033[1;1H\033M",
		"\033[5;1Hx\033[5;1H\033[3@",
		"\033[5;3Hxy\033[5;1H\033[1P",
		"\033[3;6r\033[5;1Hx\033[6;1H\n\n\033[r",
		"\033[?1049h\033[2J\033[5;1Hx\033[?1049l\033[5;1Hy",
		"\033[?47h\033[5;1Hx\033[?47l\033[6;1Hy",
	};
	for ( const auto& writer : writers ) {
		// A separate draw keeps marks across drawing; one update leaves mAllDirty set by the
		// scroll in front, which must not let later scrolls skip clearing the moved rows' marks.
		for ( const bool drawBetween : { false, true } ) {
			EraseFixture fixture;
			const std::string scrolls = std::string( 30, '\n' ) + "\033[2J";
			if ( drawBetween ) {
				fixture.feed( scrolls );
				fixture.feed( writer );
				fixture.feed( "\033[2J" );
			} else {
				fixture.feed( scrolls + writer + "\033[2J" );
			}
			EXPECT_TRUE( fixture.screenIsBlank() );
		}
	}
}

UTEST( eterm, erasing_in_another_color_writes_the_new_blank ) {
	EraseFixture fixture;
	fixture.feed( "\033[2J" );
	const TerminalGlyph blank = fixture.display->mCells.front();

	fixture.feed( "\033[41m\033[2J" );
	EXPECT_TRUE( fixture.display->mCells.front().bg != blank.bg );
	EXPECT_TRUE( fixture.display->mCells.back().bg != blank.bg );
	fixture.feed( "\033[2J" );
	EXPECT_TRUE( fixture.display->mCells.back().bg != blank.bg );

	fixture.feed( "\033[0m\033[2J" );
	EXPECT_TRUE( fixture.screenIsBlank() );
	EXPECT_EQ( blank.bg, fixture.display->mCells.front().bg );

	// Part of a row in another color leaves that row unmarked and the rest of the screen marked.
	fixture.feed( "\033[42m\033[5;10H\033[K\033[0m" );
	const int drawn = fixture.display->mDrawLines;
	fixture.feed( "\033[2J" );
	EXPECT_EQ( drawn + 1, fixture.display->mDrawLines );
	EXPECT_TRUE( fixture.screenIsBlank() );
}

UTEST( eterm, erasing_blank_rows_does_not_redraw_them ) {
	EraseFixture fixture;
	fixture.feed( "\033[2J" );
	const int drawn = fixture.display->mDrawLines;
	EXPECT_TRUE( drawn > 0 );

	fixture.feed( "\033[2J\033[5;10H\033[K\033[1K\033[2K\033[J\033[1J\033[3X" );
	EXPECT_EQ( drawn, fixture.display->mDrawLines );

	fixture.feed( "\033[5;1Hx" );
	const int written = fixture.display->mDrawLines;
	EXPECT_EQ( drawn + 1, written );
	fixture.feed( "\033[2J" );
	EXPECT_EQ( written + 1, fixture.display->mDrawLines );
	EXPECT_TRUE( fixture.screenIsBlank() );
}

UTEST( eterm, erasing_a_blank_row_still_clears_a_selection_on_it ) {
	EraseFixture fixture;
	fixture.feed( "\033[2J" );
	fixture.term->selstart( 0, 4, 0 );
	fixture.term->selextend( 5, 4, 1, 0 );
	ASSERT_TRUE( fixture.term->hasSelection() );
	fixture.feed( "\033[2J" );
	EXPECT_FALSE( fixture.term->hasSelection() );
}

UTEST( eterm, erasing_after_a_resize_clears_rows_written_since ) {
	EraseFixture fixture;
	fixture.feed( "\033[2J" );
	fixture.term->resize( 60, 30 );
	fixture.feed( "\033[28;1Htext" );
	fixture.feed( "\033[2J" );
	EXPECT_TRUE( fixture.screenIsBlank() );
}

UTEST( eterm, osc_palette_queries_return_each_requested_color ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]4;0;?;1;?\a";
	pty->mLoopWrites = false;
	MockPty* ptyPtr = pty.get();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();

	EXPECT_STDSTREQ( "\033]4;0;rgb:0101/0202/0303\a\033]4;1;rgb:0404/0505/0606\a",
					 ptyPtr->mWrites );
}

UTEST( eterm, osc_color_resets_reach_palette_and_dynamic_defaults ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "\033]104;1;2\a\033]110\a\033]111\a\033]112\a\033]104\a";
	pty->mLoopWrites = false;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();

	ASSERT_EQ( static_cast<size_t>( 5 ), display->mResetColorIndices.size() );
	EXPECT_EQ( 1u, display->mResetColorIndices[0] );
	EXPECT_EQ( 2u, display->mResetColorIndices[1] );
	EXPECT_EQ( 258u, display->mResetColorIndices[2] );
	EXPECT_EQ( 259u, display->mResetColorIndices[3] );
	EXPECT_EQ( 256u, display->mResetColorIndices[4] );
	EXPECT_EQ( 2, display->mResetColorsCount );
}

UTEST( eterm, selection_redraw_while_idle ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "ABC", 3 );
	term->update();
	display->mDrawLines = 0;

	term->selstart( 0, 0, 0 );
	term->selextend( 2, 0, 1, 0 );
	term->update();

	EXPECT_TRUE( display->mDrawLines > 0 );
}

UTEST( eterm, saturated_read_defers_only_intermediate_draw ) {
	for ( bool slowFirstRead : { false, true } ) {
		auto pty = std::make_unique<MockPty>();
		pty->mMaxRead = 1;
		MockPty* ptyPtr = pty.get();
		auto process = std::make_unique<MockProcess>();
		auto display = std::make_shared<MockDisplay>();
		auto term =
			TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

		// Isolate read-budget deferral from the independent periodic presentation deadline.
		term->setPresentationInterval( Seconds( 60 ) );
		if ( slowFirstRead ) {
			term->setDataCb( [firstRead = true]( const char*, size_t ) mutable {
				if ( firstRead ) {
					firstRead = false;
					// Force the time budget to expire before the 1024-read limit.
					Sys::sleep( Milliseconds( 5 ) );
				}
			} );
		}

		std::string output( 1024, 'A' );
		term->write( output.data(), output.size() );
		display->mDrawLines = 0;

		EXPECT_FALSE( term->update() );
		EXPECT_EQ( 0, display->mDrawLines );

		// A time-limited slice can leave input for later updates. Even the update that drains
		// it returns false so the producer gets a scheduling opportunity before the idle probe.
		bool idle = false;
		for ( size_t attempts = 0; !idle && attempts <= output.size(); ++attempts )
			idle = term->update();
		EXPECT_TRUE( idle );
		EXPECT_EQ( output.size(), ptyPtr->mBytesRead.load() );
		EXPECT_TRUE( display->mDrawLines > 0 );
	}
}

UTEST( eterm, sustained_saturated_reads_present_periodically ) {
	auto pty = std::make_unique<MockPty>();
	pty->mMaxRead = 1;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->update();
	display->mDrawLines = 0;
	std::string output( 1024 * 1024, 'A' );
	term->write( output.data(), output.size() );

	const auto deadline = MonotonicClock::now() + Milliseconds( 100 );
	while ( display->mDrawLines == 0 && MonotonicClock::now() < deadline )
		term->update();
	EXPECT_TRUE( display->mDrawLines > 0 );
}

UTEST( eterm, process_exit_drains_buffered_pty_output ) {
	auto pty = std::make_unique<MockPty>();
	pty->mMaxRead = 1;
	auto process = std::make_unique<MockProcess>();
	process->mExited = true;
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	size_t bytesRead = 0;
	term->setDataCb( [&bytesRead]( const char*, size_t size ) { bytesRead += size; } );
	std::string output( 3 * 1024, 'A' );
	term->write( output.data(), output.size() );
	display->mDrawLines = 0;

	EXPECT_FALSE( term->update() );
	// A slice ends at either 1024 reads or the 4 ms deadline. Slower hosts can reach
	// the time limit first; complete draining below must still preserve every byte.
	EXPECT_GT( bytesRead, static_cast<size_t>( 0 ) );
	EXPECT_LE( bytesRead, static_cast<size_t>( 1024 ) );
	while ( !term->update() ) {
	}

	EXPECT_EQ( output.size(), bytesRead );
	EXPECT_TRUE( display->mDrawLines > 0 );
}

UTEST( eterm, repeated_deferred_scrolls_redraw_every_row ) {
	auto pty = std::make_unique<MockPty>();
	MockPty* mockPty = pty.get();
	pty->mMaxRead = 1;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Consume the initial full redraw so this burst starts with clean dirty flags.
	term->update();
	display->mDrawLines = 0;

	for ( int line = 0; line < 200; ++line )
		mockPty->mBuffer += "scrolling line " + std::to_string( line ) + "\r\n";

	EXPECT_FALSE( term->update() );
	EXPECT_EQ( 0, display->mDrawLines );
	while ( !term->update() ) {
	}
	EXPECT_TRUE( display->mDrawLines >= 24 );
	EXPECT_EQ( 0, display->mDrawLines % 24 );
}

UTEST( eterm, ascii_overwrite_clears_wide_glyph_state ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "\xF0\x9F\x9A\x80\rA", 6 );
	term->update();

	EXPECT_EQ( 0u, display->mFirstMode & ATTR_WIDE );
	EXPECT_EQ( 0u, display->mSecondMode & ATTR_WDUMMY );

	// The last cell in a batch can be the first half of a wide glyph; its other half lies
	// outside the overwritten range and still needs to be repaired.
	const std::string_view rightEdge = "\r\033[3C\xF0\x9F\x9A\x80\rABCD";
	term->write( rightEdge.data(), rightEdge.size() );
	term->update();
	EXPECT_EQ( 0u, display->mCells[4].mode & ATTR_WDUMMY );
	EXPECT_EQ( static_cast<Rune>( ' ' ), display->mCells[4].u );

	// Starting on a wide glyph's second half must also clear the first half outside the batch.
	const std::string_view leftEdge = "\r\xF0\x9F\x9A\x80\033[2GABCD";
	term->write( leftEdge.data(), leftEdge.size() );
	term->update();
	EXPECT_EQ( 0u, display->mCells[0].mode & ATTR_WIDE );
	EXPECT_EQ( static_cast<Rune>( ' ' ), display->mCells[0].u );
}

UTEST( eterm, ascii_respects_vt100_graphics_charset ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "\033(0q", 4 );
	term->update();
	term->selstart( 0, 0, 0 );
	term->selextend( 0, 0, 1, 0 );

	EXPECT_STDSTREQ( "─", term->getSelection() );
}

UTEST( eterm, selection_reflow ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// 80x24. Write 80 'A's then 80 'B's.
	std::string row0( 80, 'A' );
	std::string row1( 80, 'B' );
	term->write( row0.c_str(), row0.size() );
	term->write( row1.c_str(), row1.size() );
	term->write( " ", 1 ); // Trigger wrap on row 1 to move cursor to row 2 and preserve row 0 wrap
	term->update();

	// Selection from index 70 of row 0 to index 10 of row 1.
	term->selstart( 70, 0, 0 );
	term->selextend( 10, 1, 1, 0 );

	// ATTR_WRAP is set on row 0, so no newline should be added between A and B.
	std::string expected = std::string( 10, 'A' ) + std::string( 11, 'B' );
	std::string sel = term->getSelection();
	EXPECT_STDSTREQ( expected, sel );

	// Resize to 40 columns
	term->resize( 40, 24 );

	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( expected, term->getSelection() );
}

UTEST( eterm, selection_reflow_history ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Fill history with unique lines, each 40 chars to ensure they fit in 80.
	for ( int i = 0; i < 40; ++i ) {
		std::string line = "H" + std::to_string( i ) + " " + std::string( 30, 'x' ) + "\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}

	// 40 lines total. 24 on screen. 16 in history.
	// Let's select Line 30 (which is on screen)
	// Row 0 is Line 16. Row 14 is Line 30.
	term->selstart( 0, 14, 0 );
	term->selextend( 1, 14, 1, 0 );

	std::string sel = term->getSelection();
	EXPECT_FALSE( sel.empty() );

	term->resize( 40, 24 );

	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( sel, term->getSelection() );
}

UTEST( eterm, selection_rectangular ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Line 1: ABCDEFG\r\n", 17 );
	term->write( "Line 2: HIJKLMN\r\n", 17 );
	term->write( "Line 3: OPQRSTU\r\n", 17 );
	term->update();

	// Select "ABC", "HIJ", "OPQ" area
	// "Line 1: " is 8 chars. A is at col 8.
	term->selstart( 8, 0, 0 );
	term->selextend( 10, 2, 2, 0 ); // Type 2 = SEL_RECTANGULAR

	std::string sel = term->getSelection();
	EXPECT_STDSTREQ( "ABC\nHIJ\nOPQ", sel );
}

UTEST( eterm, selection_reverse ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Line 1\r\nLine 2\r\nLine 3", 22 );
	term->update();

	// Select from Line 3 to Line 1
	term->selstart( 5, 2, 0 );
	term->selextend( 0, 0, 1, 0 );

	EXPECT_STDSTREQ( "Line 1\nLine 2\nLine 3", term->getSelection() );
}

UTEST( eterm, selection_wrap ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Terminal is 80x24.
	std::string longLine( 80, 'A' );
	longLine += "BBBB";
	term->write( longLine.c_str(), longLine.size() );
	term->update();

	// Selection should not have a newline at the wrap point
	term->selstart( 78, 0, 0 );
	term->selextend( 2, 1, 1, 0 );

	std::string sel = term->getSelection();
	EXPECT_STDSTREQ( "AABBB", sel );
}

UTEST( eterm, selection_snap_word ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Hello World Test", 16 );
	term->update();

	// Snap to "World"
	// World starts at index 6
	term->selstart( 7, 0, 1 ); // Type 1 = SNAP_WORD
	term->selextend( 7, 0, 1, 0 );

	EXPECT_STDSTREQ( "World", term->getSelection() );
}

UTEST( eterm, selection_snap_line ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Line 1\r\nLine 2\r\nLine 3", 22 );
	term->update();

	// Snap to Line 2
	term->selstart( 2, 1, 2 ); // Type 2 = SNAP_LINE
	term->selextend( 2, 1, 1, 0 );

	EXPECT_STDSTREQ( "Line 2\n", term->getSelection() );
}

UTEST( eterm, selection_alt_screen ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Main Screen", 11 );
	term->update();

	// Switch to alt screen and reset cursor position to (0,0)
	term->write( "\033[?1049h\033[H", 11 );
	term->update();

	term->write( "Alt Screen", 10 );
	term->update();

	term->selstart( 0, 0, 0 );
	term->selextend( 2, 0, 1, 0 );
	EXPECT_STDSTREQ( "Alt", term->getSelection() );

	// Switch back to main
	term->write( "\033[?1049l", 8 );
	term->update();

	// Selection should be cleared or at least not "Alt"
	EXPECT_FALSE( term->hasSelection() );
}

UTEST( eterm, selection_scrolling ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Target Line\r\n", 13 );
	term->update();

	// Select "Target"
	term->selstart( 0, 0, 0 );
	term->selextend( 5, 0, 1, 0 );
	EXPECT_STDSTREQ( "Target", term->getSelection() );

	// Push it into history by writing 30 lines
	for ( int i = 0; i < 30; ++i ) {
		term->write( "New Line\r\n", 10 );
	}
	term->update();

	// Selection should have moved with the text
	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( "Target", term->getSelection() );
}

UTEST( eterm, selection_tabs ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Default tab stop is 4
	term->write( "A\tB", 3 );
	term->update();

	// Select A[tab]B
	// A is at 0, tab is at 1,2,3, B is at 4
	term->selstart( 0, 0, 0 );
	term->selextend( 4, 0, 1, 0 );

	std::string sel = term->getSelection();
	EXPECT_STDSTREQ( "A   B", sel );
}

UTEST( eterm, selection_unicode ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Write some UTF-8 text: "Héllo Wörld"
	// é is C3 A9, ö is C3 B6
	term->write( "H\xC3\xA9llo W\xC3\xB6rld", 13 );
	term->update();

	term->selstart( 0, 0, 0 );
	term->selextend( 10, 0, 1, 0 ); // Select "Héllo Wörld"

	EXPECT_STDSTREQ( "Héllo Wörld", term->getSelection() );
}

UTEST( eterm, selection_wide_chars ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Unicode Emoji is often wide (2 columns)
	// Rocket 🚀 is F0 9F 9A 80
	term->write( "A\xF0\x9F\x9A\x80Z", 6 );
	term->update();

	// A is at 0, 🚀 is at 1-2, Z is at 3
	term->selstart( 0, 0, 0 );
	term->selextend( 3, 0, 1, 0 );

	EXPECT_STDSTREQ( "A🚀Z", term->getSelection() );

	// Test selection starting/ending in the middle of a wide char
	term->selstart( 1, 0, 0 );	   // Start at first half of rocket
	term->selextend( 2, 0, 1, 0 ); // End at second half
	EXPECT_STDSTREQ( "🚀", term->getSelection() );

	term->selstart( 1, 0, 0 );
	term->selextend( 1, 0, 1, 0 );
	EXPECT_STDSTREQ( "🚀", term->getSelection() );
}

UTEST( eterm, selection_reflow_extreme ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Initial 80x24. Write a long line.
	std::string text = "A VERY LONG LINE THAT WILL BE REFLOWED TO A NARROW TERMINAL";
	term->write( text.c_str(), text.size() );
	term->update();

	// Select "REFLOWED"
	// text[30] to text[37]
	term->selstart( 30, 0, 0 );
	term->selextend( 37, 0, 1, 0 );
	EXPECT_STDSTREQ( "REFLOWED", term->getSelection() );

	// Shrink to 5 columns
	term->resize( 5, 24 );

	// REFLOWED should still be selected
	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( "REFLOWED", term->getSelection() );

	// Expand back to 80 columns
	term->resize( 80, 24 );
	EXPECT_STDSTREQ( "REFLOWED", term->getSelection() );
}

UTEST( eterm, selection_clear_screen ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->write( "Test text", 9 );
	term->update();

	term->selstart( 0, 0, 0 );
	term->selextend( 3, 0, 1, 0 );
	EXPECT_TRUE( term->hasSelection() );

	// CSI 2 J - Clear Screen
	term->write( "\033[2J", 4 );
	term->update();

	EXPECT_FALSE( term->hasSelection() );
}

UTEST( eterm, selection_scroll_region ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Initial 80x24. Fill with some text.
	for ( int i = 0; i < 10; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
	}
	term->update();

	// Select "Line 5" at Row 5.
	term->selstart( 0, 5, 0 );
	term->selextend( 5, 5, 1, 0 );
	EXPECT_STDSTREQ( "Line 5", term->getSelection() );

	// Set scrolling region: 3rd row to 8th row. (1-indexed CSI r)
	term->write( "\033[3;8r", 6 );
	// Move cursor to 8th row (bottom of scroll region)
	term->write( "\033[8;1H", 6 );
	// Write 2 more lines to push Row 5 up by 2 within the region.
	term->write( "Push 1\nPush 2\n", 14 );
	term->update();

	// Line 5 was at Row 5. Within [3,8], it should move to Row 3.
	// However, if it moves out of the region or something weird happens?
	// Let's check where it is.
	// Actually, tscrollup(top, n, copyhist) is used.
	// In our case top=2, bot=7. n=2.
	// Row 5 should move to 5-2 = 3.
	EXPECT_STDSTREQ( "Line 5", term->getSelection() );
}

UTEST( eterm, selection_trailing_spaces ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Terminal is 80 columns.
	// Write "Hello   " (3 spaces) then newline.
	term->write( "Hello   \r\nWorld", 15 );
	term->update();

	// Select both lines.
	term->selstart( 0, 0, 0 );
	term->selextend( 4, 1, 1, 0 ); // "Hello" to "World"

	// Trailing spaces on the first line should be stripped because it's not wrapped.
	EXPECT_STDSTREQ( "Hello\nWorld", term->getSelection() );

	// Now test with WRAPPED line.
	// Row 1 has "World" (5 chars).
	// Write 73 'A's and 2 spaces to reach 80 chars.
	std::string fill( 73, 'A' );
	term->write( fill.c_str(), fill.size() );
	term->write( "  ", 2 ); // Row 1 is now 80 chars: "World" + fill + "  "
	term->write( "BB", 2 ); // This forces a wrap. Row 2 will be "BB".
	term->update();

	// Select Row 1 and Row 2.
	// Row 1 starts at Col 0, Row 1. Row 2 starts at Col 0, Row 2.
	term->selstart( 0, 1, 0 );
	term->selextend( 1, 2, 1, 0 ); // From "World" to "BB"

	// The spaces at the end of Row 1 should be preserved because it wrapped.
	// "World" + fill + "  " + "BB"
	std::string expected = "World" + fill + "  BB";
	EXPECT_STDSTREQ( expected, term->getSelection() );
}

UTEST( eterm, selection_word_snap_unicode ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Write "Héllo-Wörld"
	// Word delimiters are only space ' ' and null 0 in current implementation.
	// So "Héllo-Wörld" should be one word.
	term->write( "H\xC3\xA9llo-W\xC3\xB6rld", 14 );
	term->update();

	// Snap to word starting at "ll"
	term->selstart( 2, 0, 1 ); // Index 2 is 'l'
	term->selextend( 2, 0, 1, 0 );

	EXPECT_STDSTREQ( "Héllo-Wörld", term->getSelection() );

	// Write "Test Wörld"
	term->write( "\r\nTest W\xC3\xB6rld", 13 );
	term->update();

	// Snap to "Wörld"
	term->selstart( 6, 1, 1 ); // index 6 is 'W'
	term->selextend( 6, 1, 1, 0 );
	EXPECT_STDSTREQ( "Wörld", term->getSelection() );
}

UTEST( eterm, selection_history_screen_boundary ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->resize( 80, 5 ); // 5 rows terminal

	// Write 5 lines.
	for ( int i = 0; i < 5; ++i ) {
		std::string line = "Line" + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
	}
	term->update();

	// Now screen has Row 0 empty, Row 1 empty... Row 4 empty?
	// Let's check. 5 rows: 0, 1, 2, 3, 4.
	// Line0\r\n -> cursor at Row 1.
	// Line1\r\n -> cursor at Row 2.
	// Line2\r\n -> cursor at Row 3.
	// Line3\r\n -> cursor at Row 4.
	// Line4\r\n -> cursor at Row 5 -> scroll up.
	// Row 0 has Line1, Row 1 has Line2, Row 2 has Line3, Row 3 has Line4.
	// Row 4 is empty. History has Line0.

	// Let's select Line1 (Row 0) to Line4 (Row 3).
	term->selstart( 0, 0, 0 );
	term->selextend( 4, 3, 1, 0 );
	EXPECT_TRUE( term->hasSelection() );

	// Scroll down 2 more lines.
	term->write( "New1\r\nNew2\r\n", 12 );
	term->update();

	// Selection should have moved to history.
	// Line1 was at Row 0, moved up by 2 -> Row -2.
	// Line4 was at Row 3, moved up by 2 -> Row 1.
	EXPECT_TRUE( term->hasSelection() );
	std::string sel = term->getSelection();
	EXPECT_TRUE( sel.find( "Line1" ) != std::string::npos );
	EXPECT_TRUE( sel.find( "Line4" ) != std::string::npos );
}

UTEST( eterm, selection_basic_history ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	term->resize( 80, 2 ); // 2 rows terminal: Row 0 and Row 1.

	term->write( "Line0\r\n", 7 );
	term->write( "Line1\r\n", 7 );
	term->write( "Line2", 5 );
	term->update();

	// Line0 is at Row -1 (history)
	// Line1 is at Row 0 (screen)
	// Line2 is at Row 1 (screen)

	// Select Line0 (history) and Line1 (screen).
	term->selstart( 0, -1, 0 );
	term->selextend( 4, 0, 1, 0 );

	EXPECT_TRUE( term->hasSelection() );
	std::string sel = term->getSelection();
	EXPECT_TRUE( sel.find( "Line0" ) != std::string::npos );
	EXPECT_TRUE( sel.find( "Line1" ) != std::string::npos );
	EXPECT_TRUE( sel.find( "Line2" ) == std::string::npos );
}

UTEST( eterm, selection_rectangular_reflow ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Initial 80x24.
	term->write( "ABCDE\r\n", 7 );
	term->write( "FGHIJ\r\n", 7 );
	term->update();

	// Select BC and GH (Rectangular)
	// BC is at (1,0) to (2,0)
	// GH is at (1,1) to (2,1)
	term->selstart( 1, 0, 0 );
	term->selextend( 2, 1, 2, 0 ); // type 2 = Rectangular

	EXPECT_STDSTREQ( "BC\nGH", term->getSelection() );

	// Resize to 5 columns.
	term->resize( 5, 24 );

	// Rectangular selections should be preserved.
	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( "BC\nGH", term->getSelection() );
}

UTEST( eterm, selection_rectangular_resize_no_reflow ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Initial 80x24.
	term->write( "ABCDE\r\n", 7 );
	term->write( "FGHIJ\r\n", 7 );
	term->update();

	// Select BC and GH (Rectangular)
	term->selstart( 1, 0, 0 );
	term->selextend( 2, 1, 2, 0 ); // type 2 = Rectangular

	EXPECT_STDSTREQ( "BC\nGH", term->getSelection() );

	// Resize to 90 columns (wider, no reflow needed)
	term->resize( 90, 24 );

	// It should still be selected
	EXPECT_TRUE( term->hasSelection() );
	EXPECT_STDSTREQ( "BC\nGH", term->getSelection() );
}

UTEST( eterm, scroll_position_after_resize ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Initial 80x24. Fill history with enough lines to allow scrolling.
	for ( int i = 0; i < 40; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}

	// Scroll up by 5 lines.
	TerminalArg arg;
	arg.i = 5;
	term->kscrollup( &arg );

	int expected_scroll = term->scrollPos();
	EXPECT_EQ( 5, expected_scroll );

	// Resize to something wider, meaning no reflow height change.
	term->resize( 90, 24 );

	// Scroll position should be preserved.
	EXPECT_EQ( 5, term->scrollPos() );
}

UTEST( eterm, scroll_position_after_ttyread ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	// Initial 80x24. Fill history with enough lines to allow scrolling.
	for ( int i = 0; i < 40; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}

	// Check initial state
	EXPECT_EQ( 0, term->scrollPos() );

	// Scroll up by 5 lines.
	TerminalArg arg;
	arg.i = 5;
	term->kscrollup( &arg );
	EXPECT_EQ( 5, term->scrollPos() );

	// Write a carriage return and new line, which should add to history and push screen up.
	term->write( "New output\r\n", 12 );
	term->update();

	// The scroll position should be updated to maintain the viewport, so it should be 6.
	EXPECT_EQ( 6, term->scrollPos() );

	// Let's verify that the history content hasn't been corrupted.
	// If mTerm.scr was > 0 during twrite, and it wasn't handled correctly,
	// "New output" might have overwritten a history line instead of the screen bottom.

	// We added 40 lines (Line 0 to Line 39). Plus "New output". Total 41 lines.
	// Screen holds 24 lines.
	// Line 39 is on row 22. Row 23 is empty.
	// We scroll up 5 lines. So we are looking at 5 lines back.
	// Visual row 23 was "Line 35".
	// After adding "New output\r\n", 1 line is pushed to history.
	// The scroll position increases to 6, maintaining the viewport.
	// So visual row 23 should still be "Line 35".
	term->selstart( 0, 23, 0 );
	term->selextend( 6, 23, 1, 0 );
	EXPECT_STDSTREQ( "Line 35", term->getSelection() );

	// Scroll down to 0 to verify "New output" is indeed at the bottom.
	TerminalArg arg_down;
	arg_down.i = 6;
	term->kscrolldown( &arg_down );
	EXPECT_EQ( 0, term->scrollPos() );

	term->selstart( 0, 22, 0 ); // "New output" is at row 22 because of \r\n
	term->selextend( 9, 22, 1, 0 );
	EXPECT_STDSTREQ( "New output", term->getSelection() );
}

UTEST( eterm, ttyread_keeps_scrolled_selection_attached_to_text ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	for ( int i = 0; i < 40; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}

	TerminalArg scroll( 5 );
	term->kscrollup( &scroll );
	term->selstart( 0, 23, 0 );
	term->selextend( 6, 23, SEL_REGULAR, false );
	ASSERT_STDSTREQ( "Line 35", term->getSelection() );

	term->write( "New output\r\n", 12 );
	term->update();

	EXPECT_EQ( 6, term->scrollPos() );
	EXPECT_STDSTREQ( "Line 35", term->getSelection() );
}

UTEST( eterm, ttyread_restores_viewport_after_history_ring_wrap ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 4 );

	for ( int i = 0; i < 28; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}

	TerminalArg scroll( 2 );
	term->kscrollup( &scroll );
	ASSERT_EQ( 2, term->scrollPos() );

	// One PTY read pushes exactly histsize rows, wrapping histi back to its original index.
	// The viewport must still account for all four pushed rows and clamp to the oldest history.
	const char burst[] = "Burst 0\r\nBurst 1\r\nBurst 2\r\nBurst 3\r\n";
	term->write( burst, sizeof( burst ) - 1 );
	term->update();
	EXPECT_EQ( 4, term->scrollPos() );

	TerminalArg bottom( INT_MAX );
	term->kscrolldown( &bottom );
	term->selstart( 0, 22, 0 );
	term->selextend( 6, 22, SEL_REGULAR, false );
	EXPECT_STDSTREQ( "Burst 3", term->getSelection() );
}

UTEST( eterm, absolute_scrolling_keeps_selection_attached_to_text ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );

	for ( int i = 0; i < 40; ++i ) {
		std::string line = "Line " + std::to_string( i ) + "\r\n";
		term->write( line.c_str(), line.size() );
		term->update();
	}

	TerminalArg scroll( 5 );
	term->kscrollto( &scroll );
	term->selstart( 0, 23, 0 );
	term->selextend( 6, 23, SEL_REGULAR, false );
	ASSERT_STDSTREQ( "Line 35", term->getSelection() );

	scroll.i = 10;
	term->kscrollto( &scroll );
	EXPECT_STDSTREQ( "Line 35", term->getSelection() );

	scroll.i = 2;
	term->kscrollto( &scroll );
	EXPECT_STDSTREQ( "Line 35", term->getSelection() );
}

UTEST( eterm, history_corruption_on_resize ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 1000 );

	std::vector<std::string> expected_lines;

	// Initial 80x24. Fill history with enough lines to allow scrolling.
	for ( int i = 0; i < 500; ++i ) {
		std::string line = "Line " + std::to_string( i );
		expected_lines.push_back( line );
		std::string write_str = line + "\r\n";
		term->write( write_str.c_str(), write_str.size() );
		term->update();
	}

	// Check initial state
	EXPECT_EQ( 0, term->scrollPos() );

	// Scroll up to center. (500 lines total. 24 on screen. history is 476. scroll 250)
	TerminalArg arg;
	arg.i = 250;
	term->kscrollup( &arg );
	EXPECT_EQ( 250, term->scrollPos() );

	// Expand the terminal quite a bit (from 24 rows to 50 rows)
	term->resize( 80, 50 );

	// Let's verify EVERY SINGLE LINE in the buffer.
	arg.i = 1000;
	term->kscrolldown( &arg ); // Scroll to bottom
	EXPECT_EQ( 0, term->scrollPos() );

	int history_len = term->scrollSize();
	int screen_len = term->rowCount();
	int total_len = history_len + screen_len;

	int start_idx = 500 - total_len;
	if ( start_idx < 0 )
		start_idx = 0; // If some lines are empty

	for ( int y = 0; y < total_len; ++y ) {
		int expected_idx = start_idx + y;
		if ( expected_idx >= 500 )
			continue; // Don't check empty lines at the very bottom

		term->selstart( 0, y - history_len, 0 );
		term->selextend( 80, y - history_len, 1, 0 ); // Need to select entire row up to length

		std::string sel = term->getSelection();
		// Remove trailing newlines/spaces
		while ( !sel.empty() &&
				( sel.back() == '\n' || sel.back() == '\r' || sel.back() == ' ' ) ) {
			sel.pop_back();
		}

		EXPECT_STDSTREQ( expected_lines[expected_idx], sel );
	}
}

UTEST( eterm, repeated_resize_keeps_screen_row_ownership ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 1000 );

	term->resize( 151, 50 );
	for ( int line = 0; line < 200; ++line ) {
		const std::string text = "terminal output " + std::to_string( line ) + "\r\n";
		term->write( text.c_str(), text.size() );
		term->update();
	}
	for ( int iteration = 0; iteration < 100; ++iteration ) {
		term->resize( 151, 52 );
		term->resize( 151, 50 );
	}
	const Vector2i finalSize = term->getSize();
	EXPECT_EQ( 151, finalSize.x );
	EXPECT_EQ( 50, finalSize.y );
	EXPECT_TRUE( term->scrollSize() > 0 );
}

UTEST( eterm, history_capacity_tracks_narrow_and_wide_resize ) {
	auto pty = std::make_unique<MockPty>();
	pty->mCols = 151;
	pty->mRows = 50;
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 10 );

	for ( int line = 0; line < 100; ++line ) {
		const std::string text = "short " + std::to_string( line ) + "\r\n";
		term->write( text.c_str(), text.size() );
		term->update();
	}
	EXPECT_TRUE( term->scrollSize() > 0 );

	term->resize( 80, 50 );
	term->resize( 151, 50 );
	const Vector2i finalSize = term->getSize();
	EXPECT_EQ( 151, finalSize.x );
	EXPECT_EQ( 50, finalSize.y );
}

UTEST( eterm_search, logical_lines_options_and_cell_mapping ) {
	TerminalGlyph first[] = { { 'H' }, { 'e' }, { 'l' }, { 'l' }, { 'o', ATTR_WRAP } };
	TerminalGlyph second[] = { { 'W' }, { 'o' }, { 'r' }, { 'l' }, { 'd' } };
	TerminalGlyph wide[] = { { 0x754C, ATTR_WIDE }, { 0, ATTR_WDUMMY }, { '!' } };
	std::vector<TerminalSearchRowView> rows{
		{ first, TerminalBufferSource::MainHistory, -1, 5, 5, true },
		{ second, TerminalBufferSource::MainScreen, 0, 5, 5, false },
		{ wide, TerminalBufferSource::MainScreen, 1, 3, 3, false },
	};
	TerminalSearch search;
	EXPECT_TRUE( search.search( rows, { "o", 0, true, false } ).empty() );

	auto matches = search.search( rows, { "lowo", 1, false, false } );
	ASSERT_EQ( static_cast<size_t>( 1 ), matches.size() );
	EXPECT_EQ( static_cast<Int64>( -1 ), matches[0].start.row );
	EXPECT_EQ( 3, matches[0].start.column );
	EXPECT_EQ( static_cast<Int64>( 0 ), matches[0].end.row );
	EXPECT_EQ( 1, matches[0].end.column );

	EXPECT_TRUE( search.search( rows, { "hello", 2, true, true } ).empty() );
	EXPECT_EQ( static_cast<size_t>( 1 ),
			   search.search( rows, { "HELLOWORLD", 3, false, true } ).size() );

	String unicodeQuery;
	unicodeQuery += static_cast<String::StringBaseType>( 0x754C );
	unicodeQuery += '!';
	matches = search.search( rows, { unicodeQuery, 4, true, false } );
	ASSERT_EQ( static_cast<size_t>( 1 ), matches.size() );
	EXPECT_EQ( 0, matches[0].start.column );
	EXPECT_EQ( 2, matches[0].end.column );

	matches = search.search( rows, { "l+oW.rld", 5, true, false, TerminalSearchType::RegEx } );
	ASSERT_EQ( static_cast<size_t>( 1 ), matches.size() );
	EXPECT_EQ( 2, matches[0].start.column );
	EXPECT_EQ( static_cast<Int64>( 0 ), matches[0].end.row );
	EXPECT_EQ( 4, matches[0].end.column );

	matches = search.search( rows, { "界!", 6, true, false, TerminalSearchType::RegEx } );
	ASSERT_EQ( static_cast<size_t>( 1 ), matches.size() );
	EXPECT_EQ( 0, matches[0].start.column );
	EXPECT_EQ( 2, matches[0].end.column );

	matches = search.search( rows, { "[Ww]%a+d", 7, true, false, TerminalSearchType::LuaPattern } );
	ASSERT_EQ( static_cast<size_t>( 1 ), matches.size() );
	EXPECT_EQ( 0, matches[0].start.column );
	EXPECT_EQ( 4, matches[0].end.column );

	EXPECT_TRUE(
		search.search( rows, { "[", 8, true, false, TerminalSearchType::RegEx } ).empty() );
	EXPECT_EQ( static_cast<size_t>( 1 ),
			   search.search( rows, { "helloworld", 9, false, false, TerminalSearchType::RegEx } )
				   .size() );
}

UTEST( eterm_search, emulator_history_navigation_and_clear ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	auto display = std::make_shared<MockDisplay>();
	auto term = TerminalEmulator::create( std::move( pty ), std::move( process ), display, 100 );
	ASSERT_TRUE( term != nullptr );

	for ( int line = 0; line < 40; ++line ) {
		const std::string text = "line " + std::to_string( line ) + " needle\r\n";
		term->write( text.data(), text.size() );
		term->update();
	}
	term->setSearchQuery( { "n", 41, true, false } );
	EXPECT_TRUE( term->getSearchMatches().empty() );
	EXPECT_EQ( -1, term->getCurrentSearchMatch() );
	EXPECT_EQ( static_cast<Uint64>( 41 ), term->getSearchRequestId() );

	term->setSearchQuery( { "needle", 42, true, true } );
	ASSERT_EQ( static_cast<size_t>( 40 ), term->getSearchMatches().size() );
	EXPECT_EQ( 0, term->getCurrentSearchMatch() );
	EXPECT_TRUE( term->scrollPos() > 0 );

	term->navigateSearch( -1 );
	EXPECT_EQ( 39, term->getCurrentSearchMatch() );
	EXPECT_EQ( 0, term->scrollPos() );
	term->navigateSearch( 1 );
	EXPECT_EQ( 0, term->getCurrentSearchMatch() );
	term->clearSearch();
	EXPECT_TRUE( term->getSearchMatches().empty() );
	EXPECT_EQ( -1, term->getCurrentSearchMatch() );
}

// Ghostty's link pattern tests (src/config/url.zig, MIT License, Copyright (c) 2024 Mitchell
// Hashimoto, Ghostty contributors).
UTEST( eterm, implicit_link_pattern_matches_ghostty_cases ) {
	const std::pair<std::string_view, std::string_view> cases[] = {
		{ "hello https://example.com world", "https://example.com" },
		{ "https://example.com/foo(bar) more", "https://example.com/foo(bar)" },
		{ "https://example.com/foo(bar)baz more", "https://example.com/foo(bar)baz" },
		{ "Link inside (https://example.com) parens", "https://example.com" },
		{ "Link period https://example.com. More text.", "https://example.com" },
		{ "Link trailing comma https://example.com, more text.", "https://example.com" },
		{ "Link in double quotes \"https://example.com\" and more", "https://example.com" },
		{ "Link in single quotes 'https://example.com' and more", "https://example.com" },
		{ "some file with https://google.com https://duckduckgo.com links.", "https://google.com" },
		{ "and links in it. links https://yahoo.com mailto:test@example.com ssh://1.2.3.4",
		  "https://yahoo.com" },
		{ "also match http://example.com non-secure links", "http://example.com" },
		{ "match tel://+12123456789 phone numbers", "tel://+12123456789" },
		{ "match with query url https://example.com?query=1&other=2 and more text.",
		  "https://example.com?query=1&other=2" },
		{ "url with dashes [mode 2027](https://github.com/contour-terminal/terminal-unicode-core) "
		  "for better unicode support",
		  "https://github.com/contour-terminal/terminal-unicode-core" },
		{ "dot.http://example.com", "http://example.com" },
		{ "weird characters https://example.com/~user/?query=1&other=2#hash and more",
		  "https://example.com/~user/?query=1&other=2#hash" },
		{ "square brackets https://example.com/[foo] and more", "https://example.com/[foo]" },
		{ "[13]:TooManyStatements: TempFile#assign_temp_file_to_entity has approx 7 statements "
		  "[https://example.com/docs/Too-Many-Statements.md]",
		  "https://example.com/docs/Too-Many-Statements.md" },
		{ "match ftp://example.com ftp links", "ftp://example.com" },
		{ "match file://example.com file links", "file://example.com" },
		{ "match ssh://example.com ssh links", "ssh://example.com" },
		{ "match git://example.com git links", "git://example.com" },
		{ "/tmp/test.txt http://www.google.com", "/tmp/test.txt" },
		{ "match tel:+18005551234 tel links", "tel:+18005551234" },
		{ "match magnet:?xt=urn:btih:1234567890 magnet links", "magnet:?xt=urn:btih:1234567890" },
		{ "match ipfs://QmSomeHashValue ipfs links", "ipfs://QmSomeHashValue" },
		{ "match ipns://QmSomeHashValue ipns links", "ipns://QmSomeHashValue" },
		{ "match gemini://example.com gemini links", "gemini://example.com" },
		{ "match gopher://example.com gopher links", "gopher://example.com" },
		{ "match news:comp.infosystems.www.servers.unix news links",
		  "news:comp.infosystems.www.servers.unix" },
		{ "/Users/ghostty.user/code/example.py", "/Users/ghostty.user/code/example.py" },
		{ "/Users/ghostty.user/code/../example.py", "/Users/ghostty.user/code/../example.py" },
		{ "/Users/ghostty.user/code/../example.py hello world",
		  "/Users/ghostty.user/code/../example.py" },
		{ "../example.py", "../example.py" },
		{ "../example.py ", "../example.py" },
		{ "first time ../example.py contributor ", "../example.py" },
		{ "[link](/home/user/ghostty.user/example)", "/home/user/ghostty.user/example" },
		{ "Serving HTTP on :: port 8000 (http://[::]:8000/)", "http://[::]:8000/" },
		{ "IPv6 address https://[2001:db8::1]:8080/path", "https://[2001:db8::1]:8080/path" },
		{ "IPv6 localhost http://[::1]:3000", "http://[::1]:3000" },
		{ "Complex IPv6 https://[2001:db8:85a3:8d3:1319:8a2e:370:7348]:443/",
		  "https://[2001:db8:85a3:8d3:1319:8a2e:370:7348]:443/" },
		{ "IPv6 with path https://[2001:db8::1]/path/to/resource",
		  "https://[2001:db8::1]/path/to/resource" },
		{ "IPv6 with query https://[2001:db8::1]:8080/api?param=value&other=123",
		  "https://[2001:db8::1]:8080/api?param=value&other=123" },
		{ "IPv6 compressed http://[2001:db8::]:80/", "http://[2001:db8::]:80/" },
		{ "IPv6 multiple zeros http://[2001:0:0:0:0:0:0:1]", "http://[2001:0:0:0:0:0:0:1]" },
		{ "IPv6 link-local https://[fe80::1234:5678:9abc]", "https://[fe80::1234:5678:9abc]" },
		{ "IPv6 multicast http://[ff02::1]/stream", "http://[ff02::1]/stream" },
		{ "IPv6 in markdown [link](http://[2001:db8::1]/docs)", "http://[2001:db8::1]/docs" },
		{ "./spaces-end.   ", "./spaces-end." },
		{ "./space middle", "./space middle" },
		{ "../test folder/file.txt", "../test folder/file.txt" },
		{ "/tmp/test folder/file.txt", "/tmp/test folder/file.txt" },
		{ "/tmp/test  folder/file.txt", "/tmp/test" },
		{ "diff --git a/src/font/shaper/harfbuzz.zig b/src/font/shaper/harfbuzz.zig",
		  "a/src/font/shaper/harfbuzz.zig" },
		{ "/tmp/foo /tmp/bar", "/tmp/foo" },
		{ "/tmp/foo.txt /tmp/bar.txt", "/tmp/foo.txt" },
		{ "src/config/url.zig", "src/config/url.zig" },
		{ "app/folder/file.rb:1", "app/folder/file.rb:1" },
		{ "modified:   src/config/url.zig", "src/config/url.zig" },
		{ "lib/ghostty/terminal.zig:42:10", "lib/ghostty/terminal.zig:42:10" },
		{ "some-pkg/src/file.txt more text", "some-pkg/src/file.txt" },
		{ "src/foo.c,baz.txt", "src/foo.c" },
		{ "~/foo/bar.txt", "~/foo/bar.txt" },
		{ "open ~/Documents/notes.md please", "~/Documents/notes.md" },
		{ "~/.config/ghostty/config", "~/.config/ghostty/config" },
		{ "directory: ~/src/ghostty-org/ghostty", "~/src/ghostty-org/ghostty" },
		{ "$HOME/src/config/url.zig", "$HOME/src/config/url.zig" },
		{ "project dir: $PWD/src/ghostty/main.zig", "$PWD/src/ghostty/main.zig" },
		{ "foo/$BAR/baz", "foo/$BAR/baz" },
		{ ".foo/bar/$VAR", ".foo/bar/$VAR" },
		{ ".config/ghostty/config", ".config/ghostty/config" },
		{ "loaded from .local/share/ghostty/state.db now", ".local/share/ghostty/state.db" },
		{ "../some/where", "../some/where" },
		{ "  - shared/src/foo/SomeItem.m:12, shared/src/", "shared/src/foo/SomeItem.m:12" },
		{ "foo.local/share", "foo.local/share" },
		{ "2024/report.txt", "2024/report.txt" },
		{ "./foo bar,baz", "./foo bar" },
		{ "/tmp/foo bar,baz", "/tmp/foo bar" },
		{ "./.config/ghostty: Needs upstream (main)", "./.config/ghostty" },
		{ "./Downloads: Operation not permitted", "./Downloads" },
	};
	for ( const auto& [input, expect] : cases ) {
		const auto at = input.find( expect );
		ASSERT_NE( std::string_view::npos, at );
		// The link is found from any byte inside it.
		for ( size_t offset = at; offset < at + expect.size(); ++offset ) {
			const auto match = TerminalLinks::findAt( input, offset );
			ASSERT_TRUE_MSG( match.has_value(), std::string( input ).c_str() );
			EXPECT_STDSTREQ_MSG(
				std::string( expect ),
				std::string( input.substr( match->start, match->end - match->start ) ),
				std::string( input ).c_str() );
		}
	}
	const std::string_view noMatches[] = {
		"input/output",	   "foo/bar",		  "$10/bar",	  "$10/$20",	"$10/bar.txt",
		"foo/bar,baz.txt", "foo$BAR/baz.txt", "foo~/bar.txt", "// foo bar", "//foo",
	};
	for ( const auto& input : noMatches )
		for ( size_t offset = 0; offset < input.size(); ++offset )
			EXPECT_FALSE_MSG( TerminalLinks::findAt( input, offset ).has_value(),
							  std::string( input ).c_str() );
}

UTEST( eterm, implicit_links_resolve_urls_and_existing_paths ) {
	std::string root = Sys::getTempPath() + "eterm-links-" + std::to_string( Sys::getProcessID() );
	FileSystem::dirAddSlashAtEnd( root );
	ASSERT_TRUE( FileSystem::makeDir( root + "dir with space", true ) );
	ASSERT_TRUE( FileSystem::fileWrite( root + "dir with space/main.cpp", std::string( "x" ) ) );
	std::string path;
	EXPECT_STDSTREQ( "https://example.com/x",
					 TerminalLinks::resolve( "https://example.com/x", root, &path ) );
	EXPECT_TRUE( path.empty() );
	// Relative paths resolve against the directory; a trailing location is dropped.
	std::string location;
	const auto uri =
		TerminalLinks::resolve( "dir with space/main.cpp:12:3", root, &path, &location );
	EXPECT_STDSTREQ( ":12:3", location );
	EXPECT_STDSTREQ( root + "dir with space/main.cpp", path );
	EXPECT_TRUE( String::startsWith( uri, "file://" ) );
	EXPECT_NE( std::string::npos, uri.find( "dir%20with%20space/main.cpp" ) );
	EXPECT_TRUE( TerminalLinks::resolve( "./dir with space", root ).size() > 0 );
	EXPECT_TRUE( TerminalLinks::resolve( "dir with space/missing.cpp", root ).empty() );
	EXPECT_TRUE( TerminalLinks::resolve( "dir with space/main.cpp", "" ).empty() );
	// A leading variable expands; an unset one does not resolve.
	Sys::setEnv( "ETERM_LINK_TEST_ROOT", root.c_str() );
	EXPECT_STDSTREQ(
		TerminalLinks::resolve( root + "dir with space/main.cpp", "" ),
		TerminalLinks::resolve( "$ETERM_LINK_TEST_ROOT/dir with space/main.cpp", "" ) );
	EXPECT_TRUE( TerminalLinks::resolve( "$ETERM_LINK_TEST_UNSET/x.cpp", root ).empty() );
	// Prose adds a sentence period after a path; the pattern includes it in the match.
	ASSERT_TRUE( FileSystem::makeDir( root + "scratchpad", true ) );
	for ( const auto* name : { "review_brief.md", "branch_description.md" } ) {
		const std::string relative = std::string( "scratchpad/" ) + name;
		ASSERT_TRUE( FileSystem::fileWrite( root + relative, std::string( "x" ) ) );
		// Windows can resolve a trailing period as an alias for the undotted file.
		const std::string expectedPath =
			root + relative + ( FileSystem::fileExists( root + relative + "." ) ? "." : "" );
		const auto expected = TerminalLinks::resolve( expectedPath, root );
		for ( const auto& link : { relative + ".", root + relative + "." } ) {
			const std::string text = "Everything is in place: " + link;
			const auto match = TerminalLinks::findAt( text, text.size() - 2 );
			ASSERT_TRUE( match.has_value() );
			EXPECT_STDSTREQ( expected,
							 TerminalLinks::resolve( std::string_view( text ).substr(
														 match->start, match->end - match->start ),
													 root, &path ) );
			EXPECT_STDSTREQ( expectedPath, path );
		}
		EXPECT_STDSTREQ( TerminalLinks::resolve( relative, root ),
						 TerminalLinks::resolve( relative + ":12:3.", root, &path, &location ) );
		EXPECT_STDSTREQ( root + relative, path );
		EXPECT_STDSTREQ( ":12:3", location );
		TerminalLinks::resolve( relative, root, &path, &location );
		EXPECT_TRUE( location.empty() );
	}
	EXPECT_TRUE( TerminalLinks::resolve( "dir with space/missing.md.", root ).empty() );
#if EE_PLATFORM != EE_PLATFORM_WIN
	// Unix filenames can really end in a dot: prefer the complete path when both exist.
	ASSERT_TRUE( FileSystem::fileWrite( root + "dir with space/main.cpp.", std::string( "x" ) ) );
	EXPECT_FALSE( TerminalLinks::resolve( "dir with space/main.cpp.", root, &path ).empty() );
	EXPECT_STDSTREQ( root + "dir with space/main.cpp.", path );
#endif
	// Without the trailing slash, which Haiku refuses to remove; failing cleanup is not a failure.
	FileSystem::dirRemoveSlashAtEnd( root );
	std::error_code removeError;
	std::filesystem::remove_all( root, removeError );
}

UTEST( eterm_display, implicit_links_are_detected_across_wrapped_rows ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm implicit links", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	std::string root =
		Sys::getTempPath() + "eterm-links-display-" + std::to_string( Sys::getProcessID() );
	FileSystem::dirAddSlashAtEnd( root );
	ASSERT_TRUE( FileSystem::makeDir( root + "src", true ) );
	ASSERT_TRUE( FileSystem::fileWrite( root + "src/main.cpp", std::string( "x" ) ) );
	std::string rootUri = root;
	String::replaceAll( rootUri, "\\", "/" );
	if ( rootUri.front() != '/' )
		rootUri = "/" + rootUri;

	auto pty = std::make_unique<MockPty>();
	// The shell reports its directory; the second path wraps onto the next row.
	pty->mBuffer = "\033]7;file://localhost" + rootUri + "\aat src/main.cpp:12 and " +
				   "https://example.com/x src/missing.cpp\r\n" + std::string( 76, 'x' ) +
				   " src/main.cpp";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return !snapshot.currentWorkingDirectory.empty() &&
							snapshot.cells.size() > 2 * 80 + 8 &&
							snapshot.cells[2 * 80 + 8].u == 'p';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const auto at = [&]( int column, int row ) {
		return Vector2i( 110 + column * cell.getWidth() + cell.getWidth() / 2,
						 110 + row * cell.getHeight() + cell.getHeight() / 2 );
	};

	const auto file = display.getLinkAt( at( 5, 0 ) );
	ASSERT_TRUE( file.has_value() );
	EXPECT_TRUE( file->detected );
	EXPECT_STDSTREQ( root + "src/main.cpp", file->address );
	EXPECT_STDSTREQ( ":12", file->location );
	EXPECT_TRUE( String::startsWith( file->uri, "file://" ) );
	const auto url = display.getLinkAt( at( 25, 0 ) );
	ASSERT_TRUE( url.has_value() );
	EXPECT_STDSTREQ( "https://example.com/x", url->uri );
	EXPECT_FALSE( display.getLinkAt( at( 0, 0 ) ).has_value() );
	EXPECT_FALSE( display.getLinkAt( at( 45, 0 ) ).has_value() ); // missing.cpp does not exist

	// Both halves of the wrapped path are the same link, hovered or not.
	for ( const auto& point : { at( 78, 1 ), at( 5, 2 ) } ) {
		const auto wrapped = display.getLinkAt( point );
		ASSERT_TRUE( wrapped.has_value() );
		EXPECT_STDSTREQ( root + "src/main.cpp", wrapped->address );
		display.updateHyperlinkHover( point, true );
		EXPECT_TRUE( display.getHoveredHyperlink() == root + "src/main.cpp" );
	}
	display.updateHyperlinkHover( at( 70, 1 ), true );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );

	display.updateHyperlinkHover( at( 5, 0 ), true );
	display.setLinkDetectionEnabled( false );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );
	EXPECT_FALSE( display.getLinkAt( at( 5, 0 ) ).has_value() );

	// Without the trailing slash, which Haiku refuses to remove; failing cleanup is not a failure.
	FileSystem::dirRemoveSlashAtEnd( root );
	std::error_code removeError;
	std::filesystem::remove_all( root, removeError );
}

UTEST( eterm_display, implicit_links_are_detected_across_hard_wrapped_rows ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm hard wrapped links", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	std::string root =
		Sys::getTempPath() + "eterm-links-hard-" + std::to_string( Sys::getProcessID() );
	FileSystem::dirAddSlashAtEnd( root );
	const std::string name = "docs/eepp_ui_qt-gtk_gap_roadmap.md";
	const std::string longName = "docs/" + std::string( 100, 'n' ) + ".md";
	ASSERT_TRUE( FileSystem::makeDir( root + "docs", true ) );
	ASSERT_TRUE( FileSystem::fileWrite( root + name, std::string( "x" ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( root + longName, std::string( "x" ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( root + "docs/list.md", std::string( "x" ) ) );
	std::string rootUri = root;
	String::replaceAll( rootUri, "\\", "/" );
	if ( rootUri.front() != '/' )
		rootUri = "/" + rootUri;

	auto pty = std::make_unique<MockPty>();
	const auto fill = []( size_t count ) { return std::string( count - 1, 'x' ) + " "; };
	pty->mBuffer = "\033]7;file://localhost" + rootUri + "\a" +
				   // Rows 0-1: the terminal wraps the path.
				   fill( 60 ) + name + "\r\n" +
				   // Rows 2-3: the application wraps it at the last column.
				   fill( 60 ) + name.substr( 0, 20 ) + "\r\n" + name.substr( 20 ) + " end\r\n" +
				   // Rows 4-5: it wraps short of the last column and indents the continuation.
				   fill( 58 ) + name.substr( 0, 20 ) + "\r\n  " + name.substr( 20 ) + " end\r\n" +
				   // Rows 6-8: a path over three rows, positioned with the cursor.
				   fill( 60 ) + longName.substr( 0, 18 ) + "\033[8;3H" + longName.substr( 18, 76 ) +
				   "\033[9;3H" + longName.substr( 94 ) + "\r\n" +
				   // Rows 9-10: a listing below a directory: the name would have fit after it.
				   "ls ./docs/\r\nlist.md\r\n" +
				   // Rows 11-12: prose that ends and starts at the wrap; both paths stand alone.
				   fill( 68 ) + "docs/list.md\r\ndocs/list.md\r\nZ";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() > 13 * 80 && snapshot.cells[13 * 80].u == 'Z';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const auto at = [&]( int column, int row ) {
		return Vector2i( 110 + column * cell.getWidth() + cell.getWidth() / 2,
						 110 + row * cell.getHeight() + cell.getHeight() / 2 );
	};
	const auto address = [&]( int column, int row ) {
		const auto link = display.getLinkAt( at( column, row ) );
		return link ? link->address : std::string();
	};

	for ( const auto& point : { Vector2i( 70, 0 ), Vector2i( 5, 1 ), Vector2i( 70, 2 ),
								Vector2i( 5, 3 ), Vector2i( 70, 4 ), Vector2i( 5, 5 ) } )
		EXPECT_STDSTREQ( root + name, address( point.x, point.y ) );
	for ( const auto& point : { Vector2i( 70, 6 ), Vector2i( 40, 7 ), Vector2i( 5, 8 ) } )
		EXPECT_STDSTREQ( root + longName, address( point.x, point.y ) );
	// The indentation and the text around the path are not part of the link.
	EXPECT_STDSTREQ( "", address( 0, 5 ) );
	EXPECT_STDSTREQ( "", address( 1, 7 ) );
	EXPECT_STDSTREQ( "", address( 16, 3 ) );
	EXPECT_STDSTREQ( "", address( 10, 2 ) );
	EXPECT_STDSTREQ( root + "./docs/", address( 5, 9 ) );
	EXPECT_STDSTREQ( "", address( 2, 10 ) );
	EXPECT_STDSTREQ( root + "docs/list.md", address( 70, 11 ) );
	EXPECT_STDSTREQ( root + "docs/list.md", address( 5, 12 ) );

	// Without the trailing slash, which Haiku refuses to remove; failing cleanup is not a failure.
	FileSystem::dirRemoveSlashAtEnd( root );
	std::error_code removeError;
	std::filesystem::remove_all( root, removeError );
}

UTEST( eterm_display, implicit_links_longer_than_the_match_window_are_rejected ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm long links", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	// Matching is bounded around the pointer; a link cut by that bound is not opened truncated.
	pty->mBuffer = "https://example.com/" + std::string( 1400, 'a' ) + " https://example.com/b";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() > 1441 && snapshot.cells[1441].u == 'b';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const auto at = [&]( int index ) {
		return Vector2i( 110 + ( index % 80 ) * cell.getWidth() + cell.getWidth() / 2,
						 110 + ( index / 80 ) * cell.getHeight() + cell.getHeight() / 2 );
	};
	EXPECT_FALSE( display.getLinkAt( at( 700 ) ).has_value() );
	display.updateHyperlinkHover( at( 700 ), true );
	EXPECT_TRUE( display.getHoveredHyperlink().empty() );
	const auto link = display.getLinkAt( at( 1435 ) );
	ASSERT_TRUE( link.has_value() );
	EXPECT_STDSTREQ( "https://example.com/b", link->uri );
}

UTEST( eterm, implicit_links_match_windows_drive_paths ) {
	const std::pair<std::string_view, std::string_view> cases[] = {
		{ "error at C:/Users/test/src/main.cpp:12", "C:/Users/test/src/main.cpp:12" },
		{ "D:\\src\\main.cpp:12: warning", "D:\\src\\main.cpp:12" },
		// Like Ghostty's /tmp/test folder/file.txt: an undotted first segment admits spaces.
		{ "run C:\\Program Files\\App\\app.exe", "C:\\Program Files\\App\\app.exe" },
		{ "(c:\\temp\\notes.txt)", "c:\\temp\\notes.txt" },
		{ "C:\\one.txt D:\\two.txt", "C:\\one.txt" },
	};
	for ( const auto& [input, expect] : cases ) {
		const auto at = input.find( expect );
		ASSERT_NE( std::string_view::npos, at );
		const auto match = TerminalLinks::findAt( input, at + 3 );
		ASSERT_TRUE_MSG( match.has_value(), std::string( input ).c_str() );
		EXPECT_STDSTREQ_MSG( std::string( expect ),
							 std::string( input.substr( match->start, match->end - match->start ) ),
							 std::string( input ).c_str() );
	}
	// A drive letter inside a word or a URL is not a drive.
	for ( std::string_view input : { "abc:/x.txt", "http://C:/x.txt" } )
		EXPECT_TRUE( !TerminalLinks::findAt( input, 1 ).has_value() ||
					 TerminalLinks::findAt( input, 1 )->start == 0 );
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string root = Sys::getTempPath() + "eterm-links-drive\\";
	ASSERT_TRUE( FileSystem::makeDir( root, true ) );
	ASSERT_TRUE( FileSystem::fileWrite( root + "main.cpp", std::string( "x" ) ) );
	std::string path;
	const auto uri = TerminalLinks::resolve( root + "main.cpp:12", "", &path );
	EXPECT_STDSTREQ( root + "main.cpp", path );
	EXPECT_TRUE( String::startsWith( uri, "file:///" ) && uri.find( '\\' ) == std::string::npos );
	// Without the trailing slash, which Haiku refuses to remove; failing cleanup is not a failure.
	FileSystem::dirRemoveSlashAtEnd( root );
	std::error_code removeError;
	std::filesystem::remove_all( root, removeError );
#endif
}

UTEST( eterm_display, implicit_links_skip_wide_wrap_padding_and_reject_cut_lines ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm link wrapping", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	// 界 does not fit in the last column, so it wraps and leaves that column blank.
	pty->mBuffer = std::string( 59, ' ' ) + "https://example.com/\xE7\x95\x8C/next";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() > 86 && snapshot.cells[80 + 6].u == 't';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const auto at = [&]( int column, int row ) {
		return Vector2i( 110 + column * cell.getWidth() + cell.getWidth() / 2,
						 110 + row * cell.getHeight() + cell.getHeight() / 2 );
	};
	for ( const auto& point : { at( 65, 0 ), at( 3, 1 ) } ) {
		const auto link = display.getLinkAt( point );
		ASSERT_TRUE( link.has_value() );
		EXPECT_STDSTREQ( "https://example.com/\xE7\x95\x8C/next", link->uri );
	}

	// Scrolled back one line, the URL's last row is below the viewport: no truncated link.
	session->writeRaw( "\033[2J\033[24;1H" + std::string( 60, ' ' ) + "https://example.com/" +
					   std::string( 70, 'a' ) );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() == 80 * 24 &&
							snapshot.cells[23 * 80 + 69].u == 'a';
				 } ) != nullptr );
	display.update( false );
	ASSERT_TRUE( display.getLinkAt( at( 70, 22 ) ).has_value() );
	session->scrollUp( 1 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.scrollPosition != 0;
				 } ) != nullptr );
	display.update( false );
	EXPECT_FALSE( display.getLinkAt( at( 70, 23 ) ).has_value() );
}

UTEST( eterm, implicit_links_match_unicode_words ) {
	// \w is Unicode-aware, as in Ghostty, so non-ASCII text does not end or hide a link.
	const std::pair<std::string_view, std::string_view> cases[] = {
		{ "see https://example.com/café now", "https://example.com/café" },
		{ "https://例子.测试/a", "https://例子.测试/a" },
		{ "edit src/日本語.cpp please", "src/日本語.cpp" },
		{ "open ~/Документы/заметки.md", "~/Документы/заметки.md" },
	};
	for ( const auto& [input, expect] : cases ) {
		const auto at = input.find( expect );
		ASSERT_NE( std::string_view::npos, at );
		const auto match = TerminalLinks::findAt( input, at + expect.size() - 1 );
		ASSERT_TRUE_MSG( match.has_value(), std::string( input ).c_str() );
		EXPECT_STDSTREQ_MSG( std::string( expect ),
							 std::string( input.substr( match->start, match->end - match->start ) ),
							 std::string( input ).c_str() );
	}
}

UTEST( eterm_display, implicit_links_keep_real_spaces_and_reject_trimmed_cuts ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm link cuts", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	// A real space in the last column separates the URL from the wide character after it.
	const std::string url = "https://example.com/" + std::string( 59, 'a' );
	pty->mBuffer = url + " \xE7\x95\x8C/next";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() > 86 && snapshot.cells[80 + 6].u == 't';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const auto at = [&]( int index ) {
		return Vector2i( 110 + ( index % 80 ) * cell.getWidth() + cell.getWidth() / 2,
						 110 + ( index / 80 ) * cell.getHeight() + cell.getHeight() / 2 );
	};
	const auto link = display.getLinkAt( at( 10 ) );
	ASSERT_TRUE( link.has_value() );
	EXPECT_STDSTREQ( url, link->uri );
	EXPECT_FALSE( display.getLinkAt( at( 80 + 3 ) ).has_value() );

	// A URL cut by the matching window or the viewport right after a dot, which the pattern trims,
	// is still cut.
	std::string dotted = "https://example.com/";
	while ( dotted.size() < 1500 )
		dotted += "a.";
	session->writeRaw( "\033[2J\033[H" + dotted );
	ASSERT_TRUE( waitForSnapshot( session, [&]( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() == 80 * 24 && snapshot.cells[1499].u == '.' &&
							snapshot.cells[0].u == 'h';
				 } ) != nullptr );
	display.update( false );
	for ( int index : { 5, 6 } )
		EXPECT_FALSE( display.getLinkAt( at( index ) ).has_value() );

	session->writeRaw( "\033[2J\033[24;1H" + std::string( 58, ' ' ) + "https://example.com/a.b" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() == 80 * 24 && snapshot.cells[23 * 80].u == 'b';
				 } ) != nullptr );
	display.update( false );
	ASSERT_TRUE( display.getLinkAt( at( 22 * 80 + 65 ) ).has_value() );
	session->scrollUp( 1 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.scrollPosition != 0;
				 } ) != nullptr );
	display.update( false );
	EXPECT_FALSE( display.getLinkAt( at( 23 * 80 + 65 ) ).has_value() );
}

UTEST( eterm_display, implicit_links_keep_skipped_text_and_reflowed_padding ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm link padding", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	auto pty = std::make_unique<MockPty>();
	// The cursor returns to the last column, which shows text, before a wide character wraps:
	// that text is not padding.
	const std::string url = "https://example.com/" + std::string( 59, 'a' ) + "b";
	pty->mBuffer = url + "\033[1;80H\xE7\x95\x8C/next";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.cells.size() > 86 && snapshot.cells[80 + 6].u == 't';
				 } ) != nullptr );
	SelectionTestDisplay display( app.getWindow(),
								  app.getUI()->getUIThemeManager()->getDefaultFont(), session );
	display.setPosition( { 100, 100 } );
	const auto cell = display.getCellPixelSize();
	const auto at = [&]( int column, int row ) {
		return Vector2i( 110 + column * cell.getWidth() + cell.getWidth() / 2,
						 110 + row * cell.getHeight() + cell.getHeight() / 2 );
	};
	auto link = display.getLinkAt( at( 10, 0 ) );
	ASSERT_TRUE( link.has_value() );
	EXPECT_STDSTREQ( url + "\xE7\x95\x8C/next", link->uri );

	// Padding scrolled into history disappears when the line is reflowed to a new width.
	session->writeRaw( "\033[2J\033[H" + std::string( 59, ' ' ) +
					   "https://example.com/\xE7\x95\x8C/next" + std::string( 30, '\n' ) );
	session->resize( 100, 24 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 100;
				 } ) != nullptr );
	session->scrollUp( 40 );
	auto scrolled = waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
		return snapshot.columns == 100 && snapshot.scrollPosition != 0;
	} );
	ASSERT_TRUE( scrolled != nullptr );
	display.update( false );
	int row = -1;
	for ( int y = 0; y < scrolled->rows && row < 0; ++y )
		if ( scrolled->cells[y * 100 + 59].u == 'h' && scrolled->cells[y * 100 + 60].u == 't' )
			row = y;
	ASSERT_GE( row, 0 );
	EXPECT_EQ( static_cast<Rune>( 0x754C ), scrolled->cells[row * 100 + 79].u );
	link = display.getLinkAt( at( 65, row ) );
	ASSERT_TRUE( link.has_value() );
	EXPECT_STDSTREQ( "https://example.com/\xE7\x95\x8C/next", link->uri );
}

UTEST( eterm, kitty_disambiguation_encodes_modified_enter_tab_and_backspace ) {
	// Ghostty's cases: with a modifier these keys are told apart (Shift+Enter inserts a newline in
	// line editors such as Claude Code's); unmodified they keep their legacy bytes.
	const auto encode = []( Keycode keycode, Scancode scancode, Uint32 modifiers,
							KittyKeyEventType type = KittyKeyEventType::Press, Uint32 flags = 1 ) {
		return KittyKeyboardEncoder::encode( { keycode, scancode, 0, modifiers, type }, flags );
	};
	EXPECT_STDSTREQ( "\033[13;2u", encode( KEY_RETURN, SCANCODE_RETURN, KEYMOD_LSHIFT ).bytes );
	EXPECT_STDSTREQ( "\033[9;2u", encode( KEY_TAB, SCANCODE_TAB, KEYMOD_LSHIFT ).bytes );
	EXPECT_STDSTREQ( "\033[127;2u",
					 encode( KEY_BACKSPACE, SCANCODE_BACKSPACE, KEYMOD_LSHIFT ).bytes );
	EXPECT_STDSTREQ( "\033[127;3u",
					 encode( KEY_BACKSPACE, SCANCODE_BACKSPACE, KEYMOD_LALT ).bytes );
	EXPECT_STDSTREQ( "\033[127;9u",
					 encode( KEY_BACKSPACE, SCANCODE_BACKSPACE, KEYMOD_LMETA ).bytes );
	for ( auto [keycode, scancode] :
		  { std::pair{ KEY_RETURN, SCANCODE_RETURN }, std::pair{ KEY_TAB, SCANCODE_TAB },
			std::pair{ KEY_BACKSPACE, SCANCODE_BACKSPACE } } ) {
		EXPECT_FALSE( encode( keycode, scancode, KEYMOD_NONE ).handled );
		EXPECT_FALSE( encode( keycode, scancode, KEYMOD_CAPS | KEYMOD_NUM ).handled );
		EXPECT_FALSE(
			encode( keycode, scancode, KEYMOD_LSHIFT, KittyKeyEventType::Release, 3 ).handled );
	}
}

UTEST( eterm, legacy_ctrl_backspace_sends_backspace_control ) {
	// As in xterm and Ghostty; it used to send nothing.
	const std::pair<Uint32, const char*> cases[] = {
		{ KEYMOD_NONE, "\177" },
		{ KEYMOD_LALT, "\033\177" },
		{ KEYMOD_LCTRL, "\010" },
		{ KEYMOD_RCTRL, "\010" },
		{ KEYMOD_LCTRL | KEYMOD_LSHIFT, "\010" },
		{ KEYMOD_LCTRL | KEYMOD_LALT, "\033\010" },
	};
	for ( const auto& [modifiers, expected] : cases ) {
		auto pty = std::make_unique<MockPty>();
		pty->mLoopWrites = false;
		MockPty* ptyPtr = pty.get();
		auto term = TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(),
											  std::make_shared<MockDisplay>(), 100 );
		term->update();
		term->keyEvent(
			{ KEY_BACKSPACE, SCANCODE_BACKSPACE, 0, modifiers, KittyKeyEventType::Press } );
		EXPECT_STDSTREQ( expected, ptyPtr->mWrites );
	}
}

UTEST( eterm, idle_wait_is_bounded_by_update_timers ) {
	auto term =
		TerminalEmulator::create( std::make_unique<MockPty>(), std::make_unique<MockProcess>(),
								  std::make_shared<MockDisplay>(), 100 );
	term->update();
	// Child exit is polled, so even a quiet terminal wakes at least four times a second.
	EXPECT_EQ( Milliseconds( 250 ).asMicroseconds(), term->getMaximumIdleWait().asMicroseconds() );
	// A deferred PTY resize is due 100 ms after it was requested.
	term->resize( 70, 20 );
	const Time wait = term->getMaximumIdleWait();
	EXPECT_TRUE( wait > Time::Zero && wait <= Milliseconds( 100 ) );
}

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
/* Runs @p script in the platform shell on a real PTY (ConPTY on Windows). */
static std::shared_ptr<TerminalSession> spawnShellSession( const std::string& script ) {
	ProcessFactory factory;
	std::unique_ptr<IPseudoTerminal> pty;
#if EE_PLATFORM == EE_PLATFORM_WIN
	// /k keeps cmd reading commands after the script; /c exits after it.
	const bool interactive = script.size() > 3 && script.compare( 0, 3, "/k " ) == 0;
	auto process = factory.createWithPseudoTerminal(
		"cmd.exe",
		{ "/d", "/q", interactive ? "/k" : "/c", interactive ? script.substr( 3 ) : script }, "",
		80, 24, pty, {} );
#else
	auto process =
		factory.createWithPseudoTerminal( "/bin/sh", { "-c", script }, "", 80, 24, pty, {} );
#endif
	if ( !process || !pty )
		return nullptr;
	return TerminalSession::create( std::move( pty ), std::move( process ), 100 );
}

static bool snapshotContains( const TerminalSnapshot& snapshot, std::string_view text ) {
	for ( int row = 0; row < snapshot.rows; ++row ) {
		std::string line;
		for ( int column = 0; column < snapshot.columns; ++column ) {
			const Rune u = snapshot.cells[row * snapshot.columns + column].u;
			line += u > 0 && u < 0x80 ? static_cast<char>( u ) : ' ';
		}
		if ( line.find( text ) != std::string::npos )
			return true;
	}
	return false;
}

UTEST( eterm_session, snapshots_reusing_cells_show_rows_changed_in_skipped_generations ) {
	auto session = TerminalSession::create( std::make_unique<MockPty>(),
											std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( session != nullptr );

	std::shared_ptr<const TerminalSnapshot> held;
	for ( int row = 0; row < 16; ++row ) {
		const std::string text = "row" + std::to_string( row );
		session->writeRaw( "\033[" + std::to_string( row + 1 ) + ";1H" + text );
		auto snapshot = waitForSnapshot( session, [&text]( const TerminalSnapshot& candidate ) {
			return snapshotContains( candidate, text );
		} );
		ASSERT_TRUE( snapshot != nullptr );
		for ( int previous = 0; previous < row; ++previous )
			EXPECT_TRUE( snapshotContains( *snapshot, "row" + std::to_string( previous ) ) );
		// Held snapshots keep their cells while the others are reused, in varying orders.
		if ( row % 3 == 0 )
			held = snapshot;
		ASSERT_TRUE( held != nullptr );
		EXPECT_TRUE( snapshotContains( *held, "row" + std::to_string( row - row % 3 ) ) );
		EXPECT_FALSE( snapshotContains( *held, "row" + std::to_string( row - row % 3 + 1 ) ) );
	}
}

UTEST( eterm_session, snapshots_reusing_cells_drop_search_highlights ) {
	auto session = TerminalSession::create( std::make_unique<MockPty>(),
											std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( session != nullptr );
	const auto highlighted = []( const TerminalSnapshot& snapshot ) {
		for ( const auto& glyph : snapshot.cells ) {
			if ( glyph.mode & ( ATTR_SEARCH_MATCH | ATTR_SEARCH_ACTIVE ) )
				return true;
		}
		return false;
	};

	session->writeRaw( "needle" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshotContains( snapshot, "needle" );
				 } ) != nullptr );
	session->setSearchQuery( { "needle", 1, true, false } );
	ASSERT_TRUE( waitForSnapshot( session, [&highlighted]( const TerminalSnapshot& snapshot ) {
					 return highlighted( snapshot );
				 } ) != nullptr );
	// Rewrites of another row publish without redrawing the highlighted one, cycling the buffers.
	for ( int step = 0; step < 8; ++step )
		session->writeRaw( "\033[5;1Hstep" + std::to_string( step ) );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshotContains( snapshot, "step7" );
				 } ) != nullptr );
	session->clearSearch();
	for ( int step = 0; step < 8; ++step ) {
		const std::string text = "next" + std::to_string( step );
		session->writeRaw( "\033[6;1H" + text );
		auto snapshot = waitForSnapshot( session, [&text]( const TerminalSnapshot& candidate ) {
			return candidate.searchMatchCount == 0 && snapshotContains( candidate, text );
		} );
		ASSERT_TRUE( snapshot != nullptr );
		EXPECT_FALSE( highlighted( *snapshot ) );
	}
}

UTEST( eterm_session, snapshots_do_not_reuse_cells_across_a_resize_of_equal_area ) {
	auto session = TerminalSession::create( std::make_unique<MockPty>(),
											std::make_unique<MockProcess>(), 100 );
	ASSERT_TRUE( session != nullptr );

	session->writeRaw( "\033[20;1Hbelow" );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshotContains( snapshot, "below" );
				 } ) != nullptr );
	session->resize( 24, 80, 240, 800 );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshot.columns == 24 && snapshot.rows == 80;
				 } ) != nullptr );
	session->writeRaw( "\033[H\033[2J\033[1;1Hfresh" );
	auto snapshot = waitForSnapshot( session, []( const TerminalSnapshot& candidate ) {
		return candidate.columns == 24 && snapshotContains( candidate, "fresh" );
	} );
	ASSERT_TRUE( snapshot != nullptr );
	EXPECT_FALSE( snapshotContains( *snapshot, "below" ) );
	for ( size_t cell = 0; cell < snapshot->cells.size(); ++cell ) {
		if ( cell >= 5 )
			EXPECT_TRUE( snapshot->cells[cell].u == 0 || snapshot->cells[cell].u == ' ' );
	}
}

UTEST( eterm_session, readiness_wait_wakes_for_commands_and_shutdown ) {
	// The worker sleeps in poll() on the PTY and a wakeup pipe; a command must interrupt that
	// wait well before the 250 ms timer bound.
#if EE_PLATFORM == EE_PLATFORM_WIN
	// An interactive cmd echoes each typed command and prints it again.
	auto session = spawnShellSession( "/k echo READY" );
#else
	auto session = spawnShellSession( "printf READY; exec cat" );
#endif
	ASSERT_TRUE( session != nullptr );
	// Starting the shell is not what this measures (cmd under Wine starts slowly).
	ASSERT_TRUE( waitForSnapshot(
					 session,
					 []( const TerminalSnapshot& snapshot ) {
						 return snapshotContains( snapshot, "READY" );
					 },
					 Milliseconds( 5000 ) ) != nullptr );
	// The shell's first command is not timed either: cmd under Wine runs it slowly.
#if EE_PLATFORM == EE_PLATFORM_WIN
	session->write( "echo WARM\r", true );
#else
	session->write( "WARM\n", true );
#endif
	ASSERT_TRUE(
		waitForSnapshot(
			session,
			[]( const TerminalSnapshot& snapshot ) { return snapshotContains( snapshot, "WARM" ); },
			Milliseconds( 5000 ) ) != nullptr );
	Sys::sleep( Milliseconds( 300 ) ); // Let the worker go idle.
	for ( int i = 0; i < 3; ++i ) {
		const std::string marker = "PING" + std::to_string( i );
		const auto start = MonotonicClock::now();
#if EE_PLATFORM == EE_PLATFORM_WIN
		session->write( "echo " + marker + "\r", true );
#else
		session->write( marker + "\n", true );
#endif
		ASSERT_TRUE( waitForSnapshot( session, [&marker]( const TerminalSnapshot& snapshot ) {
						 return snapshotContains( snapshot, marker );
					 } ) != nullptr );
		EXPECT_TRUE( MonotonicClock::now() - start < Milliseconds( 150 ) );
		Sys::sleep( Milliseconds( 300 ) );
	}
	const auto start = MonotonicClock::now();
	session->shutdown();
	EXPECT_TRUE( MonotonicClock::now() - start < Milliseconds( 150 ) );
}

#if EE_PLATFORM != EE_PLATFORM_WIN
UTEST( eterm, pty_descriptors_are_nonblocking_and_close_on_exec ) {
	// An AutoHandle once converted to int through bool, so these applied to stdout instead.
	const int stdoutFlags = fcntl( STDOUT_FILENO, F_GETFL );
	const int stdoutDescriptorFlags = fcntl( STDOUT_FILENO, F_GETFD );
	auto pty = PseudoTerminal::create( 80, 24 );
	ASSERT_TRUE( pty != nullptr );
	const int master = static_cast<int>( pty->getWaitHandle() );
	EXPECT_TRUE( ( fcntl( master, F_GETFL ) & O_NONBLOCK ) != 0 );
	EXPECT_TRUE( ( fcntl( master, F_GETFD ) & FD_CLOEXEC ) != 0 );
	EXPECT_EQ( stdoutFlags, fcntl( STDOUT_FILENO, F_GETFL ) );
	EXPECT_EQ( stdoutDescriptorFlags, fcntl( STDOUT_FILENO, F_GETFD ) );
}

UTEST( eterm, pending_pty_writes_preserve_order ) {
	auto pty = PseudoTerminal::create( 80, 24 );
	ASSERT_TRUE( pty != nullptr );
	ASSERT_TRUE( ( fcntl( static_cast<int>( pty->getWaitHandle() ), F_GETFL ) & O_NONBLOCK ) != 0 );
	const char* name = ptsname( static_cast<int>( pty->getWaitHandle() ) );
	ASSERT_TRUE( name != nullptr );
	AutoHandle slave( open( name, O_RDWR | O_NOCTTY | O_NONBLOCK ) );
	ASSERT_TRUE( static_cast<bool>( slave ) );
	struct termios settings;
	ASSERT_EQ( 0, tcgetattr( slave.handle(), &settings ) );
	cfmakeraw( &settings );
	ASSERT_EQ( 0, tcsetattr( slave.handle(), TCSANOW, &settings ) );

	std::vector<char> chunk( 64 * 1024 );
	for ( size_t i = 0; i < chunk.size(); ++i )
		chunk[i] = static_cast<char>( i % 251 );
	constexpr size_t chunks = 16;
	for ( size_t i = 0; i < chunks; ++i )
		ASSERT_EQ( static_cast<int>( chunk.size() ), pty->write( chunk.data(), chunk.size() ) );
	EXPECT_TRUE( pty->hasPendingWrites() );

	// Read far less than we queued, forcing repeated partial writes and compaction.
	char received[8192];
	char output[64];
	size_t consumed = 0;
	bool ordered = true;
	const auto deadline = MonotonicClock::now() + Seconds( 5 );
	while ( consumed < chunk.size() * chunks && MonotonicClock::now() < deadline ) {
		const ssize_t count = ::read( slave.handle(), received, sizeof( received ) );
		if ( count > 0 ) {
			for ( ssize_t i = 0; i < count; ++i )
				ordered = ordered && received[i] == chunk[( consumed + i ) % chunk.size()];
			consumed += static_cast<size_t>( count );
		} else {
			ASSERT_TRUE( count < 0 && ( errno == EAGAIN || errno == EWOULDBLOCK ) );
			Sys::sleep( Milliseconds( 1 ) );
		}
		ASSERT_GE( pty->read( output, sizeof( output ) ), 0 );
	}
	EXPECT_TRUE( ordered );
	ASSERT_EQ( chunk.size() * chunks, consumed );
	EXPECT_FALSE( pty->hasPendingWrites() );
}

UTEST( eterm, pending_replies_have_a_budget_that_input_does_not_use ) {
	auto pty = PseudoTerminal::create( 80, 24 );
	ASSERT_TRUE( pty != nullptr );
	const char* name = ptsname( static_cast<int>( pty->getWaitHandle() ) );
	ASSERT_TRUE( name != nullptr );
	AutoHandle slave( open( name, O_RDWR | O_NOCTTY | O_NONBLOCK ) );
	ASSERT_TRUE( static_cast<bool>( slave ) );
	struct termios settings;
	ASSERT_EQ( 0, tcgetattr( slave.handle(), &settings ) );
	cfmakeraw( &settings );
	ASSERT_EQ( 0, tcsetattr( slave.handle(), TCSANOW, &settings ) );

	const size_t budget = PseudoTerminal::ReplyBudget;
	EXPECT_FALSE( pty->beginReply( budget + 1 ) );

	// Input beyond the budget queues, and leaves all of it to replies.
	const std::string input( budget + 1024 * 1024, 'i' );
	ASSERT_EQ( static_cast<int>( input.size() ), pty->write( input.data(), input.size() ) );
	ASSERT_TRUE( pty->beginReply( budget ) );
	const std::string reply( budget, 'r' );
	ASSERT_EQ( static_cast<int>( reply.size() ), pty->write( reply.data(), reply.size() ) );
	pty->endReply();

	EXPECT_FALSE( pty->beginReply( 1 ) );
	EXPECT_TRUE( pty->beginReply( 0 ) );
	pty->endReply();

	const auto drainTo = [&]( size_t target, size_t& received, bool& ordered ) {
		std::vector<char> buffer( 64 * 1024 );
		char output[64];
		const auto deadline = MonotonicClock::now() + Seconds( 5 );
		while ( received < target && MonotonicClock::now() < deadline ) {
			const ssize_t count =
				::read( slave.handle(), buffer.data(), eemin( buffer.size(), target - received ) );
			for ( ssize_t i = 0; i < count; ++i )
				ordered = ordered && buffer[i] == ( received + i < input.size() ? 'i' : 'r' );
			if ( count > 0 )
				received += static_cast<size_t>( count );
			pty->read( output, sizeof( output ) );
		}
	};
	size_t received = 0;
	bool ordered = true;

	// Delivering the input ahead of the replies frees nothing.
	drainTo( input.size(), received, ordered );
	ASSERT_EQ( input.size(), received );
	EXPECT_FALSE( pty->beginReply( budget / 2 ) );

	// The budget comes back as replies are delivered, including part of a queued run.
	drainTo( input.size() + budget / 2, received, ordered );
	ASSERT_EQ( input.size() + budget / 2, received );
	EXPECT_TRUE( pty->beginReply( budget / 2 ) );
	pty->endReply();
	EXPECT_FALSE( pty->beginReply( budget ) );

	drainTo( input.size() + budget, received, ordered );
	ASSERT_EQ( input.size() + budget, received );
	EXPECT_TRUE( ordered );
	EXPECT_FALSE( pty->hasPendingWrites() );
	EXPECT_TRUE( pty->beginReply( budget ) );
	pty->endReply();
}

UTEST( eterm, replies_over_budget_are_dropped_whole_and_input_is_not ) {
	auto pty = std::make_unique<MockPty>();
	auto* mock = pty.get();
	mock->mLoopWrites = false;
	mock->mAcceptReplies = false;
	auto display = std::make_shared<MockDisplay>();
	auto term =
		TerminalEmulator::create( std::move( pty ), std::make_unique<MockProcess>(), display, 100 );
	ASSERT_TRUE( term != nullptr );

	// Color queries echo-enable their reply: it is not mayEcho that makes them replies.
	const std::string queries =
		"\033[c\033[5n\033]4;0;?\a\033_Ga=q,i=31,f=32,s=1,v=1;AAAAAA==\033\\";
	mock->mBuffer += queries;
	term->update();
	EXPECT_EQ( 4, mock->mRefusedReplies );
	EXPECT_TRUE( mock->mWrites.empty() );

	term->ttywrite( "typed", 5, 0 );
	term->ttywrite( "keys", 4, 1 );
	EXPECT_STREQ( "typedkeys", mock->mWrites.c_str() );
	EXPECT_EQ( 4, mock->mRefusedReplies );

	mock->mAcceptReplies = true;
	mock->mWrites.clear();
	mock->mBuffer += queries;
	term->update();
	EXPECT_EQ( 4, mock->mRefusedReplies );
	EXPECT_EQ( 0, mock->mOpenReplies );
	EXPECT_TRUE( mock->mWrites.find( "\033[0n" ) != std::string::npos );
	EXPECT_TRUE( mock->mWrites.find( "\033]4;0;rgb:" ) != std::string::npos );
	EXPECT_TRUE( mock->mWrites.find( "\033_Gi=31;OK\033\\" ) != std::string::npos );
}

UTEST( eterm_session, large_paste_reaches_a_reading_child_intact ) {
	constexpr size_t size = 8 * 1024 * 1024;
	auto session = spawnShellSession( "stty raw -echo; printf READY; head -c " +
									  std::to_string( size ) + " | tail -c 9; sleep 2" );
	ASSERT_TRUE( session != nullptr );
	ASSERT_TRUE( waitForSnapshot( session, []( const TerminalSnapshot& snapshot ) {
					 return snapshotContains( snapshot, "READY" );
				 } ) != nullptr );
	std::string paste( size, 'x' );
	paste.replace( size - 9, 9, "LAST-BYTE" );
	session->writeRaw( std::move( paste ) );
	auto snapshot = waitForSnapshot(
		session,
		[]( const TerminalSnapshot& candidate ) {
			return snapshotContains( candidate, "LAST-BYTE" );
		},
		Milliseconds( 5000 ) );
	ASSERT_TRUE( snapshot != nullptr );
	EXPECT_FALSE( snapshot->processExited );
}

UTEST( eterm_session, reply_flood_past_the_budget_leaves_the_session_responsive ) {
	// About 4.8 MB of replies pile up behind a child that does not read until it has sent them.
	// It then drains what was kept and needs a new reply, which only arrives if replies resumed.
	auto session = spawnShellSession(
		"stty raw -echo; exec 3<&0; yes \"$(printf '\\033[5n')\" | head -c 6000000; "
		"printf FLOODED; cat <&3 >/dev/null & drain=$!; sleep 1; kill $drain; wait $drain; "
		"printf '\\033[5n'; head -c 4 >/dev/null; printf ALIVE; sleep 2" );
	ASSERT_TRUE( session != nullptr );
	auto snapshot = waitForSnapshot(
		session,
		[]( const TerminalSnapshot& candidate ) { return snapshotContains( candidate, "ALIVE" ); },
		Milliseconds( 10000 ) );
	ASSERT_TRUE( snapshot != nullptr );
	EXPECT_FALSE( snapshot->processExited );
}

UTEST( eterm_session, replies_to_a_child_that_never_reads_do_not_block_the_worker ) {
	// The child floods color queries and never reads the replies: they fill its input queue.
	auto session = spawnShellSession(
		"stty raw; i=0; while [ $i -lt 2000 ]; do printf '\\033]11;?\\033\\\\'; i=$((i+1)); done; "
		"printf DONE; sleep 2" );
	ASSERT_TRUE( session != nullptr );
	const bool finished =
		waitForSnapshot(
			session,
			[]( const TerminalSnapshot& snapshot ) { return snapshotContains( snapshot, "DONE" ); },
			Milliseconds( 5000 ) ) != nullptr;
	EXPECT_TRUE( finished );
	// A worker stuck in a write cannot be joined: leak it to fail instead of hanging the suite.
	if ( !finished )
		new std::shared_ptr<TerminalSession>( session );
}
#endif

UTEST( eterm_session, readiness_wait_keeps_output_buffered_at_hangup ) {
	// The child writes more than the PTY buffers and exits at once: the hangup arrives with
	// output still unread, all of which must be shown.
#if EE_PLATFORM == EE_PLATFORM_WIN
	auto session = spawnShellSession( "(for /L %i in (0,1,2999) do @echo line%i)& echo DONE" );
#else
	auto session = spawnShellSession(
		"i=0; while [ $i -lt 3000 ]; do echo line$i; i=$((i+1)); done; printf DONE" );
#endif
	ASSERT_TRUE( session != nullptr );
	auto snapshot = waitForSnapshot(
		session,
		[]( const TerminalSnapshot& snapshot ) {
			return snapshot.processExited && snapshotContains( snapshot, "DONE" );
		},
		Milliseconds( 5000 ) );
	ASSERT_TRUE( snapshot != nullptr );
	EXPECT_TRUE( snapshotContains( *snapshot, "line2999" ) );
}
#endif

UTEST( eterm, pty_output_queue_reclaims_consumed_bytes_under_sustained_output ) {
	// The ConPTY reader appends 64 KiB chunks while the worker reads less each time, so the queue
	// never empties: storage must stay bounded by the unread bytes, in order.
	PtyOutputQueue queue;
	std::vector<char> chunk( 64 * 1024 );
	std::vector<char> out( 48 * 1024 );
	Uint32 written = 0;
	Uint32 expected = 0;
	bool ordered = true;
	for ( int iteration = 0; iteration < 2000; ++iteration ) {
		for ( auto& byte : chunk )
			byte = static_cast<char>( written++ * 31 );
		queue.append( chunk.data(), chunk.size() );
		const size_t count = queue.read( out.data(), out.size() );
		for ( size_t i = 0; i < count; ++i )
			ordered = ordered && out[i] == static_cast<char>( expected++ * 31 );
		EXPECT_LT( queue.storedSize(), 2 * queue.pending() + chunk.size() );
	}
	EXPECT_TRUE( ordered );
	while ( queue.pending() > 0 ) {
		const size_t count = queue.read( out.data(), out.size() );
		for ( size_t i = 0; i < count; ++i )
			ordered = ordered && out[i] == static_cast<char>( expected++ * 31 );
	}
	EXPECT_TRUE( ordered );
	EXPECT_EQ( written, expected );
	EXPECT_EQ( static_cast<size_t>( 0 ), queue.storedSize() );
}

static std::string programStatusBase64( std::string_view text ) {
	std::string encoded;
	Base64::encode( text, encoded );
	return encoded;
}

static ProgramStatusRecord const* findStatusRecord( const ProgramStatusTracker& tracker,
													const std::string& id ) {
	for ( const auto& record : tracker.getRecords() ) {
		if ( record.id == id )
			return &record;
	}
	return nullptr;
}

UTEST( eterm_program_status, report_grammar_and_full_replacement ) {
	ProgramStatusTracker tracker;
	const auto message = programStatusBase64( "Approve deployment? ✅" );
	tracker.handleReport( "state=blocked:kind=permission:progress=40:app=demo:msg=" + message );
	ASSERT_EQ( static_cast<size_t>( 1 ), tracker.getRecords().size() );
	const auto& root = tracker.getRecords().front();
	EXPECT_TRUE( root.id.empty() );
	EXPECT_TRUE( root.state == ProgramState::Blocked );
	EXPECT_TRUE( root.kind == ProgramBlockKind::Permission );
	EXPECT_EQ( 40, static_cast<int>( *root.progress ) );
	EXPECT_STDSTREQ( "demo", root.app );
	EXPECT_STDSTREQ( "Approve deployment? ✅", root.message );

	// A report replaces its record: nothing merges with the omitted keys.
	tracker.handleReport( "state=working" );
	ASSERT_EQ( static_cast<size_t>( 1 ), tracker.getRecords().size() );
	const auto& replaced = tracker.getRecords().front();
	EXPECT_TRUE( replaced.state == ProgramState::Working );
	EXPECT_TRUE( replaced.kind == ProgramBlockKind::None );
	EXPECT_FALSE( replaced.progress.has_value() );
	EXPECT_TRUE( replaced.app.empty() );
	EXPECT_TRUE( replaced.message.empty() );

	// Whitespace, unknown keys, malformed pairs and repeated keys.
	const auto parsed =
		ProgramStatusTracker::parseReport( " state = idle :future=x:nope:=y:BAD=1:state=done" );
	ASSERT_TRUE( parsed.has_value() );
	EXPECT_TRUE( parsed->record.state == ProgramState::Done );

	// Meaningless, unknown or out of range optional values are absent, never fatal or clamped.
	for ( const char* progress : { "101", "-1", "+5", "abc", "1000", "" } ) {
		const auto report = ProgramStatusTracker::parseReport(
			std::string( "state=working:progress=" ) + progress );
		ASSERT_TRUE( report.has_value() );
		EXPECT_FALSE( report->record.progress.has_value() );
	}
	for ( const char* progress : { "0", "1", "99", "100" } ) {
		const auto report = ProgramStatusTracker::parseReport(
			std::string( "state=working:progress=" ) + progress );
		ASSERT_TRUE( report.has_value() && report->record.progress.has_value() );
		EXPECT_EQ( atoi( progress ), static_cast<int>( *report->record.progress ) );
	}
	const auto kindless =
		ProgramStatusTracker::parseReport( "state=blocked:kind=future:app=bad!app" );
	ASSERT_TRUE( kindless.has_value() );
	EXPECT_TRUE( kindless->record.kind == ProgramBlockKind::None );
	EXPECT_TRUE( kindless->record.app.empty() );
	const auto done = ProgramStatusTracker::parseReport( "state=done:kind=permission:progress=50" );
	ASSERT_TRUE( done.has_value() );
	EXPECT_TRUE( done->record.kind == ProgramBlockKind::None );
	EXPECT_FALSE( done->record.progress.has_value() );
}

UTEST( eterm_program_status, invalid_reports_are_discarded_whole ) {
	const auto segment = std::string( 32, 'a' );
	std::vector<std::string> rejected = {
		"",
		"kind=auth",
		"state=future",
		"state=working:id=",
		"state=working:id=/a",
		"state=working:id=a/",
		"state=working:id=a//b",
		"state=working:id=a!b",
		"state=working:id=a b",
		"state=working:id=a/b/c/d/e/f/g/h/i",
		"state=working:id=" + segment + "a",
		"state=working:" + std::string( 17, 'k' ) + "=1",
		"state=done:msg=@@@@",
		"state=done:msg=A",
		"state=done:msg=QQ=Q",
		"state=done:msg=" + std::string( 2733, 'A' ),
		"state=done:title=" + std::string( 257, 'A' ),
		"state=done:title=" + programStatusBase64( std::string( 193, 'x' ) ),
		"state=done:msg=" + programStatusBase64( std::string( "a\0b", 3 ) ),
		"state=done:msg=" + programStatusBase64( "a\nb" ),
		"state=done:msg=" + programStatusBase64( "a\tb" ),
		"state=done:msg=" + programStatusBase64( "a\x7F"
												 "b" ),
		"state=done:msg=" + programStatusBase64( "a\xC2\x85"
												 "b" ),
		"state=done:title=" + programStatusBase64( "\xC2\x9F" ),
		"state=done:msg=" + programStatusBase64( "\xFF" ),
		"state=done:msg=" + programStatusBase64( "\xC0\xAF" ),
		"state=done:msg=" + programStatusBase64( "\xED\xA0\x80" ),
		"state=clear:msg=@@@@",
		"state=done:app=" + std::string( ProgramStatusTracker::MaxReportSize, 'a' ),
	};
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=working:app=keep" );
	const auto serial = tracker.getRecords().front().updateSerial;
	for ( const auto& report : rejected ) {
		EXPECT_FALSE( ProgramStatusTracker::parseReport( report ).has_value() );
		tracker.handleReport( report );
	}
	ASSERT_EQ( static_cast<size_t>( 1 ), tracker.getRecords().size() );
	EXPECT_EQ( serial, tracker.getRecords().front().updateSerial );
	EXPECT_STDSTREQ( "keep", tracker.getRecords().front().app );

	EXPECT_TRUE( ProgramStatusTracker::parseReport( "state=working:id=" + segment + "/" + segment +
													"/" + segment )
					 .has_value() );
	std::string encoded = programStatusBase64( std::string( 2048, 'x' ) );
	EXPECT_TRUE( ProgramStatusTracker::parseReport( "state=done:msg=" + encoded ).has_value() );
	// Standard padding is optional.
	for ( const char* text : { "QQ==", "QQ", "QUI=", "QUI", "QUJD" } ) {
		EXPECT_TRUE( ProgramStatusTracker::parseReport( std::string( "state=done:msg=" ) + text )
						 .has_value() );
	}
}

UTEST( eterm_program_status, hierarchy_clear_inheritance_and_eviction ) {
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=working:app=root" );
	tracker.handleReport( "state=working:id=build/test" );
	tracker.handleReport( "state=working:id=build/deep/er" );
	tracker.handleReport( "state=working:id=build:app=make" );
	tracker.handleReport( "state=working:id=builder" );
	tracker.handleReport( "state=working:id=orphan/child" );
	const auto& records = tracker.getRecords();
	EXPECT_STDSTREQ( "make", std::string( ProgramStatusTracker::effectiveApp(
								 records, *findStatusRecord( tracker, "build/deep/er" ) ) ) );
	EXPECT_STDSTREQ( "root", std::string( ProgramStatusTracker::effectiveApp(
								 records, *findStatusRecord( tracker, "orphan/child" ) ) ) );

	tracker.handleReport( "state=clear:id=build" );
	EXPECT_TRUE( findStatusRecord( tracker, "build" ) == nullptr );
	EXPECT_TRUE( findStatusRecord( tracker, "build/test" ) == nullptr );
	EXPECT_TRUE( findStatusRecord( tracker, "build/deep/er" ) == nullptr );
	EXPECT_TRUE( findStatusRecord( tracker, "builder" ) != nullptr );
	EXPECT_TRUE( findStatusRecord( tracker, "" ) != nullptr );
	tracker.handleReport( "state=clear" );
	EXPECT_TRUE( tracker.getRecords().empty() );

	// An update refreshes recency, so the oldest record is the one evicted.
	for ( size_t index = 0; index < ProgramStatusTracker::MaxRecords; ++index )
		tracker.handleReport( "state=idle:id=record" + std::to_string( index ) );
	tracker.handleReport( "state=working:id=record0" );
	tracker.handleReport( "state=idle:id=newest" );
	EXPECT_EQ( ProgramStatusTracker::MaxRecords, tracker.getRecords().size() );
	EXPECT_TRUE( findStatusRecord( tracker, "record0" ) != nullptr );
	EXPECT_TRUE( findStatusRecord( tracker, "record1" ) == nullptr );
	EXPECT_TRUE( findStatusRecord( tracker, "newest" ) != nullptr );
}

UTEST( eterm_program_status, presentation_selects_one_record_deterministically ) {
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=idle" );
	tracker.handleReport( "state=done:id=a" );
	EXPECT_TRUE( tracker.resolvePresentation().state == ProgramState::Done );
	tracker.handleReport( "state=working:id=b:progress=10" );
	tracker.handleReport( "state=working:id=c:progress=20" );
	EXPECT_STDSTREQ( "c", tracker.resolvePresentation().recordId );
	EXPECT_EQ( 20, static_cast<int>( *tracker.resolvePresentation().percentage ) );
	tracker.handleReport( "state=error:id=d" );
	EXPECT_TRUE( tracker.resolvePresentation().state == ProgramState::Error );
	tracker.handleReport( "state=blocked:id=e/child:kind=auth" );
	const auto presented = tracker.resolvePresentation();
	EXPECT_TRUE( presented.source == ProgramStatusSource::Osc7501 );
	EXPECT_TRUE( presented.state == ProgramState::Blocked );
	EXPECT_TRUE( presented.kind == ProgramBlockKind::Auth );
	EXPECT_STDSTREQ( "e/child", presented.recordId );

	// Text reaches the UI without bidi overrides or invisible formatting, joiners kept.
	EXPECT_STDSTREQ( "abc", ProgramStatusTracker::sanitizeForDisplay( "a\xE2\x80\xAE"
																	  "b\xE2\x81\xA6"
																	  "c" ) );
	EXPECT_STDSTREQ( "👩\xE2\x80\x8D💻",
					 ProgramStatusTracker::sanitizeForDisplay( "👩\xE2\x80\x8D💻" ) );
	tracker.handleReport( "state=clear" );
	tracker.handleReport( "state=done:msg=" + programStatusBase64( "safe\xE2\x80\xAE.exe" ) );
	EXPECT_STDSTREQ( "safe.exe", tracker.resolvePresentation().message );
	EXPECT_STDSTREQ( "safe\xE2\x80\xAE.exe", tracker.getRecords().front().message );
}

UTEST( eterm_program_status, repeated_text_keys_are_each_validated ) {
	const auto nul = programStatusBase64( std::string( 1, '\0' ) );
	const auto oversized = std::string( ProgramStatusTracker::MaxEncodedTitleSize + 1, 'A' );
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=working" );
	for ( const std::string& report :
		  { "state=clear:msg=" + nul + ":msg=QQ==", "state=clear:title=" + nul + ":title=QQ==",
			"state=clear:title=" + oversized + ":title=QQ==",
			std::string( "state=clear:msg=@@@@:msg=QQ==" ),
			"state=done:msg=QQ==:msg=" + nul + ":msg=QQ==" } ) {
		EXPECT_FALSE( ProgramStatusTracker::parseReport( report ).has_value() );
		tracker.handleReport( report );
	}
	ASSERT_EQ( static_cast<size_t>( 1 ), tracker.getRecords().size() );
	EXPECT_TRUE( tracker.getRecords().front().state == ProgramState::Working );

	// The last valid value still wins, even an empty one.
	const auto last = ProgramStatusTracker::parseReport( "state=done:msg=QQ==:msg=Qg==" );
	ASSERT_TRUE( last.has_value() );
	EXPECT_STDSTREQ( "B", last->record.message );
	const auto empty = ProgramStatusTracker::parseReport( "state=done:msg=QQ==:msg=" );
	ASSERT_TRUE( empty.has_value() );
	EXPECT_TRUE( empty->record.message.empty() );
}

UTEST( eterm_program_status, overlong_apps_are_a_hard_limit ) {
	const std::string longest( ProgramStatusTracker::MaxIdentifierSegmentSize, 'a' );
	const std::string overlong = longest + "a";
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=working:app=keep" );
	for ( const std::string& report :
		  { "state=clear:app=" + overlong, "state=done:app=" + overlong,
			"state=done:app=" + overlong + ":app=short", "state=done:app=short:app=" + overlong,
			"state=done:app=" + overlong + "!" } ) {
		EXPECT_FALSE( ProgramStatusTracker::parseReport( report ).has_value() );
		tracker.handleReport( report );
	}
	ASSERT_EQ( static_cast<size_t>( 1 ), tracker.getRecords().size() );
	EXPECT_STDSTREQ( "keep", tracker.getRecords().front().app );

	const auto accepted = ProgramStatusTracker::parseReport( "state=done:app=" + longest );
	ASSERT_TRUE( accepted.has_value() );
	EXPECT_STDSTREQ( longest, accepted->record.app );

	// Only the limit is fatal: bad characters within it still just make the app absent.
	const auto invalid = ProgramStatusTracker::parseReport( "state=done:app=bad!app" );
	ASSERT_TRUE( invalid.has_value() );
	EXPECT_TRUE( invalid->record.app.empty() );
}

UTEST( eterm_program_status, a_new_result_is_distinct_even_with_the_same_text ) {
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=done:msg=QQ==" );
	const auto seen = tracker.takeSnapshot();

	// A repeat is the same result, even if something else forces a publication.
	tracker.handleReport( "state=done:msg=QQ==" );
	EXPECT_TRUE( tracker.handleLegacyProgress( "1;5" ) );
	EXPECT_TRUE( tracker.takeSnapshot()->presentation == seen->presentation );

	// A run in between is a new result, though coalescing hides the state in between.
	tracker.handleReport( "state=working" );
	tracker.handleReport( "state=done:msg=QQ==" );
	const auto next = tracker.takeSnapshot();
	EXPECT_FALSE( next->presentation == seen->presentation );
	EXPECT_STDSTREQ( seen->presentation.message, next->presentation.message );

	// As is a record that was cleared and reported again.
	tracker.handleReport( "state=clear" );
	tracker.handleReport( "state=done:msg=QQ==" );
	EXPECT_FALSE( tracker.takeSnapshot()->presentation == next->presentation );
}

UTEST( eterm_program_status, repeated_reports_do_not_publish ) {
	ProgramStatusTracker tracker;
	EXPECT_FALSE( tracker.hasPendingChange() );
	tracker.reset();
	EXPECT_FALSE( tracker.hasPendingChange() );

	tracker.handleReport( "state=working:progress=5" );
	EXPECT_TRUE( tracker.hasPendingChange() );
	const auto first = tracker.takeSnapshot();
	tracker.handleReport( "state=working:progress=5" );
	EXPECT_FALSE( tracker.hasPendingChange() );

	// Recency decides between equal states, so a repeat that changes the selection does publish.
	tracker.handleReport( "state=working:id=other" );
	tracker.takeSnapshot();
	tracker.handleReport( "state=working:progress=5" );
	EXPECT_TRUE( tracker.hasPendingChange() );
	const auto last = tracker.takeSnapshot();
	EXPECT_TRUE( last->generation > first->generation );

	// Snapshots are immutable, and legacy-only changes share the same records.
	EXPECT_EQ( static_cast<size_t>( 1 ), first->records->size() );
	EXPECT_TRUE( tracker.handleLegacyProgress( "1;10" ) );
	EXPECT_TRUE( tracker.hasPendingChange() );
	const auto legacy = tracker.takeSnapshot();
	EXPECT_TRUE( legacy->records == last->records );
	EXPECT_EQ( 10, static_cast<int>( *legacy->legacy.percentage ) );
	EXPECT_TRUE( tracker.handleLegacyProgress( "1;10" ) ); // A heartbeat, but not a change.
	EXPECT_FALSE( tracker.hasPendingChange() );
}

UTEST( eterm_program_status, legacy_progress_sequence_matrix ) {
	ProgramStatusTracker tracker;
	const auto state = [&tracker] { return tracker.getLegacyProgress().state; };
	const auto percentage = [&tracker] { return tracker.getLegacyProgress().percentage; };

	EXPECT_TRUE( tracker.handleLegacyProgress( "1;50" ) );
	EXPECT_TRUE( state() == LegacyProgressState::Normal );
	EXPECT_EQ( 50, static_cast<int>( *percentage() ) );
	EXPECT_EQ( 50, static_cast<int>( *tracker.resolvePresentation().percentage ) );

	// Error and paused keep the previous value unless they carry one.
	EXPECT_TRUE( tracker.handleLegacyProgress( "2" ) );
	EXPECT_TRUE( state() == LegacyProgressState::Error );
	EXPECT_EQ( 50, static_cast<int>( *percentage() ) );
	EXPECT_TRUE( tracker.handleLegacyProgress( "4;70" ) );
	EXPECT_TRUE( state() == LegacyProgressState::PausedOrWarning );
	EXPECT_EQ( 70, static_cast<int>( *percentage() ) );
	EXPECT_TRUE( tracker.resolvePresentation().legacyState ==
				 LegacyProgressState::PausedOrWarning );
	EXPECT_TRUE( tracker.resolvePresentation().state == ProgramState::Idle );

	// Indeterminate keeps the number but never presents it.
	EXPECT_TRUE( tracker.handleLegacyProgress( "3" ) );
	EXPECT_EQ( 70, static_cast<int>( *percentage() ) );
	EXPECT_FALSE( tracker.resolvePresentation().percentage.has_value() );

	// A percentage-less normal report is indeterminate rather than a stale number.
	EXPECT_TRUE( tracker.handleLegacyProgress( "1" ) );
	EXPECT_FALSE( percentage().has_value() );
	EXPECT_TRUE( tracker.handleLegacyProgress( "3;" ) );

	EXPECT_TRUE( tracker.handleLegacyProgress( "1;50" ) );
	EXPECT_FALSE( tracker.handleLegacyProgress( "0" ) );
	EXPECT_FALSE( tracker.isLegacyProgressActive() );
	EXPECT_FALSE( percentage().has_value() );
	EXPECT_TRUE( tracker.resolvePresentation().source == ProgramStatusSource::None );

	for ( const char* body : { "", "5", "12", "a", "-1", "1;101", "1;-1", "1;+1", "1;5x",
							   "1;99999999999999", "1;2;3", " 1", "1; 5" } ) {
		EXPECT_FALSE( ProgramStatusTracker::parseLegacyProgress( body ).has_value() );
		EXPECT_FALSE( tracker.handleLegacyProgress( body ) );
	}
	EXPECT_FALSE( tracker.isLegacyProgressActive() );
	for ( const char* body : { "0", "0;", "0;0", "1;0", "1;100", "3;0", "4;" } )
		EXPECT_TRUE( ProgramStatusTracker::parseLegacyProgress( body ).has_value() );
}

UTEST( eterm_program_status, arbitration_keeps_both_stores_independent ) {
	const auto source = []( const ProgramStatusTracker& tracker ) {
		return tracker.resolvePresentation().source;
	};
	const auto percent = []( const ProgramStatusTracker& tracker ) {
		return static_cast<int>( *tracker.resolvePresentation().percentage );
	};

	ProgramStatusTracker tracker;
	tracker.handleLegacyProgress( "1;25" );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::Osc9_4 );
	EXPECT_EQ( 25, percent( tracker ) );

	tracker.handleReport( "state=working:progress=60" );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::Osc7501 );
	EXPECT_EQ( 60, percent( tracker ) );

	tracker.handleReport( "state=blocked:kind=question:msg=QQ" );
	tracker.handleLegacyProgress( "1;90" );
	auto presented = tracker.resolvePresentation();
	EXPECT_TRUE( presented.state == ProgramState::Blocked );
	EXPECT_TRUE( presented.kind == ProgramBlockKind::Question );
	EXPECT_STDSTREQ( "A", presented.message );
	// The losing protocol is still recorded.
	EXPECT_EQ( 90, static_cast<int>( *tracker.getLegacyProgress().percentage ) );

	// A clear never resurrects older progress...
	tracker.handleReport( "state=clear" );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::None );
	EXPECT_TRUE( tracker.isLegacyProgressActive() );
	// ...but a fresh report can fall back, even if it repeats the same values.
	EXPECT_TRUE( tracker.handleLegacyProgress( "1;90" ) );
	EXPECT_TRUE( tracker.hasPendingChange() );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::Osc9_4 );

	// So does a clear of nothing: it must still hide legacy progress.
	tracker.takeSnapshot();
	tracker.handleReport( "state=clear" );
	EXPECT_TRUE( tracker.hasPendingChange() );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::None );

	// Stored records win over fresh progress.
	tracker.handleReport( "state=done" );
	tracker.handleLegacyProgress( "1;10" );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::Osc7501 );
	EXPECT_TRUE( tracker.resolvePresentation().state == ProgramState::Done );

	// A rejected report or a probe is not a report, and doesn't suppress progress.
	ProgramStatusTracker invalid;
	invalid.handleReport( "state=future" );
	invalid.handleReport( "?" );
	invalid.handleLegacyProgress( "1;30" );
	EXPECT_TRUE( source( invalid ) == ProgramStatusSource::Osc9_4 );
	invalid.handleReport( "state=working:id=bad!" );
	EXPECT_TRUE( source( invalid ) == ProgramStatusSource::Osc9_4 );

	// Reset starts a new epoch.
	tracker.reset();
	EXPECT_TRUE( tracker.getRecords().empty() );
	EXPECT_FALSE( tracker.isLegacyProgressActive() );
	tracker.handleLegacyProgress( "1;40" );
	EXPECT_TRUE( source( tracker ) == ProgramStatusSource::Osc9_4 );
}

UTEST( eterm_program_status, scanner_proves_only_complete_status_sequences ) {
	const auto scan = []( std::string_view data, bool parserAtGround = true ) {
		ProgramStatusScanner scanner;
		return scanner.isMetadataOnly( data.data(), data.size(), parserAtGround );
	};
	EXPECT_TRUE( scan( "\033]7501;state=done\a" ) );
	EXPECT_TRUE( scan( "\033]7501;state=done\033\\" ) );
	EXPECT_TRUE( scan( "\033]9;4;1;50\a\033]7501;?\033\\\033]9;4;0\a" ) );
	for ( const char* visual :
		  { "text", "", "\033[1m", "\033]0;title\a", "\033]75010;x\a", "\033]7501\a", "\033]9;5\a",
			"\033]90;4;1\a", "\033]7501;state=done\ax", "\033]7501;a\nb\a", "\033]7501;\xC3\xA9\a",
			"\033]7501;a\033x", "\033]9;4;1\a\033c" } ) {
		EXPECT_FALSE( scan( visual ) );
	}
	// The same bytes mean something else if the parser is already inside a sequence.
	EXPECT_FALSE( scan( "\033]9;4;1\a", false ) );

	// A sequence survives every split into two reads, and ends the proof at the same point.
	const std::string sequence = "\033]7501;state=done\033\\";
	for ( size_t split = 1; split < sequence.size(); ++split ) {
		ProgramStatusScanner scanner;
		EXPECT_TRUE( scanner.isMetadataOnly( sequence.data(), split, true ) );
		EXPECT_TRUE(
			scanner.isMetadataOnly( sequence.data() + split, sequence.size() - split, false ) );
		EXPECT_FALSE( scanner.isMetadataOnly( "x", 1, true ) );
	}
	ProgramStatusScanner aborted;
	EXPECT_TRUE( aborted.isMetadataOnly( "\033]7501;st", 9, true ) );
	EXPECT_FALSE( aborted.isMetadataOnly( "\x18text", 5, false ) );
	EXPECT_FALSE( aborted.isMetadataOnly( "text", 4, true ) );
}

static std::unique_ptr<TerminalEmulator>
makeStatusEmulator( const std::shared_ptr<MockDisplay>& display, MockPty*& pty,
					MockProcess*& process ) {
	auto ownedPty = std::make_unique<MockPty>();
	auto ownedProcess = std::make_unique<MockProcess>();
	ownedPty->mLoopWrites = false;
	pty = ownedPty.get();
	process = ownedProcess.get();
	auto terminal =
		TerminalEmulator::create( std::move( ownedPty ), std::move( ownedProcess ), display, 100 );
	terminal->update();
	return terminal;
}

UTEST( eterm_program_status, emulator_routes_exact_prefixes_without_printing ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );

	const std::vector<std::string> ignored = {
		"\033]75010;state=done\a",
		"\033]7501\a",
		"\033]9;Build finished\a",
		"\033]9;5\a",
		"\033]9;40;1\a",
		"\033]90;4;1\a",
		"\033]9;4\a",
	};
	for ( const auto& sequence : ignored )
		pty->mBuffer += sequence;
	terminal->update();
	EXPECT_TRUE( terminal->getProgramStatus().getRecords().empty() );
	EXPECT_FALSE( terminal->getProgramStatus().isLegacyProgressActive() );

	const std::string stream = "A\033]7501;state=working:id=a\aB\033]7501;state=done:id=b\033\\C"
							   "\033]9;4;1;50\033\\D\033]9;4;2\aE";
	pty->mBuffer += stream;
	terminal->update();
	const std::string expected = "ABCDE";
	for ( size_t index = 0; index < expected.size(); ++index )
		EXPECT_EQ( static_cast<Rune>( expected[index] ), display->mCells[index].u );
	EXPECT_EQ( static_cast<Rune>( ' ' ), display->mCells[expected.size()].u );
	EXPECT_EQ( static_cast<size_t>( 2 ), terminal->getProgramStatus().getRecords().size() );
	EXPECT_TRUE( terminal->getProgramStatus().getLegacyProgress().state ==
				 LegacyProgressState::Error );
	EXPECT_EQ( 50,
			   static_cast<int>( *terminal->getProgramStatus().getLegacyProgress().percentage ) );
}

UTEST( eterm_program_status, emulator_applies_reports_fragmented_at_every_byte ) {
	for ( const std::string& sequence :
		  { std::string( "\033]7501;state=done:id=x\033\\" ), std::string( "\033]9;4;1;7\a" ) } ) {
		for ( size_t split = 1; split < sequence.size(); ++split ) {
			auto display = std::make_shared<MockDisplay>();
			MockPty* pty = nullptr;
			MockProcess* process = nullptr;
			auto terminal = makeStatusEmulator( display, pty, process );
			const int drawEnds = display->mDrawEnds;
			pty->mBuffer = sequence;
			pty->mReadSizes = { split, sequence.size() - split };
			terminal->update();
			terminal->update();
			const bool applied = !terminal->getProgramStatus().getRecords().empty() ||
								 terminal->getProgramStatus().isLegacyProgressActive();
			EXPECT_TRUE( applied );
			EXPECT_EQ( drawEnds, display->mDrawEnds );
		}
	}
}

UTEST( eterm_program_status, oversized_sequences_are_consumed_without_applying ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );

	// The largest accepted sequence, with both terminators.
	const auto padded = []( size_t total, const std::string& terminator ) {
		const std::string head = "\033]7501;state=done:pad=";
		return head + std::string( total - head.size() - terminator.size(), 'x' ) + terminator;
	};
	pty->mBuffer = padded( ProgramStatusTracker::MaxSequenceSize, "\033\\" );
	terminal->update();
	EXPECT_EQ( static_cast<size_t>( 1 ), terminal->getProgramStatus().getRecords().size() );

	pty->mBuffer += "\033]7501;state=clear\a";
	terminal->update();
	EXPECT_TRUE( terminal->getProgramStatus().getRecords().empty() );

	pty->mBuffer += padded( ProgramStatusTracker::MaxSequenceSize + 1, "\033\\" ) + "A";
	terminal->update();
	EXPECT_TRUE( terminal->getProgramStatus().getRecords().empty() );
	EXPECT_EQ( static_cast<Rune>( 'A' ), display->mCells[0].u );

	// Far beyond what fits in one read, arriving in small fragments.
	pty->mBuffer += "\033]7501;state=done:pad=" + std::string( 300 * 1024, 'x' ) + "\aB";
	pty->mMaxRead = 1024;
	for ( int update = 0; update < 1024 && pty->mReadOffset != pty->mBuffer.size(); ++update )
		terminal->update();
	terminal->update();
	EXPECT_TRUE( terminal->getProgramStatus().getRecords().empty() );
	EXPECT_EQ( static_cast<Rune>( 'B' ), display->mCells[1].u );

	pty->mMaxRead = std::numeric_limits<size_t>::max();
	pty->mBuffer += "\033]9;4;1;" + std::string( 100, '0' ) + "5\a";
	terminal->update();
	EXPECT_FALSE( terminal->getProgramStatus().isLegacyProgressActive() );
}

UTEST( eterm_program_status, probe_replies_in_order_without_a_record ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );
	const int drawEnds = display->mDrawEnds;
	pty->mWrites.clear();

	pty->mBuffer = "\033]7501;?\033\\";
	terminal->update();
	EXPECT_STDSTREQ( "\033]7501;?\033\\", pty->mWrites );
	EXPECT_EQ( drawEnds, display->mDrawEnds );
	EXPECT_FALSE( terminal->getProgramStatus().hasPendingChange() );

	pty->mWrites.clear();
	pty->mBuffer += "\033]7501;?\a\033[c";
	terminal->update();
	const auto probe = pty->mWrites.find( "\033]7501;?\033\\" );
	const auto attributes = pty->mWrites.find( "\033[?" );
	ASSERT_TRUE( probe != std::string::npos && attributes != std::string::npos );
	EXPECT_TRUE( probe < attributes );
	EXPECT_EQ( 0, pty->mOpenReplies );

	// Replies stay within the PTY's reply budget, and a malformed query gets none.
	pty->mWrites.clear();
	pty->mAcceptReplies = false;
	pty->mBuffer += "\033]7501;?\a";
	terminal->update();
	EXPECT_EQ( 1, pty->mRefusedReplies );
	pty->mAcceptReplies = true;
	pty->mBuffer += "\033]7501;?x\a\033]7501; ?\a";
	terminal->update();
	EXPECT_TRUE( pty->mWrites.empty() );
}

UTEST( eterm_program_status, lifecycle_follows_prompts_resets_and_exit ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );
	const auto& status = terminal->getProgramStatus();

	const std::string reports = "\033]7501;state=working:id=w\a\033]7501;state=blocked:id=b\a"
								"\033]7501;state=idle:id=i\a\033]7501;state=done:id=d\a"
								"\033]7501;state=error:id=e\a\033]9;4;1;5\a";
	pty->mBuffer += reports + "\033]133;A\a";
	terminal->update();
	ASSERT_EQ( static_cast<size_t>( 2 ), status.getRecords().size() );
	EXPECT_TRUE( findStatusRecord( status, "d" ) != nullptr );
	EXPECT_TRUE( findStatusRecord( status, "e" ) != nullptr );
	EXPECT_FALSE( status.isLegacyProgressActive() );

	// Other prompt marks, soft resets and screen switches leave everything alone.
	pty->mBuffer += reports + "\033]133;B\a\033]133;C\a\033]133;D;0\a\033[!p\033[?1049h\033[?1049l";
	terminal->update();
	EXPECT_EQ( static_cast<size_t>( 5 ), status.getRecords().size() );
	EXPECT_TRUE( status.isLegacyProgressActive() );

	pty->mBuffer += "\033c";
	terminal->update();
	EXPECT_TRUE( status.getRecords().empty() );
	EXPECT_FALSE( status.isLegacyProgressActive() );

	// Final output is parsed first, so its done survives the cleanup of its exit.
	pty->mBuffer += "\033]7501;state=working:id=w\a\033]9;4;3\a\033]7501;state=done:id=final\a";
	process->mExited.store( true );
	terminal->update();
	terminal->update();
	ASSERT_EQ( static_cast<size_t>( 1 ), status.getRecords().size() );
	EXPECT_STDSTREQ( "final", status.getRecords().front().id );
	EXPECT_FALSE( status.isLegacyProgressActive() );

	// A new process starts a new epoch.
	auto newPty = std::make_unique<MockPty>();
	terminal->setPtyAndProcess( std::move( newPty ), std::make_unique<MockProcess>() );
	EXPECT_TRUE( status.getRecords().empty() );
}

UTEST( eterm, prompt_marks_set_their_own_prompt_state ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );
	std::vector<PromptState> reported;
	terminal->setPromptStateChangedCb(
		[&reported]( PromptState state, std::string_view ) { reported.push_back( state ); } );

	const std::pair<const char*, PromptState> marks[] = {
		{ "\033]133;A\a", PromptState::WaitingPrompt },
		{ "\033]133;B\a", PromptState::PromptEnded },
		{ "\033]133;C\a", PromptState::CommandExecuting },
		{ "\033]133;D;0\a", PromptState::CommandExecuted },
	};
	for ( const auto& [sequence, state] : marks ) {
		pty->mBuffer += sequence;
		terminal->update();
		EXPECT_TRUE( terminal->getPromptState() == state );
		ASSERT_FALSE( reported.empty() );
		EXPECT_TRUE( reported.back() == state );
	}
	EXPECT_EQ( static_cast<size_t>( 4 ), reported.size() );
}

UTEST( eterm_program_status, legacy_progress_expires_unless_refreshed ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );
	EXPECT_EQ( Milliseconds( 250 ).asMilliseconds(),
			   terminal->getMaximumIdleWait().asMilliseconds() );

	terminal->setLegacyProgressTimeout( Milliseconds( 40 ) );
	pty->mBuffer = "\033]7501;state=working\a\033]9;4;1;5\a";
	terminal->update();
	EXPECT_TRUE( terminal->getProgramStatus().isLegacyProgressActive() );
	EXPECT_TRUE( terminal->getMaximumIdleWait() <= Milliseconds( 40 ) );

	// A heartbeat restarts the deadline, even though it changes nothing.
	for ( int beat = 0; beat < 4; ++beat ) {
		Sys::sleep( Milliseconds( 15 ) );
		pty->mBuffer += "\033]9;4;1;5\a";
		terminal->update();
		EXPECT_TRUE( terminal->getProgramStatus().isLegacyProgressActive() );
	}

	Sys::sleep( Milliseconds( 60 ) );
	terminal->update();
	EXPECT_FALSE( terminal->getProgramStatus().isLegacyProgressActive() );
	// Without a heartbeat requirement of its own, OSC 7501 doesn't expire with it.
	EXPECT_EQ( static_cast<size_t>( 1 ), terminal->getProgramStatus().getRecords().size() );
	EXPECT_EQ( Milliseconds( 250 ).asMilliseconds(),
			   terminal->getMaximumIdleWait().asMilliseconds() );
}

UTEST( eterm_program_status, status_only_reads_do_not_draw_but_visual_output_does ) {
	auto display = std::make_shared<MockDisplay>();
	MockPty* pty = nullptr;
	MockProcess* process = nullptr;
	auto terminal = makeStatusEmulator( display, pty, process );
	int drawEnds = display->mDrawEnds;

	for ( int report = 0; report < 1000; ++report ) {
		pty->mBuffer += "\033]7501;state=working:progress=" + String::toString( report % 100 ) +
						"\a\033]9;4;1;" + String::toString( report % 100 ) + "\033\\";
		terminal->update();
	}
	EXPECT_EQ( drawEnds, display->mDrawEnds );

	const auto expectDraws = [&]( const std::string& sequence ) {
		const int before = display->mDrawEnds;
		pty->mBuffer += sequence;
		terminal->update();
		return display->mDrawEnds > before;
	};
	EXPECT_TRUE( expectDraws( "text" ) );
	EXPECT_TRUE( expectDraws( "\033]0;title\a" ) );
	EXPECT_TRUE( expectDraws( "\033[5;5H" ) );
	EXPECT_TRUE( expectDraws( "\033]7501;state=done\aX" ) );
	EXPECT_TRUE( expectDraws( "X\033]7501;state=done\a" ) );
	EXPECT_TRUE( expectDraws( "\033_Ga=d\033\\" ) );

	// Output that a saturated update left unpresented isn't lost to a status-only read after it.
	terminal->setPresentationInterval( Seconds( 10 ) );
	terminal->redraw();
	terminal->update();
	drawEnds = display->mDrawEnds;
	pty->mMaxRead = 1;
	pty->mBuffer += std::string( 1024, 'Q' );
	terminal->update();
	EXPECT_EQ( drawEnds, display->mDrawEnds );
	pty->mMaxRead = std::numeric_limits<size_t>::max();
	pty->mBuffer += "\033]9;4;1;9\a";
	terminal->update();
	EXPECT_TRUE( display->mDrawEnds > drawEnds );
}

UTEST( eterm_session, program_status_uses_an_ordered_metadata_channel ) {
	auto pty = std::make_unique<MockPty>();
	auto process = std::make_unique<MockProcess>();
	MockProcess* processPtr = process.get();
	pty->mLoopWrites = true;
	auto session = TerminalSession::create( std::move( pty ), std::move( process ), 100 );
	session->drainEvents();
	const auto initial = waitForSnapshot(
		session, []( const TerminalSnapshot& snapshot ) { return !snapshot.cells.empty(); } );
	ASSERT_TRUE( initial != nullptr );

	const auto drainStatus = [&session] {
		std::shared_ptr<const ProgramStatusSnapshot> status;
		for ( auto& event : session->drainEvents() ) {
			if ( event.type == TerminalSession::EventType::ProgramStatus )
				status = event.programStatus;
		}
		return status;
	};
	const auto waitForStatus =
		[&]( const std::function<bool( const ProgramStatusSnapshot& )>& done ) {
			const auto deadline = MonotonicClock::now() + Seconds( 2 );
			std::shared_ptr<const ProgramStatusSnapshot> latest;
			while ( MonotonicClock::now() < deadline ) {
				if ( auto status = drainStatus() )
					latest = std::move( status );
				if ( latest && done( *latest ) )
					return latest;
				Sys::sleep( Milliseconds( 1 ) );
			}
			return latest;
		};

	Uint64 generation = 0;
	session->writeRaw( "\033]7501;state=working:progress=1\a" );
	auto first = waitForStatus( []( const ProgramStatusSnapshot& status ) {
		return status.presentation.state == ProgramState::Working;
	} );
	ASSERT_TRUE( first != nullptr );
	generation = first->generation;
	EXPECT_EQ( initial->generation, session->snapshot()->generation );

	// A burst coalesces, keeps the last state, and doesn't touch the cell snapshots.
	std::string burst;
	for ( int report = 0; report <= 100; ++report )
		burst += "\033]7501;state=working:progress=" + String::toString( report ) + "\a";
	session->writeRaw( std::move( burst ) );
	int statusEvents = 0;
	std::shared_ptr<const ProgramStatusSnapshot> latest;
	const auto deadline = MonotonicClock::now() + Seconds( 2 );
	while ( MonotonicClock::now() < deadline ) {
		for ( auto& event : session->drainEvents() ) {
			if ( event.type == TerminalSession::EventType::ProgramStatus ) {
				++statusEvents;
				latest = event.programStatus;
			}
		}
		if ( latest && latest->presentation.percentage == 100 )
			break;
		Sys::sleep( Milliseconds( 1 ) );
	}
	ASSERT_TRUE( latest != nullptr );
	EXPECT_EQ( 100, static_cast<int>( *latest->presentation.percentage ) );
	EXPECT_TRUE( statusEvents <= 101 );
	EXPECT_TRUE( latest->generation > generation );
	EXPECT_EQ( initial->generation, session->snapshot()->generation );

	// The retained snapshot never changes, whatever happens to the worker's records.
	EXPECT_EQ( 1, static_cast<int>( *first->presentation.percentage ) );

	// done in the final output survives, and status arrives before the exit it depends on.
	session->writeRaw( "\033]7501;state=done:id=final\a" );
	ASSERT_TRUE( waitForStatus( []( const ProgramStatusSnapshot& status ) {
					 return status.records->size() == 2;
				 } ) != nullptr );
	processPtr->mExited.store( true );
	const auto events = waitForProcessExitEvents( session );
	const auto finalSnapshot = session->snapshot();
	ASSERT_TRUE( finalSnapshot && finalSnapshot->processExited );
	int statusIndex = -1;
	int exitIndex = -1;
	std::shared_ptr<const ProgramStatusSnapshot> final;
	for ( size_t index = 0; index < events.size(); ++index ) {
		if ( events[index].type == TerminalSession::EventType::ProgramStatus ) {
			statusIndex = static_cast<int>( index );
			final = events[index].programStatus;
		} else if ( events[index].type == TerminalSession::EventType::ProcessExit ) {
			exitIndex = static_cast<int>( index );
		}
	}
	ASSERT_TRUE( statusIndex >= 0 && exitIndex >= 0 );
	EXPECT_TRUE( statusIndex < exitIndex );
	ASSERT_EQ( static_cast<size_t>( 1 ), final->records->size() );
	EXPECT_STDSTREQ( "final", final->records->front().id );
	EXPECT_TRUE( final->presentation.state == ProgramState::Done );
}

UTEST( eterm_ui, hidden_dirty_terminals_do_not_request_frames ) {
	EE::UI::UIApplication app(
		WindowSettings( 640, 480, "eterm hidden invalidation", WindowStyle::Hidden ),
		EE::UI::UIApplication::Settings( Sys::getProcessPath() + "../", 1 ) );
	SizingProcessFactory factory;
	auto display = TerminalDisplay::create( app.getWindow(),
											app.getUI()->getUIThemeManager()->getDefaultFont(), 12,
											{ 400, 200 }, "shell", {}, "", 100, &factory, false );
	ASSERT_TRUE( display != nullptr );
	auto* panel = EE::UI::UIWidget::New();
	panel->setParent( app.getUI()->getRoot() );
	panel->setPixelsSize( 400, 200 );
	auto* terminal = eterm::UI::UITerminal::New( display );
	terminal->setParent( panel );
	terminal->setPixelsSize( 400, 200 );
	for ( bool hideParent : { false, true } ) {
		panel->setVisible( !hideParent );
		terminal->setVisible( hideParent );
		app.getUI()->update( Milliseconds( 1 ) );
		app.getUI()->draw();
		display->invalidate();
		for ( int frame = 0; frame < 5; ++frame ) {
			terminal->scheduledUpdate( Milliseconds( 16 ) );
			EXPECT_TRUE( display->isDirty() );
			EXPECT_FALSE( app.getUI()->invalidated() );
		}
	}
	panel->setVisible( true );
	terminal->setVisible( true );
	app.getUI()->draw();
	display->invalidate();
	terminal->scheduledUpdate( Milliseconds( 16 ) );
	EXPECT_TRUE( app.getUI()->invalidated() );
	app.getUI()->draw();
	EXPECT_FALSE( display->isDirty() );
}

UTEST( eterm_program_status, alert_transitions_ignore_refreshes_and_distinguish_new_results ) {
	ProgramStatusTracker tracker;
	tracker.handleReport( "state=working:progress=10" );
	auto previous = tracker.takeSnapshot();
	EXPECT_FALSE( ProgramStatusAlerts::isTransition( nullptr, previous->presentation, false ) );
	EXPECT_TRUE( ProgramStatusAlerts::isTransition( nullptr, previous->presentation, true ) );
	tracker.handleReport( "state=working:progress=20" );
	auto next = tracker.takeSnapshot();
	EXPECT_FALSE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, true ) );
	previous = next;
	tracker.handleReport( "state=blocked:kind=permission:progress=20" );
	next = tracker.takeSnapshot();
	EXPECT_TRUE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, false ) );
	previous = next;
	tracker.handleReport( "state=blocked:kind=permission:progress=30:msg=QQ==" );
	next = tracker.takeSnapshot();
	EXPECT_FALSE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, false ) );
	previous = next;
	tracker.handleReport( "state=done" );
	next = tracker.takeSnapshot();
	EXPECT_TRUE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, false ) );
	previous = next;
	tracker.handleReport( "state=done" );
	next = tracker.takeSnapshot();
	EXPECT_FALSE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, false ) );
	tracker.handleReport( "state=working" );
	tracker.handleReport( "state=done" );
	next = tracker.takeSnapshot();
	EXPECT_TRUE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, false ) );
	tracker.handleReport( "state=clear" );
	next = tracker.takeSnapshot();
	EXPECT_FALSE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, true ) );
	tracker.handleLegacyProgress( "2;10" );
	previous = tracker.takeSnapshot();
	EXPECT_TRUE( ProgramStatusAlerts::isTransition( nullptr, previous->presentation, false ) );
	tracker.handleLegacyProgress( "2;20" );
	next = tracker.takeSnapshot();
	EXPECT_FALSE(
		ProgramStatusAlerts::isTransition( &previous->presentation, next->presentation, false ) );
}

UTEST( eterm_session, event_notifier_announces_each_undrained_queue_once ) {
	auto pty = std::make_unique<MockPty>();
	pty->mBuffer = "a";
	auto session =
		TerminalSession::create( std::move( pty ), std::make_unique<MockProcess>(), 100 );
	auto first = waitForSnapshot( session, []( const TerminalSnapshot& ) { return true; } );
	ASSERT_TRUE( first != nullptr );
	std::atomic<int> notified{ 0 };
	// A snapshot is published before its SnapshotReady is queued: drain until that event arrives,
	// or it can land after the drain and leave the queue announced but never drained.
	const auto drainThrough = [&]( Uint64 generation ) {
		const auto deadline = MonotonicClock::now() + Seconds( 1 );
		while ( MonotonicClock::now() < deadline ) {
			for ( const auto& event : session->drainEvents() ) {
				if ( event.type == TerminalSession::EventType::SnapshotReady &&
					 event.generation >= generation )
					return true;
			}
			Sys::sleep( Milliseconds( 1 ) );
		}
		return false;
	};
	ASSERT_TRUE( drainThrough( first->generation ) );
	session->setEventNotifier( [&] { ++notified; } );
	const auto waitNotified = [&]( int count ) {
		const auto deadline = MonotonicClock::now() + Seconds( 1 );
		while ( notified.load() < count && MonotonicClock::now() < deadline )
			Sys::sleep( Milliseconds( 1 ) );
		return notified.load();
	};
	const auto waitNewer = [&]( Uint64 generation ) {
		return waitForSnapshot( session, [generation]( const TerminalSnapshot& snapshot ) {
			return snapshot.generation > generation;
		} );
	};

	// New output after a drain is announced.
	session->write( "b" );
	EXPECT_EQ( 1, waitNotified( 1 ) );
	auto second = waitNewer( first->generation );
	ASSERT_TRUE( second != nullptr );

	// More output while the announced events wait to be drained is not announced again.
	session->write( "c" );
	auto third = waitNewer( second->generation );
	ASSERT_TRUE( third != nullptr );
	Sys::sleep( Milliseconds( 20 ) );
	EXPECT_EQ( 1, notified.load() );

	// Draining makes the next event announce again.
	ASSERT_TRUE( drainThrough( third->generation ) );
	// Relative: an event queued late into the queue being drained announces once more.
	const int announced = notified.load();
	session->write( "d" );
	EXPECT_EQ( announced + 1, waitNotified( announced + 1 ) );
	ASSERT_TRUE( waitNewer( third->generation ) != nullptr );

	session->setEventNotifier( {} );
	session->shutdown();
}
