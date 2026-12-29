#ifndef EE_UICUITOOLTIP_HPP
#define EE_UICUITOOLTIP_HPP

#include <eepp/graphics/texttransform.hpp>
#include <eepp/scene/eventconnection.hpp>
#include <eepp/ui/uifontstyleconfig.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <optional>

namespace EE { namespace Graphics {
class Text;
class Font;
}} // namespace EE::Graphics

namespace EE { namespace UI {

class EE_API UITooltip : public UIWidget {
  public:
	static UITooltip* New();

	static Vector2f getTooltipPosition( UIWidget* toolip, const Vector2f& requestedPosition );

	virtual ~UITooltip();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	/** Shows the tooltip, if it has a text or a content. An exclusive tooltip hides the other
	 * exclusive tooltips of its scene. */
	void show();

	/** Shows the tooltip next to a position of the pointer. It stays next to it when its content
	 * changes its size. */
	void showAt( const Vector2f& position );

	void hide();

	/** Whether only one of them can be open in a scene, as is the default. Otherwise the tooltip
	 * does not hide the others, and they do not hide it. */
	bool isExclusive() const;

	void setExclusive( bool exclusive );

	/** Whether the pointer can enter the tooltip, for a content with links, buttons or text to
	 * select. It stays in place while the pointer moves over its widget, and hides a moment after
	 * the pointer left both. Off by default: the tooltip and its content receive no input. */
	bool isInteractive() const;

	void setInteractive( bool interactive );

	/** Hides the tooltip because the pointer left its widget. An interactive one waits first, and
	 * stays if the pointer went into it. */
	void hideOnMouseLeave();

	/** Shows a widget instead of the text: a UIRichText, an image, a layout. The tooltip owns it,
	 * takes its size, and closes the previous one. Null shows the text again.
	 *
	 * The content receives input only if the tooltip is interactive. A size relative to its parent
	 * has no meaning, since the tooltip follows the size of the content.
	 * @param closeOnHide Close the content when the tooltip hides. */
	void setContent( UIWidget* content, bool closeOnHide = false );

	UIWidget* getContent() const;

	virtual void draw();

	Graphics::Font* getFont() const;

	void setFont( Graphics::Font* font );

	virtual const String& getText();

	virtual void setText( const String& text );

	const Color& getFontColor() const;

	void setFontColor( const Color& color );

	const Color& getFontShadowColor() const;

	void setFontShadowColor( const Color& color );

	virtual void onTextChanged();

	virtual void onFontChanged();

	const Text* getTextCache() const;

	Text* getTextCache();

	Float getTextWidth();

	Float getTextHeight();

	Uint32 getNumLines();

	Vector2f getAlignOffset();

	UINode* getTooltipOf() const;

	/** Sets the widget that the tooltip describes: it hides when that widget goes out of view. A
	 * widget can have more tooltips than its own (UIWidget::createTooltip()). Whoever creates one
	 * shows and closes it; when the widget is destroyed it only hides. */
	void setTooltipOf( UINode* tooltipOf );

	const UIFontStyleConfig& getFontStyleConfig() const;

	void setFontStyleConfig( const UIFontStyleConfig& styleConfig );

	Uint32 getCharacterSize() const;

	UITooltip* setFontSize( const Uint32& characterSize );

	UITooltip* setFontStyle( const Uint32& fontStyle );

	const Uint32& getFontStyle() const;

	FontWeight getFontWeight() const;

	UITooltip* setFontWeight( const FontWeight& weight );

	Uint32 getTextDecoration() const;

	UITooltip* setTextDecoration( const Uint32& textDecoration );

	const Float& getOutlineThickness() const;

	UITooltip* setOutlineThickness( const Float& outlineThickness );

	const Color& getOutlineColor() const;

	UITooltip* setOutlineColor( const Color& outlineColor );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	const String& getStringBuffer() const;

	void setStringBuffer( const String& stringBuffer );

	void resetTextToStringBuffer();

	bool dontAutoHideOnMouseMove() const;

	void setDontAutoHideOnMouseMove( bool dontAutoHideOnMouseMove );

	const TextTransform::Value& getTextTransform() const;

	void setTextTransform( const TextTransform::Value& textTransform );

	Vector2f getTooltipPosition( const Vector2f& requestedPosition );

	bool getUsingCustomStyling() const;

	void setUsingCustomStyling( bool usingCustomStyling );

	void setFontShadowOffset( const Vector2f& offset );

	const Vector2f& getFontShadowOffset() const;

	void notifyTextChangedFromTextCache();

	virtual void wrapText( const Uint32& maxWidth );

	void setWordWrap( bool set );

	bool isWordWrap() const;

	void setTextHintsOverride( Uint32 value, Uint32 mask = TextHints::OpenTypeFeatures );

	void clearTextHintsOverride();

	Uint32 getTextHints() const;

	virtual void onTextHintsChanged();

  protected:
	Text* mTextCache{ nullptr };
	UIFontStyleConfig mStyleConfig;
	Vector2f mAlignOffset;
	Time mTooltipTime;
	UINode* mTooltipOf{ nullptr };
	UIWidget* mContent{ nullptr };
	std::optional<Vector2f> mShownAt;
	String mStringBuffer;
	TextTransform::Value mTextTransform{ TextTransform::None };
	bool mDontAutoHideOnMouseMove{ false };
	bool mUsingCustomStyling{ false };
	bool mExclusive{ true };
	bool mHiding{ false };
	bool mCloseContentOnHide{ false };
	bool mInteractive{ false };
	EventConnection mTooltipOfClosed;
	Uint32 mTextHintsOverride{ 0 };
	Uint32 mTextHintsOverrideMask{ 0 };

	UITooltip();

	virtual void onAlignChange();

	virtual void onDirectionChanged();

	virtual void onAlphaChange();

	virtual void onSizeChange();

	virtual void onVisibilityChange();

	virtual Uint32 onMouseLeave( const Vector2i& position, const Uint32& flags );

	virtual void onChildCountChange( Node* child, const bool& removed );

	virtual void onAutoSize();

	virtual void autoAlign();

	virtual void autoPadding();

	virtual void autoWrap();

	void transformText();

	bool hasSomethingToShow() const;

	bool isTooltipOwnedByItsWidget() const;

	void onContentSizeChange();
};

}} // namespace EE::UI

#endif
