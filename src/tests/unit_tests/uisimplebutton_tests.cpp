#include "utest.hpp"

#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/accessibility/accessibilitymanager.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uisimplebutton.hpp>
#include <eepp/window/input.hpp>

using namespace EE;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::CSS;
using namespace EE::Window;

namespace {

WindowSettings simpleButtonWindow() {
	return WindowSettings( 480, 320, "eepp - simple button test", WindowStyle::Default,
						   WindowBackend::Default, 32, {}, 1, false, true );
}

UIApplication::Settings simpleButtonSettings( Float density = 1 ) {
	return UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
									density );
}

void sendKey( UISceneNode* scene, Keycode code, bool down ) {
	auto* dispatcher = scene->getEventDispatcher();
	if ( down )
		dispatcher->sendKeyDown( code, SCANCODE_UNKNOWN, 0, 0, false );
	else
		dispatcher->sendKeyUp( code, SCANCODE_UNKNOWN, 0, 0 );
}

} // namespace

// The themes give both buttons the same look, and a text takes the same room in them.
UTEST( UISimpleButton, LooksAsAPushButtonInEveryTheme ) {
	const std::string themes = Sys::getProcessPath() + "../assets/ui/themes/";
	const char* properties[] = {
		"background-color",	   "border-left-color", "border-top-color", "border-right-color",
		"border-bottom-color", "border-left-width", "border-top-width", "border-top-left-radius",
		"border-type",		   "shadow-color",		"padding-left",		"padding-top",
		"padding-right",	   "padding-bottom",	"min-height",
	};

	for ( Float density : { 1.f, 1.5f } ) {
		for ( const char* theme :
			  { "breeze", "Cupertino", "Fluent", "Haiku", "Nocturne", "Win10" } ) {
			UIApplication app( simpleButtonWindow(), simpleButtonSettings( density ) );
			auto* ui = app.getUI();
			ASSERT_TRUE( ui != nullptr );
			// Breeze is the one the application loads
			if ( std::string_view( theme ) != "breeze" ) {
				std::string css;
				ASSERT_TRUE( FileSystem::fileGet( themes + theme + ".css", css ) );
				ui->setStyleSheet( css );
			}

			for ( const char* classes : { "", "primary" } ) {
				auto* layout = ui->loadLayoutFromString( String::format( R"xml(
					<LinearLayout orientation="vertical">
						<PushButton id="push" class="%s" text="Save changes" />
						<SimpleButton id="simple" class="%s" text="Save changes" />
					</LinearLayout>)xml",
																		 classes, classes ) );
				auto* push = layout->find<UIPushButton>( "push" );
				auto* simple = layout->find<UISimpleButton>( "simple" );
				ASSERT_TRUE( push != nullptr && simple != nullptr );

				// The hover style needs the pointer over the widget, so each one is looked at in
				// its turn, once its transitions end.
				auto look = [&]( UIWidget* widget, UITextView* text, bool hover ) {
					const Vector2f pos =
						hover ? widget->getScreenRect().getCenter() : Vector2f( 470, 310 );
					ui->getEventDispatcher()->getInput()->setMousePos( pos.asInt() );
					for ( int i = 0; i < 3; i++ )
						ui->update( Milliseconds( 500 ) );
					std::string res;
					for ( const char* property : properties )
						res += std::string( property ) + ": " +
							   widget->getPropertyString( property ) + "; ";
					// Haiku draws its buttons with nine layers
					for ( const char* image : { "background-image", "foreground-image" } ) {
						const auto* definition =
							StyleSheetSpecification::instance()->getProperty( image );
						for ( Uint32 layer = 0; layer < 9; layer++ )
							res += widget->getPropertyString( definition, layer ) + "; ";
					}
					return res + "color: " + text->getFontColor().toHexString() +
						   String::format( "; font-size: %u; height: %g", text->getFontSize(),
										   widget->getPixelsSize().getHeight() );
				};

				std::string normal;
				auto compare = [&]( const char* state, bool hover, bool changes ) {
					const std::string where =
						String::format( "%s.%s%s @%.1f", theme, classes, state, density );
					const auto expected = look( push, push->getTextView(), hover );
					EXPECT_STDSTREQ_MSG( expected, look( simple, simple, hover ), where.c_str() );
					EXPECT_NEAR_MSG( push->getPixelsSize().getWidth(),
									 simple->getPixelsSize().getWidth(), 1.01f, where.c_str() );
					// A state that looks the same wouldn't prove that its rules match the button
					if ( normal.empty() )
						normal = expected;
					else
						EXPECT_EQ_MSG( changes, normal != expected, where.c_str() );
				};

				compare( "", false, false );
				// Before the hover: the pointer also releases a button when it leaves it
				push->pushState( UIState::StatePressed );
				simple->pushState( UIState::StatePressed );
				compare( ":pressed", false, true );
				push->popState( UIState::StatePressed );
				simple->popState( UIState::StatePressed );
				// Cupertino has no hover effect in its buttons
				compare( ":hover", true, std::string_view( theme ) != "Cupertino" );
				push->setEnabled( false );
				simple->setEnabled( false );
				compare( ":disabled", false, true );

				layout->close();
				ui->update( Milliseconds( 16 ) );
			}
		}
	}
}

UTEST( UISimpleButton, IsASingleCenteredWidget ) {
	UIApplication app( simpleButtonWindow(), simpleButtonSettings() );
	auto* button = UISimpleButton::New();
	button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	button->setParent( app.getUI()->getRoot() );
	button->setText( "Ok" );
	button->setPixelsSize( 200, 60 );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( 0u, button->getChildCount() );
	EXPECT_TRUE( button->isType( UI_TYPE_SIMPLEBUTTON ) );
	EXPECT_TRUE( button->isType( UI_TYPE_TEXTVIEW ) );
	const Float left = button->getRealAlignOffset().x + button->getPixelsPadding().Left;
	EXPECT_NEAR( 200 - left - button->getTextWidth(), left, 1.01f );
}

UTEST( UISimpleButton, EnterPressesAndClicks ) {
	UIApplication app( simpleButtonWindow(), simpleButtonSettings() );
	auto* ui = app.getUI();
	auto* button = UISimpleButton::New();
	button->setText( "Ok" );
	button->setParent( ui->getRoot() );
	auto* other = UISimpleButton::New();
	other->setParent( ui->getRoot() );
	int clicks = 0;
	button->onClick( [&clicks]( const MouseEvent* ) { clicks++; } );

	EXPECT_TRUE( button->isTabFocusable() );
	button->setFocus();
	for ( Keycode key : { KEY_RETURN, KEY_KP_ENTER } ) {
		const int before = clicks;
		sendKey( ui, key, true );
		EXPECT_EQ( before + 1, clicks );
		EXPECT_TRUE( button->hasPseudoClass( "pressed" ) );
		sendKey( ui, key, false );
		EXPECT_FALSE( button->hasPseudoClass( "pressed" ) );
	}

	// The key is released in another widget when the click moves the focus.
	button->onClick( [other]( const MouseEvent* ) { other->setFocus(); } );
	sendKey( ui, KEY_RETURN, true );
	EXPECT_TRUE( other->hasFocus() );
	EXPECT_FALSE( button->hasPseudoClass( "pressed" ) );
}

UTEST( UISimpleButton, IsAnAccessibleButton ) {
	auto settings = simpleButtonSettings();
	settings.accessibilityPolicy = AccessibilityPolicy::Enabled;
	UIApplication app( simpleButtonWindow(), settings );
	auto* manager = app.getUI()->getAccessibilityManager();
	ASSERT_TRUE( manager != nullptr );
	auto* button = UISimpleButton::New();
	button->setText( "Save" );
	button->setParent( app.getUI()->getRoot() );
	int clicks = 0;
	button->onClick( [&clicks]( const MouseEvent* ) { clicks++; } );

	const auto ref = manager->getNodeRef( button );
	const auto info = manager->getNodeInfo( ref );
	EXPECT_TRUE( info.role == AccessibilityRole::Button );
	EXPECT_STDSTREQ( std::string( "Save" ), info.name.toUtf8() );
	EXPECT_TRUE( info.actions & accessibilityActionMask( AccessibilityAction::Press ) );
	AccessibilityActionRequest request;
	request.action = AccessibilityAction::Press;
	EXPECT_TRUE( manager->performAction( ref, request ) );
	EXPECT_EQ( 1, clicks );
}
