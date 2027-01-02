#include <eepp/ui/uisimplebutton.hpp>

namespace EE { namespace UI {

UISimpleButton* UISimpleButton::New() {
	return eeNew( UISimpleButton, () );
}

UISimpleButton* UISimpleButton::NewWithTag( const std::string& tag ) {
	return eeNew( UISimpleButton, ( tag ) );
}

UISimpleButton::UISimpleButton() : UISimpleButton( "simplebutton" ) {}

UISimpleButton::UISimpleButton( const std::string& tag ) : UITextView( tag ) {
	mFlags |= UI_TAB_FOCUSABLE | UI_VALIGN_CENTER | UI_HALIGN_CENTER;

	applyDefaultTheme();
}

Uint32 UISimpleButton::getType() const {
	return UI_TYPE_SIMPLEBUTTON;
}

bool UISimpleButton::isType( const Uint32& type ) const {
	return UISimpleButton::getType() == type ? true : UITextView::isType( type );
}

void UISimpleButton::setTheme( UITheme* theme ) {
	UIWidget::setTheme( theme );
	setThemeSkin( theme, "button" );

	onThemeLoaded();
}

static bool isActivationKey( const Keycode& keyCode ) {
	return keyCode == KEY_RETURN || keyCode == KEY_KP_ENTER;
}

Uint32 UISimpleButton::onKeyDown( const KeyEvent& event ) {
	if ( isActivationKey( event.getKeyCode() ) ) {
		// Press before activating, as UIPushButton does: the click handler may move the focus away,
		// and then only onFocusLoss can release the state.
		pushState( UIState::StatePressed );
		NodeMessage msg( this, NodeMessage::MouseClick, EE_BUTTON_LMASK );
		messagePost( &msg );
		onMouseClick( Vector2i( 0, 0 ), EE_BUTTON_LMASK );
	}

	return UITextView::onKeyDown( event );
}

Uint32 UISimpleButton::onKeyUp( const KeyEvent& event ) {
	if ( isActivationKey( event.getKeyCode() ) )
		popState( UIState::StatePressed );

	return UITextView::onKeyUp( event );
}

Uint32 UISimpleButton::onFocusLoss() {
	popState( UIState::StatePressed );

	return UITextView::onFocusLoss();
}

}} // namespace EE::UI
