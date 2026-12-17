#include "uilayoutpart.hpp"
#include <eepp/graphics/textureregion.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uistyle.hpp>

namespace EE { namespace UI {

UIScrollBar* UIScrollBar::New() {
	return eeNew( UIScrollBar, () );
}

UIScrollBar* UIScrollBar::NewHorizontal() {
	return eeNew( UIScrollBar, ( "scrollbar", UIOrientation::Horizontal ) );
}

UIScrollBar* UIScrollBar::NewVertical() {
	return eeNew( UIScrollBar, ( "scrollbar", UIOrientation::Vertical ) );
}

UIScrollBar* UIScrollBar::NewWithTag( const std::string& tag ) {
	return eeNew( UIScrollBar, ( tag, UIOrientation::Vertical ) );
}

UIScrollBar* UIScrollBar::NewHorizontalWithTag( const std::string& tag ) {
	return eeNew( UIScrollBar, ( tag, UIOrientation::Horizontal ) );
}

UIScrollBar* UIScrollBar::NewVerticalWithTag( const std::string& tag ) {
	return eeNew( UIScrollBar, ( tag, UIOrientation::Vertical ) );
}

UIScrollBar::UIScrollBar( const std::string& tag, const UIOrientation& orientation ) :
	UIWidget( tag ),
#ifdef EE_PLATFORM_TOUCH
	mScrollBarStyle( NoButtons )
#else
	mScrollBarStyle( TwoButtons )
#endif
{
	mFlags |= UI_AUTO_SIZE;

	setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// The step buttons are as large as their minimum sizes.
	const auto onButtonMinSizeChange = [this]() { fitButtonsToMinSize(); };
	if ( orientation == UIOrientation::Vertical ) {
		mBtnDown = UILayoutPart::NewWithTag( mTag + "::btndown", onButtonMinSizeChange );
		mBtnUp = UILayoutPart::NewWithTag( mTag + "::btnup", onButtonMinSizeChange );
	} else {
		// mBtnUp steps back, so in a horizontal bar it is the left button.
		mBtnDown = UILayoutPart::NewWithTag( mTag + "::btnright", onButtonMinSizeChange );
		mBtnUp = UILayoutPart::NewWithTag( mTag + "::btnleft", onButtonMinSizeChange );
	}
	mBtnUp->setParent( this );
	mBtnUp->setSize( 8, 8 );
	mBtnDown->setParent( this );
	mBtnDown->setSize( 8, 8 );
	for ( int i = 0; i < 2; ++i )
		mButtonFitted[i] = mButtonOwn[i] = Sizef( 8, 8 );
	// The buttons take their size from the style after the bar has laid them out; the slider sits
	// between them, so lay out again whenever they change.
	mBtnUp->on( Event::OnSizeChange, [this]( const Event* ) { adjustChildren(); } );
	mBtnDown->on( Event::OnSizeChange, [this]( const Event* ) { adjustChildren(); } );

	mSlider = eeNew(
		UISlider, ( mTag + ( orientation == UIOrientation::Vertical ? "::vslider" : "::hslider" ),
					orientation, false ) );
	mSlider->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	mSlider->setOrientation( orientation );
	mSlider->setParent( this );
	// Embedded scrollbars are implementation parts, not additional sequential focus targets.
	mSlider->unsetTabFocusable();
	mSlider->setAllowHalfSliderOut( false );
	mSlider->setExpandBackground( false );
	mSlider->on( Event::OnValueChange, [this]( auto event ) { onValueChangeCb( event ); } );
	if ( orientation == UIOrientation::Vertical ) {
		mSlider->getSliderButton()->setElementTag( mTag + "::vbutton" );
		mSlider->getBackSlider()->setElementTag( mTag + "::vback" );
	} else {
		mSlider->getSliderButton()->setElementTag( mTag + "::hbutton" );
		mSlider->getBackSlider()->setElementTag( mTag + "::hback" );
	}

	applyDefaultTheme();
	// The thickness the bar starts with is its own; one given before any style fits it stays.
	mFittedThickness = isVertical() ? getSize().getWidth() : getSize().getHeight();
	mOwnThickness = mFittedThickness;
}

UIScrollBar::~UIScrollBar() {}

Uint32 UIScrollBar::getType() const {
	return UI_TYPE_SCROLLBAR;
}

bool UIScrollBar::isType( const Uint32& type ) const {
	return UIScrollBar::getType() == type ? true : UIWidget::isType( type );
}

void UIScrollBar::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	if ( !isVertical() ) {
		UINode::setThemeSkin( Theme, "hscrollbar" );
		mSlider->setThemeSkin( Theme, "hscrollbar_slider" );
		mSlider->getBackSlider()->setThemeSkin( Theme, "hscrollbar_bg" );
		mSlider->getSliderButton()->setThemeSkin( Theme, "hscrollbar_button" );
		mBtnUp->setThemeSkin( Theme, "hscrollbar_btnup" );
		mBtnDown->setThemeSkin( Theme, "hscrollbar_btndown" );
	} else {
		UINode::setThemeSkin( Theme, "vscrollbar" );
		mSlider->setThemeSkin( Theme, "vscrollbar_slider" );
		mSlider->getBackSlider()->setThemeSkin( Theme, "vscrollbar_bg" );
		mSlider->getSliderButton()->setThemeSkin( Theme, "vscrollbar_button" );
		mBtnUp->setThemeSkin( Theme, "vscrollbar_btnup" );
		mBtnDown->setThemeSkin( Theme, "vscrollbar_btndown" );
	}

	UISkin* tSkin = mBtnUp->getSkin();

	if ( NULL != tSkin ) {
		mBtnUp->setSize( tSkin->getSize() );
	}

	tSkin = mBtnDown->getSkin();

	if ( NULL != tSkin ) {
		mBtnDown->setSize( tSkin->getSize() );
	}

	adjustChildren();

	mSlider->adjustChildren();

	onThemeLoaded();
}

void UIScrollBar::onAutoSize() {
	if ( mSlider == nullptr )
		return;

	Sizef size;
	UISkin* tSkin = mSlider->getBackSlider()->getSkin();

	if ( NULL != tSkin ) {
		size = PixelDensity::pxToDp( tSkin->getPixelsSize() );

		setMinSize( size );

		if ( mFlags & UI_AUTO_SIZE ) {
			if ( mSlider->isVertical() ) {
				mSlider->setSize( size.getWidth(), getSize().getHeight() );
				setWidth( size.getWidth() );
			} else {
				mSlider->setSize( getSize().getWidth(), size.getHeight() );
				setHeight( size.getHeight() );
			}
		}
	} else if ( NULL != mSlider->getSliderButton() ) {
		tSkin = mSlider->getSliderButton()->getSkin();

		if ( NULL != tSkin ) {
			size = PixelDensity::pxToDp( tSkin->getPixelsSize() );

			setMinSize( size );

			if ( mFlags & UI_AUTO_SIZE ) {
				if ( mSlider->isVertical() ) {
					setWidth( size.getWidth() );
				} else {
					setHeight( size.getHeight() );
				}
			}
		}
	}

	if ( mWidthPolicy == SizePolicy::WrapContent || mHeightPolicy == SizePolicy::WrapContent ) {
		size = mSlider->getPixelsSize() + mPaddingPx;

		if ( mScrollBarStyle == TwoButtons ) {
			if ( mSlider->isVertical() ) {
				size.y +=
					mBtnDown->getPixelsSize().getHeight() + mBtnUp->getPixelsSize().getHeight();
			} else {
				size.x += mBtnDown->getPixelsSize().getWidth() + mBtnUp->getPixelsSize().getWidth();
			}
		}

		if ( mWidthPolicy == SizePolicy::WrapContent ) {
			setInternalPixelsWidth( size.getWidth() );
		}

		if ( mHeightPolicy == SizePolicy::WrapContent ) {
			setInternalPixelsHeight( size.getHeight() );
		}

		adjustChildren();
	}
}

void UIScrollBar::onSizeChange() {
	// A thickness given to the bar, not one a minimum holds it at, is its own.
	if ( mFittedThickness >= 0 ) {
		const Float current = isVertical() ? getSize().getWidth() : getSize().getHeight();
		const Float minimum = isVertical() ? getMinSize().getWidth() : getMinSize().getHeight();
		if ( current != mFittedThickness && current > minimum )
			mOwnThickness = current;
	}
	onAutoSize();

	adjustChildren();

	UIWidget::onSizeChange();
}

void UIScrollBar::adjustChildren() {
	if ( mNodeFlags & NODE_FLAG_FREE_USE )
		return;

	mNodeFlags |= NODE_FLAG_FREE_USE;

	mBtnUp->setPosition( 0, 0 );

	switch ( mScrollBarStyle ) {
		case NoButtons: {
			mBtnDown->setVisible( false )->setEnabled( false );
			mBtnUp->setVisible( false )->setEnabled( false );

			if ( !isVertical() ) {
				mSlider->setSize( getSize() - mPadding )
					->setPosition( mPadding.Left, mPadding.Top )
					->centerVertical();
			} else {
				mSlider->setSize( getSize() - mPadding )
					->setPosition( mPadding.Left, mPadding.Top )
					->centerHorizontal();
			}

			break;
		}
		case TwoButtons:
		default: {
			mBtnDown->setVisible( true )->setEnabled( true );
			mBtnUp->setVisible( true )->setEnabled( true );

			if ( !isVertical() ) {
				mBtnUp->setPosition( mPadding.Left, mPadding.Top );
				mBtnDown->setPosition( getSize().getWidth() - mBtnDown->getSize().getWidth() -
										   mPadding.Right,
									   mPadding.Top );
				mSlider->setSize( getSize().getWidth() - mBtnDown->getSize().getWidth() -
									  mBtnUp->getSize().getWidth() - mPadding.Left - mPadding.Right,
								  getSize().getHeight() - mPadding.Top - mPadding.Bottom );
				mSlider->setPosition( mPadding.Left + mBtnUp->getSize().getWidth(), mPadding.Top );

				mBtnDown->centerVertical();
				mBtnUp->centerVertical();
				mSlider->centerVertical();
			} else {
				mBtnUp->setPosition( mPadding.Left, mPadding.Top );
				mBtnDown->setPosition( mPadding.Left, getSize().getHeight() -
														  mBtnDown->getSize().getHeight() -
														  mPadding.Bottom );
				mSlider->setSize( getSize().getWidth() - mPadding.Left - mPadding.Right,
								  getSize().getHeight() - mBtnDown->getSize().getHeight() -
									  mBtnUp->getSize().getHeight() - mPadding.Top -
									  mPadding.Bottom );
				mSlider->setPosition( mPadding.Left, mBtnUp->getSize().getHeight() + mPadding.Top );

				mBtnDown->centerHorizontal();
				mBtnUp->centerHorizontal();
				mSlider->centerHorizontal();
			}

			break;
		}
	}

	mSlider->adjustChildren();

	// Laying out its parts can thin the slider, whose old minimum size kept it from fitting the bar
	// when it was sized above, as when a theme with thinner scroll bars replaces another.
	if ( isVertical() ) {
		const Float width = getSize().getWidth() - mPadding.Left - mPadding.Right;
		if ( mSlider->getSize().getWidth() > width ) {
			mSlider->setWidth( width );
			mSlider->centerHorizontal();
		}
	} else {
		const Float height = getSize().getHeight() - mPadding.Top - mPadding.Bottom;
		if ( mSlider->getSize().getHeight() > height ) {
			mSlider->setHeight( height );
			mSlider->centerVertical();
		}
	}

	mNodeFlags &= ~NODE_FLAG_FREE_USE;
}

Uint32 UIScrollBar::onMessage( const NodeMessage* Msg ) {
	switch ( Msg->getMsg() ) {
		case NodeMessage::DragStart: {
			addClass( "dragging" );
			return 1;
		}
		case NodeMessage::DragStop: {
			removeClass( "dragging" );
			return 1;
		}
		case NodeMessage::LayoutAttributeChange: {
			// The slider thinned: size it to the bar again, which its old minimum size prevented.
			if ( Msg->getSender() == mSlider ) {
				adjustChildren();
				return 1;
			}
			break;
		}
		case NodeMessage::MouseClick: {
			if ( Msg->getFlags() & EE_BUTTON_LMASK ) {
				if ( Msg->getSender() == mBtnUp ) {
					mSlider->setValue( getValue() - getClickStep() );
				} else if ( Msg->getSender() == mBtnDown ) {
					mSlider->setValue( getValue() + getClickStep() );
				}
			}

			return 1;
		}
	}

	return 0;
}

void UIScrollBar::setValue( Float val, const bool& emitEvent ) {
	mSlider->setValue( val, emitEvent );
}

const Float& UIScrollBar::getValue() const {
	return mSlider->getValue();
}

void UIScrollBar::setMinValue( const Float& MinVal ) {
	mSlider->setMinValue( MinVal );
}

const Float& UIScrollBar::getMinValue() const {
	return mSlider->getMinValue();
}

void UIScrollBar::setMaxValue( const Float& MaxVal ) {
	mSlider->setMaxValue( MaxVal );
}

const Float& UIScrollBar::getMaxValue() const {
	return mSlider->getMaxValue();
}

void UIScrollBar::setClickStep( const Float& step ) {
	mSlider->setClickStep( step );
}

const Float& UIScrollBar::getClickStep() const {
	return mSlider->getClickStep();
}

Float UIScrollBar::getPageStep() const {
	return mSlider->getPageStep();
}

void UIScrollBar::setPageStep( const Float& pageStep ) {
	mSlider->setPageStep( pageStep );
}

bool UIScrollBar::isVertical() const {
	return mSlider->isVertical();
}

void UIScrollBar::onValueChangeCb( const Event* ) {
	onValueChange();
}

UISlider* UIScrollBar::getSlider() const {
	return mSlider;
}

UINode* UIScrollBar::getButtonUp() const {
	return mBtnUp;
}

UINode* UIScrollBar::getButtonDown() const {
	return mBtnDown;
}

bool UIScrollBar::getExpandBackground() const {
	return mSlider->getExpandBackground();
}

void UIScrollBar::setExpandBackground( bool expandBackground ) {
	if ( mSlider->getExpandBackground() != expandBackground ) {
		mSlider->setExpandBackground( expandBackground );

		onAutoSize();

		adjustChildren();
	}
}

std::string UIScrollBar::getPropertyString( const PropertyDefinition* propertyDef,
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
		case PropertyId::ScrollBarStyle:
			return getScrollBarType() == NoButtons ? "no-buttons" : "two-buttons";
		case PropertyId::BackgroundExpand:
			return getExpandBackground() ? "true" : "false";
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIScrollBar::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::Orientation,		PropertyId::MinValue,  PropertyId::MaxValue,
				   PropertyId::Value,			PropertyId::ClickStep, PropertyId::PageStep,
				   PropertyId::BackgroundExpand };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIScrollBar::isDragging() const {
	return mSlider->isDragging();
}

bool UIScrollBar::applyProperty( const StyleSheetProperty& attribute ) {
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
		case PropertyId::ScrollBarStyle: {
			const std::string& val = attribute.getValue();
			if ( String::iequals( val, "no-buttons" ) || String::iequals( val, "nobuttons" ) )
				setScrollBarStyle( NoButtons );
			else if ( String::iequals( val, "two-buttons" ) ||
					  String::iequals( val, "twobuttons" ) )
				setScrollBarStyle( TwoButtons );
			break;
		}
		case PropertyId::BackgroundExpand:
			setExpandBackground( attribute.asBool() );
			break;
		case PropertyId::MinWidth:
		case PropertyId::MinHeight: {
			const bool applied = UIWidget::applyProperty( attribute );
			fitThicknessToMinSize();
			return applied;
		}
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

void UIScrollBar::fitButtonsToMinSize() {
	UIWidget* buttons[2] = { mBtnUp, mBtnDown };
	for ( int i = 0; i < 2; ++i ) {
		UIWidget* button = buttons[i];
		if ( NULL == button || NULL != button->getSkin() )
			continue;
		const Sizef minSize( button->getMinSize() );
		const Sizef current( button->getSize() );
		// A size given since the last fit, above any minimum that would have grown it to it, is
		// the button's own.
		if ( current != mButtonFitted[i] && current.getWidth() > minSize.getWidth() &&
			 current.getHeight() > minSize.getHeight() ) {
			mButtonOwn[i] = current;
			mButtonFitted[i] = current;
		}
		Sizef size( current );
		if ( minSize.getWidth() > 0 && minSize.getHeight() > 0 )
			size = minSize;
		else if ( current == mButtonFitted[i] )
			// No minimum any longer: back to its own size, as far as a minimum left allows.
			size = Sizef( eemax( mButtonOwn[i].getWidth(), minSize.getWidth() ),
						  eemax( mButtonOwn[i].getHeight(), minSize.getHeight() ) );
		mButtonFitted[i] = size;
		if ( size != current )
			button->setSize( size );
	}
}

void UIScrollBar::fitThicknessToMinSize() {
	// A styled bar is as thick as its minimum size, which only ever grows a widget: follow it when
	// it shrinks too, as when a theme with thinner scroll bars replaces another. A skin sets the
	// thickness of skinned bars instead.
	if ( NULL != mSlider->getBackSlider()->getSkin() ||
		 NULL != mSlider->getSliderButton()->getSkin() )
		return;

	const Sizef minSize( getMinSize() );
	const auto declares = [this]( bool width ) {
		return mStyle && ( width ? ( mStyle->hasLocalProperty( PropertyId::Width ) ||
									 mStyle->hasLocalProperty( PropertyId::LayoutWidth ) )
								 : ( mStyle->hasLocalProperty( PropertyId::Height ) ||
									 mStyle->hasLocalProperty( PropertyId::LayoutHeight ) ) );
	};

	// A thickness the style sets, with a width or height, is not the bar's to change.
	if ( declares( isVertical() ) )
		return;

	// A length the style sets ends the automatic size of both axes, but says nothing of the
	// thickness: only without one was it ended for the bar as a whole.
	if ( !( mFlags & UI_AUTO_SIZE ) && !declares( !isVertical() ) )
		return;

	const Float minimum = isVertical() ? minSize.getWidth() : minSize.getHeight();
	const Float current = isVertical() ? getSize().getWidth() : getSize().getHeight();
	// A thickness given since the last fit, by the owner or the application, stays, and is the
	// bar's own from then on. One at the minimum is the fit's: a minimum that grows resizes the
	// bar itself.
	const bool given = mFittedThickness >= 0 && current != mFittedThickness && current != minimum;
	if ( given || mFittedThickness < 0 )
		mOwnThickness = current;
	Float thickness = minimum;
	if ( minimum <= 0 ) {
		// No minimum: a bar a minimum made thicker goes back to its own thickness.
		if ( given || mOwnThickness <= 0 ) {
			mFittedThickness = current;
			return;
		}
		thickness = mOwnThickness;
	} else if ( given ) {
		return;
	}
	mFittedThickness = thickness;
	if ( thickness == current )
		return;
	if ( isVertical() )
		setWidth( thickness );
	else
		setHeight( thickness );
}

UIScrollBar::ScrollBarType UIScrollBar::getScrollBarType() const {
	return mScrollBarStyle;
}

void UIScrollBar::setScrollBarStyle( const ScrollBarType& scrollBarType ) {
	if ( mScrollBarStyle != scrollBarType ) {
		mScrollBarStyle = scrollBarType;

		onAutoSize();

		adjustChildren();
	}
}

UIOrientation UIScrollBar::getOrientation() const {
	return mSlider->getOrientation();
}

UINode* UIScrollBar::setOrientation( const UIOrientation& orientation ) {
	if ( mSlider->getOrientation() != orientation ) {
		if ( orientation == UIOrientation::Vertical ) {
			mSlider->setElementTag( mTag + "::vslider" );
			mBtnDown->setElementTag( mTag + "::btndown" );
			mBtnUp->setElementTag( mTag + "::btnup" );
		} else {
			mSlider->setElementTag( mTag + "::hslider" );
			mBtnDown->setElementTag( mTag + "::btnright" );
			mBtnUp->setElementTag( mTag + "::btnleft" );
		}

		mSlider->setOrientation( orientation, mTag );

		applyDefaultTheme();

		adjustChildren();
	}

	return this;
}

void UIScrollBar::onAlphaChange() {
	UINode::onAlphaChange();

	mSlider->setAlpha( mAlpha );
	mBtnUp->setAlpha( mAlpha );
	mBtnDown->setAlpha( mAlpha );
}

void UIScrollBar::onPaddingChange() {
	onAutoSize();

	adjustChildren();

	UIWidget::onPaddingChange();
}

}} // namespace EE::UI
