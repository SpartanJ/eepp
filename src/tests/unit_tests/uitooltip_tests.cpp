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
#include <utility>

using namespace EE;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

class HoverProbe : public UIWidget {
  public:
	using UIWidget::onMouseLeave;
	using UIWidget::onMouseOver;
};

struct TooltipTest {
	UIApplication app{
		WindowSettings{ 640, 480, "Tooltip Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) };
	UISceneNode& scene{ *app.getUI() };

	explicit TooltipTest( bool effects = false ) {
		scene.getUIThemeManager()->setDefaultEffectsEnabled( effects );
		scene.getUIThemeManager()->setTooltipTimeToShow( Time::Zero );
	}

	HoverProbe* add( const String& tooltip, Node* parent = nullptr ) {
		auto* widget = eeNew( HoverProbe, () );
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

UTEST( UITooltip, contentReplacesTheText ) {
	TooltipTest test;
	auto* host = test.add( "Text" );
	auto* tooltip = test.open( host );
	test.update();
	const auto textSize = tooltip->getPixelsSize();
	const auto& padding = tooltip->getPixelsPadding();
	const auto expected = [&padding]( Float width, Float height ) {
		return Sizef( width + padding.Left + padding.Right, height + padding.Top + padding.Bottom );
	};

	auto* content = UIWidget::New();
	content->setPixelsSize( 200, 120 );
	tooltip->setContent( content );
	EXPECT_TRUE( tooltip->getPixelsSize() == expected( 200, 120 ) );
	EXPECT_TRUE( content->getPixelsPosition() == Vector2f( padding.Left, padding.Top ) );
	content->setPixelsSize( 300, 50 );
	EXPECT_TRUE( tooltip->getPixelsSize() == expected( 300, 50 ) );

	// The content is enough to stay open.
	host->setTooltipText( "" );
	EXPECT_TRUE( tooltip->isVisible() );
	host->setTooltipText( "Text" );

	// It stays inside of the scene when it grows.
	tooltip->showAt( { 600, 440 } );
	content->setPixelsSize( 400, 200 );
	EXPECT_LE( tooltip->getPixelsPosition().x + tooltip->getPixelsSize().x, 640.f );
	EXPECT_LE( tooltip->getPixelsPosition().y + tooltip->getPixelsSize().y, 480.f );

	content->close();
	test.update();
	test.update();
	EXPECT_TRUE( tooltip->getContent() == nullptr );
	EXPECT_TRUE( tooltip->isVisible() );
	EXPECT_TRUE( tooltip->getPixelsSize() == textSize );
}

UTEST( UITooltip, contentIsCreatedWhenItOpens ) {
	TooltipTest test;
	auto* host = test.add( "Text" );
	int created = 0;
	int closed = 0;
	bool available = true;
	host->setTooltipContent( [&]() -> UIWidget* {
		if ( !available )
			return nullptr;
		++created;
		auto* content = UIWidget::New();
		content->setPixelsSize( 80, 60 );
		content->on( Event::OnClose, [&closed]( const Event* ) { ++closed; } );
		return content;
	} );
	EXPECT_EQ( created, 0 );
	HoverProbe* hovered = nullptr;
	const auto hover = [&]( HoverProbe* widget ) {
		test.scene.getEventDispatcher()->setMouseOverNode( widget );
		if ( auto* previous = std::exchange( hovered, widget ) )
			previous->onMouseLeave( {}, 0 );
		widget->onMouseOver( {}, 0 );
	};
	auto* other = test.add( "" );
	for ( int i = 1; i <= 2; ++i ) {
		hover( host );
		ASSERT_TRUE( host->getTooltip() != nullptr );
		EXPECT_TRUE( host->getTooltip()->isVisible() );
		EXPECT_TRUE( host->getTooltip()->getContent() != nullptr );
		EXPECT_EQ( created, i );
		hover( other );
		EXPECT_FALSE( host->getTooltip()->isVisible() );
		EXPECT_TRUE( host->getTooltip()->getContent() == nullptr );
		test.update();
		test.update();
		EXPECT_EQ( closed, i );
	}
	available = false;
	hover( host );
	EXPECT_TRUE( host->getTooltip()->isVisible() );
	EXPECT_TRUE( host->getTooltip()->getContent() == nullptr );
	EXPECT_EQ( created, 2 );
}
