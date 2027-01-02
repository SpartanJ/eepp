#ifndef EE_UI_UITEXTVIEW_HPP
#define EE_UI_UITEXTVIEW_HPP

#include <eepp/graphics/text.hpp>
#include <eepp/ui/uifontstyleconfig.hpp>
#include <eepp/ui/uiwidget.hpp>

namespace EE { namespace UI {

class EE_API UITextView : public UIWidget {
  public:
	static UITextView* New();

	static UITextView* NewWithTag( const std::string& tag );

	explicit UITextView( const std::string& tag );

	virtual ~UITextView();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UITextView ); }

	virtual void draw();

	Graphics::Font* getFont() const;

	UITextView* setFont( Graphics::Font* font );

	Uint32 getFontSize() const;

	UITextView* setFontSize( const Uint32& characterSize );

	const Uint32& getFontStyle() const;

	UITextView* setFontStyle( const Uint32& fontStyle );

	FontWeight getFontWeight() const;

	UITextView* setFontWeight( const FontWeight& weight );

	Uint32 getTextDecoration() const;

	UITextView* setTextDecoration( const Uint32& textDecoration );

	const Float& getOutlineThickness() const;

	UITextView* setOutlineThickness( const Float& outlineThickness );

	const Color& getOutlineColor() const;

	UITextView* setOutlineColor( const Color& outlineColor );

	virtual const String& getText() const;

	virtual UITextView* setText( const String& text );

	virtual UITextView* setText( String&& text );

	const Color& getFontColor() const;

	UITextView* setFontColor( const Color& color );

	const Color& getFontShadowColor() const;

	UITextView* setFontShadowColor( const Color& color );

	const Vector2f& getFontShadowOffset() const;

	UITextView* setFontShadowOffset( const Vector2f& offset );

	const Color& getSelectionBackColor() const;

	UITextView* setSelectionBackColor( const Color& color );

	virtual void setTheme( UITheme* Theme );

	Float getTextWidth();

	Float getTextHeight();

	Uint32 getNumLines();

	Vector2f getAlignOffset() const;

	virtual void wrapText( const Uint32& maxWidth );

	bool isTextSelectionEnabled() const;

	void setTextSelectionEnabled( bool active );

	const UIFontStyleConfig& getFontStyleConfig() const;

	void setFontStyleConfig( const UIFontStyleConfig& fontStyleConfig );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual bool getPropertyValue( const PropertyDefinition* propertyDef,
								   const Uint32& propertyIndex, CSS::PropertyValue& value ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	void setTextAlign( const Uint32& align );

	UITextView* setFontFillColor( const Color& color, Uint32 from, Uint32 to );

	const Text* getTextCache() const;

	Text* getTextCache();

	const Vector2f& getRealAlignOffset() const;

	const TextTransform::Value& getTextTransform() const;

	void setTextTransform( const TextTransform::Value& textTransform );

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	UITextView* setTextOverflow( const std::string_view& textOverflow );

	const std::string& getTextOverflow() const;

	bool hasTextOverflow() const;

	bool getUsingCustomStyling() const;

	void setUsingCustomStyling( bool usingCustomStyling );

	void setWordWrap( bool set );

	bool isWordWrap() const;

	std::pair<int, int> getTextSelectionRange() const;

	void setTextSelectionRange( TextSelectionRange range );

	void setTextHintsOverride( Uint32 value, Uint32 mask = TextHints::OpenTypeFeatures );

	void clearTextHintsOverride();

	Uint32 getTextHints() const;

	virtual void onTextHintsChanged();

  protected:
	virtual void onPixelDensityChange( Float oldDensity, Float newDensity );

	virtual void onDefaultFontChange( Graphics::Font* font, Float size );

	Text mTextCache;
	String mString;
	UIFontStyleConfig mFontStyleConfig;
	FontSizeSource mFontSizeSource;
	Vector2f mRealAlignOffset;
	Int32 mSelCurInit;
	Int32 mSelCurEnd;
	Uint32 mTextDrawHints{ 0 };
	Uint32 mTextHintsOverride{ 0 };
	Uint32 mTextHintsOverrideMask{ 0 };
	bool mSelecting : 1;
	bool mUsingCustomStyling : 1 { false };
	// Every text has this, and few have a selection.
	SmallVector<Rectf, 1> mSelRectsCache;
	Int32 mLastSelCurInit;
	Int32 mLastSelCurEnd;
	std::string mTextOverflow;
	String mTextOverflowText; // mTextOverflow decoded once, as text measures and draws it
	Float mTextOverflowWidth{ 0 };
	TextTransform::Value mTextTransform{ TextTransform::None };

	UITextView();

	void setInternalFontSize( Uint32 characterSize );

	virtual void drawSelection( Text& textCache );

	virtual void onSizeChange();

	virtual void autoWrap();

	virtual void onAutoSize();

	virtual void alignFix();

	virtual void onTextChanged();

	virtual void onFontChanged();

	virtual void onFontStyleChanged();

	virtual void onFontColorChanged();

	virtual void onAlphaChange();

	virtual void onPaddingChange();

	virtual Uint32 onFocusLoss();

	virtual Uint32 onMouseDoubleClick( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseClick( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseDown( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseUp( const Vector2i& position, const Uint32& flags );

	Int32 characterIndexAt( const Vector2i& position );

	void updatePrimarySelection();

	virtual void selCurInit( const Int32& init );

	virtual void selCurEnd( const Int32& end );

	virtual Int32 selCurInit();

	virtual Int32 selCurEnd();

	virtual void onAlignChange();

	virtual void onDirectionChanged();

	/**
	 * Lays out an indicator (check box, radio button) placed at the inline-start side of the
	 * text: physical left in LTR, physical right in RTL. The text is placed after the indicator
	 * and aligned with the widget's horizontal alignment inside the remaining space.
	 */
	void alignWithInlineStartIndicator( UIWidget* active, UIWidget* inactive, Float separationPx );

	virtual void onSelectionChange();

	virtual Text& getVisibleTextCache();

	void transformText();

	void recalculate();

	void resetSelCache();

	void updateTextOverflow();
};

class EE_API UIAnchor : public UITextView {
  public:
	static UIAnchor* New();

	static UIAnchor* NewA();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	/** Uses the same URL-opening behavior as mouse/keyboard activation. */
	bool activateLink();

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	void setHref( const std::string& href );

	const std::string& getHref() const;

  protected:
	UIAnchor( const std::string& tag = "anchor" );

	std::string mHref;

	virtual Uint32 onKeyDown( const KeyEvent& event );
};

}} // namespace EE::UI

#endif
