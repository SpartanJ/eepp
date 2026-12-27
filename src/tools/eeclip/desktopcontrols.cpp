#include "desktopcontrols.hpp"

#include <algorithm>
#include <eepp/graphics/image.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/systray/uitraypresenter.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/window/window.hpp>

namespace EEClip {

using namespace EE::System;
using namespace EE::System::SystemTray;
using namespace EE::UI;
namespace Keys = EE::System::GlobalShortcuts;

DesktopControls::DesktopControls( UIApplication& app, Executor& executor,
								  const Preferences& preferences, Callbacks callbacks ) :
	mApp( app ),
	mExecutor( executor ),
	mPreferences( preferences ),
	mCallbacks( std::move( callbacks ) ) {}

DesktopControls::~DesktopControls() = default;

void DesktopControls::configureTray() {
	if ( !mPreferences.tray ) {
		mTray.reset();
		mCallbacks.changed();
		return;
	}
	if ( mTray ) {
		mTray->show();
		return;
	}
	mTray = TrayIcon::create( mExecutor, { "eeclip" } );
	if ( !mTray )
		return;
	UITrayPresenter::install( *mTray, mApp );
	mTray->setTitle( "eeclip" );
	mTray->setToolTip( "eeclip" );
	mTray->setIconName( "eeclip" );
	const Graphics::Image icon( Sys::getResourcePath() + "assets/eeclip/eeclip.svg", 4 );
	mTray->setIcon( icon );
	mTray->setOnEvent( [this]( const TrayEvent& event ) {
		if ( event.type == TrayEventType::Activate )
			mCallbacks.toggle( event.hasPosition ? std::optional( event.position ) : std::nullopt,
							   event.activationToken );
	} );
	mTray->setOnStateChanged( [this]( TrayState ) { mCallbacks.changed(); } );

	auto& ui = *mApp.getUI();
	TrayMenu menu;
	menu.addItem( ui.i18n( "eeclip_show", "Show History" ).toUtf8(),
				  [this] { mCallbacks.show( mTray->getActivationToken() ); } );
	mPauseItem = menu.addCheckBox( ui.i18n( "eeclip_pause", "Pause Capture" ).toUtf8(), mPaused,
								   [this]( bool paused ) { mCallbacks.setPaused( paused ); } );
	menu.addItem( ui.i18n( "eeclip_clear", "Clear History…" ).toUtf8(),
				  [this] { mCallbacks.clear(); } );
	menu.addItem( ui.i18n( "eeclip_preferences_menu", "Preferences…" ).toUtf8(),
				  [this] { mCallbacks.showPreferences( mTray->getActivationToken() ); } );
	menu.addSeparator();
	menu.addItem( ui.i18n( "eeclip_quit", "Quit" ).toUtf8(), [this] { mCallbacks.quit(); } );
	mTray->setMenu( std::move( menu ) );
	mTray->show();
}

void DesktopControls::configureShortcut() {
	mTrigger.reset();
	if ( mPreferences.useShortcut && !mPreferences.shortcut.empty() ) {
		const auto keys =
			KeyBindings::toShortcut( mApp.getWindow()->getInput(), mPreferences.shortcut );
		if ( keys.key != EE::Window::KEY_UNKNOWN )
			mTrigger = Keys::Trigger{ keys.key, keys.mod };
	}
	if ( !mShortcuts ) {
		if ( !mTrigger ) {
			mCallbacks.changed();
			return;
		}
		mShortcuts = std::make_unique<Keys::Service>( mExecutor, Keys::Options{ "eeclip" } );
		mShortcuts->setActivationCallback( [this]( const Keys::Activation& activation ) {
			mCallbacks.toggle( std::nullopt, activation.activationToken.value_or( std::string() ) );
		} );
		mShortcuts->setStateChangedCallback(
			[this]( const Keys::ServiceSnapshot& ) { mCallbacks.changed(); } );
	}
	std::vector<Keys::Shortcut> shortcuts;
	if ( mTrigger ) {
		shortcuts.push_back(
			{ "show-history",
			  mApp.getUI()->i18n( "eeclip_open", "Show Clipboard History" ).toUtf8(), mTrigger } );
	}
	(void)mShortcuts->setShortcuts( std::move( shortcuts ) )
		.then( mExecutor, [this]( const Result<Keys::ServiceSnapshot, Keys::Error>& ) {
			mCallbacks.changed();
		} );
}

void DesktopControls::setPaused( bool paused ) {
	mPaused = paused;
	if ( mTray )
		mTray->getMenu().setItemChecked( mPauseItem, paused );
}

bool DesktopControls::shortcutBound() const {
	if ( !mShortcuts || !mTrigger )
		return false;
	const auto state = mShortcuts->snapshot();
	return std::ranges::find( state.effective, Keys::BindingStatus::Bound,
							  &Keys::BoundShortcut::status ) != state.effective.end();
}

String DesktopControls::trayStatus() const {
	if ( !mPreferences.tray || ( mTray && mTray->getState() == TrayState::Registered ) )
		return {};
	if ( !mTray || mTray->getDiagnostic().message.empty() )
		return mApp.getUI()->i18n( "eeclip_tray_waiting", "Waiting for a system tray" );
	return String::fromUtf8( mTray->getDiagnostic().message );
}

String DesktopControls::shortcutStatus() const {
	if ( !mPreferences.useShortcut || shortcutBound() )
		return {};
	if ( !mTrigger )
		return mApp.getUI()->i18n( "eeclip_invalid_shortcut", "This shortcut is not valid" );
	const auto state = mShortcuts->snapshot();
	for ( const auto& shortcut : state.effective ) {
		if ( shortcut.error )
			return String::fromUtf8( shortcut.error->message );
	}
	if ( state.error )
		return String::fromUtf8( state.error->message );
	return mApp.getUI()->i18n( "eeclip_shortcut_waiting", "Waiting for the desktop" );
}

void DesktopControls::shutdown( std::function<void()> done ) {
	mTray.reset();
	if ( !mShortcuts ) {
		done();
		return;
	}
	mShortcuts->setActivationCallback( {} );
	mShortcuts->setStateChangedCallback( {} );
	(void)mShortcuts->closeAsync().then(
		mExecutor, [done = std::move( done )]( const Result<void, Keys::Error>& ) { done(); } );
}

} // namespace EEClip
