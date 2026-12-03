// A background utility without windows: it lives in the system tray, and initializes graphics
// only if the tray needs eepp to draw its menu or tooltip (XEmbed).
#include <eepp/graphics/image.hpp>
#include <eepp/system/log.hpp>
#include <eepp/systray.hpp>
#include <eepp/systray/uitraypresenter.hpp>

using namespace EE;
using namespace EE::System::SystemTray;

EE_MAIN_FUNC int main( int, char** ) {
	TrayLoop loop;
	auto icon = TrayIcon::create( loop, { "org.eepp.SystemTrayAgent" } );
	if ( !icon )
		return EXIT_FAILURE;
	// Legacy X11 trays draw no menu or tooltip. The presenter draws them with eepp, creating
	// its windows only when first needed; other trays use their native ones.
	UITrayPresenter::install( *icon, loop );

	// A 16x16 checkerboard, so the icon is visible on any panel.
	Graphics::Image image( 16, 16, 4 );
	for ( unsigned y = 0; y < 16; ++y ) {
		for ( unsigned x = 0; x < 16; ++x ) {
			image.setPixel(
				x, y, ( ( x / 4 ) + ( y / 4 ) ) % 2 ? Color( 0x3daee9ff ) : Color( 0xeff0f1ff ) );
		}
	}
	icon->setIcon( image );
	icon->setTitle( "eepp agent" );
	icon->setToolTip( "eepp tray agent: no window, no renderer" );
	icon->setInteraction( TrayInteraction::Menu );

	int count = 0;
	auto& menu = icon->getMenu();
	const auto counter = menu.addItem( "Counted 0" );
	menu.setItemEnabled( counter, false );
	menu.addItem( "Count", [&] {
		icon->getMenu().setItemText( counter, "Counted " + std::to_string( ++count ) );
	} );
	menu.addSeparator();
	menu.addItem( "Quit", [&] { loop.quit(); } );

	bool registered = false;
	icon->setOnStateChanged( [&]( TrayState state ) {
		if ( state == TrayState::Registered ) {
			registered = true;
		} else if ( ( state == TrayState::Unavailable || state == TrayState::Error ) &&
					!registered ) {
			// Without a tray from the start, a background utility has no user interface: report
			// and exit. A tray lost later is usually a panel restarting: the icon comes back.
			Log::error( "No system tray: %s", icon->getDiagnostic().message );
			loop.quit();
		}
	} );
	icon->show();
	loop.run();
	return registered ? EXIT_SUCCESS : EXIT_FAILURE;
}
