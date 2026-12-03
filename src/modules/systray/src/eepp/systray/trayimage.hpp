#ifndef EE_SYSTRAY_TRAYIMAGE_HPP
#define EE_SYSTRAY_TRAYIMAGE_HPP

#include "traysnapshot.hpp"

namespace EE::System::SystemTray::Private {

/** Icon pixel conversions shared by the native backends. */
class TrayImage {
  public:
	/** The icon's closest image resampled to exactly width x height: aspect ratio preserved,
	 * centered on transparent pixels. Empty when the icon has no images. */
	static ImageData fit( const IconSnapshot& icon, Uint32 width, Uint32 height );
};

} // namespace EE::System::SystemTray::Private

#endif
