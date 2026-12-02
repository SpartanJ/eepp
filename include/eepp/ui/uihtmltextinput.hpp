#ifndef EE_UI_HTMLTEXTINPUT_HPP
#define EE_UI_HTMLTEXTINPUT_HPP

#include <eepp/ui/uitextinput.hpp>

namespace EE { namespace UI {

class EE_API UIHTMLTextInput : public UITextInput {
  public:
	static UIHTMLTextInput* New();

	UIHTMLTextInput();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	virtual Float getMinIntrinsicWidth() const;

	virtual Float getMaxIntrinsicWidth() const;

	virtual void onAutoSize();

	Float getIntrinsicContentHeight() const;

	Float getTextBaseline() const;

	Uint32 getHtmlSize() const;

	void setHtmlSize( Uint32 size );

	/** Width, in characters, of a text input without a size attribute. */
	static constexpr Uint32 DefaultHtmlSize = 20;

  protected:
	UIHTMLTextInput( const std::string& tag );

	Uint32 mHtmlSize{ DefaultHtmlSize };
	bool mPacking{ false };
};

}} // namespace EE::UI

#endif
