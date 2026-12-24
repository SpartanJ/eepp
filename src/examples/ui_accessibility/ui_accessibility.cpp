#include <eepp/scene/event.hpp>
#include <eepp/scene/mouseevent.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/system/time.hpp>
#include <eepp/ui/accessibility/accessibility.hpp>
#include <eepp/ui/accessibility/accessibilitymanager.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/models/stringmapmodel.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicombobox.hpp>
#include <eepp/ui/uihelper.hpp>
#include <eepp/ui/uilistview.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uitextedit.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextspan.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uitreeview.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/window.hpp>

#include <cstdlib>
#include <iostream>

using namespace EE;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

EE_MAIN_FUNC int main( int argc, char** argv ) {
	bool multiWindow = false;
	bool closePrimary = false;
	bool benchmark = false;
	bool benchmarkVisible = false;
	bool benchmarkInactive = false;
	bool hidden = false;
	bool testPolicyReset = false;
	bool testTree = false;
	bool testPasswordMode = false;
	bool testHTML = false;
	size_t benchmarkItems = 1000;
	size_t benchmarkIterations = 1000000;
	size_t benchmarkWarmupIterations = 100000;
	for ( int i = 1; i < argc; ++i ) {
		multiWindow |= std::string_view( argv[i] ) == "--multi-window";
		closePrimary |= std::string_view( argv[i] ) == "--close-primary";
		benchmark |= std::string_view( argv[i] ) == "--benchmark";
		benchmarkVisible |= std::string_view( argv[i] ) == "--benchmark-visible";
		benchmarkInactive |= std::string_view( argv[i] ) == "--benchmark-inactive";
		hidden |= std::string_view( argv[i] ) == "--hidden";
		testPolicyReset |= std::string_view( argv[i] ) == "--test-policy-reset";
		testTree |= std::string_view( argv[i] ) == "--test-tree";
		testPasswordMode |= std::string_view( argv[i] ) == "--test-password-mode";
		testHTML |= std::string_view( argv[i] ) == "--test-html";
		if ( std::string_view( argv[i] ) == "--benchmark-items" && i + 1 < argc )
			benchmarkItems = std::max<size_t>( 1, std::strtoull( argv[++i], nullptr, 10 ) );
		if ( std::string_view( argv[i] ) == "--benchmark-iterations" && i + 1 < argc )
			benchmarkIterations = std::max<size_t>( 1, std::strtoull( argv[++i], nullptr, 10 ) );
		if ( std::string_view( argv[i] ) == "--benchmark-warmup-iterations" && i + 1 < argc )
			benchmarkWarmupIterations = std::strtoull( argv[++i], nullptr, 10 );
	}
	UIApplication::Settings settings;
	settings.threadPool = ThreadPool::createShared( 1 );
	const Uint32 windowStyle = hidden || ( benchmark && !benchmarkVisible ) || benchmarkInactive
								   ? WindowStyle::Default | WindowStyle::Hidden
								   : WindowStyle::Default;
	UIApplication app( { 1280, 720, "eepp - Accessibility", windowStyle }, settings );
	multiWindow |= closePrimary;
	if ( closePrimary )
		app.setQuitPolicy( UIApplication::QuitPolicy::OnLastWindowClosed );
	auto scene = app.getUI();
	auto content = scene->loadLayoutFromString( R"xml(
		<vbox lw="mp" lh="mp" padding="16dp" padding="8dp">
			<TextView text="Accessibility settings" font-size="22dp" />
			<TextInput id="project-name" aria-label="Project name" text="eepp" lw="mp" />
			<TextInput id="account-password" aria-label="Account password" text="secret" input-mode="password" lw="mp" />
			<TextEdit id="description" aria-label="Description" aria-description="Multiline editor. Press Control Tab to move to the next control." text="Accessible UI" lw="mp" lh="80dp" />
			<CheckBox id="autosave" aria-label="Enable autosave" text="Enable autosave" />
			<RadioButton id="light-theme" aria-label="Light Theme" text="Light theme" />
			<RadioButton id="dark-theme" aria-label="Dark Theme" text="Dark theme" />
			<ComboBox id="language" aria-label="Language" lw="mp" />
			<Slider id="volume" aria-label="Volume" value="40" min-value="0" max-value="100" lw="mp" orientation="horizontal" />
			<SpinBox id="retries" aria-label="Retry count" value="3" min-value="0" max-value="10" lw="mp" />
			<ProgressBar id="progress" aria-label="Operation progress" progress="35" lw="mp" />
			<TabWidget id="sections" lw="mp" lh="40dp">
				<vbox id="general-panel" lw="mp" lh="mp">
					<TextView text="General settings panel" />
				</vbox>
				<vbox id="advanced-panel" lw="mp" lh="mp">
					<TextView text="Advanced settings panel" />
				</vbox>
				<Tab text="General" owns="general-panel" />
				<Tab text="Advanced" owns="advanced-panel" />
			</TabWidget>
			<hbox lw="mp" lh="40dp" margin-top="8dp">
				<ListView id="items" aria-label="Colors" lw="50%" lw="0" lw8="0.5" lh="80dp" />
				<TableView id="projects" aria-label="Projects" lw="0" lw8="0.5" lh="80dp" />
			</hbox>
			<hbox lw="mp" lh="wc" margin-top="8dp">
				<PushButton id="save" text="Save settings" />
				<PushButton id="inspect" text="Open inspector" />
				<PushButton id="update-metadata" text="Update accessible metadata" />
				<PushButton id="replace-projects" text="Replace project model" />
				<PushButton id="open-window" text="Open accessibility window" />
			</hbox>
			<hbox lw="mp" lh="wc">
				<PushButton id="mutable-control" text="Mutable control" />
				<PushButton id="toggle-enabled" text="Toggle mutable enabled" />
				<PushButton id="toggle-visible" text="Toggle mutable visibility" />
				<PushButton id="refresh-status" icon="icon(refresh, 12dp)" tooltip="Refresh status" />
			</hbox>
			<hbox lw="mp" lh="wc">
				<PushButton id="append-description" text="Append description line" />
				<PushButton id="reset-project-name" text="Reset project name" />
			</hbox>
			<TextView id="status" text="Ready" aria-live="polite" />
		</vbox>
	)xml" );
	content->setAccessibilityLabel( "Accessibility settings" );

	auto comboBox = content->find<UIComboBox>( "language" );
	comboBox->getListBox()->addListBoxItems( { "English", "Spanish", "German" } );
	comboBox->setText( "English" );
	auto list = content->find<UIListView>( "items" );
	if ( benchmark ) {
		std::vector<std::string> items;
		items.reserve( benchmarkItems );
		for ( size_t i = 0; i < benchmarkItems; ++i )
			items.emplace_back( "Benchmark item " + std::to_string( i ) );
		list->setAccessibilityLabel( "Benchmark items" );
		list->setModel( Models::ItemListOwnerModel<std::string>::create( std::move( items ) ) );
	} else {
		list->setModel(
			Models::ItemListOwnerModel<std::string>::create( { "Red", "Green", "Blue" } ) );
	}
	auto table = content->find<UITableView>( "projects" );
	auto tableModel = Models::ItemPairListOwnerModel<std::string, std::string>::create(
		{ { "eepp", "Active" }, { "ecode", "Ready" } } );
	tableModel->setColumnName( 0, "Project" );
	tableModel->setColumnName( 1, "Status" );
	table->setModel( tableModel );
	if ( testTree ) {
		// Opt-in native regression fixture: keep the ordinary example's layout unchanged.
		auto* tree = UITreeView::New();
		tree->setAccessibilityLabel( "Expansion regression tree" );
		tree->setParent( content );
		tree->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
		tree->setSize( 320, 60 );
		tree->setModel( Models::StringMapModel<std::string>::create(
			{ { "Tree branch", { "Tree child" } } } ) );
	}

	auto status = content->find<UITextView>( "status" );
	if ( testHTML ) {
		auto* html = scene->loadLayoutFromString( R"xml(<richtext id="html-semantics">
			<h2>HTML heading</h2>
			<p>HTML paragraph <a id="html-link" href="relative.html">HTML link</a></p>
			<ul id="html-list"><li>HTML first item</li><li>HTML second item</li></ul>
		</richtext>)xml",
												  content );
		scene->setNavigationInterceptorCb( html, [status]( const NavigationRequest& ) {
			status->setText( "HTML link activated" );
			return true;
		} );
		auto* link = html->find<UIAnchorSpan>( "html-link" );
		auto* unlink = UIPushButton::New();
		unlink->setParent( content );
		unlink->setText( "HTML unlink" );
		unlink->onClick( [link]( const MouseEvent* ) { link->setHref( "" ); } );
		auto* relink = UIPushButton::New();
		relink->setParent( content );
		relink->setText( "HTML relink" );
		relink->onClick( [link]( const MouseEvent* ) { link->setHref( "relative.html" ); } );
	}
	if ( benchmarkInactive ) {
		auto manager = scene->getAccessibilityManager();
		Clock clock;
		manager->update();
		const auto initializationUs = clock.getElapsedTime().asMicroseconds();
		clock.restart();
		if ( !std::getenv( "EEPP_DISABLE_ACCESSIBILITY" ) ) {
			while ( !manager->isBackendInitializationComplete() &&
					clock.getElapsedTime() < Seconds( 1 ) ) {
				Sys::sleep( Milliseconds( 1 ) );
				manager->update();
			}
		}
		const auto readinessUs = clock.getElapsedTime().asMicroseconds();
		if ( !manager->isBackendInitializationComplete() ) {
			std::cerr << "Inactive accessibility benchmark backend initialization timed out\n";
			return EXIT_FAILURE;
		}
		if ( manager->hasActiveNativeClients() ) {
			std::cerr << "Inactive accessibility benchmark requires no attached native clients\n";
			return EXIT_FAILURE;
		}
		// Warm the same text/layout/event path before measuring it, in both modes. No drawing
		// or event-loop pumping is added to the timed workload.
		const auto runNotifications = [status]( size_t iterations ) {
			for ( size_t i = 0; i < iterations; ++i )
				status->setText( i & 1 ? "Ready" : "Idle" );
		};
		clock.restart();
		runNotifications( benchmarkWarmupIterations );
		const auto warmupUs = clock.getElapsedTime().asMicroseconds();
		clock.restart();
		runNotifications( benchmarkIterations );
		const auto notificationsUs = clock.getElapsedTime().asMicroseconds();
		if ( manager->hasActiveNativeClients() ) {
			std::cerr << "A native client connected during the inactive accessibility benchmark\n";
			return EXIT_FAILURE;
		}
		std::cout << "{\"initialization_us\":" << initializationUs
				  << ",\"readiness_us\":" << readinessUs
				  << ",\"iterations\":" << benchmarkIterations
				  << ",\"warmup_iterations\":" << benchmarkWarmupIterations
				  << ",\"warmup_us\":" << warmupUs << ",\"notifications_us\":" << notificationsUs
				  << "}\n";
		return EXIT_SUCCESS;
	}
	content->find<UIPushButton>( "save" )->onClick(
		[status]( auto ) { status->setText( "Settings saved" ); } );
	// Icon-only: its accessible name comes from the tooltip. The status line is a live region.
	content->find<UIPushButton>( "refresh-status" )->onClick( [status]( auto ) {
		status->setText( "Status refreshed" );
	} );
	// An application-side edit is reported as an exact change record; a replaced text is
	// reported as a whole-text change.
	auto description = content->find<UITextEdit>( "description" );
	content->find<UIPushButton>( "append-description" )->onClick( [description]( auto ) {
		auto& document = description->getDocument();
		document.insert( 0, document.endOfDoc(), "\nappended" );
	} );
	auto projectName = content->find<UITextInput>( "project-name" );
	content->find<UIPushButton>( "reset-project-name" )->onClick( [projectName]( auto ) {
		projectName->setText( "eepp" );
	} );
	if ( testPasswordMode ) {
		// Opt-in native regression fixture: switching modes does not edit the document.
		auto* password = content->find<UITextInput>( "account-password" );
		auto* toggle = UIPushButton::New();
		toggle->setText( "Toggle password mode" );
		toggle->setParent( content );
		toggle->onClick( [password]( auto ) {
			password->setMode( password->getMode() == UITextInput::TextInputMode::Password
								   ? UITextInput::TextInputMode::Normal
								   : UITextInput::TextInputMode::Password );
		} );
	}
	content->find<UIPushButton>( "inspect" )->onClick( [scene]( auto ) {
		EE::UI::Tools::UIWidgetInspector::create( scene );
	} );
	auto metadataButton = content->find<UIPushButton>( "update-metadata" );
	metadataButton->onClick( [metadataButton]( auto ) {
		metadataButton->setAccessibilityLabel( "Updated metadata control" );
		metadataButton->setAccessibilityDescription( "Updated accessibility help" );
	} );
	content->find<UIPushButton>( "replace-projects" )->onClick( [table]( auto ) {
		auto replacement = Models::ItemPairListOwnerModel<std::string, std::string>::create(
			{ { "Gamma", "Updated" } } );
		replacement->setColumnName( 0, "Project" );
		replacement->setColumnName( 1, "Status" );
		table->setModel( replacement );
	} );
	auto mutableControl = content->find<UIPushButton>( "mutable-control" );
	content->find<UIPushButton>( "toggle-enabled" )->onClick( [mutableControl]( auto ) {
		mutableControl->setEnabled( !mutableControl->isEnabled() );
	} );
	content->find<UIPushButton>( "toggle-visible" )->onClick( [mutableControl]( auto ) {
		mutableControl->setVisible( !mutableControl->isVisible() );
	} );
	content->find<UIPushButton>( "open-window" )->onClick( [&app, windowStyle]( auto ) {
		auto* extra = app.createWindow( { 400, 180, "eepp - Accessibility Dynamic", windowStyle } );
		if ( !extra )
			return;
		auto* extraContent = extra->loadLayoutFromString( R"xml(
			<vbox lw="mp" lh="mp" padding="16dp">
				<TextView text="Dynamic accessibility window" />
				<PushButton id="close-dynamic" text="Close dynamic window" />
			</vbox>
		)xml" );
		extraContent->find<UIPushButton>( "close-dynamic" )->onClick( [&app, extra]( auto ) {
			app.closeWindow( extra->getWindow() );
		} );
	} );
	if ( benchmark ) {
		auto benchmarkRoot = UIWidget::New();
		benchmarkRoot->setAccessibilityRole( AccessibilityRole::Group );
		benchmarkRoot->setAccessibilityLabel( "Benchmark depth 0" );
		benchmarkRoot->setParent( content );
		auto parent = benchmarkRoot;
		for ( size_t i = 1; i < 32; ++i ) {
			auto group = UIWidget::New();
			group->setAccessibilityRole( AccessibilityRole::Group );
			group->setAccessibilityLabel( "Benchmark depth " + std::to_string( i ) );
			group->setParent( parent );
			parent = group;
		}
		auto leaf = UIPushButton::New();
		leaf->setText( "Benchmark depth leaf" );
		leaf->setParent( parent );

		auto mutate = UIPushButton::New();
		mutate->setText( "Replace benchmark model" );
		mutate->setParent( content );
		mutate->onClick( [list, benchmarkItems]( auto ) {
			for ( size_t generation = 0; generation < 16; ++generation ) {
				std::vector<std::string> items;
				items.reserve( benchmarkItems );
				for ( size_t i = 0; i < benchmarkItems; ++i )
					items.emplace_back( "Updated benchmark item " + std::to_string( i ) );
				list->setModel(
					Models::ItemListOwnerModel<std::string>::create( std::move( items ) ) );
			}
		} );
	}
	if ( multiWindow ) {
		auto* primaryWindow = app.getWindow();
		auto* secondary =
			app.createWindow( { 480, 240, "eepp - Accessibility Secondary", windowStyle } );
		if ( secondary ) {
			auto* secondaryContent = secondary->loadLayoutFromString( R"xml(
				<vbox lw="mp" lh="mp" padding="16dp">
					<TextView text="Secondary accessibility window" />
					<PushButton id="close-secondary" text="Close secondary window" />
					<PushButton id="close-primary" text="Close primary window" />
				</vbox>
			)xml" );
			secondaryContent->find<UIPushButton>( "close-secondary" )
				->onClick(
					[&app, secondary]( auto ) { app.closeWindow( secondary->getWindow() ); } );
			secondaryContent->find<UIPushButton>( "close-primary" )
				->onClick( [&app, primaryWindow]( auto ) { app.closeWindow( primaryWindow ); } );
		}
	}
	content->find( "project-name" )->setFocus();
	if ( testPolicyReset ) {
		auto* input = content->find<UITextInput>( "project-name" );
		input->on( Event::OnTextChanged, [scene, input, &app]( const Event* ) {
			if ( input->getText() != "disable accessibility" )
				return;
			// Regression fixture: the native SetTextContents call must finish before its own
			// manager/backend can be removed. Then close through the normal application loop.
			scene->setAccessibilityPolicy( AccessibilityPolicy::Disabled );
			scene->runOnMainThread( [&app] { app.closeWindow( app.getWindow() ); },
									Milliseconds( 50 ) );
		} );
	}
	return app.run();
}
