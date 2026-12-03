// System tray integration driver: shows an icon with a menu and reports what happens on stdout,
// one event per line; stdin accepts show, hide, icon (swaps the icon's colors) and quit.
// src/tests/systray/sni_host.py runs it against a mock StatusNotifierItem watcher and host on a
// private bus, src/tests/systray/xembed_host.py against an X11 tray on a private X server.
#include <eepp/graphics/image.hpp>
#include <eepp/systray.hpp>
#include <iostream>
#include <string>
#include <thread>

using namespace EE;
using namespace EE::System::SystemTray;

namespace {

const char* stateName( TrayState state ) {
	switch ( state ) {
		case TrayState::Hidden:
			return "Hidden";
		case TrayState::Registering:
			return "Registering";
		case TrayState::Registered:
			return "Registered";
		case TrayState::Unavailable:
			return "Unavailable";
		case TrayState::Error:
			return "Error";
	}
	return "?";
}

const char* eventName( TrayEventType type ) {
	switch ( type ) {
		case TrayEventType::Activate:
			return "Activate";
		case TrayEventType::DoubleClick:
			return "DoubleClick";
		case TrayEventType::SecondaryActivate:
			return "SecondaryActivate";
		case TrayEventType::ContextMenu:
			return "ContextMenu";
		case TrayEventType::Scroll:
			return "Scroll";
	}
	return "?";
}

void say( const std::string& line ) {
	std::cout << line << std::endl;
}

} // namespace

// Keep the native console entry point when config.hpp renames main to SDL_main under MSVC.
#ifdef main
#undef main
#endif

int main() {
	TrayLoop loop;
	auto icon = TrayIcon::create( loop, { "org.eepp.SniTest" } );
	if ( !icon )
		return 1;
	// A 2x1 icon: opaque red, then half-transparent blue.
	const Uint8 pixels[] = { 255, 0, 0, 255, 0, 0, 255, 128 };
	Graphics::Image image( pixels, 2, 1, 4 );
	icon->setIcon( image );
	icon->setIconName( "eepp-test" );
	icon->setTitle( "eepp tray test" );
	icon->setToolTip( "Tool_tip" );
	icon->setOnStateChanged( [&]( TrayState state ) {
		say( std::string( "STATE " ) + stateName( state ) + " " + icon->getDiagnostic().message );
	} );
	icon->setOnEvent( [&]( const TrayEvent& event ) {
		say( std::string( "EVENT " ) + eventName( event.type ) + " " +
			 std::to_string( event.position.x ) + " " + std::to_string( event.position.y ) + " " +
			 std::to_string( event.scrollDelta ) + " " +
			 ( event.activationToken.empty() ? "-" : event.activationToken ) );
	} );

	auto& menu = icon->getMenu();
	menu.addItem( "_Open", [] { say( "ACTION Open" ); } );
	menu.addCheckBox( "Check", false, []( bool on ) {
		say( std::string( "ACTION Check " ) + ( on ? "1" : "0" ) );
	} );
	menu.addRadioButton( "First", 1, true, [] { say( "ACTION First" ); } );
	menu.addRadioButton( "Second", 1, false, [] { say( "ACTION Second" ); } );
	const auto more = menu.addSubMenu( "More" );
	menu.addItem(
		"Rename",
		[&] {
			say( "ACTION Rename" );
			icon->setTitle( "Renamed" );
		},
		more );
	const auto disabled = menu.addItem( "Disabled", [] { say( "ACTION Disabled" ); }, more );
	menu.setItemEnabled( disabled, false );
	menu.addItem( "Grow", [&] {
		say( "ACTION Grow" );
		icon->getMenu().addItem( "Added", [] { say( "ACTION Added" ); } );
	} );
	menu.addSeparator();
	menu.addItem( "Hide", [&] {
		say( "ACTION Hide" );
		icon->hide();
	} );
	menu.addItem( "Quit", [&] {
		say( "ACTION Quit" );
		loop.quit();
	} );
	icon->show();
	// The harness steers the icon through stdin; commands run on the main loop.
	std::thread input( [&] {
		std::string line;
		while ( std::getline( std::cin, line ) ) {
			const bool last = line == "quit";
			loop.execute( [&icon, &loop, line] {
				if ( line == "show" ) {
					icon->show();
				} else if ( line == "hide" ) {
					icon->hide();
				} else if ( line == "icon" ) {
					const Uint8 swapped[] = { 0, 0, 255, 128, 255, 0, 0, 255 };
					icon->setIcon( Graphics::Image( swapped, 2, 1, 4 ) );
				} else if ( line == "quit" ) {
					loop.quit();
				}
			} );
			if ( last )
				break;
		}
	} );
	// A menu Quit can end the loop while the reader still waits for input that may never come:
	// leave it blocked, the process exits anyway.
	input.detach();
	loop.run();
	icon.reset();
	say( "EXIT" );
	return 0;
}
