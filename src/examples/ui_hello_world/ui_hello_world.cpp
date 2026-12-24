#include <eepp/core/memorymanager.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idlewaiter.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

EE::Window::Window* win = NULL;

EE_MAIN_FUNC int main( int, char** ) {
	win = Engine::instance()->createWindow( WindowSettings( 640, 480, "eepp - UI Hello World" ),
											ContextSettings( true ) );
	// Early exit if window was not opened
	if ( !win->isOpen() )
		return EXIT_FAILURE;

	// Change the current working directory to the binary path to ensure the assets location
	// is always correct even if we load the application from other directory than the binary
	// path.
	FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
	// Create a new scene node to add our widgets.
	UISceneNode* uiSceneNode = UISceneNode::New();
	// Load a font to use as the default font in our UI.
	FontTrueType* font = FontTrueType::New( "NotoSans-Regular", "assets/fonts/NotoSans-Regular.ttf",
											*uiSceneNode->getResourceScope() )
							 .get();

	// Set the default font used in the scene node (otherwise we won't have any font to create
	// text views.
	uiSceneNode->getUIThemeManager()->setDefaultFont( font );

	// Add the new scene node to the scene manager.
	SceneManager::instance()->add( uiSceneNode );

	// Create a very simple Hello World with a TextView and a PushButton.
	static const char* layout = R"xml(
			<LinearLayout layout_width="match_parent"
						  layout_height="match_parent"
						  orientation="vertical">
				<TextView id="text_view"
						  layout_width="match_parent"
						  layout_height="wrap_content"
						  text="Hello, I am a TextView" />
				<PushButton id="button_view"
						layout_width="match_parent"
						layout_height="wrap_content"
						text="Hello, I am a PushButton" />
			</LinearLayout>
		)xml";
	uiSceneNode->loadLayoutFromString( layout );

	// Set the style to our "Hello World" widgets.
	uiSceneNode->setStyleSheet( R"css(
			* {
				font-size: 22dp;
			}

			TextView {
				background-color: white;
				color: black;
				text-align: center;
			}

			PushButton {
				background-color: red;
				color: white;
			}
		)css" );

	// Decides how long the loop waits for events: it polls while the app is in use and sleeps
	// after a few seconds without activity, until input, a wake-up or a pending timer.
	IdleWaiter idleWaiter;

	win->runMainLoop( [&idleWaiter] {
		// Update the input state
		win->getInput()->update();

		// Check if escape was pressed
		if ( win->getInput()->isKeyUp( KEY_ESCAPE ) ) {
			win->close();
		}

		// Update the UI scene.
		SceneManager::instance()->update();

		// Check if the UI has been invalidated ( needs redraw ).
		if ( SceneManager::instance()->getUISceneNode()->invalidated() ) {
			win->clear();

			// Redraw the UI scene.
			SceneManager::instance()->draw();

			// Display the scene to the screen.
			win->display();

			// A frame on screen is activity: it keeps the loop from sleeping.
			if ( win->isVisible() )
				idleWaiter.markActive();
		} else {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
			// Wait for an input event, a wake-up or the next pending timer or animation frame.
			idleWaiter.wait( win, false, SceneManager::instance()->getNextUpdateTime() );
#endif
		}
	} );

	Engine::destroySingleton();
	MemoryManager::showResults();

	return EXIT_SUCCESS;
}
