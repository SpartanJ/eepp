#include "primaryselection.hpp"
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/resourcescope.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

namespace EE { namespace UI {

UITextInput* UITextInput::New() {
	return eeNew( UITextInput, () );
}

UITextInput* UITextInput::NewPassword() {
	return ( eeNew( UITextInput, () ) )->setMode( TextInputMode::Password );
}

UITextInput* UITextInput::NewWithTag( const std::string& tag ) {
	return eeNew( UITextInput, ( tag ) );
}

UITextInput::UITextInput( const std::string& tag ) :
	UITextView( tag ),
	mCursorPos( 0 ),
	mAllowEditing( true ),
	mShowingWait( true ),
	mOnlyNumbers( false ),
	mAllowFloat( false ),
	mMouseDown( false ),
	mKeyBindings( getInput() ) {
	setTabFocusable();
	mHintCache = Text::New();
	mHintCache->setTextHints( getTextHints() );
	mHintCache->setDirection( getTextBaseDirection() );

	UITheme* theme = getUISceneNode()->getUIThemeManager()->getDefaultTheme();

	if ( NULL != theme && NULL != theme->getDefaultFont() ) {
		setHintFont( theme->getDefaultFont() );
	}

	if ( NULL == mHintCache->getFont() ) {
		if ( NULL != getUISceneNode()->getUIThemeManager()->getDefaultFont() ) {
			setHintFont( getUISceneNode()->getUIThemeManager()->getDefaultFont() );
		} else {
			Log::error( "UITextInput::UITextInput : Created a without a defined font." );
		}
	}

	setInternalHintFontSize( getUISceneNode()->getUIThemeManager()->getDefaultFontSize() );

	subscribeScheduledUpdate();

	setFlags( UI_AUTO_PADDING | UI_AUTO_SIZE | UI_TEXT_SELECTION_ENABLED );
	setClipType( ClipType::ContentBox );

	mDoc.registerClient( this );
	registerCommands();
	registerKeybindings();

	applyDefaultTheme();
}

UITextInput::UITextInput() : UITextInput( "textinput" ) {}

void UITextInput::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UITextView::onPixelDensityChange( oldDensity, newDensity );
	setInternalHintFontSize(
		resolveFontSize( mHintFontSizeSource, newDensity, getHintFontSize() ) );
}

void UITextInput::onDefaultFontChange( Font* font, Float size ) {
	UITextView::onDefaultFontChange( font, size );
	const UIStyle* style = getUIStyle();
	if ( !style || !style->hasProperty( PropertyId::HintFontSize ) )
		setHintFontSize( size );
	if ( font && ( !style || !style->hasProperty( PropertyId::HintFontFamily ) ) )
		setHintFont( font );
}

UITextInput::~UITextInput() {
	// The popup lives under the scene, so its callbacks must not outlive this widget.
	if ( mCurrentMenu )
		mCurrentMenu->clearEventListener();
	PrimarySelection::cancel( this );
	eeSAFE_DELETE( mHintCache );
	eeSAFE_DELETE( mPassCache );
}

Uint32 UITextInput::getType() const {
	return UI_TYPE_TEXTINPUT;
}

bool UITextInput::isType( const Uint32& type ) const {
	return UITextInput::getType() == type ? true : UITextView::isType( type );
}

void UITextInput::scheduledUpdate( const Time& time ) {
	updateWaitingCursor( time );
	if ( mMouseDown ) {
		if ( !( getInput()->getPressTrigger() & EE_BUTTON_LMASK ) ) {
			mMouseDown = false;
			mSelecting = false;
			getInput()->captureMouse( false );
		} else {
			onMouseDown( getUISceneNode()->getEventDispatcher()->getMousePos(),
						 getUISceneNode()->getEventDispatcher()->getPressTrigger() );
		}
	}
}

void UITextInput::onCursorPosChange() {
	sendCommonEvent( Event::OnCursorPosChange );
	updateIMELocation();
	invalidateDraw();
}

void UITextInput::drawWaitingCursor() {
	if ( mVisible && hasFocus() && mShowingWait && mAllowEditing ) {
		Vector2f cursor( eefloor( mScreenPos.x + mRealAlignOffset.x + mCurPos.x + mPaddingPx.Left ),
						 mScreenPos.y + mRealAlignOffset.y + mCurPos.y + mPaddingPx.Top );

		Primitives primitives;
		primitives.setColor( Color( mFontStyleConfig.FontColor ).blendAlpha( mAlpha ) );
		primitives.drawRectangle( Rectf(
			cursor, Sizef( PixelDensity::dpToPx( 1 ), mTextCache.getFont()->getFontHeight(
														  mTextCache.getCharacterSize() ) ) ) );
	}
}

void UITextInput::updateWaitingCursor( const Time& time ) {
	if ( mVisible && hasFocus() ) {
		if ( mCursorBlinkStopDelay != Time::Zero &&
			 mCursorActivity.getElapsedTime() > mCursorBlinkStopDelay ) {
			if ( !mShowingWait ) {
				mShowingWait = true;
				invalidateDraw();
			}
			return;
		}
		mWaitCursorTime += time.asMilliseconds();

		if ( mWaitCursorTime >= 500.f ) {
			mShowingWait = !mShowingWait;
			mWaitCursorTime = 0.f;
			invalidateDraw();
		}
	}
}

void UITextInput::draw() {
	if ( mVisible && 0.f != mAlpha ) {
		UINode::draw();

		Text& textCache = getVisibleTextCache();
		if ( textCache.getTextWidth() ) {
			drawSelection( textCache );

			if ( mMode == TextInputMode::Password && isClipped() ) {
				clipSmartEnable( mScreenPos.x + mPaddingPx.Left, mScreenPos.y + mPaddingPx.Top,
								 mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
								 mSize.getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );
			}

			textCache.setAlign( getFlags() );
			textCache.draw(
				std::trunc( mScreenPos.x ) + (int)mRealAlignOffset.x + (int)mPaddingPx.Left,
				std::trunc( mScreenPos.y ) + (int)mRealAlignOffset.y + (int)mPaddingPx.Top,
				Vector2f::One, 0.f, getBlendMode() );

			if ( mMode == TextInputMode::Password && isClipped() ) {
				clipSmartDisable();
			}
		} else if ( !mHintCache->getString().empty() &&
					( mHintDisplay == HintDisplay::Always || hasFocus() ) ) {
			if ( mMode == TextInputMode::Password && isClipped() ) {
				clipSmartEnable( mScreenPos.x + mPaddingPx.Left, mScreenPos.y + mPaddingPx.Top,
								 mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
								 mSize.getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );
			}

			mHintCache->draw(
				std::trunc( mScreenPos.x ) + (int)mRealAlignOffset.x + (int)mPaddingPx.Left,
				std::trunc( mScreenPos.y ) + (int)mRealAlignOffset.y + (int)mPaddingPx.Top,
				Vector2f::One, 0.f, getBlendMode() );

			if ( mMode == TextInputMode::Password && isClipped() ) {
				clipSmartDisable();
			}
		}
	}

	if ( hasFocus() && getUISceneNode()->getWindow()->getIME().isEditing() ) {
		updateIMELocation();
		Vector2f cursor( eefloor( mScreenPos.x + mRealAlignOffset.x + mCurPos.x + mPaddingPx.Left ),
						 mScreenPos.y + mRealAlignOffset.y + mCurPos.y + mPaddingPx.Top );
		FontStyleConfig config( mFontStyleConfig );
		config.FontColor = mFontStyleConfig.getFontSelectedColor();
		getUISceneNode()->getWindow()->getIME().draw(
			cursor, getTextHeight(), mFontStyleConfig,
			Color( mFontStyleConfig.FontColor ).blendAlpha( mAlpha ) );
	} else {
		drawWaitingCursor();
	}
}

bool UITextInput::isFocusAlwaysVisible() const {
	return mAllowEditing;
}

Uint32 UITextInput::onFocus( NodeFocusReason reason ) {
	UIWidget::onFocus( reason );

	if ( mAllowEditing ) {
		resetWaitCursor();

		getSceneNode()->getWindow()->startTextInput();

		mLastExecuteEventId = getInput()->getEventsSentId();

		updateIMELocation();
	}

	if ( mSelectAllDocOnTabNavigate && reason == NodeFocusReason::Tab && isTextSelectionEnabled() )
		mDoc.selectAll();
	else if ( reason == NodeFocusReason::Click && mMouseDown )
		updateDocumentPrimarySelection();

	return 1;
}

Uint32 UITextInput::onFocusLoss() {
	PrimarySelection::flush( this );
	getSceneNode()->getWindow()->stopTextInput();
	return UITextView::onFocusLoss();
}

Uint32 UITextInput::onPressEnter() {
	sendCommonEvent( Event::OnPressEnter );
	return 0;
}

void UITextInput::resetWaitCursor() {
	mShowingWait = true;
	mWaitCursorTime = 0.f;
	mCursorActivity.restart();
}

void UITextInput::alignFix() {
	Vector2f rOffset( mRealAlignOffset );
	UITextView::alignFix();

	if ( mAllowEditing /* && Font::getHorizontalAlign( getFlags() ) == UI_HALIGN_LEFT */ ) {
		Float tW = getVisibleTextCache()
					   .findCharacterPos( selCurInit(), Text::LigatureCaretMode::ClosestGlyph )
					   .x;
		mCurPos.x = tW;
		mCurPos.y = 0;

		if ( mSize.getWidth() > 0 ) {
			mRealAlignOffset.x = rOffset.x;
			Float tX = mRealAlignOffset.x + tW;

			if ( tX < 0.f ) {
				mRealAlignOffset.x = -( mRealAlignOffset.x + ( tW - mRealAlignOffset.x ) );
			} else if ( tX > mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right ) {
				mRealAlignOffset.x = mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right -
									 ( mRealAlignOffset.x + ( tW - mRealAlignOffset.x ) );
			}
		}
	}
}

void UITextInput::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	setThemeSkin( Theme, "textinput" );

	onThemeLoaded();
}

void UITextInput::onThemeLoaded() {
	UITextView::onThemeLoaded();

	setMinHeight( eemax( sizeLimits().minSize.y, getSkinSize().getHeight() ) );

	autoPadding();
	onAutoSize();

	UIWidget::onThemeLoaded();
}

void UITextInput::onAutoSize() {
	if ( mHeightPolicy == SizePolicy::WrapContent ) {
		int minHeight = eemax<int>( mTextCache.getLineSpacing(),
									PixelDensity::dpToPxI( getSkinSize().getHeight() ) );
		setInternalPixelsHeight( minHeight + mPaddingPx.Top + mPaddingPx.Bottom );
	} else if ( ( mFlags & UI_AUTO_SIZE ) && 0 == getSize().getHeight() ) {
		setInternalPixelsHeight( PixelDensity::dpToPxI( getSkinSize().getHeight() ) +
								 mPaddingPx.Top + mPaddingPx.Bottom );
	}
}

void UITextInput::onSizeChange() {
	mRealAlignOffset = Vector2f::Zero;
	UITextView::onSizeChange();
}

void UITextInput::autoPadding() {
	if ( mFlags & UI_AUTO_PADDING ) {
		setPadding( Rectf::Zero );
	}
}

UITextInput* UITextInput::setAllowEditing( const bool& allow ) {
	if ( allow != mAllowEditing ) {
		mAllowEditing = allow;
		sendCommonEvent( Event::OnAllowEditingChange );
		// Attribute selectors can style the input and its children from allow-editing.
		if ( getUISceneNode() ) {
			getUISceneNode()->invalidateStyle( this );
			getUISceneNode()->invalidateStyleState( this );
		}
		invalidateDraw();
	}
	return this;
}

const bool& UITextInput::isEditingAllowed() const {
	return mAllowEditing;
}

UITextView* UITextInput::setText( const String& text ) {
	UITextView::setText( text );

	mDoc.reset();
	mDoc.textInput( text );

	return this;
}

const String& UITextInput::getText() const {
	return UITextView::getText();
}

void UITextInput::wrapText( const Uint32& ) {}

UITextInput* UITextInput::setMode( TextInputMode mode ) {
	if ( mMode != mode ) {
		mMode = mode;
		if ( mMode == TextInputMode::Password ) {
			PrimarySelection::cancel( this );
			if ( !mPassCache ) {
				mPassCache = Text::New();
				mPassCache->setTextHints( getTextHints() );
				updateFontStyleConfig();
			}
			updatePass();
		}
		invalidateDraw();
		// The document did not change, but its exposed value and protection did. Tooling must
		// refresh even without a native client so a password transition hides stale plaintext.
		sendCommonEvent( Event::OnValueChange );
		notifyAccessibilityEvent( AccessibilityEvent::StateChanged );
		notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
	}
	return this;
}

void UITextInput::onTextHintsChanged() {
	UITextView::onTextHintsChanged();
	if ( mHintCache )
		mHintCache->setTextHints( getTextHints() );
	if ( mPassCache )
		mPassCache->setTextHints( getTextHints() );
}

UITextInput::TextInputMode UITextInput::getMode() const {
	return mMode;
}

const String& UITextInput::getBulletCharacter() const {
	return mBulletCharacter;
}

void UITextInput::setBulletCharacter( const String& bulletCharacter ) {
	mBulletCharacter = bulletCharacter;
	updatePass();
}

void UITextInput::updateText() {
	if ( mMode == TextInputMode::Password )
		updatePass();
}

void UITextInput::updatePass() {
	if ( !mPassCache )
		return;

	const String& pass = mTextCache.getString();

	if ( mBulletCharacter.size() == 1 && mPassCache->getFont() &&
		 mPassCache->getFont()->getType() == FontType::TTF &&
		 !static_cast<FontTrueType*>( mPassCache->getFont() )
			  ->hasGlyph( mBulletCharacter.front() ) ) {
		mBulletCharacter = "•";
	}

	String newTxt;
	newTxt.reserve( pass.size() );
	for ( size_t i = 0; i < pass.size(); i++ )
		newTxt += mBulletCharacter;

	mPassCache->setString( newTxt );
}

void UITextInput::updateFontStyleConfig() {
	if ( mPassCache ) {
		// Text only accepts a font size once a font has been assigned.
		mPassCache->setFont( mFontStyleConfig.getFont() );
		mPassCache->setFontSize( mFontStyleConfig.CharacterSize );
		mPassCache->setFillColor( mFontStyleConfig.getFontColor() );
		mPassCache->setShadowColor( mFontStyleConfig.getFontShadowColor() );
		mPassCache->setOutlineColor( mFontStyleConfig.getOutlineColor() );
		mPassCache->setOutlineThickness( mFontStyleConfig.getOutlineThickness() );
	}
}

void UITextInput::onDirectionChanged() {
	UITextView::onDirectionChanged();
	mHintCache->setDirection( getTextBaseDirection() );
}

void UITextInput::onFontChanged() {
	UITextView::onFontChanged();
	if ( getHintFont() == NULL ) {
		setHintFont( getFont() );
	}
	updateFontStyleConfig();
	invalidateDraw();
}

void UITextInput::onFontStyleChanged() {
	updateFontStyleConfig();
	invalidateDraw();
}

void UITextInput::onFontColorChanged() {
	if ( mPassCache )
		mPassCache->setFillColor( mTextCache.getFillColor() );
}

void UITextInput::onTextChanged() {
	// An input's text is its value, not its name.
	sendCommonEvent( Event::OnTextChanged );
	sendCommonEvent( Event::OnValueChange );
	notifyAccessibilityEvent( AccessibilityEvent::ValueChanged );
	invalidateDraw();
}

Text& UITextInput::getVisibleTextCache() {
	if ( mMode == TextInputMode::Password && mPassCache )
		return *mPassCache;
	return mTextCache;
}

Uint32 UITextInput::onMouseDown( const Vector2i& position, const Uint32& flags ) {
	int endPos = selCurEnd();

	if ( getInput()->isShiftPressed() )
		mSelecting = true;

	UITextView::onMouseDown( position, flags );

	if ( NULL != getEventDispatcher() && isTextSelectionEnabled() && ( flags & EE_BUTTON_LMASK ) &&
		 getEventDispatcher()->getMouseDownNode() == this && !mMouseDown ) {
		getInput()->captureMouse( true );
		mMouseDown = true;
	}

	if ( endPos != selCurEnd() && -1 != selCurEnd() ) {
		resetWaitCursor();
	}

	return 1;
}

Uint32 UITextInput::onMouseUp( const Vector2i& position, const Uint32& flags ) {
	if ( flags & EE_BUTTON_LMASK ) {
		if ( mMouseDown ) {
			mMouseDown = false;
			getInput()->captureMouse( false );
		}
		PrimarySelection::flush( this );
	} else if ( ( flags & EE_BUTTON_RMASK ) && mEnabledCreateContextMenu ) {
		onCreateContextMenu( position, flags );
	}
	return UITextView::onMouseUp( position, flags );
}

Uint32 UITextInput::onMessage( const NodeMessage* message ) {
	// The input owns its right-click behavior, including the choice to disable its menu.
	if ( message->getMsg() == NodeMessage::MouseUp && ( message->getFlags() & EE_BUTTON_RMASK ) )
		return 1;
	return UITextView::onMessage( message );
}

Uint32 UITextInput::onMouseClick( const Vector2i& position, const Uint32& flags ) {
	UITextView::onMouseClick( position, flags );
	if ( ( flags & EE_BUTTON_MMASK ) && mAllowEditing && getVisibleTextCache().getFont() &&
		 !getUISceneNode()->getWindow()->getIME().isEditing() ) {
		pastePrimarySelection( &position );
	}
	if ( ( flags & EE_BUTTON_LMASK ) &&
		 mLastDoubleClick.getElapsedTime() < Milliseconds( 300.f ) ) {
		mDoc.selectLine();
	}
	return 1;
}

Uint32 UITextInput::onMouseDoubleClick( const Vector2i& Pos, const Uint32& Flags ) {
	UITextView::onMouseDoubleClick( Pos, Flags );

	if ( isTextSelectionEnabled() && ( Flags & EE_BUTTON_LMASK ) ) {
		mLastDoubleClick.restart();
		if ( selCurEnd() != -1 )
			resetWaitCursor();
	}

	return 1;
}

Uint32 UITextInput::onMouseOver( const Vector2i& position, const Uint32& flags ) {
	// Mouse-over also bubbles from children; keep the cursor selected for the hovered child.
	auto* dispatcher = getEventDispatcher();
	if ( mSceneNode && dispatcher && dispatcher->getMouseOverNode() == this )
		mSceneNode->setCursor( Cursor::IBeam );

	return UITextView::onMouseOver( position, flags );
}

Uint32 UITextInput::onMouseLeave( const Vector2i& Pos, const Uint32& Flags ) {
	UITextView::onMouseLeave( Pos, Flags );

	if ( NULL != mSceneNode )
		mSceneNode->setCursor( Cursor::Arrow );

	return 1;
}

void UITextInput::selCurInit( const Int32& init ) {
	if ( mDoc.getSelection().start().column() != init && -1 != init ) {
		mDoc.setSelection( { { 0, init }, mDoc.getSelection().end() } );
	}
}

void UITextInput::selCurEnd( const Int32& end ) {
	if ( mDoc.getSelection().end().column() != end && -1 != end ) {
		mDoc.setSelection( { mDoc.getSelection().start(), { 0, end } } );
	} else if ( -1 == end ) {
		mDoc.setSelection( mDoc.getSelection().end() );
	}
}

Int32 UITextInput::selCurInit() {
	return mDoc.getSelection().start().column();
}

Int32 UITextInput::selCurEnd() {
	return mDoc.getSelection().end().column();
}

void UITextInput::onDocumentTextChanged( const DocumentContentChange& change ) {
	// The edit record must precede the ValueChanged that UITextView::setText() reports below.
	notifyAccessibilityTextChanged( &change );
	Vector2f offSet = mRealAlignOffset;

	const String& text = mDoc.line( 0 ).getText();

	UITextView::setText( !text.empty() ? text.substr( 0, text.size() - 1 ) : "" );

	updateText();

	mRealAlignOffset = offSet;

	resetWaitCursor();

	alignFix();

	invalidateDraw();

	sendCommonEvent( Event::OnBufferChange );
}

void UITextInput::onDocumentCursorChange( const TextPosition& ) {
	alignFix();
	mWaitCursorTime = 0.f;
	mShowingWait = true;
	mCursorActivity.restart();
	onCursorPosChange();
}

void UITextInput::onDocumentSelectionChange( const TextRange& ) {
	updateDocumentPrimarySelection();
	onSelectionChange();
	notifyAccessibilityEvent( AccessibilityEvent::SelectionChanged );
}

void UITextInput::updateDocumentPrimarySelection() {
	if ( hasFocus() && mMode != TextInputMode::Password && isTextSelectionEnabled() &&
		 mDoc.getSelection().hasSelection() ) {
		PrimarySelection::schedule( *this, *this, []( const UITextInput& input, String& text ) {
			if ( input.mMode != TextInputMode::Password && input.isTextSelectionEnabled() )
				input.mDoc.getTextToBuffer( input.mDoc.getSelection(), text );
		} );
	} else {
		PrimarySelection::cancel( this );
	}
}

void UITextInput::onDocumentLineCountChange( const size_t&, const size_t& ) {}

void UITextInput::onDocumentLineChanged( const Int64& ) {}

void UITextInput::onDocumentUndoRedo( const TextDocument::UndoRedo& ) {
	onSelectionChange();
}

void UITextInput::onDocumentSaved( TextDocument* ) {}

void UITextInput::onDocumentMoved( TextDocument* ) {}

UITextInput* UITextInput::setMaxLength( const Uint32& maxLength ) {
	mMaxLength = maxLength;
	return this;
}

const Uint32& UITextInput::getMaxLength() const {
	return mMaxLength;
}

std::string UITextInput::getPropertyString( const PropertyDefinition* propertyDef,
											const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Text:
		case PropertyId::Value:
			return getText().toUtf8();
		case PropertyId::AllowEditing:
			return isEditingAllowed() ? "true" : "false";
		case PropertyId::MaxLength:
			return String::toString( getMaxLength() );
		case PropertyId::Numeric:
			return onlyNumbersAllowed() ? "true" : "false";
		case PropertyId::AllowFloat:
			return floatingPointAllowed() ? "true" : "false";
		case PropertyId::Hint:
			return getHint().toUtf8();
		case PropertyId::HintColor:
			return getHintColor().toHexString();
		case PropertyId::HintShadowColor:
			return getHintShadowColor().toHexString();
		case PropertyId::HintShadowOffset:
			return String::fromFloat( getHintShadowOffset().x ) + " " +
				   String::fromFloat( getHintShadowOffset().y );
		case PropertyId::HintFontSize:
			return String::format( "%ddp", getHintFontSize() );
		case PropertyId::HintFontFamily:
			return NULL != getHintFont() ? getUISceneNode()->getFontFamilyName( getHintFont() )
										 : "";
		case PropertyId::HintFontStyle:
			return Text::styleFlagToString( getHintFontStyle() );
		case PropertyId::HintStrokeWidth:
			return pixelsLengthToString( getHintOutlineThickness() );
		case PropertyId::HintStrokeColor:
			return getHintOutlineColor().toHexString();
		case PropertyId::HintDisplay:
			return mHintDisplay == HintDisplay::Always ? "always" : "focus";
		case PropertyId::InputMode:
			return mMode == TextInputMode::Password ? "password" : "normal";
		default:
			return UITextView::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UITextInput::getPropertiesImplemented() const {
	auto props = UITextView::getPropertiesImplemented();
	auto local = { PropertyId::Text,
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
				   PropertyId::InputMode };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UITextInput::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Text:
		case PropertyId::Value:
			setText( getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::AllowEditing:
			setAllowEditing( attribute.asBool() );
			break;
		case PropertyId::MaxLength:
			setMaxLength( attribute.asUint() );
			break;
		case PropertyId::Numeric:
			setAllowOnlyNumbers( attribute.asBool(), floatingPointAllowed() );
			break;
		case PropertyId::AllowFloat:
			setAllowOnlyNumbers( onlyNumbersAllowed(), attribute.asBool() );
			break;
		case PropertyId::Hint:
			setHint( getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::HintColor:
			setHintColor( attribute.asColor() );
			break;
		case PropertyId::HintShadowColor:
			setHintShadowColor( attribute.asColor() );
			break;
		case PropertyId::HintShadowOffset:
			setHintShadowOffset( attribute.asVector2f() );
			break;
		case PropertyId::HintFontSize:
			setHintFontSize( lengthFromValue( attribute ) );
			break;
		case PropertyId::HintFontFamily: {
			Font* font =
				getUISceneNode()->getFontFromNamesList( attribute.value(), getHintFontStyle() );
			if ( NULL != font && font->loaded() )
				setHintFont( font );
			break;
		}
		case PropertyId::HintFontStyle:
			setHintFontStyle( attribute.asFontStyle() );
			break;
		case PropertyId::HintStrokeWidth:
			setHintOutlineThickness( lengthFromValue( attribute ) );
			break;
		case PropertyId::HintStrokeColor:
			setHintOutlineColor( attribute.asColor() );
			break;
		case PropertyId::HintDisplay:
			setHintDisplay( String::toLower( attribute.asString() ) == "focus"
								? HintDisplay::Focus
								: HintDisplay::Always );
			break;
		case PropertyId::InputMode:
			setMode( String::iequals( "password", attribute.asString() ) ? TextInputMode::Password
																		 : TextInputMode::Normal );
			break;
		default:
			return UITextView::applyProperty( attribute );
	}

	return true;
}

UIWidget* UITextInput::setPadding( const Rectf& padding ) {
	Rectf autoPadding;

	if ( mFlags & UI_AUTO_PADDING ) {
		autoPadding = makePadding( true, true, false, false );
	}

	UITextView::setPadding( autoPadding + padding );

	return this;
}

const String& UITextInput::getHint() const {
	return mHintCache->getString();
}

UITextInput* UITextInput::setHint( const String& hint ) {
	if ( hint != mHintCache->getString() ) {
		mHintCache->setString( hint );
		invalidateDraw();
	}

	return this;
}

const Color& UITextInput::getHintColor() const {
	return mHintStyleConfig.getFontColor();
}

UITextInput* UITextInput::setHintColor( const Color& hintColor ) {
	if ( hintColor != mHintStyleConfig.getFontColor() ) {
		mHintCache->setFillColor( hintColor );
		mHintStyleConfig.FontColor = hintColor;
		invalidateDraw();
	}

	return this;
}

const Color& UITextInput::getHintShadowColor() const {
	return mHintStyleConfig.getFontShadowColor();
}

UITextInput* UITextInput::setHintShadowColor( const Color& shadowColor ) {
	if ( shadowColor != mHintStyleConfig.getFontShadowColor() ) {
		mHintCache->setShadowColor( shadowColor );
		mHintStyleConfig.ShadowColor = shadowColor;
		invalidateDraw();
	}

	return this;
}

const Vector2f& UITextInput::getHintShadowOffset() const {
	return mHintStyleConfig.getFontShadowOffset();
}

UITextInput* UITextInput::setHintShadowOffset( const Vector2f& shadowOffset ) {
	if ( shadowOffset != mHintStyleConfig.getFontShadowOffset() ) {
		mHintCache->setShadowOffset( shadowOffset );
		mHintStyleConfig.ShadowOffset = shadowOffset;
		invalidateDraw();
	}

	return this;
}

Font* UITextInput::getHintFont() const {
	return mHintStyleConfig.getFont();
}

UITextInput* UITextInput::setHintFont( Font* font ) {
	if ( mHintStyleConfig.getFont() != font ) {
		mHintCache->setFont( font );
		mHintStyleConfig.Font = font;
		invalidateDraw();
	}

	return this;
}

Uint32 UITextInput::getHintFontSize() const {
	return mHintCache->getCharacterSize();
}

UITextView* UITextInput::setHintFontSize( const Uint32& characterSize ) {
	mHintFontSizeSource = explicitFontSize( characterSize );
	setInternalHintFontSize( characterSize );
	return this;
}

void UITextInput::setInternalHintFontSize( Uint32 characterSize ) {
	if ( mHintCache->getCharacterSize() != characterSize ) {
		mHintStyleConfig.CharacterSize = characterSize;
		mHintCache->setFontSize( characterSize );
		invalidateDraw();
	}
}

const Uint32& UITextInput::getHintFontStyle() const {
	return mHintStyleConfig.Style;
}

const Float& UITextInput::getHintOutlineThickness() const {
	return mHintStyleConfig.OutlineThickness;
}

UITextView* UITextInput::setHintOutlineThickness( const Float& outlineThickness ) {
	if ( mHintStyleConfig.OutlineThickness != outlineThickness ) {
		mHintCache->setOutlineThickness( outlineThickness );
		mHintStyleConfig.OutlineThickness = outlineThickness;
		invalidateDraw();
	}

	return this;
}

const Color& UITextInput::getHintOutlineColor() const {
	return mHintStyleConfig.OutlineColor;
}

UITextView* UITextInput::setHintOutlineColor( const Color& outlineColor ) {
	if ( mHintStyleConfig.OutlineColor != outlineColor ) {
		mHintStyleConfig.OutlineColor = outlineColor;
		Color newColor( outlineColor.r, outlineColor.g, outlineColor.b,
						outlineColor.a * mAlpha / 255.f );
		mHintCache->setOutlineColor( newColor );
		invalidateDraw();
	}

	return this;
}

UITextView* UITextInput::setHintFontStyle( const Uint32& fontStyle ) {
	if ( mHintStyleConfig.Style != fontStyle ) {
		mHintCache->setStyle( fontStyle );
		mHintStyleConfig.Style = fontStyle;
		invalidateDraw();
	}

	return this;
}

void UITextInput::copy() {
	if ( mMode == TextInputMode::Password )
		return;
	getUISceneNode()->getWindow()->getClipboard()->setText( mDoc.getSelectedText().toUtf8() );
}

void UITextInput::cut() {
	if ( mMode == TextInputMode::Password )
		return;
	getUISceneNode()->getWindow()->getClipboard()->setText( mDoc.getSelectedText().toUtf8() );
	mDoc.deleteSelection();
}

void UITextInput::paste() {
	pasteText( String::fromUtf8( getUISceneNode()->getWindow()->getClipboard()->getText() ) );
}

void UITextInput::pastePrimarySelection( const Vector2i* position ) {
	if ( !mAllowEditing )
		return;
	auto text = PrimarySelection::getPasteText( *this );
	if ( text.empty() )
		return;
	if ( position ) {
		const Int32 column = characterIndexAt( *position );
		if ( column < 0 )
			return;
		mDoc.setSelection( TextPosition{ 0, column } );
	}
	pasteText( String::fromUtf8( text ) );
}

void UITextInput::pasteText( String pasted ) {
	if ( mEscapePastedText ) {
		pasted.escape();
	} else {
		String::replaceAll( pasted, "\n", "" );
	}
	mDoc.textInput( pasted );
	onTextChanged();
	sendCommonEvent( Event::OnTextPasted );
}

void UITextInput::registerCommands() {
	mDoc.setCommand( "copy", [this] { copy(); } );
	mDoc.setCommand( "cut", [this] { cut(); } );
	mDoc.setCommand( "paste", [this] { paste(); } );
	mDoc.setCommand( "paste-primary-selection", [this] { pastePrimarySelection(); } );
	mDoc.setCommand( "press-enter", [this] { onPressEnter(); } );
}

void UITextInput::registerKeybindings() {
	mKeyBindings.addKeybinds( {
		{ { KEY_BACKSPACE, KeyMod::getDefaultModifier() }, "delete-to-previous-word" },
		{ { KEY_BACKSPACE, KEYMOD_SHIFT }, "delete-to-previous-char" },
		{ { KEY_BACKSPACE, 0 }, "delete-to-previous-char" },
		{ { KEY_DELETE, KeyMod::getDefaultModifier() }, "delete-to-next-word" },
		{ { KEY_DELETE, 0 }, "delete-to-next-char" },
		{ { KEY_KP_ENTER, 0 }, "press-enter" },
		{ { KEY_RETURN, 0 }, "press-enter" },
		{ { KEY_LEFT, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-previous-word" },
		{ { KEY_LEFT, KeyMod::getDefaultModifier() }, "move-to-previous-word" },
		{ { KEY_LEFT, KEYMOD_SHIFT }, "select-to-previous-char" },
		{ { KEY_LEFT, 0 }, "move-to-previous-char" },
		{ { KEY_RIGHT, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-next-word" },
		{ { KEY_RIGHT, KeyMod::getDefaultModifier() }, "move-to-next-word" },
		{ { KEY_RIGHT, KEYMOD_SHIFT }, "select-to-next-char" },
		{ { KEY_RIGHT, 0 }, "move-to-next-char" },
		{ { KEY_Z, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "redo" },
		{ { KEY_HOME, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-start-of-doc" },
		{ { KEY_HOME, KEYMOD_SHIFT }, "select-to-start-of-content" },
		{ { KEY_HOME, KeyMod::getDefaultModifier() }, "move-to-start-of-doc" },
		{ { KEY_HOME, 0 }, "move-to-start-of-content" },
		{ { KEY_END, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "select-to-end-of-doc" },
		{ { KEY_END, KEYMOD_SHIFT }, "select-to-end-of-line" },
		{ { KEY_END, KeyMod::getDefaultModifier() }, "move-to-end-of-doc" },
		{ { KEY_END, 0 }, "move-to-end-of-line" },
		{ { KEY_Y, KeyMod::getDefaultModifier() }, "redo" },
		{ { KEY_Z, KeyMod::getDefaultModifier() }, "undo" },
		{ { KEY_C, KeyMod::getDefaultModifier() }, "copy" },
		{ { KEY_X, KeyMod::getDefaultModifier() }, "cut" },
		{ { KEY_V, KeyMod::getDefaultModifier() }, "paste" },
		{ { KEY_INSERT, KEYMOD_SHIFT }, "paste" },
		{ { KEY_A, KeyMod::getDefaultModifier() }, "select-all" },
	} );
}

Uint32 UITextInput::onKeyDown( const KeyEvent& event ) {
	if ( getUISceneNode()->getWindow()->getIME().isEditing() )
		return 0;

	std::string cmd = mKeyBindings.getCommandFromKeyBind( { event.getKeyCode(), event.getMod() } );
	if ( !cmd.empty() ) {
		// Allow copy selection on locked mode
		if ( mAllowEditing ) {
			mDoc.execute( cmd );
			mLastCmdHash = String::hash( cmd );
			mLastExecuteEventId = getInput()->getEventsSentId();
			return 1;
		}
	}
	return UITextView::onKeyDown( event );
}

Uint32 UITextInput::onTextInput( const TextInputEvent& event ) {
	if ( !mAllowEditing )
		return 0;
	Input* input = getInput();

	if ( !event.isValid( input ) )
		return 0;

	if ( mLastExecuteEventId == getInput()->getEventsSentId() &&
		 !TextDocument::isTextDocumentCommand( mLastCmdHash ) )
		return 0;

	const String& text = event.getText();

	for ( size_t i = 0; i < text.size(); i++ ) {
		if ( text[i] == '\n' )
			return 0;
		if ( mOnlyNumbers && ( ( mAllowFloat && text[i] == '.' && mDoc.find( "." ).isValid() ) ||
							   !String::isNumber( text[i], mAllowFloat ) ) ) {
			if ( !( i == 0 && mDoc.getSelection( true ).start().column() == 0 &&
					( text[i] == '-' || text[i] == '+' ) ) ) {
				return 0;
			}
		}
	}

	mDoc.textInput( text );
	return 1;
}

void UITextInput::updateIMELocation() {
	if ( !hasFocus() || mDoc.getActiveClient() != this || !Engine::isMainThread() )
		return;
	Vector2f cursor( eefloor( mScreenPos.x + mRealAlignOffset.x + mCurPos.x + mPaddingPx.Left ),
					 mScreenPos.y + mRealAlignOffset.y + mCurPos.y + mPaddingPx.Top );
	Float h = mTextCache.getFont()->getFontHeight( mTextCache.getCharacterSize() );
	getUISceneNode()->getWindow()->getIME().setLocation( Rectf( cursor, { 0, h } ).asInt() );
}

Uint32 UITextInput::onTextEditing( const TextEditingEvent& event ) {
	UITextView::onTextEditing( event );
	mDoc.imeTextEditing( event.getText() );
	updateIMELocation();
	invalidateDraw();
	return 1;
}

void UITextInput::setAllowOnlyNumbers( const bool& onlyNumbers, const bool& allowFloat ) {
	mOnlyNumbers = onlyNumbers;
	mAllowFloat = allowFloat;
}

bool UITextInput::onlyNumbersAllowed() const {
	return mOnlyNumbers;
}

bool UITextInput::floatingPointAllowed() const {
	return mAllowFloat;
}

TextDocument& UITextInput::getDocument() {
	return mDoc;
}

const TextDocument& UITextInput::getDocument() const {
	return mDoc;
}

KeyBindings& UITextInput::getKeyBindings() {
	return mKeyBindings;
}

KeyBindings* UITextInput::getOwnKeyBindings() {
	return &mKeyBindings;
}

size_t UITextInput::getMenuIconSize() const {
	return mMenuIconSize;
}

void UITextInput::setMenuIconSize( size_t menuIconSize ) {
	mMenuIconSize = menuIconSize;
}

bool UITextInput::getEscapePastedText() const {
	return mEscapePastedText;
}

void UITextInput::setEscapePastedText( bool escapePastedText ) {
	mEscapePastedText = escapePastedText;
}

DrawablePtr UITextInput::findIcon( const std::string& name ) {
	UIIcon* icon = getUISceneNode()->findIcon( name );
	return icon ? icon->createDrawable( mMenuIconSize ) : DrawablePtr{};
}

UIMenuItem* UITextInput::menuAdd( UIPopUpMenu* menu, const String& translateString,
								  const std::string& icon, const std::string& cmd ) {
	UIMenuItem* menuItem =
		menu->add( translateString, findIcon( icon ), mKeyBindings.getCommandKeybindString( cmd ) );
	menuItem->setId( cmd );
	return menuItem;
}

void UITextInput::createDefaultContextMenuOptions( UIPopUpMenu* menu ) {
	if ( !mCreateDefaultContextMenuOptions )
		return;

	menuAdd( menu, i18n( "uicodeeditor_undo", "Undo" ), "undo", "undo" )
		->setEnabled( mDoc.hasUndo() );
	menuAdd( menu, i18n( "uicodeeditor_redo", "Redo" ), "redo", "redo" )
		->setEnabled( mDoc.hasRedo() );
	menu->addSeparator();

	menuAdd( menu, i18n( "uicodeeditor_cut", "Cut" ), "cut", "cut" )
		->setEnabled( mDoc.hasSelection() );
	menuAdd( menu, i18n( "uicodeeditor_copy", "Copy" ), "copy", "copy" )
		->setEnabled( mDoc.hasSelection() );
	menuAdd( menu, i18n( "uicodeeditor_paste", "Paste" ), "paste", "paste" );
	menuAdd( menu, i18n( "uicodeeditor_delete", "Delete" ), "delete-text", "delete-to-next-char" );
	menu->addSeparator();
	menuAdd( menu, i18n( "uicodeeditor_select_all", "Select All" ), "select-all", "select-all" );
}

bool UITextInput::onCreateContextMenu( const Vector2i& position, const Uint32& flags ) {
	// The close of the menu is deferred, and a menu can be requested while another one is open.
	if ( mCurrentMenu ) {
		mCurrentMenu->dismiss();
		mCurrentMenu = nullptr;
	}

	UIPopUpMenu* menu = UIPopUpMenu::New();

	createDefaultContextMenuOptions( menu );

	ContextMenuEvent event( this, menu, Event::OnCreateContextMenu, position, flags );
	sendEvent( &event );

	if ( menu->getCount() == 0 ) {
		menu->close();
		return false;
	}

	menu->setCloseOnHide( true );
	menu->on( Event::OnItemClicked, [this]( const Event* event ) {
		if ( !event->getNode()->isType( UI_TYPE_MENUITEM ) )
			return;
		UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
		std::string txt( item->getId() );
		mDoc.execute( txt );
	} );

	Vector2f pos( position.asFloat() );
	Int32 init = selCurInit();
	Int32 end = selCurEnd();
	menu->nodeToWorldTranslation( pos );
	UIMenu::findBestMenuPos( pos, menu );
	menu->setPixelsPosition( pos );
	menu->show();
	menu->on( Event::OnMenuHide, [this, menu]( const Event* ) {
		// A menu hidden because the focus moved to another widget must not take it back.
		if ( !isClosing() && menu->hasFocusWithin() )
			setFocus();
	} );
	mMenuCloseConnection =
		menu->connect( Event::OnClose, [this]( const Event* ) { mCurrentMenu = nullptr; } );
	mCurrentMenu = menu;
	selCurInit( init );
	selCurEnd( end );
	return true;
}

void UITextInput::setHintDisplay( HintDisplay display ) {
	mHintDisplay = display;
}

HintDisplay UITextInput::getHintDisplay() const {
	return mHintDisplay;
}

bool UITextInput::getSelectAllDocOnTabNavigate() const {
	return mSelectAllDocOnTabNavigate;
}

void UITextInput::setSelectAllDocOnTabNavigate( bool selectAllDocOnTabNavigate ) {
	mSelectAllDocOnTabNavigate = selectAllDocOnTabNavigate;
}

}} // namespace EE::UI
