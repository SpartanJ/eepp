#include <eepp/core/memorymanager.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/system/color.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::Window;

// EE_MAIN_FUNC is needed by some platforms to be able to find the real application main
EE_MAIN_FUNC int main( int, char*[] ) {
	// Create a new window with vsync enabled
	auto win = Engine::instance()->createWindow( WindowSettings( 960, 640, "eepp - Empty Window" ),
												 ContextSettings( true ) );

	// Check if created
	if ( !win->isOpen() )
		return EXIT_FAILURE;

	// Set window background color
	win->setClearColor( RGB( 50, 50, 50 ) );

	// Set the MainLoop function and run it
	// This is the application loop, it will loop until the window is closed.
	// This is only a requirement if you want to support Emscripten builds ( WebGL + Canvas ).
	// This is the same as, except for Emscripten.
	// while ( win->isRunning() )
	// {
	//		MainLoop();
	// }
	win->runMainLoop( [win] {
		// Clear the screen buffer
		win->clear();

		// Create an instance of the primitive renderer
		Primitives p;

		// Change the color
		p.setColor( Color( 0, 255, 0, 150 ) );

		// Update the input
		win->getInput()->update();

		// Check if ESCAPE key is pressed
		if ( win->getInput()->isKeyDown( KEY_ESCAPE ) ) {
			// Close the window
			win->close();
		}

		// Draw a circle
		p.drawCircle( win->getCenter(), 200, 60 );

		// Draw frame
		win->display();
	} );

	// Destroy the engine instance. Destroys all the windows and engine singletons.
	Engine::destroySingleton();

	// If was compiled in debug mode it will print the memory manager report
	MemoryManager::showResults();

	return EXIT_SUCCESS;
}
