#include "utest.hpp"
#include <atomic>
#include <eepp/graphics/image.hpp>
#include <eepp/scene/node.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/inifile.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/tools/keybindingsconfig.hpp>
#include <eepp/ui/tools/uidocfindreplace.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextedit.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <thread>

#include "../../tools/ecode/builddiagnosticlines.hpp"
#include "../../tools/ecode/keybindingshelper.cpp"

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::Tools;
using namespace EE::UI::Doc;
using namespace EE::Scene;
using namespace EE::System;

UTEST( UICodeEditor, AsyncLoadDispatchesDocumentEventsOnTheMainThread ) {
	UIApplication app( WindowSettings{ 320, 240, "Async load events", WindowStyle::Hidden } );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* editor = UICodeEditor::New();
	editor->setParent( app.getUI()->getRoot() );
	std::atomic<int> events{ 0 };
	std::atomic<int> workerEvents{ 0 };
	auto record = [&]( const Event* ) {
		++events;
		if ( !EE::Window::Engine::isMainThread() )
			++workerEvents;
	};
	editor->on( Event::OnCursorPosChange, record );
	editor->on( Event::OnSelectionChanged, record );
	editor->on( Event::OnDocumentReset, record );

	const std::string slash = FileSystem::getOSSlash();
	const std::string path = Sys::getProcessPath() + "assets" + slash + "textformat" + slash +
							 "english.utf8.crlf.nobom.txt";
	auto pool = ThreadPool::createShared( 1 );
	std::atomic<bool> loaded{ false };
	ASSERT_TRUE( editor->loadAsyncFromFile(
		path, pool, [&]( std::shared_ptr<TextDocument>, bool success ) { loaded = success; } ) );
	// The document resets on the worker; the editor must handle that on the main thread.
	pool.reset();
	EXPECT_EQ( workerEvents.load(), 0 );
	Clock clock;
	while ( ( !loaded || events.load() == 0 ) && clock.getElapsedTime() < Seconds( 5 ) )
		app.runFrame();
	EXPECT_TRUE( loaded.load() );
	EXPECT_GT( events.load(), 0 );
	EXPECT_EQ( workerEvents.load(), 0 );
}

UTEST( UICodeEditor, WorkerNotificationIsDroppedAfterTheEditorSwitchesDocuments ) {
	UIApplication app(
		WindowSettings{ 320, 240, "Deferred document events", WindowStyle::Hidden } );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* editor = UICodeEditor::New();
	editor->setParent( app.getUI()->getRoot() );
	auto first = std::make_shared<TextDocument>();
	auto second = std::make_shared<TextDocument>();
	editor->setDocument( first );
	app.runFrame();
	std::vector<const TextDocument*> resets;
	editor->on( Event::OnDocumentReset, [&]( const Event* event ) {
		resets.push_back( static_cast<const DocEvent*>( event )->getDoc() );
	} );

	// The first document resets on a worker; the editor moves to the second before the frame.
	std::thread worker( [&] { first->reset(); } );
	worker.join();
	editor->setDocument( second );
	for ( int i = 0; i < 3; ++i )
		app.runFrame();
	EXPECT_TRUE( resets.empty() );

	// Without a switch, the forwarded notification arrives for the document that reset.
	std::thread again( [&] { second->reset(); } );
	again.join();
	for ( int i = 0; i < 3; ++i )
		app.runFrame();
	ASSERT_EQ( resets.size(), 1u );
	EXPECT_TRUE( resets[0] == second.get() );

	// A notification for the old document still pending does not hide one for the new document:
	// reset the old one on a worker, switch, reset the new one on a worker, one frame.
	resets.clear();
	editor->setDocument( first );
	app.runFrame();
	std::thread oldReset( [&] { first->reset(); } );
	oldReset.join();
	editor->setDocument( second );
	std::thread newReset( [&] { second->reset(); } );
	newReset.join();
	app.runFrame();
	ASSERT_EQ( resets.size(), 1u );
	EXPECT_TRUE( resets[0] == second.get() );

	// A reset listener that switches documents: the rest of the old document's notifications
	// (a reset also reports a cursor and a selection change) are not delivered for the new one.
	editor->setDocument( first );
	app.runFrame();
	resets.clear();
	int selectionChanges = 0;
	bool switchOnReset = true;
	editor->on( Event::OnDocumentReset, [&]( const Event* ) {
		if ( switchOnReset ) {
			switchOnReset = false;
			editor->setDocument( second );
		}
	} );
	editor->on( Event::OnSelectionChanged, [&]( const Event* ) { ++selectionChanges; } );
	std::thread switching( [&] { first->reset(); } );
	switching.join();
	app.runFrame();
	ASSERT_EQ( resets.size(), 1u );
	EXPECT_TRUE( resets[0] == first.get() );
	EXPECT_TRUE( editor->getDocumentRef() == second );
	EXPECT_EQ( 0, selectionChanges );
}

UTEST( UICodeEditor, WorkerNotificationSurvivesTheEditorLeavingADestroyedScene ) {
	UIApplication app(
		WindowSettings{ 320, 240, "Deferred document events scenes", WindowStyle::Hidden } );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* embedded = UISceneNode::New();
	embedded->setParent( app.getUI()->getRoot() );
	auto document = std::make_shared<TextDocument>();
	auto* editor = UICodeEditor::New();
	editor->setParent( embedded->getRoot() );
	editor->setDocument( document );
	app.runFrame();
	int resets = 0;
	editor->on( Event::OnDocumentReset, [&]( const Event* ) { ++resets; } );

	// Recorded while the editor is in the embedded scene; that scene is destroyed after the
	// editor leaves it, before anything was delivered.
	std::thread worker( [&] { document->reset(); } );
	worker.join();
	editor->setParent( app.getUI()->getRoot() );
	eeDelete( embedded );
	for ( int i = 0; i < 3; ++i )
		app.runFrame();
	EXPECT_EQ( 1, resets );

	// And later notifications still arrive.
	std::thread again( [&] { document->reset(); } );
	again.join();
	for ( int i = 0; i < 3; ++i )
		app.runFrame();
	EXPECT_EQ( 2, resets );
}

UTEST( UICodeEditor, WorkerNotificationIsDroppedWhenTheEditorIsDestroyedInAnotherScene ) {
	UIApplication app(
		WindowSettings{ 320, 240, "Deferred document events lifetime", WindowStyle::Hidden } );
	ASSERT_TRUE( app.getUI() != nullptr );
	// Another scene in the same window, as an embedded document's: a widget may move between
	// those, never between windows.
	auto* secondary = UISceneNode::New();
	secondary->setParent( app.getUI()->getRoot() );
	auto document = std::make_shared<TextDocument>();
	auto* editor = UICodeEditor::New();
	editor->setParent( app.getUI()->getRoot() );
	editor->setDocument( document );
	app.runFrame();

	// Queued in the first scene; the editor then moves to the second, whose destruction of it
	// cannot remove actions from the first. Run under a memory checker, a callback that reaches
	// the destroyed editor shows as an invalid read.
	std::thread worker( [&] {
		document->reset();
		document->setSelection( TextPosition{ 0, 0 } );
	} );
	worker.join();
	editor->setParent( secondary->getRoot() );
	eeDelete( editor );
	for ( int i = 0; i < 3; ++i )
		app.runFrame();

	// A new editor at the same address cannot receive them either.
	auto* replacement = UICodeEditor::New();
	replacement->setParent( app.getUI()->getRoot() );
	int resets = 0;
	replacement->on( Event::OnDocumentReset, [&]( const Event* ) { ++resets; } );
	for ( int i = 0; i < 3; ++i )
		app.runFrame();
	EXPECT_EQ( 0, resets );
}

UTEST( UICodeEditor, EmulatedPrimarySelectionFlushesAndClearsWithItsOwner ) {
	UIApplication app( WindowSettings{ 320, 240, "Emulated primary selection" } );
	auto* clipboard = app.getWindow()->getClipboard();
	ASSERT_FALSE( clipboard->supportsPrimarySelection() );
	auto* editor = UICodeEditor::New();
	editor->setParent( app.getUI()->getRoot() );
	editor->setFocus();
	auto& document = editor->getDocument();
	document.textInput( "editor selection" );
	document.selectAll();
	EXPECT_FALSE( clipboard->hasPrimarySelection() );
	EXPECT_STDSTREQ( "editor selection", clipboard->getPrimarySelectionPasteText() );

	auto* input = UITextInput::New();
	input->setParent( app.getUI()->getRoot() );
	input->setText( "input selection" );
	input->getDocument().selectAll();
	EXPECT_STDSTREQ( "editor selection", clipboard->getPrimarySelectionPasteText() );
	document.setSelection( TextPosition{ 0, 0 } );
	EXPECT_FALSE( clipboard->hasPrimarySelection() );

	input->setFocus();
	input->getDocument().setSelection( TextPosition{ 0, 0 } );
	input->getDocument().selectAll();
	EXPECT_STDSTREQ( "input selection", clipboard->getPrimarySelectionPasteText() );
	input->setMode( UITextInput::TextInputMode::Password );
	EXPECT_FALSE( clipboard->hasPrimarySelection() );
}

UTEST( UICodeEditor, FindReplaceBindsOwnerAndRestoresPlainScene ) {
	UIApplication app(
		WindowSettings( 320, 240, "Find Replace Scene Context", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr );
	UICodeEditor* editor;
	{
		auto context = app.getUI()->makeCurrent();
		editor = UICodeEditor::New();
	}
	SceneNode plainScene( app.getWindow() );
	auto* manager = SceneManager::instance();
	{
		auto context = plainScene.makeCurrent();
		editor->setFindReplaceEnabled( false );
		editor->showFindReplace();
		EXPECT_TRUE( editor->getFindReplace() == nullptr );
		EXPECT_EQ( manager->getCurrentSceneNode(), &plainScene );
		EXPECT_TRUE( manager->getUISceneNode() == nullptr );

		editor->setFindReplaceEnabled( true );
		bool shownInOwnerScene = false;
		auto showConnection = editor->connect( Event::OnShowFindReplace, [&]( const Event* ) {
			shownInOwnerScene = manager->getCurrentSceneNode() == app.getUI();
		} );
		editor->showFindReplace();
		ASSERT_TRUE( editor->getFindReplace() != nullptr );
		EXPECT_EQ( editor->getFindReplace()->getUISceneNode(), app.getUI() );
		// Find/replace queues its initial show until its layout has completed an update.
		app.getUI()->update( Time::Zero );
		EXPECT_TRUE( shownInOwnerScene );
		EXPECT_EQ( manager->getCurrentSceneNode(), &plainScene );
		EXPECT_TRUE( manager->getUISceneNode() == nullptr );
	}
	EXPECT_EQ( manager->getCurrentSceneNode(), app.getUI() );
}

class TestableCodeEditor : public UICodeEditor {
  public:
	TestableCodeEditor() : UICodeEditor() {}

	bool isLongestLineWidthDirtyForTest() const { return mLongestLineWidthDirty; }

	void clearLongestLineWidthDirtyForTest() { mLongestLineWidthDirty = false; }

	TextRanges getHighlightWordCacheForTest() {
		Lock l( mHighlightWordCacheMutex );
		return mHighlightWordCache;
	}

	void clearHighlightWordCacheForTest() {
		Lock l( mHighlightWordCacheMutex );
		mHighlightWordCache.clear();
	}
};

template <typename Predicate>
static bool waitForCondition( Predicate&& predicate, const Time& timeout = Seconds( 10 ) ) {
	Clock clock;
	while ( !predicate() && clock.getElapsedTime() < timeout )
		Sys::sleep( Milliseconds( 1 ) );
	return predicate();
}

static bool waitForThreadPool( const std::shared_ptr<ThreadPool>& threadPool ) {
	auto completed = std::make_shared<std::atomic_bool>( false );
	threadPool->run( [completed] { completed->store( true, std::memory_order_release ); } );
	return waitForCondition( [completed] { return completed->load( std::memory_order_acquire ); } );
}

static void dispatchDebouncedEditorWork() {
	Sys::sleep( Milliseconds( 20 ) );
	SceneManager::instance()->update();
}

UTEST( UICodeEditor, CursorShapesDrawOneCellWithoutChangingBlinkTime ) {
	class CursorEditor : public UICodeEditor {
	  public:
		using UICodeEditor::drawCursor;
	};

	UIApplication app(
		WindowSettings( 160, 100, "Editor Cursor Shape", WindowStyle::Default ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.5f ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr && app.getWindow()->isOpen() );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* editor = eeNew( CursorEditor, () );
	editor->setParent( app.getUI()->getRoot() );
	editor->setCaretColor( Color::White );
	editor->setCursorBlinkTime( Milliseconds( 250 ) );
	editor->resetCursor();

	auto* window = app.getWindow();
	window->setClearColor( Color::Black );
	const Vector2f origin( 20.f, 12.f );
	const auto x = static_cast<Uint32>( origin.x );
	const auto y =
		static_cast<Uint32>( origin.y + editor->getLineOffset() + editor->getFontHeight() / 2 );
	ASSERT_GT( editor->getGlyphWidth(), 5.f );
	const auto cell = static_cast<Uint32>( editor->getGlyphWidth() );

	EXPECT_TRUE( editor->getCursorShape() == UICodeEditor::CursorShape::Bar );
	window->clear();
	editor->drawCursor( origin, editor->getLineHeight(), { 0, 0 } );
	auto bar = window->getFrontBufferImage();
	EXPECT_GT( bar.getPixel( x, y ).r, 0 );
	EXPECT_EQ( 0, bar.getPixel( x + 4, y ).r );

	// An empty line has no following glyph; it should still have a full block.
	editor->setCursorShape( UICodeEditor::CursorShape::Block );
	EXPECT_TRUE( editor->getCursorBlinkTime() == Milliseconds( 250 ) );
	window->clear();
	editor->drawCursor( origin, editor->getLineHeight(), { 0, 0 } );
	auto block = window->getFrontBufferImage();
	EXPECT_GT( block.getPixel( x + cell - 1, y ).r, 0 );
	EXPECT_LT( block.getPixel( x, y ).r, bar.getPixel( x, y ).r );
	EXPECT_EQ( 0, block.getPixel( x + cell + 1, y ).r );

	editor->setCursorShape( UICodeEditor::CursorShape::Underline );
	EXPECT_TRUE( editor->getCursorBlinkTime() == Milliseconds( 250 ) );
	window->clear();
	editor->drawCursor( origin, editor->getLineHeight(), { 0, 0 } );
	auto underline = window->getFrontBufferImage();
	const auto bottom = static_cast<Uint32>( origin.y + editor->getLineOffset() +
											 editor->getFontHeight() - 2 );
	EXPECT_EQ( 0, underline.getPixel( x, y ).r );
	EXPECT_GT( underline.getPixel( x + cell - 1, bottom ).r, 0 );
	EXPECT_EQ( 0, underline.getPixel( x + cell + 1, bottom ).r );

	editor->setLocked( true );
	window->clear();
	editor->drawCursor( origin, editor->getLineHeight(), { 0, 0 } );
	EXPECT_EQ( 0, window->getFrontBufferImage().getPixel( x, bottom ).r );
}

UTEST( UICodeEditor, AdditionalColumnRulersDrawWithoutChangingWrapping ) {
	UIApplication app(
		WindowSettings( 320, 160, "Editor Column Rulers", WindowStyle::Default ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.5f ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr && app.getWindow()->isOpen() );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* editor = UICodeEditor::New();
	editor->setParent( app.getUI()->getRoot() );
	editor->setPixelsSize( { 320, 160 } );
	editor->setShowLineNumber( false );
	editor->setCursorVisible( false );
	auto scheme = SyntaxColorScheme::getDefaultDark();
	scheme.setEditorSyntaxStyle( SyntaxStyleTypes::LineBreakColumn, { Color( 255, 255, 255, 128 ) } );
	editor->setColorScheme( scheme );
	editor->setLineBreakingColumn( 12 );
	editor->setLineWrapMode( LineWrapMode::Letter );
	editor->setLineWrapType( LineWrapType::LineBreakingColumn );
	editor->getDocument().textInput( "abcdefghijklmnopqrstuvwxyz" );

	auto* window = app.getWindow();
	window->setClearColor( Color::Black );
	window->clear();
	editor->draw();
	auto before = window->getFrontBufferImage();
	const auto wrappedLines = editor->getDocumentView().getVisibleLinesCount();
	ASSERT_GT( wrappedLines, 1U );
	const auto pixelAtColumn = [editor]( Uint32 column ) {
		return static_cast<Uint32>(
			std::round( editor->getScreenScroll().x + editor->getGlyphWidth() * column ) );
	};
	constexpr Uint32 y = 130;

	editor->setColumnRulers( { 18, 6, 12, 6, 0 } );
	window->clear();
	editor->draw();
	auto after = window->getFrontBufferImage();
	EXPECT_GT( after.getPixel( pixelAtColumn( 6 ), y ).r,
			   before.getPixel( pixelAtColumn( 6 ), y ).r );
	EXPECT_GT( after.getPixel( pixelAtColumn( 18 ), y ).r,
			   before.getPixel( pixelAtColumn( 18 ), y ).r );
	EXPECT_EQ( before.getPixel( pixelAtColumn( 12 ), y ).r,
			   after.getPixel( pixelAtColumn( 12 ), y ).r );
	EXPECT_EQ( after.getPixel( pixelAtColumn( 12 ), y ).r,
			   after.getPixel( pixelAtColumn( 6 ), y ).r );
	EXPECT_EQ( 12U, editor->getLineBreakingColumn() );
	EXPECT_EQ( wrappedLines, editor->getDocumentView().getVisibleLinesCount() );

	editor->setColumnRulers( {} );
	window->clear();
	editor->draw();
	EXPECT_EQ( before.getPixel( pixelAtColumn( 6 ), y ).r,
			   window->getFrontBufferImage().getPixel( pixelAtColumn( 6 ), y ).r );
}

UTEST( UICodeEditor, MinimapUsesSolidPixelRowsAtFractionalDensity ) {
	class MinimapEditor : public UICodeEditor {
	  public:
		using UICodeEditor::drawMinimap;

		using UICodeEditor::getMinimapRect;
	};

	// Xvfb needs a single-sample window; use EEPP_MSAA=4 for native GPU coverage.
	UIApplication app(
		WindowSettings( 320, 160, "Minimap Pixel Coverage", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.5f ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr && app.getWindow()->isOpen() );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* editor = eeNew( MinimapEditor, () );
	editor->setPixelsSize( { 320, 160 } );
	editor->setVerticalScrollBarEnabled( false );
	editor->setHorizontalScrollBarEnabled( false );
	editor->showMinimap( true );
	auto config = editor->getMinimapConfig();
	config.maxPercentWidth = 1.f;
	editor->setMinimapConfig( config );
	auto scheme = SyntaxColorScheme::getDefaultDark();
	scheme.setSyntaxStyle( SyntaxStyleTypes::Normal, { Color::White } );
	scheme.setEditorSyntaxStyle( SyntaxStyleTypes::MinimapBackground, { Color::Black } );
	scheme.setEditorSyntaxStyle( SyntaxStyleTypes::MinimapVisibleArea, { Color::Transparent } );
	scheme.setEditorSyntaxStyle( SyntaxStyleTypes::MinimapCurrentLine, { Color::Transparent } );
	editor->setColorScheme( scheme );
	String text;
	for ( int width = 1; width <= 32; ++width ) {
		text.append( String( width, 'x' ) );
		text.append( "\n" );
	}
	editor->getDocument().textInput( text );
	for ( size_t line = 0; line < editor->getDocument().linesCount(); ++line )
		editor->getDocument().getHighlighter()->getLine( line );
	app.getWindow()->setClearColor( Color::Black );
	app.getWindow()->clear();
	editor->drawMinimap( {}, { 0, 32 }, { VisibleIndex{ 0 }, VisibleIndex{ 1 } } );
	auto image = app.getWindow()->getFrontBufferImage();
	const auto left = static_cast<Uint32>( editor->getMinimapRect( {} ).round().Left + 8 );
	for ( Uint32 line = 0; line < 32; ++line ) {
		for ( Uint32 x = 0; x <= 32; ++x ) {
			for ( Uint32 row = 0; row < 3; ++row ) {
				const auto pixel = image.getPixel( left + x, line * 3 + row );
				const bool ink = x <= line && row < 2;
				EXPECT_EQ( ink ? 127 : 0, pixel.r );
				EXPECT_EQ( pixel.r, pixel.g );
				EXPECT_EQ( pixel.r, pixel.b );
			}
		}
	}
}

// The minimap holds the highlighter and document locks while it draws its lines. Workers that take
// them must not deadlock with it, and plugins must be called without them.
UTEST( UICodeEditor, MinimapDrawsWhileWorkersUseTheDocument ) {
	class MinimapEditor : public UICodeEditor {
	  public:
		using UICodeEditor::drawMinimap;
	};

	class LockProbePlugin : public UICodeEditorPlugin {
	  public:
		std::string getId() override { return "lockprobe"; }
		std::string getTitle() override { return "Lock probe"; }
		std::string getDescription() override { return "Lock probe"; }
		bool isReady() const override { return true; }
		void onRegister( UICodeEditor* ) override {}
		void onUnregister( UICodeEditor* ) override {}

		void minimapDrawBefore( UICodeEditor* editor, const DocumentLineRange&,
								const DocumentViewLineRange&, const Vector2f&, const Vector2f&,
								const Float&, const Float&, const DrawTextRangesFn& ) override {
			probe( editor );
		}

		void minimapDrawAfter( UICodeEditor* editor, const DocumentLineRange&,
							   const DocumentViewLineRange&, const Vector2f&, const Vector2f&,
							   const Float&, const Float&, const DrawTextRangesFn& ) override {
			probe( editor );
		}

		void probe( UICodeEditor* editor ) {
			++calls;
			auto& mutex = editor->getDocument().getHighlighter()->getLinesMutex();
			// The mutexes are recursive: only another thread can tell whether they are held.
			// Retry, since a background highlight can hold them for a moment.
			std::thread( [&] {
				Clock clock;
				while ( !mutex.tryLock() ) {
					if ( clock.getElapsedTime() > Seconds( 1 ) ) {
						++held;
						return;
					}
					Sys::sleep( Milliseconds( 1 ) );
				}
				mutex.unlock();
			} ).join();
		}

		int calls{ 0 };
		int held{ 0 };
	};

	UIApplication app( WindowSettings{ 320, 240, "Minimap locks", WindowStyle::Hidden } );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* editor = eeNew( MinimapEditor, () );
	editor->setParent( app.getUI()->getRoot() );
	editor->setPixelsSize( { 320, 240 } );
	editor->showMinimap( true );
	auto& doc = editor->getDocument();
	doc.setSyntaxDefinition( SyntaxDefinitionManager::instance()->getByLSPName( "cpp" ) );
	String text;
	for ( int i = 0; i < 100; ++i )
		text.append( "int value = 1; // comment\n" );
	doc.textInput( text );
	auto* highlighter = doc.getHighlighter();
	const auto draw = [&] {
		editor->drawMinimap( {}, { 0, 100 }, { VisibleIndex{ 0 }, VisibleIndex{ 20 } } );
	};

	LockProbePlugin plugin;
	editor->registerPlugin( &plugin );
	draw();
	editor->unregisterPlugin( &plugin );
	EXPECT_EQ( plugin.calls, 2 );
	EXPECT_EQ( plugin.held, 0 );

	std::atomic<bool> stop{ false };
	std::atomic<int> merged{ 0 };
	std::atomic<int> read{ 0 };
	std::thread highlight( [&] {
		for ( size_t line = 0; !stop; line = ( line + 1 ) % 100 ) {
			highlighter->mergeLine( line, highlighter->tokenizeLine( line ) );
			++merged;
			std::this_thread::yield();
		}
	} );
	std::thread reader( [&] {
		String buffer;
		while ( !stop ) {
			doc.getTextToBuffer( { { 0, 0 }, { 99, 0 } }, buffer );
			++read;
			std::this_thread::yield();
		}
	} );
	// How many draws fit in this time depends on the machine: only require that all of them
	// advance.
	Clock clock;
	int draws = 0;
	while ( ( draws < 200 && clock.getElapsedTime() < Seconds( 1 ) ) ||
			( ( !merged || !read ) && clock.getElapsedTime() < Seconds( 30 ) ) ) {
		draw();
		++draws;
	}
	stop = true;
	highlight.join();
	reader.join();
	EXPECT_GT( draws, 0 );
	EXPECT_GT( merged.load(), 0 );
	EXPECT_GT( read.load(), 0 );
}

static String makeLargeMarkdownDocument() {
	constexpr size_t blockCount = 16384;
	String text;
	text.reserve( blockCount * 80 );
	for ( size_t i = 0; i < blockCount; ++i ) {
		text.append( "## Heading\nInline `code` and ``span``.\n```cpp\nvalue\n```\n" );
	}
	text.append( "unique-final-token\n" );
	return text;
}

UTEST( SyntaxColorScheme, CopiesShareStorageAndDetachOnMutation ) {
	auto defaults = SyntaxColorScheme::getDefaultDark();
	auto copy = defaults;
	EXPECT_TRUE( &defaults.getSyntaxStyle( SyntaxStyleTypes::Keyword ) ==
				 &copy.getSyntaxStyle( SyntaxStyleTypes::Keyword ) );

	const auto defaultKeyword = defaults.getSyntaxStyle( SyntaxStyleTypes::Keyword ).color;
	copy.setSyntaxStyle( SyntaxStyleTypes::Keyword, SyntaxColorScheme::Style{ Color::Red } );
	EXPECT_TRUE( copy.getSyntaxStyle( SyntaxStyleTypes::Keyword ).color == Color::Red );
	EXPECT_TRUE( defaults.getSyntaxStyle( SyntaxStyleTypes::Keyword ).color == defaultKeyword );
	EXPECT_TRUE( &defaults.getSyntaxStyle( SyntaxStyleTypes::Keyword ) !=
				 &copy.getSyntaxStyle( SyntaxStyleTypes::Keyword ) );
}

UTEST( SyntaxDefinitionManager, ManyLanguageExtensionCacheInvalidatesOnAdd ) {
	auto* manager = SyntaxDefinitionManager::instance();
	const std::string extension( ".eepp-many-languages-cache-test" );
	const std::string preDefinitionExtension( ".eepp-many-languages-predefinition-cache-test" );

	EXPECT_FALSE( manager->extensionCanRepresentManyLanguages( extension ) );
	manager->add( { "EEPP Cache Test A", { extension }, {} } );
	EXPECT_FALSE( manager->extensionCanRepresentManyLanguages( extension ) );
	manager->add( { "EEPP Cache Test B", { extension }, {} } );
	EXPECT_TRUE( manager->extensionCanRepresentManyLanguages( extension ) );
	EXPECT_TRUE( manager->extensionCanRepresentManyLanguages( extension ) );

	manager->add( { "EEPP Cache Test C", { preDefinitionExtension }, {} } );
	EXPECT_FALSE( manager->extensionCanRepresentManyLanguages( preDefinitionExtension ) );
	manager->addPreDefinition( { "EEPP Cache Test PreDefinition",
								 []() -> SyntaxDefinition& {
									 return SyntaxDefinitionManager::instance()->add(
										 { "EEPP Cache Test PreDefinition", {}, {} } );
								 },
								 { preDefinitionExtension } } );
	EXPECT_TRUE( manager->extensionCanRepresentManyLanguages( preDefinitionExtension ) );
}

UTEST( MainThreadLifetime, InvalidatedCallbacksDoNotRun ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - main thread lifetime test" } );
	int owner = 42;
	MainThreadLifetime<int> lifetime( &owner, app.getUI() );
	auto weak = lifetime.weakHandle();
	bool called = false;
	weak.run( [&called]( int* ) { called = true; } );
	lifetime.invalidate();
	SceneManager::instance()->update();
	EXPECT_FALSE( called );
}

UTEST( MainThreadLifetime, LiveCallbacksReceiveOwner ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - main thread lifetime test" } );
	int owner = 42;
	MainThreadLifetime<int> lifetime( &owner, app.getUI() );
	int value = 0;
	lifetime.weakHandle().run( [&value]( int* object ) { value = *object; } );
	SceneManager::instance()->update();
	EXPECT_EQ( 42, value );
}

UTEST( MainThreadLifetime, DispatcherCanBeAttachedAfterConstruction ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - deferred dispatcher test" } );
	int owner = 42;
	MainThreadLifetime<int> lifetime( &owner, nullptr );
	bool called = false;
	lifetime.weakHandle().run( [&called]( int* ) { called = true; } );
	SceneManager::instance()->update();
	EXPECT_FALSE( called );

	lifetime.setDispatcher( app.getUI() );
	lifetime.weakHandle().run( [&called]( int* ) { called = true; } );
	SceneManager::instance()->update();
	EXPECT_TRUE( called );
}

UTEST( UICodeEditor, SubclassesReportTheCodeEditorType ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - code editor type test" } );
	// isType() must not dispatch to the subclass's getType(): a text edit is a code editor.
	auto* textEdit = UITextEdit::New();
	textEdit->setParent( app.getUI()->getRoot() );
	EXPECT_TRUE( textEdit->isType( UI_TYPE_TEXTEDIT ) );
	EXPECT_TRUE( textEdit->isType( UI_TYPE_CODEEDITOR ) );
	auto* subclass = eeNew( TestableCodeEditor, () );
	subclass->setParent( app.getUI()->getRoot() );
	EXPECT_TRUE( subclass->isType( UI_TYPE_CODEEDITOR ) );
}

UTEST( UICodeEditor, DefersLongestLineMeasurementForLargeChanges ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - deferred longest line test" } );
	auto* editor = eeNew( TestableCodeEditor, () );
	editor->setPixelsSize( 160, 80 );
	editor->setParent( app.getUI()->getRoot() );
	editor->setFindLongestLineWidthUpdateFrequency( Time::Zero );
	app.getUI()->flushDirtyStyleAndLayout();
	editor->setLineWrapMode( LineWrapMode::NoWrap );
	EXPECT_EQ( LineWrapMode::NoWrap, editor->getLineWrapMode() );
	editor->clearLongestLineWidthDirtyForTest();

	String text;
	for ( size_t i = 0; i < 64; ++i )
		text += i == 32 ? String( 256, 'x' ) + "\n" : "short\n";
	editor->getDocument().textInput( text );

	EXPECT_TRUE( editor->isLongestLineWidthDirtyForTest() );

	editor->clearLongestLineWidthDirtyForTest();
	editor->getDocument().insert( 0, { 0, 0 }, "!" );
	EXPECT_FALSE( editor->isLongestLineWidthDirtyForTest() );

	editor->getDocument().reset();
	editor->clearLongestLineWidthDirtyForTest();
	editor->getDocument().textInput( String( 4097, 'x' ) );
	EXPECT_TRUE( editor->isLongestLineWidthDirtyForTest() );

	editor->clearLongestLineWidthDirtyForTest();
	editor->getDocument().insert( 0, { 0, 0 }, "!" );
	EXPECT_TRUE( editor->isLongestLineWidthDirtyForTest() );

	eeDelete( editor );
}

UTEST( UICodeEditor, AsyncHighlightRejectsStaleResultsAfterLargePaste ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - async highlight test" } );
	auto threadPool = ThreadPool::createShared( 1 );
	app.getUI()->setThreadPool( threadPool );
	auto* editor = eeNew( TestableCodeEditor, () );
	editor->setParent( app.getUI()->getRoot() );
	editor->getDocument().textInput( makeLargeMarkdownDocument() );

	editor->clearHighlightWordCacheForTest();
	editor->setHighlightWord( { "`" } );
	dispatchDebouncedEditorWork();
	ASSERT_TRUE( waitForThreadPool( threadPool ) );

	// The old result is already queued for the main thread. Changing the query before pumping that
	// callback must make the result stale and leave the cache untouched.
	editor->setHighlightWord( { "unique-final-token" } );
	SceneManager::instance()->update();
	EXPECT_TRUE( editor->getHighlightWordCacheForTest().empty() );

	dispatchDebouncedEditorWork();
	ASSERT_TRUE( waitForThreadPool( threadPool ) );
	SceneManager::instance()->update();
	auto ranges = editor->getHighlightWordCacheForTest();
	ASSERT_EQ( size_t{ 1 }, ranges.size() );

	// Reproduce the #956 workload: a fresh multiline paste followed by rapid literal backtick
	// queries while an earlier highlight scan can still be publishing its result.
	for ( size_t i = 0; i < 4; ++i ) {
		editor->setHighlightWord( { "`" } );
		dispatchDebouncedEditorWork();
		editor->setHighlightWord( { "``" } );
		editor->setHighlightWord( { "```" } );
		dispatchDebouncedEditorWork();
		ASSERT_TRUE( waitForThreadPool( threadPool ) );
		SceneManager::instance()->update();
	}

	EXPECT_STDSTREQ( "```", editor->getHighlightWord().text.toUtf8() );
	auto expected = editor->getDocument().findAll( "```" ).ranges();
	EXPECT_TRUE( expected == editor->getHighlightWordCacheForTest() );

	eeDelete( editor );
	app.getUI()->setThreadPool( nullptr );
	threadPool.reset();
}

UTEST( UICodeEditor, AsyncHighlightSurvivesEditorDestruction ) {
	UIApplication app( WindowSettings{ 320, 240, "eepp - async highlight destruction test" } );
	auto threadPool = ThreadPool::createShared( 1 );
	app.getUI()->setThreadPool( threadPool );
	std::atomic_bool blockerStarted{ false };
	std::atomic_bool releaseBlocker{ false };
	threadPool->run( [&] {
		blockerStarted.store( true, std::memory_order_release );
		while ( !releaseBlocker.load( std::memory_order_acquire ) )
			Sys::sleep( Milliseconds( 1 ) );
	} );
	const bool started =
		waitForCondition( [&] { return blockerStarted.load( std::memory_order_acquire ); } );
	if ( !started )
		releaseBlocker.store( true, std::memory_order_release );
	ASSERT_TRUE( started );

	auto* editor = eeNew( TestableCodeEditor, () );
	editor->setParent( app.getUI()->getRoot() );
	editor->getDocument().textInput( makeLargeMarkdownDocument() );

	editor->setHighlightWord( { "missing-highlight-value" } );
	dispatchDebouncedEditorWork();
	const Uint64 tag = reinterpret_cast<Uint64>( editor );
	const bool searchQueued = threadPool->existsTagInQueue( tag );
	releaseBlocker.store( true, std::memory_order_release );
	ASSERT_TRUE( searchQueued );
	ASSERT_TRUE( waitForCondition( [&] { return !threadPool->existsTagInQueue( tag ); } ) );
	eeDelete( editor );

	app.getUI()->setThreadPool( nullptr );
	threadPool.reset();
	SceneManager::instance()->update();
}

UTEST( UICodeEditor, DefaultKeybindingCacheTracksConfiguredModifiers ) {
	const Uint32 originalDefaultModifier = KeyMod::getDefaultModifier();
	const Uint32 originalSecondaryModifier = KeyMod::getDefaultSecondaryModifier();

	auto defaultBindings = UICodeEditor::getDefaultKeybindings();
	const auto& defaultShortcutMap = defaultBindings->getShortcutMap();
	auto copy = defaultShortcutMap.find( KeyBindings::Shortcut{ KEY_C, originalDefaultModifier } );
	EXPECT_TRUE( copy != defaultShortcutMap.end() );
	if ( copy != defaultShortcutMap.end() )
		EXPECT_STREQ( "copy", copy->second.c_str() );

	KeyMod::setDefaultModifier( KEYMOD_LALT );
	KeyMod::setDefaultSecondaryModifier( KEYMOD_META );
	auto reconfiguredBindings = UICodeEditor::getDefaultKeybindings();
	const auto& reconfiguredShortcutMap = reconfiguredBindings->getShortcutMap();
	copy = reconfiguredShortcutMap.find( KeyBindings::Shortcut{ KEY_C, KEYMOD_LALT } );
	EXPECT_TRUE( copy != reconfiguredShortcutMap.end() );
	if ( copy != reconfiguredShortcutMap.end() )
		EXPECT_STREQ( "copy", copy->second.c_str() );

	KeyMod::setDefaultModifier( originalDefaultModifier );
	KeyMod::setDefaultSecondaryModifier( originalSecondaryModifier );
	auto restoredBindings = UICodeEditor::getDefaultKeybindings();
	const auto& restoredShortcutMap = restoredBindings->getShortcutMap();
	copy = restoredShortcutMap.find( KeyBindings::Shortcut{ KEY_C, originalDefaultModifier } );
	EXPECT_TRUE( copy != restoredShortcutMap.end() );
	if ( copy != restoredShortcutMap.end() )
		EXPECT_STREQ( "copy", copy->second.c_str() );
}

static const std::string userCode = R"objcpp(#import "common.h"
#import <cmath>
#import <gdiplus.h>
#import <iostream>
#import <vector>
#import <windows.h>

@interface test () {
  struct DrawSineWave {
    struct AppState {
      int width = 800;
      int height = 600;
      Gdiplus::GdiplusStartupInput gdiplusStartupInput;
      ULONG_PTR gdiplusToken;
    };
    static void Draw(HDC hdc, int width, int height) {

      if (width <= 0 || height <= 0)
        return;

      using namespace Gdiplus;

      Graphics graphics(hdc);
      graphics.SetSmoothingMode(SmoothingModeAntiAlias);

      // Background
      SolidBrush bgBrush(Color(255, 255, 255, 255));
      graphics.FillRectangle(&bgBrush, 0, 0, width, height);

      // Axis
      Pen axisPen(Color(200, 200, 200), 1.0f);
      graphics.DrawLine(&axisPen, 0, height / 2, width, height / 2);

      // Sine wave parameters
      double amplitude = (height - 20) / 2.0;
      double midY = height / 2.0;
      double period = width;
      double twoPi = 6.283185307179586;

      // Build points
      std::vector<PointF> pts;
      double step = 0.25; // smaller step for smoother curve
      for (double x = 0; x < width; x += step) {
        double t = x / period;
        double y = midY - amplitude * std::sin(twoPi * t);
        pts.push_back(PointF(static_cast<REAL>(x), static_cast<REAL>(y)));
      }

      // Draw sine wave
      Pen sinePen(Color(0, 120, 215), 2.0f);
      if (!pts.empty()) {
        graphics.DrawLines(&sinePen, pts.data(), static_cast<INT>(pts.size()));
      }
    }
}
@end

OF_APPLICATION_DELEGATE(test)

@implementation test
- (void)applicationDidFinishLaunching:(OFNotification *)notification {
  HINSTANCE hInstance = GetModuleHandle(nullptr);
  DrawSineWave::Setup(hInstance, SW_SHOW);
  [OFApplication terminate];
}
@end
)objcpp";

#define VERIFY_CONSISTENCY( editor )                                                            \
	{                                                                                           \
		const DocumentView& view = editor->getDocumentView();                                   \
		TextDocument& doc = editor->getDocument();                                              \
		if ( !view.isOneToOne() ) {                                                             \
			EXPECT_EQ( (size_t)doc.linesCount(), view.getDocLineToVisibleIndex().size() );      \
			EXPECT_EQ( (size_t)doc.linesCount(), view.getVisibleLinesOffset().size() );         \
			size_t expectedVisibleCount = 0;                                                    \
			for ( Int64 i = 0; i < (Int64)doc.linesCount(); i++ ) {                             \
				if ( view.isLineVisible( i ) ) {                                                \
					EXPECT_NE( (Int64)VisibleIndex::invalid, (Int64)view.toVisibleIndex( i ) ); \
					Int64 startIdx = (Int64)view.toVisibleIndex( i );                           \
					Int64 endIdx = (Int64)view.toVisibleIndex( i, true );                       \
					expectedVisibleCount += ( endIdx - startIdx + 1 );                          \
				} else {                                                                        \
					EXPECT_EQ( (Int64)VisibleIndex::invalid, (Int64)view.toVisibleIndex( i ) ); \
				}                                                                               \
			}                                                                                   \
			EXPECT_EQ( expectedVisibleCount, view.getVisibleLinesCount() );                     \
		}                                                                                       \
	}

UTEST( KeybindingsHelper, PreservesUserShortcutWhenAddingBinding ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - KeybindingsHelper Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	const std::string path = Sys::getTempPath() + "eepp_keybindingshelper.cfg";
	const std::string statePath = Sys::getTempPath() + "eepp_keybindingshelper_state.cfg";
	FileSystem::fileRemove( path );
	FileSystem::fileRemove( statePath );

	IniFile ini( path, false );
	IniFile iniState( statePath, false );
	const std::string group( "editor" );
	const std::string modD( "mod+d" );
	const std::string modX( "mod+x" );
	const std::string modE( "mod+e" );
	ini.setValue( group, modD, std::string( "duplicate-line-or-selection" ) );
	ini.setValue( group, modX, std::string( "cut" ) );
	ini.setValue( group, modE, std::string( "show-markdown-preview" ) );

	std::unordered_map<std::string, std::string> keybindings;
	std::unordered_map<std::string, std::string> invertedKeybindings;
	const KeyBindings::ShortcutMap defaultKeybindings{
		{ { KEY_D, KeyMod::getDefaultModifier() }, "select-word" },
		{ { KEY_X, KeyMod::getDefaultModifier() }, "cut" },
	};

	ecode::KeybindingsHelper::updateKeybindings( ini, group, app.getWindow()->getInput(),
												 keybindings, invertedKeybindings,
												 defaultKeybindings, false, {}, iniState );

	ASSERT_TRUE( keybindings.find( modD ) != keybindings.end() );
	const std::string savedModD = ini.getValue( group, modD, "" );
	EXPECT_STREQ( keybindings[modD].c_str(), "duplicate-line-or-selection" );
	EXPECT_STREQ( savedModD.c_str(), "duplicate-line-or-selection" );
	EXPECT_STREQ( invertedKeybindings["duplicate-line-or-selection"].c_str(), modD.c_str() );

	FileSystem::fileRemove( path );
	FileSystem::fileRemove( statePath );
}

UTEST( KeybindingsHelper, RestoresMissingCommandWhenShortcutIsFree ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - KeybindingsHelper Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	const std::string path = Sys::getTempPath() + "eepp_keybindingshelper_restore.cfg";
	const std::string statePath = Sys::getTempPath() + "eepp_keybindingshelper_restore_state.cfg";
	FileSystem::fileRemove( path );
	FileSystem::fileRemove( statePath );

	IniFile ini( path, false );
	IniFile iniState( statePath, false );
	const std::string group( "editor" );
	const std::string modD( "mod+d" );
	const std::string modX( "mod+x" );
	ini.setValue( group, modX, std::string( "cut" ) );

	std::unordered_map<std::string, std::string> keybindings;
	std::unordered_map<std::string, std::string> invertedKeybindings;
	const KeyBindings::ShortcutMap defaultKeybindings{
		{ { KEY_D, KeyMod::getDefaultModifier() }, "select-word" },
		{ { KEY_X, KeyMod::getDefaultModifier() }, "cut" },
	};

	ecode::KeybindingsHelper::updateKeybindings( ini, group, app.getWindow()->getInput(),
												 keybindings, invertedKeybindings,
												 defaultKeybindings, false, {}, iniState );

	ASSERT_TRUE( keybindings.find( modD ) != keybindings.end() );
	const std::string savedModD = ini.getValue( group, modD, "" );
	EXPECT_STREQ( keybindings[modD].c_str(), "select-word" );
	EXPECT_STREQ( savedModD.c_str(), "select-word" );
	EXPECT_STREQ( invertedKeybindings["select-word"].c_str(), modD.c_str() );

	FileSystem::fileRemove( path );
	FileSystem::fileRemove( statePath );
}

UTEST( UICodeEditor, DocumentViewStressTest ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Stress Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	auto* editor = UICodeEditor::New();
	editor->setParent( (Node*)app.getUI() );
	editor->setPixelsSize( 800, 600 );
	editor->getDocument().setSyntaxDefinition(
		SyntaxDefinitionManager::instance()->getByLanguageName( "C++" ) );

	auto resetEditor = [&]() {
		editor->getDocument().selectAll();
		editor->getDocument().deleteSelection();
		editor->getDocument().textInput( userCode );
		editor->getDocument().getFoldRangeService().findRegionsNative();
		editor->unfoldAll();
	};

	// --- SCENARIO 1: Folding Only (No Wrap) ---
	editor->setLineWrapMode( LineWrapMode::NoWrap );
	resetEditor();

	// Fold everything
	editor->foldAll();
	VERIFY_CONSISTENCY( editor );

	// Delete while folded (should unfold affected)
	editor->getDocument().setSelection( { { 2, 0 }, { 10, 0 } } );
	editor->getDocument().deleteSelection();
	VERIFY_CONSISTENCY( editor );
	editor->getDocument().undo();
	VERIFY_CONSISTENCY( editor );

	// Insert text in the middle of a folded region
	editor->foldAll();
	editor->getDocument().setSelection( { { 5, 5 }, { 5, 5 } } );
	editor->getDocument().textInput( "STRESS_TEST" ); // Should unfold line 5
	VERIFY_CONSISTENCY( editor );

	// --- SCENARIO 2: Wrapping Only (No Folds) ---
	resetEditor();
	editor->setLineWrapMode( LineWrapMode::Letter );
	editor->setPixelsSize( 100, 600 ); // Force lots of wraps
	VERIFY_CONSISTENCY( editor );

	// Multi-line delete with wraps
	editor->getDocument().setSelection( { { 1, 5 }, { 4, 2 } } );
	editor->getDocument().deleteSelection();
	VERIFY_CONSISTENCY( editor );
	editor->getDocument().undo();
	VERIFY_CONSISTENCY( editor );

	// --- SCENARIO 3: Folding + Wrapping ---
	resetEditor();
	editor->setLineWrapMode( LineWrapMode::Letter );
	editor->setPixelsSize( 100, 600 );
	editor->foldAll();
	VERIFY_CONSISTENCY( editor );

	// Delete range straddling multiple folded regions with wraps
	// userCode has folds starting at lines: 1, 2, 3, 7
	editor->getDocument().setSelection( { { 0, 0 }, { 12, 0 } } );
	editor->getDocument().deleteSelection();
	VERIFY_CONSISTENCY( editor );
	editor->getDocument().undo();
	VERIFY_CONSISTENCY( editor );

	// Random heavy operations
	resetEditor();
	editor->setLineWrapMode( LineWrapMode::Word );
	editor->setPixelsSize( 200, 600 );

	for ( int i = 0; i < 5; i++ ) {
		editor->foldAll();
		editor->getDocument().setSelection( { { i * 2, 0 }, { i * 2 + 1, 5 } } );
		editor->getDocument().textInput( "RANDOM_INSERTION\nMORE_LINES\n" );
		VERIFY_CONSISTENCY( editor );
		editor->unfoldAll();
		VERIFY_CONSISTENCY( editor );
	}

	// Final check: Delete everything
	editor->getDocument().selectAll();
	editor->getDocument().deleteSelection();
	VERIFY_CONSISTENCY( editor );
	editor->getDocument().undo();
	VERIFY_CONSISTENCY( editor );
}

UTEST( UICodeEditor, FoldingCrashReproduction ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Reproduce Crash", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash() ) );

	auto* editor = UICodeEditor::New();
	editor->setParent( (Node*)app.getUI() );
	editor->setPixelsSize( 800, 600 );

	editor->getDocument().setSyntaxDefinition(
		SyntaxDefinitionManager::instance()->getByLanguageName( "C++" ) );
	editor->getDocument().textInput( userCode );

	// Wait for folding regions to be updated
	editor->getDocument().getFoldRangeService().findRegionsNative();

	// Try to reproduce the sequence that crashed:
	// 1. Fold regions
	editor->foldAll();

	// 2. Select everything and delete
	editor->getDocument().selectAll();
	editor->getDocument().deleteSelection();

	// 3. Undo
	editor->getDocument().undo();

	// 4. Unfold all
	editor->unfoldAll();

	// Another sequence: select range straddling folded region and delete
	editor->getDocument().textInput( userCode );
	editor->getDocument().getFoldRangeService().findRegionsNative();
	auto regions = editor->getDocument().getFoldRangeService().getFoldingRegions();

	if ( !regions.empty() ) {
		auto firstRegionLine = regions.begin()->first;
		auto firstRegionRange = regions.begin()->second;

		editor->fold( firstRegionLine );

		// Select from before the folded region to after
		TextRange sel( { firstRegionLine, 0 }, { firstRegionRange.end().line() + 1, 0 } );
		editor->getDocument().setSelection( sel );
		editor->getDocument().deleteSelection();
		editor->getDocument().undo();
	}
}

UTEST( UICodeEditor, ReproduceFoldingCrash ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Reproduce Crash", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash() ) );

	auto* editor = UICodeEditor::New();
	editor->setParent( (Node*)app.getUI() );
	editor->setPixelsSize( 800, 600 );

	auto languages = SyntaxDefinitionManager::instance()->getLanguageNames();
	editor->getDocument().setSyntaxDefinition(
		SyntaxDefinitionManager::instance()->getByLanguageName( "C++" ) );
	editor->getDocument().textInput( userCode );

	// Wait for folding regions to be updated
	editor->getDocument().getFoldRangeService().findRegionsNative();

	auto regions = editor->getDocument().getFoldRangeService().getFoldingRegions();

	// Brute force: Try all combinations of folded regions
	size_t numRegions = regions.size();
	if ( numRegions > 8 )
		numRegions = 8; // Limit for speed

	for ( size_t i = 0; i < ( (size_t)1 << numRegions ); ++i ) {
		editor->getDocument().resetUndoRedo();
		editor->getDocument().resetSelection();
		editor->unfoldAll();

		size_t idx = 0;
		for ( auto const& [line, range] : regions ) {
			if ( ( i >> idx ) & 1 ) {
				editor->fold( line );
			}
			if ( ++idx >= numRegions )
				break;
		}

		// Try various selections and deletions
		idx = 0;
		for ( auto const& [line, range] : regions ) {
			// Selection from before the folded region to after
			TextRange sel( { line, 0 }, { range.end().line() + 1, 0 } );
			editor->getDocument().setSelection( sel );
			editor->getDocument().deleteSelection();
			editor->getDocument().undo();

			// Selection starting inside the folded region
			if ( range.end().line() > line ) {
				TextRange sel2( { line + 1, 0 }, { range.end().line() + 1, 0 } );
				editor->getDocument().setSelection( sel2 );
				editor->getDocument().deleteSelection();
				editor->getDocument().undo();
			}

			if ( ++idx >= numRegions )
				break;
		}

		// Also try foldAll then select everything and delete
		editor->foldAll();
		editor->getDocument().selectAll();
		editor->getDocument().deleteSelection();
		editor->getDocument().undo();
	}
}

UTEST( KeybindingsHelper, UnboundStateSurvivesOlderEditorRestorationUntilExplicitlyRemoved ) {
	const auto path = Sys::getTempPath() + "eepp_portable_unbound.cfg";
	IniFile ini( path, false ), state( "", false );
	ini.setValue( "editor.state", "unbound", R"(["copy"])" );
	const std::unordered_map<std::string, std::string> defaults{ { "ctrl+c", "copy" },
																 { "ctrl+v", "paste" } };
	std::unordered_map<std::string, std::string> runtime;
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor", nullptr, runtime, defaults, false,
												 {}, state );
	EXPECT_FALSE( runtime.count( "ctrl+c" ) );
	EXPECT_TRUE( runtime["ctrl+v"] == "paste" );
	IniFile reopened( path );
	ecode::KeybindingsHelper::updateKeybindings( reopened, "editor", nullptr, runtime, defaults,
												 false, {}, state );
	EXPECT_FALSE( runtime.count( "ctrl+c" ) );
	// Older versions ignore state and restore defaults into their usual plain section.
	reopened.setValue( "editor", "ctrl+c", "copy" );
	ASSERT_TRUE( reopened.writeFile() );
	reopened = IniFile( path );
	ecode::KeybindingsHelper::updateKeybindings( reopened, "editor", nullptr, runtime, defaults,
												 false, {}, state );
	EXPECT_FALSE( runtime.count( "ctrl+c" ) );
	EXPECT_TRUE( reopened.getValue( "editor.state", "unbound" ) == R"(["copy"])" );
	// Manual re-enabling requires both removing the unbound entry and assigning a shortcut.
	reopened.deleteValue( "editor.state", "unbound" );
	reopened.setValue( "editor", "ctrl+k", "copy" );
	ecode::KeybindingsHelper::updateKeybindings( reopened, "editor", nullptr, runtime, defaults,
												 false, {}, state );
	EXPECT_TRUE( runtime["ctrl+k"] == "copy" );
	EXPECT_FALSE( runtime.count( "ctrl+c" ) );
	EXPECT_EQ( IniFile::noID, reopened.findKey( "editor.state" ) );
	EXPECT_EQ( 0u, state.getNumKeys() );
	FileSystem::fileRemove( path );
}

UTEST( KeybindingsHelper, StatefulMouseBindingsUseTheSamePortableFormat ) {
	IniFile ini( "", false ), state( "", false );
	ini.setValue( "editor_mouse_bindings", "mod+mouseleft", "go-to-definition" );
	ini.setValue( "editor_mouse_bindings.state", "unbound", R"(["select-word"])" );
	const MouseBindings::ShortcutMap defaults{
		{ { MouseAction::Click, EE_BUTTON_LMASK, KEYMOD_CTRL }, "select-word" } };
	std::unordered_map<std::string, std::string> runtime, inverted;
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor_mouse_bindings", nullptr, runtime,
												 inverted, defaults, false, {}, state );
	EXPECT_EQ( 1u, runtime.size() );
	EXPECT_TRUE( runtime["mod+mouseleft"] == "go-to-definition" );
	EXPECT_TRUE( inverted["go-to-definition"] == "mod+mouseleft" );
}

UTEST( KeybindingsHelper, FirstRunWritesPlainDefaultsAndReloadsThem ) {
	const auto path = Sys::getTempPath() + "eepp_first_run_keybindings.cfg";
	FileSystem::fileRemove( path );
	IniFile ini( path, false ), state( "", false );
	const std::unordered_map<std::string, std::string> defaults{
		{ "return", "new-line" },
		{ "backspace", "delete-to-previous-char" },
		{ "mod+w", "close-tab" },
		{ "mod+f4", "close-tab" } };
	std::unordered_map<std::string, std::string> runtime;
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor", nullptr, runtime, defaults, false,
												 {}, state );
	EXPECT_TRUE( runtime == defaults );
	IniFile saved( path );
	for ( const auto& [shortcut, command] : defaults )
		EXPECT_TRUE( saved.getValue( "editor", shortcut ) == command );
	EXPECT_EQ( IniFile::noID, saved.findKey( "editor.state" ) );
	EXPECT_EQ( 0u, state.getNumKeys() );
	ecode::KeybindingsHelper::updateKeybindings( saved, "editor", nullptr, runtime, defaults, false,
												 {}, state );
	EXPECT_TRUE( runtime == defaults );
	FileSystem::fileRemove( path );
}

UTEST( KeybindingsHelper, InvalidStateArraysLeaveAllContextsUntouched ) {
	for ( const char* context :
		  { "editor", "global_search", "document_search", "statusbar", "editor_mouse_bindings" } ) {
		for ( const char* key : { "order", "unbound" } ) {
			for ( const char* invalid : { "", "{}", "null", "[false]", R"([""])" } ) {
				IniFile ini( "", false );
				ini.setValue( context, "ctrl+c", "copy" );
				ini.setValue( std::string( context ) + ".state", key, invalid );
				std::string error;
				EXPECT_FALSE( ecode::KeybindingsHelper::validate( ini, error ) );
				EXPECT_FALSE( error.empty() );
				KeybindingsConfig::Section section;
				section.bindings["ctrl+k"] = { "keep", 1 };
				EXPECT_FALSE( KeybindingsConfig::readSection( ini, context, section ) );
				EXPECT_EQ( 1u, section.bindings.size() );
				EXPECT_TRUE( section.bindings.at( "ctrl+k" ).command == "keep" );
			}
		}
	}
}

UTEST( KeybindingsHelper, DefaultRecoveryDoesNotOverwriteEquivalentPhysicalShortcut ) {
	UIApplication app( WindowSettings{ 320, 240, "resolved shortcut recovery" } );
	IniFile ini( "", false ), state( "", false );
	const auto physical = KeyMod::getDefaultModifierString() + "+c";
	ini.setValue( "editor", physical, "custom-command" );
	const std::unordered_map<std::string, std::string> defaults{ { "mod+c", "copy" } };
	std::unordered_map<std::string, std::string> runtime;
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor", app.getWindow()->getInput(),
												 runtime, defaults, false, {}, state, false );
	EXPECT_EQ( 1u, runtime.size() );
	EXPECT_TRUE( runtime.at( physical ) == "custom-command" );
	EXPECT_FALSE( ini.keyValueExists( "editor", "mod+c" ) );
}

UTEST( KeybindingsHelper, SparseFilesRecoverOrdinaryEnterBeforeKeypadAndModifiedAlternatives ) {
	UIApplication app( WindowSettings{ 320, 240, "recover essential editing keys" } );
	IniFile ini( "", false ), state( "", false );
	ini.setValue( "editor", "mod+s", "save-doc" );
	std::unordered_map<std::string, std::string> runtime, inverted;
	const auto& defaults = UICodeEditor::getDefaultKeybindings()->getShortcutMap();
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor", app.getWindow()->getInput(),
												 runtime, inverted, defaults, false, {}, state,
												 false );
	KeyBindings installed( app.getWindow()->getInput() );
	installed.addKeybindsStringUnordered( runtime );
	EXPECT_TRUE( installed.getCommandFromKeyBind( { KEY_RETURN, KEYMOD_NONE } ) == "new-line" );
	EXPECT_TRUE( installed.getCommandFromKeyBind( { KEY_BACKSPACE, KEYMOD_NONE } ) ==
				 "delete-to-previous-char" );
	// An explicitly assigned alternative remains authoritative; recovery never extends it.
	IniFile custom( "", false );
	custom.setValue( "editor", "mod+j", "new-line" );
	ecode::KeybindingsHelper::updateKeybindings( custom, "editor", app.getWindow()->getInput(),
												 runtime, inverted, defaults, false, {}, state,
												 false );
	EXPECT_TRUE( runtime.at( "mod+j" ) == "new-line" );
	EXPECT_FALSE( runtime.count( "return" ) );
}

UTEST( KeybindingsHelper, VersionMigrationDoesNotOverwriteAnAliasOfTheDestination ) {
	UIApplication app( WindowSettings{ 320, 240, "resolved shortcut migration" } );
	IniFile ini( "", false ), state( "", false );
	const auto physical = KeyMod::getDefaultModifierString() + "+c";
	ini.setValue( "editor", physical, "custom-command" );
	ini.setValue( "editor", "f10", "copy" );
	const std::unordered_map<std::string, std::string> defaults{ { "mod+c", "copy" } };
	std::unordered_map<std::string, std::string> runtime;
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor", app.getWindow()->getInput(),
												 runtime, defaults, true, { { "copy", "f10" } },
												 state, false );
	EXPECT_TRUE( runtime.at( physical ) == "custom-command" );
	EXPECT_TRUE( runtime.at( "f10" ) == "copy" );
	EXPECT_EQ( 0u, state.getNumKeys() );
}

UTEST( KeybindingsHelper,
	   ValidationRejectsUnknownKeysAndResolvedConflictsBeforeChangingModifiers ) {
	UIApplication app( WindowSettings{ 320, 240, "validate physical shortcuts" } );
	auto* input = app.getWindow()->getInput();
	const auto original = KeyMod::getDefaultModifier();
	IniFile ini( "", false );
	ini.setValue( "modifier", "mod", "meta" );
	ini.setValue( "modifier", "mod2", "alt" );
	ini.setValue( "editor", "mod+c", "copy" );
	std::string error;
	EXPECT_TRUE( ecode::KeybindingsHelper::validate( ini, error, input ) );
	ini.setValue( "editor", "meta+c", "cut" );
	EXPECT_FALSE( ecode::KeybindingsHelper::validate( ini, error, input ) );
	EXPECT_TRUE( error.find( "Conflicting shortcut" ) != std::string::npos );
	ini.setValue( "editor", "meta+c", "copy" );
	EXPECT_TRUE( ecode::KeybindingsHelper::validate( ini, error, input ) );
	ini.setValue( "document_search", "mod+this-key-does-not-exist", "repeat-find" );
	EXPECT_FALSE( ecode::KeybindingsHelper::validate( ini, error, input ) );
	EXPECT_TRUE( error.find( "Invalid shortcut" ) != std::string::npos );
	EXPECT_EQ( original, KeyMod::getDefaultModifier() );
	ini.deleteKey( "document_search" );
	ini.setValue( "modifier", "mod2", "meta" );
	EXPECT_FALSE( ecode::KeybindingsHelper::validate( ini, error, input ) );
	ini.setValue( "modifier", "mod", "typo" );
	EXPECT_FALSE( ecode::KeybindingsHelper::validate( ini, error, input ) );
}

UTEST( KeybindingsHelper, DefaultFallbackRequiresNoWritableConfiguration ) {
	const auto path = Sys::getTempPath() + "eepp_readonly_fallback.cfg";
	IniFile ini( path, false ), state( "", false );
	ini.setValue( "editor.state", "unbound", "malformed" );
	ASSERT_TRUE( ini.writeFile() );
	std::string error;
	EXPECT_FALSE( ecode::KeybindingsHelper::validate( ini, error ) );
	IniFile defaultsOnly( "", false );
	std::unordered_map<std::string, std::string> runtime;
	const std::unordered_map<std::string, std::string> defaults{
		{ "return", "new-line" }, { "backspace", "delete-to-previous-char" }, { "mod+s", "save" } };
	ecode::KeybindingsHelper::updateKeybindings( defaultsOnly, "editor", nullptr, runtime, defaults,
												 false, {}, state, false );
	EXPECT_TRUE( runtime == defaults );
	IniFile untouched( path );
	EXPECT_TRUE( untouched.getValue( "editor.state", "unbound" ) == "malformed" );
	EXPECT_EQ( 0u, state.getNumKeys() );
	FileSystem::fileRemove( path );
}

UTEST( KeybindingsHelper, FailedBindingSaveDoesNotMarkAVersionMigrationComplete ) {
	IniFile ini( "", false ), state( "", false );
	ini.setValue( "editor", "f10", "copy" );
	std::unordered_map<std::string, std::string> runtime;
	const std::unordered_map<std::string, std::string> defaults{ { "f11", "copy" } };
	ecode::KeybindingsHelper::updateKeybindings( ini, "editor", nullptr, runtime, defaults, true,
												 { { "copy", "f10" } }, state );
	EXPECT_TRUE( runtime.at( "f11" ) == "copy" );
	EXPECT_FALSE( state.keyValueExists( "migrated_keybindings_editor", "copy" ) );
}

UTEST( KeybindingsHelper, TerminalMigrationPreservesAliasesUnbindingsAndExistingContext ) {
	IniFile ini( "", false );
	KeybindingsConfig::Section editor;
	editor.bindings["f10"] = { "terminal-find", 2 };
	editor.bindings["f11"] = { "terminal-find", 1 };
	editor.bindings["mod+c"] = { "copy", 1 };
	editor.unbound.emplace_back( "terminal-rename" );
	KeybindingsConfig::writeSection( ini, "editor", editor );
	const KeyBindings::ShortcutMap legacy{
		{ { KEY_F, KEYMOD_CTRL | KEYMOD_SHIFT }, "terminal-find" },
		{ { KEY_S, KEYMOD_CTRL | KEYMOD_ALT }, "terminal-rename" } };
	ecode::KeybindingsHelper::migrateTerminalKeybindings( ini, legacy );
	KeybindingsConfig::Section terminal;
	ASSERT_TRUE( KeybindingsConfig::readSection( ini, "terminal", terminal ) );
	EXPECT_EQ( 2u, terminal.bindings.size() );
	EXPECT_TRUE( terminal.orderedBindings( "terminal-find" ) ==
				 std::vector<std::string>( { "f11", "f10" } ) );
	EXPECT_TRUE( terminal.isUnbound( "terminal-rename" ) );
	terminal.bindings.clear();
	terminal.bindings["f12"] = { "terminal-find", 1 };
	KeybindingsConfig::writeSection( ini, "terminal", terminal );
	ecode::KeybindingsHelper::migrateTerminalKeybindings( ini, legacy );
	ASSERT_TRUE( KeybindingsConfig::readSection( ini, "terminal", terminal ) );
	EXPECT_EQ( 1u, terminal.bindings.size() );
	EXPECT_TRUE( terminal.bindings.at( "f12" ).command == "terminal-find" );
}

UTEST( BuildDiagnostics, RetainsErrorsOnlyOnUnchangedLines ) {
	ecode::BuildDiagnosticLines diagnostics;
	diagnostics.add( 2, "first" );
	diagnostics.add( 5, "second" );
	diagnostics.apply( { 2, 2, 0, false }, false );
	ASSERT_EQ( 1u, diagnostics.lines().size() );
	diagnostics.apply( { 3, 3, 2, true }, false );
	EXPECT_EQ( 7, diagnostics.lines().begin()->first );
	diagnostics.apply( { 4, 6, 0, true }, false );
	EXPECT_EQ( 5, diagnostics.lines().begin()->first );
}

UTEST( BuildDiagnostics, DoesNotRestoreErrorsForLinesEditedDuringBuild ) {
	ecode::BuildDiagnosticLines diagnostics;
	diagnostics.apply( { 1, 1, 2, true }, true );
	diagnostics.apply( { 4, 4, 0, false }, true );
	diagnostics.add( 2, "line edited after moving" );
	diagnostics.add( 4, "line still valid" );
	diagnostics.add( 4, "duplicate" );
	diagnostics.finish();
	ASSERT_EQ( 1u, diagnostics.lines().size() );
	EXPECT_EQ( 6, diagnostics.lines().begin()->first );
	EXPECT_TRUE( diagnostics.lines().begin()->second.message == "line still valid" );
}

UTEST( BuildDiagnostics, WholeLineDeletionPreservesFollowingError ) {
	ecode::BuildDiagnosticLines diagnostics;
	diagnostics.add( 3, "removed" );
	diagnostics.add( 4, "following" );
	diagnostics.apply( { 2, 4, 0, true }, false );
	ASSERT_EQ( 1u, diagnostics.lines().size() );
	EXPECT_EQ( 2, diagnostics.lines().begin()->first );
	EXPECT_TRUE( diagnostics.lines().begin()->second.message == "following" );
}

UTEST( BuildDiagnostics, OriginalBuildLineSurvivesEditsBeforeAndAfterResults ) {
	ecode::BuildDiagnosticLines diagnostics;
	diagnostics.apply( { 2, 2, 1, true }, true );
	diagnostics.add( 10, "earlier error" );
	diagnostics.add( 11, "selected error" );
	diagnostics.finish();

	// The selected error moves onto an earlier issue's original build line.
	diagnostics.apply( { 9, 11, 0, false }, false );
	ASSERT_EQ( 1u, diagnostics.lines().size() );
	EXPECT_EQ( 10, diagnostics.lines().begin()->first );
	EXPECT_EQ( 11, diagnostics.lines().begin()->second.buildLine );
	EXPECT_TRUE( diagnostics.lines().begin()->second.message == "selected error" );

	diagnostics.apply( { 10, 10, 0, false }, false );
	EXPECT_TRUE( diagnostics.lines().empty() );
}

UTEST( BuildDiagnostics, InvalidatedFileRejectsLateResults ) {
	ecode::BuildDiagnosticLines diagnostics;
	diagnostics.add( 0, "previous" );
	diagnostics.invalidate();
	diagnostics.add( 0, "late" );
	EXPECT_TRUE( diagnostics.lines().empty() );
}
