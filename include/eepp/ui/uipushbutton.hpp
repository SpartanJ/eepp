#ifndef EE_UICUIPUSHBUTTON_HPP
#define EE_UICUIPUSHBUTTON_HPP

#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uiwidget.hpp>

#include <array>
#include <optional>

namespace EE { namespace UI {

enum class InnerWidgetOrientation : Uint8 {
	WidgetIconTextBox,
	WidgetTextBoxIcon,
	IconTextBoxWidget,
	IconWidgetTextBox,
	TextBoxIconWidget,
	TextBoxWidgetIcon,
};

class EE_API UIPushButton : public UIWidget {
  public:
	static InnerWidgetOrientation innerWidgetOrientationFromString( std::string iwo );

	static std::string innerWidgetOrientationToString( const InnerWidgetOrientation& orientation );

	static UIPushButton* New();

	static UIPushButton* NewWithTag( const std::string& tag );

	static UIPushButton*
	NewWithOpt( const std::string& tag,
				const std::function<UITextView*( UIPushButton* )>& newTextViewCb );

	virtual ~UIPushButton();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UIPushButton ); }

	virtual void setTheme( UITheme* Theme );

	virtual UIPushButton* setIcon( DrawablePtr icon );

	virtual UIImage* getIcon();

	bool hasIcon() const;

	virtual UIPushButton* setText( const String& text );

	virtual const String& getText() const;

	UITextView* getTextView() const;

	void setIconMinimumSize( const Sizei& minIconSize );

	const Sizei& getIconMinimumSize() const;

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual bool getPropertyValue( const PropertyDefinition* propertyDef,
								   const Uint32& propertyIndex, CSS::PropertyValue& value ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	UIWidget* setTextAlign( const Uint32& align );

	virtual Sizef getContentSize() const;

	const InnerWidgetOrientation& getInnerWidgetOrientation() const;

	void setInnerWidgetOrientation( const InnerWidgetOrientation& innerWidgetOrientation );

	virtual UIWidget* getExtraInnerWidget() const;

	UIWidget* getFirstInnerItem() const;

	virtual Sizef updateLayout();

	bool isTextAsFallback() const;

	UIPushButton* setTextAsFallback( bool textAsFallback );

	bool dontAutoHideEmptyTextBox() const;

	UIPushButton* setDontAutoHideEmptyTextBox( bool dontAutoHideEmptyTextBox );

	bool expandTextView() const;

	UIPushButton* setExpandTextView( bool expand );

	virtual void loadFromXmlNode( const pugi::xml_node& node );

  protected:
	UIImage* mIcon;
	UITextView* mTextBox;
	Sizei mIconMinSize;
	// From the icon-size property; 0 sizes a named icon to the content height. The icon's name
	// and current size are kept by mIcon (UIImage::setIconSource()).
	Float mFixedIconSizeDp{ 0 };
	InnerWidgetOrientation mInnerWidgetOrientation{ InnerWidgetOrientation::IconTextBoxWidget };
	bool mTextAsFallback : 1 { false };
	bool mPaddingChanged : 1 { false };
	bool mDontAutoHideEmptyTextBox : 1 { false };
	bool mExpandTextView : 1 { false };

	UIPushButton();

	explicit UIPushButton( const std::string& tag );

	explicit UIPushButton( const std::string& tag,
						   const std::function<UITextView*( UIPushButton* )>& cb );

	virtual Rectf calculatePadding() const;

	virtual void onSizeChange();

	virtual void onPixelDensityChange( Float oldDensity, Float newDensity );

	virtual void onAlphaChange();

	virtual void onStateChange();

	virtual void onAlignChange();

	virtual void onThemeLoaded();

	virtual void onAutoSize();

	virtual void onAttributesTransactionEnd();

	virtual void onPaddingChange();

	virtual void onLayoutUpdate();

	virtual Uint32 onKeyDown( const KeyEvent& Event );

	virtual Uint32 onKeyUp( const KeyEvent& Event );

	virtual Uint32 onFocusLoss();

	void updateTextBox();

	/** Inner margins provide spacing only when another inner widget is visible. */
	const Rectf& getInnerWidgetPixelsMargin( const UIWidget* widget ) const;

	Vector2f packLayout( const std::array<UIWidget*, 3>& widgets, const Rectf& padding );

	Vector2f calcLayoutSize( const std::array<UIWidget*, 3>& widgets, const Rectf& padding ) const;

	std::array<UIWidget*, 3> inlineOrder( const std::array<UIWidget*, 3>& widgets ) const;

	virtual void onDirectionChanged();

	bool mustBeVisible() const;

	void updateIconFromName( bool force = false );

  private:
	std::optional<Color> mDeferredIconTint;
};

}} // namespace EE::UI

#endif
