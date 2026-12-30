#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/uidensityreflow.hpp>
#include <eepp/ui/uilistview.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uithememanager.hpp>

#include <algorithm>

namespace EE { namespace UI {

class TabsModel final : public Model {
  public:
	static std::shared_ptr<TabsModel> create( const std::deque<UITab*>& data, bool invertView ) {
		return std::make_shared<TabsModel>( data, invertView );
	}

	explicit TabsModel( const std::deque<UITab*>& data, bool invertView ) :
		mData( data ), mInvertView( invertView ) {}

	virtual ~TabsModel() {}

	virtual size_t rowCount( const ModelIndex& ) const { return mData.size(); }

	virtual size_t columnCount( const ModelIndex& ) const { return 1; }

	virtual std::string columnName( const size_t& ) const { return "Data"; }

	virtual ModelIndex index( int row, int column, const ModelIndex& parent = ModelIndex() ) const {
		if ( row >= (int)rowCount( parent ) || column >= (int)columnCount( parent ) )
			return {};
		return Model::index( row, column, parent );
	}

	virtual Variant data( const ModelIndex& index, ModelRole role = ModelRole::Display ) const {
		if ( role == ModelRole::Display )
			return mInvertView ? Variant( mData[mData.size() - 1 - index.row()]->getText() )
							   : Variant( mData[index.row()]->getText() );
		return {};
	}

	bool invertedView() const { return mInvertView; }

  private:
	const std::deque<UITab*>& mData;
	bool mInvertView{ false };
};

// Minimum width of the panes of Left/Right tabs, and the width they need to fit with the separator.
static constexpr const char* SidePaneMinWidth = "64dp";
static constexpr Float SidePanesFitWidth = 132.f;

static const char* tabPositionClass( UITabWidget::TabPosition position ) {
	switch ( position ) {
		case UITabWidget::TabPosition::Bottom:
			return "tabs-bottom";
		case UITabWidget::TabPosition::Left:
			return "tabs-left";
		case UITabWidget::TabPosition::Right:
			return "tabs-right";
		case UITabWidget::TabPosition::Top:
		default:
			return "tabs-top";
	}
}

static const char* tabOrientationClass( UITabWidget::TabPosition position ) {
	return position == UITabWidget::TabPosition::Left || position == UITabWidget::TabPosition::Right
			   ? "tabs-vertical"
			   : "tabs-horizontal";
}

UITabWidget* UITabWidget::New() {
	return eeNew( UITabWidget, () );
}

UITabWidget* UITabWidget::fromOwnedNode( const Node* node ) {
	Node* container = node ? node->getParent() : nullptr;
	Node* parent = container ? container->getParent() : nullptr;
	// Left/Right tabs keep the container inside the internal splitter.
	if ( parent && parent->isType( UI_TYPE_SPLITTER ) )
		parent = parent->getParent();
	if ( parent && parent->isType( UI_TYPE_TABWIDGET ) &&
		 parent->asType<UITabWidget>()->getContainerNode() == container ) {
		return parent->asType<UITabWidget>();
	}
	return nullptr;
}

UITabWidget::UITabWidget() :
	UIWidget( "tabwidget" ),
	mNodeContainer( NULL ),
	mTabBar( NULL ),
	mTabScroll( NULL ),
	mTabSelected( NULL ),
	mTabSelectedIndex( eeINDEX_NOT_FOUND ),
	mHideTabBarOnSingleTab( false ),
	mHideTabBar( false ),
	mAllowRearrangeTabs( false ),
	mAllowDragAndDropTabs( false ),
	mAllowSwitchTabsInEmptySpaces( false ),
	mDroppableHoveringColorWasSet( false ),
	mTabVerticalDragResistance( PixelDensity::dpToPx( DefaultTabDragResistance ) ) {
	mFlags |= UI_SCROLLABLE;
	setHorizontalAlign( UI_HALIGN_CENTER );
	setClipType( ClipType::ContentBox );
	addClass( tabPositionClass( mTabPosition ) );
	addClass( tabOrientationClass( mTabPosition ) );

	mTabBar = UIWidget::NewWithTag( "tabwidget::tabbar" );
	mTabBar->setPixelsSize( mSize.getWidth(), mStyleConfig.TabHeight )
		->setParent( this )
		->setPosition( 0, 0 );

	mNodeContainer = UIWidget::NewWithTag( "tabwidget::container" );
	mNodeContainer
		->setPixelsSize( mSize.getWidth(),
						 mSize.getHeight() - PixelDensity::dpToPx( mStyleConfig.TabHeight ) )
		->setParent( this )
		->setPosition( 0, mStyleConfig.TabHeight );

	mTabBar->on( Event::OnPaddingChange, [this]( const Event* ) {
		if ( isExpandingTabs() )
			orderTabs();
	} );

	createTabScroll();

	onSizeChange();

	applyDefaultTheme();
}

void UITabWidget::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	UIWidget::onBeforePixelDensityReflow( reflow );
	reflow.restoreAfterLayout( [this]( const UIDensityReflow& ) {
		// Measure the tab contents after their fonts, icons, and margins have been rebuilt.
		mPositioningTabs = true;
		for ( auto* tab : mTabs ) {
			tab->onAutoSize();
			tab->updateLayout();
		}
		mPositioningTabs = false;
		onSizeChange();
	} );
}

void UITabWidget::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIWidget::onPixelDensityChange( oldDensity, newDensity );
	if ( mDensityDefaultDragResistance )
		mTabVerticalDragResistance = PixelDensity::dpToPx( DefaultTabDragResistance );
	onSizeChange();
}

UITabWidget::~UITabWidget() {
	if ( mCurrentMenu ) {
		mCurrentMenu->clearEventListener();
		mCurrentMenu = nullptr;
	}
}

Uint32 UITabWidget::getType() const {
	return UI_TYPE_TABWIDGET;
}

bool UITabWidget::isType( const Uint32& type ) const {
	return UITabWidget::getType() == type ? true : UIWidget::isType( type );
}

void UITabWidget::setTheme( UITheme* theme ) {
	UIWidget::setTheme( theme );

	mTabBar->setThemeSkin( theme, "tabwidget" );

	mNodeContainer->setThemeSkin( theme, "tabbar" );

	if ( 0 == mStyleConfig.TabHeight ) {
		UISkin* tSkin = theme->getSkin( "tab" );

		if ( NULL != tSkin ) {
			Sizef tSize1 = getSkinSize( tSkin );
			Sizef tSize2 = getSkinSize( tSkin, UIState::StateFlagSelected );

			mStyleConfig.TabHeight = eemax( tSize1.getHeight(), tSize2.getHeight() );

			setContainerSize();
			orderTabs();
		}
	}

	onThemeLoaded();
}

void UITabWidget::onThemeLoaded() {
	onSizeChange();

	UIWidget::onThemeLoaded();
}

bool UITabWidget::isTabBarHidden() const {
	return mHideTabBar || ( getTabCount() < 2 && mHideTabBarOnSingleTab );
}

void UITabWidget::createTabScroll() {
	// A scrollbar keeps sizes of its orientation that don't apply to the other one, so a change of
	// orientation replaces it.
	if ( mTabScroll ) {
		mEventConnections.clear();
		mTabScroll->setVisible( false );
		mTabScroll->setEnabled( false );
		mTabScroll->close();
	}

	const bool vertical = isTabBarVertical();
	mTabScroll = vertical ? UIScrollBar::NewVerticalWithTag( "scrollbarmini" )
						  : UIScrollBar::NewHorizontalWithTag( "scrollbarmini" );
	mTabScroll->setParent( mTabBar );
	mTabScroll->setLayoutSizePolicy( vertical ? SizePolicy::WrapContent : SizePolicy::Fixed,
									 vertical ? SizePolicy::Fixed : SizePolicy::WrapContent );
	mEventConnections +=
		mTabScroll->connect( Event::OnSizeChange, [this]( const Event* ) { updateScrollBar(); } );
	mEventConnections +=
		mTabScroll->connect( Event::OnValueChange, [this]( const Event* ) { updateScroll(); } );
}

bool UITabWidget::isSideTabBarCollapsed() const {
	// A widget's minimum size always wins over the size the splitter gives it, so when the panes
	// don't fit they would push the content out of the widget. The content takes priority.
	return isTabBarHidden() || mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right <
								   PixelDensity::dpToPx( SidePanesFitWidth );
}

void UITabWidget::createInternalSplitter() {
	mInternalSplitter = UISplitter::New();
	mTabBarViewport = UIWidget::NewWithTag( "tabwidget::viewport" );
	mInternalSplitter->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	// A hidden tab bar collapses its pane to a 0dp edge partition, which also hides the divider.
	mInternalSplitter->setAlwaysShowSplitter( false );
	mInternalSplitter->setHideSplitterOnEdge( true );
	mInternalSplitter->setParent( this );
	mTabBarViewport->setClipType( ClipType::ContentBox );
	mTabBarViewport->setParent( mInternalSplitter );
	mTabBar->setParent( mTabBarViewport );
	mTabBar->setPixelsPosition( 0, 0 );
	mNodeContainer->setParent( mInternalSplitter );

	// A separator drag resizes the panes without resizing this widget.
	mTabBarViewport->on( Event::OnSizeChange, [this]( const Event* ) {
		posTabs();
		updateScroll( true );
	} );
	mContainerSizeCb = mNodeContainer->on( Event::OnSizeChange, [this]( const Event* ) {
		// Hidden pages are sized when they're selected: a drag must not resize all of them.
		refreshOwnedWidget( mTabSelected );
	} );
	mInternalSplitter->on( Event::OnValueChange, [this]( const Event* ) {
		mTabBarWidth = mInternalSplitter->getSplitPartition().getValue();
		sendCommonEvent( Event::OnValueChange );
	} );
}

void UITabWidget::removeInternalSplitter() {
	mNodeContainer->removeEventListener( mContainerSizeCb );
	mContainerSizeCb = 0;
	// Clearing the equation doesn't clear the minimum size that it resolved to.
	mNodeContainer->setMinWidthEq( "" );
	mNodeContainer->setMinWidth( 0 );
	mInternalSplitter->setResizable( false );
	mTabBar->setParent( this );
	mNodeContainer->setParent( this );
	// The viewport closes with the splitter, that can remain until the end of the tick.
	mInternalSplitter->setVisible( false );
	mInternalSplitter->setEnabled( false );
	mInternalSplitter->close();
	mInternalSplitter = nullptr;
	mTabBarViewport = nullptr;
}

void UITabWidget::updateInternalSplitterOrder() {
	const bool left = mTabPosition == TabPosition::Left;
	if ( mInternalSplitter->getFirstWidget() != ( left ? mTabBarViewport : mNodeContainer ) )
		mInternalSplitter->swap();
	mInternalSplitter->setPartitionOrigin( left ? UISplitter::PartitionOrigin::Start
												: UISplitter::PartitionOrigin::End );
}

void UITabWidget::updateInternalSplitterLayout() {
	const bool collapsed = isSideTabBarCollapsed();
	mTabBarViewport->setVisible( !collapsed );
	mTabBarViewport->setEnabled( !collapsed );
	mTabBar->setVisible( !collapsed );
	mTabBar->setEnabled( !collapsed );
	mTabBarViewport->setMinWidthEq( collapsed ? "" : SidePaneMinWidth );
	mNodeContainer->setMinWidthEq( collapsed ? "" : SidePaneMinWidth );
	if ( collapsed ) {
		mTabBarViewport->setMinWidth( 0 );
		mNodeContainer->setMinWidth( 0 );
	}
	mInternalSplitter->setPixelsPosition( mPaddingPx.Left, mPaddingPx.Top );
	mInternalSplitter->setPixelsSize( mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
									  mSize.getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );

	// A collapsing bar takes its separator away, so a drag can't keep owning the layout.
	if ( collapsed )
		mInternalSplitter->cancelSeparatorDrag();

	// While dragging, the separator owns the partition and the layout of the panes.
	if ( mInternalSplitter->isSeparatorDragging() )
		return;

	mInternalSplitter->setSplitPartition(
		StyleSheetLength( collapsed ? 0.f : mTabBarWidth, StyleSheetLength::Dp ) );
	if ( mInternalSplitter->isLayoutDirty() )
		mInternalSplitter->updateLayout();
}

void UITabWidget::setContainerSize() {
	if ( isTabBarVertical() ) {
		updateInternalSplitterLayout();
		return;
	}

	if ( isTabBarHidden() ) {
		mTabBar->setVisible( false );
		mTabBar->setEnabled( false );
		mNodeContainer->setPosition( mPadding.Left, mPadding.Top );
		Sizef s( mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
				 mSize.getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );
		if ( s != mNodeContainer->getPixelsSize() ) {
			mNodeContainer->setPixelsSize( s );

			// Hidden pages are sized when they're selected.
			refreshOwnedWidget( mTabSelected );
		}
	} else {
		mTabBar->setVisible( true );
		mTabBar->setEnabled( true );
		Float totalTabsWidth = getTabsExtent() + mPaddingPx.Left + mPaddingPx.Right;
		Float totalSize = totalTabsWidth > mSize.getWidth() ? totalTabsWidth : mSize.getWidth();
		mTabBar->setPixelsSize( totalSize - mPaddingPx.Left - mPaddingPx.Right,
								PixelDensity::dpToPx( mStyleConfig.TabHeight ) );
		if ( mTabPosition == TabPosition::Bottom ) {
			mTabBar->setPixelsPosition( mPaddingPx.Left,
										mSize.getHeight() - mPaddingPx.Bottom -
											PixelDensity::dpToPx( mStyleConfig.TabHeight ) );
			mNodeContainer->setPosition( mPadding.Left, mPadding.Top );
		} else {
			mTabBar->setPixelsPosition( mPaddingPx.Left, mPaddingPx.Top );
			mNodeContainer->setPosition( mPadding.Left, mPadding.Top + mStyleConfig.TabHeight );
		}
		Sizef s( mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
				 mSize.getHeight() - PixelDensity::dpToPx( mStyleConfig.TabHeight ) -
					 mPaddingPx.Top - mPaddingPx.Bottom );
		if ( s != mNodeContainer->getPixelsSize() ) {
			mNodeContainer->setPixelsSize( s );

			// Hidden pages are sized when they're selected.
			refreshOwnedWidget( mTabSelected );
		}
	}
}

const UITabWidget::StyleConfig& UITabWidget::getStyleConfig() const {
	return mStyleConfig;
}

void UITabWidget::setStyleConfig( const StyleConfig& styleConfig ) {
	Uint32 tabWidgetHeight = mStyleConfig.TabHeight;
	mStyleConfig = styleConfig;
	mStyleConfig.TabHeight = tabWidgetHeight;
	updateClosableClass();
	updateTabs();
	orderTabs();
}

std::string UITabWidget::getPropertyString( const PropertyDefinition* propertyDef,
											const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::MaxTextLength:
			return String::toString( getMaxTextLength() );
		case PropertyId::MinTabWidth:
			return getMinTabWidth();
		case PropertyId::MaxTabWidth:
			return getMaxTabWidth();
		case PropertyId::TabClosable:
			return getTabsClosable() ? "true" : "false";
		case PropertyId::TabExpand:
			return getTabsExpand() ? "true" : "false";
		case PropertyId::TabsEdgesDiffSkin:
			return getSpecialBorderTabs() ? "true" : "false";
		case PropertyId::TabSeparation:
			return String::fromFloat( getTabSeparation(), "dp" );
		case PropertyId::TabHeight:
			return String::fromFloat( getTabsHeight(), "dp" );
		case PropertyId::TabBarHideOnSingleTab:
			return getHideTabBarOnSingleTab() ? "true" : "false";
		case PropertyId::TabBarAllowRearrange:
			return getAllowRearrangeTabs() ? "true" : "false";
		case PropertyId::TabBarAllowDragAndDrop:
			return allowDragAndDropTabs() ? "true" : "false";
		case PropertyId::TabAllowSwitchTabsInEmptySpaces:
			return getAllowSwitchTabsInEmptySpaces() ? "true" : "false";
		case PropertyId::TabCloseButtonVisible:
			return getTabCloseButtonVisible() ? "true" : "false";
		case PropertyId::TabPosition:
			return tabPositionToString( getTabPosition() );
		case PropertyId::TabBarWidth:
			return String::fromFloat( getTabBarWidth(), "dp" );
		case PropertyId::DroppableHoveringColor:
			return !mDroppableHoveringColorWasSet
					   ? UIWidget::getPropertyString( propertyDef, propertyIndex )
					   : getDroppableHoveringColor().toHexString();
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UITabWidget::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::MaxTextLength,
				   PropertyId::MinTabWidth,
				   PropertyId::MaxTabWidth,
				   PropertyId::TabClosable,
				   PropertyId::TabExpand,
				   PropertyId::TabsEdgesDiffSkin,
				   PropertyId::TabSeparation,
				   PropertyId::TabHeight,
				   PropertyId::TabBarHideOnSingleTab,
				   PropertyId::TabBarAllowRearrange,
				   PropertyId::TabBarAllowDragAndDrop,
				   PropertyId::TabAllowSwitchTabsInEmptySpaces,
				   PropertyId::DroppableHoveringColor,
				   PropertyId::TabCloseButtonVisible,
				   PropertyId::TabPosition,
				   PropertyId::TabBarWidth };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UITabWidget::isDrawInvalidator() const {
	return true;
}

void UITabWidget::invalidate( Node* invalidator ) {
	// Only invalidate if the invalidator is actually visible in the current active tab.
	if ( NULL != invalidator ) {
		if ( invalidator == mTabScroll || mTabScroll->inParentTreeOf( invalidator ) ) {
			if ( NULL != mNodeDrawInvalidator ) {
				mNodeDrawInvalidator->invalidate( this );
			} else if ( NULL != mSceneNode ) {
				mSceneNode->invalidate( this );
			}
		} else if ( invalidator == mNodeContainer || invalidator == mTabBar ||
					invalidator == mTabSwitcher || mTabBar->inParentTreeOf( invalidator ) ) {
			mNodeDrawInvalidator->invalidate( mNodeContainer );
		} else if ( invalidator->getParent() == mNodeContainer ) {
			if ( invalidator->isVisible() )
				mNodeDrawInvalidator->invalidate( mNodeContainer );
		} else if ( mInternalSplitter && ( invalidator == mInternalSplitter ||
										   invalidator->getParent() == mInternalSplitter ) ) {
			// The separator and the viewport are outside of both the tab bar and the container.
			if ( NULL != mNodeDrawInvalidator ) {
				mNodeDrawInvalidator->invalidate( this );
			} else if ( NULL != mSceneNode ) {
				mSceneNode->invalidate( this );
			}
		} else {
			Node* container = invalidator->getParent();
			while ( container->getParent() != NULL && container->getParent() != mNodeContainer ) {
				container = container->getParent();
			}
			if ( container->getParent() == mNodeContainer && container->isVisible() ) {
				mNodeDrawInvalidator->invalidate( mNodeContainer );
			}
		}
	} else if ( NULL != mNodeDrawInvalidator ) {
		mNodeDrawInvalidator->invalidate( this );
	} else if ( NULL != mSceneNode ) {
		mSceneNode->invalidate( this );
	}
}

bool UITabWidget::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::MaxTextLength:
			setMaxTextLength( attribute.asUint( 1 ) );
			break;
		case PropertyId::MinTabWidth:
			setMinTabWidth( attribute.value() );
			break;
		case PropertyId::MaxTabWidth:
			setMaxTabWidth( attribute.value() );
			break;
		case PropertyId::TabClosable:
			setTabsClosable( attribute.asBool() );
			break;
		case PropertyId::TabExpand:
			setTabsExpand( attribute.asBool() );
			break;
		case PropertyId::TabsEdgesDiffSkin:
			setTabsEdgesDiffSkins( attribute.asBool() );
			break;
		case PropertyId::TabSeparation:
			setTabSeparation( attribute.asDpDimension( this ) );
			break;
		case PropertyId::TabHeight:
			setTabsHeight( attribute.asDpDimension( this ) );
			break;
		case PropertyId::TabBarHideOnSingleTab:
			setHideTabBarOnSingleTab( attribute.asBool() );
			break;
		case PropertyId::TabBarAllowRearrange:
			setAllowRearrangeTabs( attribute.asBool() );
			break;
		case PropertyId::TabBarAllowDragAndDrop:
			setAllowDragAndDropTabs( attribute.asBool() );
			break;
		case PropertyId::TabAllowSwitchTabsInEmptySpaces:
			setAllowSwitchTabsInEmptySpaces( attribute.asBool() );
			break;
		case PropertyId::TabCloseButtonVisible:
			setTabCloseButtonVisible( attribute.asBool() );
			break;
		case PropertyId::TabPosition:
			setTabPosition( tabPositionFromString( attribute.value() ) );
			break;
		case PropertyId::TabBarWidth:
			setTabBarWidth( attribute.asDpDimension( this ) );
			break;
		case PropertyId::DroppableHoveringColor:
			setDroppableHoveringColor( attribute.asColor() );
			break;
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

Float UITabWidget::getTabSeparation() const {
	return mStyleConfig.TabSeparation;
}

void UITabWidget::setTabSeparation( const Float& tabSeparation ) {
	if ( tabSeparation != mStyleConfig.TabSeparation ) {
		mStyleConfig.TabSeparation = tabSeparation;
		if ( isExpandingTabs() )
			orderTabs();
		else
			posTabs();
	}
}

Uint32 UITabWidget::getMaxTextLength() const {
	return mStyleConfig.MaxTextLength;
}

void UITabWidget::setMaxTextLength( const Uint32& maxTextLength ) {
	if ( maxTextLength != mStyleConfig.MaxTextLength ) {
		mStyleConfig.MaxTextLength = maxTextLength;
		updateTabs();
		invalidateDraw();
	}
}

std::string UITabWidget::getMinTabWidth() const {
	return mStyleConfig.MinTabWidth;
}

void UITabWidget::setMinTabWidth( const std::string& minTabWidth ) {
	if ( minTabWidth != mStyleConfig.MinTabWidth ) {
		mStyleConfig.MinTabWidth = minTabWidth;
		updateTabs();
		if ( isExpandingTabs() )
			orderTabs();
		invalidateDraw();
	}
}

std::string UITabWidget::getMaxTabWidth() const {
	return mStyleConfig.MaxTabWidth;
}

void UITabWidget::setMaxTabWidth( const std::string& maxTabWidth ) {
	if ( maxTabWidth != mStyleConfig.MaxTabWidth ) {
		mStyleConfig.MaxTabWidth = maxTabWidth;
		updateTabs();
		invalidateDraw();
	}
}

bool UITabWidget::getTabsClosable() const {
	return mStyleConfig.TabsClosable;
}

void UITabWidget::setTabsClosable( bool tabsClosable ) {
	if ( mStyleConfig.TabsClosable != tabsClosable ) {
		mStyleConfig.TabsClosable = tabsClosable;
		updateClosableClass();
		updateTabs();
		invalidateDraw();
	}
}

bool UITabWidget::getTabsExpand() const {
	return mStyleConfig.TabsExpand;
}

void UITabWidget::setTabsExpand( bool expand ) {
	if ( mStyleConfig.TabsExpand != expand ) {
		mStyleConfig.TabsExpand = expand;
		updateTabs();
		orderTabs();
	}
}

bool UITabWidget::getTabCloseButtonVisible() const {
	return mStyleConfig.TabCloseButtonVisible;
}

void UITabWidget::setTabCloseButtonVisible( bool visible ) {
	if ( mStyleConfig.TabCloseButtonVisible != visible ) {
		mStyleConfig.TabCloseButtonVisible = visible;
		updateTabs();
		invalidateDraw();
	}
}

bool UITabWidget::getSpecialBorderTabs() const {
	return mStyleConfig.TabsEdgesDiffSkins;
}

void UITabWidget::setTabsEdgesDiffSkins( bool diffSkins ) {
	if ( mStyleConfig.TabsEdgesDiffSkins != diffSkins ) {
		mStyleConfig.TabsEdgesDiffSkins = diffSkins;
		applyThemeToTabs();
	}
}

void UITabWidget::setTabsHeight( const Float& height ) {
	if ( height != mStyleConfig.TabHeight ) {
		mStyleConfig.TabHeight = height;
		setContainerSize();
		orderTabs();
		updateScrollBar();
	}
}

Float UITabWidget::getTabsHeight() const {
	return mStyleConfig.TabHeight;
}

void UITabWidget::setTabPosition( TabPosition position ) {
	if ( position == mTabPosition )
		return;

	const char* previousClass = tabPositionClass( mTabPosition );
	const char* previousOrientationClass = tabOrientationClass( mTabPosition );
	const bool wasVertical = isTabBarVertical();
	mTabPosition = position;
	const bool vertical = isTabBarVertical();

	if ( vertical != wasVertical ) {
		if ( vertical ) {
			createInternalSplitter();
		} else {
			removeInternalSplitter();
		}
		createTabScroll();
	}

	if ( vertical )
		updateInternalSplitterOrder();

	removeClass( previousClass );
	if ( vertical != wasVertical )
		removeClass( previousOrientationClass );
	addClass( tabPositionClass( mTabPosition ) );
	addClass( tabOrientationClass( mTabPosition ) );

	orderTabs();
}

void UITabWidget::setTabBarWidth( Float widthDp ) {
	if ( widthDp != mTabBarWidth ) {
		mTabBarWidth = widthDp;
		setContainerSize();
	}
}

void UITabWidget::posTabRows() {
	if ( isSideTabBarCollapsed() )
		return;

	const Sizef viewportSize( mTabBarViewport->getPixelsSize() );
	Float y = mTabBar->getPixelsPadding().Top;

	// Each row resizing itself would reorder every tab.
	mPositioningTabs = true;
	for ( UITab* tab : mTabs ) {
		const Float rowHeight = mStyleConfig.TabHeight != 0
									? PixelDensity::dpToPx( mStyleConfig.TabHeight )
									: tab->getPixelsSize().getHeight();
		if ( tab->getPixelsSize() != Sizef( viewportSize.getWidth(), rowHeight ) )
			tab->setPixelsSize( viewportSize.getWidth(), rowHeight );
		if ( !tab->isDragging() )
			tab->setPixelsPosition( 0, y );
		y += rowHeight + getTabSeparationPixels();
	}
	mPositioningTabs = false;

	mTabBar->setPixelsSize( viewportSize.getWidth(),
							eemax( viewportSize.getHeight(), getTabsExtent() ) );

	updateScrollBar();
}

void UITabWidget::posTabs() {
	if ( isTabBarVertical() ) {
		posTabRows();
		return;
	}

	Int32 x = 0;
	Int32 y = 0;
	Int32 alignOffset = 0;
	Uint32 tabsWidth = 0;

	if ( !mTabs.empty() ) {
		for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
			tabsWidth += mTabs[i]->getPixelsSize().getWidth() + getTabSeparationPixels();
		}

		tabsWidth -= getTabSeparationPixels();
	}

	const bool expand = isExpandingTabs();
	const Rectf& barPadding = mTabBar->getPixelsPadding();
	if ( expand )
		tabsWidth += barPadding.Left + barPadding.Right;

	// Tab 0 sits at the inline-start edge. In RTL the strip is laid out as its LTR mirror image:
	// offsets are computed with the mirrored alignment and every tab is reflected inside the
	// strip, which is at least as wide as all the tabs so overflow scrolls toward the left.
	const bool rtl = isRTL();
	const Float stripWidth = eemax<Float>(
		getPixelsSize().getWidth() - mPaddingPx.Left - mPaddingPx.Right, (Float)tabsWidth );
	Uint32 halign = Font::getHorizontalAlign( mFlags );
	if ( rtl )
		halign = mirrorHorizontalAlignFlags( halign );

	// Tabs that fill the bar have no alignment: they start after its padding.
	if ( expand ) {
		halign = UI_HALIGN_LEFT;
		x = rtl ? barPadding.Right : barPadding.Left;
	}

	switch ( halign ) {
		case UI_HALIGN_LEFT:
			alignOffset = 0;
			break;
		case UI_HALIGN_CENTER:
			alignOffset = ( getPixelsSize().getWidth() - tabsWidth ) / 2;
			break;
		case UI_HALIGN_RIGHT:
			alignOffset = getSize().getWidth() - tabsWidth;
			break;
	}

	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		switch ( Font::getVerticalAlign( mFlags ) ) {
			case UI_VALIGN_BOTTOM:
				y = PixelDensity::dpToPx( mStyleConfig.TabHeight ) -
					mTabs[i]->getPixelsSize().getHeight();
				break;
			case UI_VALIGN_TOP:
				y = 0;
				break;
			case UI_VALIGN_CENTER:
				y = ( PixelDensity::dpToPx( mStyleConfig.TabHeight ) -
					  mTabs[i]->getPixelsSize().getHeight() ) /
					2;
				break;
		}

		if ( !mTabs[i]->isDragging() ) {
			if ( rtl ) {
				mTabs[i]->setPixelsPosition(
					stripWidth - ( alignOffset + x ) - mTabs[i]->getPixelsSize().getWidth(), y );
			} else {
				mTabs[i]->setPixelsPosition( alignOffset + x, y );
			}
		}

		x += mTabs[i]->getPixelsSize().getWidth() + getTabSeparationPixels();

		if ( mStyleConfig.TabHeight != 0 && mTabs[i]->getPixelsSize().getHeight() == 0 ) {
			( mTabs[i] )->setPixelsHeight( PixelDensity::dpToPx( mStyleConfig.TabHeight ) );
		}
	}

	updateScrollBar();
}

void UITabWidget::zorderTabs() {
	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		mTabs[i]->toBack();
		mTabs[i]->removeClass( "next" );
		mTabs[i]->removeClass( "prev" );
	}

	if ( NULL != mTabSelected ) {
		mTabSelected->toFront();
		if ( mTabSelectedIndex > 0 )
			mTabs[mTabSelectedIndex - 1]->addClass( "prev" );
		if ( mTabSelectedIndex + 1 < mTabs.size() )
			mTabs[mTabSelectedIndex + 1]->addClass( "next" );
	}

	mTabScroll->toFront();
}

void UITabWidget::orderTabs() {
	for ( UITab* tab : mTabs )
		tab->setVerticalRow( isTabBarVertical() );

	applyThemeToTabs();

	updateExpandedTabs();

	setContainerSize();

	zorderTabs();

	posTabs();

	updateScroll( true );

	invalidateDraw();
}

void UITabWidget::updateTabs() {
	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		mTabs[i]->updateTab();
	}
}

UITab* UITabWidget::createTab( const String& text, UINode* nodeOwned, DrawablePtr icon ) {
	UITab* tab = UITab::New();
	tab->setParent( mTabBar );
	tab->setFlags( UI_VALIGN_CENTER | UI_HALIGN_CENTER | UI_AUTO_SIZE );
	tab->setIcon( std::move( icon ) );
	tab->setText( text );
	tab->setVisible( true );
	tab->setEnabled( true );
	tab->setOwnedWidget( nodeOwned );
	tab->reloadStyle( true, true, false );
	nodeOwned->setParent( mNodeContainer );
	nodeOwned->setVisible( false );
	nodeOwned->setEnabled( true );

	if ( nodeOwned->isWidget() ) {
		UIWidget* widgetOwned = static_cast<UIWidget*>( nodeOwned );

		widgetOwned->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	return tab;
}

UITab* UITabWidget::add( const String& text, UINode* nodeOwned, DrawablePtr icon ) {
	UITab* tab = createTab( text, nodeOwned, std::move( icon ) );
	add( tab );
	return tab;
}

UITabWidget* UITabWidget::add( UITab* tab ) {
	tab->setParent( mTabBar );
	refreshOwnedWidget( tab );

	mTabs.push_back( tab );
	tab->updateTab();

	if ( NULL == mTabSelected ) {
		setTabSelected( tab );
	} else {
		orderTabs();
	}

	TabEvent tabEvent( this, tab, getTabIndex( tab ), Event::OnTabAdded );
	sendEvent( &tabEvent );

	return this;
}

UITab* UITabWidget::getTabFromOwnedWidget( const UIWidget* widget ) {
	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		if ( mTabs[i]->isType( UI_TYPE_TAB ) ) {
			UITab* tTab = mTabs[i]->asType<UITab>();

			if ( tTab->getOwnedWidget() == widget )
				return tTab;
		}
	}
	return nullptr;
}

UITab* UITabWidget::getTab( const Uint32& index ) {
	eeASSERT( index < mTabs.size() );
	return mTabs[index];
}

UITab* UITabWidget::getTab( const String& text ) {
	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		if ( mTabs[i]->isType( UI_TYPE_TAB ) ) {
			UITab* tTab = mTabs[i]->asType<UITab>();

			if ( tTab->getText() == text )
				return tTab;
		}
	}

	return NULL;
}

UITab* UITabWidget::getTabById( const std::string& text ) {
	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		if ( mTabs[i]->isType( UI_TYPE_TAB ) ) {
			UITab* tTab = mTabs[i]->asType<UITab>();
			if ( tTab->getId() == text )
				return tTab;
		}
	}
	return nullptr;
}

Uint32 UITabWidget::getTabIndex( UITab* tab ) {
	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		if ( mTabs[i] == tab )
			return i;
	}

	return eeINDEX_NOT_FOUND;
}

Uint32 UITabWidget::getTabCount() const {
	return mTabs.size();
}

void UITabWidget::removeTab( const Uint32& index, bool destroyOwnedNode, bool immediateClose,
							 FocusTabBehavior focusTabBehavior ) {
	removeTab( index, destroyOwnedNode, true, immediateClose, focusTabBehavior );
}

void UITabWidget::updateTabSelected( FocusTabBehavior tabBehavior ) {
	if ( tabBehavior == FocusTabBehavior::Default )
		tabBehavior = mFocusTabBehavior;

	if ( tabBehavior == FocusTabBehavior::Closest ) {
		if ( !mTabs.empty() ) {
			if ( mTabSelectedIndex < mTabs.size() ) {
				setTabSelected( mTabs[mTabSelectedIndex] );
			} else {
				if ( mTabSelectedIndex > 0 && mTabSelectedIndex - 1 < mTabs.size() ) {
					setTabSelected( mTabs[mTabSelectedIndex - 1] );
				} else {
					setTabSelected( mTabs[0] );
				}
			}
		} else {
			mTabSelected = NULL;
			mTabSelectedIndex = eeINDEX_NOT_FOUND;
		}
	} else {
		if ( !mFocusHistory.empty() ) {
			do {
				auto tab = mFocusHistory.back();
				mFocusHistory.pop_back();
				if ( eeINDEX_NOT_FOUND != getTabIndex( tab ) ) {
					setTabSelected( tab );
					return;
				}
			} while ( !mFocusHistory.empty() );
			return ( updateTabSelected( FocusTabBehavior::Closest ) );
		}
		mTabSelected = NULL;
		mTabSelectedIndex = eeINDEX_NOT_FOUND;
	}
}

void UITabWidget::insertFocusHistory( UITab* tab ) {
	eraseFocusHistory( tab );
	mFocusHistory.push_back( tab );
}

void UITabWidget::eraseFocusHistory( UITab* tab ) {
	auto it = std::find( mFocusHistory.begin(), mFocusHistory.end(), tab );
	while ( it != mFocusHistory.end() ) {
		if ( it != mFocusHistory.end() )
			mFocusHistory.erase( it );
		it = std::find( mFocusHistory.begin(), mFocusHistory.end(), tab );
	};
}

void UITabWidget::removeTab( const Uint32& index, bool destroyOwnedNode, bool destroyTab,
							 bool immediateClose, FocusTabBehavior focusTabBehavior ) {
	eeASSERT( index < mTabs.size() );

	UITab* tab = mTabs[index];

	eraseFocusHistory( tab );

	if ( destroyTab && !immediateClose ) {
		tab->close();
		tab->setVisible( false );
		tab->setEnabled( false );
	}

	if ( destroyOwnedNode && !immediateClose ) {
		tab->getOwnedWidget()->close();
		tab->getOwnedWidget()->setVisible( false );
		tab->getOwnedWidget()->setEnabled( false );
	}

	mTabs.erase( mTabs.begin() + index );

	if ( index == mTabSelectedIndex ) {
		updateTabSelected( focusTabBehavior );
	} else {
		mTabSelectedIndex = getTabIndex( mTabSelected );
	}

	orderTabs();

	updateScrollBar();
	updateScroll();

	TabEvent tabEvent( this, tab, index, Event::OnTabClosed );
	sendEvent( &tabEvent );

	if ( destroyOwnedNode && immediateClose ) {
		eeDelete( tab->getOwnedWidget() );
	}

	if ( destroyTab && immediateClose ) {
		eeSAFE_DELETE( tab );
	}
}

void UITabWidget::removeTab( UITab* tab, bool destroyOwnedNode, bool immediateClose,
							 FocusTabBehavior focusTabBehavior ) {
	removeTab( getTabIndex( tab ), destroyOwnedNode, true, immediateClose, focusTabBehavior );
}

void UITabWidget::removeTab( UITab* tab, bool destroyOwnedNode, bool destroyTab,
							 bool immediateClose, FocusTabBehavior focusTabBehavior ) {
	removeTab( getTabIndex( tab ), destroyOwnedNode, destroyTab, immediateClose, focusTabBehavior );
}

void UITabWidget::removeAllTabs( bool destroyOwnedNode, bool immediateClose ) {
	std::deque<UITab*> tabs = mTabs;

	if ( immediateClose ) {
		for ( Uint32 i = 0; i < tabs.size(); i++ ) {
			if ( NULL != tabs[i] ) {
				TabEvent tabEvent( this, tabs[i], i, Event::OnTabClosed );
				sendEvent( &tabEvent );
			}
		}
	}

	for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
		if ( NULL != mTabs[i] ) {
			if ( !immediateClose ) {
				mTabs[i]->close();
				mTabs[i]->setVisible( false );
				mTabs[i]->setEnabled( false );
				if ( destroyOwnedNode ) {
					mTabs[i]->getOwnedWidget()->close();
					mTabs[i]->getOwnedWidget()->setVisible( false );
					mTabs[i]->getOwnedWidget()->setEnabled( false );
				}
			} else {
				if ( destroyOwnedNode )
					eeDelete( mTabs[i]->getOwnedWidget() );
				eeDelete( mTabs[i] );
			}
		}
	}

	mTabs.clear();

	mTabSelected = NULL;
	mTabSelectedIndex = eeINDEX_NOT_FOUND;
	mFocusHistory.clear();

	orderTabs();

	if ( !immediateClose ) {
		for ( Uint32 i = 0; i < tabs.size(); i++ ) {
			if ( NULL != tabs[i] ) {
				TabEvent tabEvent( this, tabs[i], i, Event::OnTabClosed );
				sendEvent( &tabEvent );
			}
		}
	}
}

void UITabWidget::insertTab( const String& text, UINode* nodeOwned, DrawablePtr icon,
							 const Uint32& index ) {
	insertTab( createTab( text, nodeOwned, std::move( icon ) ), index );
}

void UITabWidget::insertTab( UITab* Tab, const Uint32& index ) {
	mTabs.insert( mTabs.begin() + index, Tab );

	childAddAt( Tab, index );
	Tab->updateTab();

	orderTabs();
}

UITab* UITabWidget::setTabSelected( UITab* tab ) {
	if ( NULL == tab )
		return NULL;

	if ( std::find( mTabs.begin(), mTabs.end(), tab ) == mTabs.end() )
		return NULL;

	invalidateDraw();

	if ( tab == mTabSelected ) {
		refreshOwnedWidget( tab );
		if ( tab->getOwnedWidget() )
			tab->getOwnedWidget()->setFocus();
		return tab;
	} else if ( NULL != mTabSelected ) {
		mTabSelected->unselect();

		if ( NULL != mTabSelected->getOwnedWidget() ) {
			mTabSelected->getOwnedWidget()->setVisible( false );
			mTabSelected->getOwnedWidget()->setEnabled( false );
		}
	}

	tab->select();
	insertFocusHistory( tab );

	if ( tab->getOwnedWidget() )
		tab->getOwnedWidget()->setFocus();

	Uint32 tabIndex = getTabIndex( tab );

	if ( eeINDEX_NOT_FOUND != tabIndex ) {
		mTabSelected = tab;
		mTabSelectedIndex = tabIndex;

		refreshOwnedWidget( mTabSelected );

		orderTabs();

		sendCommonEvent( Event::OnTabSelected );
		notifyAccessibilityEvent( AccessibilityEvent::SelectionChanged );
	}

	updateScroll( true );

	return tab;
}

UITab* UITabWidget::setTabSelected( const Uint32& tabIndex ) {
	if ( tabIndex < mTabs.size() ) {
		return setTabSelected( mTabs[tabIndex] );
	}
	return NULL;
}

const bool& UITabWidget::getHideTabBar() const {
	return mHideTabBar;
}

const bool& UITabWidget::getHideTabBarOnSingleTab() const {
	return mHideTabBarOnSingleTab;
}

void UITabWidget::setHideTabBarOnSingleTab( const bool& hideTabBarOnSingleTab ) {
	if ( mHideTabBarOnSingleTab != hideTabBarOnSingleTab ) {
		mHideTabBarOnSingleTab = hideTabBarOnSingleTab;
		setContainerSize();
	}
}

void UITabWidget::setHideTabBar( const bool& hideTabBar ) {
	if ( mHideTabBar != hideTabBar ) {
		mHideTabBar = hideTabBar;
		setContainerSize();
	}
}

const UITabWidget::TabTryCloseCallback& UITabWidget::getTabTryCloseCallback() const {
	return mTabTryCloseCallback;
}

void UITabWidget::setTabTryCloseCallback( const TabTryCloseCallback& tabTryCloseCallback ) {
	mTabTryCloseCallback = tabTryCloseCallback;
}

const bool& UITabWidget::getAllowRearrangeTabs() const {
	return mAllowRearrangeTabs;
}

void UITabWidget::setAllowRearrangeTabs( bool allowRearrangeTabs ) {
	if ( allowRearrangeTabs != mAllowRearrangeTabs ) {
		mAllowRearrangeTabs = allowRearrangeTabs;
		updateTabs();
	}
}

bool UITabWidget::allowDragAndDropTabs() const {
	return mAllowDragAndDropTabs;
}

void UITabWidget::setAllowDragAndDropTabs( bool allowDragAndDropTabs ) {
	mAllowDragAndDropTabs = allowDragAndDropTabs;
}

const Float& UITabWidget::getTabVerticalDragResistance() const {
	return mTabVerticalDragResistance;
}

void UITabWidget::setTabVerticalDragResistance( const Float& tabVerticalDragResistance ) {
	mDensityDefaultDragResistance = false;
	mTabVerticalDragResistance = tabVerticalDragResistance;
}

bool UITabWidget::getAllowSwitchTabsInEmptySpaces() const {
	return mAllowSwitchTabsInEmptySpaces;
}

void UITabWidget::setAllowSwitchTabsInEmptySpaces( bool allowSwitchTabsInEmptySpaces ) {
	mAllowSwitchTabsInEmptySpaces = allowSwitchTabsInEmptySpaces;
}

bool UITabWidget::acceptsDropOfWidget( const UIWidget* widget ) {
	return mAllowDragAndDropTabs && widget && UI_TYPE_TAB == widget->getType() &&
		   !isParentOf( widget ) &&
		   ( mSplitFn || widget->asConstType<UITab>()->getTabWidget() != this ) &&
		   ( !mAcceptsDropOfWidgetFn || mAcceptsDropOfWidgetFn( widget ) );
}

const Color& UITabWidget::getDroppableHoveringColor() const {
	return mDroppableHoveringColor;
}

void UITabWidget::setDroppableHoveringColor( const Color& droppableHoveringColor ) {
	mDroppableHoveringColor = droppableHoveringColor;
	mDroppableHoveringColorWasSet = true;
}

UITabWidget::FocusTabBehavior UITabWidget::getFocusTabBehavior() const {
	return mFocusTabBehavior;
}

void UITabWidget::setFocusTabBehavior( UITabWidget::FocusTabBehavior focusTabBehavior ) {
	if ( focusTabBehavior == FocusTabBehavior::Default )
		focusTabBehavior = FocusTabBehavior::Closest;
	mFocusTabBehavior = focusTabBehavior;
}

bool UITabWidget::getEnabledCreateContextMenu() const {
	return mEnabledCreateContextMenu;
}

void UITabWidget::setEnabledCreateContextMenu( bool enabledCreateContextMenu ) {
	mEnabledCreateContextMenu = enabledCreateContextMenu;
}

UIScrollBar* UITabWidget::getTabScroll() const {
	return mTabScroll;
}

void UITabWidget::refreshOwnedWidget( UITab* tab ) {
	if ( NULL != tab && NULL != tab->getOwnedWidget() ) {
		tab->getOwnedWidget()->setParent( mNodeContainer );
		tab->getOwnedWidget()->setVisible( tab == mTabSelected );
		tab->getOwnedWidget()->setEnabled( tab == mTabSelected );
		// Pages fill the container. A tab can get its page after it was added (the owns
		// property), so the policy is fixed here rather than only when adding the tab.
		if ( tab->getOwnedWidget()->isWidget() )
			tab->getOwnedWidget()->asType<UIWidget>()->setLayoutSizePolicy( SizePolicy::Fixed,
																			SizePolicy::Fixed );
		tab->getOwnedWidget()->setSize( mNodeContainer->getSize() );

		if ( tab->getOwnedWidget()->isWidget() ) {
			UIWidget* widget = static_cast<UIWidget*>( tab->getOwnedWidget() );

			widget->setPosition( widget->getLayoutMargin().Left, widget->getLayoutMargin().Top );
		} else {
			tab->getOwnedWidget()->setPosition( 0, 0 );
		}
	}
}

void UITabWidget::tryCloseTab( UITab* tab, FocusTabBehavior focusTabBehavior ) {
	if ( mTabTryCloseCallback && !mTabTryCloseCallback( tab, focusTabBehavior ) )
		return;
	removeTab( tab, true, false, focusTabBehavior );
}

bool UITabWidget::swapTabs( UITab* left, UITab* right ) {
	if ( !left || !right || left->getTabWidget() != this || right->getTabWidget() != this )
		return false;
	Uint32 leftIndex = getTabIndex( left );
	Uint32 rightIndex = getTabIndex( right );
	if ( leftIndex != eeINDEX_NOT_FOUND && rightIndex != eeINDEX_NOT_FOUND ) {
		if ( leftIndex == mTabSelectedIndex )
			mTabSelectedIndex = rightIndex;
		else if ( rightIndex == mTabSelectedIndex )
			mTabSelectedIndex = leftIndex;
		mTabs[leftIndex] = right;
		mTabs[rightIndex] = left;
		posTabs();
		zorderTabs();
		return true;
	}
	return false;
}

bool UITabWidget::moveTab( UITab* tab, Uint32 index ) {
	auto tabIndex = getTabIndex( tab );

	if ( tabIndex == eeINDEX_NOT_FOUND || mTabs.empty() )
		return false;

	if ( index >= mTabs.size() )
		index = mTabs.size() - 1;

	if ( tabIndex == index )
		return false;

	if ( tabIndex > index ) {
		while ( tabIndex > index ) {
			swapTabs( mTabs[tabIndex], mTabs[tabIndex - 1] );
			tabIndex--;
		}
	} else {
		while ( tabIndex < index ) {
			swapTabs( mTabs[tabIndex], mTabs[tabIndex + 1] );
			tabIndex++;
		}
	}

	return true;
}

void UITabWidget::setSplitFunction( SplitFunctionCb cb, Float splitEdgePercent ) {
	mSplitFn = std::move( cb );
	mSplitEdgePercent = splitEdgePercent;
}

void UITabWidget::selectPreviousTab() {
	if ( eeINDEX_NOT_FOUND != mTabSelectedIndex && mTabSelectedIndex > 0 ) {
		setTabSelected( getTab( mTabSelectedIndex - 1 ) );
	}
}

void UITabWidget::selectNextTab() {
	if ( mTabSelectedIndex + 1 < mTabs.size() ) {
		setTabSelected( getTab( mTabSelectedIndex + 1 ) );
	}
}

UITab* UITabWidget::getTabSelected() const {
	return mTabSelected;
}

Uint32 UITabWidget::getTabSelectedIndex() const {
	return mTabSelectedIndex;
}

void UITabWidget::onSizeChange() {
	updateExpandedTabs();
	setContainerSize();
	posTabs();

	if ( NULL != mTabSelected && NULL != mTabSelected->getOwnedWidget() ) {
		mTabSelected->getOwnedWidget()->setSize( mNodeContainer->getSize() );
	}

	updateScrollBar();
	updateScroll();

	UIWidget::onSizeChange();
}

void UITabWidget::onChildCountChange( Node* child, const bool& removed ) {
	if ( !removed && child != mTabBar && child != mNodeContainer && child != mTabScroll &&
		 child != mTabSwitcher && child != mInternalSplitter ) {
		if ( child->isType( UI_TYPE_TAB ) ) {
			// This must be a tab that was dragging.
			if ( std::find( mTabs.begin(), mTabs.end(), child->asType<UITab>() ) != mTabs.end() )
				return;

			UITab* tab = static_cast<UITab*>( child );

			tab->setParent( mTabBar );

			mTabs.push_back( tab );
			tab->updateTab();

			if ( NULL == mTabSelected ) {
				setTabSelected( tab );
			} else {
				orderTabs();
			}

			TabEvent tabEvent( this, tab, getTabIndex( tab ), Event::OnTabAdded );
			sendEvent( &tabEvent );
		} else {
			child->setParent( mNodeContainer );
			child->setVisible( false );
			child->setEnabled( true );
		}
	}

	UIWidget::onChildCountChange( child, removed );
}

void UITabWidget::onPaddingChange() {
	onSizeChange();

	UIWidget::onPaddingChange();
}

void UITabWidget::onClassChange() {
	// Replacing the widget classes must not lose the ones that theme the tab position.
	addClass( tabPositionClass( mTabPosition ) );
	addClass( tabOrientationClass( mTabPosition ) );
	updateClosableClass();

	UIWidget::onClassChange();
}

Uint32 UITabWidget::onMessage( const NodeMessage* msg ) {
	if ( msg->getMsg() == NodeMessage::Drop && mAllowDragAndDropTabs ) {
		const NodeDropMessage* dropMsg = static_cast<const NodeDropMessage*>( msg );
		if ( dropMsg->getDroppedNode()->isType( UI_TYPE_TAB ) &&
			 ( !mAcceptsDropOfWidgetFn ||
			   mAcceptsDropOfWidgetFn( dropMsg->getDroppedNode()->asConstType<UIWidget>() ) ) ) {
			UITab* tab = dropMsg->getDroppedNode()->asType<UITab>();
			auto dir = getDropDirection();
			if ( !mSplitFn || !dir ) {
				if ( tab->getTabWidget() != this && tab->getTabWidget()->allowDragAndDropTabs() ) {
					tab->getTabWidget()->removeTab( tab, false, false, false );
					add( tab );
					setTabSelected( tab );
					return 1;
				}
			} else if ( dir && tab->getTabWidget()->allowDragAndDropTabs() ) {
				if ( tab->getTabWidget() == this && tab->getTabWidget()->getTabCount() <= 1 )
					return 0;
				tab->getTabWidget()->removeTab( tab, false, false, false );
				auto tabWidget = mSplitFn( *dir, this );
				tabWidget->add( tab );
				tabWidget->setTabSelected( tab );
				return 1;
			}
		}
	} else if ( msg->getMsg() == NodeMessage::MouseUp && mAllowSwitchTabsInEmptySpaces &&
				msg->getSender() == mTabBar ) {
		Uint32 flags = msg->getFlags();
		if ( flags & EE_BUTTONS_WUWD ) {
			if ( flags & EE_BUTTON_WUMASK ) {
				selectPreviousTab();
			} else if ( flags & EE_BUTTON_WDMASK ) {
				selectNextTab();
			}
		}
	}
	return 0;
}

Uint32 UITabWidget::onMouseWheel( const Vector2f& offset, bool flipped ) {
	// Only the bare tab bar handles wheel messages here; page content must still bubble normally.
	if ( offset.y != 0.f && mAllowSwitchTabsInEmptySpaces && getEventDispatcher() &&
		 getEventDispatcher()->getMouseOverNode() == mTabBar )
		return 1;
	return UIWidget::onMouseWheel( offset, flipped );
}

Rectf UITabWidget::getDropBounds() const {
	Rectf bounds( 0, 0, mSize.x, mSize.y );

	if ( !mTabBar->isVisible() )
		return bounds;

	// Top tabs measure the split edges from the whole widget, excluding only the strip itself.
	if ( mTabPosition == TabPosition::Bottom ) {
		bounds.Bottom = mTabBar->getPixelsPosition().y;
	} else if ( isTabBarVertical() ) {
		bounds.Left =
			mInternalSplitter->getPixelsPosition().x + mNodeContainer->getPixelsPosition().x;
		bounds.Right = bounds.Left + mNodeContainer->getPixelsSize().getWidth();
	}

	return bounds;
}

std::optional<SplitDirection> UITabWidget::getDropDirection() const {
	Vector2f mousePos( getEventDispatcher()->getMousePosf() );
	mousePos = convertToNodeSpace( mousePos );

	if ( mTabPosition == TabPosition::Top && mTabBar->isVisible() &&
		 mousePos.y <= mTabBar->getPixelsSize().y )
		return {};

	const Rectf bounds( getDropBounds() );

	if ( !bounds.contains( mousePos ) )
		return {};

	// Tab still attached to parent?
	Node* nodeDragging = getUISceneNode()->getEventDispatcher()->getNodeDragging();
	if ( nodeDragging && nodeDragging->isType( UI_TYPE_TAB ) &&
		 !nodeDragging->asType<UITab>()->mDragDetached ) {
		return {};
	}

	const Sizef size( bounds.getSize() );

	if ( mousePos.y <= bounds.Top + size.y * mSplitEdgePercent ) {
		return SplitDirection::Top;
	} else if ( mousePos.y >= bounds.Bottom - size.y * mSplitEdgePercent ) {
		return SplitDirection::Bottom;
	} else if ( mousePos.x <= bounds.Left + size.x * mSplitEdgePercent ) {
		return SplitDirection::Left;
	} else if ( mousePos.x >= bounds.Right - size.x * mSplitEdgePercent ) {
		return SplitDirection::Right;
	}

	return {};
}

void UITabWidget::drawDroppableHovering() {
	if ( mSplitFn ) {
		auto dir = getDropDirection();
		auto rect( getScreenBounds() );
		const Rectf bounds( getDropBounds() );
		const Sizef size( bounds.getSize() );
		if ( mTabPosition == TabPosition::Top ) {
			if ( mTabBar->isVisible() )
				rect.Top += mTabBar->getPixelsSize().getHeight();
		} else {
			rect.Right = rect.Left + bounds.Right;
			rect.Bottom = rect.Top + bounds.Bottom;
			rect.Left += bounds.Left;
			rect.Top += bounds.Top;
		}

		if ( dir ) {
			constexpr auto splitSize = 0.5f;
			switch ( *dir ) {
				case SplitDirection::Top:
					rect.Bottom = rect.Top + size.y * splitSize;
					break;
				case SplitDirection::Bottom:
					rect.Top = rect.Bottom - size.y * splitSize;
					break;
				case SplitDirection::Left:
					rect.Right = rect.Left + size.x * splitSize;
					break;
				case SplitDirection::Right:
					rect.Left = rect.Right - size.x * splitSize;
					break;
			}
		} else if ( std::any_of( mTabs.begin(), mTabs.end(),
								 []( const UITab* tab ) { return tab->isDragging(); } ) ) {
			return;
		}

		Primitives P;
		P.setFillMode( DRAW_FILL );
		P.setBlendMode( getBlendMode() );
		P.setColor( UINode::getDroppableHoveringColor() );
		P.setLineWidth( PixelDensity::dpToPxI( 1 ) );
		P.drawRectangle( rect );
	} else {
		UIWidget::drawDroppableHovering();
	}
}

void UITabWidget::applyThemeToTabs() {
	if ( mStyleConfig.TabsEdgesDiffSkins ) {
		for ( Uint32 i = 0; i < mTabs.size(); i++ ) {
			mTabs[i]->applyDefaultTheme();
		}
	}
}

UIWidget* UITabWidget::getTabBar() const {
	return mTabBar;
}

UIWidget* UITabWidget::getContainerNode() const {
	return mNodeContainer;
}

Float UITabWidget::getTabsExtent() const {
	if ( isTabBarVertical() ) {
		// Summed rather than read from the last tab, which can be the one being dragged.
		Float extent = 0;
		for ( const UITab* tab : mTabs )
			extent += tab->getPixelsSize().getHeight() + getTabSeparationPixels();
		return mTabBar->getPixelsPadding().Top + mTabBar->getPixelsPadding().Bottom +
			   ( mTabs.empty() ? 0 : extent - getTabSeparationPixels() );
	}

	// Rightmost edge of the tab strip content. In LTR it is the end of the last tab; in RTL the
	// last tab is the leftmost one, so take the rightmost tab edge instead.
	const Float endPadding = isExpandingTabs() ? mTabBar->getPixelsPadding().Right : 0.f;
	if ( !isRTL() ) {
		return mTabs.empty() ? 0
							 : mTabs.back()->getPixelsPosition().x +
								   mTabs.back()->getPixelsSize().getWidth() + endPadding;
	}
	Float extent = 0;
	for ( const UITab* tab : mTabs )
		extent = eemax( extent, tab->getPixelsPosition().x + tab->getPixelsSize().getWidth() );
	return mTabs.empty() ? 0 : extent + endPadding;
}

void UITabWidget::updateClosableClass() {
	if ( mStyleConfig.TabsClosable )
		addClass( "tabs-closable" );
	else
		removeClass( "tabs-closable" );
}

Float UITabWidget::getTabSeparationPixels() const {
	const Float separation = PixelDensity::dpToPx( mStyleConfig.TabSeparation );
	return isExpandingTabs() ? std::floor( separation ) : separation;
}

Float UITabWidget::getExpandedTabWidth( const UITab* tab ) const {
	const auto it = std::find( mTabs.begin(), mTabs.end(), tab );
	if ( it == mTabs.end() )
		return tab->getPixelsSize().getWidth();
	const Int32 count = mTabs.size();
	const Rectf& barPadding = mTabBar->getPixelsPadding();
	const Int32 available =
		eemax<Int32>( 0, mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right - barPadding.Left -
							 barPadding.Right - getTabSeparationPixels() * ( count - 1 ) );
	// The first tabs take the pixels left over by the division, so the tabs reach the end.
	const Int32 share =
		available / count + ( std::distance( mTabs.begin(), it ) < available % count ? 1 : 0 );
	return eemax<Float>( share, std::ceil( PixelDensity::dpToPx( tab->getMinSize().getWidth() ) ) );
}

void UITabWidget::updateExpandedTabs() {
	if ( !isExpandingTabs() )
		return;
	if ( mPositioningTabs ) {
		mExpandedTabsChanged = true;
		return;
	}
	mPositioningTabs = true;
	// A listener of the size of a tab can add or remove tabs, which changes the share of them all.
	do {
		mExpandedTabsChanged = false;
		for ( size_t i = 0; i < mTabs.size() && !mExpandedTabsChanged; ++i )
			mTabs[i]->onAutoSize();
	} while ( mExpandedTabsChanged );
	mPositioningTabs = false;
	// The width of the tab bar follows from where the tabs end.
	posTabs();
}

void UITabWidget::onDirectionChanged() {
	UIWidget::onDirectionChanged();
	orderTabs();
}

void UITabWidget::updateVerticalScrollBar() {
	const Sizef viewportSize( mTabBarViewport->getPixelsSize() );

	mTabScroll->setPixelsHeight( viewportSize.getHeight() );
	mTabScroll->setPixelsPosition(
		{ viewportSize.getWidth() - mTabScroll->getPixelsSize().getWidth(),
		  -mTabBar->getPixelsPosition().y } );

	Float totalSize = getTabsExtent();
	mTabScroll->setVisible( totalSize > viewportSize.getHeight() );

	if ( mTabScroll->isVisible() ) {
		mTabScroll->setMaxValue( totalSize - viewportSize.getHeight() );
		mTabScroll->setClickStep( eefloor( mTabScroll->getMaxValue() * 0.2f ) );
		mTabScroll->setPageStep( ( totalSize - viewportSize.getHeight() ) *
								 ( viewportSize.getHeight() / totalSize ) );
	}
}

void UITabWidget::updateScrollBar() {
	if ( isTabBarVertical() ) {
		updateVerticalScrollBar();
		return;
	}

	const Float visibleWidth = eemax( 0.f, mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right );
	mTabScroll->setPixelsWidth( visibleWidth );
	mTabScroll->setPixelsPosition(
		{ mPaddingPx.Left - mTabBar->getPixelsPosition().x,
		  mTabBar->getPixelsSize().getHeight() - mTabScroll->getPixelsSize().getHeight() } );

	Float totalSize = getTabsExtent();
	mTabScroll->setVisible( totalSize > visibleWidth );

	if ( mTabScroll->isVisible() ) {
		mTabScroll->setMaxValue( totalSize - visibleWidth );
		mTabScroll->setClickStep( eefloor( mTabScroll->getMaxValue() * 0.2f ) );
		mTabScroll->setPageStep( ( totalSize - visibleWidth ) * ( visibleWidth / totalSize ) );
	}
}

void UITabWidget::updateVerticalScroll( bool updateFocus ) {
	// With every row in view, the strip can't remain scrolled from when it overflowed.
	const Float offset = mTabScroll->isVisible() ? mTabScroll->getValue() : 0.f;

	mTabBar->setPixelsPosition( 0, -offset );
	mTabScroll->setPixelsPosition( mTabScroll->getPixelsPosition().x, offset );

	if ( updateFocus && mTabSelected && mTabScroll->isVisible() ) {
		const Float viewportHeight = mTabBarViewport->getPixelsSize().getHeight();
		// Reveal the padding of the tab bar too, or the first and last rows lose their margin.
		const Float top = mTabSelected->getPixelsPosition().y - mTabBar->getPixelsPadding().Top;
		const Float bottom = mTabSelected->getPixelsPosition().y +
							 mTabSelected->getPixelsSize().getHeight() +
							 mTabBar->getPixelsPadding().Bottom;

		if ( top < offset ) {
			mTabScroll->setValue( eeclamp( top, 0.f, mTabScroll->getMaxValue() ) );
		} else if ( bottom > offset + viewportHeight ) {
			mTabScroll->setValue(
				eeclamp( bottom - viewportHeight, 0.f, mTabScroll->getMaxValue() ) );
		}
	}
}

void UITabWidget::updateScroll( bool updateFocus ) {
	if ( isTabBarVertical() ) {
		updateVerticalScroll( updateFocus );
		return;
	}

	if ( !mTabScroll->isVisible() )
		return;

	mTabBar->setPixelsPosition( mPaddingPx.Left - mTabScroll->getValue(),
								mTabBar->getPixelsPosition().y );
	mTabScroll->setPixelsPosition( mPaddingPx.Left - mTabBar->getPixelsPosition().x,
								   mTabScroll->getPixelsPosition().y );

	if ( updateFocus && mTabSelected ) {
		Rectf r = mTabScroll->getRectBox();
		Rectf r2 = mTabSelected->getRectBox();

		if ( !( r.Left <= r2.Left && r.Right >= r2.Right ) ) {
			size_t pIndex = mFocusHistory.size() >= 2
								? getTabIndex( mFocusHistory.at( mFocusHistory.size() - 2 ) )
								: getTabIndex( mFocusHistory.back() );

			// Moving toward the inline-end side reveals the tab against the visible end edge.
			const bool towardEnd =
				isRTL() ? mTabSelectedIndex < pIndex : mTabSelectedIndex > pIndex;
			Float x = towardEnd ? eeclamp( mTabSelected->getPixelsPosition().x +
											   mTabSelected->getPixelsSize().getWidth() -
											   mTabScroll->getPixelsSize().getWidth(),
										   0.f, mTabScroll->getMaxValue() )
								: eeclamp( mTabSelected->getPixelsPosition().x, 0.f,
										   mTabScroll->getMaxValue() );

			mTabScroll->setValue( x );
		}
	}
}

void UITabWidget::createTabSwitcher( const std::vector<Keycode>& tabSwitcherMetaTrigger,
									 bool fromPrev ) {
	bool resetSelection = mTabSwitcher == nullptr || !mTabSwitcher->isVisible();
	if ( mTabSwitcher == nullptr ) {
		mTabSwitcher = UIListView::New();
		mTabSwitcher->setParent( this );
		mTabSwitcher->setVisible( false );
		mTabSwitcher->setHorizontalScrollMode( ScrollBarMode::AlwaysOff );
	}

	const std::deque<UITab*>& history = mTabJumpMode == TabJumpMode::Linear ? mTabs : mFocusHistory;

	if ( mTabSwitcher->getModel() == nullptr ||
		 ( mTabJumpMode == TabJumpMode::Linear &&
		   static_cast<TabsModel*>( mTabSwitcher->getModel() )->invertedView() ) ||
		 ( mTabJumpMode == TabJumpMode::Chronological &&
		   !static_cast<TabsModel*>( mTabSwitcher->getModel() )->invertedView() ) ) {
		mTabSwitcher->setModel(
			TabsModel::create( mTabJumpMode == TabJumpMode::Linear ? mTabs : mFocusHistory,
							   mTabJumpMode == TabJumpMode::Chronological ) );
		resetSelection = true;
	}

	if ( resetSelection && !history.empty() ) {
		switch ( mTabJumpMode ) {
			case TabJumpMode::Linear: {
				Uint32 index =
					fromPrev ? ( (Int32)history.size() - 1 < 0 ? history.size() - 1
															   : ( getTabSelectedIndex() - 1 ) )
							 : ( ( getTabSelectedIndex() + 1 ) % history.size() );
				mTabSwitcher->setSelection( mTabSwitcher->getModel()->index( index, 0 ) );
				break;
			}
			case TabJumpMode::Chronological: {
				mTabSwitcher->setSelection( mTabSwitcher->getModel()->index(
					fromPrev ? history.size() - 1 : ( history.size() == 1 ? 0 : 1 ), 0 ) );
				break;
			}
		}
	}

	mTabSwitcher->setPixelsSize( eeceil( PixelDensity::dpToPx( 300 ) ),
								 eeceil( mTabSwitcher->getContentSize().getHeight() +
										 mTabSwitcher->getPixelsPadding().getVerticalSum() ) );
	mTabSwitcher->setMaxSizeEq( "80%", "70%" );
	mTabSwitcher->center();
	mTabSwitcher->toFront();
	mTabSwitcher->removeEventsOfType( Event::OnFocusLoss );
	mTabSwitcher->setVisible( true );
	mTabSwitcher->setFocus();
	mTabSwitcher->on( Event::OnWidgetFocusLoss, [this]( const Event* event ) {
		mTabSwitcher->setVisible( false );
		mTabSwitcher->removeEventListener( event->getCallbackId() );
	} );

	if ( !tabSwitcherMetaTrigger.empty() ) {
		mTabSwitcher->removeEventsOfType( Event::KeyUp );
		mTabSwitcher->on( Event::KeyUp, [this, tabSwitcherMetaTrigger]( const Event* event ) {
			bool inverted = mTabJumpMode != TabJumpMode::Linear;
			const std::deque<UITab*>& history =
				mTabJumpMode == TabJumpMode::Linear ? mTabs : mFocusHistory;
			auto keyCode = event->asKeyEvent()->getKeyCode();
			if ( std::find( tabSwitcherMetaTrigger.begin(), tabSwitcherMetaTrigger.end(),
							keyCode ) != tabSwitcherMetaTrigger.end() ||
				 keyCode == KEY_RETURN ) {
				mTabSwitcher->removeEventListener( event->getCallbackId() );
				mTabSwitcher->setVisible( false );
				if ( !mTabSwitcher->getSelection().isEmpty() &&
					 mTabSwitcher->getSelection().first().row() < (Int64)history.size() ) {
					if ( inverted ) {
						setTabSelected( history[history.size() - 1 -
												mTabSwitcher->getSelection().first().row()] );
					} else {
						setTabSelected( history[mTabSwitcher->getSelection().first().row()] );
					}
				}
			} else if ( keyCode == KEY_ESCAPE ) {
				mTabSwitcher->removeEventListener( event->getCallbackId() );
				mTabSwitcher->setVisible( false );
			}
		} );
	}
}

void UITabWidget::enableTabSwitcher( const std::vector<Keycode>& tabSwitcherMetaTrigger ) {
	if ( !tabSwitcherMetaTrigger.empty() && !mTabSwitcherRunning ) {
		mTabSwitcherRunning = true;
		mFocusHistoryFreezed = mFocusHistory;
		removeEventsOfType( Event::KeyUp );
		on( Event::KeyUp, [this, tabSwitcherMetaTrigger]( const Event* event ) {
			auto keyCode = event->asKeyEvent()->getKeyCode();
			if ( std::find( tabSwitcherMetaTrigger.begin(), tabSwitcherMetaTrigger.end(),
							keyCode ) != tabSwitcherMetaTrigger.end() ) {
				removeEventListener( event->getCallbackId() );
				mTabSwitcherRunning = false;
			}
		} );
	}
}

void UITabWidget::focusNextTab( const std::vector<Keycode>& tabSwitcherMetaTrigger ) {
	if ( mEnableTabSwitcher ) {
		bool wasEnabled = mTabSwitcher && mTabSwitcher->isVisible();

		createTabSwitcher( tabSwitcherMetaTrigger );

		if ( wasEnabled && !mTabSwitcher->getSelection().isEmpty() ) {
			Int32 index = ( mTabSwitcher->getSelection().first().row() + 1 ) %
						  mTabSwitcher->getModel()->rowCount();
			mTabSwitcher->setSelection( mTabSwitcher->getModel()->index( index, 0 ) );
		}

		return;
	}

	if ( getTabCount() <= 1 )
		return;

	enableTabSwitcher( tabSwitcherMetaTrigger );

	switch ( mTabJumpMode ) {
		case TabJumpMode::Linear: {
			Int32 index = ( getTabSelectedIndex() + 1 ) % getTabCount();
			setTabSelected( eeclamp<Int32>( index, 0, getTabCount() - 1 ) );
			break;
		}
		case TabJumpMode::Chronological: {
			if ( mTabSwitcherRunning ) {
				Int32 index =
					( getTabSelectedFocusHistoryFreezedIndex() + 1 ) % mFocusHistory.size();
				setTabSelected( mFocusHistoryFreezed[index] );
			} else {
				Int32 index = ( getTabSelectedFocusHistoryIndex() + 1 ) % mFocusHistory.size();
				setTabSelected( mFocusHistory[index] );
			}
			break;
		}
	}
}

void UITabWidget::focusPreviousTab( const std::vector<Keycode>& tabSwitcherMetaTrigger ) {
	if ( mEnableTabSwitcher ) {
		bool wasVisible = mTabSwitcher && mTabSwitcher->isVisible();

		createTabSwitcher( tabSwitcherMetaTrigger, true );

		if ( wasVisible && !mTabSwitcher->getSelection().isEmpty() ) {
			Int32 newTabIndex = (Int32)mTabSwitcher->getSelection().first().row() - 1;
			Int32 index = newTabIndex < 0 ? mTabSwitcher->getModel()->rowCount() - 1 : newTabIndex;
			mTabSwitcher->setSelection( mTabSwitcher->getModel()->index( index, 0 ) );
		}

		return;
	}

	if ( getTabCount() <= 1 )
		return;

	enableTabSwitcher( tabSwitcherMetaTrigger );

	switch ( mTabJumpMode ) {
		case TabJumpMode::Linear: {
			Int32 newTabIndex = (Int32)getTabSelectedIndex() - 1;
			Int32 index = newTabIndex < 0 ? getTabCount() - newTabIndex : newTabIndex;
			setTabSelected( eeclamp<Int32>( index, 0, getTabCount() - 1 ) );
			break;
		}
		case TabJumpMode::Chronological: {
			if ( mTabSwitcherRunning ) {
				Int32 newTabIndex = (Int32)getTabSelectedFocusHistoryFreezedIndex() - 1;
				Int32 index =
					newTabIndex < 0 ? mFocusHistoryFreezed.size() + newTabIndex : newTabIndex;
				setTabSelected( mFocusHistoryFreezed[index] );
			} else {
				Int32 newTabIndex = (Int32)getTabSelectedFocusHistoryIndex() - 1;
				Int32 index = newTabIndex < 0 ? mFocusHistory.size() + newTabIndex : newTabIndex;
				setTabSelected( mFocusHistory[index] );
			}
			break;
		}
	}
}

Uint32 UITabWidget::getTabSelectedFocusHistoryIndex() const {
	auto it = std::find( mFocusHistory.begin(), mFocusHistory.end(), mTabSelected );
	return it != mFocusHistory.end() ? std::distance( mFocusHistory.begin(), it ) : 0;
}

Uint32 UITabWidget::getTabSelectedFocusHistoryFreezedIndex() const {
	auto it = std::find( mFocusHistoryFreezed.begin(), mFocusHistoryFreezed.end(), mTabSelected );
	return it != mFocusHistoryFreezed.end() ? std::distance( mFocusHistoryFreezed.begin(), it ) : 0;
}

void UITabWidget::forEachTab( std::function<void( UITab* )> fn, Uint32 filterOwnedType ) {
	for ( const auto& tab : mTabs ) {
		if ( filterOwnedType == UI_TYPE_UNKNOWN ||
			 ( tab->getOwnedWidget() && tab->getOwnedWidget()->isType( filterOwnedType ) ) ) {
			fn( tab );
		}
	}
}

void UITabWidget::setAcceptsDropOfWidgetFn( std::function<bool( const UIWidget* widget )> fn ) {
	mAcceptsDropOfWidgetFn = fn;
}

}} // namespace EE::UI
