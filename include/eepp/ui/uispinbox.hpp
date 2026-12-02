#ifndef EE_UICUISPINBOX_HPP
#define EE_UICUISPINBOX_HPP

#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uitextinput.hpp>

namespace EE { namespace UI {

class EE_API UISpinBox : public UIWidget {
  public:
	static UISpinBox* New();

	virtual ~UISpinBox();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	virtual void setPadding( const Rectf& padding );

	const Rectf& getPadding() const;

	virtual void setClickStep( const double& step );

	const double& getClickStep() const;

	virtual Uint32 onMessage( const NodeMessage* Msg );

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual Uint32 onMouseWheel( const Vector2f& offset, bool flipped );

	void addValue( const double& value );

	virtual UISpinBox* setMinValue( const double& minVal );

	const double& getMinValue() const;

	virtual UISpinBox* setMaxValue( const double& maxVal );

	const double& getMaxValue() const;

	virtual UISpinBox* setValue( const double& val );

	const double& getValue() const;

	UINode* getButtonPushUp() const;

	UINode* getButtonPushDown() const;

	UITextInput* getTextInput() const;

	/** The value text and its padding plus the step buttons, as wrap_content sizes the spin
	 *  box. */
	virtual Float getMinIntrinsicWidth() const;

	virtual Float getMaxIntrinsicWidth() const;

	UISpinBox* allowFloatingPoint( bool allow );

	bool dotsInNumbersAllowed();

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

  protected:
	UITextInput* mInput{ nullptr };
	UIWidget* mPushUp{ nullptr };
	UIWidget* mPushDown{ nullptr };
	double mMinValue;
	double mMaxValue;
	double mValue;
	double mClickStep;
	bool mModifyingVal;
	Uint32 mCommitOnEnterCb{ 0 };
	Uint32 mCommitOnFocusLossCb{ 0 };

	UISpinBox();

	void adjustChildren();

	virtual void onAutoSize();

	virtual void onSizeChange();

	virtual void onPositionChange();

	virtual void onAlphaChange();

	virtual void onPaddingChange();

	virtual void onBufferChange( const Event* event );

	/** Clamps the typed value and rewrites the text (on enter and on focus loss). */
	void commitText();
};

}} // namespace EE::UI

#endif
