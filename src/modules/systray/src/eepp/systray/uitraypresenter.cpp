#include <eepp/systray/uitraypresenter.hpp>

#include <chrono>
#include <cmath>
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uimenusubmenu.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/window/displaymanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/window.hpp>
#include <vector>

namespace EE::System::SystemTray {

using namespace EE::Math;
using namespace EE::UI;
using EE::Window::InputEvent;
using EE::Window::KEY_LEFT;
using EE::Window::WindowSettings;
using EE::Window::WindowStyle;
using NativeWindow = EE::Window::Window;

namespace {

using Clock = std::chrono::steady_clock;

/** Reopening the menu within this time after it closed on focus loss is the click on the tray
 * icon that took the focus: it toggles the menu closed instead. */
constexpr auto ReopenGuard = std::chrono::milliseconds( 400 );

/** How long the pointer rests on the icon before the tooltip shows. */
const Time ToolTipDelay = Milliseconds( 500 );

/** A reusable native window hosting one widget. */
struct Popup {
	NativeWindow* window{ nullptr };
	UISceneNode* ui{ nullptr };
};

/** The menu and tooltip windows of one icon. Menu levels are root first; the first open ones
 * show the menu, the rest wait hidden for reuse. */
class Presenter final : public std::enable_shared_from_this<Presenter> {
  public:
	explicit Presenter( UIApplication& app ) : mApp( &app ) {}

	explicit Presenter( TrayLoop& loop ) : mLoop( &loop ) {}

	~Presenter();

	void presentMenu( TrayIcon& icon, Vector2i position );

	/** The icon withdrew the registration the menu was opened for. */
	void dismissMenu() { close( 0 ); }

	void presentToolTip( TrayIcon& icon, std::optional<Vector2i> position );

  private:
	struct Level {
		Popup popup;
		UIPopUpMenu* menu{ nullptr };
		TrayMenuItemId parent{ TrayMenu::Root };
	};

	/** The application owning the windows, created on first use for a TrayLoop. */
	UIApplication* application();

	bool usable( const Popup& popup ) const;

	Popup create( Uint32 style );

	/** Creates the window of a menu level, if it does not exist yet. */
	bool prepare( size_t depth );

	void open( TrayMenuItemId parent, Rect anchor, bool cascade );

	void populate( UIPopUpMenu* popup, TrayMenuItemId parent, size_t depth );

	void openSubMenu( size_t depth, TrayMenuItemId id, UIMenuSubMenu* item );

	void close( size_t from );

	void focusLost( size_t depth );

	void showToolTip( Vector2i position );

	Vector2i place( Sizei size, Rect anchor, bool cascade ) const;

	Rect workArea( Vector2i point ) const;

	UIApplication* mApp{ nullptr };
	/** Set when the presenter hosts its own application in this loop. */
	TrayLoop* mLoop{ nullptr };
	std::unique_ptr<UIApplication> mOwnedApp;
	TrayIcon* mIcon{ nullptr };
	std::vector<Level> mLevels;
	size_t mOpen{ 0 };
	Clock::time_point mClosedOnFocusLoss{};
	Popup mToolTipPopup;
	UITooltip* mToolTip{ nullptr };
	Uint64 mToolTipRequest{ 0 };
};

Presenter::~Presenter() {
	if ( !mApp )
		return;
	close( 0 );
	for ( auto& level : mLevels ) {
		if ( usable( level.popup ) )
			mApp->closeWindow( level.popup.window );
	}
	if ( usable( mToolTipPopup ) )
		mApp->closeWindow( mToolTipPopup.window );
	if ( mOwnedApp ) {
		mLoop->setFramePump( {}, nullptr );
		mOwnedApp.reset();
	}
}

UIApplication* Presenter::application() {
	if ( mApp || !mLoop )
		return mApp;
	// The application changes the working directory to its resource path: keep the process'.
	const auto workingDirectory = FileSystem::getCurrentWorkingDirectory();
	mOwnedApp = std::make_unique<UIApplication>(
		WindowSettings( 1, 1, mIcon->getId(),
						WindowStyle::Borderless | WindowStyle::Utility | WindowStyle::Hidden ) );
	FileSystem::changeWorkingDirectory( workingDirectory );
	if ( !mOwnedApp->getWindow() ) {
		mOwnedApp.reset();
		mLoop = nullptr;
		return nullptr;
	}
	// Popup windows come and go; only the icon decides when the application ends.
	mOwnedApp->setQuitPolicy( UIApplication::QuitPolicy::Explicit );
	mApp = mOwnedApp.get();
	// Tray work wakes eepp (the interrupt below) when it arrives, so the hosted application may
	// sleep by its idle settings between frames.
	mLoop->setFramePump( [app = mApp] { app->runFrame( UIApplication::FrameWait::Idle ); },
						 [] { EE::Window::Input::tryWakeUpEventLoop(); } );
	return mApp;
}

bool Presenter::usable( const Popup& popup ) const {
	// The application may have closed it, such as while quitting.
	return popup.window && mApp && mApp->getUI( popup.window ) == popup.ui;
}

Popup Presenter::create( Uint32 style ) {
	auto* app = application();
	if ( !app )
		return {};
	WindowSettings settings( 1, 1, mIcon->getId(),
							 WindowStyle::Borderless | WindowStyle::Utility | WindowStyle::Hidden |
								 style );
	if ( const auto* primary = app->getWindow() )
		settings.Icon = primary->getWindowInfo()->WindowConfig.Icon;
	UISceneNode* ui = app->createWindow( settings );
	return ui ? Popup{ ui->getWindow(), ui } : Popup{};
}

void Presenter::presentMenu( TrayIcon& icon, Vector2i position ) {
	const bool wasOpen = mOpen > 0;
	close( 0 );
	if ( wasOpen || Clock::now() - mClosedOnFocusLoss < ReopenGuard )
		return;
	mIcon = &icon;
	open( TrayMenu::Root, Rect( position.x, position.y, position.x, position.y ), false );
}

bool Presenter::prepare( size_t depth ) {
	if ( depth >= mLevels.size() )
		mLevels.resize( depth + 1 );
	auto& level = mLevels[depth];
	if ( usable( level.popup ) )
		return true;
	level.popup = create( 0 );
	if ( !level.popup.window )
		return false;
	level.popup.window->getInput()->pushCallback(
		[weak = weak_from_this(), depth]( InputEvent* event ) {
			if ( event->Type == InputEvent::Window &&
				 event->window.type == InputEvent::WindowKeyboardFocusLost ) {
				if ( auto self = weak.lock() )
					self->focusLost( depth );
			}
		} );
	return true;
}

void Presenter::open( TrayMenuItemId parent, Rect anchor, bool cascade ) {
	const size_t depth = mOpen;
	if ( !prepare( depth ) )
		return;
	auto& level = mLevels[depth];
	level.parent = parent;
	++mOpen;

	auto context = level.popup.ui->makeCurrent();
	UIPopUpMenu* popup = UIPopUpMenu::New();
	level.menu = popup;
	populate( popup, parent, depth );
	popup->reloadStyle( true, true );
	popup->setPixelsPosition( { 0, 0 } );

	// Events of a menu this level no longer shows are ignored. A selection is still this menu's
	// after the level closed: activating an item hides its menu before it reports the click.
	auto owner = [weak = weak_from_this(), depth, popup]() -> std::shared_ptr<Presenter> {
		auto self = weak.lock();
		return self && self->mLevels[depth].menu == popup ? self : nullptr;
	};
	auto current = [owner, depth]() -> std::shared_ptr<Presenter> {
		auto self = owner();
		return self && depth < self->mOpen ? self : nullptr;
	};
	popup->on( Event::OnItemClicked, [owner]( const Event* event ) {
		auto* item = event->getNode()->asType<UIMenuItem>();
		auto self = owner();
		if ( !self || item->isType( UI_TYPE_MENUSUBMENU ) )
			return;
		const auto id = static_cast<TrayMenuItemId>( item->getData() );
		auto* icon = self->mIcon;
		self->close( 0 );
		if ( self->mOwnedApp ) {
			// The selection can destroy the icon, this presenter and the application drawing
			// this frame: run it outside the frame.
			self->mLoop->execute( [weak = std::weak_ptr<Presenter>( self ), id] {
				if ( auto presenter = weak.lock() )
					presenter->mIcon->selectMenuItem( id );
			} );
			return;
		}
		// The selection can destroy the icon and this presenter; self keeps it alive until here.
		icon->selectMenuItem( id );
	} );
	popup->on( Event::OnMenuHide, [current, depth]( const Event* ) {
		if ( auto self = current() ) {
			self->close( depth );
			if ( depth > 0 )
				self->mLevels[depth - 1].popup.window->raise();
		}
	} );
	if ( depth > 0 ) {
		// Left closes a submenu, as in a menu with nested submenus.
		popup->on( Event::KeyDown, [current, depth]( const Event* event ) {
			if ( event->asKeyEvent()->getKeyCode() != KEY_LEFT )
				return;
			if ( auto self = current() ) {
				self->close( depth );
				self->mLevels[depth - 1].popup.window->raise();
			}
		} );
	}

	auto* window = level.popup.window;
	const Float scale = window->getScale() > 0 ? window->getScale() : 1.f;
	const Sizei size( std::ceil( popup->getPixelsSize().getWidth() / scale ),
					  std::ceil( popup->getPixelsSize().getHeight() / scale ) );
	window->setSize( size.getWidth(), size.getHeight() );
	const auto origin = place( size, anchor, cascade );
	window->setPosition( origin.x, origin.y );
	window->show();
	// Window managers may place a window when it maps: move it once it is shown, too.
	window->setPosition( origin.x, origin.y );
	window->raise();
	popup->show();
}

void Presenter::populate( UIPopUpMenu* popup, TrayMenuItemId parent, size_t depth ) {
	const auto& menu = mIcon->getMenu();
	for ( const auto id : menu.getChildren( parent ) ) {
		if ( !menu.isItemVisible( id ) )
			continue;
		const String label( menu.getItemText( id ) );
		UIMenuItem* item = nullptr;
		switch ( menu.getItemType( id ) ) {
			case TrayMenuItemType::Separator:
				popup->addSeparator();
				continue;
			case TrayMenuItemType::CheckBox:
				item = popup->addCheckBox( label, menu.isItemChecked( id ) );
				break;
			case TrayMenuItemType::Radio:
				item = popup->addRadioButton( label, menu.isItemChecked( id ) );
				break;
			case TrayMenuItemType::SubMenu: {
				// No attached submenu: showing it only announces OnMenuShow, and the submenu
				// opens in a window of its own.
				auto* submenu = popup->addSubMenu( label );
				submenu->on( Event::OnMenuShow, [weak = weak_from_this(), depth, id, submenu,
												 popup]( const Event* ) {
					auto self = weak.lock();
					if ( self && depth < self->mOpen && self->mLevels[depth].menu == popup )
						self->openSubMenu( depth, id, submenu );
				} );
				item = submenu;
				break;
			}
			case TrayMenuItemType::Action:
				item = popup->add( label );
				break;
		}
		item->setData( id );
		item->setEnabled( menu.isItemEnabled( id ) );
	}
}

void Presenter::openSubMenu( size_t depth, TrayMenuItemId id, UIMenuSubMenu* item ) {
	if ( depth + 1 < mOpen && mLevels[depth + 1].parent == id )
		return;
	close( depth + 1 );
	// The submenu's anchor: this menu's window horizontally, the item vertically.
	auto* window = mLevels[depth].popup.window;
	const Float scale = window->getScale() > 0 ? window->getScale() : 1.f;
	Vector2f position = item->getPixelsPosition();
	item->getParent()->nodeToWorldTranslation( position );
	const auto origin = window->getPosition();
	const auto size = window->getSizeInScreenCoordinates();
	const int top = origin.y + static_cast<int>( position.y / scale );
	const int bottom = top + static_cast<int>( item->getPixelsSize().getHeight() / scale );
	open( id, Rect( origin.x, top, origin.x + size.getWidth(), bottom ), true );
}

void Presenter::close( size_t from ) {
	while ( mOpen > from ) {
		// Decremented first: closing the widget reports a hide that must not close more levels.
		// The menu stays recorded until the level opens again, for its pending selection.
		auto& level = mLevels[--mOpen];
		auto* menu = level.menu;
		if ( !usable( level.popup ) )
			continue;
		if ( menu )
			menu->close();
		level.popup.window->hide();
	}
}

void Presenter::focusLost( size_t depth ) {
	if ( depth >= mOpen )
		return;
	// Focus moving to another level of this menu arrives as a loss first: check once settled.
	mLevels[depth].popup.ui->runOnMainThread(
		[weak = weak_from_this()] {
			auto self = weak.lock();
			if ( !self || self->mOpen == 0 )
				return;
			for ( size_t i = 0; i < self->mOpen; ++i ) {
				if ( self->mLevels[i].popup.window->hasInputFocus() )
					return;
			}
			self->mClosedOnFocusLoss = Clock::now();
			self->close( 0 );
		},
		Milliseconds( 100 ) );
}

void Presenter::presentToolTip( TrayIcon& icon, std::optional<Vector2i> position ) {
	mIcon = &icon;
	const auto request = ++mToolTipRequest;
	if ( !position || mOpen > 0 ) {
		if ( mToolTip && usable( mToolTipPopup ) ) {
			mToolTip->hide();
			mToolTipPopup.window->hide();
		}
		return;
	}
	// A right click often follows: create the menu's window now, not when it is requested.
	if ( icon.getMenu().getItemCount() )
		prepare( 0 );
	if ( !usable( mToolTipPopup ) ) {
		// Created while the pointer rests, so the window is ready when the delay ends.
		mToolTipPopup = create( WindowStyle::NoFocus );
		if ( !mToolTipPopup.window )
			return;
		auto context = mToolTipPopup.ui->makeCurrent();
		mToolTip = UITooltip::New();
		mToolTip->setPixelsPosition( { 0, 0 } );
	}
	mToolTipPopup.ui->runOnMainThread(
		[weak = weak_from_this(), request, at = *position] {
			auto self = weak.lock();
			if ( self && self->mToolTipRequest == request && self->mOpen == 0 )
				self->showToolTip( at );
		},
		ToolTipDelay );
}

void Presenter::showToolTip( Vector2i position ) {
	const auto& text = mIcon->getToolTip().empty() ? mIcon->getTitle() : mIcon->getToolTip();
	if ( text.empty() || !usable( mToolTipPopup ) )
		return;
	auto context = mToolTipPopup.ui->makeCurrent();
	mToolTip->setText( String( text ) );
	mToolTip->reloadStyle( true, true );
	auto* window = mToolTipPopup.window;
	const Float scale = window->getScale() > 0 ? window->getScale() : 1.f;
	const Sizei size( std::ceil( mToolTip->getPixelsSize().getWidth() / scale ),
					  std::ceil( mToolTip->getPixelsSize().getHeight() / scale ) );
	window->setSize( size.getWidth(), size.getHeight() );
	// Below the pointer, or above it on a bottom panel, horizontally centered on it.
	constexpr int gap = 20;
	const Rect anchor( position.x - size.getWidth() / 2, position.y - gap,
					   position.x - size.getWidth() / 2, position.y + gap );
	const Rect area = workArea( position );
	int x = anchor.Left;
	int y = anchor.Bottom + size.getHeight() <= area.Bottom ? anchor.Bottom
															: anchor.Top - size.getHeight();
	x = eemax( area.Left, eemin( x, area.Right - size.getWidth() ) );
	y = eemax( area.Top, eemin( y, area.Bottom - size.getHeight() ) );
	window->setPosition( x, y );
	// Shown without raise(): raising asks the window manager for the focus.
	window->show();
	window->setPosition( x, y );
	mToolTip->show();
}

Vector2i Presenter::place( Sizei size, Rect anchor, bool cascade ) const {
	// A root menu opens at the pointer; a submenu next to its parent menu, on the side with room.
	const Rect area = workArea( { anchor.Left, anchor.Top } );
	int x = cascade ? anchor.Right : anchor.Left;
	int y = anchor.Top;
	if ( x + size.getWidth() > area.Right )
		x = cascade ? anchor.Left - size.getWidth() : area.Right - size.getWidth();
	if ( y + size.getHeight() > area.Bottom )
		y = ( cascade ? anchor.Bottom : anchor.Top ) - size.getHeight();
	// Keep the whole menu in the area, also when the pointer is on a panel outside it.
	x = eemax( area.Left, eemin( x, area.Right - size.getWidth() ) );
	y = eemax( area.Top, eemin( y, area.Bottom - size.getHeight() ) );
	return { x, y };
}

Rect Presenter::workArea( Vector2i point ) const {
	// The usable area of the pointer's display: popups stay clear of panels, so a menu opened
	// from a bottom panel ends at its top edge.
	auto* displays = EE::Window::Engine::instance()->getDisplayManager();
	const int count = displays ? displays->getDisplayCount() : 0;
	for ( int i = 0; i < count; ++i ) {
		auto* display = displays->getDisplayIndex( i );
		const Rect bounds = display->getBounds();
		if ( point.x >= bounds.Left && point.x < bounds.Right && point.y >= bounds.Top &&
			 point.y < bounds.Bottom )
			return display->getUsableBounds();
	}
	return count > 0 ? displays->getDisplayIndex( 0 )->getUsableBounds()
					 : Rect( 0, 0, 1 << 15, 1 << 15 );
}

} // namespace

namespace {

void installPresenter( TrayIcon& icon, std::shared_ptr<Presenter> presenter ) {
	icon.setMenuPresenter( [presenter]( TrayIcon& target, std::optional<Vector2i> position ) {
		if ( !position ) {
			presenter->dismissMenu();
			return;
		}
		presenter->presentToolTip( target, std::nullopt );
		presenter->presentMenu( target, *position );
	} );
	icon.setToolTipPresenter( [presenter]( TrayIcon& target, std::optional<Vector2i> position ) {
		presenter->presentToolTip( target, position );
	} );
}

} // namespace

void UITrayPresenter::install( TrayIcon& icon, UIApplication& app ) {
	installPresenter( icon, std::make_shared<Presenter>( app ) );
}

void UITrayPresenter::install( TrayIcon& icon, TrayLoop& loop ) {
	installPresenter( icon, std::make_shared<Presenter>( loop ) );
}

} // namespace EE::System::SystemTray
