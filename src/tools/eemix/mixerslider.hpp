#ifndef EEMIX_MIXERSLIDER_HPP
#define EEMIX_MIXERSLIDER_HPP

#include <eepp/scene/nodemessage.hpp>
#include <eepp/ui/uislider.hpp>

namespace EEMix {

class MixerSlider : public EE::UI::UISlider {
  public:
	static MixerSlider* New() { return eeNew( MixerSlider, () ); }

  protected:
	MixerSlider() : UISlider( "slider", EE::UI::UIOrientation::Horizontal ) {}

	EE::Uint32 onMessage( const EE::Scene::NodeMessage* message ) override {
		using namespace EE::Scene;
		using namespace EE::Window;
		const auto flags = message->getFlags();
		if ( message->getMsg() == NodeMessage::MouseUp && ( flags & EE_BUTTONS_WUWD ) ) {
			// UISlider treats the wheel as a scrolling control. Here, up raises the value.
			const auto wheel = ( ( flags & EE_BUTTON_WUMASK ) ? EE_BUTTON_WDMASK : 0u ) |
							   ( ( flags & EE_BUTTON_WDMASK ) ? EE_BUTTON_WUMASK : 0u );
			const NodeMessage adjusted( message->getSender(), NodeMessage::MouseUp,
										( flags & ~EE_BUTTONS_WUWD ) | wheel );
			return UISlider::onMessage( &adjusted );
		}
		return UISlider::onMessage( message );
	}
};

} // namespace EEMix

#endif
