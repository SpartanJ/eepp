#ifndef EE_UI_UITEXTSPAN_HPP
#define EE_UI_UITEXTSPAN_HPP

#include <eepp/ui/uifontstyleconfig.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiwidget.hpp>

namespace EE { namespace UI {

using SpanHitBoxes = SmallVector<Rectf, 4>;

class EE_API UITextSpan : public UIRichText {
  public:
	static UITextSpan* New();

	static UITextSpan* NewWithTag( const std::string& tag );

	static UITextSpan* NewStrong() { return NewWithTag( "strong" ); }

	static UITextSpan* NewBold() { return NewWithTag( "b" ); }

	static UITextSpan* NewItalics() { return NewWithTag( "i" ); }

	static UITextSpan* NewEmphasis() { return NewWithTag( "em" ); }

	static UITextSpan* NewUnderline() { return NewWithTag( "u" ); }

	static UITextSpan* NewStrikethrough() { return NewWithTag( "s" ); }

	static UITextSpan* NewFont() { return NewWithTag( "font" ); }

	static UITextSpan* NewMark() { return NewWithTag( "mark" ); }

	static UITextSpan* NewCode() { return NewWithTag( "code" ); }

	static UITextSpan* NewSmall() { return NewWithTag( "small" ); }

	virtual ~UITextSpan();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UITextSpan ); }

	virtual bool isInline() const;

	virtual bool isInlineBlock() const;

	virtual void onDisplayChange();

	virtual void draw();

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual bool getPropertyValue( const PropertyDefinition* propertyDef,
								   const Uint32& propertyIndex, CSS::PropertyValue& value ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	const String& getText() const;

	UITextSpan* setText( const String& text );

	const FontStyleConfig& getFontStyleConfig() const;

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	void setFontStyleConfig( const UIFontStyleConfig& fontStyleConfig );

	Graphics::Font* getFont() const;

	UITextSpan* setFont( Graphics::Font* font );

	Uint32 getFontSize() const;

	UITextSpan* setFontSize( const Uint32& characterSize );

	const Uint32& getFontStyle() const;

	UITextSpan* setFontStyle( const Uint32& fontStyle );

	FontWeight getFontWeight() const;

	UITextSpan* setFontWeight( const FontWeight& weight );

	Uint32 getTextDecoration() const;

	UITextSpan* setTextDecoration( const Uint32& textDecoration );

	const Float& getOutlineThickness() const;

	UITextSpan* setOutlineThickness( const Float& outlineThickness );

	const Color& getOutlineColor() const;

	UITextSpan* setOutlineColor( const Color& outlineColor );

	const Color& getFontColor() const;

	UITextSpan* setFontColor( const Color& color );

	const Color& getFontBackgroundColor() const;

	UITextSpan* setFontBackgroundColor( const Color& color );

	const Color& getFontShadowColor() const;

	UITextSpan* setFontShadowColor( const Color& color );

	const Vector2f& getFontShadowOffset() const;

	UITextSpan* setFontShadowOffset( const Vector2f& offset );

	void setInheritedStyle( const FontStyleConfig& fontStyleConfig );

	enum StyleState {
		StyleStateNone = 0,
		StyleStateFont = 1 << 0,
		StyleStateFontSize = 1 << 1,
		StyleStateFontStyle = 1 << 2,
		StyleStateFontColor = 1 << 3,
		StyleStateOutlineThickness = 1 << 4,
		StyleStateOutlineColor = 1 << 5,
		StyleStateFontShadowColor = 1 << 6,
		StyleStateFontShadowOffset = 1 << 7,
		StyleStateFontBackgroundColor = 1 << 8,
		StyleStateTextTransform = 1 << 9,
		StyleStateAll = 0xFFFFFFFF
	};

	bool hasFont() const;
	bool hasFontSize() const;
	bool hasFontStyle() const;
	bool hasFontColor() const;
	bool hasOutlineThickness() const;
	bool hasOutlineColor() const;
	bool hasFontShadowColor() const;
	bool hasFontShadowOffset() const;
	bool hasFontBackgroundColor() const;

	bool hasTextTransform() const;

	SpanHitBoxes& getHitBoxes();

	const SpanHitBoxes& getHitBoxes() const;

	void setHitBoxes( SpanHitBoxes&& hitBoxes );

	Int64 getLayoutCharCount() const { return mLayoutCharCount; }

	void setLayoutCharCount( Int64 count ) { mLayoutCharCount = count; }

	virtual Node* overFind( const Vector2f& point );

  protected:
	Uint32 mStyleState{ StyleStateNone };
	String mText;
	SpanHitBoxes mHitBoxes;
	Int64 mLayoutCharCount{ 0 };

	explicit UITextSpan( const std::string& tag = "span" );

	virtual void onSizeChange();

	virtual void onTextChanged();

	virtual void onFontChanged();

	virtual void onFontStyleChanged();

	virtual void drawBackground();

	virtual void drawBorder();

	virtual Uint32 onMessage( const NodeMessage* Msg );
};

class EE_API UIAnchorSpan : public UITextSpan {
  public:
	static UIAnchorSpan* New();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UIAnchorSpan ); }

	/** Activates through the scene's navigation/interception path. */
	bool activateLink( Uint32 modifiers = 0, Uint32 mouseButtons = 0 );

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	void setHref( const std::string& href );

	const std::string& getHref() const;

  protected:
	UIAnchorSpan( const std::string& tag = "a" );

	std::string mHref;
	std::string mTarget;

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual Uint32 onMessage( const NodeMessage* Msg );
};

class EE_API UILabelSpan : public UITextSpan {
  public:
	static UILabelSpan* New();

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	void setFor( const std::string& forAttr );

	const std::string& getFor() const;

  protected:
	UILabelSpan( const std::string& tag = "label" );

	std::string mFor;

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual Uint32 onMessage( const NodeMessage* Msg );

	void activateTarget();
};

}} // namespace EE::UI

#endif
