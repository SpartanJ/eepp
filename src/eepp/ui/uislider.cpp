#include "uilayoutpart.hpp"
#include <eepp/graphics/textureregion.hpp>
#include <eepp/scene/eventdispatcher.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uithememanager.hpp>

namespace EE { namespace UI {

UISlider* UISlider::New() {
	return NewWithTag( "slider", UIOrientation::Vertical );
}

UISlider* UISlider::NewWithTag( const std::string& tag, const UIOrientation& orientation ) {
	return eeNew( UISlider, ( tag, orientation ) );
}

UISlider* UISlider::NewVertical() {
	return NewVerticalWithTag( "slider" );
}

UISlider* UISlider::NewHorizontal() {
	return NewHorizontalWithTag( "slider" );
}

UISlider* UISlider::NewVerticalWithTag( const std::string& tag ) {
	return eeNew( UISlider, ( tag, UIOrientation::Vertical ) );
}

UISlider* UISlider::NewHorizontalWithTag( const std::string& tag ) {
	return eeNew( UISlider, ( tag, UIOrientation::Horizontal ) );
}

UISlider::UISlider( const std::string& tag, const UIOrientation& orientation, bool hasFill ) :
	UIWidget( tag ),
	mOrientation( orientation ),
	mAllowHalfSliderOut( false ),
	mExpandBackground( false ),
	mUpdating( false ),
	mBackSlider( NULL ),
	mSlider( NULL ),
	mMinValue( 0.f ),
	mMaxValue( 1.f ),
	mValue( 0.f ),
	mClickStep( 0.1f ),
	mPageStep( 0 ),
	mOnPosChange( false ),
	mLastTickMove( 0 ) {
	mFlags |= UI_TAB_FOCUSABLE | UI_SCROLLABLE;

	// The thumb and the track take their thickness from their minimum sizes.
	const auto onPartMinSizeChange = [this]() {
		if ( !mUpdating && mSlider && mBackSlider )
			adjustChildren();
	};
	if ( UIOrientation::Horizontal == mOrientation ) {
		mBackSlider = UILayoutPart::NewWithTag( mTag + "::hback", onPartMinSizeChange );
		mSlider = UILayoutPart::NewWithTag( mTag + "::hbutton", onPartMinSizeChange );
	} else {
		mBackSlider = UILayoutPart::NewWithTag( mTag + "::vback", onPartMinSizeChange );
		mSlider = UILayoutPart::NewWithTag( mTag + "::vbutton", onPartMinSizeChange );
	}

	auto cb = [this]( const Event* ) {
		if ( !mUpdating )
			adjustChildren();
	};

	mBackSlider->setParent( this );
	mBackSlider->setVisible( true );
	mBackSlider->setEnabled( true );
	mBackSlider->center();

	if ( hasFill ) {
		mFill = UIWidget::NewWithTag( mTag + ( isVertical() ? "::vfill" : "::hfill" ) );
		mFill->setParent( mBackSlider );
		mFill->unsetTabFocusable();
		// The mouse acts on the track under it.
		mFill->setEnabled( false );
	}

	mSlider->setParent( this );
	mSlider->setEnabled( true );
	mSlider->setVisible( true );
	mSlider->setDragEnabled( true );
	mSlider->setSize( 4, 4 );
	mSlider->setPosition( 0, 0 );
	mSlider->on( Event::OnPositionChange, [this]( const Event* ) {
		if ( !mUpdating && !mOnPosChange )
			fixSliderPos();
	} );

	if ( UIOrientation::Horizontal == mOrientation )
		mSlider->centerVertical();
	else
		mSlider->centerHorizontal();

	mBackSlider->on( Event::OnSizeChange, cb );
	mSlider->on( Event::OnSizeChange, cb );
	mBackSlider->on( Event::OnPaddingChange, cb );
	mSlider->on( Event::OnPaddingChange, cb );

	applyDefaultTheme();
}

UISlider::~UISlider() {}

Uint32 UISlider::getType() const {
	return UI_TYPE_SLIDER;
}

bool UISlider::isType( const Uint32& type ) const {
	return UISlider::getType() == type ? true : UIWidget::isType( type );
}

void UISlider::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	if ( UIOrientation::Horizontal == mOrientation ) {
		setThemeSkin( Theme, "hslider" );

		mBackSlider->setThemeSkin( Theme, "hslider_bg" );
		mSlider->setThemeSkin( Theme, "hslider_button" );
	} else {
		setThemeSkin( Theme, "vslider" );

		mBackSlider->setThemeSkin( Theme, "vslider_bg" );
		mSlider->setThemeSkin( Theme, "vslider_button" );
	}

	adjustChildren();

	setValue( mValue );

	onThemeLoaded();
}

void UISlider::onSizeChange() {
	UIWidget::onSizeChange();
	adjustChildren();
}

void UISlider::onPaddingChange() {
	adjustChildren();
	UIWidget::onPaddingChange();
}

Uint32 UISlider::onMouseDown( const Vector2i& position, const Uint32& flags ) {
	if ( !getEventDispatcher()->isNodeDragging() ) {
		Vector2f mouseDownInitPos( getEventDispatcher()->getMouseDownPos().asFloat() );
		worldToNode( mouseDownInitPos );
		if ( getLocalDpBounds().contains( mouseDownInitPos ) ) {
			Vector2f localPos( position.asFloat() );
			worldToNode( localPos );
			if ( localPos.y >= mSlider->getPosition().y &&
				 localPos.y <= mSlider->getPosition().y + mSlider->getSize().getHeight() ) {
				mSlider->startDragging( position.asFloat() );
			}
		}
	}
	return UIWidget::onMouseDown( position, flags );
}

Uint32 UISlider::onMouseWheel( const Vector2f& offset, bool flipped ) {
	// manageClick() handles the discrete wheel step through MouseUp, including on the thumb.
	if ( offset.x != 0.f || offset.y != 0.f )
		return 1;
	return UIWidget::onMouseWheel( offset, flipped );
}

void UISlider::adjustChildren() {
	mUpdating = true;

	UISkin* tSkin = mSlider->getSkin();

	if ( NULL != tSkin )
		mSlider->setMinSize( tSkin->getSize() );

	// Across the slider the thumb is as thick as its minimum size, from its style or its skin.
	// Following it both ways keeps a thinner thumb thin after a thicker one, as when a theme
	// replaces another.
	Sizef thumbMinSize( mSlider->getMinSize() );
	if ( NULL != tSkin ) {
		thumbMinSize.x = eemax( thumbMinSize.x, tSkin->getSize().getWidth() );
		thumbMinSize.y = eemax( thumbMinSize.y, tSkin->getSize().getHeight() );
	}

	const auto thumbDeclares = [this]( PropertyId id ) {
		const UIStyle* style = mSlider->getUIStyle();
		const StyleSheetProperty* property = style ? style->getProperty( id ) : nullptr;
		return property && property->value() != "auto";
	};

	if ( mPageStep == 0 ) {
		mSlider->setSize( thumbMinSize );
	} else {
		Float percent = ( mPageStep / ( mMaxValue - mMinValue ) );

		if ( UIOrientation::Horizontal == mOrientation ) {
			Float size = eeceil( eemax(
				( (Float)( getSize().getWidth() - mPadding.Left - mPadding.Right ) * percent ),
				thumbMinSize.getWidth() ) );

			// With no minimum across, or a height of its own from its style, the thumb keeps the
			// height it has, in its unit.
			if ( thumbMinSize.getHeight() > 0 && !thumbDeclares( PropertyId::Height ) )
				mSlider->setSize( size, thumbMinSize.getHeight() );
			else
				mSlider->setWidth( size );
		} else {
			Float size = eeceil( eemax(
				( (Float)( getSize().getHeight() - mPadding.Top - mPadding.Bottom ) * percent ),
				thumbMinSize.getHeight() ) );

			if ( thumbMinSize.getWidth() > 0 && !thumbDeclares( PropertyId::Width ) )
				mSlider->setSize( thumbMinSize.getWidth(), size );
			else
				mSlider->setHeight( size );
		}
	}

	if ( UIOrientation::Horizontal == mOrientation ) {
		mSlider->centerVertical();
	} else {
		mSlider->centerHorizontal();
	}

	tSkin = mBackSlider->getSkin();

	if ( NULL != tSkin )
		mBackSlider->setMinSize( tSkin->getSize() );

	if ( UIOrientation::Horizontal == mOrientation ) {
		Float Height;

		if ( mExpandBackground )
			Height = getSize().getHeight() - mPadding.Top - mPadding.Bottom;
		else
			Height = mBackSlider->getMinSize().getHeight();

		if ( mAllowHalfSliderOut ) {
			mBackSlider->setSize( Sizef( getSize().getWidth() - mSlider->getSize().getWidth() -
											 mPadding.Left - mPadding.Right,
										 Height ) );
		} else {
			mBackSlider->setSize(
				Sizef( getSize().getWidth() - mPadding.Left - mPadding.Right, Height ) );
		}

		fitThicknessToParts( mExpandBackground ? 0 : Height );
	} else {
		Float Width;

		if ( mExpandBackground ) {
			Width = getSize().getWidth() - mPadding.Left - mPadding.Right;
		} else {
			Width = mBackSlider->getMinSize().getWidth();
		}

		if ( mAllowHalfSliderOut ) {
			mBackSlider->setSize( Sizef( Width, getSize().getHeight() -
													mSlider->getSize().getHeight() - mPadding.Top -
													mPadding.Bottom ) );
		} else {
			mBackSlider->setSize(
				Sizef( Width, getSize().getHeight() - mPadding.Top - mPadding.Bottom ) );
		}

		fitThicknessToParts( mExpandBackground ? 0 : Width );
	}

	mBackSlider->center();

	adjustSliderPos();

	mUpdating = false;
}

void UISlider::fixSliderPos() {
	if ( !mOnPosChange ) {
		mOnPosChange = true;

		if ( UIOrientation::Horizontal == mOrientation ) {
			mSlider->setPosition( mSlider->getPosition().x, 0 );

			if ( mSlider->getPosition().x < mPadding.Left )
				mSlider->setPosition( mPadding.Left, 0 );

			if ( mAllowHalfSliderOut ) {
				if ( mSlider->getPosition().x > mBackSlider->getSize().getWidth() + mPadding.Left )
					mSlider->setPosition( mBackSlider->getSize().getWidth() + mPadding.Left, 0 );
			} else {
				if ( mSlider->getPosition().x > mBackSlider->getSize().getWidth() -
													mSlider->getSize().getWidth() + mPadding.Left )
					mSlider->setPosition( eemax( 0.f, mBackSlider->getSize().getWidth() -
														  mSlider->getSize().getWidth() ) +
											  mPadding.Left,
										  0 );
			}

			mSlider->centerVertical();

			if ( mAllowHalfSliderOut )
				setValue( mMinValue + ( mSlider->getPosition().x - mPadding.Left ) *
										  ( mMaxValue - mMinValue ) /
										  (Float)mBackSlider->getSize().getWidth() );
			else
				setValue( mMinValue + ( mSlider->getPosition().x - mPadding.Left ) *
										  ( mMaxValue - mMinValue ) /
										  ( (Float)mBackSlider->getSize().getWidth() -
											mSlider->getSize().getWidth() ) );
		} else {
			mSlider->setPosition( 0, mSlider->getPosition().y );

			if ( mSlider->getPosition().y < mPadding.Top )
				mSlider->setPosition( 0, mPadding.Top );

			if ( mAllowHalfSliderOut ) {
				if ( mSlider->getPosition().y > mBackSlider->getSize().getHeight() + mPadding.Top )
					mSlider->setPosition( 0, mBackSlider->getSize().getHeight() + mPadding.Top );
			} else {
				if ( mSlider->getPosition().y > mBackSlider->getSize().getHeight() -
													mSlider->getSize().getHeight() +
													mPadding.Top ) {
					mSlider->setPosition( 0, eemax( 0.f, mBackSlider->getSize().getHeight() -
															 mSlider->getSize().getHeight() ) +
												 mPadding.Top );
				}
			}

			mSlider->centerHorizontal();

			if ( mAllowHalfSliderOut )
				setValue( mMinValue + ( mSlider->getPosition().y - mPadding.Top ) *
										  ( mMaxValue - mMinValue ) /
										  (Float)mBackSlider->getSize().getHeight() );
			else
				setValue( mMinValue + ( mSlider->getPosition().y - mPadding.Top ) *
										  ( mMaxValue - mMinValue ) /
										  ( (Float)mBackSlider->getSize().getHeight() -
											mSlider->getSize().getHeight() ) );
		}

		adjustFill();

		mOnPosChange = false;
	}
}

void UISlider::adjustSliderPos() {
	Float Percent = ( mValue - mMinValue ) / ( mMaxValue - mMinValue );
	mOnPosChange = true;

	if ( UIOrientation::Horizontal == mOrientation ) {
		if ( mAllowHalfSliderOut )
			mSlider->setPosition( mPadding.Left +
									  (Int32)( (Float)mBackSlider->getSize().getWidth() * Percent ),
								  mSlider->getPosition().y );
		else
			mSlider->setPosition( mPadding.Left +
									  (Int32)( ( (Float)getSize().getWidth() - mPadding.Left -
												 mPadding.Right - mSlider->getSize().getWidth() ) *
											   Percent ),
								  mSlider->getPosition().y );
	} else {
		if ( mAllowHalfSliderOut )
			mSlider->setPosition(
				mSlider->getPosition().x,
				mPadding.Top + (Int32)( (Float)mBackSlider->getSize().getHeight() * Percent ) );
		else
			mSlider->setPosition(
				mSlider->getPosition().x,
				mPadding.Top + (Int32)( ( (Float)getSize().getHeight() - mPadding.Top -
										  mPadding.Bottom - mSlider->getSize().getHeight() ) *
										Percent ) );
	}

	adjustFill();

	mOnPosChange = false;
}

void UISlider::adjustFill() {
	if ( !mFill )
		return;
	const Sizef track( mBackSlider->getSize() );
	if ( UIOrientation::Horizontal == mOrientation ) {
		const Float center = mSlider->getPosition().x + mSlider->getSize().getWidth() * 0.5f;
		mFill->setSize( eeclamp( center - mBackSlider->getPosition().x, 0.f, track.getWidth() ),
						track.getHeight() );
	} else {
		const Float center = mSlider->getPosition().y + mSlider->getSize().getHeight() * 0.5f;
		mFill->setSize( track.getWidth(),
						eeclamp( center - mBackSlider->getPosition().y, 0.f, track.getHeight() ) );
	}
}

void UISlider::setValue( Float val, bool emitEvent ) {
	if ( val < mMinValue )
		val = mMinValue;
	if ( val > mMaxValue )
		val = mMaxValue;

	if ( mValue == val )
		return;

	if ( val >= mMinValue && val <= mMaxValue ) {
		mValue = val;

		if ( !mOnPosChange ) {
			mOnPosChange = true;

			adjustSliderPos();

			mOnPosChange = false;
		}

		if ( emitEvent )
			onValueChange();
		notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
	}
}

const Float& UISlider::getValue() const {
	return mValue;
}

void UISlider::setMinValue( const Float& minVal ) {
	if ( minVal != mMinValue ) {
		mMinValue = minVal;

		if ( mValue < mMinValue )
			mValue = mMinValue;

		fixSliderPos();
	}
}

const Float& UISlider::getMinValue() const {
	return mMinValue;
}

void UISlider::setMaxValue( const Float& maxVal ) {
	if ( maxVal != mMaxValue ) {
		mMaxValue = maxVal;

		if ( mValue > mMaxValue )
			mValue = mMaxValue;

		fixSliderPos();
	}
}

const Float& UISlider::getMaxValue() const {
	return mMaxValue;
}

void UISlider::setClickStep( const Float& step ) {
	mClickStep = step;
}

const Float& UISlider::getClickStep() const {
	return mClickStep;
}

bool UISlider::isVertical() const {
	return mOrientation == UIOrientation::Vertical;
}

Uint32 UISlider::onKeyDown( const KeyEvent& Event ) {
	if ( mLastTickMove == 0 || Sys::getTicks() - mLastTickMove > 100 ) {
		if ( Event.getKeyCode() == KEY_DOWN ) {
			mLastTickMove = Sys::getTicks();

			setValue( mValue + mClickStep );
		} else if ( Event.getKeyCode() == KEY_UP ) {
			mLastTickMove = Sys::getTicks();

			setValue( mValue - mClickStep );
		} else if ( Event.getKeyCode() == KEY_PAGEUP ) {
			mLastTickMove = Sys::getTicks();

			setValue( mMinValue );
		} else if ( Event.getKeyCode() == KEY_PAGEDOWN ) {
			mLastTickMove = Sys::getTicks();

			setValue( mMaxValue );
		}
	}

	return UIWidget::onKeyDown( Event );
}

void UISlider::manageClick( const Uint32& Flags ) {
	if ( Flags && NULL != getEventDispatcher() ) {
		Vector2f nodePos = getEventDispatcher()->getMousePosf();
		mSlider->worldToNode( nodePos );

		if ( Flags & EE_BUTTON_LMASK && !mSlider->isMouseOver() && !mSlider->isDragging() &&
			 getUISceneNode()->getEventDispatcher()->getNodeWasDragging() != mSlider ) {
			if ( UIOrientation::Horizontal == mOrientation ) {
				if ( nodePos.x < 0 )
					setValue( mValue - mClickStep );
				else
					setValue( mValue + mClickStep );
			} else {
				if ( nodePos.y < 0 )
					setValue( mValue - mClickStep );
				else
					setValue( mValue + mClickStep );
			}
		} else if ( Flags & ( EE_BUTTONS_WUWD | EE_BUTTONS_WLWR ) ) {
			if ( Flags & ( EE_BUTTON_WUMASK | EE_BUTTON_WLMASK ) )
				setValue( mValue - mClickStep );
			else
				setValue( mValue + mClickStep );
		}
	}
}

UIOrientation UISlider::getOrientation() const {
	return mOrientation;
}

UISlider* UISlider::setOrientation( const UIOrientation& orientation,
									std::string childrenBaseTag ) {
	if ( orientation != mOrientation ) {
		if ( childrenBaseTag.empty() )
			childrenBaseTag = mTag;

		mOrientation = orientation;

		mBackSlider->setMinSize( Sizef::Zero );
		mBackSlider->setMinSizeEq( "", "" );
		mSlider->setMinSize( Sizef::Zero );
		mSlider->setMinSizeEq( "", "" );
		mBackSlider->setSize( Sizef::Zero );
		mSlider->setSize( Sizef::Zero );

		applyDefaultTheme();

		if ( UIOrientation::Horizontal == mOrientation ) {
			mBackSlider->setElementTag( childrenBaseTag + "::hback" );
			mSlider->setElementTag( childrenBaseTag + "::hbutton" );
			if ( mFill )
				mFill->setElementTag( childrenBaseTag + "::hfill" );
		} else {
			mBackSlider->setElementTag( childrenBaseTag + "::vback" );
			mSlider->setElementTag( childrenBaseTag + "::vbutton" );
			if ( mFill )
				mFill->setElementTag( childrenBaseTag + "::vfill" );
		}

		adjustChildren();
	}

	return this;
}

bool UISlider::getAllowHalfSliderOut() const {
	return mAllowHalfSliderOut;
}

void UISlider::setAllowHalfSliderOut( bool allowHalfSliderOut ) {
	if ( mAllowHalfSliderOut != allowHalfSliderOut ) {
		mAllowHalfSliderOut = allowHalfSliderOut;

		adjustChildren();

		setValue( mValue );
	}
}

bool UISlider::getExpandBackground() const {
	return mExpandBackground;
}

void UISlider::setExpandBackground( bool expandBackground ) {
	if ( mExpandBackground != expandBackground ) {
		mExpandBackground = expandBackground;

		adjustChildren();

		setValue( mValue );
	}
}

Float UISlider::getPageStep() const {
	return mPageStep;
}

void UISlider::setPageStep( const Float& pageStep ) {
	if ( pageStep != mPageStep ) {
		mPageStep = eemin( eemax( pageStep, mMinValue ), mMaxValue );

		adjustChildren();

		setValue( mValue );
	}
}

UIWidget* UISlider::getBackSlider() const {
	return mBackSlider;
}

UIWidget* UISlider::getSliderButton() const {
	return mSlider;
}

void UISlider::onAlphaChange() {
	UINode::onAlphaChange();

	mBackSlider->setAlpha( mAlpha );
	mSlider->setAlpha( mAlpha );
	if ( mFill )
		mFill->setAlpha( mAlpha );
}

Uint32 UISlider::onMessage( const NodeMessage* Msg ) {
	switch ( Msg->getMsg() ) {
		case NodeMessage::MouseUp: {
			manageClick( Msg->getFlags() );
			return 1;
		}
	}

	return 0;
}

std::string UISlider::getPropertyString( const PropertyDefinition* propertyDef,
										 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Orientation:
			return getOrientation() == UIOrientation::Horizontal ? "horizontal" : "vertical";
		case PropertyId::MinValue:
			return String::fromFloat( getMinValue() );
		case PropertyId::MaxValue:
			return String::fromFloat( getMaxValue() );
		case PropertyId::Value:
			return String::fromFloat( getValue() );
		case PropertyId::ClickStep:
			return String::fromFloat( getClickStep() );
		case PropertyId::PageStep:
			return String::fromFloat( getPageStep() );
		case PropertyId::HalfSlider:
			return getAllowHalfSliderOut() ? "true" : "false";
		case PropertyId::BackgroundExpand:
			return getExpandBackground() ? "true" : "false";
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UISlider::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::Orientation, PropertyId::MinValue,		 PropertyId::MaxValue,
				   PropertyId::Value,		PropertyId::ClickStep,		 PropertyId::PageStep,
				   PropertyId::HalfSlider,	PropertyId::BackgroundExpand };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UISlider::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Orientation:
			setOrientation( String::iequals( attribute.getValue(), "horizontal" )
								? UIOrientation::Horizontal
								: UIOrientation::Vertical );
			break;
		case PropertyId::MinValue:
			setMinValue( attribute.asFloat() );
			break;
		case PropertyId::MaxValue:
			setMaxValue( attribute.asFloat() );
			break;
		case PropertyId::Value:
			setValue( attribute.asFloat() );
			break;
		case PropertyId::ClickStep:
			setClickStep( attribute.asFloat() );
			break;
		case PropertyId::PageStep:
			setPageStep( attribute.asFloat() );
			break;
		case PropertyId::BackgroundExpand:
			setExpandBackground( attribute.asBool() );
			break;
		case PropertyId::HalfSlider:
			setAllowHalfSliderOut( attribute.asBool() );
			break;
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

void UISlider::fitThicknessToParts( Float trackThickness ) {
	// The slider is as thick as the thickest of its declared minimum size, its thumb and its track,
	// whose sizes include their skins, recomputed every time so that it thins again when its parts
	// do. The minimum size this sets is not a floor for the next time, or the slider could only
	// ever grow; only a minimum declared in the style is. A track that fills the slider takes its
	// thickness from the slider and does not count.
	const bool horizontal = UIOrientation::Horizontal == mOrientation;
	// The stored minimum, which getMinSize() hides behind a declared one. If it is not what this
	// set last time, the application set it, and it stays a floor as a declared one does.
	const Float previous =
		horizontal ? sizeLimits().minSize.getHeight() : sizeLimits().minSize.getWidth();
	if ( previous != mFittedThickness )
		mOwnMinThickness = previous;
	const bool hasDeclared = !( horizontal ? getMinHeightEq() : getMinWidthEq() ).empty();
	const Float declared = eemax(
		mOwnMinThickness,
		hasDeclared ? ( horizontal ? getMinSize().getHeight() : getMinSize().getWidth() ) : 0.f );
	const Float thickness = eemax( declared, eemax( horizontal ? mSlider->getSize().getHeight()
															   : mSlider->getSize().getWidth(),
													trackThickness ) );
	mFittedThickness = thickness;
	if ( horizontal )
		setMinHeight( thickness );
	else
		setMinWidth( thickness );
	// A minimum size only grows a widget: when it shrinks, the slider thins itself if it wraps its
	// parts, and otherwise whoever sizes it must size it again.
	if ( thickness < previous ) {
		shrinkToMinSize( eemax( previous, declared ), thickness, !horizontal, true );
		notifyLayoutAttrChangeParent();
	}
}

Sizef UISlider::getMinimumSize() {
	Float w = eemax( mBackSlider->getSkinSize().getWidth(), mSlider->getSkinSize().getWidth() );
	Float h = eemax( mBackSlider->getSkinSize().getHeight(), mSlider->getSkinSize().getHeight() );
	return Sizef( w + ( mAllowHalfSliderOut ? w : 0 ) + mPadding.Left + mPadding.Right,
				  h + mPadding.Top + mPadding.Bottom );
}

bool UISlider::isDragging() const {
	return mSlider && mSlider->isDragging();
}

void UISlider::onAutoSize() {
	if ( mWidthPolicy == SizePolicy::WrapContent || mHeightPolicy == SizePolicy::WrapContent ) {
		bool modified = false;
		Sizef total( getMinimumSize() );

		total = PixelDensity::dpToPx( total );

		if ( mWidthPolicy == SizePolicy::WrapContent ) {
			setInternalPixelsWidth( total.getWidth() );
			modified = true;
		}

		if ( mHeightPolicy == SizePolicy::WrapContent ) {
			setInternalPixelsHeight( total.getHeight() );
			modified = true;
		}

		if ( modified )
			adjustChildren();
	}
}

}} // namespace EE::UI
