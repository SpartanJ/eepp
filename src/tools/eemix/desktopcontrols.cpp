#include "desktopcontrols.hpp"
#include "../guipreferences.hpp"

#include <algorithm>
#include <cmath>
#include <eepp/graphics/image.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/systray/uitraypresenter.hpp>
#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/window/displaymanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <utility>

namespace EEMix {

using namespace Audio;
using namespace EE::System;
using namespace EE::System::SystemTray;
namespace Keys = EE::System::GlobalShortcuts;
using namespace EE::UI;
using namespace EE::Scene;
using namespace EE::Window;

namespace {

constexpr std::array<const char*, 4> Actions{ "raise", "lower", "mute-output", "mute-input" };
constexpr std::array<const char*, 4> Labels{ "Volume up", "Volume down", "Mute output",
											 "Mute microphone" };
constexpr Uint32 OsdTimer = 0x65656d4f;

Keys::Trigger trigger( const Input* input, const std::string& text ) {
	if ( text == "XF86AudioRaiseVolume" )
		return { KEY_VOLUMEUP };
	if ( text == "XF86AudioLowerVolume" )
		return { KEY_VOLUMEDOWN };
	if ( text == "XF86AudioMute" )
		return { KEY_AUDIOMUTE };
	const auto value = KeyBindings::toShortcut( input, text );
	return { value.key, value.mod };
}

bool wayland() {
	const auto driver = Sys::getEnv( "SDL_VIDEODRIVER" );
	return driver == "wayland" || ( driver.empty() && !Sys::getEnv( "WAYLAND_DISPLAY" ).empty() );
}

} // namespace

DesktopControls::DesktopControls( UIApplication& app, Executor& executor,
								  MixerController& controller, const Translator& strings,
								  UISystemIconTheme* icons, const DesktopSettings& settings,
								  const GuiPreferences& gui, Callbacks callbacks ) :
	mApp( app ),
	mExecutor( executor ),
	mController( controller ),
	mStrings( strings ),
	mIcons( icons ),
	mSettings( settings ),
	mGui( gui ),
	mCallbacks( std::move( callbacks ) ) {}

DesktopControls::~DesktopControls() = default;

void DesktopControls::applyGuiPreferences() {
	for ( auto* scene : { mPopup, mOsd } ) {
		if ( scene )
			mGui.applyToSecondary( *scene, *mApp.getUI() );
	}
}

bool DesktopControls::canHide() const {
	return mTray && mTray->getState() == TrayState::Registered;
}

void DesktopControls::configureTray() {
	if ( !mSettings.useTray() ) {
		closePopup();
		mTray.reset();
		mTrayLevel = -1;
		mTrayIcon.clear();
		mCallbacks.changed();
		return;
	}
	if ( mTray ) {
		mTray->show();
		return;
	}
	mTray = TrayIcon::create( mExecutor, { "eemix" } );
	if ( !mTray )
		return;

	UITrayPresenter::install( *mTray, mApp );
	mTray->setTitle( "eemix" );
	mTray->setOnEvent( [this]( const TrayEvent& event ) { trayEvent( event ); } );
	mTray->setOnStateChanged( [this]( TrayState ) {
		if ( !canHide() )
			closePopup();
		mCallbacks.changed();
	} );
	TrayMenu menu;
	menu.addItem( mStrings.getString( "open_mixer", "Open Mixer" ).toUtf8(),
				  [this] { mCallbacks.showMixer( mTray->getActivationToken(), false ); } );
	mMuteItem = menu.addCheckBox( mStrings.getString( "mute_output", "Mute output" ).toUtf8(),
								  false, [this]( bool ) {
									  mController.muteDefault( Direction::Playback );
									  mCallbacks.changed();
								  } );
	menu.addItem( mStrings.getString( "preferences", "Preferences" ).toUtf8(),
				  [this] { mCallbacks.showMixer( mTray->getActivationToken(), true ); } );
	menu.addSeparator();
	menu.addItem( mStrings.getString( "quit", "Quit" ).toUtf8(), [this] { mCallbacks.quit(); } );
	mTray->setMenu( std::move( menu ) );
	update();
	mTray->show();
}

void DesktopControls::configureShortcuts() {
	mShortcutError.clear();
	++mShortcutRevision;
	if ( !mShortcuts ) {
		if ( !mSettings.shortcuts )
			return;
		mShortcuts = std::make_unique<Keys::Service>( mExecutor, Keys::Options{ "eemix" } );
		mShortcuts->setActivationCallback(
			[this]( const Keys::Activation& event ) { shortcut( event ); } );
		mShortcuts->setStateChangedCallback(
			[this]( const Keys::ServiceSnapshot& ) { mCallbacks.changed(); } );
	}
	std::vector<Keys::Shortcut> shortcuts;
	if ( mSettings.shortcuts ) {
		for ( size_t i = 0; i < Actions.size(); ++i ) {
			const auto& binding = mSettings.bindings[i];
			if ( binding.empty() )
				continue;
			const auto preferred = trigger( mApp.getWindow()->getInput(), binding );
			if ( preferred.key == KEY_UNKNOWN ) {
				mShortcutError = "Invalid shortcut: " + binding;
				continue;
			}
			shortcuts.push_back(
				{ Actions[i], mStrings.getString( Labels[i], Labels[i] ).toUtf8(), preferred } );
		}
	}
	(void)mShortcuts->setShortcuts( std::move( shortcuts ) )
		.then( mExecutor, [this, revision = mShortcutRevision](
							  const Result<Keys::ServiceSnapshot, Keys::Error>& result ) {
			if ( revision != mShortcutRevision )
				return;
			if ( !result )
				mShortcutError = result.error().message;
			mCallbacks.changed();
		} );
}

void DesktopControls::configurePortal() {
	if ( mShortcuts && mShortcuts->snapshot().capabilities.canConfigureShortcuts )
		(void)mShortcuts->configureShortcuts();
}

DesktopControls::ShortcutStatus DesktopControls::shortcutStatus() const {
	ShortcutStatus status;
	if ( !mSettings.shortcuts )
		return status;
	if ( !mShortcuts ) {
		status.message = mStrings.getString( "unavailable", "Unavailable" );
		return status;
	}
	const auto state = mShortcuts->snapshot();
	status.canConfigure = state.capabilities.canConfigureShortcuts;
	if ( !mShortcutError.empty() )
		status.message = String::fromUtf8( mShortcutError );
	else if ( state.error )
		status.message = String::fromUtf8( state.error->message );
	else if ( state.state == Keys::State::Registering )
		status.message =
			mStrings.getString( "waiting_shortcuts", "Waiting for shortcut registration" );
	for ( const auto& entry : state.effective ) {
		const auto action = std::ranges::find( Actions, entry.id );
		if ( action == Actions.end() )
			continue;
		auto& text = status.bindings[action - Actions.begin()];
		if ( entry.status == Keys::BindingStatus::Bound )
			text = entry.triggerDescription.empty() ? mStrings.getString( "bound", "Bound" )
													: String::fromUtf8( entry.triggerDescription );
		else
			text = entry.error ? String::fromUtf8( entry.error->message )
							   : mStrings.getString( "unbound", "Unbound" );
	}
	return status;
}

String DesktopControls::trayStatus() const {
	if ( !mSettings.useTray() )
		return mStrings.getString( "disabled", "Disabled" );
	if ( !mTray )
		return mStrings.getString( "unavailable", "Unavailable" );
	if ( canHide() )
		return mStrings.getString( "tray_registered", "Tray icon registered" );
	return String::fromUtf8( mTray->getDiagnostic().message );
}

void DesktopControls::setTrayImage( std::string name, int level ) {
	if ( mTrayIcon == name && mTrayLevel == level )
		return;
	mTrayIcon = std::move( name );
	mTrayLevel = level;
	mTray->setIconName( mTrayIcon );
	std::string svg =
		R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32">
		<rect x="1" y="1" width="30" height="30" rx="7" fill="#263b56"/>
		<path d="M6 12h5l6-5v18l-6-5H6z" fill="#f5f8ff"/>)";
	if ( level > 0 )
		svg += R"(<path d="M20 12c3 2 3 6 0 8" stroke="#77e1cf" stroke-width="2" fill="none"/>)";
	if ( level > 1 )
		svg += R"(<path d="M23 9c6 4 6 10 0 14" stroke="#77e1cf" stroke-width="2" fill="none"/>)";
	if ( level <= 0 )
		svg += R"(<path d="m21 14 6 6m0-6-6 6" stroke="#ffc19a" stroke-width="2"/>)";
	svg += "</svg>";
	Image image( reinterpret_cast<const Uint8*>( svg.data() ), svg.size(), 4 );
	mTray->setIcon( image );
}

void DesktopControls::update() {
	const auto& state = mController.state();
	if ( mTray ) {
		const auto* endpoint = state.endpoint( state.defaultPlayback );
		const bool muted = !endpoint || mController.muted( endpoint->id, endpoint->control );
		const int percent =
			endpoint ? std::lround( mController.volume( endpoint->id, endpoint->control ) * 100 )
					 : 0;
		const int level = !endpoint ? -1 : muted || !percent ? 0 : percent < 55 ? 1 : 2;
		const char* theme = level < 0	 ? "audio-volume-muted"
							: level == 0 ? "audio-volume-muted"
							: level == 1 ? "audio-volume-low"
										 : "audio-volume-high";
		setTrayImage( theme, level );
		const auto tooltip =
			endpoint ? ( endpoint->description.empty() ? endpoint->name : endpoint->description ) +
						   " · " + std::to_string( percent ) + "%"
					 : mStrings.getString( "no_server", "Waiting for the audio server" ).toUtf8();
		if ( mTray->getToolTip() != tooltip )
			mTray->setToolTip( tooltip );
		mTray->getMenu().setItemEnabled( mMuteItem, endpoint && endpoint->control.muteAccess ==
																	Access::Writable );
		mTray->getMenu().setItemChecked( mMuteItem, endpoint && muted );
	}
	if ( mPopupView )
		mPopupView->update( mPopup->getWindow()->isVisible(), mSettings.meters,
							mSettings.monitors );
	updateOsd();
}

void DesktopControls::trayEvent( const TrayEvent& event ) {
	if ( event.type == TrayEventType::Activate ) {
		if ( mTray->getBackend() == TrayBackend::XEmbed && event.hasPosition && !wayland() )
			showPopup( event );
		else
			mCallbacks.showMixer( event.activationToken, false );
	} else if ( event.type == TrayEventType::Scroll && !event.horizontalScroll &&
				event.scrollDelta ) {
		mController.adjustDefault( -std::clamp( event.scrollDelta, -10, 10 ) );
		mCallbacks.changed();
	} else if ( event.type == TrayEventType::SecondaryActivate ) {
		mController.muteDefault( Direction::Playback );
		mCallbacks.changed();
	}
}

void DesktopControls::shortcut( const Keys::Activation& activation ) {
	if ( !mSettings.shortcuts )
		return;
	if ( activation.id == Actions[0] )
		mController.adjustDefault( 1 );
	else if ( activation.id == Actions[1] )
		mController.adjustDefault( -1 );
	else if ( activation.id == Actions[2] )
		mController.muteDefault( Direction::Playback );
	else if ( activation.id == Actions[3] )
		mController.muteDefault( Direction::Capture );
	mCallbacks.changed();
}

void DesktopControls::place( EE::Window::Window* window, std::optional<Vector2i> anchor,
							 std::optional<Sizei> sizeDp ) {
	if ( wayland() )
		return;
	auto* displays = Engine::instance()->getDisplayManager();
	if ( !displays || !displays->getDisplayCount() )
		return;
	int index = std::clamp( mApp.getWindow()->getCurrentDisplayIndex(), 0,
							displays->getDisplayCount() - 1 );
	if ( anchor ) {
		for ( int i = 0; i < displays->getDisplayCount(); ++i ) {
			if ( displays->getDisplayIndex( i )->getBounds().contains( *anchor ) ) {
				index = i;
				break;
			}
		}
	}
	const auto area = displays->getDisplayIndex( index )->getUsableBounds();
	auto size = window->getSizeInScreenCoordinates();
	if ( sizeDp ) {
		const float scale = window->getPixelDensity() / window->getScale();
		size = { std::clamp( static_cast<int>( std::lround( sizeDp->x * scale ) ), 1,
							 std::max( 1, area.getWidth() ) ),
				 std::clamp( static_cast<int>( std::lround( sizeDp->y * scale ) ), 1,
							 std::max( 1, area.getHeight() ) ) };
		if ( size != window->getSizeInScreenCoordinates() )
			window->setSize( size.x, size.y );
	}
	const auto maxX = std::max( area.Left, area.Right - size.x );
	const auto maxY = std::max( area.Top, area.Bottom - size.y );
	const auto point =
		anchor ? Vector2i( anchor->x - size.x / 2, anchor->y > ( area.Top + area.Bottom ) / 2
													   ? anchor->y - size.y - 8
													   : anchor->y + 8 )
			   : Vector2i( ( area.Left + maxX ) / 2, maxY - 48 );
	window->setPosition( std::clamp( point.x, area.Left, maxX ),
						 std::clamp( point.y, area.Top, maxY ) );
}

UISceneNode* DesktopControls::createWindow( WindowSettings settings ) {
	auto* primary = mApp.getWindow();
	const auto& windowInfo = *primary->getWindowInfo();
	settings.Icon = windowInfo.WindowConfig.Icon;
	settings.PixelDensity = primary->getPixelDensityOverride();
	settings.DensityMode = primary->getPixelDensityMode();
	settings.DensityOverrides = primary->getDisplayDensityOverrides();
	auto* scene = mApp.createWindow( settings, windowInfo.ContextConfig );
	if ( scene )
		mGui.applyToSecondary( *scene, *mApp.getUI() );
	return scene;
}

void DesktopControls::showPopup( const TrayEvent& event ) {
	if ( mPopup && mPopup->getWindow()->isVisible() ) {
		closePopup();
		return;
	}
	if ( !mPopup ) {
		mPopup = createWindow(
			{ static_cast<Uint32>( mSettings.popupWidth ), 420, "eemix",
			  WindowStyle::Hidden | WindowStyle::Utility | WindowStyle::Borderless } );
		if ( !mPopup ) {
			mCallbacks.showMixer( event.activationToken, false );
			return;
		}
		auto current = mPopup->makeCurrent();
		auto* layout = mPopup->loadLayoutFromString( R"xml(
			<vbox lw="mp" lh="mp" padding="10dp">
				<vbox id="mixer" lw="mp" lh="0dp" layout_weight="1" />
				<PushButton id="open" lw="mp" lh="wc" />
			</vbox>)xml" );
		auto* open = layout->querySelector<UIPushButton>( "#open" );
		open->setText( mStrings.getString( "open_mixer", "Open Mixer" ) );
		open->onClick( [this]( const MouseEvent* ) {
			closePopup();
			mCallbacks.showMixer( {}, false );
		} );
		mPopupView = std::make_unique<MixerView>( *mPopup, mController, mStrings, mIcons,
												  MixerView::Page::Compact );
		mPopupView->widget()->setParent( layout->querySelector<UILinearLayout>( "#mixer" ) );
		auto* window = mPopup->getWindow();
		window->getInput()->pushCallback( [this]( InputEvent* event ) {
			if ( ( event->Type == InputEvent::Window &&
				   ( event->window.type == InputEvent::WindowKeyboardFocusLost ||
					 event->window.type == InputEvent::WindowHidden ||
					 event->window.type == InputEvent::WindowMinimized ) ) ||
				 ( event->Type == InputEvent::KeyDown && event->key.keysym.sym == KEY_ESCAPE ) )
				closePopup();
		} );
		window->setCloseRequestCallback( [this]( EE::Window::Window* ) {
			closePopup();
			return false;
		} );
	}
	auto* window = mPopup->getWindow();
	place( window, event.position, Sizei{ mSettings.popupWidth, 420 } );
	window->show();
	window->activate( event.activationToken );
	mPopupView->update( true, mSettings.meters, mSettings.monitors );
}

void DesktopControls::closePopup() {
	if ( mPopup ) {
		mPopupView->update( false, mSettings.meters, mSettings.monitors );
		if ( mPopup->getWindow()->isVisible() )
			mPopup->getWindow()->hide();
	}
}

void DesktopControls::updateOsd() {
	const auto osd = mController.osd();
	const auto* endpoint = mController.state().endpoint( osd.target );
	if ( !mSettings.osd || !endpoint ) {
		closeOsd();
		return;
	}
	if ( osd.accepted && osd.request != mShownOsd ) {
		mShownOsd = osd.request;
		if ( !mOsd ) {
			mOsd = createWindow( { 300, 102, "eemix volume",
								   WindowStyle::Hidden | WindowStyle::Utility |
									   WindowStyle::Borderless | WindowStyle::NoFocus } );
			if ( !mOsd )
				return;
			auto current = mOsd->makeCurrent();
			auto* view = mOsd->loadLayoutFromString( R"xml(
				<vbox lw="mp" lh="mp" padding="12dp">
					<TextView id="level" class="mixer-name" lw="mp" lh="wc" text_overflow="ellipsis" />
					<ProgressBar id="volume" lw="mp" lh="12dp" layout_margin_top="8dp" />
				</vbox>)xml" );
			mOsdText = view->querySelector<UITextView>( "#level" );
			mOsdVolume = view->querySelector<UIProgressBar>( "#volume" );
			mOsdVolume->setDisplayPercent( false );
		}
		place( mOsd->getWindow(), {}, Sizei{ 300, 102 } );
		mOsd->getWindow()->show();
		mOsdVisible = true;
		mOsd->removeActionsByTag( OsdTimer );
		mOsd->setTimeout( [this] { closeOsd(); }, Milliseconds( 1250 ), OsdTimer );
	}
	if ( mOsdVisible ) {
		const bool waiting = mController.pending( endpoint->id );
		const auto level = waiting ? mController.volume( endpoint->id, endpoint->control )
								   : endpoint->control.volume.level;
		auto label = endpoint->direction == Direction::Playback
						 ? mStrings.getString( "speaker", "Speaker" )
						 : mStrings.getString( "microphone", "Microphone" );
		label += " · " + String::toString( static_cast<int>( std::lround( level * 100.f ) ) ) + "%";
		if ( mController.muted( endpoint->id, endpoint->control ) )
			label += " · " + mStrings.getString( "muted", "Muted" );
		if ( waiting )
			label += " …";
		mOsdText->setText( label );
		mOsdVolume->setProgress( std::min( 100.f, 100.f * level ) );
	}
}

void DesktopControls::closeOsd() {
	if ( mOsd && std::exchange( mOsdVisible, false ) )
		mOsd->getWindow()->hide();
}

void DesktopControls::meter( const AudioMeterSample& sample ) {
	if ( mPopupView )
		mPopupView->meter( sample );
}

void DesktopControls::shutdown( std::function<void()> done ) {
	closePopup();
	closeOsd();
	mTray.reset();
	if ( mShortcuts ) {
		++mShortcutRevision;
		mShortcuts->setActivationCallback( {} );
		mShortcuts->setStateChangedCallback( {} );
		(void)mShortcuts->closeAsync().then(
			mExecutor, [done = std::move( done )]( const Result<void, Keys::Error>& ) { done(); } );
	} else {
		done();
	}
}

} // namespace EEMix
