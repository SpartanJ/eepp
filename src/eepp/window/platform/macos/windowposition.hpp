#ifndef EE_WINDOW_PLATFORM_MACOS_WINDOWPOSITION_HPP
#define EE_WINDOW_PLATFORM_MACOS_WINDOWPOSITION_HPP

namespace EE::Window::Private {

class WindowPosition {
  public:
	/** Keep Cocoa from clamping borderless windows to the screen's usable top edge. */
	static void allowOffscreen( void* window );
};

} // namespace EE::Window::Private

#endif
