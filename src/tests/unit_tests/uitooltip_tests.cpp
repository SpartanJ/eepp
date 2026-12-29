#include "utest.h"
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

struct TooltipTest {
	UIApplication app{
		WindowSettings{ 640, 480, "Tooltip Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) };
	UISceneNode& scene{ *app.getUI() };

	explicit TooltipTest( bool effects = false ) {
		scene.getUIThemeManager()->setDefaultEffectsEnabled( effects );
		scene.getUIThemeManager()->setTooltipTimeToShow( Time::Zero );
	}

	UIWidget* add( const String& tooltip, Node* parent = nullptr ) {
		auto* widget = UIWidget::New();
		widget->setParent( parent ? parent : scene.getRoot() );
		widget->setPixelsSize( 100, 40 );
		widget->setTooltipText( tooltip );
		return widget;
	}

	UITooltip* open( UIWidget* widget ) {
		auto* tooltip = widget->createTooltip();
		tooltip->showAt( { 10, 10 } );
		return tooltip;
	}

	void update( Float milliseconds = 1 ) { scene.update( Milliseconds( milliseconds ) ); }
};

} // namespace

UTEST( UITooltip, hidesWithTheWidgetItBelongsTo ) {
	TooltipTest test;
	auto* tab = test.add( "" );
	auto* widget = test.add( "Text", tab );
	auto* tooltip = test.open( widget );
	// As the tooltips of the code editor, which do not follow the pointer.
	tooltip->setDontAutoHideOnMouseMove( true );
	test.update();
	EXPECT_TRUE( tooltip->isVisible() );

	tab->setVisible( false );
	test.update();
	EXPECT_FALSE( tooltip->isVisible() );
	EXPECT_TRUE( test.scene.getOpenTooltips().empty() );

	tab->setVisible( true );
	tooltip->show();
	widget->setVisible( false );
	test.update();
	EXPECT_FALSE( tooltip->isVisible() );

	widget->setVisible( true );
	tooltip->show();
	tab->detach();
	test.update();
	EXPECT_FALSE( tooltip->isVisible() );
	tab->setParent( test.scene.getRoot() );

	tooltip->show();
	EXPECT_EQ( test.scene.getOpenTooltips().size(), size_t{ 1 } );
	widget->close();
	test.update();
	test.update();
	EXPECT_TRUE( test.scene.getOpenTooltips().empty() );
}

UTEST( UITooltip, onlyOneIsOpenUnlessItIsNotExclusive ) {
	TooltipTest test;
	auto* first = test.open( test.add( "First" ) );
	auto* second = test.open( test.add( "Second" ) );
	EXPECT_FALSE( first->isVisible() );
	EXPECT_TRUE( second->isVisible() );

	auto* free = test.add( "Free" )->createTooltip();
	free->setExclusive( false );
	free->show();
	EXPECT_TRUE( second->isVisible() );
	first->show();
	EXPECT_FALSE( second->isVisible() );
	EXPECT_TRUE( free->isVisible() );
	EXPECT_EQ( test.scene.getOpenTooltips().size(), size_t{ 2 } );
}

UTEST( UITooltip, hidesWhenTheWindowLosesTheFocus ) {
	TooltipTest test;
	auto* tooltip = test.open( test.add( "Text" ) );
	InputEvent event{};
	event.Type = InputEvent::Window;
	event.window.type = InputEvent::WindowKeyboardFocusLost;
	test.app.getWindow()->getInput()->sendEvent( &event );
	EXPECT_FALSE( tooltip->isVisible() );
}

UTEST( UITooltip, showCancelsAFadeOut ) {
	TooltipTest test( true );
	auto* tooltip = test.open( test.add( "Text" ) );
	test.update( 5000 );
	test.update( 5000 );
	EXPECT_EQ( tooltip->getAlpha(), 255.f );
	tooltip->hide();
	test.update( 10 );
	EXPECT_TRUE( tooltip->isVisible() );
	tooltip->show();
	test.update( 5000 );
	test.update( 5000 );
	EXPECT_TRUE( tooltip->isVisible() );
	EXPECT_EQ( tooltip->getAlpha(), 255.f );

	tooltip->hide();
	// Asking again must not start the fade over.
	for ( int i = 0; i < 100 && tooltip->isVisible(); ++i ) {
		tooltip->hide();
		test.update( 20 );
	}
	EXPECT_FALSE( tooltip->isVisible() );
}
