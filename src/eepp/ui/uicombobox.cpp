#include "uilayoutpart.hpp"
#include "uisizeaxis.hpp"
#include <eepp/graphics/textureregion.hpp>
#include <eepp/ui/uicombobox.hpp>

namespace EE { namespace UI {

UIComboBox* UIComboBox::New() {
	return eeNew( UIComboBox, () );
}

UIComboBox::UIComboBox() : UIWidget( "combobox" ), mDropDownList( NULL ), mButton( NULL ) {
	// The <item> children belong to the inner drop-down list, see loadFromXmlNode().
	mFlags |= UI_LOADS_ITS_CHILDREN;

	mDropDownList = UIDropDownList::NewWithTag( "combobox::dropdownlist" );
	mDropDownList->setParent( this );
	mDropDownList->setFriendNode( this );
	mDropDownList->setVisible( true );
	mDropDownList->setEnabled( true );
	mDropDownList->setAllowEditing( true );
	mDropDownList->setTextSelectionEnabled( true );
	mDropDownList->on( Event::OnPaddingChange, [this]( const Event* ) { onPaddingChange(); } );
	mDropDownList->on( Event::OnSizeChange, [this]( const Event* ) { onSizeChange(); } );
	mDropDownList->on( Event::OnValueChange, [this]( const Event* ) {
		sendCommonEvent( Event::OnValueChange );
		notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
	} );
	// The button follows its margins and size policies, which a theme can change.
	mButton = UILayoutPart::NewWithTag( "combobox::button", [this]() {
		if ( mDropDownList && mButton )
			updateWidgets();
	} );
	mButton->setParent( this );
	mButton->setVisible( true );
	mButton->setEnabled( true );
	mButton->on( Event::OnSizeChange, [this]( const Event* ) { onSizeChange(); } );
	mDropDownList->addRelatedWidget( mButton );

	applyDefaultTheme();
}

UIComboBox::~UIComboBox() {}

Uint32 UIComboBox::getType() const {
	return UI_TYPE_COMBOBOX;
}

bool UIComboBox::isType( const Uint32& type ) const {
	return UIComboBox::getType() == type ? true : UIWidget::isType( type );
}

void UIComboBox::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	mDropDownList->setThemeSkin( Theme, "combobox" );
	mDropDownList->onThemeLoaded();

	mButton->setThemeSkin( Theme, "combobox_button" );

	if ( NULL != mDropDownList->getSkin() ) {
		setInternalHeight( mDropDownList->getSkinSize().getHeight() );
	}

	if ( NULL != mButton->getSkin() ) {
		mButton->setSize( mButton->getSkinSize() );
	}

	updateWidgets();

	onThemeLoaded();
}

UIListBox* UIComboBox::getListBox() const {
	return mDropDownList->getListBox();
}

const String& UIComboBox::getText() {
	return mDropDownList->getText();
}

void UIComboBox::setText( const String& text ) {
	mDropDownList->setText( text );
}

void UIComboBox::loadFromXmlNode( const pugi::xml_node& node ) {
	beginAttributesTransaction();

	UIWidget::loadFromXmlNode( node );

	if ( NULL != mDropDownList )
		mDropDownList->loadFromXmlNode( node );

	endAttributesTransaction();

	updateWidgets();
}

Uint32 UIComboBox::onMessage( const NodeMessage* Msg ) {
	if ( Msg->getMsg() == NodeMessage::MouseClick && Msg->getSender() == mButton &&
		 ( Msg->getFlags() & EE_BUTTON_LMASK && NULL != mDropDownList ) ) {
		mDropDownList->showList();
	}

	return UIWidget::onMessage( Msg );
}

void UIComboBox::updateWidgets() {
	if ( NULL != mDropDownList ) {
		if ( ( mFlags & UI_AUTO_SIZE ) ||
			 getSize().getHeight() < mDropDownList->getSize().getHeight() ) {
			onAutoSize();
		}

		mDropDownList->setPosition( 0, 0 );
		UISizeAxis::setPixelsWidth( mDropDownList,
									eemax( 0.f, getPixelsSize().getWidth() -
													mButton->getPixelsSize().getWidth() -
													mButton->getLayoutPixelsMargin().Right ) );
		UISizeAxis::setWidth( mDropDownList->getListBox(), getSize().getWidth() );
		mDropDownList->centerVertical();
	}

	if ( NULL != mButton ) {
		const Rectf& margin = mButton->getLayoutPixelsMargin();
		// A button that matches the combo box's height fills it inside its margins; otherwise it
		// keeps its own height and is centered.
		if ( mButton->getLayoutHeightPolicy() == SizePolicy::MatchParent ) {
			UISizeAxis::setPixelsHeight(
				mButton,
				eemax( 0.f, eefloor( getPixelsSize().getHeight() - margin.Top - margin.Bottom ) ) );
			mButton->setPixelsPosition( getPixelsSize().getWidth() -
											mButton->getPixelsSize().getWidth() - margin.Right,
										eefloor( margin.Top ) );
		} else {
			mButton->setPixelsPosition( getPixelsSize().getWidth() -
											mButton->getPixelsSize().getWidth() - margin.Right,
										0 );
			mButton->centerVertical();
		}
	}
}

void UIComboBox::onSizeChange() {
	updateWidgets();

	UIWidget::onSizeChange();
}

void UIComboBox::onPositionChange() {
	updateWidgets();

	UIWidget::onPositionChange();
}

void UIComboBox::onPaddingChange() {
	updateWidgets();

	UIWidget::onPaddingChange();
}

void UIComboBox::onAutoSize() {
	if ( NULL != mDropDownList )
		setInternalHeight( mDropDownList->getSize().getHeight() + getPadding().Top +
						   getPadding().Bottom );
}

bool UIComboBox::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Focusable:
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
		case PropertyId::Text:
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
		case PropertyId::PopUpToRoot:
		case PropertyId::MaxVisibleItems:
		case PropertyId::SelectedIndex:
		case PropertyId::SelectedText:
		case PropertyId::ScrollBarStyle:
		case PropertyId::RowHeight:
		case PropertyId::VScrollMode:
		case PropertyId::HScrollMode:
		case PropertyId::MenuWidthMode:
			return mDropDownList->applyProperty( attribute );
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

std::string UIComboBox::getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Focusable:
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
		case PropertyId::Text:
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
		case PropertyId::PopUpToRoot:
		case PropertyId::MaxVisibleItems:
		case PropertyId::SelectedIndex:
		case PropertyId::SelectedText:
		case PropertyId::ScrollBarStyle:
		case PropertyId::RowHeight:
		case PropertyId::VScrollMode:
		case PropertyId::HScrollMode:
		case PropertyId::MenuWidthMode:
			return mDropDownList->getPropertyString( propertyDef, propertyIndex );
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIComboBox::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = {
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
		PropertyId::TextAlign,
		PropertyId::Text,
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
		PropertyId::PopUpToRoot,
		PropertyId::MaxVisibleItems,
		PropertyId::SelectedIndex,
		PropertyId::SelectedText,
		PropertyId::ScrollBarStyle,
		PropertyId::RowHeight,
		PropertyId::VScrollMode,
		PropertyId::HScrollMode,
		PropertyId::MenuWidthMode,
	};
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

}} // namespace EE::UI
