#ifndef EE_UI_UISIMPLEBUTTON_HPP
#define EE_UI_UISIMPLEBUTTON_HPP

#include <eepp/ui/uitextview.hpp>

namespace EE { namespace UI {

/**
 * A button that only has a text. It's a single widget, so it's cheaper to create, style and lay out
 * than UIPushButton, which keeps its text and icon in inner widgets. Use it where many buttons are
 * needed, and UIPushButton when the button needs an icon or an extra widget.
 */
class EE_API UISimpleButton : public UITextView {
  public:
	static UISimpleButton* New();

	static UISimpleButton* NewWithTag( const std::string& tag );

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UISimpleButton ); }

	virtual void setTheme( UITheme* theme );

  protected:
	UISimpleButton();

	explicit UISimpleButton( const std::string& tag );

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual Uint32 onKeyUp( const KeyEvent& event );

	virtual Uint32 onFocusLoss();
};

}} // namespace EE::UI

#endif
