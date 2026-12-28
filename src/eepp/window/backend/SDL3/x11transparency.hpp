#ifndef EE_WINDOW_SDL3_X11TRANSPARENCY_HPP
#define EE_WINDOW_SDL3_X11TRANSPARENCY_HPP

struct SDL_Window;

namespace EE { namespace Window { namespace Backend { namespace SDL3 {

class X11Transparency {
  public:
	X11Transparency() = delete;

	/** Verify the X11 visual where possible and discourage compositor bypass for this window. */
	static bool configure( SDL_Window* window );
};

}}}} // namespace EE::Window::Backend::SDL3

#endif
