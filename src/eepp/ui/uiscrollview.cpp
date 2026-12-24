#include <cmath>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

namespace EE { namespace UI {

static void setScrollViewPixelsPosition( Node* node, const Float& x, const Float& y ) {
	if ( node->isUINode() )
		node->asType<UINode>()->setPixelsPosition( x, y );
	else
		node->setPosition( x, y );
}

UIScrollView* UIScrollView::New() {
	return eeNew( UIScrollView, ( "scrollview" ) );
}

UIScrollView::UIScrollView( const std::string& tag ) :
	UITouchDraggableWidget( tag ),
	mViewType( ScrollViewType::Outside ),
	mVScrollMode( ScrollBarMode::Auto ),
	mHScrollMode( ScrollBarMode::Auto ),
	mVScroll( UIScrollBar::NewVertical() ),
	mHScroll( UIScrollBar::NewHorizontal() ),
	mContainer( UIWidget::NewWithTag( tag + "::container" ) ),
	mScrollView( NULL ),
	mSizeChangeCb( 0 ),
	mPosChangeCb( 0 ) {
	mFlags |= UI_OWNS_CHILDREN_POSITION | UI_SCROLLABLE;
	enableReportSizeChangeToChildren();

	mVScroll->setParent( this );
	mHScroll->setParent( this );
	mContainer->setParent( this );
	mContainer->setClipType( ClipType::ContentBox );
	mContainer->setFlags( UI_OWNS_CHILDREN_POSITION );
	mContainer->enableReportSizeChangeToChildren();

	mContainer->on( Event::OnSizeChange, [this]( auto ) { containerUpdate(); } );
	mVScroll->on( Event::OnValueChange, [this]( auto event ) { onValueChangeCb( event ); } );
	mHScroll->on( Event::OnValueChange, [this]( auto event ) { onValueChangeCb( event ); } );

	applyDefaultTheme();
	listenParent();
}

UIScrollView::UIScrollView() : UIScrollView( "scrollview" ) {}

void UIScrollView::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	UITouchDraggableWidget::onBeforePixelDensityReflow( reflow );
	const Vector2f values( mHScroll->getValue(), mVScroll->getValue() );
	reflow.restoreAfterLayout( [this, values]( const UIDensityReflow& reflow ) {
		containerUpdate();
		if ( !reflow.isWidgetCurrent() )
			return;
		mVScroll->setValue( values.y );
		if ( !reflow.isWidgetCurrent() )
			return;
		mHScroll->setValue( values.x );
		if ( !reflow.isWidgetCurrent() )
			return;
		updateScroll();
		if ( reflow.isWidgetCurrent() )
			stopScrollController();
	} );
}

void UIScrollView::onAfterPixelDensityLayout() {
	// A density change sends no size events: a size matching a parent that is not a layout
	// follows the parent's final size here, before the restored callbacks read it, and before its
	// anchors resolve against that size. A layout parent sizes it in its pass.
	if ( mParentRef && !mParentRef->isLayout() )
		updateInternalSize();
	UITouchDraggableWidget::onAfterPixelDensityLayout();
}

UIScrollView::~UIScrollView() {
	clearListeners();
}

void UIScrollView::updateInternalSize() {
	// The axes matching the parent are its to size, in pixels; another keeps its size and unit.
	if ( const Uint8 matchedAxes = getMatchParentAxes() ) {
		const Sizef previous( mSize );
		setInternalPixelsSize( getSizeFromLayoutPolicy(), matchedAxes );
		reportOwnSizeChange( previous );
	}
}

void UIScrollView::listenParent() {
	clearListeners();

	mParentRef = getParent();

	if ( !mParentRef->isLayout() ) {
		mParentSizeChangeCb = mParentRef->on( Event::OnSizeChange, [this]( const Event* ) {
			if ( !getParent()->isLayout() &&
				 ( getLayoutWidthPolicy() == SizePolicy::MatchParent ||
				   getLayoutHeightPolicy() == SizePolicy::MatchParent ) &&
				 getParent()->getPixelsSize() != Sizef::Zero &&
				 getParent()->getPixelsSize() != mSize ) {
				// In a density reflow at once: the callbacks restored after its layout pass read
				// this size.
				if ( getUISceneNode() && getUISceneNode()->isReflowingPixelDensity() )
					updateInternalSize();
				else
					runOnMainThread( [this]() { updateInternalSize(); } );
			}
		} );

		mParentCloseCb =
			mParentRef->on( Event::OnClose, [this]( const Event* ) { mParentRef = nullptr; } );

		updateInternalSize();
	}
}

void UIScrollView::onParentChange() {
	listenParent();
}

void UIScrollView::clearListeners() {
	if ( mParentRef ) {
		if ( mParentSizeChangeCb > 0 ) {
			mParentRef->removeEventListener( mParentSizeChangeCb );
			mParentSizeChangeCb = 0;
		}
		if ( mParentCloseCb > 0 ) {
			mParentRef->removeEventListener( mParentCloseCb );
			mParentCloseCb = 0;
		}
	}
}

void UIScrollView::onSizePolicyChange() {
	if ( getLayoutWidthPolicy() == SizePolicy::MatchParent ||
		 getLayoutHeightPolicy() == SizePolicy::MatchParent ) {
		updateInternalSize();
	}
}

Uint32 UIScrollView::getType() const {
	return UI_TYPE_SCROLLVIEW;
}

bool UIScrollView::isType( const Uint32& type ) const {
	return UIScrollView::getType() == type ? true : UITouchDraggableWidget::isType( type );
}

void UIScrollView::onSizeChange() {
	containerUpdate();
	UIWidget::onSizeChange();
}

void UIScrollView::onAlphaChange() {
	UIWidget::onAlphaChange();
	mVScroll->setAlpha( mAlpha );
	mHScroll->setAlpha( mAlpha );
	mContainer->setAlpha( mAlpha );

	if ( NULL != mScrollView )
		mScrollView->setAlpha( mAlpha );
}

void UIScrollView::onChildCountChange( Node* child, const bool& removed ) {
	if ( !removed && child != mVScroll && child != mHScroll && child != mContainer &&
		 child != mScrollView ) {
		if ( NULL != mScrollView ) {
			if ( 0 != mSizeChangeCb )
				mScrollView->removeEventListener( mSizeChangeCb );

			if ( 0 != mPosChangeCb )
				mScrollView->removeEventListener( mPosChangeCb );

			mScrollView->close();
		}

		mScrollView = child;
		mScrollView->setParent( mContainer );
		mSizeChangeCb = mScrollView->on(
			Event::OnSizeChange, [this]( auto event ) { onScrollViewSizeChange( event ); } );
		mPosChangeCb = mScrollView->on( Event::OnPositionChange, [this]( auto event ) {
			onScrollViewPositionChange( event );
		} );
		mLastScrollViewSize = mScrollView->getPixelsSize();

		containerUpdate();
	}

	UITouchDraggableWidget::onChildCountChange( child, removed );
}

void UIScrollView::onPaddingChange() {
	containerUpdate();
	UIWidget::onPaddingChange();
}

void UIScrollView::setVerticalScrollMode( const ScrollBarMode& Mode ) {
	if ( Mode != mVScrollMode ) {
		mVScrollMode = Mode;
		containerUpdate();
	}
}

const ScrollBarMode& UIScrollView::getVerticalScrollMode() const {
	return mVScrollMode;
}

void UIScrollView::setHorizontalScrollMode( const ScrollBarMode& Mode ) {
	if ( Mode != mHScrollMode ) {
		mHScrollMode = Mode;
		containerUpdate();
	}
}

const ScrollBarMode& UIScrollView::getHorizontalScrollMode() const {
	return mHScrollMode;
}

const ScrollViewType& UIScrollView::getViewType() const {
	return mViewType;
}

void UIScrollView::setViewType( const ScrollViewType& viewType ) {
	if ( viewType != mViewType ) {
		mViewType = viewType;
		containerUpdate();
	}
}

UIScrollBar* UIScrollView::getVerticalScrollBar() const {
	return mVScroll;
}

UIScrollBar* UIScrollView::getHorizontalScrollBar() const {
	return mHScroll;
}

UIWidget* UIScrollView::getContainer() const {
	return mContainer;
}

Node* UIScrollView::getScrollView() const {
	return mScrollView;
}

Sizef UIScrollView::containerSize() const {
	Sizef size = getSize() - mPadding;
	if ( ScrollViewType::Outside == mViewType ) {
		if ( mVScroll->isVisible() )
			size.x -= mVScroll->getSize().getWidth();
		if ( mHScroll->isVisible() )
			size.y -= mHScroll->getSize().getHeight();
	}
	return size;
}

void UIScrollView::containerUpdate() {
	if ( NULL == mScrollView )
		return;

	if ( ScrollBarMode::AlwaysOn == mHScrollMode ) {
		mHScroll->setVisible( true );
		mHScroll->setEnabled( true );
	} else if ( ScrollBarMode::AlwaysOff == mHScrollMode ) {
		mHScroll->setVisible( false );
		mHScroll->setEnabled( false );
	} else {
		bool visible = mScrollView->getSize().getWidth() >
					   getSize().getWidth() - getPadding().Left - getPadding().Right;

		mHScroll->setVisible( visible );
		mHScroll->setEnabled( visible );
	}

	if ( ScrollBarMode::AlwaysOn == mVScrollMode ) {
		mVScroll->setVisible( true );
		mVScroll->setEnabled( true );
	} else if ( ScrollBarMode::AlwaysOff == mVScrollMode ) {
		mVScroll->setVisible( false );
		mVScroll->setEnabled( false );
	} else {
		bool visible = mScrollView->getSize().getHeight() >
					   getSize().getHeight() - getPadding().Top - getPadding().Bottom;

		mVScroll->setVisible( visible );
		mVScroll->setEnabled( visible );
	}

	mContainer->setPosition( mPadding.Left, mPadding.Top );

	if ( containerSize() != mContainer->getSize() ) {
		// Layout can change scrollbar visibility several times before this runs. Apply the
		// latest viewport size once: replaying captured sizes can keep wrapped content oscillating.
		debounce( [this] { mContainer->setSize( containerSize() ); }, Time::Zero,
				  String::hash( "scrollview::container::resize" ) );
	}

	mVScroll->setPosition( getSize().getWidth() - mVScroll->getSize().getWidth() - mPadding.Right,
						   mPadding.Top );
	mHScroll->setPosition( mPadding.Left, getSize().getHeight() - mHScroll->getSize().getHeight() -
											  mPadding.Bottom );

	mVScroll->setHeight( getSize().getHeight() - mPadding.Top - mPadding.Bottom );
	mHScroll->setWidth( getSize().getWidth() - mPadding.Left - mPadding.Right -
						( mVScroll->isVisible() ? mVScroll->getSize().getWidth() : 0 ) );

	if ( mVScroll->isVisible() && 0 != mScrollView->getPixelsSize().getHeight() ) {
		mVScroll->setPageStep( mContainer->getPixelsSize().getHeight() /
							   mScrollView->getPixelsSize().getHeight() );

		if ( mAutoSetClipStep )
			mVScroll->setClickStep( mVScroll->getPageStep() / 4.f );
	}

	if ( mHScroll->isVisible() && 0 != mScrollView->getPixelsSize().getWidth() ) {
		mHScroll->setPageStep( mContainer->getPixelsSize().getWidth() /
							   mScrollView->getPixelsSize().getWidth() );
	}

	updateScroll();
}

void UIScrollView::updateScroll() {
	if ( NULL == mScrollView )
		return;

	setScrollViewPixelsPosition(
		mScrollView,
		mHScroll->isVisible()
			? -static_cast<int>( mHScroll->getSlider()->getValue() *
								 eemax( 0.f, mScrollView->getPixelsSize().getWidth() -
												 mContainer->getPixelsSize().getWidth() ) )
			: 0.f,
		mVScroll->isVisible()
			? -static_cast<int>( mVScroll->getSlider()->getValue() *
								 eemax( 0.f, mScrollView->getPixelsSize().getHeight() -
												 mContainer->getPixelsSize().getHeight() ) )
			: 0.f );
}

void UIScrollView::onValueChangeCb( const Event* ) {
	updateScroll();
	if ( !mApplyingScrollController )
		stopScrollController();
}

void UIScrollView::onScrollViewSizeChange( const Event* ) {
	Float lastScrollWidth =
		eemax( 0.f, mLastScrollViewSize.getWidth() - mContainer->getPixelsSize().getWidth() );
	Float lastScrollHeight =
		eemax( 0.f, mLastScrollViewSize.getHeight() - mContainer->getPixelsSize().getHeight() );
	Float lastScrollX = mHScroll->getValue() * lastScrollWidth;
	Float lastScrollY = mVScroll->getValue() * lastScrollHeight;

	containerUpdate();

	if ( mAnchorScroll ) {
		Float scrollHeight = eemax( 0.f, mScrollView->getPixelsSize().getHeight() -
											 mContainer->getPixelsSize().getHeight() );
		Float valY = lastScrollY / scrollHeight;
		mVScroll->setValue( valY );

		Float scrollWidth = eemax( 0.f, mScrollView->getPixelsSize().getWidth() -
											mContainer->getPixelsSize().getWidth() );
		Float valX = lastScrollX / scrollWidth;
		mHScroll->setValue( valX );
	}

	mLastScrollViewSize = mScrollView->getPixelsSize();
}

void UIScrollView::onScrollViewPositionChange( const Event* ) {
	updateScroll();
}

void UIScrollView::onTouchDragValueChange( Vector2f diff ) {
	if ( NULL == mScrollView )
		return;

	if ( mVScroll->isEnabled() && 0 != mScrollView->getPixelsSize().getHeight() )
		mVScroll->setValue( mVScroll->getValue() +
							( -diff.y / (Float)( mScrollView->getPixelsSize().getHeight() ) ) );

	if ( mHScroll->isEnabled() && 0 != mScrollView->getPixelsSize().getWidth() )
		mHScroll->setValue( mHScroll->getValue() +
							( -diff.x / (Float)( mScrollView->getPixelsSize().getWidth() ) ) );
}

bool UIScrollView::isTouchOverAllowedChildren() {
	bool ret = mViewType == ScrollViewType::Outside
				   ? !mVScroll->isMouseOverMeOrChildren() && !mHScroll->isMouseOverMeOrChildren()
				   : true;
	return isMouseOverMeOrChildren() && mScrollView && mScrollView->isMouseOverMeOrChildren() &&
		   ret;
}

std::string UIScrollView::getPropertyString( const PropertyDefinition* propertyDef,
											 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::VScrollMode:
			return getVerticalScrollMode() == ScrollBarMode::Auto
					   ? "auto"
					   : ( getVerticalScrollMode() == ScrollBarMode::AlwaysOn ? "on" : "off" );
		case PropertyId::HScrollMode:
			return getHorizontalScrollMode() == ScrollBarMode::Auto
					   ? "auto"
					   : ( getHorizontalScrollMode() == ScrollBarMode::AlwaysOn ? "on" : "off" );
		case PropertyId::ScrollBarStyle:
			return mVScroll->getScrollBarType() == UIScrollBar::NoButtons ? "no-buttons"
																		  : "two-buttons";
		case PropertyId::ScrollBarMode:
			return getViewType() == ScrollViewType::Overlay ? "overlay" : "outside";
		default:
			return UITouchDraggableWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIScrollView::getPropertiesImplemented() const {
	auto props = UITouchDraggableWidget::getPropertiesImplemented();
	auto local = { PropertyId::VScrollMode, PropertyId::HScrollMode, PropertyId::ScrollBarStyle,
				   PropertyId::ScrollBarMode };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIScrollView::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::ScrollBarMode: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );
			if ( "overlay" == val || "inclusive" == val || "inside" == val )
				setViewType( ScrollViewType::Overlay );
			else if ( "exclusive" == val || "outside" == val )
				setViewType( ScrollViewType::Outside );
			break;
		}
		case PropertyId::VScrollMode: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );

			if ( "on" == val )
				setVerticalScrollMode( ScrollBarMode::AlwaysOn );
			else if ( "off" == val )
				setVerticalScrollMode( ScrollBarMode::AlwaysOff );
			else if ( "auto" == val )
				setVerticalScrollMode( ScrollBarMode::Auto );
			break;
		}
		case PropertyId::HScrollMode: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );

			if ( "on" == val )
				setHorizontalScrollMode( ScrollBarMode::AlwaysOn );
			else if ( "off" == val )
				setHorizontalScrollMode( ScrollBarMode::AlwaysOff );
			else if ( "auto" == val )
				setHorizontalScrollMode( ScrollBarMode::Auto );
			break;
		}
		case PropertyId::ScrollBarStyle: {
			std::string val( attribute.asString() );
			String::toLowerInPlace( val );

			if ( "no-buttons" == val || "nobuttons" == val ) {
				mVScroll->setScrollBarStyle( UIScrollBar::NoButtons );
				mHScroll->setScrollBarStyle( UIScrollBar::NoButtons );
			} else if ( "two-buttons" == val || "twobuttons" == val ) {
				mVScroll->setScrollBarStyle( UIScrollBar::TwoButtons );
				mHScroll->setScrollBarStyle( UIScrollBar::NoButtons );
			}
			break;
		}
		default:
			return UITouchDraggableWidget::applyProperty( attribute );
	}

	return true;
}

Uint32 UIScrollView::onMessage( const NodeMessage* Msg ) {
	return UITouchDraggableWidget::onMessage( Msg );
}

Uint32 UIScrollView::onMouseWheel( const Vector2f& offset, bool ) {
	if ( !mScrollView || !mVScroll->isEnabled() || !mContainer->isMouseOverMeOrChildren() )
		return 0;

	if ( offset.y == 0.f )
		return 0;

	const Vector2f maxPosition( getScrollControllerMaxPosition() );
	const Float factor = getWheelScrollFactor( offset.y );
	const Float delta = -factor * mVScroll->getClickStep() * maxPosition.y;
	return scrollBy( { 0.f, delta }, std::abs( factor ) ) ? 1 : 0;
}

bool UIScrollView::supportsScrollController() const {
	return true;
}

Vector2f UIScrollView::getScrollControllerPosition() const {
	const Vector2f maxPosition( getScrollControllerMaxPosition() );
	return { mHScroll->isEnabled() ? mHScroll->getValue() * maxPosition.x : 0.f,
			 mVScroll->isEnabled() ? mVScroll->getValue() * maxPosition.y : 0.f };
}

Vector2f UIScrollView::getScrollControllerMaxPosition() const {
	if ( !mScrollView )
		return Vector2f::Zero;
	return { eemax( 0.f, mScrollView->getPixelsSize().x - mContainer->getPixelsSize().x ),
			 eemax( 0.f, mScrollView->getPixelsSize().y - mContainer->getPixelsSize().y ) };
}

void UIScrollView::setScrollControllerPosition( const Vector2f& position ) {
	const Vector2f maxPosition( getScrollControllerMaxPosition() );
	mHScroll->setValue( maxPosition.x > 0.f ? position.x / maxPosition.x : 0.f );
	mVScroll->setValue( maxPosition.y > 0.f ? position.y / maxPosition.y : 0.f );
}

bool UIScrollView::scrollIntoView( const Node* node ) {
	if ( !node || !mScrollView || !mScrollView->isParentOf( node ) )
		return false;
	const Vector2f maxPosition( getScrollControllerMaxPosition() );
	if ( maxPosition.x <= 0.f && maxPosition.y <= 0.f )
		return true;
	const Vector2f start(
		mScrollView->convertToNodeSpace( node->convertToWorldSpace( Vector2f::Zero ) ) );
	const Sizef size( node->getPixelsSize() );
	const Sizef viewport( mContainer->getPixelsSize() );
	const auto fit = []( Float current, Float begin, Float length, Float view ) {
		if ( begin < current || length > view )
			return begin;
		return begin + length > current + view ? begin + length - view : current;
	};
	Vector2f position( getScrollControllerPosition() );
	position.x = eeclamp( fit( position.x, start.x, size.getWidth(), viewport.getWidth() ), 0.f,
						  maxPosition.x );
	position.y = eeclamp( fit( position.y, start.y, size.getHeight(), viewport.getHeight() ), 0.f,
						  maxPosition.y );
	setScrollControllerPosition( position );
	return true;
}

void UIScrollView::setEnableDefaultKeybindings( bool enable ) {
	mDefaultKeybindings = enable;
}

bool UIScrollView::isAutoSetClipStep() const {
	return mAutoSetClipStep;
}

void UIScrollView::setAutoSetClipStep( bool setClipStep ) {
	mAutoSetClipStep = setClipStep;
}

bool UIScrollView::isScrollAnchored() const {
	return mAnchorScroll;
}

void UIScrollView::setAnchorScroll( bool anchor ) {
	mAnchorScroll = anchor;
}

Uint32 UIScrollView::onKeyDown( const KeyEvent& event ) {
	const auto mod = event.getSanitizedMod();
	if ( mDefaultKeybindings && event.getKeyCode() == KEY_SPACE && ( mod & ~KEYMOD_SHIFT ) == 0 ) {
		// Active text input gets priority through onTextInput's normal bubbling path.
		if ( getUISceneNode()->getWindow()->isTextInputActive() )
			return UITouchDraggableWidget::onKeyDown( event );
		scrollByViewport( mod & KEYMOD_SHIFT ? -1.f : 1.f );
		return 1;
	}
	if ( !mDefaultKeybindings || mod )
		return UITouchDraggableWidget::onKeyDown( event );

	if ( event.getKeyCode() == KEY_UP ) {
		mVScroll->setValue( mVScroll->getValue() - mVScroll->getClickStep() );
		return 1;
	} else if ( event.getKeyCode() == KEY_DOWN ) {
		mVScroll->setValue( mVScroll->getValue() + mVScroll->getClickStep() );
		return 1;
	} else if ( event.getKeyCode() == KEY_PAGEDOWN ) {
		scrollByViewport( 1.f );
		return 1;
	} else if ( event.getKeyCode() == KEY_PAGEUP ) {
		scrollByViewport( -1.f );
		return 1;
	} else if ( event.getKeyCode() == KEY_HOME ) {
		mVScroll->setValue( mVScroll->getMinValue() );
		return 1;
	} else if ( event.getKeyCode() == KEY_END ) {
		mVScroll->setValue( mVScroll->getMaxValue() );
		return 1;
	}

	return UITouchDraggableWidget::onKeyDown( event );
}

Uint32 UIScrollView::onTextInput( const TextInputEvent& event ) {
	if ( mDefaultKeybindings && event.getChar() == ' ' && event.isValid( getInput() ) ) {
		scrollByViewport( getInput()->isShiftPressed() ? -1.f : 1.f );
		return 1;
	}
	return UITouchDraggableWidget::onTextInput( event );
}

void UIScrollView::scrollByViewport( Float direction ) {
	const Float range = getScrollControllerMaxPosition().y;
	if ( mVScroll->isEnabled() && range > 0.f ) {
		mVScroll->setValue( mVScroll->getValue() +
							direction * mContainer->getPixelsSize().getHeight() / range );
	}
}

}} // namespace EE::UI
