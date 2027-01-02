#include "primaryselection.hpp"
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/scene/actions/actions.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/css/transitiondefinition.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/clipboard.hpp>

#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

#include <algorithm>

using namespace std::literals;

namespace EE { namespace UI {

UITextView* UITextView::New() {
	return eeNew( UITextView, () );
}

UITextView* UITextView::NewWithTag( const std::string& tag ) {
	return eeNew( UITextView, ( tag ) );
}

UITextView::UITextView( const std::string& tag ) :
	UIWidget( tag ),
	mRealAlignOffset( 0.f, 0.f ),
	mSelCurInit( 0 ),
	mSelCurEnd( 0 ),
	mSelecting( false ),
	mLastSelCurInit( 0 ),
	mLastSelCurEnd( 0 ) {

	UITheme* theme = getUISceneNode()->getUIThemeManager()->getDefaultTheme();

	if ( NULL != theme && NULL != theme->getDefaultFont() ) {
		setFont( theme->getDefaultFont() );
	}

	if ( NULL == getFont() ) {
		if ( NULL != getUISceneNode()->getUIThemeManager()->getDefaultFont() ) {
			setFont( getUISceneNode()->getUIThemeManager()->getDefaultFont() );
		} else {
			Log::error( "UITextView::UITextView : Created a without a defined font." );
		}
	}

	setInternalFontSize( getUISceneNode()->getUIThemeManager()->getDefaultFontSize() );

	if ( hasNonDefaultDirection() )
		mTextCache.setDirection( getTextBaseDirection() );

	applyDefaultTheme();
}

UITextView::UITextView() : UITextView( "textview" ) {}

void UITextView::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIWidget::onPixelDensityChange( oldDensity, newDensity );
	setInternalFontSize( resolveFontSize( mFontSizeSource, newDensity, getFontSize() ) );
}

void UITextView::onDefaultFontChange( Font* font, Float size ) {
	UIWidget::onDefaultFontChange( font, size );
	const UIStyle* style = getUIStyle();
	if ( !style || !style->hasProperty( PropertyId::FontSize ) )
		setFontSize( size );
	if ( font && ( !style || !style->hasProperty( PropertyId::FontFamily ) ) )
		setFont( font );
}

UITextView::~UITextView() {
	PrimarySelection::cancel( this );
}

Uint32 UITextView::getType() const {
	return UI_TYPE_TEXTVIEW;
}

bool UITextView::isType( const Uint32& type ) const {
	return UITextView::getType() == type ? true : UIWidget::isType( type );
}

void UITextView::draw() {
	if ( mVisible && 0.f != mAlpha ) {
		UINode::draw();

		if ( mTextCache.getTextWidth() <= 0.f )
			return;

		drawSelection( mTextCache );

		if ( isClipped() ) {
			clipSmartEnable( mScreenPos.x + mPaddingPx.Left, mScreenPos.y + mPaddingPx.Top,
							 mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right,
							 mSize.getHeight() - mPaddingPx.Top - mPaddingPx.Bottom );
		}

		mTextCache.setAlign( Font::getHorizontalAlign( getFlags() ) );
		mTextCache.draw( std::trunc( mScreenPos.x ) + (int)mRealAlignOffset.x +
							 (int)mPaddingPx.Left,
						 std::trunc( mScreenPos.y ) + (int)mRealAlignOffset.y + (int)mPaddingPx.Top,
						 Vector2f::One, 0.f, getBlendMode() );

		if ( isClipped() )
			clipSmartDisable();
	}
}

Graphics::Font* UITextView::getFont() const {
	return mTextCache.getFont();
}

UITextView* UITextView::setFont( Graphics::Font* font ) {
	if ( NULL != font && mTextCache.getFont() != font ) {
		mTextCache.setFont( font );
		mFontStyleConfig.Font = font;
		recalculate();
		onFontChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
		invalidateDraw();
	}

	return this;
}

Uint32 UITextView::getFontSize() const {
	return mTextCache.getCharacterSize();
}

UITextView* UITextView::setFontSize( const Uint32& characterSize ) {
	if ( characterSize != 0 ) {
		mFontSizeSource = explicitFontSize( characterSize );
		setInternalFontSize( characterSize );
	}
	return this;
}

void UITextView::setInternalFontSize( Uint32 characterSize ) {
	if ( characterSize != 0 && mTextCache.getCharacterSize() != characterSize ) {
		mFontStyleConfig.CharacterSize = characterSize;
		mTextCache.setFontSize( characterSize );
		recalculate();
		onFontStyleChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
		invalidateDraw();
	}
}

const Uint32& UITextView::getFontStyle() const {
	return mFontStyleConfig.Style;
}

const Float& UITextView::getOutlineThickness() const {
	return mFontStyleConfig.OutlineThickness;
}

UITextView* UITextView::setOutlineThickness( const Float& outlineThickness ) {
	if ( mFontStyleConfig.OutlineThickness != outlineThickness ) {
		mTextCache.setOutlineThickness( outlineThickness );
		mFontStyleConfig.OutlineThickness = outlineThickness;
		recalculate();
		onFontStyleChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
		invalidateDraw();
	}

	return this;
}

const Color& UITextView::getOutlineColor() const {
	return mFontStyleConfig.OutlineColor;
}

UITextView* UITextView::setOutlineColor( const Color& outlineColor ) {
	if ( mFontStyleConfig.OutlineColor != outlineColor ) {
		mFontStyleConfig.OutlineColor = outlineColor;
		Color newColor( outlineColor.r, outlineColor.g, outlineColor.b,
						outlineColor.a * mAlpha / 255.f );
		mTextCache.setOutlineColor( newColor );
		onFontStyleChanged();
		invalidateDraw();
	}

	return this;
}

UITextView* UITextView::setFontStyle( const Uint32& fontStyle ) {
	if ( mFontStyleConfig.Style != fontStyle ) {
		mTextCache.setStyle( fontStyle );
		mFontStyleConfig.Style = fontStyle;
		recalculate();
		onFontStyleChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
		invalidateDraw();

		if ( auto* newFont = getUISceneNode()->reevaluateFontStyle(
				 mFontStyleConfig.Font, fontStyle,
				 ( fontStyle & Text::Bold ) ? FontWeight::Bold : FontWeight::Normal ) )
			setFont( newFont );
	}

	return this;
}

FontWeight UITextView::getFontWeight() const {
	return mFontStyleConfig.Weight;
}

UITextView* UITextView::setFontWeight( const FontWeight& weight ) {
	mFontStyleConfig.Weight = weight;

	Uint32 weightStyle = ( weight >= FontWeight::SemiBold ) ? Text::Bold : 0;
	Uint32 newStyle = ( mFontStyleConfig.Style & ~Text::Bold ) | weightStyle;

	if ( mFontStyleConfig.Style != newStyle ) {
		mTextCache.setStyle( newStyle );
		mFontStyleConfig.Style = newStyle;
		recalculate();
		onFontStyleChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
		invalidateDraw();

		if ( auto* newFont =
				 getUISceneNode()->reevaluateFontStyle( mFontStyleConfig.Font, newStyle, weight ) )
			setFont( newFont );
	}

	return this;
}

Uint32 UITextView::getTextDecoration() const {
	Uint32 flags = mFontStyleConfig.Style;
	flags &= ~( Text::Style::Bold | Text::Style::Italic | Text::Style::Shadow );
	return flags;
}

UITextView* UITextView::setTextDecoration( const Uint32& textDecoration ) {
	if ( mFontStyleConfig.Style != textDecoration ) {
		mFontStyleConfig.Style &= ~( Text::Underlined | Text::StrikeThrough );
		mFontStyleConfig.Style |= textDecoration;
		mTextCache.setStyle( mFontStyleConfig.Style );

		recalculate();
		onFontStyleChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
		invalidateDraw();
	}
	return this;
}

const String& UITextView::getText() const {
	return mString;
}

UITextView* UITextView::setText( const String& text ) {
	if ( mString != text ) {
		mString = text;
		mTextDrawHints = mString.getTextHints() | getTextHints();
		mTextCache.setTextHints( getTextHints() );
		mTextCache.setString( mString );

		recalculate();
		onTextChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
	}

	return this;
}

UITextView* UITextView::setText( String&& text ) {
	if ( mString != text ) {
		mString = std::move( text );
		mTextDrawHints = mString.getTextHints() | getTextHints();
		mTextCache.setTextHints( getTextHints() );
		mTextCache.setString( mString );

		recalculate();
		onTextChanged();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
	}

	return this;
}

void UITextView::setTextHintsOverride( Uint32 value, Uint32 mask ) {
	mask &= TextHints::OpenTypeFeatures;
	value &= mask;
	if ( mTextHintsOverride != value || mTextHintsOverrideMask != mask ) {
		mTextHintsOverride = value;
		mTextHintsOverrideMask = mask;
		onTextHintsChanged();
	}
}

void UITextView::clearTextHintsOverride() {
	setTextHintsOverride( 0, 0 );
}

Uint32 UITextView::getTextHints() const {
	return UISceneNode::resolveTextHints( getDefaultTextHints(), mTextHintsOverride,
										  mTextHintsOverrideMask );
}

void UITextView::onTextHintsChanged() {
	mTextDrawHints = mString.getTextHints() | getTextHints();
	mTextCache.setTextHints( getTextHints() );
	recalculate();
	notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
	invalidateDraw();
}

const Color& UITextView::getFontColor() const {
	return mFontStyleConfig.FontColor;
}

UITextView* UITextView::setFontColor( const Color& color ) {
	if ( mFontStyleConfig.FontColor != color ) {
		mFontStyleConfig.FontColor = color;
		Color newColor( color.r, color.g, color.b, color.a * mAlpha / 255.f );
		mTextCache.setFillColor( newColor );
		onFontColorChanged();
		invalidateDraw();
	}

	return this;
}

UITextView* UITextView::setFontFillColor( const Color& color, Uint32 from, Uint32 to ) {
	Color newColor( color.r, color.g, color.b, color.a * mAlpha / 255.f );
	mTextCache.setFillColor( newColor, from, to );
	invalidateDraw();
	return this;
}

const Text* UITextView::getTextCache() const {
	return &mTextCache;
}

Text* UITextView::getTextCache() {
	return &mTextCache;
}

const Vector2f& UITextView::getRealAlignOffset() const {
	return mRealAlignOffset;
}

const TextTransform::Value& UITextView::getTextTransform() const {
	return mTextTransform;
}

void UITextView::transformText() {
	mTextCache.setString( mString );
	mTextCache.transformText( mTextTransform );
}

void UITextView::setTextTransform( const TextTransform::Value& textTransform ) {
	if ( textTransform != mTextTransform ) {
		mTextTransform = textTransform;
		transformText();
		recalculate();
	}
}

const Color& UITextView::getFontShadowColor() const {
	return mFontStyleConfig.ShadowColor;
}

UITextView* UITextView::setFontShadowColor( const Color& color ) {
	if ( mFontStyleConfig.ShadowColor != color ) {
		mFontStyleConfig.ShadowColor = color;
		if ( mFontStyleConfig.ShadowColor != Color::Transparent )
			mFontStyleConfig.Style |= Text::Shadow;
		else
			mFontStyleConfig.Style &= ~Text::Shadow;
		Color newColor( color.r, color.g, color.b, color.a * mAlpha / 255.f );
		mTextCache.setShadowColor( newColor );
		mTextCache.setStyle( mFontStyleConfig.Style );
		onFontStyleChanged();
		recalculate();
		invalidateDraw();
	}

	return this;
}

const Vector2f& UITextView::getFontShadowOffset() const {
	return mFontStyleConfig.ShadowOffset;
}

UITextView* UITextView::setFontShadowOffset( const Vector2f& offset ) {
	if ( mFontStyleConfig.ShadowOffset != offset ) {
		mFontStyleConfig.ShadowOffset = offset;
		mTextCache.setShadowOffset( offset );
		onFontStyleChanged();
		invalidateDraw();
	}

	return this;
}

const Color& UITextView::getSelectionBackColor() const {
	return mFontStyleConfig.FontSelectionBackColor;
}

UITextView* UITextView::setSelectionBackColor( const Color& color ) {
	if ( mFontStyleConfig.FontSelectionBackColor != color ) {
		mFontStyleConfig.FontSelectionBackColor = color;
		onFontStyleChanged();
		invalidateDraw();
	}

	return this;
}

void UITextView::autoWrap() {
	mTextCache.setLineWrapMode( mFlags & UI_WORD_WRAP ? LineWrapMode::Word : LineWrapMode::NoWrap );

	if ( mFlags & UI_WORD_WRAP ) {
		wrapText( mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right );
	}
}

void UITextView::wrapText( const Uint32& maxWidth ) {
	if ( mFlags & UI_WORD_WRAP ) {
		mTextCache.setString( mString );
	}

	mTextCache.setLineWrapMode( LineWrapMode::Word );
	mTextCache.setMaxWrapWidth( maxWidth );
	invalidateDraw();
}

void UITextView::onAutoSize() {
	bool sizeChanged = false;

	if ( ( mFlags & UI_AUTO_SIZE && 0 == getSize().getWidth() ) ) {
		setInternalPixelsSize( Sizef( getTextWidth(), mTextCache.getTextHeight() ) );
		sizeChanged = true;
	}

	if ( mWidthPolicy == SizePolicy::WrapContent ) {
		const Float textWidth = getTextWidth();
		// Reserve the last fractional pixel before testing whether the full text fits.
		Float totW = ( hasTextOverflow() ? eeceil( textWidth ) : eefloor( textWidth ) ) +
					 mPaddingPx.Left + mPaddingPx.Right;

		if ( !getMaxWidthEq().empty() ) {
			Float oldW = totW;
			totW = eemin( totW, getMaxSizePx().getWidth() );
			if ( oldW != totW )
				setClipType( ClipType::ContentBox );
		}
		if ( mSize.x != totW ) {
			setInternalPixelsWidth( totW );
			sizeChanged = true;
		}
	}

	if ( mHeightPolicy == SizePolicy::WrapContent ) {
		Float totH = (int)mTextCache.getTextHeight() + mPaddingPx.Top + mPaddingPx.Bottom;
		if ( !getMaxHeightEq().empty() ) {
			Float oldH = totH;
			totH = eemin( totH, getMaxSizePx().getHeight() );
			if ( oldH != totH )
				setClipType( ClipType::ContentBox );
		}
		if ( mSize.y != totH ) {
			setInternalPixelsHeight( totH );
			sizeChanged = true;
		}
	}

	if ( sizeChanged ) {
		updateTextOverflow();
		notifyLayoutAttrChange( LayoutInvalidation::TextFormatting );
	}
}

void UITextView::alignFix() {
	// The width is of the text that is drawn, which text-overflow can have shortened. It's only
	// read when the alignment needs it, since it measures the whole text.
	switch ( Font::getHorizontalAlign( getFlags() ) ) {
		case UI_HALIGN_CENTER:
			mRealAlignOffset.x =
				(Float)( (Int32)( ( mSize.x - mPaddingPx.Left - mPaddingPx.Right ) * 0.5f -
								  mTextCache.getTextWidth() * 0.5f ) );
			break;
		case UI_HALIGN_RIGHT:
			mRealAlignOffset.x =
				mSize.x - mPaddingPx.Left - mPaddingPx.Right - mTextCache.getTextWidth();
			break;
		case UI_HALIGN_LEFT:
			mRealAlignOffset.x = 0;
			break;
	}

	switch ( Font::getVerticalAlign( getFlags() ) ) {
		case UI_VALIGN_CENTER: {
			Float height = mSize.y - mPaddingPx.Top - mPaddingPx.Bottom;
			Float fontSize = mTextCache.getCharacterSize();
			Float lineSpacing = mTextCache.getFont()->getLineSpacing( fontSize );
			Float center = eefloor( ( lineSpacing - fontSize ) * 0.5f );
			Float textHeight = mTextCache.getTextHeight();
			mRealAlignOffset.y = eefloor( ( height - textHeight + center ) * 0.5f );
			break;
		}
		case UI_VALIGN_BOTTOM:
			mRealAlignOffset.y =
				( (Float)mSize.y - mPaddingPx.Top - mPaddingPx.Bottom -
				  (Float)mTextCache.getFont()->getAscent( mTextCache.getCharacterSize() ) );
			break;
		case UI_VALIGN_TOP:
			mRealAlignOffset.y = 0;
			break;
	}
}

Uint32 UITextView::onFocusLoss() {
	PrimarySelection::flush( this );
	UIWidget::onFocusLoss();

	selCurEnd( selCurInit() );
	onSelectionChange();

	return 1;
}

void UITextView::onSizeChange() {
	recalculate();
	UINode::onSizeChange();
}

void UITextView::onTextChanged() {
	sendCommonEvent( Event::OnTextChanged );
	sendCommonEvent( Event::OnValueChange );
	notifyAccessibilityEvent( AccessibilityEvent::NameChanged );
	invalidateDraw();
}

void UITextView::onFontChanged() {
	sendCommonEvent( Event::OnFontChanged );
	invalidateDraw();
}

void UITextView::onFontStyleChanged() {
	sendCommonEvent( Event::OnFontStyleChanged );
	invalidateDraw();
}

void UITextView::onFontColorChanged() {}

void UITextView::onAlphaChange() {
	Color color( getFontColor() );
	Color newColor( color.r, color.g, color.b, color.a * mAlpha / 255.f );
	mTextCache.setFillColor( newColor );

	color = getFontShadowColor();
	newColor = Color( color.r, color.g, color.b, color.a * mAlpha / 255.f );
	mTextCache.setShadowColor( newColor );

	color = getOutlineColor();
	newColor = Color( color.r, color.g, color.b, color.a * mAlpha / 255.f );
	mTextCache.setOutlineColor( newColor );

	invalidateDraw();
}

void UITextView::onPaddingChange() {
	updateTextOverflow();
	autoWrap();
	alignFix();
	UIWidget::onPaddingChange();
}

void UITextView::setTheme( UITheme* Theme ) {
	UIWidget::setTheme( Theme );

	onThemeLoaded();
}

Float UITextView::getTextWidth() {
	return hasTextOverflow() ? Text::getTextWidth( mString, mFontStyleConfig, 4, mTextDrawHints,
												   mTextCache.getDirection() )
							 : mTextCache.getTextWidth();
}

Float UITextView::getTextHeight() {
	return mTextCache.getTextHeight();
}

Uint32 UITextView::getNumLines() {
	return mTextCache.getNumLines();
}

Vector2f UITextView::getAlignOffset() const {
	return PixelDensity::pxToDp( mRealAlignOffset );
}

Uint32 UITextView::onMouseDoubleClick( const Vector2i& Pos, const Uint32& Flags ) {
	if ( isTextSelectionEnabled() && ( Flags & EE_BUTTON_LMASK ) ) {
		const Int32 curPos = characterIndexAt( Pos );

		if ( -1 != curPos ) {
			Int32 tSelCurInit, tSelCurEnd;

			getVisibleTextCache().findWordFromCharacterIndex( curPos, tSelCurInit, tSelCurEnd );

			selCurInit( tSelCurEnd );
			selCurEnd( tSelCurInit );
			onSelectionChange();

			mSelecting = false;
		}
	}

	return UIWidget::onMouseDoubleClick( Pos, Flags );
}

Uint32 UITextView::onMouseClick( const Vector2i& Pos, const Uint32& Flags ) {
	if ( isTextSelectionEnabled() && ( Flags & EE_BUTTON_LMASK ) ) {
		mSelecting = false;
	}

	return UIWidget::onMouseClick( Pos, Flags );
}

Uint32 UITextView::onMouseDown( const Vector2i& Pos, const Uint32& Flags ) {
	if ( NULL != getEventDispatcher() && isTextSelectionEnabled() && ( Flags & EE_BUTTON_LMASK ) &&
		 getEventDispatcher()->getMouseDownNode() == this ) {
		const Int32 curPos = characterIndexAt( Pos );

		if ( -1 != curPos ) {
			if ( !mSelecting ) {
				selCurInit( curPos );
				selCurEnd( curPos );
			} else {
				selCurInit( curPos );
			}

			onSelectionChange();
		}

		mSelecting = true;
	}

	return UIWidget::onMouseDown( Pos, Flags );
}

Uint32 UITextView::onMouseUp( const Vector2i& position, const Uint32& flags ) {
	if ( flags & EE_BUTTON_LMASK )
		PrimarySelection::flush( this );
	return UIWidget::onMouseUp( position, flags );
}

Int32 UITextView::characterIndexAt( const Vector2i& position ) {
	Vector2f local = position.asFloat();
	worldToNode( local );
	local = PixelDensity::dpToPx( local ) - mRealAlignOffset -
			Vector2f( mPaddingPx.Left, mPaddingPx.Top );
	local.x = eemax( 0.f, local.x );
	local.y = eemax( 0.f, local.y );
	return getVisibleTextCache().findCharacterFromPos( local.asInt(), true );
}

void UITextView::drawSelection( Text& textCache ) {
	if ( selCurInit() != selCurEnd() ) {
		Int32 init = eemin( selCurInit(), selCurEnd() );
		Int32 end = eemax( selCurInit(), selCurEnd() );

		if ( init < 0 && end > (Int32)textCache.getString().size() ) {
			return;
		}

		if ( mLastSelCurInit != selCurInit() || mLastSelCurEnd != selCurEnd() ) {
			mSelRectsCache.clear();
			mLastSelCurInit = selCurInit();
			mLastSelCurEnd = selCurEnd();
			const auto rects = textCache.getSelectionRects( { selCurInit(), selCurEnd() } );
			mSelRectsCache.assign( rects.begin(), rects.end() );
		}

		if ( !mSelRectsCache.empty() ) {
			Vector2f initPos, endPos;
			Primitives P;
			P.setColor( mFontStyleConfig.FontSelectionBackColor );
			for ( size_t i = 0; i < mSelRectsCache.size(); i++ ) {
				initPos = mSelRectsCache[i].getPosition();
				endPos = mSelRectsCache[i].getPosition() + mSelRectsCache[i].getSize();

				P.drawRectangle(
					Rectf( mScreenPos.x + initPos.x + mRealAlignOffset.x + mPaddingPx.Left,
						   mScreenPos.y + initPos.y + mRealAlignOffset.y + mPaddingPx.Top,
						   mScreenPos.x + endPos.x + mRealAlignOffset.x + mPaddingPx.Left,
						   mScreenPos.y + endPos.y + mRealAlignOffset.y + mPaddingPx.Top ) );
			}
		}
	}
}

bool UITextView::isTextSelectionEnabled() const {
	return 0 != ( mFlags & UI_TEXT_SELECTION_ENABLED );
}

void UITextView::setTextSelectionEnabled( bool active ) {
	if ( active ) {
		mFlags |= UI_TEXT_SELECTION_ENABLED;
	} else {
		mFlags &= ~UI_TEXT_SELECTION_ENABLED;
		PrimarySelection::cancel( this );
	}
}

const UIFontStyleConfig& UITextView::getFontStyleConfig() const {
	return mFontStyleConfig;
}

void UITextView::setFontStyleConfig( const UIFontStyleConfig& fontStyleConfig ) {
	mFontStyleConfig = fontStyleConfig;
	setFont( fontStyleConfig.getFont() );
	setFontSize( fontStyleConfig.getFontCharacterSize() );
	setFontColor( fontStyleConfig.getFontColor() );
	setFontShadowColor( fontStyleConfig.getFontShadowColor() );
	setOutlineThickness( fontStyleConfig.getOutlineThickness() );
	setOutlineColor( fontStyleConfig.getOutlineColor() );
	setFontStyle( fontStyleConfig.getFontStyle() );
	onFontStyleChanged();
}

std::pair<int, int> UITextView::getTextSelectionRange() const {
	return { mSelCurInit, mSelCurEnd };
}

void UITextView::setTextSelectionRange( TextSelectionRange range ) {
	selCurInit( std::clamp( range.start, (Int64)0, (Int64)mString.size() ) );
	selCurEnd( std::clamp( range.end, (Int64)0, (Int64)mString.size() ) );
}

void UITextView::selCurInit( const Int32& init ) {
	if ( mSelCurInit != init ) {
		mSelCurInit = init;
		updatePrimarySelection();
		invalidateDraw();
	}
}

void UITextView::selCurEnd( const Int32& end ) {
	if ( mSelCurEnd != end ) {
		mSelCurEnd = end;
		updatePrimarySelection();
		invalidateDraw();
	}
}

void UITextView::updatePrimarySelection() {
	if ( !isTextSelectionEnabled() || mSelCurInit == mSelCurEnd ) {
		PrimarySelection::cancel( this );
		return;
	}
	PrimarySelection::schedule( *this, *this, []( const UITextView& view, String& text ) {
		if ( !view.isTextSelectionEnabled() )
			return;
		auto [start, end] = std::minmax( view.mSelCurInit, view.mSelCurEnd );
		const auto size = static_cast<Int64>( view.mString.size() );
		const auto from = std::clamp<Int64>( start, 0, size );
		const auto to = std::clamp<Int64>( end, from, size );
		text.append( view.mString, from, to - from );
	} );
}

Int32 UITextView::selCurInit() {
	return mSelCurInit;
}

Int32 UITextView::selCurEnd() {
	return mSelCurEnd;
}

void UITextView::onAlignChange() {
	UIWidget::onAlignChange();
	alignFix();
}

void UITextView::alignWithInlineStartIndicator( UIWidget* active, UIWidget* inactive,
												Float separationPx ) {
	const bool rtl = isRTL();
	const Float indicatorW = active->getPixelsSize().getWidth();
	for ( UIWidget* indicator : { active, inactive } ) {
		indicator->setPixelsPosition( rtl ? mSize.x - mPaddingPx.Right -
												indicator->getPixelsSize().getWidth()
										  : mPaddingPx.Left,
									  indicator->getPixelsPosition().y );
		indicator->centerVertical();
	}

	// Compute the left-to-right offset with the mirrored alignment and mirror it back, so the
	// text keeps its position relative to the indicator in both directions.
	const Float contentW = mSize.x - mPaddingPx.Left - mPaddingPx.Right;
	const Float textW = mTextCache.getTextWidth();
	Uint32 halign = Font::getHorizontalAlign( getFlags() );
	if ( rtl )
		halign = mirrorHorizontalAlignFlags( halign );
	Float offset = 0;
	switch ( halign ) {
		case UI_HALIGN_CENTER:
			offset = (Float)( (Int32)( ( contentW - textW - indicatorW + separationPx ) / 2.f ) ) +
					 indicatorW + separationPx;
			break;
		case UI_HALIGN_RIGHT:
			offset = contentW - textW;
			break;
		case UI_HALIGN_LEFT:
		default:
			offset = indicatorW + separationPx;
			break;
	}
	mRealAlignOffset.x = rtl ? contentW - offset - textW : offset;
}

void UITextView::onDirectionChanged() {
	UIWidget::onDirectionChanged();
	// Use the UI direction as the base paragraph direction of the label.
	if ( mTextCache.getDirection() != getTextBaseDirection() ) {
		mTextCache.setDirection( getTextBaseDirection() );
		recalculate();
		invalidateDraw();
	}
}

void UITextView::onSelectionChange() {
	if ( mUsingCustomStyling ) {
		invalidateDraw();
		return;
	}

	mTextCache.invalidateColors();

	if ( selCurInit() != selCurEnd() ) {
		Color color( mFontStyleConfig.getFontSelectedColor() );
		color.a = mFontStyleConfig.getFontSelectedColor().a * mAlpha / 255.f;
		mTextCache.setFillColor( color, eemin<Int32>( selCurInit(), selCurEnd() ),
								 eemax<Int32>( selCurInit(), selCurEnd() ) - 1 );
	} else {
		Color color( mFontStyleConfig.getFontColor() );
		color.a = mFontStyleConfig.getFontColor().a * mAlpha / 255.f;
		mTextCache.setFillColor( color );
	}

	invalidateDraw();
}

Text& UITextView::getVisibleTextCache() {
	return mTextCache;
}

void UITextView::recalculate() {
	updateTextOverflow();
	autoWrap();
	onAutoSize();
	alignFix();
	resetSelCache();
}

void UITextView::resetSelCache() {
	mLastSelCurInit = mLastSelCurEnd = 0;
	onSelectionChange();
}

bool UITextView::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Value:
		case PropertyId::Text:
			setText( getTranslatorString( attribute.value() ) );
			break;
		case PropertyId::TextTransform:
			if ( !mUsingCustomStyling )
				setTextTransform( TextTransform::fromString( attribute.asString() ) );
			break;
		case PropertyId::Color:
			if ( !mUsingCustomStyling )
				setFontColor( attribute.asColor() );
			break;
		case PropertyId::TextShadowColor: {
			if ( !mUsingCustomStyling )
				setFontShadowColor( attribute.asColor() );
			break;
		}
		case PropertyId::TextShadowOffset:
			if ( !mUsingCustomStyling )
				setFontShadowOffset( attribute.asVector2f() );
			break;
		case PropertyId::SelectionColor:
			if ( !mUsingCustomStyling )
				mFontStyleConfig.FontSelectedColor = attribute.asColor();
			break;
		case PropertyId::SelectionBackColor:
			if ( !mUsingCustomStyling )
				setSelectionBackColor( attribute.asColor() );
			break;
		case PropertyId::FontFamily: {
			Font* font = getUISceneNode()->getFontFromNamesList( attribute.value(), getFontStyle(),
																 getFontWeight() );
			if ( !mUsingCustomStyling && NULL != font && font->loaded() ) {
				setFont( font );
			}
			break;
		}
		case PropertyId::FontSize:
			if ( !mUsingCustomStyling && attribute.value() != "inherit" )
				setFontSize( lengthFromValue( attribute ) );
			break;
		case PropertyId::TextDecoration:
			if ( !mUsingCustomStyling )
				setTextDecoration( attribute.asTextDecoration() );
			break;
		case PropertyId::FontStyle: {
			if ( !mUsingCustomStyling ) {
				Uint32 flags = attribute.asFontStyle();

				if ( flags & UI_WORD_WRAP ) {
					mFlags |= UI_WORD_WRAP;
					flags &= ~UI_WORD_WRAP;
					autoWrap();
				}

				setFontStyle( flags );
			}
			break;
		}
		case PropertyId::FontWeight: {
			if ( !mUsingCustomStyling )
				setFontWeight( Text::stringToFontWeight( attribute.value() ) );
			break;
		}
		case PropertyId::Wordwrap:
			if ( attribute.asBool() )
				mFlags |= UI_WORD_WRAP;
			else
				mFlags &= ~UI_WORD_WRAP;
			autoWrap();
			break;
		case PropertyId::TextStrokeWidth:
			if ( !mUsingCustomStyling )
				setOutlineThickness( lengthFromValue( attribute ) );
			break;
		case PropertyId::TextStrokeColor:
			if ( !mUsingCustomStyling )
				setOutlineColor( attribute.asColor() );
			break;
		case PropertyId::TextSelection:
			if ( !mUsingCustomStyling )
				setTextSelectionEnabled( attribute.asBool() );
			break;
		case PropertyId::TextAlign:
			applyTextAlignProperty( attribute );
			break;
		case PropertyId::TextOverflow:
			setTextOverflow( attribute.value() );
			break;
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

bool UITextView::getPropertyValue( const PropertyDefinition* propertyDef,
								   const Uint32& propertyIndex, PropertyValue& value ) const {
	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Color:
			value = PropertyValue::fromColor( getFontColor() );
			return true;
		case PropertyId::FontSize:
			value = PropertyValue::fromNumber( PixelDensity::pxToDp( getFontSize() ),
											   PropertyValue::Unit::Dp );
			return true;
		default:
			return UIWidget::getPropertyValue( propertyDef, propertyIndex, value );
	}
}

std::string UITextView::getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Value:
		case PropertyId::Text:
			return getText().toUtf8();
		case PropertyId::TextTransform:
			return TextTransform::toString( getTextTransform() );
		case PropertyId::Color:
			return getFontColor().toHexString();
		case PropertyId::TextShadowColor:
			return getFontShadowColor().toHexString();
		case PropertyId::TextShadowOffset:
			return String::fromFloat( getFontShadowOffset().x ) + " " +
				   String::fromFloat( getFontShadowOffset().y );
		case PropertyId::SelectionColor:
			return mFontStyleConfig.FontSelectedColor.toHexString();
		case PropertyId::SelectionBackColor:
			return getSelectionBackColor().toHexString();
		case PropertyId::FontFamily:
			return NULL != getFont() ? getUISceneNode()->getFontFamilyName( getFont() ) : "";
		case PropertyId::FontSize:
			return String::fromFloat( PixelDensity::pxToDp( getFontSize() ), "dp" );
		case PropertyId::TextDecoration:
			return Text::styleFlagToString( getTextDecoration() );
		case PropertyId::FontStyle:
			return Text::styleFlagToString( getFontStyle() );
		case PropertyId::FontWeight:
			return Text::fontWeightToString( mFontStyleConfig.Weight );
		case PropertyId::TextStrokeWidth:
			return pixelsLengthToString( getOutlineThickness() );
		case PropertyId::TextStrokeColor:
			return getOutlineColor().toHexString();
		case PropertyId::Wordwrap:
			return mFlags & UI_WORD_WRAP ? "true" : "false";
		case PropertyId::TextSelection:
			return isTextSelectionEnabled() ? "true" : "false";
		case PropertyId::TextAlign:
			return UIHorizontalAlignmentHelper::toString( getTextAlignment() );
		case PropertyId::TextOverflow:
			return mTextOverflow;
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UITextView::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::Value,			PropertyId::Text,
				   PropertyId::TextTransform,	PropertyId::Color,
				   PropertyId::TextShadowColor, PropertyId::TextShadowOffset,
				   PropertyId::SelectionColor,	PropertyId::SelectionBackColor,
				   PropertyId::FontFamily,		PropertyId::FontSize,
				   PropertyId::FontStyle,		PropertyId::Wordwrap,
				   PropertyId::TextStrokeWidth, PropertyId::TextStrokeColor,
				   PropertyId::TextSelection,	PropertyId::TextAlign,
				   PropertyId::TextOverflow,	PropertyId::TextDecoration };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

void UITextView::setTextAlign( const Uint32& align ) {
	setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );
	mFlags &= ~( UI_HALIGN_CENTER | UI_HALIGN_RIGHT );
	mFlags |= align;
	onAlignChange();
}

void UITextView::loadFromXmlNode( const pugi::xml_node& node ) {
	beginAttributesTransaction();

	UIWidget::loadFromXmlNode( node );

	if ( node.first_child().empty() && !node.text().empty() ) {
		setText( getTranslatorString( node.text().as_string() ) );
	}

	endAttributesTransaction();
}

void UITextView::updateTextOverflow() {
	if ( hasTextOverflow() ) {
		mTextOverflowWidth = Text::getTextWidth( mTextOverflowText, mFontStyleConfig, 4,
												 mTextDrawHints, mTextCache.getDirection() );

		Float maxWidth = mSize.getWidth() - mPaddingPx.Left - mPaddingPx.Right;

		std::size_t charPos = Text::findLastCharPosWithinLength(
			mString, maxWidth, mFontStyleConfig, 4, {}, mTextDrawHints, mTextCache.getDirection() );

		if ( charPos != mString.size() ) {
			maxWidth -= mTextOverflowWidth;
			charPos =
				Text::findLastCharPosWithinLength( mString, maxWidth, mFontStyleConfig, 4, {},
												   mTextDrawHints, mTextCache.getDirection() );
			String text;
			text.reserve( charPos + mTextOverflowText.size() );
			text.append( mString, 0, charPos );
			text += mTextOverflowText;
			mTextCache.setString( std::move( text ) );
		} else {
			if ( mFlags & UI_WORD_WRAP ) {
				autoWrap();
			} else if ( mString != mTextCache.getString() ) {
				mTextCache.setString( mString );
			}
		}
	} else {
		mTextOverflowWidth = 0.f;

		if ( mFlags & UI_WORD_WRAP ) {
			autoWrap();
		} else if ( mString != mTextCache.getString() ) {
			mTextCache.setString( mString );
		}
	}
}

UITextView* UITextView::setTextOverflow( const std::string_view& textOverflow ) {
	static String EllipsisChar( u8"…"s ); // U+2026
	if ( textOverflow == mTextOverflow ||
		 ( mTextOverflow == EllipsisChar && textOverflow == "ellipsis"sv ) )
		return this;

	if ( "ellipsis"sv == textOverflow ) {
		mTextOverflow = EllipsisChar;
	} else {
		mTextOverflow = textOverflow;
	}
	mTextOverflowText = String::fromUtf8( mTextOverflow );

	updateTextOverflow();
	alignFix();
	invalidateDraw();

	return this;
}

const std::string& UITextView::getTextOverflow() const {
	return mTextOverflow;
}

bool UITextView::hasTextOverflow() const {
	return !mTextOverflow.empty() && mTextOverflow != "clip"sv;
}

bool UITextView::getUsingCustomStyling() const {
	return mUsingCustomStyling;
}

void UITextView::setUsingCustomStyling( bool usingCustomStyling ) {
	mUsingCustomStyling = usingCustomStyling;
}

void UITextView::setWordWrap( bool set ) {
	if ( set != isWordWrap() ) {
		if ( set )
			mFlags |= UI_WORD_WRAP;
		else
			mFlags &= ~UI_WORD_WRAP;
		autoWrap();
	}
}

bool UITextView::isWordWrap() const {
	return mFlags & UI_WORD_WRAP;
}

UIAnchor* UIAnchor::New() {
	return eeNew( UIAnchor, () );
}

UIAnchor* UIAnchor::NewA() {
	return eeNew( UIAnchor, ( "a" ) );
}

UIAnchor::UIAnchor( const std::string& tag ) : UITextView( tag ) {
	onClick( [this]( const MouseEvent* ) { activateLink(); }, EE_BUTTON_LEFT );
}

Uint32 UIAnchor::getType() const {
	return UI_TYPE_ANCHOR;
}

bool UIAnchor::isType( const Uint32& type ) const {
	return type == UI_TYPE_ANCHOR || UITextView::isType( type );
}

bool UIAnchor::activateLink() {
	if ( mHref.empty() || !getUISceneNode() )
		return false;
	getUISceneNode()->openURL( mHref );
	return true;
}

void UIAnchor::loadFromXmlNode( const pugi::xml_node& node ) {
	// Configure the default before author CSS/XML overrides. Runtime href changes deliberately
	// leave the flag untouched, so explicit application focus policies are never overwritten.
	if ( !std::string_view( node.attribute( "href" ).value() ).empty() )
		setTabFocusable();
	UITextView::loadFromXmlNode( node );
}

bool UIAnchor::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Href:
			setHref( attribute.asString() );
			break;
		default:
			UITextView::applyProperty( attribute );
			break;
	}

	return true;
}

void UIAnchor::setHref( const std::string& href ) {
	if ( href != mHref ) {
		mHref = href;
		notifyAccessibilityEvent( AccessibilityEvent::RoleChanged );
		notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
	}
}

const std::string& UIAnchor::getHref() const {
	return mHref;
}

Uint32 UIAnchor::onKeyDown( const KeyEvent& event ) {
	if ( event.getKeyCode() == KEY_KP_ENTER || event.getKeyCode() == KEY_RETURN ) {
		if ( activateLink() ) {
			return 1;
		}
	}

	return UIWidget::onKeyDown( event );
}

std::string UIAnchor::getPropertyString( const PropertyDefinition* propertyDef,
										 const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Href:
			return mHref;
		default:
			return UITextView::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIAnchor::getPropertiesImplemented() const {
	auto props = UITextView::getPropertiesImplemented();
	auto local = { PropertyId::Href };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

}} // namespace EE::UI
