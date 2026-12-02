#include <eepp/graphics/text.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uidensityreflow.hpp>

namespace EE { namespace UI {

UICheckBox* UICheckBox::New() {
	return eeNew( UICheckBox, () );
}

UICheckBox* UICheckBox::NewWithTag( const std::string& tag ) {
	return eeNew( UICheckBox, ( tag ) );
}

UICheckBox::UICheckBox() : UICheckBox( "checkbox" ) {}

UICheckBox::UICheckBox( const std::string& tag ) :
	UITextView( tag ), mChecked( false ), mTextSeparation( 4 ) {
	setTabFocusable();
	auto cb = [this]( const Event* ) { onAutoSize(); };

	mActiveButton = UIWidget::NewWithTag( tag + "::active" );
	mActiveButton->setVisible( false );
	mActiveButton->setEnabled( true );
	mActiveButton->setParent( this );
	mActiveButton->setPosition( 0, 0 );
	mActiveButton->setSize( 8, 8 );
	mActiveButton->on( Event::OnSizeChange, cb );
	mActiveButton->unsetTabFocusable();

	mInactiveButton = UIWidget::NewWithTag( tag + "::inactive" );
	mInactiveButton->setVisible( true );
	mInactiveButton->setEnabled( true );
	mInactiveButton->setParent( this );
	mInactiveButton->setPosition( 0, 0 );
	mInactiveButton->setSize( 8, 8 );
	mInactiveButton->on( Event::OnSizeChange, cb );
	mInactiveButton->unsetTabFocusable();

	onPaddingChange();

	applyDefaultTheme();
}

UICheckBox::~UICheckBox() {}

Uint32 UICheckBox::getType() const {
	return UI_TYPE_CHECKBOX;
}

bool UICheckBox::isType( const Uint32& type ) const {
	return UICheckBox::getType() == type ? true : UITextView::isType( type );
}

void UICheckBox::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	setThemeSkin( Theme, "checkbox" );

	mActiveButton->setThemeSkin( Theme, "checkbox_active" );
	mInactiveButton->setThemeSkin( Theme, "checkbox_inactive" );

	onThemeLoaded();
}

void UICheckBox::onThemeLoaded() {
	UISkin* tSkin = mActiveButton->getSkin();

	if ( tSkin )
		mActiveButton->setSize( tSkin->getSize() );

	tSkin = mInactiveButton->getSkin();

	if ( NULL != tSkin )
		mInactiveButton->setSize( tSkin->getSize() );

	setMinSize( mActiveButton->getSkinSize() );

	onPaddingChange();

	UIWidget::onThemeLoaded();
}

Float UICheckBox::getMinIntrinsicWidth() const {
	// The content width, whatever the size policy: hosts such as HTML inputs measure it after
	// fixing the widget to its used size. Text metrics lazily refresh their existing cache.
	return (int)const_cast<UICheckBox*>( this )->getTextWidth() + mPaddingPx.Left +
		   mPaddingPx.Right + mActiveButton->getPixelsSize().getWidth() +
		   ( mString.empty() ? 0.f : PixelDensity::dpToPx( mTextSeparation ) );
}

Float UICheckBox::getMaxIntrinsicWidth() const {
	return getMinIntrinsicWidth();
}

Float UICheckBox::getIntrinsicHeight() const {
	// Without text the check box is just its indicator: an empty line's height would leave the
	// indicator centered above the bottom edge, where inline layout puts the baseline.
	Float height = mActiveButton->getPixelsSize().getHeight();
	if ( !mString.empty() )
		height = eemax( height, (Float)(int)const_cast<UICheckBox*>( this )->getTextHeight() );
	return height + mPaddingPx.Top + mPaddingPx.Bottom;
}

void UICheckBox::onAutoSize() {
	if ( mFlags & UI_AUTO_SIZE ) {
		if ( getSize().getWidth() == 0 )
			setInternalPixelsWidth( getMinIntrinsicWidth() );

		// In pixels: the dp setter would round the pixel width set above through dp.
		if ( getSize().getHeight() == 0 ) {
			setInternalPixelsHeight( mActiveButton->getPixelsSize().getHeight() + mPaddingPx.Top +
									 mPaddingPx.Bottom );
		}
	}

	if ( mWidthPolicy == SizePolicy::WrapContent )
		setInternalPixelsWidth( getMinIntrinsicWidth() );

	if ( mHeightPolicy == SizePolicy::WrapContent )
		setInternalPixelsHeight( getIntrinsicHeight() );

	alignFix();
}

void UICheckBox::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	UITextView::onBeforePixelDensityReflow( reflow );
	// The indicator children rebuild their sizes after the label.
	reflow.restoreAfterLayout( [this]( const UIDensityReflow& ) { onAutoSize(); } );
}

void UICheckBox::onSizeChange() {
	alignFix();
	UITextView::onSizeChange();
}

void UICheckBox::onTextChanged() {
	sendCommonEvent( Event::OnTextChanged );
	invalidateDraw();
}

Uint32 UICheckBox::onMessage( const NodeMessage* msg ) {
	switch ( msg->getMsg() ) {
		case NodeMessage::MouseClick: {
			if ( msg->getFlags() & EE_BUTTON_LMASK ) {
				if ( CheckMode::TextAndButton == mCheckMode ||
					 ( msg->getSender() == mActiveButton || msg->getSender() == mInactiveButton ) )
					switchState();
			}

			if ( NULL != getEventDispatcher() &&
				 ( msg->getSender() == mActiveButton || msg->getSender() == mInactiveButton ) ) {
				sendMouseEvent( Event::MouseClick, getEventDispatcher()->getMousePos(),
								getEventDispatcher()->getPressTrigger() );
			}

			return 1;
		}
	}

	return 0;
}

void UICheckBox::switchState() {
	setChecked( !mChecked );
}

UICheckBox* UICheckBox::setChecked( const bool& checked ) {
	if ( checked == mChecked )
		return this;

	if ( !checked ) {
		mActiveButton->setVisible( false );
		mInactiveButton->setVisible( true );

		mChecked = false;
		unsetFlags( UI_CHECKED );
		popState( UIState::StateChecked );
	} else {
		mActiveButton->setVisible( true );
		mInactiveButton->setVisible( false );

		mChecked = true;
		setFlags( UI_CHECKED );
		pushState( UIState::StateChecked );
	}

	alignFix();

	onValueChange();
	notifyAccessibilityEvent( AccessibilityEvent::StateChanged );

	return this;
}

const bool& UICheckBox::isChecked() const {
	return mChecked;
}

void UICheckBox::onPaddingChange() {
	alignFix();
	UITextView::onPaddingChange();
}

void UICheckBox::onDirectionChanged() {
	UITextView::onDirectionChanged();
	alignFix();
}

void UICheckBox::alignFix() {
	UITextView::alignFix();
	alignWithInlineStartIndicator( mActiveButton, mInactiveButton,
								   PixelDensity::dpToPx( mTextSeparation ) );
}

UIWidget* UICheckBox::getCheckedButton() const {
	return mActiveButton;
}

UIWidget* UICheckBox::getInactiveButton() const {
	return mInactiveButton;
}

UIWidget* UICheckBox::getCurrentButton() const {
	return mChecked ? mActiveButton : mInactiveButton;
}

Int32 UICheckBox::getTextSeparation() const {
	return mTextSeparation;
}

void UICheckBox::setTextSeparation( const Int32& textSeparation ) {
	mTextSeparation = textSeparation;

	setPadding( getPadding() );
}

std::string UICheckBox::getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Selected:
		case PropertyId::Value:
			return isChecked() ? "true" : "false";
		case PropertyId::CheckMode:
			return mCheckMode == CheckMode::TextAndButton ? "element" : "button";
		default:
			return UITextView::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UICheckBox::getPropertiesImplemented() const {
	auto props = UITextView::getPropertiesImplemented();
	props.push_back( PropertyId::Checked );
	props.push_back( PropertyId::CheckMode );
	return props;
}

bool UICheckBox::getCheckMode() const {
	return mCheckMode;
}

void UICheckBox::setCheckMode( UICheckBox::CheckMode mode ) {
	mCheckMode = mode;
}

bool UICheckBox::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Selected:
		case PropertyId::Value:
			setChecked( attribute.asBool() );
			break;
		case PropertyId::CheckMode:
			setCheckMode( String::toLower( attribute.value() ) == "button"
							  ? CheckMode::Button
							  : CheckMode::TextAndButton );
			break;
		case PropertyId::Tooltip:
			if ( mActiveButton )
				mActiveButton->applyProperty( attribute );
		default:
			return UITextView::applyProperty( attribute );
	}

	return true;
}

Uint32 UICheckBox::onKeyDown( const KeyEvent& event ) {
	UITextView::onKeyDown( event );

	if ( event.getKeyCode() == KEY_SPACE ) {
		if ( mLastTick == 0 || Sys::getTicks() - mLastTick > 250 ) {
			mLastTick = Sys::getTicks();

			setChecked( !mChecked );

			return 1;
		}
	}

	return UITextView::onKeyDown( event );
}

void UICheckBox::onAlphaChange() {
	UITextView::onAlphaChange();

	mActiveButton->setAlpha( mAlpha );
	mInactiveButton->setAlpha( mAlpha );
}

}} // namespace EE::UI
