#include <eepp/ui/uitoggleswitch.hpp>

namespace EE { namespace UI {

UIToggleSwitch* UIToggleSwitch::New() {
	return eeNew( UIToggleSwitch, () );
}

UIToggleSwitch::UIToggleSwitch() : UICheckBox( "toggleswitch" ) {}

}} // namespace EE::UI
