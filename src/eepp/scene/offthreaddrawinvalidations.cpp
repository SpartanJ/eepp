#include <atomic>
#include <condition_variable>
#include <eepp/core/containers.hpp>
#include <eepp/scene/node.hpp>
#include <eepp/scene/offthreaddrawinvalidations.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <mutex>

namespace EE { namespace Scene { namespace Private {

namespace {

// A node can be queued by any thread and destroyed by any thread that owns it (UI built on a
// worker, in no scene, is queued too): forget() removes it from both sets, and a worker destroying
// the node apply() is invalidating waits for that one call. Sets, sApplyingNode and the flags
// below change under sMutex.
std::mutex sMutex;
std::condition_variable sApplied;
UnorderedSet<Node*> sQueued;
/** The batch apply() is running: forget() removes from it too, since an invalidation can run
 * code (a Node::invalidate() override) that destroys a queued node. */
UnorderedSet<Node*> sApplying;
Node* sApplyingNode{ nullptr };
/** Whether sQueued has nodes: apply()'s and isAnyPending()'s lock-free check. */
std::atomic<bool> sPending{ false };
/** Whether any node is in sQueued, in sApplying or being invalidated: forget()'s lock-free check.
 * Computed from the sets under sMutex, so it cannot read false while a node is in either set, the
 * hand-off from sQueued to sApplying included. */
std::atomic<bool> sTracked{ false };
/** apply() is running (main thread only). */
bool sApplyRunning{ false };

/** Under sMutex. */
void updateFlags() {
	sPending.store( !sQueued.empty(), std::memory_order_release );
	sTracked.store( !sQueued.empty() || !sApplying.empty() || sApplyingNode != nullptr,
					std::memory_order_release );
}

} // namespace

void OffThreadDrawInvalidations::request( Node* node ) {
	bool first;
	{
		std::lock_guard<std::mutex> lock( sMutex );
		first = sQueued.insert( node ).second;
		updateFlags();
	}
	if ( first )
		Window::Input::tryWakeUpEventLoop();
}

void OffThreadDrawInvalidations::forget( Node* node ) {
	// Every Node destructor calls this: nothing tracked, nothing to lock.
	if ( !sTracked.load( std::memory_order_acquire ) )
		return;
	std::unique_lock<std::mutex> lock( sMutex );
	sQueued.erase( node );
	sApplying.erase( node );
	updateFlags();
	// The main thread is the one applying: a node destroyed by its own invalidation is not used
	// after it.
	if ( !Window::Engine::isMainThread() )
		sApplied.wait( lock, [node] { return sApplyingNode != node; } );
}

void OffThreadDrawInvalidations::apply() {
	if ( !sPending.load( std::memory_order_acquire ) )
		return;
	if ( sApplyRunning )
		return; // Reentered from an invalidation: the running apply() continues the batch.
	{
		std::lock_guard<std::mutex> lock( sMutex );
		sApplying.swap( sQueued );
		sApplyRunning = true;
		updateFlags();
	}
	// However the batch ends, an invalidation that throws included: the nodes not reached yet are
	// queued again for the next apply(), and workers waiting on the node in use are released.
	struct BatchEnd {
		~BatchEnd() {
			{
				std::lock_guard<std::mutex> lock( sMutex );
				sApplyingNode = nullptr;
				for ( Node* node : sApplying )
					sQueued.insert( node );
				sApplying.clear();
				sApplyRunning = false;
				updateFlags();
			}
			sApplied.notify_all();
		}
	} batchEnd;
	// One at a time from the shared batch: a destroyed node has left it (forget()), and one
	// destroyed while it is applied waits for it, so every node taken is alive.
	while ( true ) {
		Node* node;
		{
			std::lock_guard<std::mutex> lock( sMutex );
			if ( sApplying.empty() )
				return;
			auto it = sApplying.begin();
			node = *it;
			sApplying.erase( it );
			sApplyingNode = node;
		}
		// Ignored by a node in no scene (no draw invalidator).
		node->invalidateDraw();
		{
			std::lock_guard<std::mutex> lock( sMutex );
			sApplyingNode = nullptr;
			updateFlags();
		}
		sApplied.notify_all();
	}
}

bool OffThreadDrawInvalidations::isAnyPending() {
	return sPending.load( std::memory_order_acquire );
}

void OffThreadDrawInvalidations::clear() {
	std::lock_guard<std::mutex> lock( sMutex );
	// Typed empty sets: assigning {} would only clear them and keep their buckets.
	sQueued = UnorderedSet<Node*>();
	sApplying = UnorderedSet<Node*>();
	sApplyingNode = nullptr;
	sApplyRunning = false;
	updateFlags();
}

}}} // namespace EE::Scene::Private
