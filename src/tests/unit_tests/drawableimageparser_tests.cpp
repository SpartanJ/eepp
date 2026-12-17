#include "utest.hpp"

#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/lineargradientdrawable.hpp>
#include <eepp/ui/radialgradientdrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Window;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::UI::CSS;

static UISceneNode* initDrawableParserTest() {
	FileSystem::changeWorkingDirectory( Sys::getProcessPath() );

	FontTrueType* font = FontTrueType::New( "NotoSans-Regular" ).get();
	font->loadFromFile( "../assets/fonts/NotoSans-Regular.ttf" );
	FontFamily::loadFromRegular( font );

	UISceneNode* sceneNode = UISceneNode::New();
	SceneManager::instance()->add( sceneNode );
	SceneManager::instance()->setCurrentSceneNode( sceneNode );
	UIThemeManager* themeManager = sceneNode->getUIThemeManager();
	themeManager->setDefaultFont( font );
	themeManager->applyDefaultTheme( sceneNode->getRoot() );
	return sceneNode;
}

static UINode* createTestNode( UISceneNode* sceneNode ) {
	UIWidget* widget = UIWidget::New();
	widget->setParent( sceneNode->getRoot() );
	return widget;
}

UTEST( DrawableImageParser, TwoStopsWithPosition ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(#f5eedd 0%, #ebe0c2 100%)",
												  Sizef( 100, 100 ), node );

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

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, DirectionToRight ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(to right, red, blue)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 90.f );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );
	EXPECT_TRUE( grad->getColorStops()[0].color == Color::fromString( "red" ) );
	EXPECT_TRUE( grad->getColorStops()[1].color == Color::fromString( "blue" ) );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, AngleDegrees ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(45deg, red 0%, blue 100%)",
												  Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 45.f );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, AngleTurn ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(0.25turn, red, blue)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 90.f ); /* 0.25 * 360 = 90 */
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, ThreeStops ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable( "linear-gradient(red 0%, green 50%, blue 100%)",
												  Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)3 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_TRUE( stops[0].color == Color::fromString( "red" ) );
	EXPECT_TRUE( stops[1].color == Color::fromString( "green" ) );
	EXPECT_TRUE( stops[2].color == Color::fromString( "blue" ) );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, ColorHint ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(red 0%, 25%, blue 100%)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();

	/* Hint expands to 16 sampled sub-stops + 2 color stops = 18 total
	 * (stop 0 + 15 internal samples + stop 1 = 17, but setColorStops may
	 * re-clamp, so we just check the boundaries and the hint position). */
	ASSERT_GE( stops.size(), (size_t)17 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_TRUE( stops[0].color == Color::fromString( "red" ) );
	EXPECT_EQ( stops[stops.size() - 1].value, 100.f );
	EXPECT_TRUE( stops[stops.size() - 1].color == Color::fromString( "blue" ) );

	/* At the hint position 25%, t = 0.25^0.5 = 0.5, so the color should
	 * be ~50% red, 50% blue (rgb ~127, 0, 127). */
	bool foundMidpoint = false;
	for ( const auto& s : stops ) {
		if ( std::abs( s.value - 25.f ) < 2.f ) {
			EXPECT_GT( s.color.r, (Uint8)100 );
			EXPECT_GT( s.color.b, (Uint8)100 );
			foundMidpoint = true;
			break;
		}
	}
	EXPECT_TRUE( foundMidpoint );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, StopsWithoutPositions ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(red, green, blue)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)3 );
	/* Should be evenly distributed: 0%, 50%, 100% */
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_NEAR( stops[1].value, 50.f, 0.01f );
	EXPECT_EQ( stops[2].value, 100.f );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, EmptyAngleFallsThrough ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	/* No direction specified, should default to 180 (to bottom) */
	DrawablePtr drawable =
		parser.createDrawable( "linear-gradient(red, blue)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 180.f );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RepeatingTwoStops ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "repeating-linear-gradient(red, blue)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_TRUE( drawable->getDrawableType() == Drawable::REPEATINGLINEARGRADIENT );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_EQ( stops[1].value, 100.f );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RepeatingWithAngle ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable(
		"repeating-linear-gradient(45deg, #f00, #0f0, #00f)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getAngle(), 45.f );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)3 );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RepeatingWithPositions ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable( "repeating-linear-gradient(red 10%, blue 40%)",
												  Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<LinearGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 10.f );
	EXPECT_EQ( stops[1].value, 40.f );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RadialTwoStops ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "radial-gradient(red, blue)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_TRUE( drawable->getDrawableType() == Drawable::RADIALGRADIENT );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	EXPECT_FALSE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 0.f );
	EXPECT_EQ( stops[1].value, 100.f );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RadialCircleKeyword ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "radial-gradient(circle, #f00, #00f)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	EXPECT_EQ( grad->getShape(), RadialGradientDrawable::CIRCLE );
	EXPECT_EQ( grad->getColorStops().size(), (size_t)2 );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RadialWithPositions ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable =
		parser.createDrawable( "radial-gradient(red 10%, blue 80%)", Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 10.f );
	EXPECT_EQ( stops[1].value, 80.f );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, RepeatingRadial ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable( "repeating-radial-gradient(red 10%, blue 40%)",
												  Sizef( 100, 100 ), node );

	ASSERT_TRUE( drawable != NULL );
	ASSERT_TRUE( drawable->getDrawableType() == Drawable::REPEATINGRADIALGRADIENT );
	auto* grad = static_cast<RadialGradientDrawable*>( drawable.get() );
	EXPECT_TRUE( grad->isRepeating() );
	const auto& stops = grad->getColorStops();
	ASSERT_EQ( stops.size(), (size_t)2 );
	EXPECT_EQ( stops[0].value, 10.f );
	EXPECT_EQ( stops[1].value, 40.f );

	Engine::destroySingleton();
}

UTEST( DrawableImageParser, TwoLengthStopSyntax ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	DrawablePtr drawable = parser.createDrawable(
		"repeating-linear-gradient(red 0 10px, blue 10px 20px)", Sizef( 100, 100 ), node );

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

	Engine::destroySingleton();
}

// Stops keep the order they are written in: one without a position takes it from its place in the
// list, never from where a sort would move it.
// A stop without a position is placed after the positioned ones are clamped, as CSS places it:
// from where the stop before it ends up, not where it was written.
UTEST( DrawableImageParser, UnpositionedStopsFollowClampedNeighbours ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );
	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	{
		// lime 10% is at red's 50%: blue is halfway from there to yellow, at 70%.
		DrawablePtr drawable = parser.createDrawable(
			"linear-gradient(red 50%, lime 10%, blue, yellow 90%)", Sizef( 100, 100 ), node );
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
								   Sizef( 100, 100 ), node );
		ASSERT_TRUE( drawable != NULL );
		const auto& stops = static_cast<LinearGradientDrawable*>( drawable.get() )->getColorStops();
		ASSERT_EQ( (size_t)4, stops.size() );
		EXPECT_FALSE( stops[2].positioned );
		EXPECT_NEAR( 0.5f, stops[2].value, 0.01f );
	}
	{
		DrawablePtr drawable = parser.createDrawable(
			"radial-gradient(red 50%, lime 10%, blue, yellow 90%)", Sizef( 100, 100 ), node );
		ASSERT_TRUE( drawable != NULL );
		const auto& stops = static_cast<RadialGradientDrawable*>( drawable.get() )->getColorStops();
		ASSERT_EQ( (size_t)4, stops.size() );
		EXPECT_NEAR( 70.f, stops[2].value, 0.01f );
	}
}

UTEST( DrawableImageParser, UnpositionedStopsKeepTheirPlace ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );
	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	const auto check = [&]( const std::string& def, std::vector<Float> positions,
							std::vector<Color> colors ) -> bool {
		DrawablePtr drawable = parser.createDrawable( def, Sizef( 100, 100 ), node );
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
		DrawablePtr pixels = parser.createDrawable(
			"linear-gradient(to right, lime, red 20px, lime, blue 80px)", Sizef( 100, 100 ), node );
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
		DrawablePtr mixed = parser.createDrawable( def, Sizef( 100, 100 ), node );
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
			"linear-gradient(to right, red 20px, lime, blue 80px)", Sizef( 100, 100 ), node );
		ASSERT_TRUE( same != NULL );
		EXPECT_TRUE(
			static_cast<LinearGradientDrawable*>( same.get() )->getColorStops()[1].positioned );
	}
	// A stop is clamped to an earlier one's position only in the same unit: across units, that
	// waits for the line's length, when drawn.
	{
		DrawablePtr acrossUnits = parser.createDrawable(
			"linear-gradient(to right, red 50%, blue 40px)", Sizef( 100, 100 ), node );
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
			parser.createDrawable( "radial-gradient(red, blue)", Sizef( 100, 100 ), node );
		ASSERT_TRUE( plain != NULL );
		EXPECT_EQ( RadialGradientDrawable::ELLIPSE,
				   static_cast<RadialGradientDrawable*>( plain.get() )->getShape() );
	}
	// A hint's samples between two stops in pixels are in pixels too.
	{
		DrawablePtr hintedPx = parser.createDrawable(
			"linear-gradient(to right, red 20px, 30px, blue 80px)", Sizef( 100, 100 ), node );
		ASSERT_TRUE( hintedPx != NULL );
		for ( const auto& stop :
			  static_cast<LinearGradientDrawable*>( hintedPx.get() )->getColorStops() )
			EXPECT_EQ( StyleSheetLength::Px, stop.unit );
	}
	// A hint between color stops does not move an unpositioned one: blue is halfway, at 50%.
	{
		DrawablePtr hinted = parser.createDrawable( "linear-gradient(red 20%, 30%, blue, lime 80%)",
													Sizef( 100, 100 ), node );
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
			"radial-gradient(red 20%, 30%, blue, lime 80%)", Sizef( 100, 100 ), node );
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
		parser.createDrawable( "radial-gradient(red 0%, blue)", Sizef( 100, 100 ), node );
	ASSERT_TRUE( radial != NULL );
	ASSERT_EQ( radial->getDrawableType(), Drawable::RADIALGRADIENT );
	const auto& radialStops = static_cast<RadialGradientDrawable*>( radial.get() )->getColorStops();
	ASSERT_EQ( (size_t)2, radialStops.size() );
	EXPECT_NEAR( 100.f, radialStops[1].value, 0.01f );
	Engine::destroySingleton();
}

// rectangle()'s last parameter is the radius of its corners.
UTEST( DrawableImageParser, RectangleRadius ) {
	Engine::instance()->createWindow( WindowSettings( 512, 512, "DrawableImageParser test",
													  WindowStyle::Default, WindowBackend::Default,
													  32, {}, 1, false, true ),
									  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	UISceneNode* sceneNode = initDrawableParserTest();
	UINode* node = createTestNode( sceneNode );

	auto& parser = StyleSheetSpecification::instance()->getDrawableImageParser();
	const auto create = [&]( const std::string& radius ) {
		return parser.createDrawable( "rectangle(solid, #ff0000, 0º, " + radius + ")",
									  Sizef( 40, 40 ), node );
	};
	DrawablePtr drawable = create( "8dp" );
	ASSERT_TRUE( drawable != NULL );
	ASSERT_EQ( drawable->getDrawableType(), Drawable::RECTANGLE );
	EXPECT_EQ( static_cast<RectangleDrawable*>( drawable.get() )->getCorners(),
			   (Uint32)PixelDensity::dpToPxI( 8 ) );

	auto* window = Engine::instance()->getCurrentWindow();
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
	Engine::destroySingleton();
}
