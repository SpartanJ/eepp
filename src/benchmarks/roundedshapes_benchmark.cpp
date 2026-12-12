#include "../tests/unit_tests/utest.hpp"
#include <cstdio>
#include <eepp/config.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

// Counters defined with the global operator new replacement in
// accessibility_dormant_benchmark.cpp; they count this thread's allocations only. That
// replacement cannot coexist with the debug memory manager, so a debug build has no counters
// and reports no allocation figures.
#ifndef EE_MEMORY_MANAGER
namespace BenchmarkAllocations {
extern thread_local bool tCountAllocations;
extern thread_local Uint64 tAllocations;
extern thread_local Uint64 tAllocatedBytes;
} // namespace BenchmarkAllocations
#define EE_BENCH_COUNTS_ALLOCATIONS
#endif

namespace {

struct FrameStats {
	double msPerFrame{ 0 };
	double allocationsPerFrame{ 0 };
	double bytesPerFrame{ 0 };
	bool countedAllocations{ false };
};

/** Runs @p frames frames of @p frame, waiting for the GPU after each, and reports the mean
 * wall time and this thread's heap allocations per frame. */
template <typename Frame> FrameStats measureFrames( int frames, const Frame& frame ) {
#ifdef EE_BENCH_COUNTS_ALLOCATIONS
	using namespace BenchmarkAllocations;
	tAllocations = 0;
	tAllocatedBytes = 0;
	tCountAllocations = true;
#endif
	Clock clock;
	for ( int i = 0; i < frames; ++i ) {
		frame( i );
		GLi->waitForIdle();
	}
	FrameStats stats;
	stats.msPerFrame = clock.getElapsedTime().asMilliseconds() / frames;
#ifdef EE_BENCH_COUNTS_ALLOCATIONS
	tCountAllocations = false;
	stats.allocationsPerFrame = static_cast<double>( tAllocations ) / frames;
	stats.bytesPerFrame = static_cast<double>( tAllocatedBytes ) / frames;
	stats.countedAllocations = true;
#endif
	return stats;
}

void report( const char* name, const FrameStats& stats ) {
	if ( !stats.countedAllocations ) {
		std::printf( "ROUNDED_SHAPES %-28s %8.3f ms/frame (allocations are counted in release "
					 "builds only)\n",
					 name, stats.msPerFrame );
		return;
	}
	std::printf( "ROUNDED_SHAPES %-28s %8.3f ms/frame %10.1f allocations/frame %12.1f "
				 "bytes/frame\n",
				 name, stats.msPerFrame, stats.allocationsPerFrame, stats.bytesPerFrame );
}

} // namespace

/** A dense control panel: radio buttons (ring + dot), rounded buttons with borders, round
 * badges, rounded gradient buttons (clipped offscreen) and loaders. Measures the first frame
 * (tessellation), steady redraws, moving every shape (must reuse the cached geometry) and resizing
 * them (rebuilds it). */
UTEST( Benchmark, RoundedShapesFrame ) {
	const int frames =
		std::getenv( "EE_BENCH_FRAMES" ) ? std::atoi( std::getenv( "EE_BENCH_FRAMES" ) ) : 200;
	UIApplication app(
		WindowSettings( 1280, 800, "Rounded shapes benchmark",
						WindowStyle::Default | WindowStyle::Hidden, WindowBackend::Default, 32, {},
						1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ),
		ContextSettings::desktop2D( false, 0 ) );
	ASSERT_NE( app.getUI(), nullptr );
	// Built as a layout so every widget gets the theme and its inline style.
	constexpr int Columns = 40;
	constexpr int Rows = 25;
	std::string layout = "<widget id='container' layout_width='1280px' layout_height='800px'>";
	for ( int row = 0; row < Rows; ++row ) {
		for ( int column = 0; column < Columns; ++column ) {
			const std::string position =
				String::format( "x='%dpx' y='%dpx' ", 4 + column * 32, 4 + row * 32 );
			switch ( ( row + column ) % 5 ) {
				case 0:
					layout += "<RadioButton " + position +
							  ( column % 2 == 0 ? "selected='true' " : "" ) + "/>";
					break;
				case 1:
					layout += "<widget class='box' " + position +
							  "layout_width='28px' layout_height='20px' style='background-color: "
							  "#3daee9; border: 1px solid #ffffff; border-radius: 6px;' />";
					break;
				case 2:
					layout += "<widget class='box' " + position +
							  "layout_width='20px' layout_height='20px' style='background-color: "
							  "#f67400; border-radius: 100%;' />";
					break;
				case 3:
					// A gradient layer reaches the rounded corners: it is drawn offscreen and
					// composited through the background shape.
					layout += "<widget class='box' " + position +
							  "layout_width='28px' layout_height='20px' style='border-radius: 6px; "
							  "background-image: linear-gradient(#cf6165, #b85a5c);' />";
					break;
				default:
					layout += "<Loader " + position +
							  "layout_width='24px' layout_height='24px' outline-thickness='3px' "
							  "indeterminate='false' max-progress='100' progress='70' />";
					break;
			}
		}
	}
	layout += "</widget>";
	app.getUI()->loadLayoutFromString( layout );
	auto* container = app.getUI()->getRoot()->find<UIWidget>( "container" );
	ASSERT_NE( container, nullptr );
	std::vector<UIWidget*> boxes;
	for ( Node* child = container->getFirstChild(); child; child = child->getNextNode() ) {
		if ( child->isWidget() && child->asType<UIWidget>()->hasClass( "box" ) )
			boxes.push_back( child->asType<UIWidget>() );
	}
	const auto drawFrame = [&] {
		app.getUI()->getRoot()->invalidateDraw();
		app.getWindow()->clear();
		app.getUI()->draw();
		GlobalBatchRenderer::instance()->draw();
		app.getWindow()->display();
	};
	// Let the scene apply the inline styles and state changes before measuring.
	for ( int i = 0; i < 3; ++i )
		app.getUI()->update( Milliseconds( 16 ) );
	report( "first frame", measureFrames( 1, [&]( int ) { drawFrame(); } ) );
	// Sanity check that the frame holds the shapes: the round badge at row 0, column 2.
	app.getWindow()->clear();
	app.getUI()->getRoot()->invalidateDraw();
	app.getUI()->draw();
	GlobalBatchRenderer::instance()->draw();
	Image frame = app.getWindow()->getFrontBufferImage();
	if ( const char* path = std::getenv( "EE_BENCH_SAVE_FRAME" ) )
		frame.saveToFile( path, Image::SaveType::PNG );
	const Color badge = frame.getPixel( 78, 14 );
	EXPECT_TRUE( badge.r > 200 && badge.g > 90 && badge.g < 140 && badge.b < 40 );
	report( "steady redraw", measureFrames( frames, [&]( int ) { drawFrame(); } ) );
	report( "move all shapes", measureFrames( frames, [&]( int i ) {
				container->setPixelsPosition( ( i % 7 ) * 0.5f, ( i % 5 ) * 0.5f );
				app.getUI()->update( Time::Zero );
				drawFrame();
			} ) );
	report( "resize rounded boxes", measureFrames( frames, [&]( int i ) {
				for ( auto* box : boxes )
					box->setPixelsSize( box->getPixelsSize().getWidth(), 20.f + ( i % 4 ) );
				app.getUI()->update( Time::Zero );
				drawFrame();
			} ) );
}

/** Immediate-mode Primitives that are tessellated on every call: diagonal lines, triangles with
 * fill antialiasing and rotated rectangles. Measures the per-frame cost and allocations. */
UTEST( Benchmark, PrimitivesFrame ) {
	const int frames =
		std::getenv( "EE_BENCH_FRAMES" ) ? std::atoi( std::getenv( "EE_BENCH_FRAMES" ) ) : 200;
	UIApplication app(
		WindowSettings( 1280, 800, "Primitives benchmark",
						WindowStyle::Default | WindowStyle::Hidden, WindowBackend::Default, 32, {},
						1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ),
		ContextSettings::desktop2D( false, 0 ) );
	ASSERT_NE( app.getUI(), nullptr );
	const auto drawShapes = [&]( int frame, int kind ) {
		app.getWindow()->clear();
		Primitives p;
		p.setColor( Color( 255, 255, 255, 200 ) );
		p.setForceDraw( false );
#ifndef EE_BENCH_LEGACY_PRIMITIVES
		p.setFillAntialiasing( true );
#endif
		for ( int i = 0; i < 1000; ++i ) {
			const Float x = 5.f + ( i % 40 ) * 32.f + ( frame % 3 );
			const Float y = 5.f + ( i / 40 ) * 32.f;
			switch ( kind ) {
				case 0:
					p.drawLine( Line2f( { x, y }, { x + 25, y + 13 } ) );
					p.drawLine( Line2f( { x, y + 20 }, { x + 20, y + 2 } ) );
					break;
				case 1:
					p.drawTriangle( Triangle2f( { x, y }, { x + 12, y + 26 }, { x + 26, y + 4 } ) );
					break;
				default:
					p.drawRectangle( Rectf( x, y, x + 24, y + 16 ), 30.f + frame % 10 );
					break;
			}
		}
		GlobalBatchRenderer::instance()->draw();
		app.getWindow()->display();
	};
	const char* names[] = { "2000 diagonal lines", "1000 triangles", "1000 rotated rects" };
	for ( int kind = 0; kind < 3; ++kind ) {
		drawShapes( 0, kind );
		report( names[kind], measureFrames( frames, [&]( int i ) { drawShapes( i, kind ); } ) );
	}
}
