#ifndef EE_UI_UISIZEAXIS_HPP
#define EE_UI_UISIZEAXIS_HPP

#include <eepp/ui/uinode.hpp>

namespace EE { namespace UI {

/** Internal: lets a layout or an owner resize one axis of a node, as setSize() or
 * setPixelsSize() does, constrained and telling its children, while the other axis keeps its
 * size and its unit. Passing the other axis back to a two-axis setter would set its unit too. */
class EE_API UISizeAxis {
  public:
	static void setWidth( UINode* node, Float width ) { node->resizeWidth( width ); }

	static void setHeight( UINode* node, Float height ) { node->resizeHeight( height ); }

	static void setPixelsWidth( UINode* node, Float width ) { node->resizePixelsWidth( width ); }

	static void setPixelsHeight( UINode* node, Float height ) {
		node->resizePixelsHeight( height );
	}
};

}} // namespace EE::UI

#endif
