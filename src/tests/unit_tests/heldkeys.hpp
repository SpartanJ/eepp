#ifndef EE_UNIT_TESTS_HELDKEYS_HPP
#define EE_UNIT_TESTS_HELDKEYS_HPP

#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

/** Forgets the keys that the user of the desktop holds, for tests that depend on the modifiers.
 * A new window is told about them even when it is hidden, but not about the ones pressed later:
 * call it once, after creating the windows of the test. */
inline void releaseHeldKeys() {
	EE::Window::Engine::instance()->updateInput();
	EE::Window::Engine::instance()->forEachWindow( []( EE::Window::Window* window ) {
		EE::Window::InputEvent event{};
		event.Type = EE::Window::InputEvent::KeyUp;
		event.WinID = window->getWindowID();
		event.key = {};
		window->getInput()->pushEvent( event );
	} );
}

#endif
