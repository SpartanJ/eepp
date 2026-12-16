#include "utest.hpp"
#include <eepp/graphics/image.hpp>
#include <eepp/scene/eventdispatcher.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/css/stylesheetselectorrule.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicombobox.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uilistbox.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uistate.hpp>
#include <eepp/ui/uitoggleswitch.hpp>
#include <eepp/window/input.hpp>

using namespace EE;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::CSS;
using namespace EE::Window;

namespace {

struct WidgetStates {
	static WindowSettings window() {
		return WindowSettings( 320, 240, "eepp - widget states test", WindowStyle::Default,
							   WindowBackend::Default, 32, {}, 1, false, true );
	}

	static UIApplication::Settings settings( Float density = 1 ) {
		return UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
										density );
	}
};

} // namespace

UTEST( UIState, NamesMatchTheirFlags ) {
	EXPECT_EQ( (int)UIState::StateFlagSelectedHover, UIState::getStateNumber( "selectedhover" ) );
	EXPECT_EQ( (int)UIState::StateFlagSelectedPressed,
			   UIState::getStateNumber( "selectedpressed" ) );
	EXPECT_EQ( (int)UIState::StateFlagDisabled, UIState::getStateNumber( "disabled" ) );
	EXPECT_EQ( (int)UIState::StateFlagChecked, UIState::getStateNumber( "checked" ) );
	EXPECT_EQ( (int)UIState::StateFlagFocusWithin, UIState::getStateNumber( "focus-within" ) );
	EXPECT_EQ( (int)UIState::StateFlagLink, UIState::getStateNumber( "link" ) );
	EXPECT_EQ( (int)UIState::StateFlagVisited, UIState::getStateNumber( "visited" ) );
}

UTEST( StyleSheetSelectorRule, PseudoClassNamesMatchTheirBits ) {
	for ( Uint32 i = 0; i < StyleSheetSelectorRule::PseudoClassesTotal; i++ ) {
		const auto names = StyleSheetSelectorRule::fromPseudoClass( 1u << i );
		ASSERT_EQ( size_t{ 1 }, names.size() );
		EXPECT_EQ( 1u << i, (Uint32)StyleSheetSelectorRule::toPseudoClass( names[0] ) );
	}
}

UTEST( UISlider, PartsAreTaggedForTheOrientationSet ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* slider = UISlider::NewHorizontal();
	slider->setParent( app.getUI()->getRoot() );
	slider->setOrientation( UIOrientation::Vertical );
	EXPECT_STDSTREQ( "slider::vback", slider->getBackSlider()->getElementTag() );
	EXPECT_STDSTREQ( "slider::vbutton", slider->getSliderButton()->getElementTag() );
	slider->setOrientation( UIOrientation::Horizontal );
	EXPECT_STDSTREQ( "slider::hback", slider->getBackSlider()->getElementTag() );
	EXPECT_STDSTREQ( "slider::hbutton", slider->getSliderButton()->getElementTag() );
}

// A minimum raised above a declared size, and lowered again, gives the declared size back.
UTEST( ThemeSwitch, DeclaredSizeReturnsWhenTheMinimumShrinks ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* ui = app.getUI();
	ui->setStyleSheet( "#ds_box { min-width: 30dp; min-height: 9dp; }" );
	ui->loadLayoutFromString(
		R"xml(<vbox><Widget id="ds_box" layout_width="20dp" layout_height="3dp" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* box = ui->find<UIWidget>( "ds_box" );
	ASSERT_TRUE( box != nullptr );
	EXPECT_NEAR( 30.f, box->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 9.f, box->getSize().getHeight(), 0.01f );
	{
		auto context = ui->makeCurrent();
		ui->setStyleSheet( "#ds_box { min-width: 5dp; min-height: 2dp; }" );
		ui->reloadStyle( true, true, true );
	}
	ui->update( Milliseconds( 16 ) );
	ui->update( Milliseconds( 16 ) );
	EXPECT_NEAR( 20.f, box->getSize().getWidth(), 0.01f );
	EXPECT_NEAR( 3.f, box->getSize().getHeight(), 0.01f );
}

UTEST( UIWidget, FocusVisibleFollowsTheKeyboard ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* ui = app.getUI();
	ui->setStyleSheet( R"css(
		PushButton { opacity: 1; }
		PushButton:focus { opacity: 0.5; }
		PushButton:focus-visible { opacity: 0.2; }
	)css" );
	ui->loadLayoutFromString( R"xml(<vbox>
		<PushButton id="fv_a" text="A" /><PushButton id="fv_b" text="B" />
		<TextInput id="fv_text" layout_width="100dp" />
	</vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* a = ui->find<UIWidget>( "fv_a" );
	auto* b = ui->find<UIWidget>( "fv_b" );
	auto* text = ui->find<UIWidget>( "fv_text" );
	const auto isVisible = []( UIWidget* widget ) {
		return widget->hasPseudoClass( "focus-visible" );
	};

	a->setFocus( NodeFocusReason::Click );
	EXPECT_TRUE( a->hasPseudoClass( "focus" ) );
	EXPECT_FALSE( isVisible( a ) );
	EXPECT_NEAR( 0.5f, a->getAlpha() / 255.f, 0.01f );

	b->setFocus( NodeFocusReason::Tab );
	EXPECT_TRUE( isVisible( b ) );
	EXPECT_NEAR( 0.2f, b->getAlpha() / 255.f, 0.01f );
	EXPECT_NEAR( 1.f, a->getAlpha() / 255.f, 0.01f );

	// From code: as whatever was used last, the keyboard or the mouse.
	a->setFocus();
	EXPECT_FALSE( isVisible( a ) );
	EXPECT_FALSE( isVisible( b ) );
	ui->getEventDispatcher()->sendKeyDown( KEY_F5, SCANCODE_UNKNOWN, 0, 0 );
	b->setFocus();
	EXPECT_TRUE( isVisible( b ) );
	ui->getWindow()->getInput()->injectButtonPress( EE_BUTTON_LEFT );
	ui->getEventDispatcher()->update( Milliseconds( 16 ) );
	ui->getWindow()->getInput()->injectButtonRelease( EE_BUTTON_LEFT );
	ui->getEventDispatcher()->update( Milliseconds( 16 ) );
	a->setFocus();
	EXPECT_FALSE( isVisible( a ) );

	// What is typed goes to the text input: it shows the focus even when clicked.
	text->setFocus( NodeFocusReason::Click );
	EXPECT_TRUE( isVisible( text ) );
}

UTEST( UISlider, FillReachesTheThumb ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* ui = app.getUI();
	ui->setStyleSheet( R"css(
		Slider { half-slider: true; }
		Slider::hback { min-height: 4dp; }
		Slider::vback { min-width: 4dp; }
		Slider::hbutton, Slider::vbutton { min-width: 20dp; min-height: 20dp; }
	)css" );
	for ( const auto orientation : { UIOrientation::Horizontal, UIOrientation::Vertical } ) {
		const bool horizontal = orientation == UIOrientation::Horizontal;
		auto* slider = horizontal ? UISlider::NewHorizontal() : UISlider::NewVertical();
		slider->setParent( ui->getRoot() );
		slider->setSize( horizontal ? Sizef( 220, 20 ) : Sizef( 20, 220 ) );
		ui->update( Milliseconds( 16 ) );
		auto* fill = ui->getRoot()->querySelector( horizontal ? "slider::hfill" : "slider::vfill" );
		ASSERT_TRUE( fill != nullptr );
		const auto along = [horizontal]( const Sizef& size ) {
			return horizontal ? size.getWidth() : size.getHeight();
		};
		const auto across = [horizontal]( const Sizef& size ) {
			return horizontal ? size.getHeight() : size.getWidth();
		};
		EXPECT_NEAR( 0.f, along( fill->getSize() ), 0.01f );
		slider->setValue( 0.25f );
		EXPECT_NEAR( 50.f, along( fill->getSize() ), 0.01f );
		EXPECT_NEAR( 4.f, across( fill->getSize() ), 0.01f );
		slider->setValue( 1.f );
		EXPECT_NEAR( 200.f, along( fill->getSize() ), 0.01f );
		// Dragging the thumb moves it directly.
		slider->getSliderButton()->setPosition( 100, 100 );
		EXPECT_NEAR( 0.5f, slider->getValue(), 0.01f );
		EXPECT_NEAR( 100.f, along( fill->getSize() ), 0.01f );
		slider->setOrientation( horizontal ? UIOrientation::Vertical : UIOrientation::Horizontal );
		EXPECT_STDSTREQ( horizontal ? "slider::vfill" : "slider::hfill", fill->getElementTag() );
		slider->close();
	}
}

UTEST( UIScrollBar, HasNoFill ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* bar = UIScrollBar::NewHorizontal();
	bar->setParent( app.getUI()->getRoot() );
	EXPECT_TRUE( bar->getSlider()->getBackSlider()->getFirstChild() == nullptr );
}

UTEST( UIWidget, ShadowIsDrawnAroundIt ) {
	for ( Float density : { 1.f, 1.5f } ) {
		UIApplication app( WidgetStates::window(), WidgetStates::settings( density ) );
		auto* ui = app.getUI();
		ui->setStyleSheet( R"css(
			#sh_box { background-color: #ffffff; border-radius: 6dp; }
			#sh_box.cast { shadow-color: #000000; shadow-size: 10dp; shadow-offset: 0dp 4dp; }
		)css" );
		auto* root = ui->getRoot();
		root->setBackgroundColor( Color::White );
		auto* box = UIWidget::New();
		box->setId( "sh_box" );
		box->setParent( root );
		box->setPosition( 40, 40 );
		box->setSize( 40, 40 );
		const auto pixel = [&]( Float x, Float y ) {
			ui->update( Milliseconds( 16 ) );
			app.getWindow()->clear();
			ui->draw();
			return app.getWindow()->getFrontBufferImage().getPixel( x * density, y * density );
		};
		EXPECT_TRUE( pixel( 60, 84 ) == Color::White );
		box->addClass( "cast" );
		const Color below = pixel( 60, 84 );
		const Color above = pixel( 60, 37 );
		EXPECT_TRUE( below.r < above.r );
		EXPECT_TRUE( above.r < 255 );
		EXPECT_TRUE( pixel( 60, 60 ) == Color::White );
		EXPECT_TRUE( pixel( 60, 100 ) == Color::White );
		// Past the rounded corner the shadow is already fading: its solid part has square ones.
		EXPECT_TRUE( pixel( 40.5f, 79.5f ).r > 50 );
		box->removeClass( "cast" );
		EXPECT_TRUE( pixel( 60, 84 ) == Color::White );
	}
}

UTEST( UIToggleSwitch, IsACheckBoxWithItsOwnParts ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* ui = app.getUI();
	ui->setStyleSheet( R"css(
		ToggleSwitch::active, ToggleSwitch::inactive { width: 40dp; height: 20dp; }
	)css" );
	ui->loadLayoutFromString(
		R"xml(<vbox><ToggleSwitch id="sw" text="Wi-Fi" checked="true" /></vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* toggle = ui->find<UIToggleSwitch>( "sw" );
	ASSERT_TRUE( toggle != nullptr );
	EXPECT_TRUE( dynamic_cast<UIToggleSwitch*>( ui->find<UIWidget>( "sw" ) ) != nullptr );
	EXPECT_STDSTREQ( "toggleswitch", toggle->getElementTag() );
	EXPECT_TRUE( toggle->isType( UI_TYPE_CHECKBOX ) );
	EXPECT_TRUE( toggle->isChecked() );
	EXPECT_NEAR( 40.f, toggle->getCurrentButton()->getSize().getWidth(), 0.01f );
	ui->getEventDispatcher()->setFocusNode( toggle );
	ui->getEventDispatcher()->sendKeyDown( KEY_SPACE, SCANCODE_SPACE, 0, 0 );
	EXPECT_FALSE( toggle->isChecked() );
}

// The popup leaves room for its own padding at every density: no scroll bar if all items fit.
UTEST( UIDropDownList, PaddedPopUpFitsItsItems ) {
	for ( Float density : { 1.f, 1.25f, 1.5f, 2.f } ) {
		UIApplication app( WidgetStates::window(), WidgetStates::settings( density ) );
		auto* ui = app.getUI();
		ui->setStyleSheet( "DropDownList::ListBox { row-height: 20dp; padding: 6dp; }" );
		ui->loadLayoutFromString( R"xml(<vbox><DropDownList id="dd" layout_width="100dp">
			<item>One</item><item>Two</item><item>Three</item>
		</DropDownList></vbox>)xml" );
		ui->update( Milliseconds( 16 ) );
		auto* list = ui->find<UIDropDownList>( "dd" );
		ASSERT_TRUE( list != nullptr );
		list->showList();
		ui->update( Milliseconds( 16 ) );
		ui->update( Milliseconds( 16 ) );
		EXPECT_NEAR( 6.f, list->getListBox()->getContainerPadding().Top, 0.51f );
		EXPECT_FALSE( list->getListBox()->getVerticalScrollBar()->isVisible() );
	}
}

// A drop-down list is a text input nothing is typed in: it focuses as a button does.
UTEST( UIDropDownList, FocusesAsAButtonUnlessEditable ) {
	UIApplication app( WidgetStates::window(), WidgetStates::settings() );
	auto* ui = app.getUI();
	ui->loadLayoutFromString( R"xml(<vbox>
		<PushButton id="other" text="Other" />
		<DropDownList id="dd" selected-index="0"><item>One</item></DropDownList>
		<ComboBox id="combo" selected-index="0"><item>One</item></ComboBox>
	</vbox>)xml" );
	ui->update( Milliseconds( 16 ) );
	auto* list = ui->find<UIDropDownList>( "dd" );
	auto* editable = ui->find<UIComboBox>( "combo" )->getDropDownList();
	for ( auto* widget : { list, editable } ) {
		const bool typed = widget == editable;
		widget->setText( "One" );
		ui->find<UIWidget>( "other" )->setFocus();
		widget->setFocus( NodeFocusReason::Click );
		EXPECT_EQ( typed, widget->hasPseudoClass( "focus-visible" ) );
		ui->find<UIWidget>( "other" )->setFocus();
		widget->setFocus( NodeFocusReason::Tab );
		EXPECT_TRUE( widget->hasPseudoClass( "focus-visible" ) );
		EXPECT_EQ( typed, widget->getDocument().hasSelection() );
	}
}
