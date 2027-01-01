#include <array>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uitab.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitooltip.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

namespace EE { namespace UI {

UITab* UITab::New() {
	return eeNew( UITab, () );
}

UITab::UITab() :
	UISelectButton( "tab" ), mOwnedWidget( NULL ), mDragTotalDiff( 0.f ), mTabWidget( NULL ) {
	mTextBox->setElementTag( mTag + "::text" );
	auto cb = [this]( const Event* ) { onSizeChange(); };
	mTextBox->on( Event::OnSizeChange, cb );
	mCloseButton = UIWidget::NewWithTag( mTag + "::close" );
	mCloseButton->setParent( const_cast<UITab*>( this ) );
	mCloseButton->setEnabled( false );
	mCloseButton->setVisible( false );
	mCloseButton->on( Event::OnPaddingChange, cb );
	mCloseButton->on( Event::OnMarginChange, cb );
	mCloseButton->on( Event::OnSizeChange, cb );
	mCloseButton->on( Event::OnVisibleChange, cb );
	applyDefaultTheme();
	unsetFlags( UI_DRAG_VERTICAL );
	mNodeFlags |= NODE_FLAG_DISABLE_CLICK_FOCUS;
}

UITab::~UITab() {}

Uint32 UITab::getType() const {
	return UI_TYPE_TAB;
}

bool UITab::isType( const Uint32& type ) const {
	return UITab::getType() == type ? true : UISelectButton::isType( type );
}

UITabWidget* UITab::getTabWidget() const {
	Node* owner = NULL != getParent() ? getParent()->getParent() : NULL;
	if ( NULL != owner ) {
		if ( owner->isType( UI_TYPE_TABWIDGET ) )
			return owner->asType<UITabWidget>();

		// Left/Right tab bars are inside a viewport of the tab widget's internal splitter.
		Node* splitter = owner->getParent();
		if ( NULL != splitter && splitter->isType( UI_TYPE_SPLITTER ) &&
			 NULL != splitter->getParent() && splitter->getParent()->isType( UI_TYPE_TABWIDGET ) ) {
			return splitter->getParent()->asType<UITabWidget>();
		}
	}
	return mTabWidget;
}

Uint32 UITab::onDrag( const Vector2f& pos, const Uint32&, const Sizef& dragDiff ) {
	UITabWidget* tabW = getTabWidget();
	if ( !tabW )
		return 0;
	Vector2f newPos( mPosition - dragDiff );
	if ( mDragDetached )
		newPos = tabW->getTabBar()->convertToNodeSpace( newPos );

	// Swap with the visually adjacent tab once the dragged tab crosses its middle. The previous
	// tab is on the inline-start side: left in LTR, right in RTL, and always above in vertical
	// tabs.
	Uint32 index = tabW->getTabIndex( this );
	const bool vertical = tabW->isTabBarVertical();
	const bool rtl = !vertical && tabW->isRTL();
	const Float dragStart = vertical ? newPos.y : newPos.x;
	const Float dragEnd = dragStart + ( vertical ? mSize.getHeight() : mSize.getWidth() );
	auto tabMiddle = [vertical]( UITab* tab ) {
		return vertical ? tab->getPixelsPosition().y + tab->getPixelsSize().getHeight() * 0.5f
						: tab->getPixelsPosition().x + tab->getPixelsSize().getWidth() * 0.5f;
	};
	auto crossesStartSide = [&]( UITab* tab ) {
		return rtl ? dragEnd > tabMiddle( tab ) : dragStart < tabMiddle( tab );
	};
	auto crossesEndSide = [&]( UITab* tab ) {
		return rtl ? dragStart < tabMiddle( tab ) : dragEnd > tabMiddle( tab );
	};
	bool swapped = false;
	if ( index > 0 ) {
		UITab* tab = tabW->getTab( index - 1 );
		if ( tab && crossesStartSide( tab ) ) {
			tabW->swapTabs( this, tab );
			swapped = true;
		}
	}
	if ( !swapped && index + 1 < tabW->getTabCount() ) {
		UITab* tab = tabW->getTab( index + 1 );
		if ( tab && crossesEndSide( tab ) )
			tabW->swapTabs( tab, this );
	}

	if ( tabW->allowDragAndDropTabs() && !mDragDetached ) {
		// The tab detaches when dragged across the tab bar axis.
		mDragTotalDiff += vertical ? mDragPoint.x - pos.x : mDragPoint.y - pos.y;
		if ( eeabs( mDragTotalDiff ) >= tabW->getTabVerticalDragResistance() ) {
			mDragDetached = true;
			setFlags( UI_DRAG_VERTICAL | UI_DRAG_HORIZONTAL );
			setPixelsPosition( vertical ? mPosition.x - mDragTotalDiff : mPosition.x,
							   vertical ? mPosition.y : mPosition.y - mDragTotalDiff );
			mDragPoint = pos;
			mTabWidget = getTabWidget();
			Vector2f posDiff( pos );
			worldToNode( posDiff );
			setParent( getUISceneNode()->getRoot() );
			setPixelsPosition( pos - posDiff );
		}
	}

	if ( tabW->allowDragAndDropTabs() ) {
		setEnabled( false );
		Node* overFind = getUISceneNode()->overFind( pos );
		setEnabled( true );

		if ( overFind && overFind->isType( UI_TYPE_WIDGET ) ) {
			UIWidget* widget = overFind->asType<UIWidget>()->acceptsDropOfWidgetInTree( this );

			if ( mCurDropWidget ) {
				mCurDropWidget->writeNodeFlag( NODE_FLAG_DROPPABLE_HOVERING, 0 );
				mCurDropWidget = nullptr;
			}

			if ( widget ) {
				mCurDropWidget = widget;
				mCurDropWidget->writeNodeFlag( NODE_FLAG_DROPPABLE_HOVERING, 1 );
			}
		}
	}

	return 1;
}

Uint32 UITab::onDragStart( const Vector2i& position, const Uint32& flags ) {
	UITabWidget* tabW = getTabWidget();
	mTabWidget = NULL;
	mDragTotalDiff = 0;
	mDragDetached = false;
	mWasToolipEnabled = isTooltipEnabled();
	if ( mWasToolipEnabled )
		setTooltipEnabled( false );
	// An attached tab only moves along the tab bar.
	const bool vertical = tabW && tabW->isTabBarVertical();
	setFlags( vertical ? UI_DRAG_VERTICAL : UI_DRAG_HORIZONTAL );
	unsetFlags( vertical ? UI_DRAG_HORIZONTAL : UI_DRAG_VERTICAL );
	if ( tabW ) {
		for ( size_t i = 0; i < tabW->getTabCount(); i++ ) {
			UITab* tab = tabW->getTab( i );
			if ( tab != this ) {
				tab->setEnabled( false );
			}
		}
	}
	return UISelectButton::onDragStart( position, flags );
}

Uint32 UITab::onDragStop( const Vector2i& position, const Uint32& flags ) {
	if ( mWasToolipEnabled )
		setTooltipEnabled( true );
	UITabWidget* tabW = getTabWidget();
	if ( mTabWidget ) {
		setParent( tabW->getTabBar() );
		mTabWidget = NULL;
	}
	if ( mCurDropWidget ) {
		mCurDropWidget->writeNodeFlag( NODE_FLAG_DROPPABLE_HOVERING, 0 );
		mCurDropWidget = nullptr;
	}
	if ( tabW ) {
		for ( size_t i = 0; i < tabW->getTabCount(); i++ ) {
			UITab* tab = tabW->getTab( i );
			if ( tab != this ) {
				tab->setEnabled( true );
			}
		}
		tabW->posTabs();
		tabW->zorderTabs();
	}
	return UISelectButton::onDragStop( position, flags );
}

void UITab::onParentChange() {
	applyDefaultTheme();
	UISelectButton::onParentChange();
}

void UITab::onSizeChange() {
	onAutoSize();
	if ( auto* tabWidget = getTabWidget(); tabWidget && !tabWidget->mPositioningTabs )
		tabWidget->orderTabs();
	UISelectButton::onSizeChange();
}

UIWidget* UITab::getExtraInnerWidget() const {
	return mCloseButton;
}

void UITab::removeTab( bool destroyOwnedNode, bool immediateClose ) {
	getTabWidget()->removeTab( this, destroyOwnedNode, immediateClose );
}

UIWidget* UITab::getCloseButton() const {
	return mCloseButton;
}

void UITab::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	std::string tabPos = "tab";

	UITabWidget* tTabW = getTabWidget();

	if ( NULL != tTabW ) {
		if ( tTabW->getSpecialBorderTabs() ) {
			if ( 0 == tTabW->getTabIndex( this ) ) {
				tabPos = "tab_left";
			} else if ( tTabW->getTabCount() > 0 &&
						( tTabW->getTabCount() - 1 ) == tTabW->getTabIndex( this ) ) {
				tabPos = "tab_right";
			}
		}
	}

	UINode::setThemeSkin( Theme, tabPos );

	onThemeLoaded();
	onStateChange();
}

void UITab::onStateChange() {
	UISelectButton::onStateChange();

	UITabWidget* tTabW = getTabWidget();

	if ( NULL != tTabW && NULL != mSkinState ) {
		Int32 skinSize = getSkinSize( getSkin(), mSkinState->getCurrentState() ).getHeight();

		if ( 0 == skinSize ) {
			skinSize = getSkinSize().getHeight();
		}

		setHeight( skinSize );
	}
}

const String& UITab::getText() const {
	return UIPushButton::getText();
}

UIPushButton* UITab::setText( const String& text ) {
	if ( text != mText ) {
		mText = text;

		UITabWidget* tTabW = getTabWidget();

		if ( NULL != tTabW ) {
			updateTab();

			tTabW->orderTabs();
		}

		sendTextEvent( Event::OnTitleChange, mText.toUtf8() );
	}
	return this;
}

void UITab::onAutoSize() {
	UITabWidget* tTabW = getTabWidget();

	if ( ( mFlags & UI_AUTO_SIZE ) == 0 )
		return;

	// Vertical rows are as wide as the tab bar, and the expanded text takes the remaining space.
	if ( mVerticalRow )
		return;

	const Rectf iconMargin = PixelDensity::pxToDp( getInnerWidgetPixelsMargin( mIcon ) );
	const Rectf closeMargin = PixelDensity::pxToDp( getInnerWidgetPixelsMargin( mCloseButton ) );
	const Rectf textMargin = PixelDensity::pxToDp( getInnerWidgetPixelsMargin( mTextBox ) );
	const Rectf padding = PixelDensity::pxToDp( calculatePadding() );
	const Float nonTextW =
		( NULL != mIcon && mIcon->isVisible()
			  ? mIcon->getSize().getWidth() + iconMargin.Left + iconMargin.Right
			  : 0 ) +
		( NULL != mCloseButton && mCloseButton->isVisible()
			  ? mCloseButton->getSize().getWidth() + closeMargin.Left + closeMargin.Right
			  : 0 ) +
		textMargin.Left + textMargin.Right +
		eemax( getSkinSize().getWidth(), padding.Left + padding.Right );

	const bool expanded = isExpanded();
	const Float expandedWidth = expanded ? tTabW->getExpandedTabWidth( this ) : 0.f;

	if ( tTabW && mTextBox->isVisible() ) {
		// An old cap can leave the text box narrow after its surroundings have resized.
		if ( expanded ) {
			const Float textLimit = eemax( 0.f, PixelDensity::pxToDp( expandedWidth ) - nonTextW );
			mTextBox->setMaxWidthEq( String::fromFloat( textLimit, "dp" ) );
		} else if ( sizeLimits().maxWidthEq.empty() ) {
			mTextBox->setMaxWidthEq( "" );
		} else {
			const Float textLimit = eemax( 0.f, getMaxSize().getWidth() - nonTextW );
			mTextBox->setMaxWidthEq( String::fromFloat( textLimit, "dp" ) );
		}
	}

	if ( expanded ) {
		if ( mSize.getWidth() != expandedWidth )
			setInternalPixelsWidth( expandedWidth );
		updateLayout();
	} else {
		Float w = ( mTextBox->isVisible() ? mTextBox->getSize().getWidth() : 0.f ) + nonTextW;
		if ( NULL != tTabW ) {
			if ( !sizeLimits().minWidthEq.empty() )
				w = eemax( w, getMinSize().getWidth() );
			if ( !sizeLimits().maxWidthEq.empty() )
				w = eemin( w, getMaxSize().getWidth() );
		}

		setInternalWidth( w );

		if ( getSize().getWidth() != w ) {
			if ( tTabW && !tTabW->mPositioningTabs )
				tTabW->orderTabs();
		}
	}

	const auto& textPadding = mTextBox->getPixelsPadding();
	if ( mTextBox->getTextWidth() >
		 mTextBox->getPixelsSize().getWidth() - textPadding.Left - textPadding.Right ) {
		mTextBox->setHorizontalAlignment( UIHorizontalAlignment::Start );
	}
}

bool UITab::isExpanded() const {
	const UITabWidget* tabWidget = getTabWidget();
	return tabWidget && tabWidget->isExpandingTabs();
}

void UITab::onLayoutUpdate() {
	if ( !isExpanded() )
		return;

	const bool rtl = isRTL();
	const Rectf padding( calculatePadding() );
	Float start = padding.Left;
	Float end = mSize.getWidth() - padding.Right;

	if ( mCloseButton && mCloseButton->isVisible() ) {
		const Rectf& margin = getInnerWidgetPixelsMargin( mCloseButton );
		const Float width = mCloseButton->getPixelsSize().getWidth();
		const Float x = rtl ? start + margin.Left : end - margin.Right - width;
		mCloseButton->setPixelsPosition( x, mCloseButton->getPixelsPosition().y );
		if ( rtl )
			start = x + width + margin.Right;
		else
			end = x - margin.Left;
	}

	// The icon and the text keep the distance between them.
	const std::array<UIWidget*, 2> content{ mIcon, mTextBox };
	Float left = mSize.getWidth();
	Float right = 0;
	for ( const UIWidget* widget : content ) {
		if ( !widget || !widget->isVisible() )
			continue;
		const Rectf& margin = getInnerWidgetPixelsMargin( widget );
		const Float x = widget->getPixelsPosition().x;
		left = eemin( left, x - margin.Left );
		right = eemax( right, x + widget->getPixelsSize().getWidth() + margin.Right );
	}
	if ( right <= left )
		return;
	const Float width = right - left;
	const Float centered = ( mSize.getWidth() - width ) * 0.5f;
	const Float offset = eefloor( eemax( start, eemin( centered, end - width ) ) ) - left;
	for ( UIWidget* widget : content ) {
		if ( widget && widget->isVisible() )
			widget->setPixelsPosition( widget->getPixelsPosition().x + offset,
									   widget->getPixelsPosition().y );
	}
}

std::string UITab::getPropertyString( const PropertyDefinition* propertyDef,
									  const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Text:
			return getText().toUtf8();
		case PropertyId::Owns:
			return mOwnedName;
		default:
			return UISelectButton::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UITab::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::Text, PropertyId::Owns };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UITab::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Text:
			if ( NULL != mSceneNode && mSceneNode->isUISceneNode() )
				setText( static_cast<UISceneNode*>( mSceneNode )
							 ->getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::Owns:
			mOwnedName = attribute.value();
			setOwnedNode();
			break;
		case PropertyId::LayoutHeight: {
			// On a tab, auto-sizing controls the width independently of its fixed height.
			const auto autoSize = mFlags & UI_AUTO_SIZE;
			const bool applied = UISelectButton::applyProperty( attribute );
			mFlags |= autoSize;
			return applied;
		}
		default:
			return UISelectButton::applyProperty( attribute );
	}

	return true;
}

Uint32 UITab::onMouseUp( const Vector2i& position, const Uint32& flags ) {
	if ( ( flags & EE_BUTTON_RMASK ) && getTabWidget() &&
		 getTabWidget()->getEnabledCreateContextMenu() ) {
		onCreateContextMenu( position, flags );
	}
	return UISelectButton::onMouseUp( position, flags );
}

bool UITab::onCreateContextMenu( const Vector2i& position, const Uint32& flags ) {
	UITabWidget* tTabW = getTabWidget();
	if ( !tTabW )
		return false;

	// The close of the menu is deferred, and a menu can be requested while another one is open.
	if ( tTabW->mCurrentMenu ) {
		tTabW->mCurrentMenu->dismiss();
		tTabW->mCurrentMenu = nullptr;
	}

	UIPopUpMenu* menu = UIPopUpMenu::New();
	ContextMenuEvent event( this, menu, Event::OnCreateContextMenu, position, flags );
	sendEvent( &event );

	if ( menu->getCount() == 0 ) {
		menu->close();
		return false;
	}

	menu->setCloseOnHide( true );
	Vector2f pos( position.asFloat() );
	menu->nodeToWorldTranslation( pos );
	UIMenu::findBestMenuPos( pos, menu );
	menu->setPixelsPosition( pos );
	menu->show();
	menu->on( Event::OnMenuHide, [tTabW, menu]( const Event* ) {
		// A menu hidden because the focus moved to another widget must not take it back.
		if ( tTabW->isClosing() || !menu->hasFocusWithin() )
			return;
		UITab* selected = tTabW->getTabSelected();
		if ( selected && selected->getOwnedWidget() )
			selected->getOwnedWidget()->setFocus();
	} );
	tTabW->mMenuCloseConnection =
		menu->connect( Event::OnClose, [tTabW]( const Event* ) { tTabW->mCurrentMenu = nullptr; } );
	tTabW->mCurrentMenu = menu;
	return true;
}

Uint32 UITab::onMouseWheel( const Vector2f& offset, bool flipped ) {
	// MouseUp messages switch tabs or scroll the tab strip when the modifier is pressed.
	if ( offset.y != 0.f && getTabWidget() )
		return 1;
	return UISelectButton::onMouseWheel( offset, flipped );
}

Uint32 UITab::onKeyDown( const KeyEvent& event ) {
	if ( event.getKeyCode() == KEY_RETURN || event.getKeyCode() == KEY_KP_ENTER ||
		 event.getKeyCode() == KEY_SPACE ) {
		if ( auto* tabs = getTabWidget() ) {
			tabs->setTabSelected( this );
			return 1;
		}
	}
	return UISelectButton::onKeyDown( event );
}

Uint32 UITab::onMessage( const NodeMessage* message ) {
	UITabWidget* tTabW = getTabWidget();
	if ( !tTabW || !mEnabled || !mVisible )
		return 1;

	if ( NULL == mOwnedWidget && !mOwnedName.empty() ) {
		setOwnedNode();
	}

	Uint32 flags = message->getFlags();

	switch ( message->getMsg() ) {
		case NodeMessage::MouseDown: {
			if ( flags & EE_BUTTON_LMASK && message->getSender() != mCloseButton &&
				 getEventDispatcher()->getMouseDownNode() == this ) {
				tTabW->setTabSelected( this );
			}
			break;
		}
		case NodeMessage::MouseUp: {
			if ( tTabW->getTabsClosable() && ( flags & EE_BUTTON_MMASK ) ) {
				tTabW->tryCloseTab( this, UITabWidget::FocusTabBehavior::Closest );
			} else if ( flags & EE_BUTTONS_WUWD ) {
				Input* input = getInput();
				if ( input->isModState( KeyMod::getDefaultModifier() ) ) {
					UISlider* slider = tTabW->getTabScroll()->getSlider();
					if ( flags & EE_BUTTON_WUMASK ) {
						slider->setValue( slider->getValue() - slider->getClickStep() );
					} else if ( flags & EE_BUTTON_WDMASK ) {
						slider->setValue( slider->getValue() + slider->getClickStep() );
					}
				} else {
					if ( flags & EE_BUTTON_WUMASK ) {
						tTabW->selectPreviousTab();
					} else if ( flags & EE_BUTTON_WDMASK ) {
						tTabW->selectNextTab();
					}
				}
			}
			break;
		}
		case NodeMessage::MouseClick: {
			if ( flags & EE_BUTTON_LMASK && message->getSender() == mCloseButton ) {
				tTabW->tryCloseTab( this, UITabWidget::FocusTabBehavior::Closest );
			}
			break;
		}
	}

	return 0;
}

void UITab::setOwnedNode() {
	Node* owner = getTabWidget();
	if ( NULL == owner )
		owner = getParent()->getParent();

	Node* node = owner->find( mOwnedName );

	if ( NULL != node ) {
		setOwnedWidget( node );
	}
}

void UITab::updateTab() {
	UITabWidget* tTabW = getTabWidget();

	if ( NULL != tTabW ) {
		setMinWidthEq( mVerticalRow ? std::string() : tTabW->getMinTabWidth() );
		setMaxWidthEq( mVerticalRow || isExpanded() ? std::string() : tTabW->getMaxTabWidth() );
		// Clearing the equation doesn't clear the minimum size that it resolved to.
		if ( mVerticalRow )
			setMinWidth( 0 );
		if ( mText.size() > tTabW->getMaxTextLength() ) {
			UIPushButton::setText( mText.substr( 0, tTabW->getMaxTextLength() ) );
		} else {
			UIPushButton::setText( mText );
		}
		setDragEnabled( tTabW->getAllowRearrangeTabs() || tTabW->allowDragAndDropTabs() );
		if ( mCloseButton ) {
			const bool closable = tTabW->getTabsClosable() && tTabW->getTabCloseButtonVisible();
			mCloseButton->setVisible( closable )->setEnabled( closable );
		}
		onAutoSize();
	}
}

void UITab::setVerticalRow( bool verticalRow ) {
	if ( verticalRow == mVerticalRow )
		return;

	mVerticalRow = verticalRow;
	if ( mVerticalRow ) {
		mHorizontalHeight = getSize().getHeight();
	} else {
		setHeight( mHorizontalHeight );
	}
	getTextView()->setMaxWidthEq( "" );
	if ( mVerticalRow ) {
		getTextView()->setHorizontalAlignment( UIHorizontalAlignment::Start );
	} else {
		getTextView()->setHorizontalAlign( getHorizontalAlign() );
	}
	setExpandTextView( mVerticalRow );
	updateTab();
}

Node* UITab::getOwnedWidget() const {
	return mOwnedWidget;
}

void UITab::setOwnedWidget( Node* ownedWidget ) {
	mOwnedWidget = ownedWidget;

	UITabWidget* tTabW = getTabWidget();

	if ( NULL != tTabW ) {
		tTabW->refreshOwnedWidget( this );

		if ( NULL == tTabW->mTabSelected )
			tTabW->setTabSelected( this );
	}
}

void UITab::setTabSelected() {
	if ( getTabWidget() )
		getTabWidget()->setTabSelected( this );
}

}} // namespace EE::UI
