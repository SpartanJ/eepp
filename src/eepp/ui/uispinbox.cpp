#include "uilayoutpart.hpp"
#include <eepp/graphics/textureregion.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <limits>

namespace EE { namespace UI {

UISpinBox* UISpinBox::New() {
	return eeNew( UISpinBox, () );
}

UISpinBox::UISpinBox() :
	UIWidget( "spinbox" ),
	mMinValue( 0.f ),
	mMaxValue( std::numeric_limits<double>::max() ),
	mValue( 0 ),
	mClickStep( 1.f ),
	mModifyingVal( false ) {
	mFlags |= UI_SCROLLABLE;
	mInput = UITextInput::NewWithTag( "spinbox::input" );
	// The composite measures the input's natural height; the input fills its assigned bounds.
	mInput->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	mInput->setVisible( true );
	mInput->setEnabled( true );
	mInput->setParent( this );
	mInput->setFlags( UI_SCROLLABLE );

	auto cb = [this]( const Event* ) { adjustChildren(); };

	// The buttons follow their margins and size policies, which a theme can change.
	mPushUp = UILayoutPart::NewWithTag( "spinbox::btnup", [this]() { adjustChildren(); } );
	mPushUp->setVisible( true );
	mPushUp->setEnabled( true );
	mPushUp->setParent( this );
	mPushUp->setSize( 8, 8 );
	mPushUp->on( Event::OnSizeChange, cb );

	mPushDown = UILayoutPart::NewWithTag( "spinbox::btndown", [this]() { adjustChildren(); } );
	mPushDown->setVisible( true );
	mPushDown->setEnabled( true );
	mPushDown->setParent( this );
	mPushDown->setSize( 8, 8 );
	mPushDown->on( Event::OnSizeChange, cb );

	mInput->setAllowOnlyNumbers( true, false );
	mInput->on( Event::OnBufferChange, [this]( auto event ) { onBufferChange( event ); } );
	mCommitOnEnterCb = mInput->on( Event::OnPressEnter, [this]( auto ) { commitText(); } );
	mCommitOnFocusLossCb = mInput->on( Event::OnFocusLoss, [this]( auto ) { commitText(); } );
	double val = mValue;
	mValue += 1;
	setValue( val );

	applyDefaultTheme();
}

UISpinBox::~UISpinBox() {
	// The input outlives this (children are deleted by Node) and loses the focus when deleted.
	mInput->removeEventListener( mCommitOnEnterCb );
	mInput->removeEventListener( mCommitOnFocusLossCb );
}

Uint32 UISpinBox::onKeyDown( const KeyEvent& event ) {
	if ( event.getKeyCode() == KEY_UP || event.getKeyCode() == KEY_DOWN ) {
		addValue( event.getKeyCode() == KEY_UP ? mClickStep : -mClickStep );
		return 1;
	}
	return UIWidget::onKeyDown( event );
}

Uint32 UISpinBox::onMouseWheel( const Vector2f& offset, bool flipped ) {
	// The input and buttons change the value through the wheel's discrete MouseUp messages.
	if ( offset.y != 0.f )
		return 1;
	return UIWidget::onMouseWheel( offset, flipped );
}

Uint32 UISpinBox::getType() const {
	return UI_TYPE_SPINBOX;
}

bool UISpinBox::isType( const Uint32& type ) const {
	return UISpinBox::getType() == type ? true : UIWidget::isType( type );
}

void UISpinBox::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	setThemeSkin( Theme, "spinbox" );

	mInput->setThemeSkin( Theme, "spinbox_input" );
	mPushUp->setThemeSkin( Theme, "spinbox_btnup" );
	mPushDown->setThemeSkin( Theme, "spinbox_btndown" );

	UISkin* tSkin = NULL;

	tSkin = mPushUp->getSkin();

	if ( NULL != tSkin ) {
		mPushUp->setSize( tSkin->getSize() );
	}

	tSkin = mPushDown->getSkin();

	if ( NULL != tSkin ) {
		mPushDown->setSize( tSkin->getSize() );
	}

	adjustChildren();
	onThemeLoaded();
}

// How far into the field the buttons reach from its right edge: the one that reaches furthest,
// with its right margin.
static Float buttonsExtent( const UIWidget* up, const UIWidget* down ) {
	return eemax( up->getPixelsSize().getWidth() + up->getLayoutPixelsMargin().Right,
				  down->getPixelsSize().getWidth() + down->getLayoutPixelsMargin().Right );
}

// The buttons' minimum size in pixels, given by the style or from code.
static Sizef buttonMinSizePx( const UIWidget* button ) {
	return static_cast<const UILayoutPart*>( button )->getLayoutMinSizePx();
}

Float UISpinBox::getMinIntrinsicWidth() const {
	// The content width, whatever the size policy: hosts such as HTML inputs measure it after
	// fixing the widget to its used size.
	if ( !mInput || !mPushUp || !mPushDown )
		return 0;
	const auto& padding = mInput->getPixelsPadding();
	// Text metrics lazily refresh their existing cache.
	return eeceil( mInput->getTextWidth() ) + padding.Left + padding.Right +
		   buttonsExtent( mPushUp, mPushDown );
}

Float UISpinBox::getMaxIntrinsicWidth() const {
	return getMinIntrinsicWidth();
}

void UISpinBox::adjustChildren() {
	// Child construction and initial style application can notify before both buttons exist.
	if ( !mInput || !mPushUp || !mPushDown )
		return;

	if ( mWidthPolicy == SizePolicy::WrapContent )
		setInternalPixelsWidth( getMinIntrinsicWidth() );

	const Rectf& upMargin = mPushUp->getLayoutPixelsMargin();
	const Rectf& downMargin = mPushDown->getLayoutPixelsMargin();
	const bool buttonsFill = mPushUp->getLayoutHeightPolicy() == SizePolicy::MatchParent &&
							 mPushDown->getLayoutHeightPolicy() == SizePolicy::MatchParent;

	if ( mHeightPolicy == SizePolicy::WrapContent ) {
		// Measure the line, not the assigned input height, so live font/padding changes can
		// grow and shrink the spinbox without the child competing with a fixed parent height.
		const auto& padding = mInput->getPixelsPadding();
		Float height =
			mInput
				->fitMinMaxSizePx(
					{ mInput->getPixelsSize().getWidth(),
					  eemax<int>( mInput->getTextCache()->getLineSpacing(),
								  PixelDensity::dpToPxI( mInput->getSkinSize().getHeight() ) ) +
						  padding.Top + padding.Bottom } )
				.getHeight();
		// Buttons that share its height need room for their minimum heights.
		if ( buttonsFill )
			height = eemax( height, eeceil( buttonMinSizePx( mPushUp ).getHeight() +
											buttonMinSizePx( mPushDown ).getHeight() +
											upMargin.Top + downMargin.Bottom ) );
		setInternalPixelsHeight( height );
	}

	// Buttons that match the spin box's height share it, inside their outer margins, so they
	// fill a field of any height; others keep their own height and are centered.
	if ( buttonsFill ) {
		const Float available =
			eemax( 0.f, eefloor( mSize.getHeight() - upMargin.Top - downMargin.Bottom ) );
		// Equal halves, mirrors of each other, an odd pixel left between them; but for what the
		// lower button's minimum height needs from the upper half.
		const Float half = eefloor( available * 0.5f );
		const Float downMin = eeceil( buttonMinSizePx( mPushDown ).getHeight() );
		mPushUp->setPixelsHeight( eemax( 0.f, eemin( half, available - downMin ) ) );
		// The lower button ends at the bottom; one that its minimum height made start past the
		// middle takes everything under the upper one, and none starts above its end.
		const Float upHeight = mPushUp->getPixelsSize().getHeight();
		mPushDown->setPixelsHeight( eemax( 0.f, upHeight < half ? available - upHeight : half ) );
		const Float downHeight = mPushDown->getPixelsSize().getHeight();
		mPushUp->setPixelsPosition( mSize.getWidth() - mPushUp->getPixelsSize().getWidth() -
										upMargin.Right,
									eefloor( upMargin.Top ) );
		mPushDown->setPixelsPosition(
			mSize.getWidth() - mPushDown->getPixelsSize().getWidth() - downMargin.Right,
			eefloor( upMargin.Top ) + eemax( upHeight, available - downHeight ) );
	} else {
		const Float posY = eefloor( ( mSize.getHeight() - mPushUp->getPixelsSize().getHeight() -
									  mPushDown->getPixelsSize().getHeight() ) *
									0.5f );
		mPushUp->setPixelsPosition(
			mSize.getWidth() - mPushUp->getPixelsSize().getWidth() - upMargin.Right, posY );
		mPushDown->setPixelsPosition( mSize.getWidth() - mPushDown->getPixelsSize().getWidth() -
										  downMargin.Right,
									  posY + mPushUp->getPixelsSize().getHeight() );
	}

	mInput->setPixelsSize( eemax( 0.f, mSize.getWidth() - buttonsExtent( mPushUp, mPushDown ) ),
						   mSize.getHeight() );
	mInput->setPixelsPosition( 0, 0 );
}

void UISpinBox::onAutoSize() {
	adjustChildren();
}

void UISpinBox::setPadding( const Rectf& padding ) {
	mInput->setPadding( padding );

	UIWidget::setPadding( padding );
}

const Rectf& UISpinBox::getPadding() const {
	return mInput->getPadding();
}

void UISpinBox::setClickStep( const double& step ) {
	mClickStep = step;
}

const double& UISpinBox::getClickStep() const {
	return mClickStep;
}

Uint32 UISpinBox::onMessage( const NodeMessage* Msg ) {
	switch ( Msg->getMsg() ) {
		case NodeMessage::LayoutAttributeChange:
			if ( Msg->getSender() == mInput &&
				 ( layoutInvalidationFromMessage( Msg ) &
				   toLayoutInvalidationFlags( LayoutInvalidationReason::IntrinsicSize ) ) ) {
				adjustChildren();
				return 1;
			}
			break;
		case NodeMessage::MouseClick: {
			if ( Msg->getFlags() & EE_BUTTON_LMASK ) {
				if ( Msg->getSender() == mPushUp ) {
					addValue( mClickStep );
				} else if ( Msg->getSender() == mPushDown ) {
					addValue( -mClickStep );
				}
			}

			return 1;
		}
		case NodeMessage::MouseUp: {
			// Only a focused field steps, so moving over one while scrolling keeps its value.
			if ( ( Msg->getFlags() & EE_BUTTONS_WUWD ) && hasFocusWithin() ) {
				addValue( Msg->getFlags() & EE_BUTTON_WUMASK ? mClickStep : -mClickStep );
				return 1;
			}
			break;
		}
	}

	return 0;
}

void UISpinBox::addValue( const double& value ) {
	if ( mInput->getText().empty() )
		mInput->setText( String::toString( static_cast<Int32>( mMinValue ) ) );

	setValue( mValue + value );
}

UISpinBox* UISpinBox::setValue( const double& val ) {
	double newVal = eeclamp( val, mMinValue, mMaxValue );
	double iValN = (double)(Int64)newVal;
	double fValN = (double)iValN;
	bool valueChanged = mValue != newVal;

	mValue = newVal;

	mModifyingVal = true;
	if ( fValN == newVal ) {
		mInput->setText( String::toString( (Int64)iValN ) );
	} else {
		mInput->setText( String::fromDouble( newVal, "", "", 6 ) );
	}
	mModifyingVal = false;

	if ( valueChanged ) {
		onValueChange();
		notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
	}
	return this;
}

void UISpinBox::onBufferChange( const Event* ) {
	if ( mModifyingVal )
		return;

	// While typing, the text is left as typed: a partial value ("1" on the way to "14", or an
	// empty text) may be out of range. Only valid values apply; commitText fixes the rest.
	if ( mInput->getText().empty() )
		return;

	if ( '.' == mInput->getText()[mInput->getText().size() - 1] ) {
		Uint32 pos = (Uint32)mInput->getText().find_first_of( "." );

		if ( pos != mInput->getText().size() - 1 )
			mInput->setText( mInput->getText().substr( 0, mInput->getText().size() - 1 ) );
	} else {
		double val = mValue;
		bool res = String::fromString( val, mInput->getText() );
		if ( res && val != mValue && val >= mMinValue && val <= mMaxValue )
			setValue( val );
	}
}

void UISpinBox::commitText() {
	double val = mValue;
	if ( !mInput->getText().empty() )
		String::fromString( val, mInput->getText() );
	setValue( val );
}

void UISpinBox::onSizeChange() {
	UIWidget::onSizeChange();

	adjustChildren();
}

void UISpinBox::onPositionChange() {
	UIWidget::onPositionChange();

	adjustChildren();
}

const double& UISpinBox::getValue() const {
	return mValue;
}

UISpinBox* UISpinBox::setMinValue( const double& minVal ) {
	mMinValue = minVal;

	if ( mValue < mMinValue )
		setValue( mMinValue );

	return this;
}

const double& UISpinBox::getMinValue() const {
	return mMinValue;
}

UISpinBox* UISpinBox::setMaxValue( const double& maxVal ) {
	mMaxValue = maxVal;

	if ( mValue > mMaxValue )
		setValue( mMaxValue );

	return this;
}

const double& UISpinBox::getMaxValue() const {
	return mMaxValue;
}

UINode* UISpinBox::getButtonPushUp() const {
	return mPushUp;
}

UINode* UISpinBox::getButtonPushDown() const {
	return mPushDown;
}

UITextInput* UISpinBox::getTextInput() const {
	return mInput;
}

UISpinBox* UISpinBox::allowFloatingPoint( bool allow ) {
	mInput->setAllowOnlyNumbers( true, allow );

	return this;
}

bool UISpinBox::dotsInNumbersAllowed() {
	return mInput->floatingPointAllowed();
}

void UISpinBox::onAlphaChange() {
	UINode::onAlphaChange();

	mInput->setAlpha( mAlpha );
	mPushUp->setAlpha( mAlpha );
	mPushDown->setAlpha( mAlpha );
}

void UISpinBox::onPaddingChange() {
	adjustChildren();
	UIWidget::onPaddingChange();
}

std::string UISpinBox::getPropertyString( const PropertyDefinition* propertyDef,
										  const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::MinValue:
			return String::fromDouble( getMinValue() );
		case PropertyId::MaxValue:
			return String::fromDouble( getMaxValue() );
		case PropertyId::Value:
			return String::fromDouble( getValue() );
		case PropertyId::ClickStep:
			return String::fromDouble( getClickStep() );
		case PropertyId::Text:
		case PropertyId::Focusable:
		case PropertyId::AllowEditing:
		case PropertyId::MaxLength:
		case PropertyId::Numeric:
		case PropertyId::AllowFloat:
		case PropertyId::Hint:
		case PropertyId::HintColor:
		case PropertyId::HintShadowColor:
		case PropertyId::HintShadowOffset:
		case PropertyId::HintFontSize:
		case PropertyId::HintFontFamily:
		case PropertyId::HintFontStyle:
		case PropertyId::HintStrokeWidth:
		case PropertyId::HintStrokeColor:
		case PropertyId::HintDisplay:
		case PropertyId::Color:
		case PropertyId::TextShadowColor:
		case PropertyId::TextShadowOffset:
		case PropertyId::SelectionColor:
		case PropertyId::SelectionBackColor:
		case PropertyId::FontFamily:
		case PropertyId::FontSize:
		case PropertyId::FontStyle:
		case PropertyId::FontWeight:
		case PropertyId::TextDecoration:
		case PropertyId::Wordwrap:
		case PropertyId::TextStrokeWidth:
		case PropertyId::TextStrokeColor:
		case PropertyId::TextSelection:
		case PropertyId::TextAlign:
			return mInput->getPropertyString( propertyDef, propertyIndex );
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UISpinBox::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::MinValue, PropertyId::MaxValue, PropertyId::Value,
				   PropertyId::ClickStep };
	auto input = { PropertyId::Text,
				   PropertyId::AllowEditing,
				   PropertyId::MaxLength,
				   PropertyId::Numeric,
				   PropertyId::AllowFloat,
				   PropertyId::Hint,
				   PropertyId::HintColor,
				   PropertyId::HintShadowColor,
				   PropertyId::HintShadowOffset,
				   PropertyId::HintFontSize,
				   PropertyId::HintFontFamily,
				   PropertyId::HintFontStyle,
				   PropertyId::HintStrokeWidth,
				   PropertyId::HintStrokeColor,
				   PropertyId::HintDisplay,
				   PropertyId::Color,
				   PropertyId::TextShadowColor,
				   PropertyId::TextShadowOffset,
				   PropertyId::SelectionColor,
				   PropertyId::SelectionBackColor,
				   PropertyId::FontFamily,
				   PropertyId::FontSize,
				   PropertyId::FontStyle,
				   PropertyId::TextDecoration,
				   PropertyId::Wordwrap,
				   PropertyId::TextStrokeWidth,
				   PropertyId::TextStrokeColor,
				   PropertyId::TextSelection,
				   PropertyId::TextAlign };
	props.insert( props.end(), local.begin(), local.end() );
	props.insert( props.end(), input.begin(), input.end() );
	return props;
}

bool UISpinBox::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	bool attributeSet = true;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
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
		case PropertyId::Text:
		case PropertyId::Focusable:
		case PropertyId::AllowEditing:
		case PropertyId::MaxLength:
		case PropertyId::Numeric:
		case PropertyId::AllowFloat:
		case PropertyId::Hint:
		case PropertyId::HintColor:
		case PropertyId::HintShadowColor:
		case PropertyId::HintShadowOffset:
		case PropertyId::HintFontSize:
		case PropertyId::HintFontFamily:
		case PropertyId::HintFontStyle:
		case PropertyId::HintStrokeWidth:
		case PropertyId::HintStrokeColor:
		case PropertyId::HintDisplay:
		case PropertyId::Color:
		case PropertyId::TextShadowColor:
		case PropertyId::TextShadowOffset:
		case PropertyId::SelectionColor:
		case PropertyId::SelectionBackColor:
		case PropertyId::FontFamily:
		case PropertyId::FontSize:
		case PropertyId::FontStyle:
		case PropertyId::FontWeight:
		case PropertyId::TextDecoration:
		case PropertyId::Wordwrap:
		case PropertyId::TextStrokeWidth:
		case PropertyId::TextStrokeColor:
		case PropertyId::TextSelection:
		case PropertyId::TextAlign:
			return mInput->applyProperty( attribute );
		default:
			attributeSet = UIWidget::applyProperty( attribute );
			break;
	}

	return attributeSet;
}

}} // namespace EE::UI
