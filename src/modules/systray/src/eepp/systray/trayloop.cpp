#include <eepp/config.hpp>

#if EE_PLATFORM != EE_PLATFORM_MACOS

#include <atomic>
#include <condition_variable>
#include <deque>
#include <eepp/systray/trayloop.hpp>
#include <mutex>

namespace EE::System::SystemTray {

namespace {
/** Batches of queued work run back to back before each hosted frame. */
constexpr int MaxBatchesPerFrame = 64;
} // namespace

struct TrayLoop::State {
	std::mutex mutex;
	std::condition_variable changed;
	std::deque<Function> queue;
	/** The hosted loop: frame runs on the loop's thread, wake from any thread. */
	std::function<void()> frame;
	std::atomic<void ( * )()> wake{ nullptr };
	bool quit{ false };

	void interrupt() {
		if ( auto* function = wake.load() )
			function();
	}
};

TrayLoop::TrayLoop() : mState( std::make_shared<State>() ) {}

TrayLoop::~TrayLoop() = default;

void TrayLoop::execute( Function function ) {
	{
		std::lock_guard lock( mState->mutex );
		mState->queue.emplace_back( std::move( function ) );
		mState->changed.notify_one();
	}
	mState->interrupt();
}

void TrayLoop::run() {
	auto& state = *mState;
	std::unique_lock lock( state.mutex );
	for ( ;; ) {
		if ( !state.frame )
			state.changed.wait( lock, [&] { return state.quit || !state.queue.empty(); } );
		if ( state.quit ) {
			// Consumed: a later run() starts again.
			state.quit = false;
			return;
		}
		// Work queued while a batch runs (by its callbacks or another thread) runs before the
		// hosted frame: the frame consumes the wake that execute() sent for it and would then
		// wait. Bounded, so callbacks that keep queuing work cannot starve the frame.
		for ( int round = 0; round < MaxBatchesPerFrame && !state.queue.empty() && !state.quit;
			  ++round ) {
			auto batch = std::move( state.queue );
			state.queue.clear();
			lock.unlock();
			for ( auto& function : batch )
				function();
			lock.lock();
		}
		if ( state.quit )
			continue;
		// Work is left after the bound: the hosted frame must not wait. Its input frame consumes
		// the wake events execute() sent, but a requested wake also keeps its next wait from
		// sleeping (Input::tryWakeUpEventLoop()); request one in case no execute() did.
		const bool backlog = !state.queue.empty();
		lock.unlock();
		if ( backlog && state.frame )
			state.interrupt();
		// The hosted loop waits for its events, or until execute() or quit() wakes it.
		if ( state.frame )
			state.frame();
		lock.lock();
	}
}

void TrayLoop::quit() {
	{
		std::lock_guard lock( mState->mutex );
		mState->quit = true;
		mState->changed.notify_one();
	}
	mState->interrupt();
}

void TrayLoop::setFramePump( std::function<void()> frame, void ( *wake )() ) {
	mState->frame = std::move( frame );
	mState->wake.store( mState->frame ? wake : nullptr );
}

} // namespace EE::System::SystemTray

#endif
