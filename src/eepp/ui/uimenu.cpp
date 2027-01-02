#include <eepp/graphics/font.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiiconthememanager.hpp>
#include <eepp/ui/uimenu.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uipopup.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>
#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

namespace EE { namespace UI {

UIMenu* UIMenu::New() {
	return eeNew( UIMenu, () );
}

UIMenu::UIMenu() :
	UIWidget( "menu" ),
	mMaxWidth( 0 ),
	mNextPosY( 0 ),
	mBiggestIcon( 0 ),
	mItemSelected( nullptr ),
	mItemSelectedIndex( eeINDEX_NOT_FOUND ),
	mResizing( false ),
	mOwnerNode( nullptr ) {
	mFlags |= UI_AUTO_SIZE;

	onSizeChange();

	applyDefaultTheme();
}

UIMenu::~UIMenu() {}

Uint32 UIMenu::getType() const {
	return UI_TYPE_MENU;
}

bool UIMenu::isType( const Uint32& type ) const {
	return UIMenu::getType() == type ? true : UIWidget::isType( type );
}

void UIMenu::setTheme( UITheme* theme ) {
	UIWidget::setTheme( theme );
	setThemeSkin( theme, "menu" );
	onThemeLoaded();
}

void UIMenu::onThemeLoaded() {
	UIWidget::onThemeLoaded();
	autoPadding();
	onSizeChange();
}

void UIMenu::onPaddingChange() {
	widgetsSetPos();
}

UIMenuItem* UIMenu::createMenuItem( const String& text, DrawablePtr icon,
									const String& shortcutText ) {
	UIMenuItem* widget = UIMenuItem::New();
	widget->setHorizontalAlignment( UIHorizontalAlignment::Start );
	widget->setParent( this );
	widget->setIconMinimumSize( mIconMinSize );
	widget->setIcon( std::move( icon ) );
	widget->setText( text );
	widget->setShortcutText( shortcutText );
	return widget;
}

UIMenuItem* UIMenu::add( const String& text, DrawablePtr icon, const String& shortcutText ) {
	UIMenuItem* menuItem = createMenuItem( text, std::move( icon ), shortcutText );
	add( menuItem );
	return menuItem;
}

UIMenuCheckBox* UIMenu::createMenuCheckBox( const String& text, const bool& active,
											const String& shortcutText ) {
	UIMenuCheckBox* widget = UIMenuCheckBox::New();
	widget->setHorizontalAlignment( UIHorizontalAlignment::Start );
	widget->setParent( this );
	widget->setIconMinimumSize( mIconMinSize );
	widget->setText( text );
	widget->setShortcutText( shortcutText );
	if ( active )
		widget->setActive( active );
	return widget;
}

UIMenuCheckBox* UIMenu::addCheckBox( const String& text, const bool& active,
									 const String& shortcutText ) {
	UIMenuCheckBox* chkBox = createMenuCheckBox( text, active, shortcutText );
	add( chkBox );
	return chkBox;
}

UIMenuRadioButton* UIMenu::createMenuRadioButton( const String& text, const bool& active ) {
	UIMenuRadioButton* widget = UIMenuRadioButton::New();
	widget->setHorizontalAlignment( UIHorizontalAlignment::Start );
	widget->setParent( this );
	widget->setIconMinimumSize( mIconMinSize );
	widget->setText( text );
	if ( active )
		widget->setActive( active );
	return widget;
}

UIMenuRadioButton* UIMenu::addRadioButton( const String& text, const bool& active ) {
	UIMenuRadioButton* radioButton = createMenuRadioButton( text, active );
	add( radioButton );
	return radioButton;
}

UIMenuSubMenu* UIMenu::createSubMenu( const String& text, DrawablePtr icon, UIMenu* subMenu ) {
	UIMenuSubMenu* menu = UIMenuSubMenu::New();
	menu->setHorizontalAlignment( UIHorizontalAlignment::Start );
	menu->setParent( this );
	menu->setIconMinimumSize( mIconMinSize );
	menu->setIcon( std::move( icon ) );
	menu->setText( text );
	menu->setSubMenu( subMenu );
	return menu;
}

UIMenuSubMenu* UIMenu::addSubMenu( const String& text, DrawablePtr icon, UIMenu* subMenu ) {
	UIMenuSubMenu* menu = createSubMenu( text, std::move( icon ), subMenu );
	add( menu );
	return menu;
}

bool UIMenu::widgetCheckSize( UIWidget* widget, const bool& resize ) {
	if ( widget->isType( UI_TYPE_MENUITEM ) ) {
		UIMenuItem* tItem = widget->asType<UIMenuItem>();
		if ( nullptr != tItem->getIcon() && tItem->getIcon()->getLayoutMargin().Left +
													tItem->getIcon()->getLayoutMargin().Right +
													tItem->getIcon()->getSize().getWidth() >
												(Int32)mBiggestIcon ) {
			mBiggestIcon = tItem->getIcon()->getLayoutMargin().Left +
						   tItem->getIcon()->getLayoutMargin().Right +
						   tItem->getIcon()->getSize().getWidth();
		}
		if ( mFlags & UI_AUTO_SIZE ) {
			Sizef contentSize( tItem->getContentSize() );
			if ( contentSize.getWidth() > (Int32)mMaxWidth ) {
				mMaxWidth = contentSize.getWidth();
				if ( resize ) {
					widgetsResize();
					return true;
				}
			}
		}
	}
	return false;
}

UIWidget* UIMenu::add( UIWidget* widget ) {
	if ( this != widget->getParent() )
		widget->setParent( this );
	widgetCheckSize( widget );
	setWidgetSize( widget );
	widget->setPixelsPosition( mPaddingPx.Left, mPaddingPx.Top + mNextPosY );
	mNextPosY += widget->getPixelsSize().getHeight();
	mItems.push_back( widget );
	auto cb = [this]( const Event* ) {
		if ( !mResizing ) {
			widgetsSetPos();
			widgetsResize();
		}
	};
	widget->on( Event::OnVisibleChange, cb );
	widget->on( Event::OnSizeChange, cb );
	resizeMe();
	return widget;
}

void UIMenu::setWidgetSize( UIWidget* widget ) {
	mResizing = true;
	widget->setPixelsWidth( mSize.getWidth() );
	mResizing = false;
}

UIMenuSeparator* UIMenu::addSeparator() {
	UIMenuSeparator* separator = UIMenuSeparator::New();
	separator->setParent( this );
	separator->setPixelsPosition( mPaddingPx.Left, mPaddingPx.Top + mNextPosY );
	separator->setPixelsSize( mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
							  PixelDensity::dpToPxI( separator->getSkinSize().getHeight() ) );
	mNextPosY += separator->getPixelsSize().getHeight();
	mItems.push_back( separator );
	resizeMe();
	separator->on( Event::OnSizeChange, [this]( const Event* ) {
		if ( !mResizing ) {
			widgetsSetPos();
			widgetsResize();
		}
	} );
	return separator;
}

UIWidget* UIMenu::getItem( const Uint32& index ) {
	eeASSERT( index < mItems.size() );
	return mItems[index];
}

UIMenuItem* UIMenu::getItem( const String& text ) {
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		if ( mItems[i]->isType( UI_TYPE_MENUITEM ) ) {
			UIMenuItem* tMenuItem = mItems[i]->asType<UIMenuItem>();
			if ( tMenuItem->getText() == text )
				return tMenuItem;
		}
	}
	return nullptr;
}

UIMenuItem* UIMenu::getItemId( const std::string& id ) {
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		if ( mItems[i]->isType( UI_TYPE_MENUITEM ) ) {
			UIMenuItem* tMenuItem = mItems[i]->asType<UIMenuItem>();
			if ( tMenuItem->getId() == id )
				return tMenuItem;
		}
	}
	return nullptr;
}

Uint32 UIMenu::getItemIndex( UIWidget* item ) {
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		if ( mItems[i] == item )
			return i;
	}
	return eeINDEX_NOT_FOUND;
}

Uint32 UIMenu::getCount() const {
	return mItems.size();
}

UIWidget* UIMenu::getItemSelected() const {
	return mItemSelected;
}

void UIMenu::remove( const Uint32& index ) {
	eeASSERT( index < mItems.size() );
	mItems[index]->close();
	mItems.erase( mItems.begin() + index );
	widgetsSetPos();
	widgetsResize();
}

void UIMenu::remove( UIWidget* widget ) {
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		if ( mItems[i] == widget ) {
			remove( i );
			break;
		}
	}
}

void UIMenu::removeAll() {
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		mItems[i]->close();
	}
	mItems.clear();
	mNextPosY = 0;
	mMaxWidth = 0;
	resizeMe();
}

void UIMenu::insert( const String& text, DrawablePtr icon, const Uint32& index ) {
	insert( createMenuItem( text, std::move( icon ) ), index );
}

void UIMenu::insert( UIWidget* widget, const Uint32& index ) {
	mItems.insert( mItems.begin() + index, widget );
	childAddAt( widget, index );
	widgetsSetPos();
	widgetsResize();
}

bool UIMenu::isSubMenu( Node* node ) {
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		if ( nullptr != mItems[i] ) {
			if ( mItems[i] == node || ( mItems[i]->isType( UI_TYPE_MENUSUBMENU ) &&
										mItems[i]->asType<UIMenuSubMenu>()->getSubMenu() == node ) )
				return true;
		}
	}
	if ( mOwnerNode && mOwnerNode->isType( UI_TYPE_MENUSUBMENU ) ) {
		if ( mOwnerNode->getParent() == node ||
			 mOwnerNode->getParent()->asType<UIMenu>()->isSubMenu( node ) )
			return true;
	}
	return false;
}

Uint32 UIMenu::onMessage( const NodeMessage* msg ) {
	switch ( msg->getMsg() ) {
		case NodeMessage::MouseOver: {
			if ( mOwnerNode && mOwnerNode->isType( UI_TYPE_MENUSUBMENU ) ) {
				mOwnerNode->getParent()->asType<UIMenu>()->setItemSelected( mOwnerNode );
			}
			break;
		}
		case NodeMessage::MouseUp: {
			if ( msg->getSender()->getParent() == this && ( msg->getFlags() & EE_BUTTONS_LRM ) ) {
				if ( msg->getSender()->isType( UI_TYPE_MENUITEM ) &&
					 !msg->getSender()->isType( UI_TYPE_MENUSUBMENU ) ) {
					msg->getSender()->asType<UIMenuItem>()->activate();
				} else {
					Event itemEvent( msg->getSender(), Event::OnItemClicked );
					sendEvent( &itemEvent );
				}
				return 1;
			}
			break;
		}
		case NodeMessage::FocusLoss: {
			if ( nullptr != getEventDispatcher() ) {
				Node* focusNode = getEventDispatcher()->getFocusNode();
				if ( this != focusNode && !isParentOf( focusNode ) && !isSubMenu( focusNode ) &&
					 mOwnerNode != focusNode ) {
					backpropagateHide();
					return 1;
				}
			}
			break;
		}
	}
	return 0;
}

void UIMenu::onSizeChange() {
	Float minWidth = 0;
	if ( !sizeLimits().minWidthEq.empty() ) {
		minWidth =
			lengthFromValueAsDp( sizeLimits().minWidthEq, CSS::PropertyRelativeTarget::None );
	}

	if ( 0 != minWidth && getSize().getWidth() < (Int32)minWidth ) {
		setSize( minWidth, PixelDensity::pxToDpI( mNextPosY ) + mPadding.Top + mPadding.Bottom );
	}

	UIWidget::onSizeChange();
}

void UIMenu::autoPadding() {
	if ( mFlags & UI_AUTO_PADDING ) {
		setPadding( makePadding() );
	}
}

void UIMenu::widgetsResize() {
	resizeMe();

	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		setWidgetSize( mItems[i] );
	}
}

void UIMenu::widgetsSetPos() {
	Uint32 i;
	mNextPosY = 0;
	mBiggestIcon = mIconMinSize.getWidth();

	if ( mFlags & UI_AUTO_SIZE ) {
		mMaxWidth = 0;
		for ( i = 0; i < mItems.size(); i++ ) {
			widgetCheckSize( mItems[i], false );
		}
	}

	for ( i = 0; i < mItems.size(); i++ ) {
		UIWidget* widget = mItems[i];
		if ( widget->isVisible() ) {
			widget->setPixelsPosition( mPaddingPx.Left, mPaddingPx.Top + mNextPosY );
			mNextPosY += widget->getPixelsSize().getHeight();
		}
	}

	resizeMe();
	invalidateDraw();
}

void UIMenu::resizeMe() {
	if ( mFlags & UI_AUTO_SIZE ) {
		setPixelsSize( mMaxWidth, mNextPosY + mPaddingPx.Top + mPaddingPx.Bottom );
	} else {
		setPixelsHeight( mNextPosY + mPaddingPx.Top + mPaddingPx.Bottom );
	}
}

bool UIMenu::show() {
	const bool notify = !isVisible();
	setEnabled( true );
	setVisible( true );
	if ( notify )
		notifyMenuWillShow();
	return true;
}

bool UIMenu::hide() {
	const bool notify = isVisible();
	setEnabled( false );
	setVisible( false );
	safeHide();
	if ( notify )
		notifyMenuDidHide();
	return true;
}

void UIMenu::notifyMenuWillShow() {
	sendCommonEvent( Event::OnMenuShow );
}

void UIMenu::notifyMenuDidHide() {
	sendCommonEvent( Event::OnMenuHide );
}

MenuBarRole UIMenu::getMenuBarRole() const {
	return mMenuBarRole;
}

UIMenu* UIMenu::setMenuBarRole( MenuBarRole role ) {
	mMenuBarRole = role;
	return this;
}

void UIMenu::safeHide() {
	if ( mOwnerNode && mOwnerNode->isType( UI_TYPE_MENUSUBMENU ) ) {
		UIMenu* menu = mOwnerNode->getParent()->asType<UIMenu>();
		if ( menu->mCurrentSubMenu == this )
			menu->mCurrentSubMenu = nullptr;
		if ( mOwnerNode == menu->getItemSelected() )
			menu->unselectSelected();
		if ( getEventDispatcher()->getFocusNode() == this ||
			 isParentOf( getEventDispatcher()->getFocusNode() ) )
			menu->setFocus();
	}
	unselectSelected();
	if ( mCurrentSubMenu ) {
		mCurrentSubMenu->hide();
		mCurrentSubMenu = nullptr;
	}
}

void UIMenu::unselectSelected() {
	if ( nullptr != mItemSelected && isChild( mItemSelected ) )
		mItemSelected->popState( UIState::StateSelected );
	mItemSelected = nullptr;
	mItemSelectedIndex = eeINDEX_NOT_FOUND;
}

void UIMenu::setItemSelected( UIWidget* item ) {
	if ( nullptr != mItemSelected )
		mItemSelected->popState( UIState::StateSelected );
	if ( nullptr != item )
		item->pushState( UIState::StateSelected );
	if ( mItemSelected != item ) {
		mItemSelected = item;
		mItemSelectedIndex = getItemIndex( mItemSelected );
	}
}

void UIMenu::trySelect( UIWidget* node, bool up ) {
	// Keyboard navigation skips separators, hidden and disabled items, wrapping around.
	const Uint32 count = static_cast<Uint32>( mItems.size() );
	const Uint32 index = count ? getItemIndex( node ) : eeINDEX_NOT_FOUND;
	if ( index == eeINDEX_NOT_FOUND )
		return;
	for ( Uint32 step = 0; step < count; ++step ) {
		UIWidget* item = mItems[( index + ( up ? count - step : step ) ) % count];
		if ( !item->isType( UI_TYPE_MENU_SEPARATOR ) && item->isVisible() && item->isEnabled() ) {
			setItemSelected( item );
			return;
		}
	}
}

void UIMenu::backpropagateHide() {
	hide();
	if ( mOwnerNode && mOwnerNode->getParent()->isType( UI_TYPE_MENU ) ) {
		mOwnerNode->getParent()->asType<UIMenu>()->backpropagateHide();
	}
}

const Clock& UIMenu::getInactiveTime() const {
	return mInactiveTime;
}

void UIMenu::nextSel() {
	if ( mItems.size() ) {
		if ( mItemSelectedIndex != eeINDEX_NOT_FOUND ) {
			if ( mItemSelectedIndex + 1 < mItems.size() ) {
				trySelect( mItems[mItemSelectedIndex + 1], false );
			} else {
				trySelect( mItems[0], false );
			}
		} else {
			trySelect( mItems[0], false );
		}
	}
}

void UIMenu::prevSel() {
	if ( mItems.size() ) {
		if ( mItemSelectedIndex != eeINDEX_NOT_FOUND ) {
			if ( mItemSelectedIndex >= 1 ) {
				trySelect( mItems[mItemSelectedIndex - 1], true );
			} else {
				trySelect( mItems[mItems.size() - 1], true );
			}
		} else {
			trySelect( mItems[0], true );
		}
	}
}

void UIMenu::selectInOpenedSubMenu() {
	if ( nullptr == mItemSelected || !mItemSelected->isType( UI_TYPE_MENUSUBMENU ) )
		return;
	// The mouse can be anywhere when the keyboard is used: the selection keeps the submenu open.
	auto* subMenu = mItemSelected->asType<UIMenuSubMenu>()->getSubMenu();
	if ( subMenu && subMenu->isVisible() && !subMenu->getItemSelected() )
		subMenu->nextSel();
}

void UIMenu::hideAndSelectOwner() {
	hide();
	// Hiding a submenu unselects its item, but the keyboard navigation continues from it.
	if ( mOwnerNode && mOwnerNode->isType( UI_TYPE_MENUSUBMENU ) )
		mOwnerNode->getParent()->asType<UIMenu>()->setItemSelected(
			mOwnerNode->asType<UIWidget>() );
}

Uint32 UIMenu::onKeyDown( const KeyEvent& event ) {
	switch ( event.getKeyCode() ) {
		case KEY_DOWN:
			nextSel();
			break;
		case KEY_UP:
			prevSel();
			break;
		case KEY_RIGHT:
		case KEY_LEFT: {
			// Arrow keys are visual: the key pointing to the inline-end side (right in LTR, left
			// in RTL) opens submenus and moves to the next menu of a menu bar.
			const bool towardEnd = ( event.getKeyCode() == KEY_RIGHT ) == isLTR();
			Node* ownerParent = getOwnerNode() ? getOwnerNode()->getParent() : nullptr;
			if ( towardEnd ) {
				if ( nullptr != mItemSelected && mItemSelected->isType( UI_TYPE_MENUSUBMENU ) ) {
					mItemSelected->asType<UIMenuSubMenu>()->showSubMenu();
					selectInOpenedSubMenu();
				} else if ( ownerParent && ownerParent->isType( UI_TYPE_MENUBAR ) )
					ownerParent->asType<UIMenuBar>()->showNextMenu();
			} else {
				if ( ownerParent && ownerParent->isType( UI_TYPE_MENUBAR ) )
					ownerParent->asType<UIMenuBar>()->showPrevMenu();
				else if ( ownerParent && ownerParent->isType( UI_TYPE_MENU ) )
					hideAndSelectOwner();
			}
			break;
		}
		case KEY_ESCAPE:
			hideAndSelectOwner();
			if ( mOwnerNode && mOwnerNode->hasVisibility() && mOwnerNode->isEnabled() )
				mOwnerNode->setFocus();
			return 1;
		case KEY_KP_ENTER:
		case KEY_RETURN:
			if ( nullptr != mItemSelected && nullptr != getEventDispatcher() ) {
				mItemSelected->sendMouseEvent(
					Event::MouseClick, getEventDispatcher()->getMousePos(), EE_BUTTON_LMASK );
				if ( mItemSelected ) {
					NodeMessage msg( mItemSelected, NodeMessage::MouseUp, EE_BUTTON_LMASK );
					mItemSelected->messagePost( &msg );
				}
				if ( mItemSelected ) {
					mItemSelected->forceKeyDown( event );
				}
				selectInOpenedSubMenu();
			}
			break;
		default:
			break;
	}
	return UIWidget::onKeyDown( event );
}

static DrawablePtr getIconDrawable( const std::string& name, UISceneNode* sceneNode ) {
	DrawablePtr iconDrawable;
	if ( sceneNode ) {
		UIIcon* icon = sceneNode->findIcon( name );
		if ( icon ) {
			// TODO: Fix size
			iconDrawable = icon->createDrawableDp( 16.f, sceneNode->getPixelDensity() );
		}
	}
	if ( !iconDrawable ) {
		if ( sceneNode ) {
			iconDrawable = sceneNode->getDrawableResolver().resolve( name );
		} else {
			DrawableResolver resolver( defaultResourceScope() );
			iconDrawable = resolver.resolve( name );
		}
	}
	return iconDrawable;
}

void UIMenu::loadFromXmlNode( const pugi::xml_node& node ) {
	beginAttributesTransaction();
	UIWidget::loadFromXmlNode( node );
	loadEntriesFromXmlNode( node );
	endAttributesTransaction();
}

void UIMenu::loadEntriesFromXmlNode( const pugi::xml_node& node ) {
	// An entry takes the rest of its attributes, such as enabled, id or style, as any element
	// does.
	const auto loadAttributes = []( UIWidget* entry, const pugi::xml_node& item ) {
		if ( nullptr != entry )
			entry->loadFromXmlNode( item );
	};
	for ( pugi::xml_node item = node.first_child(); item; item = item.next_sibling() ) {
		std::string name( item.name() );
		String::toLowerInPlace( name );
		if ( name == "menuitem" || name == "item" ) {
			std::string text( item.attribute( "text" ).as_string() );
			std::string icon( item.attribute( "icon" ).as_string() );
			if ( nullptr != mSceneNode && mSceneNode->isUISceneNode() )
				loadAttributes(
					add( getTranslatorString( text ), getIconDrawable( icon, getUISceneNode() ) ),
					item );
		} else if ( name == "menuseparator" || name == "separator" ) {
			loadAttributes( addSeparator(), item );
		} else if ( name == "menucheckbox" || name == "checkbox" ) {
			std::string text( item.attribute( "text" ).as_string() );
			bool active( item.attribute( "active" ).as_bool() );
			loadAttributes( addCheckBox( getTranslatorString( text ), active ), item );
		} else if ( name == "menuradiobutton" || name == "radiobutton" ) {
			std::string text( item.attribute( "text" ).as_string() );
			bool active( item.attribute( "active" ).as_bool() );
			loadAttributes( addRadioButton( getTranslatorString( text ), active ), item );
		} else if ( name == "menusubmenu" || name == "submenu" ) {
			std::string text( item.attribute( "text" ).as_string() );
			std::string icon( item.attribute( "icon" ).as_string() );
			UIPopUpMenu* subMenu = UIPopUpMenu::New();
			if ( nullptr != getDrawInvalidator() )
				subMenu->setParent( getDrawInvalidator() );
			// The element's attributes are its entry's; the menu it opens holds its entries.
			static_cast<UIMenu*>( subMenu )->loadEntriesFromXmlNode( item );
			loadAttributes( addSubMenu( getTranslatorString( text ),
										getIconDrawable( icon, getUISceneNode() ), subMenu ),
							item );
		}
	}
}

std::string UIMenu::getPropertyString( const PropertyDefinition* propertyDef,
									   const Uint32& propertyIndex ) const {
	if ( nullptr == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::MinIconSize:
			return String::format( "%ddp", mIconMinSize.getWidth() ) + " " +
				   String::format( "%ddp", mIconMinSize.getHeight() );
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIMenu::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::MinIconSize };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIMenu::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::MinIconSize:
			setIconMinimumSize( attribute.asDpDimensionSizei() );
			break;
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

UINode* UIMenu::getOwnerNode() const {
	return mOwnerNode;
}

void UIMenu::setOwnerNode( UIWidget* ownerNode ) {
	if ( mOwnerNode == ownerNode )
		return;
	mOwnerDirectionConnection.disconnect();
	mOwnerCloseConnection.disconnect();
	mOwnerNode = ownerNode;
	if ( ownerNode ) {
		mOwnerDirectionConnection = ownerNode->connect(
			Event::OnDirectionChange, [this]( const Event* ) { refreshEffectiveDirection(); } );
		mOwnerCloseConnection = ownerNode->connect(
			Event::OnClose, [this]( const Event* ) { setOwnerNode( nullptr ); } );
	}
	refreshEffectiveDirection();
}

void UIMenu::setIconMinimumSize( const Sizei& minIconSize ) {
	mIconMinSize = minIconSize;
	mBiggestIcon = eemax( mBiggestIcon, mIconMinSize.getWidth() );
	for ( Uint32 i = 0; i < mItems.size(); i++ ) {
		if ( mItems[i]->isType( UI_TYPE_MENUITEM ) )
			mItems[i]->asType<UIMenuItem>()->setIconMinimumSize( mIconMinSize );
	}
	widgetsSetPos();
	widgetsResize();
}

const Sizei& UIMenu::getIconMinimumSize() const {
	return mIconMinSize;
}

void UIMenu::onVisibilityChange() {
	UIWidget::onVisibilityChange();
	if ( mOwnerNode && mOwnerNode->isType( UI_TYPE_MENUSUBMENU ) ) {
		if ( mVisible ) {
			mInactiveTime.restart();
			subscribeScheduledUpdate();
		} else {
			unsubscribeScheduledUpdate();
		}
	} else {
		mInactiveTime.restart();
	}
}

void UIMenu::scheduledUpdate( const Time& ) {
	if ( !mVisible )
		return;
	Node* node = getEventDispatcher()->getMouseOverNode();
	if ( getItemSelected() || ( node && isChildOrSubMenu( node ) ) )
		mInactiveTime.restart();
	if ( mInactiveTime.getElapsedTime() > Seconds( 1 ) )
		hide();
}

bool UIMenu::isChildOrSubMenu( Node* node ) {
	return isParentOf( node ) || mOwnerNode == node ||
		   ( mCurrentSubMenu && mCurrentSubMenu->isChildOrSubMenu( node ) );
}

void UIMenu::findBestMenuPos( Vector2f& pos, UIWidget* menu, UIMenu* parent, UIMenuSubMenu* subMenu,
							  Node* trigger ) {
	SceneNode* sceneNode = menu->getSceneNode();

	if ( nullptr == sceneNode )
		return;

	// Newly built menus can still have deferred CSS. Fit their styled dimensions, otherwise
	// larger rows or padding applied next frame can push the menu outside the visible scene.
	menu->reloadStyle( true, true );

	if ( trigger || !parent || !subMenu ) {
		pos = UIPopUp::findBestPosition( menu, pos, trigger, true );
		return;
	}

	// Cascading menus also avoid overlapping the previous menu in the chain.
	Rectf qScreen( 0.f, 0.f, sceneNode->getPixelsSize().getWidth(),
				   sceneNode->getPixelsSize().getHeight() );
	Rectf qPrevMenu;
	bool clipMenu = parent->getOwnerNode() && parent->getOwnerNode()->getParent() &&
					parent->getOwnerNode()->getParent()->isType( UI_TYPE_MENU );

	Vector2f sPos = subMenu->getPixelsPosition();
	subMenu->nodeToWorldTranslation( sPos );

	Vector2f pPos = parent->getPixelsPosition();
	parent->nodeToWorldTranslation( pPos );

	if ( clipMenu ) {
		UIMenu* parentOwner = parent->getOwnerNode()->getParent()->asType<UIMenu>();
		Vector2f poPos = parentOwner->getPixelsPosition();
		parentOwner->nodeToWorldTranslation( poPos );
		qPrevMenu = Rectf( poPos.x, poPos.y, poPos.x + parentOwner->getPixelsSize().getWidth(),
						   poPos.y + parentOwner->getPixelsSize().getHeight() );
	}

	Rectf qParent( pPos.x, pPos.y, pPos.x + parent->getPixelsSize().getWidth(),
				   pPos.y + parent->getPixelsSize().getHeight() );

	// Submenus open toward the inline-end side: right in LTR, left in RTL. Direction only defines
	// the preferred side; the opposite side is used when the preferred one does not fit.
	const Float menuW = menu->getPixelsSize().getWidth();
	const Float menuH = menu->getPixelsSize().getHeight();
	const bool preferLeft = subMenu->isRTL();
	const Float preferredX = preferLeft ? qParent.Left - menuW : qParent.Right;
	const Float alternateX = preferLeft ? qParent.Right : qParent.Left - menuW;
	const Float topY = sPos.y;
	const Float bottomY = sPos.y + subMenu->getPixelsSize().getHeight() - menuH;
	auto fits = [&]( Float x, Float y ) {
		Rectf rect( Vector2f( x, y ), Sizef( menuW, menuH ) );
		return qScreen.contains( rect ) && ( !clipMenu || !qPrevMenu.overlap( rect ) );
	};

	const Vector2f candidates[] = { { preferredX, topY },
									{ preferredX, bottomY },
									{ alternateX, topY },
									{ alternateX, bottomY } };
	for ( const auto& candidate : candidates ) {
		if ( fits( candidate.x, candidate.y ) ) {
			pos = candidate;
			return;
		}
	}

	pos = { alternateX, bottomY };
	if ( !qScreen.contains( Rectf( pos, Sizef( menuW, menuH ) ) ) ) {
		if ( menuH <= qScreen.getHeight() ) {
			pos.y = eefloor( ( qScreen.getHeight() - menuH ) * 0.5f );
		} else {
			pos.y = 0;
		}
	}

	if ( pos.x < 0 )
		pos.x = 0;
	if ( pos.y < 0 )
		pos.y = 0;

	if ( fits( preferredX, pos.y ) )
		pos.x = preferredX;
}

}} // namespace EE::UI
