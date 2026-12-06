#ifndef EE_WINDOWCBACKEND_HPP
#define EE_WINDOWCBACKEND_HPP

#include <eepp/config.hpp>

namespace EE { namespace Window { namespace Backend {

class EE_API WindowBackendLibrary {
  public:
	inline WindowBackendLibrary() {}

	inline virtual ~WindowBackendLibrary() {}

	/** Tries native video for a fallback candidate and reports whether offscreen is an option. */
	virtual bool canUseOffscreenFallback() { return false; }

	virtual bool initOffscreenVideo() { return false; }

	/** Queues an event that ends the event loop's current wait. Called from any thread, while
	 * the backend is registered with Input (Engine unregisters it before destroying it).
	 * @return Whether an event was queued. */
	virtual bool wakeUpEventLoop() { return false; }
};

}}} // namespace EE::Window::Backend

#endif
