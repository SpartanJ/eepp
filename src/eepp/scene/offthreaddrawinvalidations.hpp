#ifndef EE_SCENE_OFFTHREADDRAWINVALIDATIONS_HPP
#define EE_SCENE_OFFTHREADDRAWINVALIDATIONS_HPP

#include <eepp/config.hpp>

namespace EE { namespace Scene {

class Node;

namespace Private {

/** Internal: draw invalidations requested from other threads (Node::invalidateDraw()). Workers
 * only add a node to a process-wide set, so they read no node state that the main thread may be
 * changing (its scene, its invalidator); the main thread applies them, and a node in no scene
 * ignores it. A destroyed node removes itself. */
class EE_API OffThreadDrawInvalidations {
  public:
	/** Records @p node and wakes the loop. Any thread. */
	static void request( Node* node );

	/** Forgets @p node (node destructor), also from a batch apply() is running. Any thread: off
	 * the main thread it waits while apply() invalidates @p node itself. */
	static void forget( Node* node );

	/** Applies every request: each node invalidates on the main thread. Main thread. */
	static void apply();

	/** @return Whether requests are waiting for apply(). Any thread. */
	static bool isAnyPending();

	/** Drops every request and releases the storage (Engine shutdown, after the scenes are
	 * destroyed). Main thread. */
	static void clear();
};

} // namespace Private

}} // namespace EE::Scene

#endif
