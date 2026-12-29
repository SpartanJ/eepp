#include <eepp/ui/uieventdispatcher.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/window.hpp>

namespace EE { namespace UI {

UIEventDispatcher* UIEventDispatcher::New( SceneNode* sceneNode ) {
	return eeNew( UIEventDispatcher, ( sceneNode ) );
}

UIEventDispatcher::UIEventDispatcher( SceneNode* sceneNode ) : EventDispatcher( sceneNode ) {}

bool UIEventDispatcher::justGainedFocus() const {
	return mJustGainedFocus;
}

void UIEventDispatcher::onMouseOverNodeChange( Node* node ) {
	Cursor::Type cursor = Cursor::Arrow;
	while ( node && !node->isWidget() )
		node = node->getParent();
	if ( node )
		cursor = node->asType<UIWidget>()->getCursor();
	mSceneNode->setCursor( cursor );
}

void UIEventDispatcher::inputCallback( InputEvent* event ) {
	if ( event->Type != InputEvent::TextEditing )
		EventDispatcher::inputCallback( event );

	switch ( event->Type ) {
		case InputEvent::Window:
			if ( event->window.type == InputEvent::WindowKeyboardFocusGain ) {
				mJustGainedFocus = true;
			} else if ( event->window.type == InputEvent::WindowKeyboardFocusLost ) {
				mJustLostFocus = true;
				if ( mSceneNode->isUISceneNode() )
					static_cast<UISceneNode*>( mSceneNode )->hideTooltips();
			}
			break;
		case InputEvent::KeyDown:
			checkTabPress( event->key.keysym.sym, event->key.keysym.mod );
			break;
		case InputEvent::EventsSent:
			mJustGainedFocus = false;
			mJustLostFocus = false;
			break;
		case InputEvent::TextEditing:
			if ( !mJustLostFocus ) {
				sendTextEditing( event->textediting.text, event->textediting.start,
								 event->textediting.length );
			}
			break;
	}
}

void UIEventDispatcher::checkTabPress( Uint32 KeyCode, Uint32 mod ) {
	eeASSERT( NULL != mFocusNode );
	if ( KeyCode == KEY_TAB ) {
		mod = Input::sanitizeMod( mod );
		EE::Window::Window* win = mFocusNode->getSceneNode()->getWindow();
		if ( mFocusNode->isWidget() && NULL != win && !mJustGainedFocus ) {
			Uint32 tabMod = 0;
			if ( ( mFocusNode->asType<UIWidget>()->getFlags() & UI_USES_TAB_MOD ) != 0 ) {
				// AppKit uses Control+Tab and Control+Shift+Tab to leave a multiline text
				// view. Command+Tab is reserved by macOS for switching applications, while
				// Option+Tab inserts a tab while bypassing the field editor.
#if EE_PLATFORM == EE_PLATFORM_MACOS
				tabMod = KEYMOD_CTRL;
#else
				tabMod = KeyMod::getDefaultModifier();
#endif
			}
			if ( mod == ( KEYMOD_SHIFT | tabMod ) ) {
				mFocusNode->asType<UIWidget>()->onFocusPrevWidget();
			} else if ( mod == tabMod ) {
				mFocusNode->asType<UIWidget>()->onFocusNextWidget();
			}
		}
	}
}

}} // namespace EE::UI
