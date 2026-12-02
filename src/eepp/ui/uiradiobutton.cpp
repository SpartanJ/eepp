#include <eepp/graphics/text.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uidensityreflow.hpp>
#include <eepp/ui/uiradiobutton.hpp>

namespace EE { namespace UI {

UIRadioButton* UIRadioButton::New() {
	return eeNew( UIRadioButton, () );
}

UIRadioButton::UIRadioButton() :
	UITextView( "radiobutton" ),
	mActiveButton( NULL ),
	mInactiveButton( NULL ),
	mActive( false ),
	mTextSeparation( 4 ) {
	setTabFocusable();
	auto cb = [this]( const Event* ) { onAutoSize(); };

	mActiveButton = UIWidget::NewWithTag( "radiobutton::active" );
	mActiveButton->setVisible( false );
	mActiveButton->setEnabled( true );
	mActiveButton->setParent( this );
	mActiveButton->setPosition( 0, 0 );
	mActiveButton->setSize( 8, 8 );
	mActiveButton->on( Event::OnSizeChange, cb );
	mActiveButton->unsetTabFocusable();

	mInactiveButton = UIWidget::NewWithTag( "radiobutton::inactive" );
	mInactiveButton->setVisible( true );
	mInactiveButton->setEnabled( true );
	mInactiveButton->setParent( this );
	mInactiveButton->setPosition( 0, 0 );
	mInactiveButton->setSize( 9, 8 );
	mInactiveButton->on( Event::OnSizeChange, cb );
	mInactiveButton->unsetTabFocusable();

	onPaddingChange();

	applyDefaultTheme();
}

UIRadioButton::~UIRadioButton() {}

Uint32 UIRadioButton::getType() const {
	return UI_TYPE_RADIOBUTTON;
}

bool UIRadioButton::isType( const Uint32& type ) const {
	return UIRadioButton::getType() == type ? true : UITextView::isType( type );
}

void UIRadioButton::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );
	setThemeSkin( Theme, "radiobutton" );

	mActiveButton->setThemeSkin( Theme, "radiobutton_active" );
	mInactiveButton->setThemeSkin( Theme, "radiobutton_inactive" );

	onThemeLoaded();
}

void UIRadioButton::onThemeLoaded() {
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

Float UIRadioButton::getMinIntrinsicWidth() const {
	// The content width, whatever the size policy: hosts such as HTML inputs measure it after
	// fixing the widget to its used size. Text metrics lazily refresh their existing cache.
	return (int)const_cast<UIRadioButton*>( this )->getTextWidth() + mPaddingPx.Left +
		   mPaddingPx.Right + mActiveButton->getPixelsSize().getWidth() +
		   ( mString.empty() ? 0.f : PixelDensity::dpToPx( mTextSeparation ) );
}

Float UIRadioButton::getMaxIntrinsicWidth() const {
	return getMinIntrinsicWidth();
}

Float UIRadioButton::getIntrinsicHeight() const {
	// Without text the radio button is just its indicator: an empty line's height would leave the
	// indicator centered above the bottom edge, where inline layout puts the baseline.
	Float height = mActiveButton->getPixelsSize().getHeight();
	if ( !mString.empty() )
		height = eemax( height, (Float)(int)const_cast<UIRadioButton*>( this )->getTextHeight() );
	return height + mPaddingPx.Top + mPaddingPx.Bottom;
}

void UIRadioButton::onAutoSize() {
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

void UIRadioButton::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	UITextView::onBeforePixelDensityReflow( reflow );
	// The indicator children rebuild their sizes after the label.
	reflow.restoreAfterLayout( [this]( const UIDensityReflow& ) { onAutoSize(); } );
}

void UIRadioButton::onSizeChange() {
	UITextView::onSizeChange();

	alignFix();
}

Uint32 UIRadioButton::onMessage( const NodeMessage* Msg ) {
	switch ( Msg->getMsg() ) {
		case NodeMessage::MouseUp: {
			if ( Msg->getFlags() & EE_BUTTON_LMASK ) {
				switchState();
			}

			if ( NULL != getEventDispatcher() ) {
				if ( Msg->getSender() == mActiveButton || Msg->getSender() == mInactiveButton ) {
					sendMouseEvent( Event::MouseClick, getEventDispatcher()->getMousePos(),
									getEventDispatcher()->getPressTrigger() );
				}
			}

			return 1;
		}
	}

	return 0;
}

void UIRadioButton::switchState() {
	setActive( !mActive );
}

void UIRadioButton::setActive( const bool& active ) {
	const bool wasActive = mActive;
	if ( !active ) {
		if ( checkActives() ) {
			mActiveButton->setVisible( false );
			mInactiveButton->setVisible( true );

			mActive = false;

			onValueChange();
		}
	} else {
		mActiveButton->setVisible( true );
		mInactiveButton->setVisible( false );

		mActive = true;

		onValueChange();
	}

	if ( active && NULL != mParentNode ) {
		Node* tChild = mParentNode->getFirstChild();

		if ( mParentNode->isType( UI_TYPE_HTML_INPUT ) && mParentNode->getParent() ) {
			tChild = mParentNode->getParent()->getFirstChild();
		}

		while ( NULL != tChild ) {
			Node* tRadio = tChild;
			if ( tChild->isType( UI_TYPE_HTML_INPUT ) &&
				 tChild->getFirstChild()->isType( UI_TYPE_RADIOBUTTON ) )
				tRadio = tChild->getFirstChild();

			if ( tRadio->isType( UI_TYPE_RADIOBUTTON ) ) {
				if ( tRadio != this ) {
					UIRadioButton* tRB = tRadio->asType<UIRadioButton>();
					if ( tRB->isActive() )
						tRB->setActive( false );
				}
			}

			tChild = tChild->getNextNode();
		}
	}

	if ( wasActive != mActive )
		notifyAccessibilityEvent( AccessibilityEvent::StateChanged );
}

bool UIRadioButton::checkActives() {
	if ( NULL != mParentNode ) {
		Node* tChild = mParentNode->getFirstChild();

		if ( mParentNode->isType( UI_TYPE_HTML_INPUT ) && mParentNode->getParent() ) {
			tChild = mParentNode->getParent()->getFirstChild();
		}

		while ( NULL != tChild ) {
			Node* tRadio = tChild;
			if ( tChild->isType( UI_TYPE_HTML_INPUT ) &&
				 tChild->getFirstChild()->isType( UI_TYPE_RADIOBUTTON ) )
				tRadio = tChild->getFirstChild();

			if ( tRadio->isType( UI_TYPE_RADIOBUTTON ) ) {
				if ( tRadio != this ) {
					UIRadioButton* tRB = tRadio->asType<UIRadioButton>();

					if ( tRB->isActive() )
						return true;
				}
			}

			tChild = tChild->getNextNode();
		}
	}

	return false;
}

void UIRadioButton::autoActivate() {
	eeASSERT( NULL != mParentNode );

	if ( NULL != mParentNode ) {
		Node* tChild = mParentNode->getFirstChild();

		if ( mParentNode->isType( UI_TYPE_HTML_INPUT ) && mParentNode->getParent() ) {
			tChild = mParentNode->getParent()->getFirstChild();
		}

		while ( NULL != tChild ) {
			Node* tRadio = tChild;
			if ( tChild->isType( UI_TYPE_HTML_INPUT ) &&
				 tChild->getFirstChild()->isType( UI_TYPE_RADIOBUTTON ) )
				tRadio = tChild->getFirstChild();

			if ( tRadio->isType( UI_TYPE_RADIOBUTTON ) ) {
				if ( tRadio != this ) {
					UIRadioButton* tRB = tRadio->asType<UIRadioButton>();

					if ( tRB->isActive() ) {
						return;
					}
				}
			}

			tChild = tChild->getNextNode();
		}
	}

	setActive( true );
}

const bool& UIRadioButton::isActive() const {
	return mActive;
}

void UIRadioButton::onPaddingChange() {
	alignFix();
	UITextView::onPaddingChange();
}

void UIRadioButton::onDirectionChanged() {
	UITextView::onDirectionChanged();
	alignFix();
}

void UIRadioButton::alignFix() {
	UITextView::alignFix();
	alignWithInlineStartIndicator( mActiveButton, mInactiveButton,
								   PixelDensity::dpToPx( mTextSeparation ) );
}

UIWidget* UIRadioButton::getActiveButton() const {
	return mActiveButton;
}

UIWidget* UIRadioButton::getInactiveButton() const {
	return mInactiveButton;
}

Int32 UIRadioButton::getTextSeparation() const {
	return mTextSeparation;
}

void UIRadioButton::setTextSeparation( const Int32& textSeparation ) {
	mTextSeparation = textSeparation;

	setPadding( getPadding() );
}

std::string UIRadioButton::getPropertyString( const PropertyDefinition* propertyDef,
											  const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Selected:
		case PropertyId::Value:
			return isActive() ? "true" : "false";
			break;
		default:
			return UITextView::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIRadioButton::getPropertiesImplemented() const {
	auto props = UITextView::getPropertiesImplemented();
	auto local = { PropertyId::Selected };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIRadioButton::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Selected:
		case PropertyId::Value:
			setActive( attribute.asBool() );
			break;
		default:
			return UITextView::applyProperty( attribute );
	}

	return true;
}

Uint32 UIRadioButton::onKeyDown( const KeyEvent& Event ) {
	if ( Event.getKeyCode() == KEY_SPACE ) {
		if ( mLastTick == 0 || Sys::getTicks() - mLastTick > 250 ) {
			mLastTick = Sys::getTicks();

			setActive( true );
		}
	}

	return UITextView::onKeyDown( Event );
}

void UIRadioButton::onAlphaChange() {
	UITextView::onAlphaChange();

	mActiveButton->setAlpha( mAlpha );
	mInactiveButton->setAlpha( mAlpha );
}

}} // namespace EE::UI
