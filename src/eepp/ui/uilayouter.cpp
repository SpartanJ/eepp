#include <eepp/ui/flexlayouter.hpp>
#include <eepp/ui/uilayout.hpp>
#include <eepp/ui/uilayouter.hpp>

namespace EE { namespace UI {

void UILayouter::setMatchParentIfNeededVerticalGrowth() {
	mContainer->asType<UILayout>()->setMatchParentIfNeededVerticalGrowth();
}

SizePolicy UILayouter::getUsedSizePolicy( SizeAxis axis ) const {
	if ( FlexLayouter::assignsSize( mContainer, axis ) )
		return SizePolicy::Fixed;
	return axis == AxisWidth ? mContainer->getLayoutWidthPolicy()
							 : mContainer->getLayoutHeightPolicy();
}

}} // namespace EE::UI
