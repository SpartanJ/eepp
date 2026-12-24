#include "utest.hpp"

#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/lineargradientdrawable.hpp>
#include <eepp/ui/radialgradientdrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::Window;
using namespace EE::UI;
using namespace EE::UI::CSS;

// Gradient parsing only constructs CPU-side drawables, so these cases need no window or scene.
UTEST( DrawableImageParser, TwoStopsWithPosition ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(#f5eedd 0%, #ebe0c2 100%)",
												  Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_EQ( drawable->getDrawableType(), Drawable::LINEARGRADIENT );

	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_EQ( stops[1].value, 100.f );
	Color expect05 = Color::fromString( "#f5eedd" );
	Color expectEbe = Color::fromString( "#ebe0c2" );
	EXPECT_TRUE( stops[0].color == expect05 );
	EXPECT_TRUE( stops[1].color == expectEbe );
	EXPECT_EQ( grad->getAngle(), 180.f ); /* default: to bottom */
}

UTEST( DrawableImageParser, DirectionToRight ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(to right, red, blue)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 90.f );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );
	EXPECT_TRUE( grad->getColorStops()[0].color == Color::fromString( "red" ) );
	EXPECT_TRUE( grad->getColorStops()[1].color == Color::fromString( "blue" ) );
}

UTEST( DrawableImageParser, AngleDegrees ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(45deg, red 0%, blue 100%)",
												  Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 45.f );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );
}

UTEST( DrawableImageParser, AngleTurn ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(0.25turn, red, blue)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 90.f ); /* 0.25 * 360 = 90 */
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );
}

UTEST( DrawableImageParser, ThreeStops ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(red 0%, green 50%, blue 100%)",
												  Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)3 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_TRUE( stops[0].color == Color::fromString( "red" ) );
	EXPECT_TRUE( stops[1].color == Color::fromString( "green" ) );
	EXPECT_TRUE( stops[2].color == Color::fromString( "blue" ) );
}

UTEST( DrawableImageParser, ColorHint ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(red 0%, 25%, blue 100%)",
												  Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();

	// The hint is kept with its position: its curve is drawn once the gradient's length is known.
	ASSERT_EQ( (size_t)3, stops.size() );
	EXPECT_EQ( 0.f, stops[0].value );
	EXPECT_TRUE( stops[0].color == Color::Red );
	EXPECT_FALSE( stops[0].hint );
	EXPECT_TRUE( stops[1].hint );
	EXPECT_EQ( 25.f, stops[1].value );
	EXPECT_EQ( 100.f, stops[2].value );
	EXPECT_TRUE( stops[2].color == Color::Blue );
}

UTEST( DrawableImageParser, StopsWithoutPositions ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(red, green, blue)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)3 );
	/* Should be evenly distributed: 0%, 50%, 100% */
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_NEAR( stops[1].value, 50.f, 0.01f );
	EXPECT_EQ( stops[2].value, 100.f );
}

UTEST( DrawableImageParser, EmptyAngleFallsThrough ) {
	DrawableImageParser parser;
	/* No direction specified, should default to 180 (to bottom) */
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(red, blue)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 180.f );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );
}

UTEST( DrawableImageParser, RepeatingTwoStops ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "repeating-linear-gradient(red, blue)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_TRUE( drawable->getDrawableType() == Drawable::REPEATINGLINEARGRADIENT );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_EQ( stops[1].value, 100.f );
}

UTEST( DrawableImageParser, RepeatingWithAngle ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable(
		"repeating-linear-gradient(45deg, #f00, #0f0, #00f)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 45.f );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)3 );
}

UTEST( DrawableImageParser, RepeatingWithPositions ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable( "repeating-linear-gradient(red 10%, blue 40%)",
												  Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 10.f );
	EXPECT_EQ( stops[1].value, 40.f );
}

UTEST( DrawableImageParser, RadialTwoStops ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "radial-gradient(red, blue)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_TRUE( drawable->getDrawableType() == Drawable::RADIALGRADIENT );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	EXPECT_FALSE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_EQ( stops[1].value, 100.f );
}

UTEST( DrawableImageParser, RadialCircleKeyword ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "radial-gradient(circle, #f00, #00f)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getShape(), RadialGradientDrawable::CIRCLE );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );
}

UTEST( DrawableImageParser, RadialWithPositions ) {
	DrawableImageParser parser;
	DrawablePtr drawable =
		parser.createDrawable( "radial-gradient(red 10%, blue 80%)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 10.f );
	EXPECT_EQ( stops[1].value, 80.f );
}

UTEST( DrawableImageParser, RepeatingRadial ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable( "repeating-radial-gradient(red 10%, blue 40%)",
												  Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_TRUE( drawable->getDrawableType() == Drawable::REPEATINGRADIALGRADIENT );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 10.f );
	EXPECT_EQ( stops[1].value, 40.f );
}

UTEST( DrawableImageParser, TwoLengthStopSyntax ) {
	DrawableImageParser parser;
	DrawablePtr drawable = parser.createDrawable(
		"repeating-linear-gradient(red 0 10px, blue 10px 20px)", Sizef( 100, 100 ), nullptr );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	/* red 0 10px → two stops: raw pos 0 and raw pos 10. blue 10px 20px →
	 * two stops: raw pos 10 and raw pos 20. All px positions are stored
	 * as raw pixel values (unit != NORMALIZED=true) and normalized at draw time. */
	ASSERT_EQ( stops.size(), (size_t)4 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_EQ( stops[0].unit, EE::UI::CSS::StyleSheetLength::Percentage );
	EXPECT_EQ( stops[1].value, 10.f );
	EXPECT_EQ( stops[1].unit, EE::UI::CSS::StyleSheetLength::Px );
	EXPECT_EQ( stops[2].value, 10.f );
	EXPECT_EQ( stops[2].unit, EE::UI::CSS::StyleSheetLength::Px );
	EXPECT_EQ( stops[3].value, 20.f );
	EXPECT_EQ( stops[3].unit, EE::UI::CSS::StyleSheetLength::Px );
}

// Stops keep the order they are written in: one without a position takes it from its place in the
// list, never from where a sort would move it.
// A stop without a position is placed after the positioned ones are clamped, as CSS places it:
// from where the stop before it ends up, not where it was written.
UTEST( DrawableImageParser, UnpositionedStopsFollowClampedNeighbours ) {
	DrawableImageParser parser;
	{
		// lime 10% is at red's 50%: blue is halfway from there to yellow, at 70%.
		DrawablePtr drawable = parser.createDrawable(
			"linear-gradient(red 50%, lime 10%, blue, yellow 90%)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( drawable != NULL );
		const auto& stops = static_cast<LinearGradientDrawable*>( drawable.get() )->getColorStops();
		ASSERT_EQ( (size_t)4, stops.size() );
		EXPECT_TRUE( stops[2].positioned );
		EXPECT_NEAR( 70.f, stops[2].value, 0.01f );
	}
	{
		// In two units, which stop is clamped to which depends on the line's length: blue is
		// placed when drawn, halfway between where lime and yellow end up.
		DrawablePtr drawable =
			parser.createDrawable( "linear-gradient(90deg, red 500px, lime 10%, blue, yellow 90%)",
								   Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( drawable != NULL );
		const auto& stops = static_cast<LinearGradientDrawable*>( drawable.get() )->getColorStops();
		ASSERT_EQ( (size_t)4, stops.size() );
		EXPECT_FALSE( stops[2].positioned );
		EXPECT_NEAR( 0.5f, stops[2].value, 0.01f );
	}
	{
		DrawablePtr drawable = parser.createDrawable(
			"radial-gradient(red 50%, lime 10%, blue, yellow 90%)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( drawable != NULL );
		const auto& stops = static_cast<RadialGradientDrawable*>( drawable.get() )->getColorStops();
		ASSERT_EQ( (size_t)4, stops.size() );
		EXPECT_NEAR( 70.f, stops[2].value, 0.01f );
	}
}

UTEST( DrawableImageParser, UnpositionedStopsKeepTheirPlace ) {
	DrawableImageParser parser;
	const auto check = [&]( const std::string& def, std::vector<Float> positions,
							std::vector<Color> colors ) -> bool {
		DrawablePtr drawable = parser.createDrawable( def, Sizef( 100, 100 ), nullptr );
		if ( !drawable )
			return false;
		const auto& stops = static_cast<LinearGradientDrawable*>( drawable.get() )->getColorStops();
		if ( stops.size() != positions.size() )
			return false;
		for ( size_t i = 0; i < stops.size(); ++i )
			if ( std::abs( stops[i].value - positions[i] ) > 0.01f || stops[i].color != colors[i] )
				return false;
		return true;
	};
	EXPECT_TRUE( check( "linear-gradient(red, lime 50%, blue)", { 0.f, 50.f, 100.f },
						{ Color::Red, Color( 0, 255, 0, 255 ), Color::Blue } ) );
	// A first stop with a position: the unpositioned one after it sits between it and the last.
	EXPECT_TRUE( check( "linear-gradient(red 20%, lime, blue)", { 20.f, 60.f, 100.f },
						{ Color::Red, Color( 0, 255, 0, 255 ), Color::Blue } ) );
	// Between two stops in pixels, one without a position is in pixels too, halfway.
	EXPECT_TRUE( check( "linear-gradient(to right, red 20px, lime, blue 80px)",
						{ 20.f, 50.f, 80.f },
						{ Color::Red, Color( 0, 255, 0, 255 ), Color::Blue } ) );
	{
		DrawablePtr pixels =
			parser.createDrawable( "linear-gradient(to right, lime, red 20px, lime, blue 80px)",
								   Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( pixels != NULL );
		const auto& stops = static_cast<LinearGradientDrawable*>( pixels.get() )->getColorStops();
		ASSERT_EQ( (size_t)4, stops.size() );
		EXPECT_EQ( StyleSheetLength::Px, stops[2].unit );
		// The implicit start is 0 in any unit.
		EXPECT_NEAR( 0.f, stops[0].value, 0.01f );
	}
	// Between stops in two units, a stop without a position is placed when drawn; between stops in
	// one unit, or at the start, it is placed now.
	for ( const char* def : { "linear-gradient(to right, red 20px, lime, blue 50%)",
							  "radial-gradient(red 20px, lime, blue 50%)" } ) {
		DrawablePtr mixed = parser.createDrawable( def, Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( mixed != NULL );
		const bool linear = mixed->getDrawableType() == Drawable::LINEARGRADIENT;
		const bool positioned =
			linear
				? static_cast<LinearGradientDrawable*>( mixed.get() )->getColorStops()[1].positioned
				: static_cast<RadialGradientDrawable*>( mixed.get() )
					  ->getColorStops()[1]
					  .positioned;
		EXPECT_FALSE( positioned );
	}
	{
		DrawablePtr same = parser.createDrawable(
			"linear-gradient(to right, red 20px, lime, blue 80px)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( same != NULL );
		EXPECT_TRUE(
			static_cast<LinearGradientDrawable*>( same.get() )->getColorStops()[1].positioned );
	}
	// A stop is clamped to an earlier one's position only in the same unit: across units, that
	// waits for the line's length, when drawn.
	{
		DrawablePtr acrossUnits = parser.createDrawable(
			"linear-gradient(to right, red 50%, blue 40px)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( acrossUnits != NULL );
		const auto& stops =
			static_cast<LinearGradientDrawable*>( acrossUnits.get() )->getColorStops();
		ASSERT_EQ( 2u, stops.size() );
		EXPECT_EQ( StyleSheetLength::Px, stops[1].unit );
		EXPECT_NEAR( 40.f, stops[1].value, 0.001f );
	}
	// Without a shape, a radial gradient is an ellipse, as in CSS.
	{
		DrawablePtr plain =
			parser.createDrawable( "radial-gradient(red, blue)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( plain != NULL );
		EXPECT_EQ( RadialGradientDrawable::ELLIPSE,
				   static_cast<RadialGradientDrawable*>( plain.get() )->getShape() );
	}
	// A hint can be a length too.
	{
		DrawablePtr hintedPx = parser.createDrawable(
			"linear-gradient(to right, red 20px, 30px, blue 80px)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( hintedPx != NULL );
		ASSERT_EQ( (size_t)3,
				   static_cast<LinearGradientDrawable*>( hintedPx.get() )->getColorStops().size() );
		for ( const auto& stop :
			  static_cast<LinearGradientDrawable*>( hintedPx.get() )->getColorStops() )
			EXPECT_EQ( StyleSheetLength::Px, stop.unit );
	}
	// A hint between color stops does not move an unpositioned one: blue is halfway, at 50%.
	{
		DrawablePtr hinted = parser.createDrawable( "linear-gradient(red 20%, 30%, blue, lime 80%)",
													Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( hinted != NULL );
		bool found = false;
		for ( const auto& stop :
			  static_cast<LinearGradientDrawable*>( hinted.get() )->getColorStops() ) {
			if ( stop.color == Color::Blue ) {
				EXPECT_NEAR( 50.f, stop.value, 0.01f );
				found = true;
			}
		}
		EXPECT_TRUE( found );
		DrawablePtr radialHinted = parser.createDrawable(
			"radial-gradient(red 20%, 30%, blue, lime 80%)", Sizef( 100, 100 ), nullptr );
		ASSERT_TRUE( radialHinted != NULL );
		found = false;
		for ( const auto& stop :
			  static_cast<RadialGradientDrawable*>( radialHinted.get() )->getColorStops() ) {
			if ( stop.color == Color::Blue ) {
				EXPECT_NEAR( 50.f, stop.value, 0.01f );
				found = true;
			}
		}
		EXPECT_TRUE( found );
	}
	// A hard stop written twice at the same place stays in writing order.
	EXPECT_TRUE( check( "linear-gradient(red 50%, blue 50%)", { 50.f, 50.f },
						{ Color::Red, Color::Blue } ) );
	// A radial gradient's last stop without a position is at 100% too.
	DrawablePtr radial =
		parser.createDrawable( "radial-gradient(red 0%, blue)", Sizef( 100, 100 ), nullptr );
	ASSERT_TRUE( radial != NULL );
	ASSERT_EQ( radial->getDrawableType(), Drawable::RADIALGRADIENT );
	const auto& radialStops = static_cast<RadialGradientDrawable*>( radial.get() )->getColorStops();
	ASSERT_EQ( (size_t)2, radialStops.size() );
	EXPECT_NEAR( 100.f, radialStops[1].value, 0.01f );
}

// The first parameter of a radial gradient: its shape, its size and its center, in any valid order.
UTEST( DrawableImageParser, RadialGradientShapeSizeAndPosition ) {
	using Radial = RadialGradientDrawable;
	DrawableImageParser parser;
	const auto parse = [&]( const std::string& shape ) {
		return parser.createDrawable( "radial-gradient(" + shape + ", red, blue)",
									  Sizef( 100, 100 ), nullptr );
	};
	struct Case {
		const char* css;
		Radial::ShapeType shape;
		Radial::Extent extent;
		Vector2f center;
		Vector2f centerOffset;
		Vector2f radii;
		Vector2f radiiOffset;
	};
	const Vector2f mid( 0.5f, 0.5f );
	const Vector2f zero( 0.f, 0.f );
	const Case cases[] = {
		{ "closest-side", Radial::ELLIPSE, Radial::CLOSEST_SIDE, mid, zero, zero, zero },
		{ "circle farthest-side", Radial::CIRCLE, Radial::FARTHEST_SIDE, mid, zero, zero, zero },
		{ "Closest-Corner CIRCLE", Radial::CIRCLE, Radial::CLOSEST_CORNER, mid, zero, zero, zero },
		{ "at top", Radial::ELLIPSE, Radial::FARTHEST_CORNER, { 0.5f, 0.f }, zero, zero, zero },
		{ "at 20px",
		  Radial::ELLIPSE,
		  Radial::FARTHEST_CORNER,
		  { 0.f, 0.5f },
		  { 20, 0 },
		  zero,
		  zero },
		{ "circle at bottom left",
		  Radial::CIRCLE,
		  Radial::FARTHEST_CORNER,
		  { 0.f, 1.f },
		  zero,
		  zero,
		  zero },
		{ "circle at 25% 10px",
		  Radial::CIRCLE,
		  Radial::FARTHEST_CORNER,
		  { 0.25f, 0.f },
		  { 0, 10 },
		  zero,
		  zero },
		{ "at bottom 10px right 20%",
		  Radial::ELLIPSE,
		  Radial::FARTHEST_CORNER,
		  { 0.8f, 1.f },
		  { 0, -10 },
		  zero,
		  zero },
		{ "30px", Radial::CIRCLE, Radial::EXPLICIT_RADII, mid, zero, zero, { 30, 30 } },
		{ "30px circle at left",
		  Radial::CIRCLE,
		  Radial::EXPLICIT_RADII,
		  { 0.f, 0.5f },
		  zero,
		  zero,
		  { 30, 30 } },
		{ "ellipse 50% 20px",
		  Radial::ELLIPSE,
		  Radial::EXPLICIT_RADII,
		  mid,
		  zero,
		  { 0.5f, 0.f },
		  { 0, 20 } },
	};
	for ( const auto& c : cases ) {
		DrawablePtr drawable = parse( c.css );
		ASSERT_TRUE_MSG( drawable != NULL, c.css );
		auto* gradient = static_cast<Radial*>( drawable.get() );
		EXPECT_EQ_MSG( (int)c.shape, (int)gradient->getShape(), c.css );
		EXPECT_EQ_MSG( (int)c.extent, (int)gradient->getExtent(), c.css );
		EXPECT_EQ_MSG( (size_t)2, gradient->getColorStops().size(), c.css );
		const auto near = []( const Vector2f& a, const Vector2f& b ) {
			return std::abs( a.x - b.x ) < 0.001f && std::abs( a.y - b.y ) < 0.001f;
		};
		EXPECT_TRUE_MSG( near( c.center, gradient->getCenter() ), c.css );
		EXPECT_TRUE_MSG( near( c.centerOffset, gradient->getCenterOffset() ), c.css );
		EXPECT_TRUE_MSG( near( c.radii, gradient->getRadii() ), c.css );
		EXPECT_TRUE_MSG( near( c.radiiOffset, gradient->getRadiiOffset() ), c.css );
	}
	// What CSS does not accept makes the whole gradient invalid.
	for ( const char* css : { "circle 50%", "ellipse 30px", "circle 30px 20px", "circle ellipse",
							  "-30px", "closest-side 30px", "10px circle 20px", "circle at",
							  "at left right", "at top 20px", "at left 10px top", "circle red" } )
		EXPECT_TRUE_MSG( parse( css ) == NULL, css );
}

// rectangle()'s last parameter is the radius of its corners.
UTEST( DrawableImageParser, RectangleRadius ) {
	ScopedOp destroyEngine( nullptr, [] { Engine::destroySingleton(); } );
	auto* window = Engine::instance()->createWindow(
		WindowSettings( 512, 512, "DrawableImageParser test", WindowStyle::Hidden,
						WindowBackend::Default, 32, {}, 1, false, true ),
		ContextSettings( false, 0, 0, GLv_default, false, false ) );
	ASSERT_TRUE( window != nullptr );

	auto* scene = UISceneNode::New();
	Scene::SceneManager::instance()->add( scene );
	Scene::SceneManager::instance()->setCurrentSceneNode( scene );
	auto* node = UIWidget::New();
	node->setParent( scene->getRoot() );

	DrawableImageParser parser;
	const auto create = [&]( const std::string& radius ) {
		return parser.createDrawable( "rectangle(solid, #ff0000, 0º, " + radius + ")",
									  Sizef( 40, 40 ), node );
	};
	DrawablePtr drawable = create( "8dp" );
	ASSERT_TRUE( drawable != NULL );
	ASSERT_EQ( drawable->getDrawableType(), Drawable::RECTANGLE );
	EXPECT_EQ( static_cast<RectangleDrawable*>( drawable.get() )->getCorners(),
			   (Uint32)PixelDensity::dpToPxI( 8 ) );

	window->setClearColor( RGB( 0, 0, 0 ) );
	window->clear();
	drawable->draw( Vector2f( 10, 10 ), Sizef( 40, 40 ) );
	// A radius larger than the rectangle makes a pill.
	DrawablePtr pill = create( "100dp" );
	ASSERT_TRUE( pill != NULL );
	pill->draw( Vector2f( 60, 10 ), Sizef( 40, 20 ) );
	// The rounded shape takes the opacity, as the square one does.
	DrawablePtr faded = create( "8dp" );
	ASSERT_TRUE( faded != NULL );
	faded->setAlpha( 0 );
	faded->draw( Vector2f( 110, 10 ), Sizef( 40, 40 ) );
	GlobalBatchRenderer::instance()->draw();
	Image image = window->getFrontBufferImage();
	EXPECT_EQ( (int)image.getPixel( 11, 11 ).r, 0 );
	EXPECT_EQ( (int)image.getPixel( 30, 30 ).r, 255 );
	EXPECT_EQ( (int)image.getPixel( 61, 11 ).r, 0 );
	EXPECT_EQ( (int)image.getPixel( 80, 20 ).r, 255 );
	EXPECT_EQ( (int)image.getPixel( 61, 35 ).r, 0 );
	EXPECT_EQ( (int)image.getPixel( 130, 30 ).r, 0 );
}
