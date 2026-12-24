#include <eepp/core/debug.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/system/color.hpp>
#include <eepp/systray.hpp>
#include <eepp/systray/uitraypresenter.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uilistbox.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::System::SystemTray;
using namespace EE::UI;
using namespace EE::Window;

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
	return "";
}

const char* backendName( TrayBackend backend ) {
	switch ( backend ) {
		case TrayBackend::None:
			return "none";
		case TrayBackend::StatusNotifierItem:
			return "StatusNotifierItem";
		case TrayBackend::XEmbed:
			return "XEmbed";
		case TrayBackend::Win32:
			return "Win32";
		case TrayBackend::Cocoa:
			return "Cocoa";
		case TrayBackend::Haiku:
			return "Haiku";
	}
	return "";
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
	return "";
}

/** A filled circle with a transparent background, in one of the sizes hosts ask for. */
Image circle( Uint32 size, Color color ) {
	Image image( size, size, 4 );
	const Float radius = size * 0.45f;
	const Float center = ( size - 1 ) * 0.5f;
	for ( Uint32 y = 0; y < size; ++y ) {
		for ( Uint32 x = 0; x < size; ++x ) {
			const Float distance =
				eesqrt( ( x - center ) * ( x - center ) + ( y - center ) * ( y - center ) );
			// One pixel of antialiasing at the edge.
			const Float coverage = eeclamp( radius - distance + 0.5f, 0.f, 1.f );
			image.setPixel( x, y, Color( color.r, color.g, color.b, coverage * 255 ) );
		}
	}
	return image;
}

} // namespace

EE_MAIN_FUNC int main( int, char** ) {
	UIApplication app( { 560, 520, "eepp - System Tray" } );
	auto* window = app.getWindow();
	Scene::MainThreadExecutor executor( app.getUI(), [] { Input::tryWakeUpEventLoop(); } );
	auto* layout = app.getUI()->loadLayoutFromString( R"xml(
		<LinearLayout orientation="vertical" layout_width="match_parent"
					  layout_height="match_parent" padding="8dp">
			<TextView id="status" layout_width="match_parent" text="Hidden" />
			<LinearLayout orientation="horizontal" layout_width="match_parent">
				<TextView text="Protocol (Linux, BSD):" layout_gravity="center_vertical" />
				<DropDownList id="backend" layout_width="180dp" selectedIndex="0">
					<item>Auto</item>
					<item>StatusNotifierItem</item>
					<item>XEmbed</item>
				</DropDownList>
			</LinearLayout>
			<CheckBox id="visible" layout_width="wrap_content" text="Show tray icon" checked="true" />
			<CheckBox id="close_to_tray" layout_width="wrap_content" text="Close to tray"
					  checked="true" />
			<CheckBox id="menu_mode" layout_width="wrap_content"
					  text="Open the menu on primary click" />
			<CheckBox id="template" layout_width="wrap_content"
					  text="Template image (macOS: drawn in the menu bar's color)" />
			<LinearLayout orientation="horizontal" layout_width="match_parent">
				<PushButton id="recolor" text="Change icon" />
				<PushButton id="rename" text="Change title" />
				<PushButton id="replace_menu" text="Replace menu" />
				<PushButton id="remove_menu" text="Remove menu" />
			</LinearLayout>
			<LinearLayout orientation="horizontal" layout_width="match_parent">
				<PushButton id="add_icon" text="Add icon" />
				<PushButton id="remove_icon" text="Remove icon" />
			</LinearLayout>
			<TextView layout_width="match_parent" text="Events:" />
			<ListBox id="log" layout_width="match_parent" layout_height="0dp"
					 layout_weight="1" />
		</LinearLayout>
	)xml" );
	auto* status = layout->find<UITextView>( "status" );
	auto* log = layout->find<UIListBox>( "log" );
	auto addLog = [log]( const std::string& text ) {
		log->addListBoxItem( text );
		log->getVerticalScrollBar()->setValue( 1 );
	};
	// Every tray callback runs on the main thread, whatever thread the backend uses.
	auto onMainThread = [&]( const char* callback ) {
		if ( !Engine::isMainThread() ) {
			addLog( String::format( "ERROR: %s callback off the main thread", callback ) );
			eeASSERT( false );
		}
	};

	std::unique_ptr<TrayIcon> icon;
	const Color colors[] = { Color( 0x3daee9ff ), Color( 0xf67400ff ), Color( 0x27ae60ff ) };
	size_t colorIndex = 0;
	bool templateImage = false;
	auto setColor = [&] {
		// A template image only provides a shape: macOS colors it to suit the menu bar.
		const auto color =
			templateImage ? Color::Black : colors[colorIndex++ % std::size( colors )];
		Image small = circle( 16, color );
		Image medium = circle( 32, color );
		Image large = circle( 64, color );
		const Image* images[] = { &small, &medium, &large };
		icon->setIcon( images );
		icon->setIconTemplate( templateImage );
	};

	// The window can always come back: from the icon, and from the menu for menu-only hosts.
	// Under Wayland, the token of the click lets the window take the focus.
	auto reveal = [&]( std::string_view activationToken = {} ) {
		window->activate( activationToken );
	};
	auto refreshStatus = [&] {
		const auto caps = icon->getCapabilities();
		status->setText( String::format(
			"State: %s · backend: %s · capabilities: 0x%x%s%s", stateName( icon->getState() ),
			backendName( icon->getBackend() ), caps,
			icon->getDiagnostic().message.empty() ? "" : "\n", icon->getDiagnostic().message ) );
		// Never leave the only window hidden without a working icon.
		if ( !window->isVisible() && icon->getState() != TrayState::Registered )
			reveal();
	};

	// Two menus to switch between, to see hosts follow a replaced menu.
	int clicks = 0;
	std::function<TrayMenu()> mainMenu;
	auto alternativeMenu = [&] {
		TrayMenu menu;
		menu.addItem( "Open", [&] {
			onMainThread( "menu" );
			reveal( icon->getActivationToken() );
		} );
		// Replacing the menu from its own callback is allowed.
		menu.addItem( "Back to the first menu", [&] {
			onMainThread( "menu" );
			icon->setMenu( mainMenu() );
		} );
		menu.addSeparator();
		menu.addItem( "Quit", [&] { app.requestQuit(); } );
		return menu;
	};
	mainMenu = [&] {
		TrayMenu menu;
		// KDE Plasma provides an activation token for menu selections too.
		menu.addItem( "Open", [&] {
			onMainThread( "menu" );
			reveal( icon->getActivationToken() );
		} );
		menu.addSeparator();
		menu.addCheckBox( "Notifications enabled", true, [&]( bool enabled ) {
			onMainThread( "menu" );
			addLog( enabled ? "Notifications enabled" : "Notifications disabled" );
		} );
		const auto speed = menu.addSubMenu( "Speed" );
		for ( const char* name : { "Slow", "Normal", "Fast" } ) {
			menu.addRadioButton(
				name, 0, std::string( name ) == "Normal",
				[&, name] {
					onMainThread( "menu" );
					addLog( std::string( "Speed: " ) + name );
				},
				speed );
		}
		const auto counter = menu.addItem( String::format( "Clicked %d times", clicks ) );
		menu.setItemEnabled( counter, false );
		menu.addItem( "Count", [&, counter] {
			onMainThread( "menu" );
			icon->getMenu().setItemText( counter, String::format( "Clicked %d times", ++clicks ) );
		} );
		menu.addSeparator();
		menu.addItem( "Quit", [&] { app.requestQuit(); } );
		return menu;
	};

	// The protocol is chosen when an icon is created: changing it creates the icon again.
	auto createIcon = [&]( TrayBackendPreference backend ) {
		icon.reset();
		icon = TrayIcon::create( executor, { "org.eepp.SystemTrayExample", backend } );
		if ( !icon )
			return false;
		// Legacy X11 trays draw no menu or tooltip: show them with eepp widgets there.
		UITrayPresenter::install( *icon, app );
		setColor();
		icon->setIconName( "applications-system" );
		icon->setTitle( "eepp System Tray" );
		icon->setToolTip( "eepp system tray example – ñandú" );
		icon->setInteraction( layout->find<UICheckBox>( "menu_mode" )->isChecked()
								  ? TrayInteraction::Menu
								  : TrayInteraction::Activate );
		icon->setOnStateChanged( [&]( TrayState ) {
			onMainThread( "state" );
			refreshStatus();
		} );
		icon->setOnEvent( [&]( const TrayEvent& event ) {
			onMainThread( "event" );
			addLog( String::format( "%s at %d,%d%s", eventName( event.type ), event.position.x,
									event.position.y,
									event.type == TrayEventType::Scroll
										? String::format( " delta %d", event.scrollDelta )
										: "" ) );
			if ( event.type != TrayEventType::Activate )
				return;
			if ( window->isVisible() && window->hasFocus() )
				window->hide();
			else
				reveal( event.activationToken );
		} );
		icon->setMenu( mainMenu() );
		if ( layout->find<UICheckBox>( "visible" )->isChecked() )
			icon->show();
		refreshStatus();
		return true;
	};
	if ( !createIcon( TrayBackendPreference::Auto ) )
		return EXIT_FAILURE;

	// More icons of the same application, each with an ID of its own.
	std::vector<std::unique_ptr<TrayIcon>> extras;
	int extraCount = 0;
	auto addIcon = [&] {
		const int number = ++extraCount;
		auto extra = TrayIcon::create(
			executor, { String::format( "org.eepp.SystemTrayExample.Extra%d", number ) } );
		if ( !extra )
			return;
		UITrayPresenter::install( *extra, app );
		Image image = circle( 32, colors[number % std::size( colors )] );
		extra->setIcon( image );
		extra->setTitle( String::format( "Extra icon %d", number ) );
		extra->setOnEvent( [&, number]( const TrayEvent& event ) {
			onMainThread( "event" );
			addLog( String::format( "Extra %d: %s", number, eventName( event.type ) ) );
		} );
		auto* target = extra.get();
		// An icon may destroy itself from its own callback.
		extra->getMenu().addItem( "Remove this icon", [&, target] {
			onMainThread( "menu" );
			std::erase_if( extras, [target]( const auto& item ) { return item.get() == target; } );
		} );
		extra->show();
		extras.push_back( std::move( extra ) );
	};

	window->setCloseRequestCallback( [&]( EE::Window::Window* closing ) {
		auto* closeToTray = layout->find<UICheckBox>( "close_to_tray" );
		if ( closing == window && closeToTray->isChecked() &&
			 icon->getState() == TrayState::Registered ) {
			window->hide();
			return false;
		}
		return app.handleCloseRequest( closing );
	} );
	layout->find( "backend" )->on( Event::OnItemSelected, [&]( const Event* event ) {
		const auto index =
			event->getNode()->asType<UIDropDownList>()->getListBox()->getItemSelectedIndex();
		const TrayBackendPreference backends[] = { TrayBackendPreference::Auto,
												   TrayBackendPreference::StatusNotifierItem,
												   TrayBackendPreference::XEmbed };
		if ( index < std::size( backends ) )
			createIcon( backends[index] );
	} );
	layout->find( "visible" )->on( Event::OnValueChange, [&]( const Event* event ) {
		if ( event->getNode()->asType<UICheckBox>()->isChecked() )
			icon->show();
		else
			icon->hide();
	} );
	layout->find( "menu_mode" )->on( Event::OnValueChange, [&]( const Event* event ) {
		icon->setInteraction( event->getNode()->asType<UICheckBox>()->isChecked()
								  ? TrayInteraction::Menu
								  : TrayInteraction::Activate );
	} );
	layout->find( "template" )->on( Event::OnValueChange, [&]( const Event* event ) {
		templateImage = event->getNode()->asType<UICheckBox>()->isChecked();
		setColor();
	} );
	layout->find( "recolor" )->onClick( [&]( auto ) { setColor(); } );
	int renames = 0;
	layout->find( "rename" )->onClick( [&]( auto ) {
		icon->setTitle( String::format( "eepp System Tray %d", ++renames ) );
		icon->setToolTip( String::format( "Renamed %d times", renames ) );
	} );
	layout->find( "replace_menu" )->onClick( [&]( auto ) { icon->setMenu( alternativeMenu() ); } );
	// Without a menu, context menu requests reach the event callback.
	layout->find( "remove_menu" )->onClick( [&]( auto ) { icon->clearMenu(); } );
	layout->find( "add_icon" )->onClick( [&]( auto ) { addIcon(); } );
	layout->find( "remove_icon" )->onClick( [&]( auto ) {
		if ( !extras.empty() )
			extras.pop_back();
	} );

	const int result = app.run();
	// The icons and their callbacks go before the executor and the UI they use.
	extras.clear();
	icon.reset();
	executor.shutdown();
	return result;
}
