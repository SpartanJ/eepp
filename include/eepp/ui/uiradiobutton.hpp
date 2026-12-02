#ifndef EE_UICUIRADIOBUTTON_H
#define EE_UICUIRADIOBUTTON_H

#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uitextview.hpp>

namespace EE { namespace UI {

class EE_API UIRadioButton : public UITextView {
  public:
	static UIRadioButton* New();

	virtual ~UIRadioButton();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	const bool& isActive() const;

	void setActive( const bool& active );

	UIWidget* getActiveButton() const;

	UIWidget* getInactiveButton() const;

	Int32 getTextSeparation() const;

	void setTextSeparation( const Int32& textSeparation );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	/** The button, plus the text separation and the text when there is text, as wrap_content
	 *  sizes the radio button. */
	virtual Float getMinIntrinsicWidth() const;

	virtual Float getMaxIntrinsicWidth() const;

	/** The taller of the indicator and the text, as wrap_content sizes the radio button. */
	Float getIntrinsicHeight() const;

  protected:
	UIWidget* mActiveButton;
	UIWidget* mInactiveButton;
	bool mActive;
	Uint32 mLastTick{ 0 };
	Int32 mTextSeparation;

	UIRadioButton();

	virtual void onSizeChange();

	virtual void onBeforePixelDensityReflow( UIDensityReflow& reflow );

	void switchState();

	void autoActivate();

	bool checkActives();

	virtual void onAlphaChange();

	virtual Uint32 onKeyDown( const KeyEvent& Event );

	virtual Uint32 onMessage( const NodeMessage* Msg );

	virtual void onAutoSize();

	virtual void onThemeLoaded();

	virtual void onPaddingChange();

	virtual void onDirectionChanged();

	virtual void alignFix();
};

}} // namespace EE::UI

#endif
