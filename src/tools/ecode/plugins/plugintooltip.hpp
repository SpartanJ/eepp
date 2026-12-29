#ifndef ECODE_PLUGINTOOLTIP_HPP
#define ECODE_PLUGINTOOLTIP_HPP

#include <eepp/scene/eventconnection.hpp>
#include <eepp/ui/uitooltip.hpp>

namespace EE::UI {
class UICodeEditor;
} // namespace EE::UI

using namespace EE;
using namespace EE::Scene;
using namespace EE::UI;

namespace ecode {

/** The tooltip that a plugin shows over the code editors. Each plugin has its own, so it does not
 * have to restore what it changes in it. The scene only keeps one of them open. */
class PluginTooltip {
  public:
	/** @return The tooltip, set to describe the editor. It is created the first time. */
	UITooltip* get( UICodeEditor* editor );

	/** Uses the background of the color scheme of the editor, for a text with its highlighting.
	 * Call it before setting the text. */
	void useEditorColors( UICodeEditor* editor );

	void showAt( const Vector2f& position );

	void hide();

	/** Hides the tooltip if the editor has it. */
	void hide( const UICodeEditor* editor );

	/** @return Whether the editor has the tooltip and it is open, and not fading out. */
	bool isShowing( const UICodeEditor* editor ) const;

	/** Destroys the tooltip, before its plugin goes. */
	void close();

  protected:
	UITooltip* mTooltip{ nullptr };
	EventConnection mClosed;
	bool mShowing{ false };
};

} // namespace ecode

#endif // ECODE_PLUGINTOOLTIP_HPP
