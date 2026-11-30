#include "utest.h"
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/window/input.hpp>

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
