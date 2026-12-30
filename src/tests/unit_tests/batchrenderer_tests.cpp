#include "utest.hpp"
#include <cstring>
#include <eepp/graphics/batchrenderer.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/graphics/renderer/clippingmask.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

struct MergingGuard {
	bool enabled{ GlobalBatchRenderer::instance()->isMergingEnabled() };
	~MergingGuard() { GlobalBatchRenderer::instance()->setMergingEnabled( enabled ); }
};

/** Draws the scene with and without batch merging. Both must produce the same pixels, because
 * merging may only change how draws are grouped. */
template <typename Scene>
void expectSamePixels( EE::Window::Window* window, const Scene& scene, int* utest_result ) {
	MergingGuard guard;
	Image images[2];
	for ( int merging = 0; merging < 2; ++merging ) {
		GlobalBatchRenderer::instance()->setMergingEnabled( merging == 1 );
		window->clear();
		scene();
		images[merging] = window->getFrontBufferImage();
		window->display();
	}
	ASSERT_GT( images[0].getMemSize(), 0u );
	ASSERT_EQ( images[0].getMemSize(), images[1].getMemSize() );

	bool drewSomething = false;
	const Uint8* pixels = images[0].getPixelsPtr();
	for ( size_t i = 3; i < images[0].getMemSize() && !drewSomething; ++i )
		drewSomething = pixels[i] != pixels[i - 3];
	EXPECT_TRUE( drewSomething );
	EXPECT_EQ( std::memcmp( pixels, images[1].getPixelsPtr(), images[0].getMemSize() ), 0 );
}

void rectangle( const Rectf& rect, const Color& color ) {
	Primitives primitives;
	primitives.setColor( color );
	primitives.drawRectangle( rect );
}

struct BatchFixture {
	EE::Window::Window* window;
	FontTrueTypePtr font;

	explicit BatchFixture( GraphicsLibraryVersion version ) :
		window( Engine::instance()->createWindow(
			WindowSettings( 400, 300, "Batch merging", WindowStyle::Default, WindowBackend::Default,
							32, {}, 1, false, true ),
			ContextSettings( false, 0, 0, version, true, false ) ) ) {
		if ( !window->isOpen() )
			return;
		FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
		font = FontTrueType::New( "batch-font" );
		font->loadFromFile( "../assets/fonts/NotoSans-Regular.ttf" );
		font->setAntialiasing( FontAntialiasing::Grayscale );
	}

	~BatchFixture() {
		font.reset();
		Engine::destroySingleton();
	}
};

/** Desktop Linux offers every renderer. The other platforms are tested with their default one. */
#if EE_PLATFORM == EE_PLATFORM_LINUX
constexpr GraphicsLibraryVersion Renderers[] = { GLv_2, GLv_3, GLv_3CP, GLv_ES2 };
#else
constexpr GraphicsLibraryVersion Renderers[] = { GLv_default };
#endif

} // namespace

UTEST( BatchRenderer, mergingKeepsPixels ) {
	for ( const GraphicsLibraryVersion version : Renderers ) {
		BatchFixture fixture( version );
		ASSERT_TRUE( fixture.window->isOpen() );
		ASSERT_TRUE( fixture.font && fixture.font->loaded() );
		Text label( "Label", fixture.font.get(), 14 );
		Text large( "Large", fixture.font.get(), 30 );
		Text longText( String( std::string( 200, 'm' ) ), fixture.font.get(), 9 );

		expectSamePixels(
			fixture.window,
			[&] {
				// Over the size limit for solids that join text.
				rectangle( { 0, 0, 400, 300 }, Color( 30, 40, 50 ) );
				for ( int i = 0; i < 6; ++i ) {
					const Float y = 5 + i * 22;
					rectangle( { 5, y, 105, y + 20 }, Color( 200, 60, 40 + i * 30, 180 ) );
					label.draw( 10.f, y );
					// Overlaps the text: the order must be kept.
					rectangle( { 20, y + 6, 40, y + 12 }, Color( 0, 255, 0, 120 ) );
				}
				large.draw( 120.f, 10.f );
				label.draw( 120.f, 60.f );
				longText.draw( 0.f, 200.f );
				rectangle( { 0, 205, 380, 270 }, Color( 0, 0, 255, 90 ) );
				label.draw( 150.f, 230.f, { 2.f, 2.f }, 30.f );
			},
			utest_result );
	}
}

UTEST( BatchRenderer, mergingKeepsScissor ) {
	for ( const GraphicsLibraryVersion version : Renderers ) {
		BatchFixture fixture( version );
		ASSERT_TRUE( fixture.window->isOpen() );
		ASSERT_TRUE( fixture.font && fixture.font->loaded() );
		Text label( "Clipped label", fixture.font.get(), 18 );
		ClippingMask* mask = GLi->getClippingMask();

		expectSamePixels(
			fixture.window,
			[&] {
				for ( int i = 0; i < 5; ++i ) {
					const Float y = 10 + i * 30;
					rectangle( { 0, y, 200, y + 25 }, Color( 90, 90, 90 ) );
					// The odd ones fit in the scissor, the even ones are cut by it.
					mask->clipEnable( 10, y, i % 2 ? 190 : 50, i % 2 ? 28 : 12 );
					label.draw( 12.f, y );
					mask->clipEnable( 0, y + 4, 400, 6 );
					rectangle( { 0, y, 300, y + 25 }, Color( 255, 0, 0, 80 ) );
					mask->clipDisable();
					rectangle( { 30, y + 2, 45, y + 10 }, Color( 0, 0, 255, 120 ) );
					mask->clipDisable();
					label.draw( 210.f, y );
				}
				// Nothing drawn inside: the scissor must not leak to the next draw or clear.
				mask->clipEnable( 0, 0, 1, 1 );
				mask->clipDisable();
				rectangle( { 0, 200, 400, 240 }, Color( 255, 255, 0 ) );
			},
			utest_result );
	}
}

UTEST( BatchRenderer, mergingKeepsConnectedPrimitivesAndWidths ) {
	for ( const GraphicsLibraryVersion version : Renderers ) {
		BatchFixture fixture( version );
		ASSERT_TRUE( fixture.window->isOpen() );

		expectSamePixels(
			fixture.window,
			[&] {
				Primitives primitives;
				primitives.setColor( Color( 255, 255, 255 ) );
				// Polygons, fans and loops cannot be concatenated in one draw.
				for ( int i = 0; i < 4; ++i ) {
					const Float x = 10 + i * 90;
					Polygon2f polygon;
					polygon.pushBack( { x, 10 } );
					polygon.pushBack( { x + 60, 20 } );
					polygon.pushBack( { x + 50, 60 } );
					polygon.pushBack( { x + 5, 70 } );
					primitives.setFillMode( DRAW_FILL );
					primitives.drawPolygon( polygon );
					// Again right after, so that nothing else ends the batch between the two.
					polygon.move( { 0, 215 } );
					primitives.drawPolygon( polygon );
					primitives.drawCircle( { x + 30, 110 }, 20 );
					primitives.setLineWidth( 1 + i );
					primitives.setFillMode( DRAW_LINE );
					primitives.drawRectangle( Rectf( x, 150, x + 60, 190 ) );
					primitives.drawLine( { { x, 200 }, { x + 60, 240 } } );
					primitives.drawPoint( { x + 30, 260 }, 2 + i * 3 );
					RectangleDrawable outline( { x, 270 }, { 60, 20 } );
					outline.setColor( Color( 0, 255, 0 ) );
					outline.setFillMode( DRAW_LINE );
					outline.draw();
					outline.draw( { x + 70, 275 }, { 10, 10 } );
				}
			},
			utest_result );
	}
}

UTEST( BatchRenderer, mergingIsSetPerBatch ) {
	BatchFixture fixture( GLv_default );
	ASSERT_TRUE( fixture.window->isOpen() );
	GlobalBatchRenderer* global = GlobalBatchRenderer::instance();
	fixture.window->clear();
	const auto red = [&]( int x ) {
		return static_cast<int>( fixture.window->getFrontBufferImage().getPixel( x, 20 ).r );
	};
	const auto queue = []( BatchRenderer& batch, Float x ) {
		batch.setTexture( nullptr );
		batch.quadsBegin();
		batch.quadsSetColor( Color( 255, 0, 0 ) );
		batch.batchQuad( x, 10, 20, 20 );
	};

	BatchRenderer own;
	EXPECT_TRUE( own.isMergingEnabled() );
	EXPECT_TRUE( global->isMergingEnabled() );

	// Changing a batch draws what it has queued, and leaves the others alone.
	queue( own, 10 );
	EXPECT_EQ( red( 20 ), 0 );
	own.setMergingEnabled( false );
	EXPECT_EQ( red( 20 ), 255 );
	EXPECT_TRUE( global->isMergingEnabled() );

	queue( own, 60 );
	// Follows the global batch, also when it changes after the object was created.
	Primitives primitives;
	EXPECT_FALSE( primitives.getForceDraw() );
	global->setMergingEnabled( false );
	EXPECT_FALSE( own.isMergingEnabled() );
	EXPECT_TRUE( BatchRenderer().isMergingEnabled() );
	EXPECT_EQ( red( 70 ), 0 );
	EXPECT_TRUE( primitives.getForceDraw() );
	primitives.setForceDraw( false );
	EXPECT_FALSE( primitives.getForceDraw() );

	own.setMergingEnabled( true );
	EXPECT_EQ( red( 70 ), 255 );
	EXPECT_FALSE( global->isMergingEnabled() );
	global->setMergingEnabled( true );
}

// A window with its own buffer moves the matrix before it draws. When its content is up to date it
// does not bind the buffer, so nothing else draws what was queued below the window.
UTEST( BatchRenderer, mergingKeepsWhatIsBelowABufferedWindow ) {
	UIApplication app(
		WindowSettings( 400, 300, "Buffered window", WindowStyle::Default, WindowBackend::Default,
						32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() && app.getWindow()->isOpen() );
	// Lighter than the shadow, so that it shows.
	app.getWindow()->setClearColor( RGB( 255, 255, 255 ) );
	UISceneNode* scene = app.getUI();
	scene->enableDrawInvalidation();

	UIWidget* below = UIWidget::New();
	below->setParent( scene->getRoot() );
	below->setPosition( 10, 10 );
	below->setSize( 60, 40 );
	below->setBackgroundColor( Color( 255, 0, 0 ) );

	UIWindow* window =
		UIWindow::NewOpt( UIWindow::SIMPLE_LAYOUT,
						  UIWindow::StyleConfig( UI_WIN_NO_DECORATION | UI_WIN_FRAME_BUFFER ) );
	window->setSize( 100, 80 );
	window->setPosition( 120, 90 );
	window->setBackgroundColor( Color( 0, 0, 255 ) );
	window->show();

	// Fill the buffer of the window, so that the compared frames only composite it.
	for ( int i = 0; i < 3; ++i ) {
		SceneManager::instance()->update( Seconds( 1 ) );
		SceneManager::instance()->draw();
		app.getWindow()->display();
	}

	expectSamePixels( app.getWindow(), [&] { SceneManager::instance()->draw(); }, utest_result );

	// The corners of the shadow are the last thing queued before the window moves the matrix.
	// Drawn again: the capture reads the back buffer, undefined after the swap of the last one.
	app.getWindow()->clear();
	SceneManager::instance()->draw();
	Image image = app.getWindow()->getFrontBufferImage();
	const Color background = image.getPixel( 350, 250 );
	EXPECT_TRUE( image.getPixel( 117, 87 ) != background );
	EXPECT_TRUE( image.getPixel( 222, 87 ) != background );
	EXPECT_TRUE( image.getPixel( 117, 172 ) != background );
	EXPECT_TRUE( image.getPixel( 222, 172 ) != background );
}

UTEST( BatchRenderer, pendingBatchIsDrawnInItsWindow ) {
	const auto create = []( const char* title ) {
		return Engine::instance()->createWindow(
			WindowSettings( 100, 100, title, WindowStyle::Default, WindowBackend::Default, 32, {},
							1, false, true ),
			ContextSettings( false, 0, 0, GLv_default, true, false ) );
	};
	EE::Window::Window* first = create( "First" );
	EE::Window::Window* second = create( "Second" );
	ASSERT_TRUE( first && first->isOpen() && second && second->isOpen() );

	second->clear();
	{
		auto context = Engine::instance()->makeWindowCurrent( first );
		first->clear();
		rectangle( { 10, 10, 50, 50 }, Color( 255, 0, 0 ) );
	}
	GlobalBatchRenderer::instance()->draw();
	EXPECT_EQ( second->getFrontBufferImage().getPixel( 30, 30 ).r, 0 );
	{
		auto context = Engine::instance()->makeWindowCurrent( first );
		EXPECT_EQ( first->getFrontBufferImage().getPixel( 30, 30 ).r, 255 );
	}

	Engine::destroySingleton();
}

UTEST( BatchRenderer, nativeWindowsKeepTheirMatricesAndVertexArrays ) {
	struct EngineGuard {
		~EngineGuard() { Engine::destroySingleton(); }
	};
	for ( const auto version : Renderers ) {
		EngineGuard guard;
		auto* engine = Engine::instance();
		const auto create = [&]( const Sizei& size ) {
			return engine->createWindow(
				WindowSettings( size.x, size.y, "Context-local rendering", WindowStyle::Hidden,
								WindowBackend::Default, 32, {}, 1, false, true ),
				ContextSettings::desktop2D( false, 0, 0, version, true ) );
		};
		auto* first = create( { 140, 100 } );
		ASSERT_TRUE( first && first->isOpen() );
		first->setClearColor( RGB( 0, 0, 0 ) );
		first->clear();
		// Creation must flush this batch before SDL switches away from the first context.
		rectangle( { 10, 10, 40, 40 }, Color::Red );
		auto* second = create( { 260, 180 } );
		ASSERT_TRUE( second && second->isOpen() );
		const auto sample = []( EE::Window::Window* win, int x, int y ) {
			GlobalBatchRenderer::instance()->draw();
			Uint8 rgba[4]{};
			FrameReadback read;
			read.pixels = rgba;
			read.size = { 1, 1 };
			read.stride = sizeof( rgba );
			read.position = { x, int( win->getHeight() ) - 1 - y };
			read.format = FramePixelFormat::RGBA32;
			win->readFrameBuffer( read );
			return rgba[0];
		};
		{
			auto binding = engine->makeWindowCurrent( first );
			EXPECT_EQ( sample( first, 20, 20 ), 255 );
			GLi->pushMatrix();
			GLi->translatef( 60, 0, 0 );
			{
				auto binding2 = engine->makeWindowCurrent( second );
				second->setClearColor( RGB( 0, 0, 0 ) );
				second->clear();
				rectangle( { 10, 10, 40, 40 }, Color::Red );
				EXPECT_EQ( sample( second, 20, 20 ), 255 );
				EXPECT_EQ( sample( second, 80, 20 ), 0 );
			}
			first->clear();
			rectangle( { 10, 10, 40, 40 }, Color::Red );
			EXPECT_EQ( sample( first, 20, 20 ), 0 );
			EXPECT_EQ( sample( first, 80, 20 ), 255 );
			GLi->popMatrix();
		}
		engine->destroyWindow( second );
		second = create( { 220, 160 } );
		ASSERT_TRUE( second && second->isOpen() );
		for ( auto* win : { first, second, first, second } ) {
			auto binding = engine->makeWindowCurrent( win );
			win->setClearColor( RGB( 0, 0, 0 ) );
			win->clear();
			rectangle( { 10, 10, 40, 40 }, Color::Red );
			EXPECT_EQ( sample( win, 20, 20 ), 255 );
			EXPECT_EQ( sample( win, 80, 20 ), 0 );
		}
	}
}

UTEST( BatchRenderer, windowClosedWhileDrawingARotatedNodeFinishesTheDraw ) {
	class ClosingWidget : public UIWidget {
	  public:
		bool closeOnDraw{ false };

		void draw() override {
			UIWidget::draw();
			if ( closeOnDraw )
				getUISceneNode()->getWindow()->close();
		}
	};
	for ( const auto version : Renderers ) {
		UIApplication::Settings settings;
		settings.loadBaseResources = false;
		UIApplication app( WindowSettings( 200, 150, "Close while drawing", WindowStyle::Hidden ),
						   settings, ContextSettings::desktop2D( false, 0, 0, version, true ) );
		ASSERT_TRUE( app.getWindow() && app.getWindow()->isOpen() );
		auto* widget = eeNew( ClosingWidget, () );
		widget->setParent( app.getUI()->getRoot() );
		widget->setSize( 60, 60 );
		widget->setBackgroundColor( Color::Red );
		// Rotated nodes draw between a matrix push and its pop.
		widget->setRotation( 10 );
		app.getUI()->invalidate( nullptr );
		EXPECT_TRUE( app.runFrame() );
		widget->closeOnDraw = true;
		app.getUI()->invalidate( nullptr );
		EXPECT_FALSE( app.runFrame() );
	}
}
