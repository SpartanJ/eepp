#ifndef EE_UI_UITOGGLESWITCH_HPP
#define EE_UI_UITOGGLESWITCH_HPP

#include <eepp/ui/uicheckbox.hpp>

namespace EE { namespace UI {

/** A check box that themes draw as a switch, through its own `toggleswitch` tag and its
 * `toggleswitch::active` and `toggleswitch::inactive` parts. */
class EE_API UIToggleSwitch : public UICheckBox {
  public:
	static UIToggleSwitch* New();

  protected:
	UIToggleSwitch();
};

}} // namespace EE::UI

#endif
