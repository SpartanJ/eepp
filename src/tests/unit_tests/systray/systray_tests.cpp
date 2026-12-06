#include "../utest.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <eepp/graphics/image.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/systray.hpp>
#include <eepp/systray/traybackend.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/window/input.hpp>
#include <functional>
#include <mutex>
#include <thread>

using namespace EE;
using namespace EE::System::SystemTray;
using namespace EE::System::SystemTray::Private;

namespace {

/** Runs work only when the test drains it, like a main loop turn. */
class ManualExecutor final : public Executor {
  public:
	void execute( Function function ) override { queue.emplace_back( std::move( function ) ); }

	void drain() {
		while ( !queue.empty() ) {
			auto function = std::move( queue.front() );
			queue.pop_front();
			function();
		}
	}

	std::deque<Function> queue;
};

/** Stands in for native backends and records what the icon publishes. */
class MockBackend {
  public:
	class Session final : public TrayBackendSession {
	  public:
		Session( MockBackend& owner, TrayBackend type, std::shared_ptr<IconLink> link, Uint64 epoch,
				 std::shared_ptr<const IconSnapshot> snapshot ) :
			owner( owner ), type( type ), link( std::move( link ) ), epoch( epoch ) {
			updates.push_back( std::move( snapshot ) );
			owner.current = this;
			owner.live.push_back( this );
			++owner.created;
		}

		~Session() override {
			++owner.destroyed;
			std::erase( owner.live, this );
			if ( owner.current == this )
				owner.current = nullptr;
		}

		void update( std::shared_ptr<const IconSnapshot> snapshot ) override {
			updates.push_back( std::move( snapshot ) );
		}

		void status( TrayState state, TrayErrorCode code = TrayErrorCode::None ) {
			link->status( epoch, type, state,
						  state == TrayState::Registered ? TrayCapability::Activation : 0,
						  { code, code == TrayErrorCode::None ? "" : "mock" } );
		}

		MockBackend& owner;
		TrayBackend type;
		std::shared_ptr<IconLink> link;
		Uint64 epoch;
		std::vector<std::shared_ptr<const IconSnapshot>> updates;
	};

	MockBackend() {
		TrayBackends::setFactory( [this]( TrayBackend type, std::shared_ptr<IconLink> link,
										  Uint64 epoch, std::shared_ptr<const IconSnapshot> icon ) {
			return std::make_unique<Session>( *this, type, std::move( link ), epoch,
											  std::move( icon ) );
		} );
	}

	~MockBackend() { TrayBackends::setFactory( {} ); }

	Session* current{ nullptr };
	std::vector<Session*> live;
	int created{ 0 };
	int destroyed{ 0 };
};

bool hasBackend() {
	return !TrayBackends::candidates( TrayBackendPreference::Auto ).empty();
}

/** Whether this build has a backend; other platforms ignore the Unix protocol preference. */
bool hasBackend( TrayBackend backend ) {
	const auto candidates = TrayBackends::candidates( TrayBackendPreference::Auto );
	return std::find( candidates.begin(), candidates.end(), backend ) != candidates.end();
}

} // namespace

UTEST( SystemTray, menuModel ) {
	TrayMenu menu;
	const auto open = menu.addItem( "Open" );
	const auto separator = menu.addSeparator();
	const auto sub = menu.addSubMenu( "More" );
	const auto nested = menu.addCheckBox( "Nested", true, {}, sub );
	ASSERT_TRUE( open && separator && sub && nested );
	EXPECT_TRUE( open != separator && sub != nested );
	EXPECT_EQ( 0u, menu.addItem( "Bad parent", {}, open ) );
	EXPECT_EQ( 0u, menu.addItem( "Unknown parent", {}, 0x7fff0000 ) );
	EXPECT_EQ( 0u, menu.addItem( std::string( "bad\xff utf8" ) ) );
	EXPECT_FALSE( menu.setItemText( separator, "text" ) );
	EXPECT_FALSE( menu.setItemChecked( open, true ) );
	EXPECT_TRUE( menu.isItemChecked( nested ) );
	EXPECT_TRUE( menu.getChildren() == std::vector<TrayMenuItemId>( { open, separator, sub } ) );

	EXPECT_TRUE( menu.moveItem( sub, 0 ) );
	EXPECT_TRUE( menu.getChildren() == std::vector<TrayMenuItemId>( { sub, open, separator } ) );
	EXPECT_TRUE( menu.moveItem( sub, 99 ) );
	EXPECT_TRUE( menu.getChildren() == std::vector<TrayMenuItemId>( { open, separator, sub } ) );

	// Removing a submenu removes its descendants; IDs are never reused.
	EXPECT_TRUE( menu.removeItem( sub ) );
	EXPECT_FALSE( menu.hasItem( nested ) );
	EXPECT_FALSE( menu.removeItem( sub ) );
	const auto next = menu.addItem( "Next" );
	EXPECT_TRUE( next > nested );
	TrayMenu other;
	EXPECT_TRUE( other.addItem( "Other" ) > next );

	// Nesting depth is bounded.
	TrayMenuItemId parent = TrayMenu::Root;
	size_t depth = 0;
	for ( ; depth < TrayMenu::MaxDepth + 2; ++depth ) {
		const auto child = menu.addSubMenu( "Level", parent );
		if ( !child )
			break;
		parent = child;
	}
	EXPECT_EQ( TrayMenu::MaxDepth, depth );
}

UTEST( SystemTray, radioGroups ) {
	TrayMenu menu;
	const auto a = menu.addRadioButton( "A", 1, true );
	const auto b = menu.addRadioButton( "B", 1, true );
	const auto other = menu.addRadioButton( "Other group", 2, true );
	const auto sub = menu.addSubMenu( "Sub" );
	const auto nested = menu.addRadioButton( "Same group, other parent", 1, true, {}, sub );
	EXPECT_FALSE( menu.isItemChecked( a ) );
	EXPECT_TRUE( menu.isItemChecked( b ) && menu.isItemChecked( other ) &&
				 menu.isItemChecked( nested ) );
	EXPECT_TRUE( menu.setItemChecked( a, true ) );
	EXPECT_TRUE( menu.isItemChecked( a ) && !menu.isItemChecked( b ) );
	EXPECT_TRUE( menu.isItemChecked( other ) && menu.isItemChecked( nested ) );
}

UTEST( SystemTray, identityAndLazyBackend ) {
	MockBackend backend;
	ManualExecutor executor;
	EXPECT_TRUE( TrayIcon::create( executor, { "" } ) == nullptr );
	EXPECT_TRUE( TrayIcon::create( executor, { "bad id" } ) == nullptr );
	auto icon = TrayIcon::create( executor, { "org.eepp.test" } );
	ASSERT_TRUE( icon != nullptr );
	EXPECT_TRUE( TrayIcon::create( executor, { "org.eepp.test" } ) == nullptr );

	// Configuration alone starts nothing native.
	icon->setTitle( "Title" );
	icon->setToolTip( "Tip" );
	icon->getMenu().addItem( "Open" );
	executor.drain();
	EXPECT_EQ( 0, backend.created );
	EXPECT_TRUE( icon->getState() == TrayState::Hidden );

	icon.reset();
	EXPECT_TRUE( TrayIcon::create( executor, { "org.eepp.test" } ) != nullptr );
}

UTEST( SystemTray, stateMachineAndCoalescing ) {
	// One protocol, so no standby backend joins in: see standbyBackend.
	const auto pinned = TrayBackendPreference::StatusNotifierItem;
	if ( TrayBackends::candidates( pinned ).empty() )
		UTEST_SKIP( "No tray backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.state", pinned } );
	std::vector<TrayState> states;
	icon->setOnStateChanged( [&]( TrayState state ) { states.push_back( state ); } );
	icon->setTitle( "Before" );
	icon->show();
	icon->show();
	ASSERT_TRUE( backend.current != nullptr );
	EXPECT_EQ( 1, backend.created );
	EXPECT_TRUE( icon->getState() == TrayState::Registering );
	EXPECT_TRUE( backend.current->updates.back()->title == "Before" );

	backend.current->status( TrayState::Registered );
	EXPECT_TRUE( icon->getState() == TrayState::Registering );
	executor.drain();
	EXPECT_TRUE( icon->getState() == TrayState::Registered );
	EXPECT_EQ( TrayCapabilities( TrayCapability::Activation ), icon->getCapabilities() );

	// Several changes in one turn publish one snapshot.
	icon->setTitle( "After" );
	icon->setToolTip( "Tip" );
	icon->getMenu().addItem( "Item" );
	const auto updates = backend.current->updates.size();
	executor.drain();
	ASSERT_EQ( updates + 1, backend.current->updates.size() );
	const auto& latest = *backend.current->updates.back();
	EXPECT_TRUE( latest.title == "After" && latest.toolTip == "Tip" && latest.menu &&
				 latest.menu->items.size() == 1 );

	// A late report from a withdrawn session cannot change the state.
	auto* old = backend.current;
	auto link = old->link;
	const auto oldEpoch = old->epoch;
	icon->hide();
	EXPECT_EQ( 1, backend.destroyed );
	EXPECT_TRUE( icon->getState() == TrayState::Hidden && !icon->isVisibilityRequested() );
	link->status( oldEpoch, TrayBackend::StatusNotifierItem, TrayState::Registered, 0 );
	executor.drain();
	EXPECT_TRUE( icon->getState() == TrayState::Hidden );

	// show() after an Error retries with a new session.
	icon->show();
	backend.current->status( TrayState::Error, TrayErrorCode::RegistrationFailed );
	executor.drain();
	EXPECT_TRUE( icon->getState() == TrayState::Error &&
				 icon->getDiagnostic().code == TrayErrorCode::RegistrationFailed );
	icon->show();
	EXPECT_EQ( 3, backend.created );
	EXPECT_TRUE( icon->getState() == TrayState::Registering );
	EXPECT_TRUE( states == std::vector<TrayState>( { TrayState::Registering, TrayState::Registered,
													 TrayState::Hidden, TrayState::Registering,
													 TrayState::Error, TrayState::Registering } ) );
}

UTEST( SystemTray, menuActions ) {
	if ( !hasBackend() )
		UTEST_SKIP( "No tray backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.actions" } );
	int opened = 0;
	std::vector<bool> toggles;
	std::vector<int> selected;
	auto& menu = icon->getMenu();
	const auto open = menu.addItem( "Open", [&] { ++opened; } );
	TrayMenuItemId check = 0;
	check = menu.addCheckBox( "Check", false, [&]( bool on ) {
		// The canonical state changes before the callback runs.
		EXPECT_EQ( on, icon->getMenu().isItemChecked( check ) );
		toggles.push_back( on );
	} );
	const auto first = menu.addRadioButton( "First", 0, true, [&] { selected.push_back( 1 ); } );
	const auto second = menu.addRadioButton( "Second", 0, false, [&] { selected.push_back( 2 ); } );
	const auto sub = menu.addSubMenu( "Sub" );
	const auto nested = menu.addItem( "Nested", [&] { ++opened; }, sub );
	const auto disabled = menu.addItem( "Disabled", [&] { ++opened; } );
	menu.setItemEnabled( disabled, false );
	icon->show();
	auto* session = backend.current;
	auto act = [&]( TrayMenuItemId id ) {
		session->link->menuAction( session->epoch, id );
		executor.drain();
	};

	act( open );
	act( check );
	act( check );
	act( second );
	act( second );
	EXPECT_EQ( 1, opened );
	EXPECT_TRUE( toggles == std::vector<bool>( { true, false } ) );
	EXPECT_TRUE( selected == std::vector<int>( { 2 } ) );
	EXPECT_TRUE( menu.isItemChecked( second ) && !menu.isItemChecked( first ) );

	// Disabled items, items under a hidden submenu, separators, submenus and unknown IDs are
	// not actionable.
	act( disabled );
	menu.setItemVisible( sub, false );
	act( nested );
	act( sub );
	act( 0x7ffffff0 );
	EXPECT_EQ( 1, opened );

	// A replaced menu's IDs never reach the new menu.
	TrayMenu replacement;
	replacement.addItem( "New", [&] { opened += 100; } );
	icon->setMenu( std::move( replacement ) );
	act( open );
	EXPECT_EQ( 1, opened );

	// Programmatic changes publish but never run callbacks.
	const auto published = session->updates.size();
	icon->getMenu().setItemText( icon->getMenu().getChildren().front(), "Renamed" );
	executor.drain();
	EXPECT_EQ( published + 1, session->updates.size() );
	EXPECT_EQ( 1, opened );
}

UTEST( SystemTray, reentrantCallbacks ) {
	if ( !hasBackend() )
		UTEST_SKIP( "No tray backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.reentrant" } );
	int events = 0;
	int activations = 0;
	auto& menu = icon->getMenu();
	TrayMenuItemId self = 0;
	self = menu.addItem( "Remove me", [&] { icon->getMenu().removeItem( self ); } );
	menu.addItem( "Replace menu", [&] { icon->setMenu( TrayMenu{} ); } );
	icon->setOnEvent( [&]( const TrayEvent& event ) {
		++events;
		if ( event.type == TrayEventType::Activate )
			icon.reset();
	} );
	icon->setOnActivate( [&] { ++activations; } );
	icon->show();
	auto* session = backend.current;
	auto link = session->link;
	const auto epoch = session->epoch;

	link->menuAction( epoch, self );
	executor.drain();
	EXPECT_FALSE( icon->getMenu().hasItem( self ) );
	link->menuAction( epoch, icon->getMenu().getChildren().front() );
	executor.drain();
	EXPECT_TRUE( icon->getMenu().empty() );

	// The event callback destroys the icon: later queued work must not run.
	TrayEvent scroll;
	scroll.type = TrayEventType::Scroll;
	link->event( epoch, scroll );
	link->event( epoch, {} );
	link->event( epoch, scroll );
	link->status( epoch, TrayBackend::StatusNotifierItem, TrayState::Registered, 0 );
	executor.drain();
	EXPECT_TRUE( icon == nullptr );
	EXPECT_EQ( 2, events );
	EXPECT_EQ( 0, activations );
	EXPECT_EQ( 1, backend.destroyed );

	// Reports after destruction are dropped without using the executor.
	link->event( epoch, {} );
	EXPECT_TRUE( executor.queue.empty() );
}

UTEST( SystemTray, iconImages ) {
	ManualExecutor executor;
	MockBackend backend;
	auto icon = TrayIcon::create( executor, { "org.eepp.images" } );
	const Uint8 rgb[] = { 10, 20, 30, 40, 50, 60 };
	Graphics::Image image( rgb, 2, 1, 3 );
	EXPECT_TRUE( icon->setIcon( image ) );
	Graphics::Image empty;
	EXPECT_FALSE( icon->setIcon( empty ) );
	Graphics::Image huge( TrayIcon::MaxImageSize + 1, 1, 4 );
	EXPECT_FALSE( icon->setIcon( huge ) );
	if ( !hasBackend() )
		return;
	icon->show();
	const auto& images = backend.current->updates.back()->images;
	ASSERT_TRUE( images && images->size() == 1 );
	const auto& data = images->front();
	EXPECT_TRUE( data.width == 2 && data.height == 1 );
	EXPECT_TRUE( data.rgba == std::vector<Uint8>( { 10, 20, 30, 255, 40, 50, 60, 255 } ) );
}

UTEST( SystemTray, standbyBackend ) {
	if ( TrayBackends::candidates( TrayBackendPreference::Auto ).size() < 2 )
		UTEST_SKIP( "This build has a single tray backend" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.standby" } );
	icon->show();
	auto* preferred = backend.current;
	ASSERT_TRUE( preferred->type == TrayBackend::StatusNotifierItem );

	// Without a host, the other protocol starts watching too; the preferred one stays. The
	// icon is unavailable only once the other protocol found no host either.
	preferred->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	ASSERT_EQ( 2u, backend.live.size() );
	auto* standby = backend.current;
	EXPECT_TRUE( standby->type == TrayBackend::XEmbed );
	EXPECT_TRUE( icon->getState() == TrayState::Registering );
	standby->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	EXPECT_TRUE( icon->getState() == TrayState::Unavailable &&
				 icon->getBackend() == TrayBackend::StatusNotifierItem );

	// Changes reach both sessions.
	icon->setTitle( "Both" );
	executor.drain();
	EXPECT_TRUE( preferred->updates.back()->title == "Both" &&
				 standby->updates.back()->title == "Both" );

	// The first to register wins and the other is withdrawn; its late reports are ignored.
	auto oldLink = preferred->link;
	const auto oldEpoch = preferred->epoch;
	standby->status( TrayState::Registered );
	executor.drain();
	EXPECT_TRUE( icon->getState() == TrayState::Registered &&
				 icon->getBackend() == TrayBackend::XEmbed );
	ASSERT_EQ( 1u, backend.live.size() );
	EXPECT_TRUE( backend.live.front() == standby );
	oldLink->status( oldEpoch, TrayBackend::StatusNotifierItem, TrayState::Error, 0 );
	executor.drain();
	EXPECT_TRUE( icon->getState() == TrayState::Registered );

	// Interactions come from the promoted session.
	int activations = 0;
	icon->setOnActivate( [&] { ++activations; } );
	standby->link->event( standby->epoch, {} );
	executor.drain();
	EXPECT_EQ( 1, activations );

	// Losing that host starts a new standby; the active one registering again drops it.
	standby->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	ASSERT_EQ( 2u, backend.live.size() );
	standby->status( TrayState::Registered );
	executor.drain();
	EXPECT_EQ( 1u, backend.live.size() );
	EXPECT_TRUE( icon->getBackend() == TrayBackend::XEmbed );

	// An explicit preference never starts another protocol.
	icon.reset();
	auto pinned = TrayIcon::create(
		executor, { "org.eepp.pinned", TrayBackendPreference::StatusNotifierItem } );
	pinned->show();
	backend.current->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	EXPECT_EQ( 1u, backend.live.size() );
}

UTEST( SystemTray, toolTipPresenter ) {
	if ( !hasBackend( TrayBackend::XEmbed ) )
		UTEST_SKIP( "No XEmbed backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.tooltip", TrayBackendPreference::XEmbed } );
	std::vector<std::optional<Math::Vector2i>> calls;
	icon->setToolTipPresenter(
		[&]( TrayIcon&, std::optional<Math::Vector2i> position ) { calls.push_back( position ); } );
	icon->show();
	auto* session = backend.current;
	session->status( TrayState::Registered );
	executor.drain();
	EXPECT_TRUE( ( icon->getCapabilities() & TrayCapability::ToolTip ) != 0 );

	// Nothing to show without a tooltip or title.
	session->link->hover( session->epoch, true, { 10, 20 } );
	executor.drain();
	EXPECT_TRUE( calls.empty() );

	icon->setToolTip( "Tip" );
	session->link->hover( session->epoch, true, { 10, 20 } );
	executor.drain();
	ASSERT_EQ( 1u, calls.size() );
	EXPECT_TRUE( calls[0] && calls[0]->x == 10 && calls[0]->y == 20 );

	// Any interaction hides it, like a native tooltip; leaving then has nothing to hide.
	session->link->event( session->epoch, {} );
	session->link->hover( session->epoch, false );
	executor.drain();
	ASSERT_EQ( 2u, calls.size() );
	EXPECT_FALSE( calls[1].has_value() );

	// Hiding the icon hides a shown tooltip.
	session->link->hover( session->epoch, true, { 1, 2 } );
	executor.drain();
	icon->hide();
	ASSERT_EQ( 4u, calls.size() );
	EXPECT_FALSE( calls[3].has_value() );
}

UTEST( SystemTray, activationTokenDuringCallbacks ) {
	if ( !hasBackend() )
		UTEST_SKIP( "No tray backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.token" } );
	std::vector<std::string> seen;
	const auto open =
		icon->getMenu().addItem( "Open", [&] { seen.push_back( icon->getActivationToken() ); } );
	icon->setOnEvent( [&]( const TrayEvent& ) { seen.push_back( icon->getActivationToken() ); } );
	icon->show();
	auto* session = backend.current;

	TrayEvent click;
	click.activationToken = "click-token";
	session->link->event( session->epoch, click );
	session->link->menuAction( session->epoch, open, "menu-token" );
	session->link->menuAction( session->epoch, open );
	executor.drain();
	EXPECT_TRUE( seen == std::vector<std::string>( { "click-token", "menu-token", "" } ) );
	EXPECT_TRUE( icon->getActivationToken().empty() );
}

UTEST( SystemTray, menuPresenter ) {
	if ( !hasBackend( TrayBackend::XEmbed ) )
		UTEST_SKIP( "No XEmbed backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon =
		TrayIcon::create( executor, { "org.eepp.presented", TrayBackendPreference::XEmbed } );
	int opened = 0;
	const auto open = icon->getMenu().addItem( "Open", [&] { ++opened; } );
	std::vector<std::optional<Math::Vector2i>> calls;
	icon->setMenuPresenter(
		[&]( TrayIcon&, std::optional<Math::Vector2i> position ) { calls.push_back( position ); } );
	std::vector<TrayEventType> events;
	icon->setOnEvent( [&]( const TrayEvent& event ) { events.push_back( event.type ); } );

	// Nothing was presented: a selection is refused.
	icon->selectMenuItem( open );
	EXPECT_EQ( 0, opened );

	icon->show();
	auto* session = backend.current;
	session->status( TrayState::Registered );
	TrayEvent request;
	request.type = TrayEventType::ContextMenu;
	request.position = { 5, 6 };
	session->link->event( session->epoch, request );
	executor.drain();
	ASSERT_EQ( 1u, calls.size() );
	EXPECT_TRUE( calls[0] && calls[0]->x == 5 && calls[0]->y == 6 );
	EXPECT_TRUE( events.empty() );
	icon->selectMenuItem( open );
	EXPECT_EQ( 1, opened );

	// Withdrawing the registration closes the menu; its selections are refused afterwards.
	icon->hide();
	ASSERT_EQ( 2u, calls.size() );
	EXPECT_FALSE( calls[1].has_value() );
	icon->selectMenuItem( open );
	EXPECT_EQ( 1, opened );

	// So does losing the host.
	icon->show();
	session = backend.current;
	session->status( TrayState::Registered );
	session->link->event( session->epoch, request );
	executor.drain();
	ASSERT_EQ( 3u, calls.size() );
	session->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	ASSERT_EQ( 4u, calls.size() );
	EXPECT_FALSE( calls[3].has_value() );
	icon->selectMenuItem( open );
	EXPECT_EQ( 1, opened );
}

UTEST( SystemTray, presenterOnlyServesXEmbed ) {
	if ( !hasBackend( TrayBackend::StatusNotifierItem ) )
		UTEST_SKIP( "No StatusNotifierItem backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon =
		TrayIcon::create( executor, { "org.eepp.native", TrayBackendPreference::StatusNotifierItem,
									  TrayInteraction::Menu } );
	icon->getMenu().addItem( "Open" );
	int presented = 0;
	icon->setMenuPresenter( [&]( TrayIcon&, std::optional<Math::Vector2i> ) { ++presented; } );
	std::vector<TrayEventType> events;
	icon->setOnEvent( [&]( const TrayEvent& event ) { events.push_back( event.type ); } );
	icon->show();
	auto* session = backend.current;
	session->status( TrayState::Registered );
	TrayEvent request;
	request.type = TrayEventType::ContextMenu;
	session->link->event( session->epoch, request );
	request.type = TrayEventType::Activate;
	session->link->event( session->epoch, request );
	executor.drain();
	// The host owns the menu: its requests reach the callbacks, never a detached popup.
	EXPECT_EQ( 0, presented );
	EXPECT_EQ( 2u, events.size() );
}

UTEST( SystemTray, presenterDestroysIcon ) {
	if ( !hasBackend( TrayBackend::XEmbed ) )
		UTEST_SKIP( "No XEmbed backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon =
		TrayIcon::create( executor, { "org.eepp.destroyed", TrayBackendPreference::XEmbed } );
	icon->setToolTip( "Tip" );
	int states = 0;
	icon->setOnStateChanged( [&]( TrayState ) { ++states; } );
	icon->setToolTipPresenter( [&]( TrayIcon&, std::optional<Math::Vector2i> position ) {
		if ( !position )
			icon.reset();
	} );
	icon->show();
	auto* session = backend.current;
	session->status( TrayState::Registered );
	session->link->hover( session->epoch, true, { 1, 1 } );
	executor.drain();
	const int before = states;
	// Hiding the tooltip destroys the icon: hide() stops there.
	icon->hide();
	EXPECT_FALSE( icon );
	EXPECT_EQ( before, states );
	EXPECT_EQ( 0u, backend.live.size() );
}

UTEST( SystemTray, presentationClaim ) {
	if ( !hasBackend() )
		UTEST_SKIP( "No tray backend in this build" );
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.claim" } );
	auto link = std::make_shared<IconLink>( executor, *icon );
	int retried = 0;
	EXPECT_TRUE( link->claim( 1, [&] { ++retried; } ) );
	EXPECT_TRUE( link->claim( 1, [&] { ++retried; } ) );
	// The other session is refused and waits.
	EXPECT_FALSE( link->claim( 2, [&] { ++retried; } ) );
	link->release( 2 );
	EXPECT_FALSE( link->claim( 2, [&] { ++retried; } ) );
	EXPECT_EQ( 0, retried );
	// Releasing the presentation retries the waiting session once.
	link->release( 1 );
	EXPECT_EQ( 1, retried );
	link->release( 1 );
	EXPECT_EQ( 1, retried );
	EXPECT_TRUE( link->claim( 2, [&] { ++retried; } ) );
	// A session ending while it waits leaves no retry behind.
	EXPECT_FALSE( link->claim( 3, [&] { ++retried; } ) );
	link->release( 3 );
	link->release( 2 );
	EXPECT_EQ( 1, retried );
	link->detach();
}

UTEST( SystemTray, loopQuitBeforeRun ) {
	TrayLoop loop;
	// A quit requested before the loop starts, such as by a callback of show(), ends it at once.
	loop.quit();
	loop.run();
	bool ran = false;
	loop.execute( [&] {
		ran = true;
		loop.quit();
	} );
	loop.run();
	EXPECT_TRUE( ran );
}

#if EE_PLATFORM != EE_PLATFORM_MACOS
namespace {
/** Stand-in for a hosted frame's event wait: a frame clears pending wakes when it starts (as an
 * input frame consumes queued wake events) and then waits for a new one. */
struct FakeFrameWake {
	static std::mutex mutex;
	static std::condition_variable changed;
	static bool woken;
	static void wake() {
		std::lock_guard<std::mutex> lock( mutex );
		woken = true;
		changed.notify_all();
	}
};
std::mutex FakeFrameWake::mutex;
std::condition_variable FakeFrameWake::changed;
bool FakeFrameWake::woken = false;
} // namespace

UTEST( SystemTray, loopRunsWorkQueuedByCallbacksBeforeTheFrameWaits ) {
	TrayLoop loop;
	int frames = 0;
	loop.setFramePump(
		[&] {
			++frames;
			std::unique_lock<std::mutex> lock( FakeFrameWake::mutex );
			FakeFrameWake::woken = false;
			FakeFrameWake::changed.wait_for( lock, std::chrono::seconds( 2 ),
											 [] { return FakeFrameWake::woken; } );
		},
		&FakeFrameWake::wake );
	const auto start = std::chrono::steady_clock::now();
	std::chrono::steady_clock::time_point followUpAt;
	loop.execute( [&] {
		// Queued after the loop took this batch.
		loop.execute( [&] {
			followUpAt = std::chrono::steady_clock::now();
			loop.quit();
		} );
	} );
	loop.run();
	loop.setFramePump( {}, nullptr );
	const auto delay =
		std::chrono::duration_cast<std::chrono::milliseconds>( followUpAt - start ).count();
	EXPECT_LT( delay, 500 );
	EXPECT_EQ( 0, frames );
}

UTEST( SystemTray, loopWithABacklogKeepsTheHostedApplicationAwake ) {
	// A chain longer than the batches the loop runs before each hosted frame: work is still
	// queued when the frame starts, and its input frame consumes the wakes execute() sent.
	EE::UI::UIApplication::Settings settings(
		EE::System::Sys::getProcessPath() + ".." + EE::System::FileSystem::getOSSlash(), 1 );
	settings.idle.enabled = true;
	settings.idle.idleGrace = EE::System::Time::Zero;
	settings.idle.maxSleep = std::nullopt;
	EE::UI::UIApplication app(
		EE::Window::WindowSettings( 64, 64, "Tray backlog", EE::Window::WindowStyle::Hidden ),
		settings );
	ASSERT_TRUE( app.getUI() != nullptr );
	TrayLoop loop;
	// As UITrayPresenter pumps it: the hosted application sleeps by its idle settings.
	loop.setFramePump( [&] { app.runFrame( EE::UI::UIApplication::FrameWait::Idle ); },
					   [] { EE::Window::Input::tryWakeUpEventLoop(); } );
	std::mutex mutex;
	std::condition_variable changed;
	bool finished = false;
	// Ends an indefinite sleep, so a lost wake fails the timing check instead of hanging.
	std::thread watchdog( [&] {
		std::unique_lock<std::mutex> lock( mutex );
		if ( !changed.wait_for( lock, std::chrono::seconds( 3 ), [&] { return finished; } ) ) {
			loop.quit();
			EE::Window::Input::tryWakeUpEventLoop();
		}
	} );
	int remaining = 200;
	std::function<void()> step = [&] {
		if ( --remaining == 0 )
			loop.quit();
		else
			loop.execute( step );
	};
	const auto start = std::chrono::steady_clock::now();
	loop.execute( step );
	loop.run();
	const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
							 std::chrono::steady_clock::now() - start )
							 .count();
	{
		std::lock_guard<std::mutex> lock( mutex );
		finished = true;
	}
	changed.notify_all();
	watchdog.join();
	loop.setFramePump( {}, nullptr );
	EXPECT_EQ( 0, remaining );
	EXPECT_LT( elapsed, 500 );
}
#endif

UTEST( SystemTray, presenterHidesWhileDismissed ) {
	if ( !hasBackend( TrayBackend::XEmbed ) )
		UTEST_SKIP( "No XEmbed backend in this build" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon =
		TrayIcon::create( executor, { "org.eepp.reentrant", TrayBackendPreference::XEmbed } );
	icon->getMenu().addItem( "Open" );
	// Closing the menu hides the icon, from inside the host-loss status change.
	icon->setMenuPresenter( [&]( TrayIcon& target, std::optional<Math::Vector2i> position ) {
		if ( !position )
			target.hide();
	} );
	icon->show();
	auto* session = backend.current;
	session->status( TrayState::Registered );
	TrayEvent request;
	request.type = TrayEventType::ContextMenu;
	session->link->event( session->epoch, request );
	executor.drain();
	session->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	EXPECT_FALSE( icon->isVisibilityRequested() );
	EXPECT_TRUE( icon->getState() == TrayState::Hidden );
}

UTEST( SystemTray, standbyRetries ) {
	if ( !hasBackend( TrayBackend::StatusNotifierItem ) || !hasBackend( TrayBackend::XEmbed ) )
		UTEST_SKIP( "This build lacks a tray backend" );
	MockBackend backend;
	ManualExecutor executor;
	auto icon = TrayIcon::create( executor, { "org.eepp.standby.retries" } );
	icon->show();
	auto* sni = backend.current;
	sni->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	auto* xembed = backend.current;
	xembed->status( TrayState::Registered );
	executor.drain();
	ASSERT_EQ( 1u, backend.live.size() );
	ASSERT_TRUE( icon->getBackend() == TrayBackend::XEmbed );

	// The X11 tray goes away while the session bus is missing: the new StatusNotifierItem
	// standby keeps retrying, so it stays, and takes over once a bus and a host exist.
	xembed->status( TrayState::Unavailable, TrayErrorCode::NoHost );
	executor.drain();
	ASSERT_EQ( 2u, backend.live.size() );
	auto* retrying = backend.current;
	ASSERT_TRUE( retrying->type == TrayBackend::StatusNotifierItem );
	retrying->status( TrayState::Unavailable, TrayErrorCode::RuntimeUnavailable );
	executor.drain();
	ASSERT_EQ( 2u, backend.live.size() );
	retrying->status( TrayState::Registered );
	executor.drain();
	EXPECT_EQ( 1u, backend.live.size() );
	EXPECT_TRUE( icon->getState() == TrayState::Registered &&
				 icon->getBackend() == TrayBackend::StatusNotifierItem );
}
