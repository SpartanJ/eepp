#include "utest.h"
#include <algorithm>
#include <eepp/graphics/circledrawable.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/lineargradientdrawable.hpp>
#include <eepp/ui/radialgradientdrawable.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uibackgrounddrawable.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

/** Lays out @p widgets 10px from the top-left of a black 120×80 window at density 1, draws them
 * and reads the frame back. */
Image renderLayout( const std::string& widgets ) {
	UIApplication app(
		WindowSettings{ 120, 80, "Antialiased Shapes Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	app.getUI()->loadLayoutFromString(
		"<vbox layout_width='match_parent' layout_height='match_parent' padding='10px' "
		"style='background-color: #000000;'>" +
		widgets + "</vbox>" );
	app.getUI()->flushDirtyStyleAndLayout();
	app.getWindow()->setClearColor( Color::Black );
	app.getWindow()->clear();
	app.getUI()->draw();
	GlobalBatchRenderer::instance()->draw();
	return app.getWindow()->getFrontBufferImage();
}

/** Counts pixels whose red channel is neither background (black) nor fully covered. */
int partialPixels( Image& image, const Rect& area ) {
	int partial = 0;
	for ( int y = area.Top; y < area.Bottom; ++y ) {
		for ( int x = area.Left; x < area.Right; ++x ) {
			const Uint8 red = image.getPixel( x, y ).r;
			partial += red > 15 && red < 240;
		}
	}
	return partial;
}

} // namespace

UTEST( AntialiasedShapes, pixelGridKeepsAdjacentBevelBandsCrisp ) {
	Image image = renderLayout( R"xml(
		<hbox layout_width="match_parent" layout_height="8px">
			<widget layout_width="8px" layout_height="8px" style="
				background-image: pixel-grid(#9d9d9d, #f3f3f3, #e0e0e0, #cfcfcf, #9d9d9d);
				background-size: 100% 100%;" />
			<widget layout_width="8px" layout_height="8px" style="
				background-image: pixel-grid(#9d9d9d #848484 #848484 #848484 #848484, #f3f3f3 #848484 #848484 #848484 #848484,
					#e0e0e0 #848484 #848484 #848484 #848484, #cfcfcf #848484 #848484 #848484 #848484, #9d9d9d #848484 #848484 #848484 #848484);
				background-size: auto 100%; background-position: left top;" />
		</hbox>)xml" );
	ASSERT_TRUE( image.getWidth() >= 26 && image.getHeight() >= 18 );
	const int bands[] = { 0x9d, 0x9d, 0xf3, 0xe0, 0xe0, 0xcf, 0x9d, 0x9d };
	for ( int y = 0; y < 8; ++y ) {
		EXPECT_EQ( bands[y], (int)image.getPixel( 17, 10 + y ).r );
		EXPECT_EQ( bands[y], (int)image.getPixel( 18, 10 + y ).r );
	}
}

UTEST( AntialiasedShapes, roundedBackgroundHasSoftCornersAndSharpEdges ) {
	Image image = renderLayout( R"xml(<widget layout_width="60px" layout_height="30px"
					style="background-color: #ffffff; border-radius: 10px;" />)xml" );
	ASSERT_TRUE( image.getWidth() >= 80 && image.getHeight() >= 50 );
	// The top-left corner arc is antialiased.
	EXPECT_GE( partialPixels( image, Rect( 10, 10, 20, 20 ) ), 4 );
	// Straight edges at whole pixels stay exact: covered inside, untouched outside.
	EXPECT_EQ( image.getPixel( 40, 10 ).r, 255 );
	EXPECT_EQ( image.getPixel( 40, 9 ).r, 0 );
	EXPECT_EQ( image.getPixel( 10, 25 ).r, 255 );
	EXPECT_EQ( image.getPixel( 9, 25 ).r, 0 );
	EXPECT_EQ( partialPixels( image, Rect( 25, 8, 55, 12 ) ), 0 );
}

UTEST( AntialiasedShapes, uniformRoundBorderIsAntialiasedRing ) {
	Image image = renderLayout( R"xml(<widget layout_width="40px" layout_height="40px"
					style="border: 2px solid #ffffff; border-radius: 100%;" />)xml" );
	ASSERT_TRUE( image.getWidth() >= 60 && image.getHeight() >= 60 );
	EXPECT_GE( partialPixels( image, Rect( 10, 10, 50, 50 ) ), 16 );
	// The ring keeps its hole and reaches the box edges at the axis points.
	EXPECT_EQ( image.getPixel( 30, 30 ).r, 0 );
	EXPECT_GT( image.getPixel( 30, 10 ).r, 200 );
	EXPECT_GT( image.getPixel( 10, 30 ).r, 200 );
}

UTEST( AntialiasedShapes, transparentRoundedBackgroundStillClipsImages ) {
	// The background color is transparent, yet its rounded shape must still clip the image
	// layer through the stencil mask: the square image would otherwise fill the corners.
	Image image = renderLayout( R"xml(<widget layout_width="40px" layout_height="40px"
					style="border-radius: 100%; background-image: rectangle(solid, #ff0000);" />)xml" );
	ASSERT_TRUE( image.getWidth() >= 60 && image.getHeight() >= 60 );
	EXPECT_GT( image.getPixel( 30, 30 ).r, 200 );
	EXPECT_EQ( image.getPixel( 11, 11 ).r, 0 );
	EXPECT_EQ( image.getPixel( 48, 48 ).r, 0 );
}

UTEST( AntialiasedShapes, circleLayerInsideRoundedShapeIsDrawn ) {
	// A radio-button-like dot sits inside its circle: drawn whether or not it is masked.
	Image image = renderLayout( R"xml(<widget layout_width="24px" layout_height="24px"
					style="border: 1px solid #ffffff; border-radius: 100%;
						   background-image: circle(solid, #ffffff);
						   background-size: 12px 12px; background-position: 12px 12px;" />)xml" );
	ASSERT_TRUE( image.getWidth() >= 40 && image.getHeight() >= 40 );
	EXPECT_GT( image.getPixel( 22, 22 ).r, 200 );
	EXPECT_EQ( image.getPixel( 13, 22 ).r, 0 );
}

UTEST( AntialiasedShapes, loaderRingKeepsItsHoleWithoutStencil ) {
	Image image = renderLayout( R"xml(<Loader layout_width="40px" layout_height="40px"
					outline-thickness="6px" indeterminate="false" max-progress="100" progress="100"
					fill-color="#ffffff" />)xml" );
	ASSERT_TRUE( image.getWidth() >= 60 && image.getHeight() >= 60 );
	EXPECT_EQ( image.getPixel( 30, 30 ).r, 0 );
	EXPECT_GT( image.getPixel( 30, 12 ).r, 200 );
	EXPECT_GT( image.getPixel( 12, 30 ).r, 200 );
	EXPECT_GE( partialPixels( image, Rect( 10, 10, 50, 50 ) ), 16 );
}

namespace {

struct ExposedCircle : CircleDrawable {
	using ArcDrawable::mVertexBuffer;
};

struct ExposedBackground : UIBackgroundDrawable {
	ExposedBackground() : UIBackgroundDrawable( nullptr ) {}

	using UIBackgroundDrawable::mVertexBuffer;
};

} // namespace

UTEST( AntialiasedShapes, movingShapesReusesTheirGeometry ) {
	UIApplication app(
		WindowSettings{ 64, 64, "Antialiased Shapes Cache Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	// Geometry is built around the origin and translated when drawn: moving neither rebuilds
	// nor reallocates the cached vertices.
	ExposedCircle circle;
	circle.setColor( Color::White );
	circle.draw( Vector2f( 20, 20 ), Sizef( 16, 16 ) );
	ASSERT_TRUE( circle.mVertexBuffer != nullptr );
	const auto circlePositions = circle.mVertexBuffer->getPositionArray();
	const Vector2f* circleData = circle.mVertexBuffer->getPositionArray().data();
	circle.draw( Vector2f( 33.5f, 41.25f ), Sizef( 16, 16 ) );
	EXPECT_TRUE( circle.mVertexBuffer->getPositionArray() == circlePositions );
	EXPECT_EQ( circle.mVertexBuffer->getPositionArray().data(), circleData );

	ExposedBackground background;
	background.setColor( Color::White );
	background.setRadius( 6 );
	background.draw( Vector2f( 4, 4 ), Sizef( 40, 20 ) );
	ASSERT_TRUE( background.mVertexBuffer != nullptr );
	const auto backgroundPositions = background.mVertexBuffer->getPositionArray();
	const Vector2f* backgroundData = background.mVertexBuffer->getPositionArray().data();
	background.draw( Vector2f( 9.5f, 17 ), Sizef( 40, 20 ) );
	EXPECT_TRUE( background.mVertexBuffer->getPositionArray() == backgroundPositions );
	EXPECT_EQ( background.mVertexBuffer->getPositionArray().data(), backgroundData );
	GlobalBatchRenderer::instance()->draw();
}

UTEST( AntialiasedShapes, translucentShapesBlendOnce ) {
	// Half-transparent white over black: any overlapping triangle raises a pixel above 128,
	// any missing triangle drops the shape's core below it.
	const auto check = [&]( const std::string& widget, const std::vector<Vector2i>& core ) {
		Image image = renderLayout( widget );
		int brightest = 0;
		for ( unsigned y = 0; y < image.getHeight(); ++y ) {
			for ( unsigned x = 0; x < image.getWidth(); ++x )
				brightest = std::max<int>( brightest, image.getPixel( x, y ).r );
		}
		EXPECT_LE( brightest, 129 );
		for ( const Vector2i& point : core )
			EXPECT_NEAR( image.getPixel( point.x, point.y ).r, 128, 1 );
	};
	// Rounded background: center and the inside of a corner.
	check( R"xml(<widget layout_width="60px" layout_height="30px"
				style="background-color: #ffffff80; border-radius: 10px;" />)xml",
		   { { 40, 25 }, { 14, 14 }, { 66, 36 } } );
	// Uniform round border: the closed stroke meets itself at its starting corner.
	check( R"xml(<widget layout_width="40px" layout_height="40px"
				style="border: 3px solid #ffffff80; border-radius: 100%;" />)xml",
		   { { 30, 11 }, { 11, 30 }, { 48, 30 }, { 30, 48 } } );
	check( R"xml(<widget layout_width="50px" layout_height="30px"
				style="border: 4px solid #ffffff80; border-radius: 8px;" />)xml",
		   { { 35, 12 }, { 12, 25 }, { 57, 25 }, { 35, 37 } } );
	// Loader ring, full circle.
	check( R"xml(<Loader layout_width="40px" layout_height="40px" outline-thickness="6px"
				indeterminate="false" max-progress="100" progress="100"
				fill-color="#ffffff80" />)xml",
		   { { 30, 13 }, { 13, 30 }, { 47, 30 }, { 30, 47 } } );
	// Background and border together: the border band covers the background once more, so
	// only the background interior is checked for its exact alpha.
	Image both = renderLayout( R"xml(<widget layout_width="40px" layout_height="40px"
				style="background-color: #ffffff80; border: 2px solid #ffffff80;
					   border-radius: 100%;" />)xml" );
	EXPECT_NEAR( both.getPixel( 30, 30 ).r, 128, 1 );
}

UTEST( AntialiasedShapes, clipMaskEndsOnTheShapeEdge ) {
	// Layers spilling past rounded corners are composited through the background shape, so a
	// clipped layer gets the same antialiased edge as a background painted in its color: no hard
	// pixels past the edge, no seam inside it.
	Image clipped = renderLayout( R"xml(<widget layout_width="40px" layout_height="40px"
					style="border-radius: 100%; background-image: rectangle(solid, #ff0000);" />)xml" );
	Image painted = renderLayout( R"xml(<widget layout_width="40px" layout_height="40px"
					style="border-radius: 100%; background-color: #ff0000;" />)xml" );
	ASSERT_EQ( clipped.getWidth(), painted.getWidth() );
	const Vector2f center( 30, 30 );
	int outside = 0, inside = 0, different = 0;
	for ( unsigned y = 0; y < clipped.getHeight(); ++y ) {
		for ( unsigned x = 0; x < clipped.getWidth(); ++x ) {
			const Color a = clipped.getPixel( x, y );
			const Color b = painted.getPixel( x, y );
			// Premultiplying the layer may round the edge pixels by a step.
			different +=
				std::abs( a.r - b.r ) > 2 || std::abs( a.g - b.g ) > 2 || std::abs( a.b - b.b ) > 2;
			const Float distance = Vector2f( x + 0.5f, y + 0.5f ).distance( center );
			// The coverage ramp spans half a pixel on each side of the edge.
			if ( distance > 20.75f )
				outside += a.r != 0;
			else if ( distance < 19.f )
				inside += a.r < 250;
		}
	}
	EXPECT_EQ( outside, 0 );
	EXPECT_EQ( inside, 0 );
	EXPECT_EQ( different, 0 );
}

UTEST( AntialiasedShapes, clippedLayersKeepTheirPlace ) {
	// The clipped layers go through an offscreen buffer: they must come back unflipped and
	// unshifted.
	const auto halfLayer = []( const char* size, const char* position ) {
		return renderLayout( std::string( R"xml(<widget layout_width="40px" layout_height="40px"
					style="border-radius: 100%; background-image: rectangle(solid, #ff0000);
						   background-size: )xml" ) +
							 size + "; background-position: " + position + R"xml(;" />)xml" );
	};
	Image top = halfLayer( "100% 50%", "top" );
	EXPECT_GT( top.getPixel( 30, 15 ).r, 240 );
	EXPECT_GT( top.getPixel( 40, 29 ).r, 240 );
	EXPECT_EQ( top.getPixel( 40, 30 ).r, 0 );
	EXPECT_EQ( top.getPixel( 30, 45 ).r, 0 );
	// Corners stay clipped.
	EXPECT_EQ( top.getPixel( 11, 11 ).r, 0 );
	EXPECT_EQ( top.getPixel( 48, 11 ).r, 0 );

	Image left = halfLayer( "50% 100%", "left" );
	EXPECT_GT( left.getPixel( 15, 30 ).r, 240 );
	EXPECT_GT( left.getPixel( 29, 40 ).r, 240 );
	EXPECT_EQ( left.getPixel( 30, 40 ).r, 0 );
	EXPECT_EQ( left.getPixel( 45, 30 ).r, 0 );
	EXPECT_EQ( left.getPixel( 11, 48 ).r, 0 );
}

UTEST( AntialiasedShapes, percentageLayersFitTheDrawnBox ) {
	// Backgrounds draw in the box snapped to whole pixels: at 1.5x a 63dp wide node is 94.5 px,
	// drawn 94 px wide, and its 100% layer must be 94 px too. Half a pixel past the box it made
	// the selected tab's rounded corners clip its bottom line.
	UIApplication app(
		WindowSettings{ 200, 120, "Antialiased Shapes Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.5f ) );
	app.getUI()->loadLayoutFromString(
		R"xml(<vbox layout_width="match_parent" layout_height="match_parent" padding="10px">
			<widget id="node" layout_width="63dp" layout_height="24dp"
					style="border-top-left-radius: 2dp; border-top-right-radius: 2dp;
						   background-image: rectangle(solid, #ff0000);
						   background-size: 100% 1dp; background-position-y: bottom;" />
		</vbox>)xml" );
	app.getUI()->flushDirtyStyleAndLayout();
	app.getWindow()->clear();
	app.getUI()->draw();
	GlobalBatchRenderer::instance()->draw();
	UIWidget* node = app.getUI()->find<UIWidget>( "node" );
	ASSERT_TRUE( node != nullptr );
	ASSERT_NEAR( node->getPixelsSize().getWidth(), 94.5f, 0.01f );
	auto* layer = node->getBackground()->getLayer( 0 );
	ASSERT_TRUE( layer != nullptr );
	EXPECT_NEAR( layer->getDrawableSize().getWidth(), 94.f, 0.01f );
	// Placed against the bottom of the drawn box.
	EXPECT_NEAR( layer->getOffset().y + layer->getDrawableSize().getHeight(), 36.f, 0.01f );
}

UTEST( AntialiasedShapes, gradientLayersSurviveResizes ) {
	// Gradients do not depend on the layer size: resizing keeps the drawable (no reparse, no
	// allocations) and it still fills the new size.
	UIApplication app(
		WindowSettings{ 120, 80, "Antialiased Shapes Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	app.getUI()->loadLayoutFromString(
		R"xml(<widget id="container" layout_width="match_parent" layout_height="match_parent">
			<widget id="node" x="10px" y="10px" layout_width="40px" layout_height="20px"
					style="background-image: linear-gradient(#ff0000, #ff0000);" />
		</widget>)xml" );
	const auto drawFrame = [&] {
		app.getUI()->update( Time::Zero );
		app.getUI()->flushDirtyStyleAndLayout();
		app.getWindow()->setClearColor( Color::Black );
		app.getWindow()->clear();
		app.getUI()->getRoot()->invalidateDraw();
		app.getUI()->draw();
		GlobalBatchRenderer::instance()->draw();
		return app.getWindow()->getFrontBufferImage();
	};
	drawFrame();
	UIWidget* node = app.getUI()->find<UIWidget>( "node" );
	ASSERT_TRUE( node != nullptr );
	const Drawable* gradient = node->getBackground()->getLayer( 0 )->getDrawable().get();
	ASSERT_TRUE( gradient != nullptr );
	node->setPixelsSize( 60, 20 );
	Image image = drawFrame();
	EXPECT_TRUE( node->getBackground()->getLayer( 0 )->getDrawable().get() == gradient );
	// Red up to the new right edge, then the theme's background.
	EXPECT_GT( image.getPixel( 69, 20 ).r, 240 );
	EXPECT_EQ( image.getPixel( 70, 20 ).getValue(), image.getPixel( 5, 20 ).getValue() );
}

UTEST( AntialiasedShapes, rotatedLayerKeepsTheClipMask ) {
	// The square's unrotated corners fit inside the rounded box, but rotated by 45° its tips
	// reach past the box edges: the mask must stay on.
	Image image = renderLayout( R"xml(<widget layout_width="40px" layout_height="40px"
					style="border-radius: 4px;
						   background-image: rectangle(solid, #ff0000, 45º);
						   background-size: 30px 30px; background-position: center;" />)xml" );
	EXPECT_GT( image.getPixel( 30, 30 ).r, 200 );
	// The tips of the rotated square: just outside each box edge, at its middle.
	EXPECT_EQ( image.getPixel( 30, 9 ).r, 0 );
	EXPECT_EQ( image.getPixel( 9, 30 ).r, 0 );
	EXPECT_EQ( image.getPixel( 50, 30 ).r, 0 );
	EXPECT_EQ( image.getPixel( 30, 50 ).r, 0 );
}

UTEST( AntialiasedShapes, polygonSmoothingLeavesTessellatedShapesAlone ) {
	// background-smooth turns GL polygon smoothing on around the layers; tessellated shapes
	// carry their own coverage ramps and must render the same without seams.
	const std::string shape = R"xml(<widget layout_width="40px" layout_height="40px"
					style="border-radius: 10px; background-color: #3daee9;
						   border: 2px solid #ffffff;
						   background-image: circle(solid, #ff8000);
						   background-size: 24px 24px; background-position: center;)xml";
	Image plain = renderLayout( shape + R"xml(" />)xml" );
	Image smoothed = renderLayout( shape + R"xml( background-smooth: true;" />)xml" );
	ASSERT_EQ( plain.getWidth(), smoothed.getWidth() );
	int different = 0;
	for ( unsigned y = 0; y < plain.getHeight(); ++y ) {
		for ( unsigned x = 0; x < plain.getWidth(); ++x )
			different += plain.getPixel( x, y ) != smoothed.getPixel( x, y );
	}
	EXPECT_EQ( different, 0 );

	// The caller's GL state is restored after drawing.
	UIApplication app(
		WindowSettings{ 64, 64, "Antialiased Shapes Smooth Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	CircleDrawable circle;
	ExposedBackground background;
	background.setRadius( 6 );
	GLi->polygonSmooth( true );
	circle.draw( Vector2f( 20, 20 ), Sizef( 16, 16 ) );
	EXPECT_TRUE( GLi->isPolygonSmooth() );
	background.draw( Vector2f( 4, 4 ), Sizef( 30, 20 ) );
	EXPECT_TRUE( GLi->isPolygonSmooth() );
	GLi->polygonSmooth( false );
	circle.draw( Vector2f( 20, 20 ), Sizef( 16, 16 ) );
	EXPECT_FALSE( GLi->isPolygonSmooth() );
	GlobalBatchRenderer::instance()->draw();
}

namespace {

/** Draws with @p draw over black in a window of @p width × @p height and reads the frame back. */
template <typename Draw> Image renderPrimitivesSized( int width, int height, Draw&& draw ) {
	UIApplication app(
		WindowSettings{ (Uint32)width, (Uint32)height, "Antialiased Primitives Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	app.getWindow()->setClearColor( Color::Black );
	app.getWindow()->clear();
	Primitives primitives;
	draw( primitives );
	GlobalBatchRenderer::instance()->draw();
	return app.getWindow()->getFrontBufferImage();
}

/** Draws with @p draw over black in a 120×80 window and reads the frame back. */
template <typename Draw> Image renderPrimitives( Draw&& draw ) {
	return renderPrimitivesSized( 120, 80, std::forward<Draw>( draw ) );
}

int partialPixelsAnyChannel( Image& image ) {
	int partial = 0;
	for ( unsigned y = 0; y < image.getHeight(); ++y ) {
		for ( unsigned x = 0; x < image.getWidth(); ++x ) {
			const Color c = image.getPixel( x, y );
			const Uint8 v = std::max( { c.r, c.g, c.b } );
			partial += v > 15 && v < 240;
		}
	}
	return partial;
}

} // namespace

UTEST( AntialiasedShapes, primitivesLines ) {
	// Diagonal lines get coverage ramps; horizontal and vertical ones stay one crisp pixel.
	Image diagonal = renderPrimitives( []( Primitives& p ) {
		p.setColor( Color::White );
		p.drawLine( Line2f( { 10, 10 }, { 100, 60 } ) );
	} );
	EXPECT_GT( partialPixelsAnyChannel( diagonal ), 40 );
	Image straight = renderPrimitives( []( Primitives& p ) {
		p.setColor( Color::White );
		p.drawLine( Line2f( { 10, 20.5f }, { 100, 20.5f } ) );
		p.drawLine( Line2f( { 50.5f, 30 }, { 50.5f, 70 } ) );
	} );
	// The bodies are one full pixel wide with nothing beside them. The end pixels are left
	// out: NVIDIA softens GL line ends, Mesa does not.
	int soft = 0;
	for ( int x = 12; x < 98; ++x ) {
		soft += straight.getPixel( x, 20 ).r != 255;
		soft += straight.getPixel( x, 19 ).r != 0 || straight.getPixel( x, 21 ).r != 0;
	}
	for ( int y = 32; y < 68; ++y ) {
		soft += straight.getPixel( 50, y ).r != 255;
		soft += straight.getPixel( 49, y ).r != 0 || straight.getPixel( 51, y ).r != 0;
	}
	EXPECT_EQ( soft, 0 );
}

UTEST( AntialiasedShapes, primitivesFillAntialiasingIsOptIn ) {
	const Triangle2f triangle( { 10, 10 }, { 60, 70 }, { 110, 15 } );
	Image hard = renderPrimitives( [&]( Primitives& p ) {
		p.setColor( Color::White );
		EXPECT_FALSE( p.isFillAntialiasing() );
		p.drawTriangle( triangle );
	} );
	EXPECT_EQ( partialPixelsAnyChannel( hard ), 0 );
	Image smooth = renderPrimitives( [&]( Primitives& p ) {
		p.setColor( Color::White );
		p.setFillAntialiasing( true );
		p.drawTriangle( triangle );
	} );
	EXPECT_GT( partialPixelsAnyChannel( smooth ), 60 );
	// Outlines are antialiased regardless (the diagonal edges ramp).
	Image outline = renderPrimitives( [&]( Primitives& p ) {
		p.setColor( Color::White );
		p.setFillMode( DRAW_LINE );
		p.drawTriangle( triangle );
	} );
	EXPECT_GT( partialPixelsAnyChannel( outline ), 60 );
}

UTEST( AntialiasedShapes, primitivesRotatedRectangles ) {
	Image rotated = renderPrimitives( []( Primitives& p ) {
		p.setColor( Color::White );
		p.drawRectangle( Rectf( 30, 20, 90, 60 ), 30.f );
	} );
	EXPECT_GT( partialPixelsAnyChannel( rotated ), 60 );
	EXPECT_GT( rotated.getPixel( 60, 40 ).r, 250 );
	Image upright = renderPrimitives( []( Primitives& p ) {
		p.setColor( Color::White );
		p.drawRectangle( Rectf( 30, 20, 90, 60 ), 90.f );
		p.drawRectangle( Rectf( 5, 5, 20, 15 ) );
	} );
	EXPECT_EQ( partialPixelsAnyChannel( upright ), 0 );
}

UTEST( AntialiasedShapes, primitivesGradientsMatchTheGpu ) {
	// Per-corner colors on tessellated shapes interpolate like the GPU does on the hard-edged
	// ones: away from the edges the two renders agree.
	const auto compareInterior = [&]( auto&& draw, const char* shape ) {
		Image hard = renderPrimitives( [&]( Primitives& p ) { draw( p, false ); } );
		Image smooth = renderPrimitives( [&]( Primitives& p ) { draw( p, true ); } );
		int compared = 0, worst = 0;
		for ( unsigned y = 2; y + 2 < hard.getHeight(); ++y ) {
			for ( unsigned x = 2; x + 2 < hard.getWidth(); ++x ) {
				// Interior only: the pixel and its neighbours are all fully covered in both.
				bool interior = true;
				for ( int dy = -2; dy <= 2 && interior; ++dy ) {
					for ( int dx = -2; dx <= 2 && interior; ++dx ) {
						interior = hard.getPixel( x + dx, y + dy ) != Color( 0, 0, 0, 255 ) &&
								   smooth.getPixel( x + dx, y + dy ) != Color( 0, 0, 0, 255 );
					}
				}
				if ( !interior )
					continue;
				const Color a = hard.getPixel( x, y );
				const Color b = smooth.getPixel( x, y );
				worst = std::max( { worst, std::abs( a.r - b.r ), std::abs( a.g - b.g ),
									std::abs( a.b - b.b ) } );
				++compared;
			}
		}
		EXPECT_GT_MSG( compared, 500, shape );
		EXPECT_LE_MSG( worst, 3, shape );
	};
	compareInterior(
		[]( Primitives& p, bool antialias ) {
			p.setFillAntialiasing( antialias );
			p.drawTriangle( Triangle2f( { 10, 10 }, { 60, 75 }, { 110, 12 } ), Color::Red,
							Color::Green, Color::Blue );
		},
		"triangle" );
	// Which diagonal splits a quad (and so its gradient) is up to the driver: Mesa's llvmpipe
	// and radeonsi differ. The tessellated quad splits along 0-2; near each corner, where both
	// splits agree, it takes that corner's color.
	const Quad2f quad( { 12, 8 }, { 20, 70 }, { 105, 72 }, { 98, 10 } );
	const Color colors[4] = { Color::Red, Color::Green, Color::Blue, Color::White };
	Image smooth = renderPrimitives( [&]( Primitives& p ) {
		p.setFillAntialiasing( true );
		p.drawQuad( quad, colors[0], colors[1], colors[2], colors[3] );
	} );
	const Vector2f centroid( ( quad[0] + quad[1] + quad[2] + quad[3] ) * 0.25f );
	for ( int i = 0; i < 4; ++i ) {
		Vector2f toCenter( centroid - quad[i] );
		toCenter.normalize();
		const Vector2f sample( quad[i] + toCenter * 4.f );
		const Color pixel = smooth.getPixel( sample.x, sample.y );
		EXPECT_LE( std::abs( pixel.r - colors[i].r ), 40 );
		EXPECT_LE( std::abs( pixel.g - colors[i].g ), 40 );
		EXPECT_LE( std::abs( pixel.b - colors[i].b ), 40 );
	}
}

// A diagonal gradient fills its box and nothing around it, running from its first color at one
// corner to its last at the opposite one.
UTEST( AntialiasedShapes, diagonalGradientStaysInsideItsBox ) {
	const Rectf box( 30, 20, 70, 50 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = LinearGradientDrawable::New();
		gradient->setAngle( 135 );
		gradient->setColorStops( { { 0.f, Color::Red }, { 100.f, Color::Blue } } );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	int outsideTouched = 0;
	int insideBlack = 0;
	for ( unsigned y = 0; y < image.getHeight(); ++y ) {
		for ( unsigned x = 0; x < image.getWidth(); ++x ) {
			const Color c = image.getPixel( x, y );
			const bool black = c.r == 0 && c.g == 0 && c.b == 0;
			const bool inside = x >= box.Left && x < box.Right && y >= box.Top && y < box.Bottom;
			if ( inside )
				insideBlack += black;
			else
				outsideTouched += !black;
		}
	}
	EXPECT_EQ( 0, outsideTouched );
	EXPECT_EQ( 0, insideBlack );
	const Color first = image.getPixel( box.Left + 1, box.Top + 1 );
	const Color last = image.getPixel( box.Right - 2, box.Bottom - 2 );
	EXPECT_GT( first.r, 230 );
	EXPECT_LT( first.b, 25 );
	EXPECT_GT( last.b, 230 );
	EXPECT_LT( last.r, 25 );
	// The other two corners lie partway along the diagonal: at 40/70 and 30/70 of it in this box,
	// projected on its direction. A vertical or horizontal gradient would leave one of them red
	// and the other blue.
	const auto expectMix = [&]( Float x, Float y, Float progress ) {
		const Color c = image.getPixel( x, y );
		EXPECT_NEAR( 255.f * ( 1.f - progress ), (Float)c.r, 30.f );
		EXPECT_NEAR( 255.f * progress, (Float)c.b, 30.f );
	};
	expectMix( box.Right - 2, box.Top + 1, 40.f / 70.f );
	expectMix( box.Left + 1, box.Bottom - 2, 30.f / 70.f );
	expectMix( box.Left + 20, box.Top + 15, 0.5f );
}

// Stops sharing a position make hard edges: every band between them is drawn, in its own color,
// up to the edge and no further, along a diagonal as well as straight down.
UTEST( AntialiasedShapes, gradientHardStopsDrawEveryBand ) {
	const Rectf box( 20, 20, 80, 80 );
	for ( Float angle : { 180.f, 135.f } ) {
		Image image = renderPrimitives( [&]( Primitives& ) {
			auto gradient = LinearGradientDrawable::New();
			gradient->setAngle( angle );
			gradient->setColorStops( { { 0.f, Color::Red },
									   { 25.f, Color::Red },
									   { 25.f, Color::Green },
									   { 50.f, Color::Green },
									   { 50.f, Color::Blue },
									   { 100.f, Color::Blue } } );
			gradient->draw( box.getPosition(), box.getSize() );
			eeDelete( gradient );
		} );
		// Sample along the gradient line through the box's center, away from the edges.
		const auto at = [&]( Float progress ) {
			const Float t = progress - 0.5f;
			const Float x = angle == 180.f ? 50.f : 50.f + t * 60.f;
			const Float y = 50.f + t * 60.f;
			return image.getPixel( x, y );
		};
		for ( Float progress : { 0.1f, 0.2f } ) {
			EXPECT_GT( at( progress ).r, 240 );
			EXPECT_LT( at( progress ).g, 15 );
		}
		for ( Float progress : { 0.3f, 0.45f } ) {
			EXPECT_GT( at( progress ).g, 100 );
			EXPECT_LT( at( progress ).r, 15 );
			EXPECT_LT( at( progress ).b, 15 );
		}
		for ( Float progress : { 0.55f, 0.9f } ) {
			EXPECT_GT( at( progress ).b, 240 );
			EXPECT_LT( at( progress ).g, 15 );
		}
	}
}

// Stops keep the order they are given in: many stops sharing a position still end on the last
// one's color, and a stop placed before an earlier one is at the earlier one's position.
UTEST( AntialiasedShapes, gradientStopsKeepTheirOrder ) {
	const Rectf box( 20, 20, 80, 80 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = LinearGradientDrawable::New();
		gradient->setAngle( 180.f );
		std::vector<LinearGradientDrawable::ColorStop> stops;
		stops.push_back( { 0.f, Color::Red } );
		for ( int i = 0; i < 14; ++i )
			stops.push_back( { 50.f, Color::Red } );
		stops.push_back( { 50.f, Color::Blue } );
		// Before the stops above: at 50% too.
		stops.push_back( { 10.f, Color::Blue } );
		stops.push_back( { 100.f, Color::Blue } );
		gradient->setColorStops( stops );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	for ( Float y : { 23.f, 35.f, 47.f } ) {
		EXPECT_GT( image.getPixel( 50, y ).r, 240 );
		EXPECT_LT( image.getPixel( 50, y ).b, 15 );
	}
	for ( Float y : { 53.f, 65.f, 77.f } ) {
		EXPECT_GT( image.getPixel( 50, y ).b, 240 );
		EXPECT_LT( image.getPixel( 50, y ).r, 15 );
	}
}

// A repeating gradient whose stops end where they start has no length to repeat: it fills the box
// with the average of its colors, as CSS draws it.
UTEST( AntialiasedShapes, repeatingGradientWithoutLengthFillsWithItsAverage ) {
	const Rectf box( 20, 20, 80, 80 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = LinearGradientDrawable::NewRepeating();
		gradient->setAngle( 180.f );
		// The second stop is clamped to the first one's 60%.
		gradient->setColorStops( { { 60.f, Color::Red }, { 30.f, Color::Blue } } );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	for ( Float y : { 23.f, 50.f, 77.f } ) {
		const Color pixel = image.getPixel( 50, y );
		EXPECT_NEAR( 127.f, (Float)pixel.r, 3.f );
		EXPECT_NEAR( 127.f, (Float)pixel.b, 3.f );
	}
}

// A stop without a position between stops in two units is placed when drawn, halfway between
// them along the line: in a box 60px tall, between 8px (y 28) and 50% (y 50), at y 39.
UTEST( AntialiasedShapes, unpositionedStopBetweenTwoUnitsIsPlacedWhenDrawn ) {
	const Rectf box( 20, 20, 80, 80 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = LinearGradientDrawable::New();
		gradient->setAngle( 180.f );
		// Halfway between the positioned stops around it.
		LinearGradientDrawable::ColorStop lime( 0.5f, Color( 0, 255, 0, 255 ) );
		lime.positioned = false;
		gradient->setColorStops(
			{ { 8.f, Color::Red, CSS::StyleSheetLength::Px }, lime, { 50.f, Color::Blue } } );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	const Color pixel = image.getPixel( 50, 39 );
	EXPECT_GT( (Float)pixel.g, 240.f );
	EXPECT_LT( (Float)pixel.r, 15.f );
	EXPECT_LT( (Float)pixel.b, 15.f );
}

// Drawing an empty indexed buffer must not access its first index.
UTEST( AntialiasedShapes, emptyIndexedVertexBufferDrawsNothing ) {
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto vbo( VertexBuffer::NewVertexArray( VERTEX_FLAGS_PRIMITIVE |
													VERTEX_FLAG_GET( VERTEX_FLAG_USE_INDICES ),
												PRIMITIVE_TRIANGLES ) );
		EXPECT_EQ( 0u, vbo->getIndexCount() );
		vbo->bind();
		vbo->draw();
		vbo->unbind();
	} );
	const Color pixel = image.getPixel( 20, 40 );
	EXPECT_EQ( 0, (int)pixel.r );
}

// A buffer has a texture coordinate array at every texture level, empty while it holds none:
// reading one is in bounds (a debug build asserted on any level of a buffer without coordinates).
UTEST( AntialiasedShapes, textureCoordArrayOfAnyLevelIsReadable ) {
	auto vbo( VertexBuffer::NewVertexArray( VERTEX_FLAGS_PRIMITIVE, PRIMITIVE_TRIANGLES ) );
	EXPECT_TRUE( vbo->getTextureCoordArray( 0 ).empty() );
	EXPECT_TRUE( vbo->getTextureCoordArray( EE_MAX_TEXTURE_UNITS - 1 ).empty() );
	vbo->addTextureCoord( Vector2f( 0.5f, 0.5f ), 1 );
	EXPECT_EQ( (size_t)1, vbo->getTextureCoordArray( 1 ).size() );
}

// A radial stop placed before an earlier one is at the earlier one's position, as CSS places it:
// red to the middle of the ray, then a hard edge to blue. Sorted, blue would come first.
UTEST( AntialiasedShapes, radialStopBeforeAnEarlierOneIsClampedNotSorted ) {
	const Rectf box( 20, 20, 100, 100 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = RadialGradientDrawable::New();
		gradient->setColorStops(
			{ { 50.f, Color::Red }, { 20.f, Color::Blue }, { 80.f, Color( 0, 255, 0, 255 ) } } );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	const Color center = image.getPixel( 60, 60 );
	EXPECT_GT( (Float)center.r, 240.f );
	EXPECT_LT( (Float)center.b, 15.f );
}

// Inside its first stop, a radial gradient is that stop's color, beyond its last the last one's,
// to the box's corners; and it stays inside its box.
UTEST( AntialiasedShapes, radialGradientFillsItsBoxAndNoMore ) {
	const Rectf box( 20, 20, 100, 100 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = RadialGradientDrawable::New();
		gradient->setShape( RadialGradientDrawable::CIRCLE );
		gradient->setExtent( RadialGradientDrawable::CLOSEST_SIDE );
		gradient->setColorStops( { { 25.f, Color::Red }, { 50.f, Color::Blue } } );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	// The center, inside the first stop.
	EXPECT_GT( (Float)image.getPixel( 60, 60 ).r, 240.f );
	// A corner, beyond the last stop.
	const Color corner = image.getPixel( 22, 22 );
	EXPECT_GT( (Float)corner.b, 240.f );
	EXPECT_LT( (Float)corner.r, 15.f );
	// Outside the box.
	EXPECT_EQ( 0, (int)image.getPixel( 60, 17 ).b );
	EXPECT_EQ( 0, (int)image.getPixel( 17, 60 ).b );
	EXPECT_EQ( 0, (int)image.getPixel( 103, 60 ).b );
}

// An ellipse follows its box's proportions: closest-side reaches the nearer side on each axis.
UTEST( AntialiasedShapes, radialEllipseFollowsItsBox ) {
	const Rectf box( 10, 20, 110, 70 );
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = RadialGradientDrawable::New();
		gradient->setShape( RadialGradientDrawable::ELLIPSE );
		gradient->setExtent( RadialGradientDrawable::CLOSEST_SIDE );
		gradient->setColorStops( { { 90.f, Color::Red }, { 100.f, Color::Blue } } );
		gradient->draw( box.getPosition(), box.getSize() );
		eeDelete( gradient );
	} );
	// A box 100×50 centered at (60, 45). 37px right of the center, 3/4 of the 50px horizontal
	// radius: red. A circle of the 25px vertical radius would be blue there.
	EXPECT_GT( (Float)image.getPixel( 97, 45 ).r, 240.f );
	// 18px below the center, 3/4 of the 25px vertical radius: red too.
	EXPECT_GT( (Float)image.getPixel( 60, 63 ).r, 240.f );
	// A corner, beyond the ellipse: blue.
	EXPECT_GT( (Float)image.getPixel( 12, 22 ).b, 240.f );
}

// A radial gradient reaches its box's corners, past which its rings are polygons.
UTEST( AntialiasedShapes, radialGradientReachesTheCorners ) {
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = RadialGradientDrawable::New();
		gradient->setShape( RadialGradientDrawable::CIRCLE );
		gradient->setColorStops( { { 0.f, Color::Red }, { 100.f, Color::Blue } } );
		gradient->draw( Vector2f( 0, 0 ), Sizef( 120, 80 ) );
		eeDelete( gradient );
	} );
	for ( const auto& corner :
		  { Vector2i( 0, 0 ), Vector2i( 119, 0 ), Vector2i( 0, 79 ), Vector2i( 119, 79 ) } )
		EXPECT_GT( (Float)image.getPixel( corner.x, corner.y ).b, 200.f );
}

// A stop left to be placed when drawn goes between its neighbours once they are clamped: in
// 100px, red 80px, green 10% (clamped to 80px), blue, white 100px puts blue at 90px.
UTEST( AntialiasedShapes, stopPlacedAfterItsNeighboursAreClamped ) {
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = LinearGradientDrawable::New();
		gradient->setAngle( 90.f );
		LinearGradientDrawable::ColorStop blue( 0.5f, Color::Blue );
		blue.positioned = false;
		gradient->setColorStops( { { 80.f, Color::Red, CSS::StyleSheetLength::Px },
								   { 10.f, Color( 0, 255, 0, 255 ) },
								   blue,
								   { 100.f, Color::White, CSS::StyleSheetLength::Px } } );
		gradient->draw( Vector2f( 10, 10 ), Sizef( 100, 40 ) );
		eeDelete( gradient );
	} );
	const Color pixel = image.getPixel( 100, 30 );
	EXPECT_GT( (Float)pixel.b, 240.f );
	EXPECT_LT( (Float)pixel.r, 30.f );
}

// A repeating radial gradient of no length is the average of its colors, as a linear one is.
UTEST( AntialiasedShapes, repeatingRadialGradientWithoutLengthFillsWithItsAverage ) {
	Image image = renderPrimitives( [&]( Primitives& ) {
		auto gradient = RadialGradientDrawable::NewRepeating();
		gradient->setColorStops( { { 60.f, Color::Red }, { 30.f, Color::Blue } } );
		gradient->draw( Vector2f( 0, 0 ), Sizef( 120, 80 ) );
		eeDelete( gradient );
	} );
	for ( const auto& at : { Vector2i( 60, 40 ), Vector2i( 5, 5 ) } ) {
		const Color pixel = image.getPixel( at.x, at.y );
		EXPECT_NEAR( 127.f, (Float)pixel.r, 3.f );
		EXPECT_NEAR( 127.f, (Float)pixel.b, 3.f );
	}
}

// A gradient's colors mix in half at a hint, in any units: the curve is shaped when drawn. In a
// box 100px wide, between 20px and 100% with the hint at 30px, and at 90%.
UTEST( AntialiasedShapes, gradientHintIsTheMiddleOfItsTransition ) {
	Image image = renderPrimitives( [&]( Primitives& ) {
		CSS::DrawableImageParser parser;
		const char* gradients[] = { "linear-gradient(to right, red 20px, 30px, blue 100%)",
									"linear-gradient(to right, red 20px, 90%, blue 100%)",
									"linear-gradient(to right, red 20px, 20px, blue 100%)" };
		Float y = 0;
		for ( const char* css : gradients ) {
			DrawablePtr gradient = parser.createDrawable( css, Sizef( 100, 20 ), nullptr );
			ASSERT_TRUE( gradient != NULL );
			gradient->draw( Vector2f( 10, y ), Sizef( 100, 20 ) );
			y += 20;
		}
	} );
	for ( const auto& at : { Vector2i( 40, 10 ), Vector2i( 100, 30 ) } ) {
		const Color pixel = image.getPixel( at.x, at.y );
		EXPECT_NEAR( 127.f, (Float)pixel.r, 12.f );
		EXPECT_NEAR( 127.f, (Float)pixel.b, 12.f );
	}
	// Far from the hint the transition is nearly over, or has hardly started.
	EXPECT_GT( (Float)image.getPixel( 90, 10 ).b, 215.f );
	EXPECT_GT( (Float)image.getPixel( 70, 30 ).r, 230.f );
	// On a stop, a hard edge.
	EXPECT_GT( (Float)image.getPixel( 28, 50 ).r, 240.f );
	EXPECT_GT( (Float)image.getPixel( 32, 50 ).b, 240.f );
}

// A radial gradient of its own size and center: red to its edge, blue past it.
UTEST( AntialiasedShapes, radialGradientSizeAndPosition ) {
	const auto isRed = []( const Color& c ) { return c.r > 240 && c.b < 15; };
	const auto isBlue = []( const Color& c ) { return c.b > 240 && c.r < 15; };
	struct Case {
		const char* shape;
		// The center, inside the 100×60 box or not, and the radii.
		Vector2f center;
		Vector2f radii;
	};
	const Case cases[] = {
		{ "20px at 30px 25px", { 30, 25 }, { 20, 20 } },
		{ "ellipse 30% 10px at right 40px bottom 50%", { 60, 30 }, { 30, 10 } },
		{ "circle closest-side at 30px 40px", { 30, 40 }, { 20, 20 } },
		{ "circle farthest-side at 30px 40px", { 30, 40 }, { 70, 70 } },
		{ "closest-side at 30px 40px", { 30, 40 }, { 30, 20 } },
		{ "circle closest-corner at 30px 40px", { 30, 40 }, { 36.06f, 36.06f } },
		{ "closest-corner at 20px 15px", { 20, 15 }, { 28.28f, 21.21f } },
		{ "circle closest-side at -20px 30px", { -20, 30 }, { 20, 20 } },
		{ "circle farthest-side at -20px 30px", { -20, 30 }, { 120, 120 } },
	};
	for ( const auto& c : cases ) {
		Image image = renderPrimitives( [&]( Primitives& ) {
			CSS::DrawableImageParser parser;
			DrawablePtr gradient = parser.createDrawable( std::string( "radial-gradient(" ) +
															  c.shape + ", red 100%, blue 100%)",
														  Sizef( 100, 60 ), nullptr );
			ASSERT_TRUE_MSG( gradient != NULL, c.shape );
			gradient->draw( Vector2f( 10, 10 ), Sizef( 100, 60 ) );
		} );
		int wrong = 0;
		for ( int y = 0; y < 60; ++y ) {
			for ( int x = 0; x < 100; ++x ) {
				const Vector2f d( x + 0.5f - c.center.x, y + 0.5f - c.center.y );
				const Float t = std::sqrt( d.x * d.x / ( c.radii.x * c.radii.x ) +
										   d.y * d.y / ( c.radii.y * c.radii.y ) );
				const Color pixel = image.getPixel( x + 10, y + 10 );
				// Away from the edge, which is antialiased and drawn as a polygon.
				if ( t < 0.9f )
					wrong += !isRed( pixel );
				else if ( t > 1.1f )
					wrong += !isBlue( pixel );
			}
		}
		EXPECT_EQ_MSG( 0, wrong, c.shape );
	}
}

// Lengths in dp follow the pixel density, also when it changes.
UTEST( AntialiasedShapes, gradientLengthsFollowThePixelDensity ) {
	UIApplication app(
		WindowSettings{ 120, 80, "Antialiased Shapes Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	UISceneNode* ui = app.getUI();
	auto* widget = ui->loadLayoutFromString(
						 R"xml(<Widget layout_width="100px" layout_height="60px"
				style="background-image: radial-gradient(10dp at 20dp 15dp, red 5dp, blue);" />)xml" )
					   ->asType<UIWidget>();
	const auto check = [&]( Float density ) {
		ui->update( Milliseconds( 16 ) );
		const DrawablePtr drawable = widget->getBackground()->getLayer( 0 )->getDrawable();
		ASSERT_TRUE( drawable != NULL );
		auto* gradient = static_cast<RadialGradientDrawable*>( drawable.get() );
		EXPECT_EQ( 10.f * density, gradient->getRadiiOffset().x );
		EXPECT_EQ( 20.f * density, gradient->getCenterOffset().x );
		EXPECT_EQ( 15.f * density, gradient->getCenterOffset().y );
		EXPECT_EQ( 5.f * density, gradient->getColorStops()[0].value );
	};
	check( 1.f );
	ui->setPixelDensity( 2.f );
	check( 2.f );
}

// A repeating gradient repeats all over its box, however many repeats that takes.
UTEST( AntialiasedShapes, repeatingGradientsCoverLargeBoxes ) {
	Image image = renderPrimitivesSized( 1200, 1200, [&]( Primitives& ) {
		auto radial = RadialGradientDrawable::NewRepeating();
		radial->setShape( RadialGradientDrawable::CIRCLE );
		radial->setColorStops( { { 0.f, Color::Red, CSS::StyleSheetLength::Px },
								 { 2.f, Color::Blue, CSS::StyleSheetLength::Px } } );
		radial->draw( Vector2f( 0, 0 ), Sizef( 1200, 600 ) );
		eeDelete( radial );
		auto linear = LinearGradientDrawable::NewRepeating();
		linear->setAngle( 90.f );
		linear->setColorStops( { { 0.f, Color::Red, CSS::StyleSheetLength::Px },
								 { 2.f, Color::Blue, CSS::StyleSheetLength::Px } } );
		linear->draw( Vector2f( 0, 600 ), Sizef( 1200, 600 ) );
		eeDelete( linear );
	} );
	for ( const auto& at : { Vector2i( 1190, 300 ), Vector2i( 5, 5 ), Vector2i( 1190, 900 ) } ) {
		const Color pixel = image.getPixel( at.x, at.y );
		EXPECT_GT( (int)pixel.r + (int)pixel.b, 200 );
	}
}
