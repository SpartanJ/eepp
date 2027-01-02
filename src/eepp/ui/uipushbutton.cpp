#include <eepp/graphics/text.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uithememanager.hpp>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

namespace EE { namespace UI {

InnerWidgetOrientation UIPushButton::innerWidgetOrientationFromString( std::string iwo ) {
	String::toLowerInPlace( iwo );
	if ( iwo == "widgeticontextbox" )
		return InnerWidgetOrientation::WidgetIconTextBox;
	if ( iwo == "widgettextboxicon" )
		return InnerWidgetOrientation::WidgetTextBoxIcon;
	if ( iwo == "icontextboxwidget" )
		return InnerWidgetOrientation::IconTextBoxWidget;
	if ( iwo == "iconwidgettextbox" )
		return InnerWidgetOrientation::IconWidgetTextBox;
	if ( iwo == "textboxiconwidget" )
		return InnerWidgetOrientation::TextBoxIconWidget;
	if ( iwo == "textboxwidgeticon" )
		return InnerWidgetOrientation::TextBoxWidgetIcon;
	return InnerWidgetOrientation::WidgetIconTextBox;
}

std::string
UIPushButton::innerWidgetOrientationToString( const InnerWidgetOrientation& orientation ) {
	switch ( orientation ) {
		case InnerWidgetOrientation::WidgetIconTextBox:
			return "widgeticontextbox";
		case InnerWidgetOrientation::WidgetTextBoxIcon:
			return "widgettextboxicon";
		case InnerWidgetOrientation::IconTextBoxWidget:
			return "icontextboxwidget";
		case InnerWidgetOrientation::IconWidgetTextBox:
			return "iconwidgettextbox";
		case InnerWidgetOrientation::TextBoxIconWidget:
			return "textboxiconwidget";
		case InnerWidgetOrientation::TextBoxWidgetIcon:
			return "textboxwidgeticon";
	}
	return "widgeticontextbox";
}

UIPushButton* UIPushButton::New() {
	return eeNew( UIPushButton, () );
}

UIPushButton* UIPushButton::NewWithTag( const std::string& tag ) {
	return eeNew( UIPushButton, ( tag ) );
}

UIPushButton*
UIPushButton::NewWithOpt( const std::string& tag,
						  const std::function<UITextView*( UIPushButton* )>& newTextViewCb ) {
	return eeNew( UIPushButton, ( tag, newTextViewCb ) );
}

UIPushButton::UIPushButton( const std::string& tag ) : UIPushButton( tag, nullptr ) {}

UIPushButton::UIPushButton( const std::string& tag,
							const std::function<UITextView*( UIPushButton* )>& newTextViewCb ) :
	UIWidget( tag ), mIcon( NULL ), mTextBox( NULL ) {
	mFlags |= ( UI_TAB_FOCUSABLE | UI_AUTO_SIZE | UI_VALIGN_CENTER | UI_HALIGN_CENTER );

	auto cb = [this]( const Event* event ) {
		if ( event->getType() == Event::OnVisibleChange ||
			 mTextBox->getLayoutWidthPolicy() != SizePolicy::Fixed ) {
			onSizeChange();
		}
	};

	mTextBox = newTextViewCb ? newTextViewCb( this ) : UITextView::NewWithTag( tag + "::text" );
	mTextBox->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent )
		->setFlags( UI_VALIGN_CENTER | UI_HALIGN_CENTER )
		->setParent( this )
		->setVisible( true )
		->setEnabled( false );
	mTextBox->on( Event::OnFontChanged, cb );
	mTextBox->on( Event::OnFontStyleChanged, cb );
	mTextBox->on( Event::OnTextChanged, cb );
	mTextBox->on( Event::OnVisibleChange, cb );

	applyDefaultTheme();
}

Rectf UIPushButton::calculatePadding() const {
	Rectf autoPadding;
	if ( mFlags & UI_AUTO_PADDING ) {
		autoPadding = makePadding( true, true, true, true );
		if ( autoPadding != Rectf::Zero )
			autoPadding = PixelDensity::dpToPx( autoPadding );
	}
	if ( mPaddingPx.Top > autoPadding.Top )
		autoPadding.Top = mPaddingPx.Top;
	if ( mPaddingPx.Bottom > autoPadding.Bottom )
		autoPadding.Bottom = mPaddingPx.Bottom;
	if ( mPaddingPx.Left > autoPadding.Left )
		autoPadding.Left = mPaddingPx.Left;
	if ( mPaddingPx.Right > autoPadding.Right )
		autoPadding.Right = mPaddingPx.Right;
	return autoPadding;
}

UIPushButton::UIPushButton() : UIPushButton( "pushbutton" ) {}

UIPushButton::~UIPushButton() {}

Uint32 UIPushButton::getType() const {
	return UI_TYPE_PUSHBUTTON;
}

bool UIPushButton::isType( const Uint32& type ) const {
	return UIPushButton::getType() == type ? true : UIWidget::isType( type );
}

void UIPushButton::onAutoSize() {
	if ( ( ( mFlags & UI_AUTO_SIZE ) && 0 == getSize().getHeight() ) ||
		 mHeightPolicy == SizePolicy::WrapContent ) {
		Float sH = getSkinSize().getHeight();
		Float sHS = getSkinSize( UIState::StateFlagSelected ).getHeight();
		Float tH = mTextBox->getPixelsSize().getHeight();
		Float eH = getExtraInnerWidget() ? getExtraInnerWidget()->getPixelsSize().getHeight() : 0;
		Float h = eemax( eemax( PixelDensity::dpToPx( eemax( sH, sHS ) ), tH ), eH );
		setInternalPixelsHeight( h + mPaddingPx.Top + mPaddingPx.Bottom );
	} else if ( ( mFlags & UI_AUTO_SIZE ) && NULL != getSkin() ) {
		setInternalHeight( getSkinSize().getHeight() );
	}

	// Expanded text uses the width supplied by the caller or parent layout.
	if ( mExpandTextView && mWidthPolicy != SizePolicy::WrapContent )
		return;

	if ( mWidthPolicy == SizePolicy::WrapContent || ( mFlags & UI_AUTO_SIZE ) ) {
		Sizef size = getContentSize();

		if ( mWidthPolicy != SizePolicy::WrapContent && ( mFlags & UI_AUTO_SIZE ) &&
			 size.getWidth() < mSize.getWidth() ) {
			return;
		}

		Sizef fsize = fitMinMaxSizePx( size );

		if ( size.getWidth() != fsize.getWidth() ) {
			UIWidget* eiw = getExtraInnerWidget();
			const Rectf& iconMargin = getInnerWidgetPixelsMargin( mIcon );
			const Rectf& extraMargin = getInnerWidgetPixelsMargin( eiw );
			Float nonTextW =
				( NULL != mIcon && mIcon->isVisible()
					  ? mIcon->getPixelsSize().getWidth() + iconMargin.Left + iconMargin.Right
					  : 0 ) +
				( NULL != eiw && eiw->isVisible()
					  ? eiw->getPixelsSize().getWidth() + extraMargin.Left + extraMargin.Right
					  : 0 ) +
				getSkinSize().getWidth();

			Float textW = mTextBox->getPixelsSize().getWidth();

			if ( !mExpandTextView && textW > fsize.getWidth() - nonTextW ) {
				Float mw = eemax( 0.f, fsize.getWidth() - nonTextW );
				getTextView()->setMaxWidthEq( String::format( "%.0fdp", mw ) );
			}
			if ( getTextView()->getTextWidth() > getTextView()->getSize().getWidth() )
				getTextView()->setHorizontalAlignment( UIHorizontalAlignment::Start );
		}

		setInternalPixelsWidth( size.getWidth() );
	}
}

const Rectf& UIPushButton::getInnerWidgetPixelsMargin( const UIWidget* widget ) const {
	if ( !widget || !widget->isVisible() )
		return Rectf::Zero;
	const UIWidget* extra = getExtraInnerWidget();
	if ( ( mIcon && mIcon != widget && mIcon->isVisible() ) ||
		 ( mTextBox && mTextBox != widget && mTextBox->isVisible() ) ||
		 ( extra && extra != widget && extra->isVisible() ) ) {
		return widget->getLayoutPixelsMargin();
	}
	return Rectf::Zero;
}

std::array<UIWidget*, 3>
UIPushButton::inlineOrder( const std::array<UIWidget*, 3>& widgets ) const {
	// InnerWidgetOrientation names a logical sequence (e.g. icon before text). In right-to-left
	// contexts the sequence starts at the right, so the physical packing order is reversed.
	if ( !isRTL() )
		return widgets;
	return { widgets[2], widgets[1], widgets[0] };
}

Vector2f UIPushButton::calcLayoutSize( const std::array<UIWidget*, 3>& logicalWidgets,
									   const Rectf& padding ) const {
	const std::array<UIWidget*, 3> widgets = inlineOrder( logicalWidgets );
	Vector2f totSize{ padding.Left, padding.Top + padding.Bottom };
	UIWidget* widget;
	for ( size_t i = 0; i < widgets.size(); i++ ) {
		if ( !widgets[i] || !widgets[i]->isVisible() )
			continue;
		widget = widgets[i];
		// An expanded text box takes the width it is given: its content is the whole text.
		Float width = widget == mTextBox && mExpandTextView
						  ? mTextBox->getTextWidth() + mTextBox->getPixelsPadding().Left +
								mTextBox->getPixelsPadding().Right
						  : widget->getPixelsSize().getWidth();
		if ( width > 0 ) {
			const Rectf& margin = getInnerWidgetPixelsMargin( widget );
			totSize.x += margin.Left + width + margin.Right;
		}
		totSize.y = eemax<Float>( totSize.y, padding.Top + padding.Bottom +
												 widget->getPixelsSize().getHeight() );
	}
	totSize.x += padding.Right;
	return totSize;
}

Vector2f UIPushButton::packLayout( const std::array<UIWidget*, 3>& logicalWidgets,
								   const Rectf& padding ) {
	const std::array<UIWidget*, 3> widgets = inlineOrder( logicalWidgets );
	if ( mExpandTextView && mTextBox && mTextBox->isVisible() ) {
		Float availableWidth = mSize.getWidth() - padding.Left - padding.Right;
		Float usedWidth = 0;

		for ( const auto& widget : widgets ) {
			if ( widget && widget->isVisible() && widget != mTextBox ) {
				const Rectf& margin = getInnerWidgetPixelsMargin( widget );
				usedWidth += widget->getPixelsSize().getWidth() + margin.Left + margin.Right;
			}
		}

		const Rectf& margin = getInnerWidgetPixelsMargin( mTextBox );
		usedWidth += margin.Left + margin.Right;

		Float textWidth = eemax( 0.f, availableWidth - usedWidth );

		if ( textWidth != mTextBox->getPixelsSize().getWidth() )
			mTextBox->setPixelsWidth( textWidth );
	}

	std::array<Vector2f, 3> pos;
	Vector2f totSize{ padding.Left, padding.Top + padding.Bottom };
	UIWidget* widget;
	for ( size_t i = 0; i < widgets.size(); i++ ) {
		if ( !widgets[i] || !widgets[i]->isVisible() )
			continue;
		widget = widgets[i];
		pos[i].x = totSize.x;
		switch ( Font::getVerticalAlign( getFlags() ) ) {
			case UI_VALIGN_CENTER:
				pos[i].y =
					eefloor( ( mSize.getHeight() - widget->getPixelsSize().getHeight() ) * 0.5f );
				break;
			case UI_VALIGN_BOTTOM:
				pos[i].y = mSize.y - widget->getPixelsSize().getHeight() - padding.Bottom;
				break;
			case UI_VALIGN_TOP:
				pos[i].y = padding.Top;
				break;
		}
		const Rectf& margin = getInnerWidgetPixelsMargin( widget );
		pos[i].x += margin.Left;
		if ( widget->getPixelsSize().getWidth() > 0 ) {
			// Both margins belong to the widget's extent, including the last widget's trailing
			// margin, so measurement and alignment use the same space as packing.
			totSize.x += margin.Left + widget->getPixelsSize().getWidth() + margin.Right;
		}
		totSize.y = eemax<Float>( totSize.y, padding.Top + padding.Bottom +
												 widget->getPixelsSize().getHeight() );
	}
	totSize.x += padding.Right;
	Vector2f align;
	switch ( Font::getHorizontalAlign( getFlags() ) ) {
		case UI_HALIGN_RIGHT:
			align.x = mSize.getWidth() - totSize.x;
			break;
		case UI_HALIGN_CENTER:
			if ( mSize.getWidth() > totSize.x ) {
				align.x = ( mSize.getWidth() - totSize.x ) * 0.5f;
			} else {
				align.x = ( totSize.x - mSize.getWidth() ) * 0.5f;
			}
			break;
		case UI_HALIGN_LEFT:
			break;
	}
	for ( size_t i = 0; i < widgets.size(); i++ ) {
		if ( widgets[i] && widgets[i]->isVisible() )
			widgets[i]->setPixelsPosition( pos[i] + align );
	}
	return totSize;
}

UIWidget* UIPushButton::getFirstInnerItem() const {
	switch ( mInnerWidgetOrientation ) {
		case InnerWidgetOrientation::WidgetIconTextBox:
			return getExtraInnerWidget() && getExtraInnerWidget()->isVisible()
					   ? getExtraInnerWidget()
					   : ( mIcon && mIcon->isVisible() ? mIcon->asType<UIWidget>()
													   : mTextBox->asType<UIWidget>() );
		case InnerWidgetOrientation::IconWidgetTextBox:
			return mIcon && mIcon->isVisible()
					   ? mIcon
					   : ( getExtraInnerWidget() && getExtraInnerWidget()->isVisible()
							   ? getExtraInnerWidget()
							   : mTextBox );
		case InnerWidgetOrientation::IconTextBoxWidget:
			return mIcon && mIcon->isVisible() ? mIcon->asType<UIWidget>() : mTextBox;
		case InnerWidgetOrientation::WidgetTextBoxIcon:
			return ( getExtraInnerWidget() && getExtraInnerWidget()->isVisible() )
					   ? getExtraInnerWidget()
					   : mTextBox;
		case InnerWidgetOrientation::TextBoxIconWidget:
			if ( mTextBox->isVisible() )
				return mTextBox;
			if ( mIcon && mIcon->isVisible() )
				return mIcon;
			return getExtraInnerWidget();
			break;
		case InnerWidgetOrientation::TextBoxWidgetIcon:
			if ( mTextBox->isVisible() )
				return mTextBox;

			break;
	}
	return mChild->isWidget() ? mChild->asType<UIWidget>() : nullptr;
}

Sizef UIPushButton::updateLayout() {
	Sizef size;
	Rectf autoPadding = calculatePadding();
	switch ( mInnerWidgetOrientation ) {
		case InnerWidgetOrientation::WidgetIconTextBox:
			size = packLayout( { getExtraInnerWidget(), mIcon, mTextBox }, autoPadding );
			break;
		case InnerWidgetOrientation::IconWidgetTextBox:
			size = packLayout( { mIcon, getExtraInnerWidget(), mTextBox }, autoPadding );
			break;
		case InnerWidgetOrientation::IconTextBoxWidget:
			size = packLayout( { mIcon, mTextBox, getExtraInnerWidget() }, autoPadding );
			break;
		case InnerWidgetOrientation::WidgetTextBoxIcon:
			size = packLayout( { getExtraInnerWidget(), mTextBox, mIcon }, autoPadding );
			break;
		case InnerWidgetOrientation::TextBoxIconWidget:
			size = packLayout( { mTextBox, mIcon, getExtraInnerWidget() }, autoPadding );
			break;
		case InnerWidgetOrientation::TextBoxWidgetIcon:
			size = packLayout( { mTextBox, getExtraInnerWidget(), mIcon }, autoPadding );
			break;
	}
	onLayoutUpdate();
	return size.ceil();
}

bool UIPushButton::isTextAsFallback() const {
	return mTextAsFallback;
}

UIPushButton* UIPushButton::setTextAsFallback( bool textAsFallback ) {
	if ( mTextAsFallback != textAsFallback ) {
		mTextAsFallback = textAsFallback;
		updateTextBox();
	}
	return this;
}

bool UIPushButton::dontAutoHideEmptyTextBox() const {
	return mDontAutoHideEmptyTextBox;
}

UIPushButton* UIPushButton::setDontAutoHideEmptyTextBox( bool dontAutoHideEmptyTextBox ) {
	if ( mDontAutoHideEmptyTextBox != dontAutoHideEmptyTextBox ) {
		mDontAutoHideEmptyTextBox = dontAutoHideEmptyTextBox;
		updateTextBox();
	}
	return this;
}

void UIPushButton::onAttributesTransactionEnd() {
	UIWidget::onAttributesTransactionEnd();
	if ( mPaddingChanged )
		onSizeChange();
}

void UIPushButton::onPaddingChange() {
	// A style sets each side on its own: lay out once they are all set.
	if ( isInAttributesTransaction() )
		mPaddingChanged = true;
	else
		onSizeChange();

	UIWidget::onPaddingChange();
}

void UIPushButton::onLayoutUpdate() {}

void UIPushButton::onDirectionChanged() {
	UIWidget::onDirectionChanged();
	onSizeChange();
}

void UIPushButton::onSizeChange() {
	mPaddingChanged = false;

	updateIconFromName();

	onAutoSize();

	updateLayout();

	UIWidget::onSizeChange();
}

void UIPushButton::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIWidget::onPixelDensityChange( oldDensity, newDensity );
	if ( mIcon && !mIcon->getIconName().empty() ) {
		updateIconFromName( true );
	} else if ( mIcon ) {
		if ( auto icon = UIIcon::recreateDrawableForDensity( mIcon->getDrawable(), newDensity ) )
			setIcon( std::move( icon ) );
	}
}

void UIPushButton::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );
	setThemeSkin( Theme, "button" );

	onThemeLoaded();
}

void UIPushButton::onThemeLoaded() {
	updateLayout();

	UIWidget::onThemeLoaded();
}

bool UIPushButton::mustBeVisible() const {
	return ( ( !getText().empty() || mDontAutoHideEmptyTextBox ) && !mTextAsFallback ) ||
		   nullptr == mIcon || nullptr == mIcon->getDrawable();
}

void UIPushButton::updateTextBox() {
	bool mustBeVisible = this->mustBeVisible();
	if ( mTextBox->isVisible() != mustBeVisible ) {
		mTextBox->setVisible( mustBeVisible );
		onAutoSize();
		updateLayout();
	}
}

void UIPushButton::updateIconFromName( bool force ) {
	// Until the layout gives the button a height, use the smallest common icon size.
	static constexpr Float MinIconSizeDp = 16;
	if ( nullptr == mIcon || mIcon->getIconName().empty() )
		return;
	const Float sizeDp =
		mFixedIconSizeDp > 0
			? mFixedIconSizeDp
			: eemax( getSize().getHeight() - mPadding.Top - mPadding.Bottom, MinIconSizeDp );
	if ( !force && sizeDp == mIcon->getIconSizeDp() )
		return;
	// Copied: replacing the drawable clears the image's icon source.
	const std::string name( mIcon->getIconName() );
	UIIcon* icon = getUISceneNode()->findIcon( name );
	if ( nullptr == icon )
		return;
	DrawablePtr drawable = icon->createDrawableDp( sizeDp, getUISceneNode()->getPixelDensity() );
	if ( !drawable )
		return;
	setIcon( std::move( drawable ) );
	mIcon->setIconSource( name, sizeDp );
}

UIPushButton* UIPushButton::setIcon( DrawablePtr icon ) {
	if ( nullptr == mIcon || mIcon->getDrawable() != icon ) {
		if ( icon )
			getIcon()->setPixelsSize( icon->getPixelsSize() );
		if ( icon == nullptr && mIcon == nullptr )
			return this;
		getIcon()->setDrawable( std::move( icon ) );
		updateTextBox();
	}
	return this;
}

UIImage* UIPushButton::getIcon() {
	if ( nullptr == mIcon ) {
		auto cb = [this]( const Event* ) { onSizeChange(); };

		mIcon = UIImage::NewWithTag( mTag + "::icon" );
		mIcon->setAlpha( mAlpha );
		// Attaching the icon styles it: its own rules must find the button's tint already set.
		if ( mDeferredIconTint ) {
			mIcon->setColor( *mDeferredIconTint );
			mDeferredIconTint.reset();
		}
		mIcon->setScaleType( UIScaleType::FitInside )
			->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed )
			->setFlags( UI_VALIGN_CENTER | UI_HALIGN_CENTER )
			->setParent( this )
			->setVisible( true )
			->setEnabled( false );

		mIcon->on( Event::OnPaddingChange, cb );
		mIcon->on( Event::OnMarginChange, cb );
		mIcon->on( Event::OnSizeChange, cb );
		mIcon->on( Event::OnVisibleChange, cb );

		if ( mIconMinSize != Sizei::Zero ) {
			auto iconMinSize = mIconMinSize;
			mIconMinSize = Sizei{ -1, -1 }; // force refresh
			setIconMinimumSize( iconMinSize );
		}

		// Style may size the image before its listeners are attached. A drawable that fits
		// those bounds then emits no size event, so lay out the newly added child here.
		onSizeChange();
	}
	return mIcon;
}

bool UIPushButton::hasIcon() const {
	return mIcon != nullptr;
}

UIPushButton* UIPushButton::setText( const String& text ) {
	if ( text != mTextBox->getText() ) {
		mTextBox->setText( text );
		mTextBox->setVisible( mustBeVisible() );
		onAutoSize();
		updateLayout();
	}
	return this;
}

const String& UIPushButton::getText() const {
	return mTextBox->getText();
}

UITextView* UIPushButton::getTextView() const {
	return mTextBox;
}

void UIPushButton::onAlphaChange() {
	UIWidget::onAlphaChange();

	if ( mIcon )
		mIcon->setAlpha( mAlpha );
	mTextBox->setAlpha( mAlpha );

	if ( NULL != getExtraInnerWidget() ) {
		getExtraInnerWidget()->setAlpha( mAlpha );
	}
}

void UIPushButton::onStateChange() {
	mTextBox->setAlpha( mAlpha );

	UIWidget::onStateChange();
}

void UIPushButton::onAlignChange() {
	UIWidget::onAlignChange();

	mTextBox->setHorizontalAlign( getHorizontalAlign() );
	mTextBox->setVerticalAlign( getVerticalAlign() );
}

static bool isActivationKey( const Keycode& keyCode ) {
	return keyCode == KEY_RETURN || keyCode == KEY_KP_ENTER;
}

Uint32 UIPushButton::onKeyDown( const KeyEvent& event ) {
	if ( isActivationKey( event.getKeyCode() ) ) {
		// Press before activating: the click handler may move focus away (closing a panel,
		// opening a dialog), and onFocusLoss must be able to release the state, since the
		// matching key up will then be delivered to another node.
		pushState( UIState::StatePressed );
		NodeMessage Msg( this, NodeMessage::MouseClick, EE_BUTTON_LMASK );
		messagePost( &Msg );
		onMouseClick( Vector2i( 0, 0 ), EE_BUTTON_LMASK );
	}

	return UIWidget::onKeyDown( event );
}

Uint32 UIPushButton::onKeyUp( const KeyEvent& event ) {
	if ( isActivationKey( event.getKeyCode() ) )
		popState( UIState::StatePressed );

	return UIWidget::onKeyUp( event );
}

Uint32 UIPushButton::onFocusLoss() {
	popState( UIState::StatePressed );

	return UIWidget::onFocusLoss();
}

void UIPushButton::setIconMinimumSize( const Sizei& minIconSize ) {
	if ( minIconSize != mIconMinSize ) {
		mIconMinSize = minIconSize;

		if ( mIconMinSize.x != 0 && mIconMinSize.y != 0 ) {
			getIcon()->setMinSizeEq( String::fromFloat( mIconMinSize.x, "dp" ),
									 String::fromFloat( mIconMinSize.y, "dp" ) );
		}
	}
}

const Sizei& UIPushButton::getIconMinimumSize() const {
	return mIconMinSize;
}

UIWidget* UIPushButton::getExtraInnerWidget() const {
	return NULL;
}

UIWidget* UIPushButton::setTextAlign( const Uint32& align ) {
	setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );
	mFlags &= ~( UI_HALIGN_CENTER | UI_HALIGN_RIGHT );
	mFlags |= align;
	onAlignChange();
	return this;
}

Sizef UIPushButton::getContentSize() const {
	Sizef size;
	Rectf autoPadding = calculatePadding();
	switch ( mInnerWidgetOrientation ) {
		case InnerWidgetOrientation::WidgetIconTextBox:
			size = calcLayoutSize( { getExtraInnerWidget(), mIcon, mTextBox }, autoPadding );
			break;
		case InnerWidgetOrientation::IconWidgetTextBox:
			size = calcLayoutSize( { mIcon, getExtraInnerWidget(), mTextBox }, autoPadding );
			break;
		case InnerWidgetOrientation::IconTextBoxWidget:
			size = calcLayoutSize( { mIcon, mTextBox, getExtraInnerWidget() }, autoPadding );
			break;
		case InnerWidgetOrientation::TextBoxIconWidget:
			size = calcLayoutSize( { mIcon, mTextBox, getExtraInnerWidget() }, autoPadding );
			break;
		case InnerWidgetOrientation::TextBoxWidgetIcon:
			size = calcLayoutSize( { mTextBox, getExtraInnerWidget(), mIcon }, autoPadding );
			break;
		case InnerWidgetOrientation::WidgetTextBoxIcon:
			size = calcLayoutSize( { getExtraInnerWidget(), mTextBox, mIcon }, autoPadding );
			break;
	}
	if ( getSkin() )
		size.x += PixelDensity::dpToPxI( getSkin()->getBorderSize().Left +
										 getSkin()->getBorderSize().Right );

	return size;
}

const InnerWidgetOrientation& UIPushButton::getInnerWidgetOrientation() const {
	return mInnerWidgetOrientation;
}

void UIPushButton::setInnerWidgetOrientation(
	const InnerWidgetOrientation& innerWidgetOrientation ) {
	if ( mInnerWidgetOrientation != innerWidgetOrientation ) {
		mInnerWidgetOrientation = innerWidgetOrientation;
		updateLayout();
	}
}

bool UIPushButton::expandTextView() const {
	return mExpandTextView;
}

UIPushButton* UIPushButton::setExpandTextView( bool expand ) {
	if ( mExpandTextView != expand ) {
		mExpandTextView = expand;
		mTextBox->setLayoutWidthPolicy( expand ? SizePolicy::Fixed : SizePolicy::WrapContent );
		mTextBox->setClipType( expand ? ClipType::ContentBox : ClipType::None );
		updateTextBox();
	}
	return this;
}

bool UIPushButton::getPropertyValue( const PropertyDefinition* propertyDef,
									 const Uint32& propertyIndex, PropertyValue& value ) const {
	// Only what the text view holds and gives as a color or a number. The rest of its properties
	// are read as text, and the button's own ones are in UIWidget.
	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Color:
		case PropertyId::FontSize:
			return mTextBox->readPropertyValue( propertyDef, propertyIndex, value );
		default:
			return UIWidget::getPropertyValue( propertyDef, propertyIndex, value );
	}
}

std::string UIPushButton::getPropertyString( const PropertyDefinition* propertyDef,
											 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::ExpandText:
			return mExpandTextView ? "true" : "false";
		case PropertyId::InnerWidgetOrientation:
			return innerWidgetOrientationToString( mInnerWidgetOrientation );
		case PropertyId::Text:
			return getText().toUtf8();
		case PropertyId::Icon:
			return mIcon ? mIcon->getIconName() : "";
		case PropertyId::IconSize:
			return String::fromFloat( mFixedIconSizeDp, "dp" );
		case PropertyId::MinIconSize:
			return String::format( "%ddp", mIconMinSize.getWidth() ) + " " +
				   String::format( "%ddp", mIconMinSize.getHeight() );
		case PropertyId::TextAlign:
			return UIHorizontalAlignmentHelper::toString( getTextAlignment() );
		case PropertyId::TextAsFallback:
			return mTextAsFallback ? "true" : "false";
		case PropertyId::Tint:
			if ( mIcon )
				return mIcon->getColor().toHexString();
			return mDeferredIconTint.value_or( Color::Transparent ).toHexString();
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
		case PropertyId::TextTransform:
		case PropertyId::TextOverflow:
			return mTextBox->getPropertyString( propertyDef, propertyIndex );
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIPushButton::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::Text,
				   PropertyId::Icon,
				   PropertyId::IconSize,
				   PropertyId::MinIconSize,
				   PropertyId::TextAlign,
				   PropertyId::TextAsFallback,
				   PropertyId::Tint,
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
				   PropertyId::TextTransform,
				   PropertyId::TextOverflow,
				   PropertyId::ExpandText };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIPushButton::applyProperty( const StyleSheetProperty& attribute ) {
	bool attributeSet = true;

	if ( attribute.getPropertyDefinition() == NULL ) {
		return false;
	}

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::InnerWidgetOrientation:
			setInnerWidgetOrientation( innerWidgetOrientationFromString( attribute.value() ) );
			break;
		case PropertyId::Text:
		case PropertyId::Value:
			if ( NULL != mSceneNode && mSceneNode->isUISceneNode() )
				setText( getUISceneNode()->getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::Icon: {
			const std::string& val = attribute.value();
			if ( getUISceneNode()->findIcon( val ) ) {
				setIcon( DrawablePtr{} );
				getIcon()->setIconSource( val, 0 );
				updateIconFromName();
			} else if ( DrawablePtr icon = StyleSheetSpecification::instance()
											   ->getDrawableImageParser()
											   .createDrawable( val, getPixelsSize(), this ) ) {
				setIcon( std::move( icon ) );
			}
			break;
		}
		case PropertyId::MinIconSize:
			setIconMinimumSize( attribute.asDpDimensionSizei() );
			break;
		case PropertyId::IconSize:
			mFixedIconSizeDp = attribute.asDpDimension( this );
			updateIconFromName();
			break;
		case PropertyId::TextAlign:
			applyTextAlignProperty( attribute );
			break;
		case PropertyId::TextAsFallback:
			setTextAsFallback( attribute.asBool() );
			break;
		case PropertyId::Tint:
			if ( mIcon )
				getIcon()->setColor( attribute.asColor() );
			else
				mDeferredIconTint = attribute.asColor();
			break;
		case PropertyId::ExpandText:
			setExpandTextView( attribute.asBool() );
			break;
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
		case PropertyId::TextTransform:
		case PropertyId::TextOverflow:
			attributeSet = mTextBox->applyProperty( attribute );
			break;
		default:
			attributeSet = UIWidget::applyProperty( attribute );
			break;
	}

	return attributeSet;
}

void UIPushButton::loadFromXmlNode( const pugi::xml_node& node ) {
	UIWidget::loadFromXmlNode( node );
	// Content that is only the space around child elements is not a text.
	const std::string_view content( node.text().as_string() );
	if ( content.find_first_not_of( " \t\r\n" ) != std::string_view::npos )
		setText( node.text().as_string() );
}

}} // namespace EE::UI
