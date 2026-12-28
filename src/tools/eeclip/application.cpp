#include "application.hpp"
#include "autostart.hpp"

#include <algorithm>
#include <eepp/system/sys.hpp>
#include <eepp/ui/tools/uisettingspanel.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>
#include <utility>

namespace EEClip {

using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

constexpr Uint32 SaveTimer = 0x65656353;
constexpr Uint32 NoticeTimer = 0x6565634E;
constexpr Uint32 StartTimer = 0x65656352;

} // namespace

Application::Application( UIApplication& app, Preferences& preferences, HistoryStore& store,
						  Command command ) :
	mApp( app ),
	mScene( *app.getUI() ),
	mPreferences( preferences ),
	mStore( store ),
	mExecutor( &mScene, [] { Input::wakeUpEventLoop(); } ),
	mHistory( preferences.historySize ),
	mHistorySize( preferences.historySize ),
	mMenuEntries( preferences.menuEntries ) {
	mApp.setQuitPolicy( UIApplication::QuitPolicy::Explicit );
	mPreferences.gui.apply( mApp, mPreferences.themesPath() );
	mApp.getWindow()->setQuitCallback( [this]( EE::Window::Window* ) { quit(); } );
	if ( mPreferences.saveHistory )
		mHistory.restore( mStore.load() );

	mMonitor = std::make_unique<ClipboardMonitor>(
		mScene, mExecutor,
		ClipboardMonitor::Callbacks{
			[this]( HistoryContent content ) { captured( std::move( content ) ); },
			[this]( auto reason ) { skipped( reason ); }, [this] { updateStatus(); } } );
	mMonitor->setCaptureSelection( mPreferences.captureSelection );
	mMonitor->setCaptureImages( mPreferences.captureImages );
	mMonitor->setCaptureFiles( mPreferences.captureFiles );
	mMonitor->setManager( mPreferences.keepContents );
	mMenu = std::make_unique<HistoryMenu>(
		mApp, mExecutor, mHistory,
		HistoryMenu::Callbacks{
			.copy = [this]( Uint64 id, Selection selection,
							bool onlyText ) { copy( id, selection, onlyText ); },
			.togglePin = [this]( Uint64 id ) { togglePin( id ); },
			.remove = [this]( Uint64 id ) { remove( id ); },
			.togglePaused = [this] { setPaused( !mPaused ); },
			.clear = [this] { confirmClear(); },
			.showPreferences = [this] { showPreferences(); },
			.quit = [this] { quit(); } } );
	mDesktop = std::make_unique<DesktopControls>(
		mApp, mExecutor, mPreferences,
		DesktopControls::Callbacks{
			.toggle =
				[this]( auto position, std::string_view token ) {
					mMenu->toggle( position ? *position : pointer(), mPreferences.menuEntries,
								   token );
				},
			.show = [this]( std::string_view token ) { show( pointer(), token ); },
			.showPreferences = [this]( std::string_view token ) { showPreferences( token ); },
			.setPaused = [this]( bool paused ) { setPaused( paused ); },
			.clear = [this] { confirmClear(); },
			.quit = [this] { quit(); },
			.changed = [this] { updateDesktopStatus(); } } );
	mDesktop->configureTray();
	mDesktop->configureShortcut();

	// Everything that opens from the tray is ready before it is needed.
	mMenu->prepare( mPreferences.menuEntries );
	createPreferences();
	createClearDialog();

	if ( command != Command::Start ) {
		run( command );
	} else if ( !mPreferences.tray ) {
		show();
	} else {
		// The desktop may have no tray, or be starting it.
		mScene.setTimeout(
			[this] {
				if ( !mDesktop->trayStatus().empty() )
					show();
			},
			Seconds( 2 ), StartTimer );
	}
}

Application::~Application() {
	mDesktop.reset();
	mMenu.reset();
	mMonitor.reset();
	mExecutor.shutdown();
}

int Application::run() {
	return mApp.run();
}

void Application::handle( Command command ) {
	mExecutor.execute( [this, command] { run( command ); } );
}

void Application::run( Command command ) {
	switch ( command ) {
		case Command::Show:
			show();
			break;
		case Command::Start:
		case Command::Tray:
			break;
		case Command::Toggle:
			mMenu->toggle( pointer(), mPreferences.menuEntries, {} );
			break;
		case Command::Preferences:
			showPreferences();
			break;
		case Command::Quit:
			quit();
			break;
	}
}

Vector2i Application::pointer() const {
	auto* window = mApp.getWindow();
	return window->getPosition() + window->getInput()->queryMousePos();
}

void Application::show( std::optional<Vector2i> position, std::string_view activationToken ) {
	if ( !mClosing )
		mMenu->show( position, mPreferences.menuEntries, activationToken );
}

void Application::quit() {
	if ( std::exchange( mClosing, true ) )
		return;
	mMonitor->stop();
	applySizes();
	mPreferences.save();
	if ( mSavePending )
		save();
	mDesktop->shutdown( [this] { mApp.requestQuit(); } );
}

void Application::setPaused( bool paused ) {
	mPaused = paused;
	mMonitor->setPaused( paused );
	mDesktop->setPaused( paused );
	mMenu->setPaused( paused );
	updateStatus();
}

void Application::notify( String notice ) {
	mNotice = std::move( notice );
	updateStatus();
	mScene.removeActionsByTag( NoticeTimer );
	mScene.setTimeout(
		[this] {
			mNotice.clear();
			updateStatus();
		},
		Seconds( 5 ), NoticeTimer );
}

void Application::updateStatus() {
	String text;
	const auto& status = mMonitor->status();
	mMenu->setPrimarySelection( !status || status->primarySelection );
	if ( status && status->state != System::Clipboard::ObserverState::Ready ) {
		switch ( status->state ) {
			case System::Clipboard::ObserverState::WaylandUnsupported:
				text = mScene.i18n( "eeclip_wayland",
									"This Wayland compositor does not let applications observe the "
									"clipboard." );
				break;
			case System::Clipboard::ObserverState::Disconnected:
				text = mScene.i18n( "eeclip_disconnected",
									"The connection to the clipboard was lost. Restart eeclip." );
				break;
			default:
				text = mScene.i18n( "eeclip_unavailable",
									"The clipboard cannot be observed on this desktop." );
				break;
		}
	} else if ( !mNotice.empty() ) {
		text = mNotice;
	} else if ( mPaused ) {
		text = mScene.i18n( "eeclip_paused", "Capture is paused" );
	} else if ( mPreferences.saveHistory && !mStore.available() ) {
		text = mScene.i18n( "eeclip_not_saved", "The history cannot be saved in this session" );
	}
	mMenu->setStatus( text );
	updateDesktopStatus();
}

void Application::historyChanged() {
	mMenu->update();
	if ( !mPreferences.saveHistory || !mStore.available() || std::exchange( mSavePending, true ) )
		return;
	mScene.setTimeout( [this] { save(); }, Seconds( 1 ), SaveTimer );
}

void Application::save() {
	mSavePending = false;
	mScene.removeActionsByTag( SaveTimer );
	if ( mPreferences.saveHistory )
		mStore.save( mHistory.entries() );
}

void Application::captured( HistoryContent content ) {
	mHistory.add( std::move( content ), Sys::getUnixTimestamp() );
	historyChanged();
}

void Application::skipped( ClipboardMonitor::Skipped reason ) {
	switch ( reason ) {
		case ClipboardMonitor::Skipped::Secret:
			notify( mScene.i18n( "eeclip_secret", "Skipped a copy marked as secret" ) );
			break;
		case ClipboardMonitor::Skipped::TooLarge:
			notify( mScene.i18n( "eeclip_too_large", "Skipped a copy that is too large" ) );
			break;
		case ClipboardMonitor::Skipped::Unreadable:
			notify( mScene.i18n( "eeclip_unreadable", "The last copy could not be read" ) );
			break;
	}
}

void Application::copy( Uint64 id, Selection selection, bool onlyText ) {
	const auto* entry = mHistory.find( id );
	if ( !entry )
		return;
	mMonitor->publish( selection, *entry->content, onlyText, [this, id]( bool published ) {
		if ( !published ) {
			notify( mScene.i18n( "eeclip_copy_failed", "The entry could not be copied" ) );
			return;
		}
		if ( mHistory.touch( id, Sys::getUnixTimestamp() ) )
			historyChanged();
	} );
}

void Application::togglePin( Uint64 id ) {
	const auto* entry = mHistory.find( id );
	if ( !entry )
		return;
	if ( mHistory.setPinned( id, !entry->pinned ) )
		historyChanged();
	else
		notify( mScene.i18n( "eeclip_pin_limit", "There is no room for more pinned entries" ) );
}

void Application::remove( Uint64 id ) {
	if ( mHistory.remove( id ) )
		historyChanged();
}

void Application::createClearDialog() {
	mClearDialog =
		std::make_unique<Dialog>( mApp, mScene.i18n( "eeclip_clear_title", "Clear History" ) );
	if ( !*mClearDialog )
		return;
	mPreferences.gui.applyToSecondary( mClearDialog->scene(), mScene );
	auto* content = mClearDialog->load( R"xml(
			<vbox class="eeclip-dialog" lw="340dp" lh="wc">
				<TextView lw="mp" lh="wc" word-wrap="true"
					text="@string(eeclip_clear_question, Remove every entry that is not pinned?)" />
				<hbox class="eeclip-row" lw="wc" lh="wc" layout_gravity="right">
					<PushButton id="confirm" lw="wc" lh="wc"
						text="@string(eeclip_clear_confirm, Clear)" />
					<PushButton id="cancel" lw="wc" lh="wc" margin-left="6dp"
						text="@string(eeclip_cancel, Cancel)" />
				</hbox>
			</vbox>)xml" );
	content->find<UIPushButton>( "confirm" )->onClick( [this]( const MouseEvent* ) {
		mClearDialog->hide();
		mHistory.clear();
		historyChanged();
	} );
	content->find<UIPushButton>( "cancel" )->onClick( [this]( const MouseEvent* ) {
		mClearDialog->hide();
	} );
}

void Application::confirmClear() {
	if ( mClosing || !*mClearDialog )
		return;
	mClearDialog->show();
	mClearDialog->window().find<UIPushButton>( "confirm" )->setFocus();
}

void Application::createPreferences() {
	mPreferencesDialog = std::make_unique<Dialog>(
		mApp, mScene.i18n( "eeclip_preferences_title", "eeclip Preferences" ) );
	if ( !*mPreferencesDialog )
		return;
	mPreferences.gui.applyToSecondary( mPreferencesDialog->scene(), mScene );
	mPreferencesDialog->load( R"xml(
			<vbox id="preferences-form" class="eeclip-dialog" lw="340dp" lh="wc">
				<CheckBox id="save-history" lw="mp" lh="wc"
					text="@string(eeclip_save_history, Keep the history after quitting)" />
				<TextView class="eeclip-note" lw="mp" lh="wc" word-wrap="true"
					text="@string(eeclip_save_note, The history is stored unencrypted in files that only you can read. Turning this off deletes them.)" />
				<CheckBox id="capture-selection" class="eeclip-row" lw="mp" lh="wc"
					text="@string(eeclip_capture_selection, Also capture selected text)" />
				<CheckBox id="capture-images" lw="mp" lh="wc"
					text="@string(eeclip_capture_images, Capture images)" />
				<CheckBox id="capture-files" lw="mp" lh="wc"
					text="@string(eeclip_capture_files, Capture files)" />
				<hbox class="eeclip-row" lw="mp" lh="wc">
					<TextView lw="0dp" lh="wc" layout_weight="1" layout_gravity="center_vertical"
						text="@string(eeclip_size, Entries to keep)" />
					<SpinBox id="history-size" lw="90dp" lh="wc" />
				</hbox>
				<hbox class="eeclip-row" lw="mp" lh="wc">
					<TextView lw="0dp" lh="wc" layout_weight="1" layout_gravity="center_vertical"
						text="@string(eeclip_menu_size, Rows before the menu scrolls)" />
					<SpinBox id="menu-entries" lw="90dp" lh="wc" />
				</hbox>
				<CheckBox id="keep-contents" class="eeclip-row" lw="mp" lh="wc"
					text="@string(eeclip_keep_contents, Keep what applications copied when they quit)" />
				<TextView id="manager-status" class="eeclip-note" lw="mp" lh="wc" word-wrap="true" />
				<CheckBox id="tray" class="eeclip-row" lw="mp" lh="wc"
					text="@string(eeclip_tray, Show an icon in the system tray)" />
				<TextView id="tray-status" class="eeclip-note" lw="mp" lh="wc" word-wrap="true" />
				<CheckBox id="autostart" class="eeclip-row" lw="mp" lh="wc"
					text="@string(eeclip_autostart, Start with the session)" />
				<CheckBox id="use-shortcut" class="eeclip-row" lw="mp" lh="wc"
					text="@string(eeclip_use_shortcut, Open with a global shortcut)" />
				<hbox class="eeclip-row" lw="mp" lh="wc">
					<TextInput id="shortcut" lw="0dp" lh="wc" layout_weight="1" />
					<PushButton id="apply" lw="wc" lh="mp" margin-left="6dp"
						text="@string(eeclip_apply, Apply)" />
				</hbox>
				<TextView id="shortcut-status" class="eeclip-note" lw="mp" lh="wc"
					word-wrap="true" />
				<hbox class="eeclip-row" lw="mp" lh="wc">
					<PushButton id="interface-settings" lw="wc" lh="wc"
						text="@string(interface_settings_ellipsis, Interface Settings…)" />
					<Widget lw="0dp" lh="1dp" layout_weight="1" />
					<PushButton id="close" lw="wc" lh="wc" text="@string(eeclip_close, Close)" />
				</hbox>
			</vbox>)xml" );
	auto* window = &mPreferencesDialog->window();
	const auto checkBox = [window]( const char* id, bool& value, std::function<void()> changed ) {
		auto* box = window->find<UICheckBox>( id );
		box->setChecked( value );
		box->on( Event::OnValueChange,
				 [box, &value, changed = std::move( changed )]( const Event* ) {
					 value = box->isChecked();
					 changed();
				 } );
	};
	checkBox( "save-history", mPreferences.saveHistory, [this] {
		if ( mPreferences.saveHistory )
			save();
		else
			mStore.erase();
		updateStatus();
	} );
	checkBox( "capture-selection", mPreferences.captureSelection,
			  [this] { mMonitor->setCaptureSelection( mPreferences.captureSelection ); } );
	checkBox( "capture-images", mPreferences.captureImages,
			  [this] { mMonitor->setCaptureImages( mPreferences.captureImages ); } );
	checkBox( "capture-files", mPreferences.captureFiles,
			  [this] { mMonitor->setCaptureFiles( mPreferences.captureFiles ); } );
	checkBox( "keep-contents", mPreferences.keepContents,
			  [this] { mMonitor->setManager( mPreferences.keepContents ); } );
	checkBox( "tray", mPreferences.tray, [this] { mDesktop->configureTray(); } );
	checkBox( "use-shortcut", mPreferences.useShortcut, [this] { mDesktop->configureShortcut(); } );

	auto* autostart = window->find<UICheckBox>( "autostart" );
	autostart->on( Event::OnValueChange, [autostart]( const Event* ) {
		// Without a change to make, this also ends the event of the correction below.
		if ( autostart->isChecked() != Autostart::isEnabled() &&
			 !Autostart::setEnabled( autostart->isChecked() ) )
			autostart->setChecked( Autostart::isEnabled() );
	} );

	const auto spinBox = [window]( const char* id, unsigned value, unsigned min, unsigned max,
								   unsigned& changed ) {
		auto* box = window->find<UISpinBox>( id );
		box->allowFloatingPoint( false );
		box->setMaxValue( max );
		box->setMinValue( min );
		box->setValue( value );
		box->on( Event::OnValueChange, [box, &changed]( const Event* ) {
			changed = static_cast<unsigned>( box->getValue() );
		} );
	};
	spinBox( "history-size", mPreferences.historySize, History::MinEntries, History::MaxEntries,
			 mHistorySize );
	spinBox( "menu-entries", mPreferences.menuEntries, Preferences::MinMenuEntries,
			 Preferences::MaxMenuEntries, mMenuEntries );
	auto* shortcut = window->find<UITextInput>( "shortcut" );
	shortcut->setMaxLength( 96 );
	const auto apply = [this, shortcut] {
		auto keys = shortcut->getText().toUtf8();
		if ( keys == mPreferences.shortcut )
			return;
		mPreferences.shortcut = std::move( keys );
		mDesktop->configureShortcut();
	};
	shortcut->on( Event::OnPressEnter, [apply]( const Event* ) { apply(); } );
	window->find<UIPushButton>( "apply" )->onClick( [apply]( const MouseEvent* ) { apply(); } );
	window->find<UIPushButton>( "interface-settings" )->onClick( [this]( const MouseEvent* ) {
		showInterfaceSettings();
	} );
	window->find<UIPushButton>( "close" )->onClick(
		[this]( const MouseEvent* ) { mPreferencesDialog->hide(); } );
	mTrayStatus = window->find<UITextView>( "tray-status" );
	mShortcutStatus = window->find<UITextView>( "shortcut-status" );
	mManagerStatus = window->find<UITextView>( "manager-status" );
	updateDesktopStatus();
	mPreferencesDialog->onHide( [this] {
		applySizes();
		mPreferences.save();
	} );
}

void Application::showPreferences( std::string_view activationToken ) {
	if ( mClosing || !*mPreferencesDialog )
		return;
	if ( !mPreferencesDialog->visible() ) {
		// These can change while the window is hidden, or keep a change that was not applied.
		auto& window = mPreferencesDialog->window();
		window.find<UICheckBox>( "autostart" )->setChecked( Autostart::isEnabled() );
		window.find<UITextInput>( "shortcut" )
			->setText( String::fromUtf8( mPreferences.shortcut ) );
	}
	mPreferencesDialog->show( activationToken );
}

void Application::showInterfaceSettings() {
	using Tools::UISettingsPanel;
	if ( !mInterfaceDialog ) {
		mInterfaceDialog = std::make_unique<Dialog>(
			mApp, mScene.i18n( "interface_settings", "Interface Settings" ), Sizei( 900, 620 ) );
		if ( !*mInterfaceDialog ) {
			mInterfaceDialog.reset();
			return;
		}
		mPreferences.gui.applyToSecondary( mInterfaceDialog->scene(), mScene );
		const auto context = mInterfaceDialog->scene().makeCurrent();
		mInterfaceDialog->scene().getWindow()->setMinimumSize( 480, 320 );
		auto* panel = UISettingsPanel::New( mInterfaceDialog->window().getContainer() );
		panel->setId( "interface-settings-panel" );
		panel->setSearchResultsText( mScene.i18n( "search_results", "Search Results" ) );
		mPreferences.gui.addSettings( *panel, mApp, "eeclip", [this] {
			for ( const auto* dialog : { &mPreferencesDialog, &mClearDialog, &mInterfaceDialog } ) {
				if ( **dialog )
					mPreferences.gui.applyToSecondary( ( *dialog )->scene(), mScene );
			}
			mPreferences.save();
		} );
		panel->build();
		panel->selectCategory( "appearance.theme" );
	}
	mInterfaceDialog->show();
	mInterfaceDialog->window().find<UISettingsPanel>( "interface-settings-panel" )->focusSearch();
}

void Application::applySizes() {
	mPreferences.historySize =
		std::clamp<size_t>( mHistorySize, History::MinEntries, History::MaxEntries );
	mPreferences.menuEntries = std::clamp<unsigned>( mMenuEntries, Preferences::MinMenuEntries,
													 Preferences::MaxMenuEntries );
	const auto entries = mHistory.entries().size();
	mHistory.setLimit( mPreferences.historySize );
	if ( mHistory.entries().size() != entries )
		historyChanged();
}

void Application::updateDesktopStatus() {
	if ( !mTrayStatus )
		return;
	const auto tray = mDesktop->trayStatus();
	mTrayStatus->setText( tray );
	mTrayStatus->setVisible( !tray.empty() );
	const auto shortcut = mDesktop->shortcutStatus();
	mShortcutStatus->setText( shortcut );
	mShortcutStatus->setVisible( !shortcut.empty() );
	String manager;
	if ( const auto& status = mMonitor->status() ) {
		auto& window = mPreferencesDialog->window();
		window.find<UICheckBox>( "keep-contents" )->setVisible( !status->keepsContents );
		window.find<UICheckBox>( "capture-selection" )->setVisible( status->primarySelection );
		if ( status->keepsContents ) {
			// There is nothing to report about an option that is not needed.
		} else if ( status->manager == System::Clipboard::ManagerState::Occupied ) {
			manager =
				mScene.i18n( "eeclip_manager_occupied",
							 "Another clipboard manager does this. eeclip will when it quits." );
		} else if ( status->manager == System::Clipboard::ManagerState::Unsupported ) {
			manager = mScene.i18n( "eeclip_manager_unsupported",
								   "Only X11 desktops support this option." );
		}
	}
	mManagerStatus->setText( manager );
	mManagerStatus->setVisible( !manager.empty() );
}

} // namespace EEClip
