#ifndef EE_UI_UIRICHTEXT_HPP
#define EE_UI_UIRICHTEXT_HPP

#include <eepp/graphics/richtext.hpp>
#include <eepp/graphics/texttransform.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <eepp/ui/uilayout.hpp>

namespace EE { namespace UI {

class UITextSelectionController;

class EE_API UIRichText : public UIHTMLWidget {
  public:
	enum class IntrinsicMode { None, Min, Max };

	enum class WhiteSpaceCollapse {
		Collapse,
		Preserve,
		PreserveBreaks,
		PreserveSpaces,
		BreakSpaces,
		Discard
	};

	static WhiteSpaceCollapse toWhiteSpaceCollapse( std::string_view val );

	static std::string fromWhiteSpaceCollapse( WhiteSpaceCollapse val );

	static std::string fromWhiteSpace( WhiteSpaceCollapse collapse, bool lineWrap );

	static String collapseInternalWhitespace( const String& s );

	static void rebuildRichText( UILayout* container, RichText& richText,
								 IntrinsicMode mode = IntrinsicMode::None );

	/** Whether the nearest inline formatting owner is assigning this child's fragment bounds. */
	static bool isAssigningInlineFragments( const UIWidget* child );

	/** Resolves the wrapping constraint independently of constructing the inline content stream. */
	static Float getLayoutMaxWidth( UILayout* container, IntrinsicMode mode = IntrinsicMode::None );

	static void setUseCodeEditorForPreCodeBlocks( bool enabled );

	static bool getUseCodeEditorForPreCodeBlocks();

	static UIRichText* New();

	static UIRichText* NewWithTag( const std::string& tag );

	static UIRichText* NewParagraph() { return UIRichText::NewWithTag( "p" ); };

	static UIRichText* NewH1() { return UIRichText::NewWithTag( "h1" ); };

	static UIRichText* NewH2() { return UIRichText::NewWithTag( "h2" ); };

	static UIRichText* NewH3() { return UIRichText::NewWithTag( "h3" ); };

	static UIRichText* NewH4() { return UIRichText::NewWithTag( "h4" ); };

	static UIRichText* NewH5() { return UIRichText::NewWithTag( "h5" ); };

	static UIRichText* NewH6() { return UIRichText::NewWithTag( "h6" ); };

	static UIRichText* NewBr();

	static UIRichText* NewHr();

	static UIRichText* NewHtml();

	static UIRichText* NewBody();

	static UIRichText* NewDiv() { return UIRichText::NewWithTag( "div" ); };

	static UIRichText* NewPre() { return UIRichText::NewWithTag( "pre" ); };

	static UIRichText* NewBlockquote() { return UIRichText::NewWithTag( "blockquote" ); };

	virtual ~UIRichText();

	virtual Uint32 getType() const { return UI_TYPE_RICHTEXT; }

	virtual bool isType( const Uint32& type ) const {
		return UIRichText::getType() == type || UIHTMLWidget::isType( type );
	}

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UIRichText ); }

	virtual void draw();

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual Float getMinIntrinsicWidth() const;

	virtual Float getMaxIntrinsicWidth() const;

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual bool getPropertyValue( const PropertyDefinition* propertyDef,
								   const Uint32& propertyIndex, CSS::PropertyValue& value ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	const Graphics::RichText& getRichText();

	const Graphics::RichText& getRichText() const;

	Graphics::Font* getFont() const;

	UIRichText* setFont( Graphics::Font* font );

	Uint32 getFontSize() const;

	UIRichText* setFontSize( const Uint32& characterSize );

	const Uint32& getFontStyle() const;

	Uint32 getTextDecoration() const;

	UIRichText* setTextDecoration( const Uint32& textDecoration );

	UIRichText* setFontStyle( const Uint32& fontStyle );

	FontWeight getFontWeight() const;

	UIRichText* setFontWeight( const FontWeight& weight );

	const Color& getFontColor() const;

	UIRichText* setFontColor( const Color& color );

	const Color& getFontBackgroundColor() const;

	UIRichText* setFontBackgroundColor( const Color& color );

	const Color& getFontShadowColor() const;

	UIRichText* setFontShadowColor( const Color& color );

	const Vector2f& getFontShadowOffset() const;

	UIRichText* setFontShadowOffset( const Vector2f& offset );

	const Float& getOutlineThickness() const;

	UIRichText* setOutlineThickness( const Float& outlineThickness );

	const Color& getOutlineColor() const;

	UIRichText* setOutlineColor( const Color& outlineColor );

	Uint32 getTextAlign() const;

	UIRichText* setTextAlign( const Uint32& align );

	/** Sets the paragraph alignment. Start and End follow the widget direction. */
	virtual UIWidget* setTextAlignment( UIHorizontalAlignment alignment );

	virtual UIHorizontalAlignment getTextAlignment() const;

	WhiteSpaceCollapse getWhiteSpaceCollapse() const;

	void setWhiteSpaceCollapse( WhiteSpaceCollapse collapse );

	bool getLineWrap() const;

	void setLineWrap( bool lineWrap );

	void applyWhiteSpace( std::string_view val );

	Float getLineHeightPx() const;

	UIRichText* setLineHeightEq( const std::string& eq );

	Float getTextIndentPx() const;

	UIRichText* setTextIndentEq( const std::string& eq );

	Uint32 getTabSize() const;

	UIRichText* setTabSize( Uint32 tabSize );

	bool isTextSelectionEnabled() const;

	bool isTextSelectionOwner() const;

	Int64 getTextCharacterCount() const;

	Int64 findTextCharacterFromWorldPosition( const Vector2f& worldPos ) const;

	void setTextSelectionEnabled( bool active );

	const TextTransform::Value& getTextTransform() const;

	void setTextTransform( const TextTransform::Value& textTransform );

	const Color& getSelectionBackColor() const;

	void setSelectionBackColor( const Color& color );

	const Color& getSelectionColor() const;

	void setSelectionColor( const Color& color );

	std::pair<Int64, Int64> getTextSelectionRange() const;

	void setTextSelectionRange( TextSelectionRange range );

	void setTextSelectionExclusions( SmallVector<TextSelectionRange, 4> exclusions );

	String getSelectionString() const;

	virtual RichText* getRichTextPtr() { return &mRichText; }

	void setTextHintsOverride( Uint32 value, Uint32 mask = TextHints::OpenTypeFeatures );

	void clearTextHintsOverride();

	Uint32 getTextHints() const;

	virtual void onTextHintsChanged();

  protected:
	virtual void onPixelDensityChange( Float oldDensity, Float newDensity );

	friend class UITextSelectionController;

	virtual void updateLogicalDirectionState();

	virtual void onDirectionChanged();

	void applyTextAlign( Uint32 align );

	void setInternalFontSize( Uint32 characterSize );

	// Registered only while this owner is cached by a document selection controller. The
	// destructor uses it before mRichText is destroyed, unlike UIWidget::OnClose.
	UITextSelectionController* mDocumentSelectionController{ nullptr };
	RichText mRichText;
	FontSizeSource mFontSizeSource;
	Int64 mSelCurInit{ 0 };
	Int64 mSelCurEnd{ 0 };
	std::string mLineHeightEq;
	std::string mTextIndentEq;
	mutable Float mLineHeightPxCache{ 0 };
	mutable Float mTextIndentPxCache{ 0 };
	Uint32 mTabSize{ 8 };
	Uint32 mTextHintsOverride{ 0 };
	Uint32 mTextHintsOverrideMask{ 0 };
	WhiteSpaceCollapse mWhiteSpaceCollapse{ WhiteSpaceCollapse::Collapse };
	TextTransform::Value mTextTransform{ TextTransform::None };

	LayoutInvalidationFlags mDeferredLayoutReasons{ 0 };
	bool mSelecting : 1 { false };
	bool mLineWrap : 1 { true };
	mutable bool mLineHeightPxDirty : 1 { true };
	mutable bool mTextIndentPxDirty : 1 { true };

	explicit UIRichText( const std::string& tag = "richtext" );

	virtual Uint32 onMessage( const NodeMessage* Msg );
	virtual Uint32 onMouseDown( const Vector2i& position, const Uint32& flags );
	virtual Uint32 onMouseUp( const Vector2i& position, const Uint32& flags );
	virtual Uint32 onMouseDoubleClick( const Vector2i& position, const Uint32& flags );
	virtual Uint32 onFocusLoss();

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual void onSizeChange();
	virtual void onPaddingChange();
	virtual void onChildCountChange( Node* child, const bool& removed );
	virtual void onFontChanged();
	virtual void onFontStyleChanged();
	virtual void onSelectionChange();
	virtual void onLayoutUpdate();

	void selCurInit( const Int64& init );
	void selCurEnd( const Int64& end );
	Int64 selCurInit() const { return mSelCurInit; }
	Int64 selCurEnd() const { return mSelCurEnd; }

	void rebuildRichText( RichText& richText, IntrinsicMode mode = IntrinsicMode::None );
	void updateDefaultSpansStyle();

	/** Applies a change to the text style that changes how the text is painted, not its size. */
	void onTextPaintChanged();
};

class EE_API UIHTMLHtml : public UIRichText {
  public:
	static UIHTMLHtml* New( const std::string& tag );
	virtual Uint32 getType() const;
	bool isType( const Uint32& type ) const;
	bool applyProperty( const StyleSheetProperty& attribute );

  protected:
	UIHTMLHtml( const std::string& tag = "html" );
};

class EE_API UIHTMLBody : public UIRichText {
  public:
	static UIHTMLBody* New( const std::string& tag );
	virtual Uint32 getType() const;
	bool isType( const Uint32& type ) const;
	bool applyProperty( const StyleSheetProperty& attribute );
	virtual void updateLayout();
	void setDocumentViewportMinHeight( const Float& height );

  protected:
	bool mPropagatedBackground{ false };
	StyleSheetLength mMinHeightLocal;
	bool mSettingBodyHeight{ false };
	Float mDocumentViewportMinHeight{ 0 };
	Float mDocumentContentMinHeight{ 0 };

	UIHTMLBody( const std::string& tag = "body" );

	Float getLocalMinHeight() const;
	bool setDocumentContentMinHeight( const Float& height );
	bool updateDocumentMinHeight();
	bool updateDocumentContentMinHeightFromChildren();
	virtual Uint32 onMessage( const NodeMessage* Msg );
};

class EE_API UIHTMLHead : public UIWidget {
  public:
	static UIHTMLHead* New();
	virtual Uint32 getType() const;
	bool isType( const Uint32& type ) const;

  protected:
	UIHTMLHead();
};

class EE_API UILineBreak : public UIRichText {
  public:
	static UILineBreak* New( const std::string& tag );

	virtual Uint32 getType() const;

	bool isType( const Uint32& type ) const;

  protected:
	UILineBreak( const std::string& tag = "br" );
};

}} // namespace EE::UI

#endif
