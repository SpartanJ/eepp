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

	/** Moves the pointer between widgets, as the event dispatcher does. */
	void hover( Node* node ) {
		auto* dispatcher = scene.getEventDispatcher();
		auto* previous = std::exchange( hovered, node );
		dispatcher->setMouseOverNode( node );
		if ( previous )
			static_cast<HoverProbe*>( previous )->onMouseLeave( {}, 0 );
		static_cast<HoverProbe*>( node )->onMouseOver( {}, 0 );
	}

	Node* hovered{ nullptr };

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
	auto* other = test.add( "" );
	for ( int i = 1; i <= 2; ++i ) {
		test.hover( host );
		ASSERT_TRUE( host->getTooltip() != nullptr );
		EXPECT_TRUE( host->getTooltip()->isVisible() );
		EXPECT_TRUE( host->getTooltip()->getContent() != nullptr );
		EXPECT_EQ( created, i );
		test.hover( other );
		EXPECT_FALSE( host->getTooltip()->isVisible() );
		EXPECT_TRUE( host->getTooltip()->getContent() == nullptr );
		test.update();
		test.update();
		EXPECT_EQ( closed, i );
	}
	available = false;
	test.hover( host );
	EXPECT_TRUE( host->getTooltip()->isVisible() );
	EXPECT_TRUE( host->getTooltip()->getContent() == nullptr );
	EXPECT_EQ( created, 2 );
}

UTEST( UITooltip, contentCanBeKeptWhileHidden ) {
	TooltipTest test;
	auto* host = test.add( "" );
	auto* other = test.add( "" );
	int created = 0;
	const auto create = [&created]() -> UIWidget* {
		++created;
		auto* content = UIWidget::New();
		content->setPixelsSize( 80, 60 );
		return content;
	};
	host->setTooltipContent( create, true );
	test.hover( host );
	auto* tooltip = host->getTooltip();
	ASSERT_TRUE( tooltip != nullptr );
	auto* content = tooltip->getContent();
	ASSERT_TRUE( content != nullptr );
	test.hover( other );
	EXPECT_FALSE( tooltip->isVisible() );
	test.update();
	test.hover( host );
	EXPECT_TRUE( tooltip->isVisible() );
	EXPECT_TRUE( tooltip->getContent() == content );
	EXPECT_EQ( created, 1 );

	// Another function replaces it, and an empty tooltip does not stay open.
	host->setTooltipContent( create );
	EXPECT_TRUE( tooltip->getContent() == nullptr );
	EXPECT_FALSE( tooltip->isVisible() );
	test.hover( other );
	test.hover( host );
	EXPECT_EQ( created, 2 );
	test.hover( other );
	host->setTooltipContent( nullptr );
	test.hover( host );
	EXPECT_FALSE( tooltip->isVisible() );

	// A content set in the tooltip is enough for the pointer to open it.
	test.hover( other );
	tooltip->setContent( create() );
	test.hover( host );
	EXPECT_TRUE( tooltip->isVisible() );
	test.hover( other );
	EXPECT_TRUE( tooltip->getContent() != nullptr );
}

UTEST( UITooltip, interactiveContentReceivesThePointer ) {
	TooltipTest test;
	auto* host = test.add( "" );
	auto* other = test.add( "" );
	host->setPixelsPosition( 10, 10 );
	other->setPixelsPosition( 500, 400 );
	int clicks = 0;
	host->setTooltipContent( [&]() -> UIWidget* {
		auto* content = eeNew( HoverProbe, () );
		content->setPixelsSize( 200, 120 );
		content->setTooltipText( "Nested" );
		content->onClick( [&clicks]( const MouseEvent* ) { ++clicks; } );
		return content;
	} );
	host->createTooltip()->setInteractive( true );
	auto* tooltip = host->getTooltip();

	auto* input = test.app.getWindow()->getInput();
	Vector2f pointer;
	const auto send = [&]( InputEvent::EventType type ) {
		InputEvent event{};
		event.Type = type;
		event.WinID = test.app.getWindow()->getWindowID();
		if ( type == InputEvent::MouseMotion ) {
			event.motion.x = pointer.x;
			event.motion.y = pointer.y;
		} else {
			event.button.button = EE_BUTTON_LEFT;
			event.button.x = pointer.x;
			event.button.y = pointer.y;
		}
		input->cleanStates();
		input->processEventForWindow( &event );
		test.update();
	};
	const auto moveTo = [&]( Node* node ) {
		pointer = node->getScreenPos() + node->getPixelsSize() * 0.5f;
		send( InputEvent::MouseMotion );
	};

	// Delayed actions measure real time. Longer than the time that it waits for the pointer.
	const auto wait = [&] {
		Sys::sleep( Milliseconds( 350 ) );
		test.update();
	};

	moveTo( other );
	EXPECT_FALSE( tooltip->isVisible() );
	moveTo( host );
	ASSERT_TRUE( tooltip->isVisible() );
	auto* content = tooltip->getContent();
	ASSERT_TRUE( content != nullptr );
	const auto position = tooltip->getPixelsPosition();

	// It does not follow the pointer, and waits for it to come.
	pointer += Vector2f( 5, 3 );
	send( InputEvent::MouseMotion );
	EXPECT_TRUE( tooltip->getPixelsPosition() == position );
	moveTo( other );
	EXPECT_TRUE( tooltip->isVisible() );
	moveTo( content );
	wait();
	EXPECT_TRUE( tooltip->isVisible() );
	EXPECT_TRUE( tooltip->getContent() == content );
	// The tooltip of its content does not hide it.
	ASSERT_TRUE( content->getTooltip() != nullptr );
	EXPECT_TRUE( content->getTooltip()->isVisible() );

	send( InputEvent::MouseButtonDown );
	send( InputEvent::MouseButtonUp );
	EXPECT_EQ( clicks, 1 );
	EXPECT_TRUE( tooltip->isVisible() );

	// Back in the widget it stays where it was.
	moveTo( host );
	wait();
	EXPECT_TRUE( tooltip->isVisible() );
	EXPECT_TRUE( tooltip->getPixelsPosition() == position );

	// A drag from its content can leave it.
	moveTo( content );
	send( InputEvent::MouseButtonDown );
	moveTo( other );
	wait();
	EXPECT_TRUE( tooltip->isVisible() );
	send( InputEvent::MouseButtonUp );
	wait();
	wait();
	EXPECT_FALSE( tooltip->isVisible() );

	// The others receive nothing.
	tooltip->setInteractive( false );
	moveTo( host );
	EXPECT_TRUE( tooltip->isVisible() );
	moveTo( tooltip->getContent() );
	EXPECT_FALSE( tooltip->isVisible() );
}

UTEST( UITooltip, aWidgetCanHaveTooltipsOfOthers ) {
	TooltipTest test;
	auto* host = test.add( "Own" );
	auto* own = host->createTooltip();
	auto* first = UITooltip::New();
	first->setVisible( false );
	first->setText( "First" );
	first->setTooltipOf( host );
	first->showAt( { 10, 10 } );
	first->close();
	test.update();
	test.update();
	EXPECT_TRUE( host->getTooltip() == own );

	auto* second = UITooltip::New();
	second->setText( "Second" );
	second->setTooltipOf( host );
	second->showAt( { 10, 10 } );
	EXPECT_TRUE( second->isVisible() );
	host->close();
	test.update();
	test.update();
	EXPECT_FALSE( second->isVisible() );
	EXPECT_TRUE( second->getTooltipOf() == nullptr );
	EXPECT_TRUE( test.scene.getOpenTooltips().empty() );
}
