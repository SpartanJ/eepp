#include "../guipreferences.hpp"
#include "desktopcontrols.hpp"
#include "mixerslider.hpp"
#include "volumefeedback.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <eepp/core/string.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/inifile.hpp>
#include <eepp/system/ipc.hpp>
#include <eepp/system/locale.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/tools/uisettingspanel.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <eepp/ui/uisystemicontheme.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextspan.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/displaymanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <mutex>
#include <utility>

namespace EEMix {

using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;
using namespace Audio;

namespace {

#if EE_PLATFORM == EE_PLATFORM_MACOS
// The Dock shows it while the application runs: its margins match those of the bundle's icon.
constexpr auto WindowIcon = "assets/icon/eemix-macos.png";
#else
constexpr auto WindowIcon = "assets/eemix/eemix.svg";
#endif

constexpr Uint32 DispatchTimer = 0x65656d44;
constexpr Uint32 TrayStartupTimer = 0x65656d54;
constexpr unsigned PreferencesTab = 5;
constexpr unsigned NoVolumeCue = VolumeCues.size();
constexpr std::array<const char*, 4> ShortcutKeys{ "raise", "lower", "mute-output", "mute-input" };

enum class Launch : Uint8 { Normal, Tray, Show, Preferences, Quit };

bool startsHidden( const DesktopSettings& desktop, Launch launch ) {
	return desktop.useTray() &&
		   ( launch == Launch::Tray || ( launch == Launch::Normal && desktop.startInTray ) );
}

class Instance {
  public:
	IPC::Status listen( std::string_view name ) {
		return mIPC.listen( name, [this]( const void* data, size_t size ) {
			const std::string_view message( static_cast<const char*>( data ), size );
			std::optional<Launch> action;
			if ( message == "quit" )
				action = Launch::Quit;
			else if ( message == "preferences" )
				action = Launch::Preferences;
			else if ( message == "show" )
				action = Launch::Show;
			else if ( message == "launch" )
				action = Launch::Normal;
			if ( !action )
				return;
			std::lock_guard lock( mMutex );
			if ( mReceive )
				mReceive( *action );
			else if ( mPending != Launch::Quit )
				mPending = *action;
		} );
	}
	void attach( std::function<void( Launch )> receiver ) {
		std::lock_guard lock( mMutex );
		mReceive = std::move( receiver );
		if ( mPending )
			mReceive( *std::exchange( mPending, std::nullopt ) );
	}
	void close() { mIPC.close(); }

  private:
	std::mutex mMutex;
	std::function<void( Launch )> mReceive;
	std::optional<Launch> mPending;
	IPC mIPC;
};

struct Preferences {
	explicit Preferences( bool useConfig ) :
		directory( useConfig ? Sys::getConfigPath( "eemix" ) : "" ) {
		if ( !directory.empty() ) {
			FileSystem::dirAddSlashAtEnd( directory );
			file = directory + "eemix.ini";
		}
		const bool newProfile = file.empty() || !FileSystem::fileExists( file );
		if ( !newProfile )
			ini.loadFromFile( file );
		gui.load( ini, newProfile );
		width = std::clamp( ini.getValueI( "window", "width", 770 ), 520, 3840 );
		height = std::clamp( ini.getValueI( "window", "height", 595 ), 360, 2160 );
		desktop.tray = ini.getValueB( "desktop", "tray", true );
		desktop.startInTray = ini.getValueB( "desktop", "start_in_tray", false );
		desktop.popupWidth =
			std::clamp( ini.getValueI( "desktop", "popup_width", desktop.popupWidth ),
						DesktopSettings::MinPopupWidth, DesktopSettings::MaxPopupWidth );
		desktop.osd = ini.getValueB( "desktop", "osd", true );
		desktop.shortcuts = ini.getValueB( "desktop", "shortcuts", true );
		desktop.meters = ini.getValueB( "mixer", "meters", true );
		desktop.monitors = ini.getValueB( "mixer", "monitors", false );
		const auto cue = ini.getValue( "mixer", "volume_feedback_sound", VolumeCues.front().key );
		if ( cue == "none" || !ini.getValueB( "mixer", "volume_feedback", true ) ) {
			volumeCue = NoVolumeCue;
		} else {
			for ( unsigned i = 0; i < VolumeCues.size(); ++i ) {
				if ( cue == VolumeCues[i].key )
					volumeCue = i;
			}
		}
		for ( size_t i = 0; i < ShortcutKeys.size(); ++i )
			desktop.bindings[i] = ini.getValue( "keys", ShortcutKeys[i], desktop.bindings[i] );
	}

	void save( const MixerController& controller, EE::Window::Window& window, unsigned tab ) {
		if ( file.empty() )
			return;
		const auto size = window.getSize();
		const auto pos = window.getPosition();
		ini.setValueI( "window", "width", size.x );
		ini.setValueI( "window", "height", size.y );
		ini.setValueI( "window", "x", pos.x );
		ini.setValueI( "window", "y", pos.y );
		ini.setValueU( "window", "tab", tab );
		ini.setValueB( "desktop", "tray", desktop.tray );
		ini.setValueB( "desktop", "start_in_tray", desktop.startInTray );
		ini.setValueI( "desktop", "popup_width", desktop.popupWidth );
		ini.setValueB( "desktop", "osd", desktop.osd );
		ini.setValueB( "desktop", "shortcuts", desktop.shortcuts );
		ini.setValueB( "mixer", "meters", desktop.meters );
		ini.setValueB( "mixer", "monitors", desktop.monitors );
		ini.deleteValue( "mixer", "volume_feedback" );
		ini.setValue( "mixer", "volume_feedback_sound",
					  hasVolumeCue() ? VolumeCues[volumeCue].key : "none" );
		ini.setValueB( "mixer", "boost", controller.boost );
		ini.setValueB( "mixer", "unmute_on_raise", controller.unmuteOnRaise );
		ini.setValueI( "mixer", "step", std::lround( 100.f * controller.step ) );
		for ( size_t i = 0; i < ShortcutKeys.size(); ++i )
			ini.setValue( "keys", ShortcutKeys[i], desktop.bindings[i] );
		saveGui();
	}

	void saveGui() {
		if ( file.empty() )
			return;
		gui.save( ini );
		FileSystem::makeDir( directory, true );
		ini.path( file );
		if ( !ini.writeFileAtomic() )
			Log::warning( "eemix could not save preferences" );
	}

	bool hasVolumeCue() const { return volumeCue != NoVolumeCue; }

	std::string directory, file;
	IniFile ini;
	DesktopSettings desktop;
	GuiPreferences gui;
	unsigned width{}, height{};
	unsigned volumeCue{};
};

std::unique_ptr<UIApplication> createUI( Preferences& settings, Launch launch, bool supported ) {
	WindowSettings window{
		supported ? settings.width : 500u,
		supported ? settings.height : 220u,
		"eemix",
		WindowStyle::Default |
			( supported && startsHidden( settings.desktop, launch ) ? WindowStyle::Hidden : 0u ),
		WindowBackend::Default,
		32,
		Sys::getResourcePath() + WindowIcon };
	UIApplication::Settings app;
	if ( supported ) {
		settings.gui.configureWindow( window );
		app.threadPool = ThreadPool::createShared( 1 );
	}
	app.idle.idleGrace = Milliseconds( 250 );
	app.idle.maxSleep = std::nullopt;
	return supported
			   ? settings.gui.createApplication( window, app, [&settings] { settings.saveGui(); } )
			   : std::make_unique<UIApplication>( window, app,
												  ContextSettings::desktop2D( false ) );
}

void loadStrings( Translator& strings ) {
	strings.setCurrentLanguage( std::string( LocaleId::systemUiLanguage().getTag() ) );
	strings.loadFromDirectory( Sys::getResourcePath() + "assets/eemix/i18n" );
}

int runUnavailable( UIApplication& app, Instance& instance ) {
	auto* scene = app.getUI();
	auto* message = scene
						->loadLayoutFromString( R"xml(
		<TextView id="unsupported-platform" lw="mp" lh="mp" padding="24dp" gravity="center"
			word-wrap="true" />)xml" )
						->asType<UITextView>();
	Translator strings;
	loadStrings( strings );
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	message->setText( strings.getString( "no_audio_backend",
										 "This build of eemix has no system audio backend." ) );
#else
	message->setText( strings.getString(
		"unsupported_platform", "System audio control is unsupported on this platform." ) );
#endif
	MainThreadExecutor executor( scene, [] { Input::wakeUpEventLoop(); } );
	instance.attach( [&app, &executor]( Launch launch ) {
		executor.execute( [&app, launch] {
			if ( launch == Launch::Quit )
				app.requestQuit();
			else if ( auto* window = app.getWindow() ) {
				window->show();
				if ( window->isMinimized() )
					window->restore();
				window->activate();
			}
		} );
	} );
	const auto result = app.run();
	instance.close();
	return result;
}

class Application {
  public:
	Application( UIApplication&, Preferences&, Launch );
	~Application();
	int run() { return mApp.run(); }
	void handle( Launch );

  private:
	Preferences& mSettings;
	UIApplication& mApp;
	UISceneNode& mScene;
	MainThreadExecutor mExecutor;
	std::unique_ptr<ThreadPool> mIconWorker;
	std::shared_ptr<UISystemIconTheme> mIcons;
	System::Translator mStrings;
	std::atomic<bool> mAudioQueued{};
	AudioManager mAudio;
	MixerController mController;
	VolumeFeedback mVolumeFeedback;
	AudioManager::Listener mListener;
	std::unique_ptr<DesktopControls> mDesktop;
	std::array<std::unique_ptr<MixerView>, PreferencesTab> mViews;
	std::array<UITextInput*, 4> mBindings{};
	std::array<UITextView*, 4> mBindingStatuses{};
	UITabWidget* mTabs{};
	UITextSpan* mStatus{};
	UITextView* mFeedback{};
	UITextView* mServer{};
	UITextView* mTrayStatus{};
	UITextView* mKeyStatus{};
	UIPushButton* mPortalSettings{};
	std::optional<MonotonicClock::TimePoint> mDispatchAt;
	Uint32 mInputCallback{};
	bool mAudioChanged{};
	bool mClosing{};
	bool mWaitingTray{};
	bool mHiddenToTray{};

	void layout();
	void preferences();
	void showGuiSettings();
	void queueDispatch();
	void dispatch();
	void refresh();
	void show( std::string_view activation = {}, bool preferences = false );
	void quit();
	void restorePosition();
	String label( const char* key, const char* english ) const {
		return mStrings.getString( key, english );
	}
};

Application::Application( UIApplication& app, Preferences& settings, Launch launch ) :
	mSettings( settings ),
	mApp( app ),
	mScene( *mApp.getUI() ),
	mExecutor( &mScene, [] { Input::wakeUpEventLoop(); } ),
	mAudio( AudioManagerOptions{ [this] { queueDispatch(); } } ),
	mController( mAudio ),
	mVolumeFeedback( mScene ) {
	mSettings.gui.apply( mApp, settings.directory.empty() ? "" : settings.directory + "themes" );
	loadStrings( mStrings );
	mIconWorker = ThreadPool::createUnique( 1 );
	mIcons = UISystemIconTheme::New( *mIconWorker, mExecutor );
	mIcons->setOnIconsLoaded( [this] { mScene.invalidateDraw(); } );
	mController.boost = settings.ini.getValueB( "mixer", "boost" );
	mController.unmuteOnRaise = settings.ini.getValueB( "mixer", "unmute_on_raise" );
	mController.step = .01f * std::clamp( settings.ini.getValueI( "mixer", "step", 5 ), 1, 25 );
	mApp.setQuitPolicy( UIApplication::QuitPolicy::Explicit );
	auto* window = mApp.getWindow();
	window->setMinimumSize( 520, 360 );
	restorePosition();

	mDesktop = std::make_unique<DesktopControls>(
		mApp, mExecutor, mController, mStrings, mIcons.get(), settings.desktop, settings.gui,
		DesktopControls::Callbacks{
			[this]( std::string_view token, bool prefs ) { show( token, prefs ); },
			[this] { quit(); }, [this] { refresh(); } } );
	layout();

	mListener = mAudio.subscribe(
		{ [this]( const AudioManager::Snapshot& snapshot ) {
			 mController.observe( snapshot );
			 mAudioChanged = true;
		 },
		  [this]( const CommandResult& result ) {
			  if ( mController.complete( result ) && mSettings.hasVolumeCue() )
				  mVolumeFeedback.play( mSettings.volumeCue );
			  mAudioChanged = true;
		  },
		  [this]( const AudioMeterSample& sample ) {
			  mViews[std::min( mTabs->getTabSelectedIndex(), PreferencesTab - 1 )]->meter( sample );
			  mDesktop->meter( sample );
		  } } );
	window->setCloseRequestCallback( [this]( EE::Window::Window* window ) {
		if ( mSettings.desktop.tray && mDesktop->canHide() ) {
			mHiddenToTray = true;
			window->hide();
			refresh();
		} else {
			quit();
		}
		return false;
	} );
	window->setQuitCallback( [this]( EE::Window::Window* ) { quit(); } );
	mInputCallback = window->getInput()->pushCallback( [this]( InputEvent* event ) {
		if ( event->Type != InputEvent::Window )
			return;
		switch ( event->window.type ) {
			case InputEvent::WindowHidden:
			case InputEvent::WindowMinimized:
			case InputEvent::WindowShown:
			case InputEvent::WindowRestored:
				// Visibility flags are authoritative after the native event finishes.
				mExecutor.execute( [this] { refresh(); } );
				break;
			default:
				break;
		}
	} );
	mWaitingTray = startsHidden( settings.desktop, launch );
	mDesktop->configureTray();
	mDesktop->configureShortcuts();
	if ( mWaitingTray ) {
		mScene.setTimeout(
			[this] {
				if ( mWaitingTray )
					show();
			},
			Seconds( 2 ), TrayStartupTimer );
	}
	if ( launch == Launch::Preferences )
		show( {}, true );
	mAudio.start();
	refresh();
}

Application::~Application() {
	mApp.getWindow()->getInput()->popCallback( mInputCallback );
	mAudio.stop();
	mListener = {};
	mDesktop.reset();
	for ( auto& view : mViews )
		view.reset();
	mIcons->setOnIconsLoaded( {} );
	mIcons.reset();
	mIconWorker.reset();
	mExecutor.shutdown();
}

void Application::restorePosition() {
	if ( !mSettings.ini.keyValueExists( "window", "x" ) ||
		 !Sys::getEnv( "WAYLAND_DISPLAY" ).empty() )
		return;
	const Vector2i position( mSettings.ini.getValueI( "window", "x" ),
							 mSettings.ini.getValueI( "window", "y" ) );
	auto* displays = Engine::instance()->getDisplayManager();
	for ( int i = 0; displays && i < displays->getDisplayCount(); ++i ) {
		if ( displays->getDisplayIndex( i )->getUsableBounds().contains( position ) ) {
			mApp.getWindow()->setPosition( position.x, position.y );
			break;
		}
	}
}

void Application::layout() {
	UIWidgetCreator::registerWidget( "MixerSlider", MixerSlider::New );
	mScene.combineStyleSheet( R"css(
		.mixer-header { padding: 12dp 14dp; }
		.mixer-heading { color: var(--font); white-space: nowrap; }
		.mixer-title { font-size: 20dp; font-weight: bold; }
		.mixer-status { font-size: 12dp; margin-left: 12dp; }
		.mixer-detail { opacity: .8; }
		.mixer-name { font-weight: bold; font-size: 14dp; }
		.mixer-value { margin-right: 8dp; }
		.mixer-volume::hfill { background-color: var(--primary); border-radius: 4dp; }
		.mixer-row { padding: 10dp 12dp; margin: 6dp 8dp; border-radius: 5dp;
			background-color: light-dark(#edf1f5, #292e38); }
		.mixer-row button { margin-left: 5dp; }
		.mixer-peak { margin-top: 5dp; border-radius: 3dp;
			background-color: light-dark(#d4dce5, #3d4656); }
		.mixer-peak::filler { background-color: light-dark(#147d72, #77e1cf); }
		.mixer-empty { margin: 16dp; }
		.mixer-footer { padding: 7dp 14dp; }
		.mixer-settings { padding: 12dp 14dp; }
		.settings-section { padding: 12dp 14dp; margin-bottom: 12dp; border-radius: 5dp;
			background-color: light-dark(#edf1f5, #292e38); }
		.settings-heading { font-size: 14dp; font-weight: bold; margin-bottom: 2dp; }
		.settings-row { margin-top: 8dp; }
		.settings-note { font-size: 11dp; color: light-dark(#475163, #aeb8c7); }
	)css" );
	auto* layout = mScene.loadLayoutFromString( R"xml(
		<vbox lw="mp" lh="mp">
			<hbox class="mixer-header" lw="mp" lh="wc">
				<RichText class="mixer-heading" lw="0dp" lh="wc" layout_weight="1"
					layout_gravity="center_vertical"><span class="mixer-title">eemix</span><span
					id="status" class="mixer-status" /></RichText>
				<PushButton id="reconnect" lw="wc" lh="wc" layout_gravity="center_vertical" />
			</hbox>
			<TabWidget id="tabs" lw="mp" lh="0dp" layout_weight="1" tab-closable="false" />
			<TextView id="feedback" class="mixer-footer" lw="mp" lh="wc" text-overflow="ellipsis" />
		</vbox>)xml" );
	mTabs = layout->querySelector<UITabWidget>( "#tabs" );
	mStatus = layout->querySelector<UITextSpan>( "#status" );
	mFeedback = layout->querySelector<UITextView>( "#feedback" );
	mFeedback->setAccessibilityLive( AccessibilityLive::Polite );
	auto* reconnect = layout->querySelector<UIPushButton>( "#reconnect" );
	reconnect->setText( label( "reconnect", "Reconnect" ) );
	reconnect->onClick( [this]( const MouseEvent* ) {
		mController.clearFeedback();
		mAudio.reconnect();
	} );

	constexpr std::array<const char*, PreferencesTab> names{ "Playback", "Recording", "Outputs",
															 "Inputs", "Configuration" };
	for ( unsigned i = 0; i < mViews.size(); ++i ) {
		mViews[i] = std::make_unique<MixerView>( mScene, mController, mStrings, mIcons.get(),
												 static_cast<MixerView::Page>( i ) );
		mTabs->add( label( names[i], names[i] ), mViews[i]->widget() );
	}
	preferences();
	mTabs->setTabSelected(
		std::min<unsigned>( mSettings.ini.getValueU( "window", "tab", 0 ), PreferencesTab ) );
	mTabs->on( Event::OnTabSelected, [this]( const Event* ) { refresh(); } );
}

void Application::preferences() {
	auto* panel = mScene.loadLayoutFromString( R"xml(
		<ScrollView lw="mp" lh="mp" hscroll-mode="off">
			<vbox class="mixer-settings" lw="mp" lh="wc">
				<PushButton id="interface-settings" lw="wc" lh="wc" layout_gravity="right"
					margin-bottom="12dp" />
				<vbox class="settings-section" lw="mp" lh="wc">
					<TextView id="volume-heading" class="settings-heading" lw="mp" lh="wc" />
					<CheckBox id="boost" class="settings-row" lw="mp" lh="wc" />
					<CheckBox id="unmute" class="settings-row" lw="mp" lh="wc" />
					<hbox class="settings-row" lw="mp" lh="wc">
						<TextView id="step-text" lw="164dp" lh="wc" word-wrap="true"
							layout_gravity="center_vertical" />
						<MixerSlider id="step" lw="0dp" lh="24dp" layout_weight="1"
							layout_gravity="center_vertical" />
						<TextView id="step-value" lw="48dp" lh="wc" gravity="right"
							layout_gravity="center_vertical" />
					</hbox>
					<hbox class="settings-row" lw="mp" lh="wc">
						<TextView id="volume-feedback-label" lw="164dp" lh="wc" word-wrap="true"
							layout_gravity="center_vertical" margin-right="8dp" />
						<DropDownList id="volume-feedback-sound" lw="0dp" lh="26dp" layout_weight="1"
							layout_gravity="center_vertical" margin-right="8dp" />
						<PushButton id="volume-feedback-preview" lw="wc" lh="wc"
							layout_gravity="center_vertical" />
					</hbox>
					<CheckBox id="meters" class="settings-row" lw="mp" lh="wc" />
					<CheckBox id="monitors" class="settings-row" lw="mp" lh="wc" />
				</vbox>
				<vbox class="settings-section" lw="mp" lh="wc">
					<TextView id="desktop-heading" class="settings-heading" lw="mp" lh="wc" />
					<CheckBox id="start-in-tray" class="settings-row" lw="mp" lh="wc" />
					<CheckBox id="tray" class="settings-row" lw="mp" lh="wc" />
					<hbox class="settings-row" lw="mp" lh="wc">
						<TextView id="popup-width-label" lw="164dp" lh="wc" word-wrap="true"
							layout_gravity="center_vertical" margin-right="8dp" />
						<SpinBox id="popup-width" lw="84dp" lh="26dp"
							layout_gravity="center_vertical" />
					</hbox>
					<CheckBox id="osd" class="settings-row" lw="mp" lh="wc" />
					<TextView id="tray-status" class="settings-row settings-note" lw="mp" lh="wc"
						word-wrap="true" />
				</vbox>
				<vbox class="settings-section" lw="mp" lh="wc">
					<TextView id="keys-heading" class="settings-heading" lw="mp" lh="wc" />
					<CheckBox id="shortcuts" class="settings-row" lw="mp" lh="wc" />
					<TextView id="key-status" class="settings-row settings-note" lw="mp" lh="wc"
						word-wrap="true" />
					<vbox id="keys" lw="mp" lh="wc" />
					<hbox class="settings-row" lw="mp" lh="wc">
						<PushButton id="apply" lw="wc" lh="wc" margin-right="8dp" />
						<PushButton id="portal" lw="wc" lh="wc" />
					</hbox>
				</vbox>
				<vbox class="settings-section" lw="mp" lh="wc">
					<TextView id="connection-heading" class="settings-heading" lw="mp" lh="wc" />
					<TextView id="server" class="settings-row" lw="mp" lh="wc" word-wrap="true" />
				</vbox>
			</vbox>
		</ScrollView>)xml" );
	auto* interfaceSettings = panel->querySelector<UIPushButton>( "#interface-settings" );
	interfaceSettings->setText( label( "interface_settings_ellipsis", "Interface Settings…" ) );
	interfaceSettings->onClick( [this]( const MouseEvent* ) { showGuiSettings(); } );
	panel->querySelector<UITextView>( "#volume-heading" )->setText( label( "volume", "Volume" ) );
	panel->querySelector<UITextView>( "#desktop-heading" )
		->setText( label( "desktop", "Desktop" ) );
	panel->querySelector<UITextView>( "#keys-heading" )
		->setText( label( "shortcuts", "Shortcuts" ) );
	panel->querySelector<UITextView>( "#connection-heading" )
		->setText( label( "audio_server", "Audio server" ) );
	const auto checkbox = [this, panel]( const char* selector, const char* text, bool& value,
										 void ( DesktopControls::*updated )() = nullptr ) {
		auto* box = panel->querySelector<UICheckBox>( selector );
		box->setText( label( text, text ) );
		box->setChecked( value );
		box->on( Event::OnValueChange, [this, box, &value, updated]( const Event* ) {
			value = box->isChecked();
			if ( updated )
				( mDesktop.get()->*updated )();
			refresh();
		} );
	};
	auto& desktop = mSettings.desktop;
	checkbox( "#boost", "Allow amplification up to 150%", mController.boost );
	checkbox( "#meters", "Show peak meters", desktop.meters );
	checkbox( "#monitors", "Show monitor sources", desktop.monitors );
	checkbox( "#unmute", "Unmute when raising volume", mController.unmuteOnRaise );
	checkbox( "#start-in-tray", "Start in the system tray", desktop.startInTray,
			  &DesktopControls::configureTray );
	checkbox( "#tray", "Keep mixer in the system tray when closed", desktop.tray,
			  &DesktopControls::configureTray );
	checkbox( "#osd", "Show the volume overlay", desktop.osd );
	checkbox( "#shortcuts", "Enable global shortcuts", desktop.shortcuts,
			  &DesktopControls::configureShortcuts );

	const auto cueLabel = label( "volume_feedback_sound", "Feedback sound" );
	panel->querySelector<UITextView>( "#volume-feedback-label" )->setText( cueLabel );
	auto* cuePicker = panel->querySelector<UIDropDownList>( "#volume-feedback-sound" );
	cuePicker->setAccessibilityLabel( cueLabel );
	cuePicker->getListBox()->addListBoxItem( label( "volume_feedback_none", "None" ) );
	for ( const auto& cue : VolumeCues )
		cuePicker->getListBox()->addListBoxItem( label( cue.name, cue.name ) );
	cuePicker->getListBox()->setSelected( mSettings.hasVolumeCue() ? mSettings.volumeCue + 1 : 0u );
	auto* cuePreview = panel->querySelector<UIPushButton>( "#volume-feedback-preview" );
	cuePreview->setText( label( "preview_sound", "Preview" ) );
	cuePreview->setEnabled( mSettings.hasVolumeCue() );
	cuePreview->onClick( [this]( const MouseEvent* ) {
		if ( mSettings.hasVolumeCue() )
			mVolumeFeedback.play( mSettings.volumeCue, true );
	} );
	cuePicker->on( Event::OnItemSelected, [this, cuePicker, cuePreview]( const Event* ) {
		const auto selection = cuePicker->getListBox()->getItemSelectedIndex();
		if ( selection > VolumeCues.size() )
			return;
		mSettings.volumeCue = selection == 0 ? NoVolumeCue : selection - 1;
		cuePreview->setEnabled( mSettings.hasVolumeCue() );
		if ( !mSettings.hasVolumeCue() )
			mVolumeFeedback.stop();
	} );

	const auto popupWidthLabel = label( "popup_width", "Maximum tray popup width (dp)" );
	panel->querySelector<UITextView>( "#popup-width-label" )->setText( popupWidthLabel );
	auto* popupWidth = panel->querySelector<UISpinBox>( "#popup-width" );
	popupWidth->setAccessibilityLabel( popupWidthLabel );
	popupWidth->setMaxValue( DesktopSettings::MaxPopupWidth );
	popupWidth->setMinValue( DesktopSettings::MinPopupWidth );
	popupWidth->allowFloatingPoint( false );
	popupWidth->setClickStep( 20 );
	popupWidth->setValue( desktop.popupWidth );
	popupWidth->on( Event::OnValueChange, [this, popupWidth]( const Event* ) {
		mSettings.desktop.popupWidth = static_cast<int>( popupWidth->getValue() );
	} );

	auto* step = panel->querySelector<UISlider>( "#step" );
	auto* stepValue = panel->querySelector<UITextView>( "#step-value" );
	const auto stepLabel = label( "step", "Volume key step" );
	panel->querySelector<UITextView>( "#step-text" )->setText( stepLabel );
	step->setAccessibilityLabel( stepLabel );
	step->setMinValue( 1 );
	step->setMaxValue( 25 );
	step->setClickStep( 1 );
	step->setValue( std::lround( mController.step * 100.f ), false );
	stepValue->setText( String::toString( static_cast<int>( std::lround( step->getValue() ) ) ) +
						"%" );
	step->on( Event::OnValueChange, [this, step, stepValue]( const Event* ) {
		const auto amount = static_cast<int>( std::lround( step->getValue() ) );
		mController.step = amount * .01f;
		stepValue->setText( String::toString( amount ) + "%" );
	} );

	auto* keys = panel->querySelector<UIWidget>( "#keys" );
	constexpr std::array<const char*, 4> descriptions{ "Volume up", "Volume down", "Mute output",
													   "Mute microphone" };
	for ( size_t i = 0; i < mBindings.size(); ++i ) {
		auto* row = mScene.loadLayoutFromString( R"xml(
			<hbox class="settings-row" lw="mp" lh="wc">
				<vbox lw="164dp" lh="wc" layout_gravity="center_vertical" margin-right="8dp">
					<TextView id="label" lw="mp" lh="wc" word-wrap="true" />
					<TextView class="settings-note" id="binding-status" lw="mp" lh="wc" word-wrap="true" />
				</vbox>
				<TextInput id="binding" lw="0dp" lh="wc" layout_weight="1"
					layout_gravity="center_vertical" />
			</hbox>)xml",
												 keys );
		const auto title = label( descriptions[i], descriptions[i] );
		row->querySelector<UITextView>( "#label" )->setText( title );
		mBindingStatuses[i] = row->querySelector<UITextView>( "#binding-status" );
		mBindings[i] = row->querySelector<UITextInput>( "#binding" );
		mBindings[i]->setText( String::fromUtf8( desktop.bindings[i] ) );
		mBindings[i]->setAccessibilityLabel( title );
		mBindings[i]->setMaxLength( 96 );
		mBindings[i]->setTooltipText( label(
			"shortcut_hint", "For example Ctrl+Shift+F12. Leave empty to disable this action." ) );
	}
	auto* apply = panel->querySelector<UIPushButton>( "#apply" );
	apply->setText( label( "apply_keys", "Apply shortcuts" ) );
	apply->onClick( [this]( const MouseEvent* ) {
		for ( size_t i = 0; i < mBindings.size(); ++i )
			mSettings.desktop.bindings[i] = mBindings[i]->getText().toUtf8();
		mDesktop->configureShortcuts();
	} );
	mPortalSettings = panel->querySelector<UIPushButton>( "#portal" );
	mPortalSettings->setText( label( "configure_portal", "Desktop shortcut settings" ) );
	mPortalSettings->onClick( [this]( const MouseEvent* ) { mDesktop->configurePortal(); } );
	mServer = panel->querySelector<UITextView>( "#server" );
	mKeyStatus = panel->querySelector<UITextView>( "#key-status" );
	mTrayStatus = panel->querySelector<UITextView>( "#tray-status" );
	mTabs->add( label( "preferences", "Preferences" ), panel );
}

void Application::showGuiSettings() {
	using Tools::UISettingsPanel;
	auto* window = UISettingsPanel::NewWindow( label( "interface_settings", "Interface Settings" ),
											   "interface-settings-window" );
	auto* panel = UISettingsPanel::New( window->getContainer() );
	panel->setId( "interface-settings-panel" );
	panel->setSearchResultsText( mScene.i18n( "search_results", "Search Results" ) );
	mSettings.gui.addSettings( *panel, mApp, "eemix", [this] {
		mDesktop->applyGuiPreferences();
		mSettings.saveGui();
	} );
	panel->build();
	panel->selectCategory( "appearance.theme" );
	window->setKeyBindingCommand( "closeWindow", [window] { window->closeWindow(); } );
	window->getKeyBindings().addKeybind( { KEY_ESCAPE }, "closeWindow" );
	window->on( Event::OnWindowReady, [panel]( const Event* ) { panel->focusSearch(); } );
	window->center();
	window->showWhenReady();
}

void Application::queueDispatch() {
	if ( !mAudioQueued.exchange( true, std::memory_order_acq_rel ) ) {
		mExecutor.execute( [this] {
			mAudioQueued.store( false, std::memory_order_release );
			dispatch();
		} );
	}
}

void Application::dispatch() {
	if ( mClosing )
		return;
	mAudio.dispatchPending();
	const auto now = MonotonicClock::now();
	if ( mController.expire( now ) || mAudioChanged ) {
		mAudioChanged = false;
		refresh();
	}
	auto deadline = mAudio.nextDeadline();
	if ( auto pending = mController.nextDeadline();
		 pending && ( !deadline || *pending < *deadline ) )
		deadline = pending;
	if ( deadline == mDispatchAt )
		return;
	mDispatchAt = deadline;
	mScene.removeActionsByTag( DispatchTimer );
	if ( deadline )
		mScene.setTimeout(
			[this] {
				mDispatchAt.reset();
				dispatch();
			},
			std::max( Time::Zero, *deadline - now ), DispatchTimer );
}

void Application::refresh() {
	if ( mClosing )
		return;
	if ( mWaitingTray && mDesktop->canHide() ) {
		mScene.removeActionsByTag( TrayStartupTimer );
		mWaitingTray = false;
		mHiddenToTray = true;
	} else if ( mHiddenToTray && !mDesktop->canHide() ) {
		show();
		return;
	}
	const auto& state = mController.state();
	const char* connection = "Audio server disconnected";
	switch ( state.connection ) {
		case Connection::Loading:
			connection = "Loading audio support";
			break;
		case Connection::Connecting:
			connection = "Connecting to the audio server";
			break;
		case Connection::Synchronizing:
			connection = "Discovering audio devices";
			break;
		case Connection::Ready:
			connection = "Connected";
			break;
		case Connection::RetryScheduled:
			connection = "Disconnected · retry scheduled";
			break;
		case Connection::Unavailable:
			connection = "Audio support unavailable";
			break;
		default:
			break;
	}
	mStatus->setText( label( connection, connection ) );
	const auto& error = mController.error();
	const auto& diagnostic = state.diagnostic;
	const auto message =
		error.empty() ? String::fromUtf8( diagnostic ) : label( error.c_str(), error.c_str() );
	mFeedback->setText( message );
	mFeedback->setTooltipText( message );
	mFeedback->setVisible( !message.empty() );

	const auto tab = mTabs->getTabSelectedIndex();
	const bool visible = mApp.getWindow()->isVisible() && !mApp.getWindow()->isMinimized();
	bool meters = mSettings.desktop.meters;
	for ( unsigned i = 0; i < mViews.size(); ++i )
		mViews[i]->update( visible && i == tab, meters, mSettings.desktop.monitors );
	if ( tab == PreferencesTab && visible ) {
		const auto shortcuts = mDesktop->shortcutStatus();
		mKeyStatus->setText( shortcuts.message );
		mKeyStatus->setVisible( !shortcuts.message.empty() );
		mPortalSettings->setVisible( shortcuts.canConfigure );
		for ( size_t i = 0; i < mBindingStatuses.size(); ++i ) {
			mBindingStatuses[i]->setText( shortcuts.bindings[i] );
			mBindingStatuses[i]->setVisible( !shortcuts.bindings[i].empty() );
		}
		const auto trayStatus = mDesktop->trayStatus();
		mTrayStatus->setText( trayStatus );
		mTrayStatus->setVisible( mSettings.desktop.useTray() && !trayStatus.empty() );
		mServer->setText( !state.serverName.empty()
							  ? String::fromUtf8( state.serverName + " " + state.serverVersion )
						  : diagnostic.empty() ? mStatus->getText()
											   : String::fromUtf8( diagnostic ) );
	}
	mDesktop->update();
}

void Application::show( std::string_view token, bool prefs ) {
	if ( mClosing )
		return;
	mWaitingTray = false;
	mHiddenToTray = false;
	mScene.removeActionsByTag( TrayStartupTimer );
	mDesktop->closePopup();
	auto* window = mApp.getWindow();
	window->show();
	if ( window->isMinimized() )
		window->restore();
	if ( prefs )
		mTabs->setTabSelected( PreferencesTab );
	window->activate( token );
	refresh();
}

void Application::quit() {
	if ( std::exchange( mClosing, true ) )
		return;
	mSettings.save( mController, *mApp.getWindow(), mTabs->getTabSelectedIndex() );
	mAudio.stop();
	mDesktop->shutdown( [this] { mApp.requestQuit(); } );
}

void Application::handle( Launch launch ) {
	mExecutor.execute( [this, launch] {
		if ( launch == Launch::Quit )
			quit();
		else if ( launch != Launch::Normal || !mSettings.desktop.startInTray )
			show( {}, launch == Launch::Preferences );
	} );
}

std::string endpointName() {
	auto session = Sys::getEnv( "XDG_SESSION_ID" );
	if ( session.empty() )
		session = Sys::getEnv( "WAYLAND_DISPLAY" );
	if ( session.empty() )
		session = Sys::getEnv( "DISPLAY" );
	return "eemix-" + std::to_string( String::hash( session ) );
}

} // namespace
} // namespace EEMix

EE_MAIN_FUNC int main( int argc, char** argv ) {
	using namespace EEMix;
	Launch launch = Launch::Normal;
	for ( int i = 1; i < argc; ++i ) {
		const std::string_view arg( argv[i] );
		if ( arg == "--help" || arg == "-h" ) {
			std::puts(
				"Usage: eemix [--tray | --show | --preferences | --quit]\n"
				"Control system sound through PulseAudio or PipeWire's PulseAudio service." );
			return 0;
		}
		if ( arg == "--tray" )
			launch = Launch::Tray;
		else if ( arg == "--show" )
			launch = Launch::Show;
		else if ( arg == "--preferences" )
			launch = Launch::Preferences;
		else if ( arg == "--quit" )
			launch = Launch::Quit;
		else {
			std::fprintf( stderr, "eemix: unknown option %s\n", argv[i] );
			return 2;
		}
	}

	Instance instance;
	const auto endpoint = endpointName();
	if ( launch == Launch::Quit )
		return IPC::send( endpoint, "quit", Milliseconds( 200 ) ) == IPC::Status::Done ? 0 : 1;
	const auto listen = instance.listen( endpoint );
	if ( listen == IPC::Status::AlreadyExists ) {
		if ( launch == Launch::Tray )
			return 0;
		const std::string_view message = launch == Launch::Preferences ? "preferences"
										 : launch == Launch::Show	   ? "show"
																	   : "launch";
		return IPC::send( endpoint, message ) == IPC::Status::Done ? 0 : 1;
	}
	if ( listen != IPC::Status::Done )
		std::fputs( "eemix: desktop activation channel unavailable\n", stderr );
	Preferences preferences( listen == IPC::Status::Done );
	if ( listen != IPC::Status::Done ) {
		preferences.desktop.shortcuts = false;
		preferences.desktop.tray = false;
		preferences.desktop.startInTray = false;
	}
	const bool supported = Audio::AudioManager::hasNativeBackend();
	auto ui = createUI( preferences, launch, supported );
	if ( !ui->getUI() )
		return 1;
	if ( !supported )
		return runUnavailable( *ui, instance );
	Application app( *ui, preferences, launch );
	instance.attach( [&app]( Launch message ) { app.handle( message ); } );
	const auto result = app.run();
	instance.close();
	return result;
}
