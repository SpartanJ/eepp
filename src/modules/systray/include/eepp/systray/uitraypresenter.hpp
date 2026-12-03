#ifndef EE_SYSTRAY_UITRAYPRESENTER_HPP
#define EE_SYSTRAY_UITRAYPRESENTER_HPP

#include <eepp/systray/trayicon.hpp>
#include <eepp/systray/trayloop.hpp>

namespace EE::UI {

class UIApplication;

} // namespace EE::UI

namespace EE::System::SystemTray {

/** Presents a TrayIcon's menu and tooltip with eepp widgets, for tray backends that draw
 * neither (XEmbed). Other backends keep their native menus and tooltips.
 *
 * Each menu level, and the tooltip, shows in a borderless utility window owned by the
 * UIApplication. The windows are created the first time they are needed and reused afterwards,
 * hidden while unused. The menu supports the mouse and the keyboard, and closes on a selection,
 * Escape, or when another application takes the focus. The tooltip appears after the pointer
 * rests on the icon and never takes the focus.
 *
 *     UITrayPresenter::install( *tray, app );
 *
 * The UIApplication must outlive the icon.
 */
class EE_SYSTRAY_API UITrayPresenter {
  public:
	static void install( TrayIcon& icon, UI::UIApplication& app );

	/** For applications without a UIApplication, running a TrayLoop. The presenter creates
	 * its own UIApplication, with a hidden primary window, only when it first has something to
	 * draw, and runs it inside the loop from then on. Until then nothing initializes graphics.
	 * The loop must be the icon's executor. */
	static void install( TrayIcon& icon, TrayLoop& loop );
};

} // namespace EE::System::SystemTray

#endif
