#include "utest.h"
#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/ui/uiapplication.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::UI;

// A framebuffer destroyed while bound but not current (as happens to a runtime window's
// framebuffer once another window binds its own) must not leave its view active: unbinding the
// current framebuffer afterwards would read the freed view and restore its viewport.
UTEST( FrameBuffer, DestroyingBoundButNotCurrentFrameBufferForgetsItsView ) {
	UIApplication app( WindowSettings{ 320, 240, "FrameBuffer lifetime" },
					   UIApplication::Settings{}, ContextSettings( false, 0, 0 ) );
	auto* window = app.getWindow();
	ASSERT_TRUE( window != nullptr );

	int windowViewport[4]{};
	GLi->getViewport( windowViewport );

	FrameBufferUniquePtr outer = FrameBuffer::New( 64, 32, false, false, false, 4, window );
	FrameBufferUniquePtr inner = FrameBuffer::New( 48, 24, false, false, false, 4, window );
	ASSERT_TRUE( outer && outer->created() && inner && inner->created() );

	outer->bind();
	outer->bind(); // Each bind pushes the view again.
	inner->bind();
	outer.reset();
	inner->unbind();

	int viewport[4]{};
	GLi->getViewport( viewport );
	EXPECT_EQ( viewport[2], windowViewport[2] );
	EXPECT_EQ( viewport[3], windowViewport[3] );
}
