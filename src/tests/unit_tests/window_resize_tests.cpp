#include "utest.h"
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/runtime.hpp>

using namespace EE;
using namespace EE::UI;

UTEST( WindowResize, ProgrammaticResizeKeepsDrawableAndSceneInPixels ) {
	UIApplication app( WindowSettings{ 320, 240, "Programmatic resize" }, UIApplication::Settings{},
					   ContextSettings( false, 0, 0 ) );
	auto* window = app.getWindow();
	ASSERT_TRUE( window != nullptr );
	const auto scale = window->getScale();
	for ( const auto& size : { Sizei( 400, 260 ), Sizei( 360, 300 ), Sizei( 360, 300 ) } ) {
		window->setSize( size.getWidth(), size.getHeight() );
		const Sizei pixels( size.getWidth() * scale, size.getHeight() * scale );
		EXPECT_TRUE( window->getSize() == pixels );
		EXPECT_TRUE( window->getSizeInScreenCoordinates() == size );
		EXPECT_TRUE( app.getUI()->getPixelsSize() == pixels.asFloat() );
		EXPECT_TRUE( window->getDefaultView().getSize() == pixels.asFloat() );
		window->getInput()->update();
		EXPECT_TRUE( window->getSize() == pixels );
	}
}

UTEST( WindowResize, ProgrammaticResizeKeepsThePosition ) {
	// Hidden windows do not report where they move.
	if ( Runtime::forceHiddenWindows() )
		UTEST_SKIP( "Needs a visible window: set EEPP_WINDOW_HIDDEN=0" );
	UIApplication app( WindowSettings{ 320, 240, "Resize in place", WindowStyle::Titlebar },
					   UIApplication::Settings{}, ContextSettings( false, 0, 0 ) );
	auto* window = app.getWindow();
	ASSERT_TRUE( window != nullptr );
	window->getInput()->update();
	if ( window->getPosition() == Vector2i() )
		UTEST_SKIP( "The desktop does not report window positions" );
	const Vector2i position( 120, 90 );
	window->setPosition( position.x, position.y );
	for ( const auto& size : { Sizei( 400, 260 ), Sizei( 360, 300 ) } ) {
		window->setSize( size.getWidth(), size.getHeight() );
		window->getInput()->update();
		EXPECT_TRUE( window->getPosition() == position );
	}
}
