#include "utest.h"

#include <eepp/graphics/ninepatch.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uimenu.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uipopup.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiradiobutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uitextview.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::Graphics;
using namespace EE::UI;
using namespace EE::Window;

UTEST( UIPushButton, PaddingSetByAStyleLaysOutLikeEachSideOnItsOwn ) {
	UIApplication app(
		WindowSettings( 640, 240, "eepp - Button Padding Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* ui = app.getUI();
	const auto create = [ui]( const std::string& id ) {
		auto* button = UIPushButton::New();
		button->setParent( ui->getRoot() );
		button->setId( id );
		button->setText( "Button" );
		button->setIcon( DrawablePtr( RectangleDrawable::New( {}, Sizef( 12, 12 ) ) ) );
		return button;
	};
	auto* styled = create( "styled" );
	auto* direct = create( "direct" );
	ui->flushDirtyStyleAndLayout();
	const auto expectSame = [&] {
		EXPECT_EQ( direct->getPixelsSize().getWidth(), styled->getPixelsSize().getWidth() );
		EXPECT_EQ( direct->getPixelsSize().getHeight(), styled->getPixelsSize().getHeight() );
		EXPECT_TRUE( direct->getTextView()->getPixelsPosition() ==
					 styled->getTextView()->getPixelsPosition() );
		EXPECT_TRUE( direct->getIcon()->getPixelsPosition() ==
					 styled->getIcon()->getPixelsPosition() );
	};

	// It replaces the theme, whose padding goes from both.
	ui->setStyleSheet( "#styled { padding: 17dp 43dp 23dp 31dp; }" );
	ui->flushDirtyStyleAndLayout();

	// Outside of a style each side applies at once, with no update of the scene.
	direct->setPaddingLeft( 31 );
	direct->setPaddingTop( 17 );
	direct->setPaddingRight( 43 );
	direct->setPaddingBottom( 23 );
	EXPECT_GT( direct->getPixelsSize().getWidth(), 31.f + 43.f );
	EXPECT_GT( direct->getPixelsSize().getHeight(), 17.f + 23.f );

	expectSame();

	// With a fixed size only the contents move.
	for ( auto* button : { styled, direct } ) {
		button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		button->setPixelsSize( 200, 90 );
	}
	ui->setStyleSheet( "#styled { padding: 2dp 60dp 40dp 5dp; }" );
	ui->flushDirtyStyleAndLayout();
	direct->setPaddingLeft( 5 );
	direct->setPaddingTop( 2 );
	direct->setPaddingRight( 60 );
	direct->setPaddingBottom( 40 );
	expectSame();
	EXPECT_EQ( 200.f, styled->getPixelsSize().getWidth() );
}

UTEST( UIPushButton, TintWaitsForAnIcon ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Deferred Button Icon Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* ui = app.getUI();
	auto* button = UIPushButton::New();
	button->setParent( ui->getRoot() );
	button->setText( "Button" );
	ui->flushDirtyStyleAndLayout();
	EXPECT_FALSE( button->hasIcon() );
	EXPECT_EQ( button->getTextView()->getNextNode(), nullptr );

	ui->setStyleSheet( "pushbutton { tint: #123456; } "
					   "pushbutton:pressed { tint: #654321; } "
					   "pushbutton:disabled > pushbutton::icon { tint: #987654; }" );
	ui->flushDirtyStyleAndLayout();
	EXPECT_FALSE( button->hasIcon() );
	EXPECT_TRUE( static_cast<UIWidget*>( button )->getPropertyString( "tint" ) ==
				 Color( 0x12, 0x34, 0x56 ).toHexString() );

	button->pushState( UIState::StatePressed );
	ui->flushDirtyStyleAndLayout();
	EXPECT_FALSE( button->hasIcon() );
	button->setIcon( DrawablePtr( RectangleDrawable::New( {}, Sizef( 12, 12 ) ) ) );
	ui->flushDirtyStyleAndLayout();
	ASSERT_TRUE( button->hasIcon() );
	EXPECT_TRUE( button->getIcon()->getColor() == Color( 0x65, 0x43, 0x21 ) );

	button->popState( UIState::StatePressed );
	ui->flushDirtyStyleAndLayout();
	EXPECT_TRUE( button->getIcon()->getColor() == Color( 0x12, 0x34, 0x56 ) );
	button->setEnabled( false );
	ui->flushDirtyStyleAndLayout();
	EXPECT_TRUE( button->getIcon()->getColor() == Color( 0x98, 0x76, 0x54 ) );

	// The rules of an icon added in a state win over the tint of the button, which returns after
	// it.
	auto* disabled = UIPushButton::New();
	disabled->setParent( ui->getRoot() );
	disabled->setText( "Disabled" );
	disabled->setEnabled( false );
	ui->flushDirtyStyleAndLayout();
	ASSERT_FALSE( disabled->hasIcon() );
	disabled->setIcon( DrawablePtr( RectangleDrawable::New( {}, Sizef( 12, 12 ) ) ) );
	ui->flushDirtyStyleAndLayout();
	EXPECT_TRUE( disabled->getIcon()->getColor() == Color( 0x98, 0x76, 0x54 ) );
	disabled->setEnabled( true );
	ui->flushDirtyStyleAndLayout();
	EXPECT_TRUE( disabled->getIcon()->getColor() == Color( 0x12, 0x34, 0x56 ) );
}

UTEST( UIMenu, ContextMenuReservesAnIconSlotForTextOnlyRows ) {
	UIApplication app(
		WindowSettings( 640, 480, "eepp - Context Menu Icon Slot Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* ui = app.getUI();
	auto* popup = UIPopUpMenu::New();
	popup->setParent( ui->getRoot() );
	popup->setIconMinimumSize( { 16, 16 } );
	auto* plain = popup->add( "Item", {}, "Ctrl+P" );
	auto* illustrated = popup->add(
		"Item", DrawablePtr( RectangleDrawable::New( {}, Sizef( 16, 16 ) ) ), "Ctrl+P" );
	ASSERT_TRUE( plain->hasIcon() );
	ASSERT_TRUE( illustrated->hasIcon() );
	popup->showAtScreenPosition( { 40, 40 } );

	for ( const auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
		popup->setDirection( direction );
		ui->flushDirtyStyleAndLayout();
		EXPECT_EQ( plain->getIcon()->getPixelsSize().getWidth(),
				   illustrated->getIcon()->getPixelsSize().getWidth() );
		EXPECT_EQ( plain->getTextView()->getPixelsPosition().x,
				   illustrated->getTextView()->getPixelsPosition().x );
		EXPECT_EQ( plain->getShortcutView()->getPixelsPosition().x,
				   illustrated->getShortcutView()->getPixelsPosition().x );
	}
}

UTEST( UIMenu, SemanticActivationLifecycleAndRoles ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - UIMenu Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UIMenu* menu = UIMenu::New();
	menu->setParent( app.getUI() );

	int clicked = 0;
	int shown = 0;
	int hidden = 0;
	menu->on( Event::OnItemClicked, [&clicked]( const Event* ) { ++clicked; } );
	menu->on( Event::OnMenuShow, [&shown]( const Event* ) { ++shown; } );
	menu->on( Event::OnMenuHide, [&hidden]( const Event* ) { ++hidden; } );

	UIMenuItem* item = menu->add( "Item" );
	EXPECT_EQ( item->getMenuRole(), MenuRole::NoRole );
	EXPECT_EQ( item->setMenuRole( MenuRole::About ), item );
	EXPECT_EQ( item->getMenuRole(), MenuRole::About );
	item->activate();
	EXPECT_EQ( clicked, 1 );
	item->setEnabled( false );
	item->activate();
	EXPECT_EQ( clicked, 1 );
	item->setEnabled( true );

	menu->show();
	item->setOnShouldCloseCb( []( UIMenuItem* ) { return false; } );
	item->activate();
	EXPECT_TRUE( menu->isVisible() );
	EXPECT_EQ( clicked, 2 );
	item->setOnShouldCloseCb( {} );
	menu->hide();

	UIMenuCheckBox* checkBox = menu->addCheckBox( "Check" );
	EXPECT_FALSE( checkBox->isActive() );
	checkBox->activate();
	EXPECT_TRUE( checkBox->isActive() );
	checkBox->activate();
	EXPECT_FALSE( checkBox->isActive() );
	EXPECT_EQ( clicked, 4 );

	UIMenuRadioButton* radioA = menu->addRadioButton( "A", true );
	UIMenuRadioButton* radioB = menu->addRadioButton( "B" );
	radioB->activate();
	EXPECT_FALSE( radioA->isActive() );
	EXPECT_TRUE( radioB->isActive() );
	radioB->activate();
	EXPECT_TRUE( radioB->isActive() );
	EXPECT_EQ( clicked, 6 );

	menu->notifyMenuWillShow();
	menu->notifyMenuDidHide();
	EXPECT_EQ( shown, 2 );
	EXPECT_EQ( hidden, 3 );

	EXPECT_EQ( menu->getMenuBarRole(), MenuBarRole::Normal );
	EXPECT_EQ( menu->setMenuBarRole( MenuBarRole::Help ), menu );
	EXPECT_EQ( menu->getMenuBarRole(), MenuBarRole::Help );

	UIPopUpMenu* childMenu = UIPopUpMenu::New();
	childMenu->setParent( app.getUI() );
	UIMenuSubMenu* subMenu = menu->addSubMenu( "Submenu", {}, childMenu );
	int subMenuShowStep = 0;
	subMenu->on( Event::OnMenuShow, [&subMenuShowStep]( const Event* ) {
		subMenuShowStep = 0 == subMenuShowStep ? 1 : -1;
	} );
	childMenu->on( Event::OnMenuShow, [&subMenuShowStep]( const Event* ) {
		subMenuShowStep = 1 == subMenuShowStep ? 2 : -1;
	} );
	subMenu->showSubMenu();
	EXPECT_EQ( subMenuShowStep, 2 );
}

UTEST( UIMenu, ClosingPopupAlsoReleasesSeparatelyParentedSubmenus ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Popup Lifetime Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* root = UIPopUpMenu::New();
	auto* child = UIPopUpMenu::New();
	auto* grandchild = UIPopUpMenu::New();
	// Popup submenus share the scene parent rather than belonging to the owner item's tree.
	for ( auto* popup : { root, child, grandchild } )
		popup->setParent( app.getUI()->getRoot() );
	root->addSubMenu( "Child", {}, child );
	child->addSubMenu( "Grandchild", {}, grandchild );
	root->addSubMenu( "Unassigned", {}, nullptr );
	int closed = 0;
	for ( auto* popup : { root, child, grandchild } )
		popup->on( Event::OnClose, [&closed]( const Event* ) { ++closed; } );
	root->close();
	EXPECT_TRUE( child->isClosing() );
	EXPECT_TRUE( grandchild->isClosing() );
	app.getUI()->update( Milliseconds( 16 ) );
	EXPECT_EQ( 3, closed );
}

UTEST( UIMenu, SubmenuItemWithoutSubmenuOnlyAnnouncesIt ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Detached Submenu Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* popup = UIPopUpMenu::New();
	popup->setParent( app.getUI()->getRoot() );
	// An owner can present the submenu elsewhere, such as in a window of its own.
	auto* detached = popup->addSubMenu( "Detached", {}, nullptr );
	int requests = 0;
	detached->on( Event::OnMenuShow, [&requests]( const Event* ) { ++requests; } );
	popup->show();
	auto press = [popup]( Keycode key, Scancode scancode ) {
		popup->forceKeyDown( KeyEvent( popup, Event::KeyDown, key, scancode, 0, KEYMOD_NONE ) );
	};
	press( KEY_DOWN, SCANCODE_DOWN );
	press( KEY_RIGHT, SCANCODE_RIGHT );
	EXPECT_EQ( 1, requests );
	detached->showSubMenu();
	EXPECT_EQ( 2, requests );
	EXPECT_TRUE( detached->getSubMenu() == nullptr && popup->isVisible() );
}

UTEST( UIMenu, KeyboardNavigationSkipsUnselectableItems ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Menu Keyboard Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* popup = UIPopUpMenu::New();
	popup->setParent( app.getUI()->getRoot() );
	auto* disabled = popup->add( "Disabled" );
	disabled->setEnabled( false );
	auto* first = popup->add( "First" );
	popup->addSeparator();
	auto* hidden = popup->add( "Hidden" );
	hidden->setVisible( false );
	auto* last = popup->add( "Last" );
	popup->show();
	auto press = [popup]( Keycode key, Scancode scancode ) {
		popup->forceKeyDown( KeyEvent( popup, Event::KeyDown, key, scancode, 0, KEYMOD_NONE ) );
	};
	press( KEY_DOWN, SCANCODE_DOWN );
	EXPECT_TRUE( popup->getItemSelected() == first );
	press( KEY_DOWN, SCANCODE_DOWN );
	EXPECT_TRUE( popup->getItemSelected() == last );
	press( KEY_DOWN, SCANCODE_DOWN );
	EXPECT_TRUE( popup->getItemSelected() == first );
	press( KEY_UP, SCANCODE_UP );
	EXPECT_TRUE( popup->getItemSelected() == last );
}

UTEST( UIMenu, SubmenuOpenedWithTheKeyboardStaysOpen ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Keyboard Submenu Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* popup = UIPopUpMenu::New();
	popup->setParent( app.getUI()->getRoot() );
	auto* subMenu = UIPopUpMenu::New();
	auto* disabled = subMenu->add( "Disabled" );
	disabled->setEnabled( false );
	auto* first = subMenu->add( "First" );
	popup->addSubMenu( "Submenu", {}, subMenu );
	popup->show();
	auto press = []( UIMenu* menu, Keycode key, Scancode scancode ) {
		menu->forceKeyDown( KeyEvent( menu, Event::KeyDown, key, scancode, 0, KEYMOD_NONE ) );
	};
	for ( auto [key, scancode] : { std::make_pair( KEY_RIGHT, SCANCODE_RIGHT ),
								   std::make_pair( KEY_RETURN, SCANCODE_RETURN ) } ) {
		press( popup, KEY_DOWN, SCANCODE_DOWN );
		press( popup, key, scancode );
		ASSERT_TRUE( subMenu->isVisible() );
		EXPECT_TRUE( subMenu->getItemSelected() == first );
		// It used to be hidden after a second without the mouse over it.
		Sys::sleep( Milliseconds( 1100 ) );
		app.getUI()->update( Milliseconds( 16 ) );
		EXPECT_TRUE( subMenu->isVisible() );
		press( subMenu, KEY_LEFT, SCANCODE_LEFT );
		for ( int i = 0; i < 10 && subMenu->isVisible(); ++i )
			app.getUI()->update( Seconds( 1 ) );
		ASSERT_FALSE( subMenu->isVisible() );
	}
}

UTEST( UIMenu, ClosingASubmenuWithTheKeyboardKeepsItsParentSelected ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Keyboard Submenu Back Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* popup = UIPopUpMenu::New();
	popup->setParent( app.getUI()->getRoot() );
	auto* child = UIPopUpMenu::New();
	auto* grandchild = UIPopUpMenu::New();
	grandchild->add( "Item" );
	child->add( "First" );
	auto* childItem = child->addSubMenu( "Grandchild", {}, grandchild );
	auto* popupItem = popup->addSubMenu( "Child", {}, child );
	popup->show();
	auto press = []( UIMenu* menu, Keycode key, Scancode scancode ) {
		menu->forceKeyDown( KeyEvent( menu, Event::KeyDown, key, scancode, 0, KEYMOD_NONE ) );
	};
	auto waitUntilHidden = [&app]( UIMenu* menu ) {
		for ( int i = 0; i < 10 && menu->isVisible(); ++i )
			app.getUI()->update( Seconds( 1 ) );
		return !menu->isVisible();
	};
	press( popup, KEY_DOWN, SCANCODE_DOWN );
	press( popup, KEY_RIGHT, SCANCODE_RIGHT );
	press( child, KEY_DOWN, SCANCODE_DOWN );
	for ( auto [key, scancode] : { std::make_pair( KEY_LEFT, SCANCODE_LEFT ),
								   std::make_pair( KEY_ESCAPE, SCANCODE_ESCAPE ) } ) {
		press( child, KEY_RIGHT, SCANCODE_RIGHT );
		ASSERT_TRUE( grandchild->isVisible() );
		press( grandchild, key, scancode );
		ASSERT_TRUE( waitUntilHidden( grandchild ) );
		EXPECT_TRUE( child->getItemSelected() == childItem );
		Sys::sleep( Milliseconds( 1100 ) );
		app.getUI()->update( Milliseconds( 16 ) );
		ASSERT_TRUE( child->isVisible() );
	}
	press( child, KEY_LEFT, SCANCODE_LEFT );
	ASSERT_TRUE( waitUntilHidden( child ) );
	EXPECT_TRUE( popup->getItemSelected() == popupItem );
	EXPECT_TRUE( popup->isVisible() );
}

UTEST( UIMenu, NestedMenuBarAndSubmenuAtHighDensity ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Menu DPI Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	const Float previousDensity = PixelDensity::getPixelDensity();
	PixelDensity::setPixelDensity( 2.f );
	auto* container = UIWidget::New();
	container->setParent( app.getUI() );
	container->setPosition( 30, 40 );
	auto* bar = UIMenuBar::New();
	bar->setParent( container );
	bar->setPosition( 10, 15 );
	bar->setSize( 300, 24 );
	auto* popup = UIPopUpMenu::New();
	popup->add( "Item" );
	bar->addMenuButton( "File", popup );
	auto* button = bar->getButton( 0 );
	Vector2f expected( 0, button->getSize().getHeight() );
	button->nodeToWorld( expected );
	bar->showMenu( 0 );
	Vector2f actual( 0, 0 );
	popup->nodeToWorld( actual );
	EXPECT_EQ( actual.x, expected.x );
	EXPECT_EQ( actual.y, expected.y );
	popup->setPadding( Rectf( 0, 0, 3, 0 ) );
	auto* child = UIPopUpMenu::New();
	child->add( "Child" );
	auto* item = popup->addSubMenu( "Submenu", {}, child );
	// The placement policy aligns the submenu to the parent menu's right edge.
	Vector2f subExpected( popup->getSize().getWidth(), 0 );
	popup->nodeToWorld( subExpected );
	item->showSubMenu();
	Vector2f subActual( 0, 0 );
	child->nodeToWorld( subActual );
	EXPECT_EQ( subActual.x, subExpected.x );
	PixelDensity::setPixelDensity( previousDensity );
}

UTEST( UIMenu, SharedPopupPlacementAtSceneEdges ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Popup Placement Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* anchor = UIWidget::New();
	anchor->setParent( app.getUI()->getRoot() );
	anchor->setPixelsSize( 40, 20 );
	anchor->setPixelsPosition( 100, 100 );
	auto* popup = UIWidget::New();
	popup->setParent( app.getUI()->getRoot() );
	popup->setPixelsSize( 100, 80 );
	Vector2f position( 100, 100 );
	UIMenu::findBestMenuPos( position, popup, nullptr, nullptr, anchor );
	EXPECT_TRUE( position == Vector2f( 100, 120 ) );
	UIPopUp::align( anchor, popup );
	EXPECT_TRUE( popup->getScreenPos() == position );

	anchor->setPixelsPosition( 280, 100 );
	position = anchor->getScreenPos();
	UIMenu::findBestMenuPos( position, popup, nullptr, nullptr, anchor );
	EXPECT_TRUE( position == Vector2f( 220, 120 ) );

	anchor->setPixelsPosition( 100, 220 );
	position = Vector2f( 100, 220 );
	UIMenu::findBestMenuPos( position, popup, nullptr, nullptr, anchor );
	EXPECT_TRUE( position == Vector2f( 100, 140 ) );
	UIPopUp::align( anchor, popup );
	EXPECT_TRUE( popup->getScreenPos() == position );

	popup->setPixelsSize( 100, 140 );
	anchor->setPixelsPosition( 100, 90 );
	position = Vector2f( 100, 90 );
	UIMenu::findBestMenuPos( position, popup, nullptr, nullptr, anchor );
	EXPECT_TRUE( position == Vector2f( 140, 90 ) );
	// Field popups retain vertical attachment instead of moving beside the field.
	UIPopUp::align( anchor, popup );
	EXPECT_TRUE( popup->getScreenPos() == Vector2f( 100, 100 ) );
	anchor->setPixelsPosition( 280, 90 );
	position = Vector2f( 280, 90 );
	UIMenu::findBestMenuPos( position, popup, nullptr, nullptr, anchor );
	EXPECT_TRUE( position == Vector2f( 180, 90 ) );
	UIPopUp::align( anchor, popup );
	EXPECT_TRUE( popup->getScreenPos() == Vector2f( 220, 100 ) );

	popup->setPixelsSize( 100, 80 );
	position = Vector2f( 300, 230 );
	UIMenu::findBestMenuPos( position, popup );
	EXPECT_TRUE( position == Vector2f( 200, 150 ) );
	position = Vector2f( 300, 10 );
	UIMenu::findBestMenuPos( position, popup );
	EXPECT_TRUE( position == Vector2f( 200, 10 ) );
	popup->setPixelsSize( 400, 300 );
	position = Vector2f( 300, 230 );
	UIMenu::findBestMenuPos( position, popup );
	EXPECT_TRUE( position == Vector2f::Zero );
}

UTEST( UIMenu, SharedPopupPlacementUsesWorldPixelsAtHighDensity ) {
	UIApplication app(
		WindowSettings( 640, 480, "eepp - Popup World Coordinates Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	const Float previousDensity = PixelDensity::getPixelDensity();
	PixelDensity::setPixelDensity( 2.f );
	app.getUI()->setPosition( 30, 40 );
	auto* container = UIWidget::New();
	container->setParent( app.getUI()->getRoot() );
	container->setPosition( 20, 30 );
	auto* anchor = UIWidget::New();
	anchor->setParent( container );
	anchor->setPosition( 10, 15 );
	anchor->setSize( 50, 20 );
	auto* popup = UIWidget::New();
	popup->setParent( app.getUI()->getRoot() );
	popup->setSize( 80, 60 );
	const Rectf field( anchor->getScreenRect() );
	Vector2f position( field.Left, field.Top );
	UIMenu::findBestMenuPos( position, popup, nullptr, nullptr, anchor );
	EXPECT_TRUE( position == Vector2f( field.Left, field.Bottom ) );
	UIPopUp::align( anchor, popup, true );
	EXPECT_TRUE( popup->getScreenPos() == position );
	UIPopUp::align( anchor, popup, true, true );
	EXPECT_TRUE(
		popup->getScreenPos() ==
		Vector2f( field.Left + ( field.getWidth() - popup->getPixelsSize().getWidth() ) / 2,
				  field.Bottom ) );
	popup->setPixelsSize( 800, 600 );
	position = Vector2f( -100, -100 );
	UIMenu::findBestMenuPos( position, popup );
	EXPECT_TRUE( position == app.getUI()->getWorldBounds().getPosition() );
	PixelDensity::setPixelDensity( previousDensity );
}

UTEST( UIMenu, CursorPopupFitsAfterDeferredStyling ) {
	UIApplication app(
		WindowSettings( 640, 480, "eepp - Styled Popup Placement Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	const Float previousDensity = PixelDensity::getPixelDensity();
	for ( const Float density : { 1.f, 2.f } ) {
		PixelDensity::setPixelDensity( density );
		app.getUI()->setStyleSheet( "popupmenu { padding: 4dp; } "
									"popupmenu menu::item { min-height: 50dp; padding: 8dp; }" );
		auto* popup = UIPopUpMenu::New();
		popup->setParent( app.getUI()->getRoot() );
		for ( int i = 0; i < 3; ++i )
			popup->add( "Item" );
		const Rectf bounds( app.getUI()->getVisibleWorldBounds() );
		popup->showAtScreenPosition( { bounds.Right - 10, bounds.Bottom - 10 } );
		app.getUI()->updateDirtyStyles();
		app.getUI()->updateDirtyStyleStates();
		app.getUI()->updateDirtyLayouts();
		EXPECT_TRUE( bounds.contains( popup->getScreenRect() ) );
		popup->hide();
	}
	PixelDensity::setPixelDensity( previousDensity );
}

UTEST( UIMenu, CursorPopupUsesWorldPositionInTranslatedParent ) {
	UIApplication app(
		WindowSettings( 640, 480, "eepp - Translated Popup Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	const Float previousDensity = PixelDensity::getPixelDensity();
	PixelDensity::setPixelDensity( 2.f );
	auto* container = UIWidget::New();
	container->setParent( app.getUI()->getRoot() );
	container->setPosition( 20, 30 );
	auto* popup = UIPopUpMenu::New();
	popup->setParent( container );
	popup->add( "Item" );
	const Vector2f position( 200, 130 );
	popup->showAtScreenPosition( position );
	EXPECT_TRUE( popup->getScreenPos() == position );
	PixelDensity::setPixelDensity( previousDensity );
}

namespace {

class DensityTestCheckBox : public UICheckBox {
  public:
	using UICheckBox::onAutoSize;
};

class DensityTestRadioButton : public UIRadioButton {
  public:
	using UIRadioButton::onAutoSize;
};

class DensityTestScrollBar : public UIScrollBar {
  public:
	DensityTestScrollBar( UIOrientation orientation ) : UIScrollBar( "scrollbar", orientation ) {}

	using UIScrollBar::onAutoSize;
};

} // namespace

UTEST( UIUnits, AutoSizeAtHighDensity ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Sizing DPI Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	const Float previousDensity = PixelDensity::getPixelDensity();
	PixelDensity::setPixelDensity( 2.f );
	auto* checkbox = eeNew( DensityTestCheckBox, () );
	checkbox->setParent( app.getUI() );
	checkbox->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	checkbox->setFlags( UI_AUTO_SIZE );
	// The text separation only applies when there is text to separate from the indicator.
	checkbox->setText( "Check" );
	checkbox->setTextSeparation( 8 );
	checkbox->setPadding( Rectf( 3, 4, 5, 6 ) );
	checkbox->getCheckedButton()->setSize( 10, 12 );
	checkbox->setSize( 0, 0 );
	checkbox->onAutoSize();
	EXPECT_GT( checkbox->getTextWidth(), 0.f );
	EXPECT_EQ( checkbox->getPixelsSize().x, (int)checkbox->getTextWidth() + 20 + 16 +
												checkbox->getPixelsPadding().Left +
												checkbox->getPixelsPadding().Right );
	auto* radio = eeNew( DensityTestRadioButton, () );
	radio->setParent( app.getUI() );
	radio->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	radio->setFlags( UI_AUTO_SIZE );
	radio->setPadding( Rectf( 3, 4, 5, 6 ) );
	radio->getActiveButton()->setSize( 10, 12 );
	radio->setMinSize( Sizef::Zero );
	radio->setSize( 0, 0 );
	radio->onAutoSize();
	EXPECT_EQ( radio->getSize().y, 12 + radio->getPadding().Top + radio->getPadding().Bottom );

	auto region = TextureRegion::New();
	region->setDestSize( Sizef( 20, 30 ) );
	region->setPixelDensity( 2.f );
	unsigned char texturePixels[20 * 30 * 4] = {};
	auto texture = TextureFactory::instance()->loadFromPixels( texturePixels, 20, 30, 4 );
	auto ninePatch = NinePatch::New( texture, 2, 2, 2, 2, 2.f );
	DrawablePtr drawables[] = { DrawablePtr( RectangleDrawable::New( {}, Sizef( 20, 30 ) ) ),
								region, ninePatch };
	for ( auto& drawable : drawables ) {
		auto skin = UISkin::New( "dpi-test" );
		skin->setStateDrawable( UIState::StateFlagNormal, drawable );
		for ( auto orientation : { UIOrientation::Vertical, UIOrientation::Horizontal } ) {
			auto* scrollbar = eeNew( DensityTestScrollBar, ( orientation ) );
			scrollbar->setParent( app.getUI() );
			scrollbar->setSize( 100, 100 );
			scrollbar->getSlider()->getBackSlider()->setSkin( skin.get() );
			scrollbar->onAutoSize();
			const Sizef pixels = skin->getPixelsSize();
			EXPECT_EQ( scrollbar->getCurMinSize().x, pixels.x / 2.f );
			EXPECT_EQ( scrollbar->getCurMinSize().y, pixels.y / 2.f );
			if ( orientation == UIOrientation::Vertical ) {
				EXPECT_EQ( scrollbar->getPixelsSize().x, pixels.x );
				EXPECT_EQ( scrollbar->getSlider()->getPixelsSize().x, pixels.x );
			} else {
				EXPECT_EQ( scrollbar->getPixelsSize().y, pixels.y );
				EXPECT_EQ( scrollbar->getSlider()->getPixelsSize().y, pixels.y );
			}
		}
	}
	PixelDensity::setPixelDensity( previousDensity );
}

UTEST( UIMenuBar, ShortcutsFollowTheKeyBindingsOfEachItemCommand ) {
	UIApplication app( WindowSettings{ 400, 300, "Menu bar shortcuts" } );
	auto* bar = UIMenuBar::New();
	bar->setParent( app.getUI() );
	auto* popup = UIPopUpMenu::New();
	auto* save = popup->add( "Save" );
	save->setId( "save" );
	auto* about = popup->add( "About" );
	bar->addMenuButton( "File", popup );
	KeyBindings bindings( app.getWindow()->getInput() );
	bindings.addKeybind( { KEY_S, KEYMOD_CTRL }, "save" );
	bar->updateShortcuts( bindings );
	EXPECT_TRUE( save->getShortcutView() != nullptr );
	EXPECT_TRUE( save->getShortcutView()->getText() == bindings.getCommandKeybindString( "save" ) );
	EXPECT_TRUE( about->getShortcutView() == nullptr ||
				 about->getShortcutView()->getText().empty() );

	// A removed shortcut clears the label.
	bar->updateShortcuts( KeyBindings( app.getWindow()->getInput() ) );
	EXPECT_TRUE( save->getShortcutView()->getText().empty() );
}

UTEST( UIMenu, MenuBarIndexAccessorsAreBoundsSafe ) {
	UIApplication app(
		WindowSettings( 400, 300, "eepp - Menu Bar Bounds Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* bar = UIMenuBar::New();
	bar->setParent( app.getUI() );
	auto* popup = UIPopUpMenu::New();
	popup->add( "Item" );
	bar->addMenuButton( "File", popup );

	EXPECT_TRUE( bar->getPopUpMenu( 0 ) == popup );
	EXPECT_TRUE( bar->getButton( 0 ) != nullptr );
	EXPECT_TRUE( bar->getPopUpMenu( 1 ) == nullptr );
	EXPECT_TRUE( bar->getButton( 1 ) == nullptr );
	auto* other = UIPopUpMenu::New();
	other->setParent( app.getUI() );
	bar->setPopUpMenu( 1, other );
	EXPECT_TRUE( bar->getPopUpMenu( 0 ) == popup );
	EXPECT_EQ( bar->getButtonsCount(), (size_t)1 );
}

// A menu entry in markup takes its other attributes too, as any element does.
UTEST( UIMenu, MarkupEntriesTakeTheirAttributes ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Menu markup attributes", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	app.getUI()->loadLayoutFromString( R"xml(<MenuBar id="markup_bar">
		<menu text="Edit">
			<item text="Undo" />
			<item text="Redo" enabled="false" id="menu_redo" />
			<checkbox text="Live" active="true" enabled="false" />
			<item text="Faded" style="opacity: 0.5" />
			<submenu text="More" enabled="false" id="menu_more">
				<item text="Inner" />
			</submenu>
			<separator id="menu_sep" class="thin" />
		</menu>
	</MenuBar>)xml" );
	auto* bar = app.getUI()->find<UIMenuBar>( "markup_bar" );
	ASSERT_TRUE( bar != nullptr );
	auto* menu = bar->getPopUpMenu( "Edit" );
	ASSERT_TRUE( menu != nullptr );
	EXPECT_TRUE( menu->getItem( "Undo" )->isEnabled() );
	EXPECT_FALSE( menu->getItem( "Redo" )->isEnabled() );
	EXPECT_TRUE( menu->getItem( "Redo" )->getId() == "menu_redo" );
	EXPECT_FALSE( menu->getItem( 2 )->isEnabled() );
	EXPECT_TRUE( menu->getItem( 2 )->asType<UIMenuCheckBox>()->isActive() );
	EXPECT_NEAR( 0.5f, menu->getItem( "Faded" )->getAlpha() / 255.f, 0.01f );
	// A submenu's attributes are its entry's; the menu it opens holds its entries.
	auto* more = menu->getItem( "More" );
	ASSERT_TRUE( more != nullptr );
	EXPECT_FALSE( more->isEnabled() );
	EXPECT_TRUE( more->getId() == "menu_more" );
	auto* inner = more->asType<UIMenuSubMenu>()->getSubMenu();
	ASSERT_TRUE( inner != nullptr );
	EXPECT_TRUE( inner->getId() != "menu_more" );
	EXPECT_TRUE( inner->getItem( "Inner" ) != nullptr );
	// A separator takes its attributes too.
	auto* separator = menu->find<UIWidget>( "menu_sep" );
	ASSERT_TRUE( separator != nullptr );
	EXPECT_TRUE( separator->hasClass( "thin" ) );
}
