#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_MACOS

#include <atomic>
#include <deque>
#include <eepp/systray/trayloop.hpp>
#include <functional>
#include <mutex>

#import <AppKit/AppKit.h>

namespace EE::System::SystemTray {

/** Work runs from run loop blocks, so it also runs while AppKit tracks a menu. */
struct TrayLoop::State {
	std::mutex mutex;
	std::deque<Function> queue;
	/** The hosted loop: frame runs on the main thread, wake from any thread. */
	std::function<void()> frame;
	std::atomic<void ( * )()> wake{ nullptr };
	bool quit{ false };

	void drain() {
		std::deque<Function> batch;
		{
			std::lock_guard lock( mutex );
			batch.swap( queue );
		}
		for ( auto& function : batch )
			function();
	}

	/** Main thread: nextEventMatchingMask only returns for events, so post one. */
	static void interrupt() {
		NSEvent* event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
											location:NSZeroPoint
									   modifierFlags:0
										   timestamp:0
										windowNumber:0
											 context:nil
											 subtype:0
											   data1:0
											   data2:0];
		[NSApp postEvent:event atStart:YES];
	}
};

TrayLoop::TrayLoop() : mState( std::make_shared<State>() ) {
	[NSApplication sharedApplication];
}

TrayLoop::~TrayLoop() = default;

void TrayLoop::execute( Function function ) {
	{
		std::lock_guard lock( mState->mutex );
		mState->queue.emplace_back( std::move( function ) );
	}
	// The block owns the state, so it is safe after the loop is destroyed.
	std::shared_ptr<State> state = mState;
	CFRunLoopPerformBlock( CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
	  state->drain();
	} );
	CFRunLoopWakeUp( CFRunLoopGetMain() );
	if ( auto* wake = state->wake.load() )
		wake();
}

void TrayLoop::run() {
	auto state = mState;
	[NSApp finishLaunching];
	for ( ;; ) {
		{
			std::lock_guard lock( state->mutex );
			if ( state->quit ) {
				// Consumed: a later run() starts again.
				state->quit = false;
				break;
			}
		}
		if ( state->frame ) {
			// The hosted loop pumps AppKit events itself, which runs the queued blocks too.
			state->frame();
			state->drain();
			continue;
		}
		@autoreleasepool {
			NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny
												untilDate:[NSDate distantFuture]
												   inMode:NSDefaultRunLoopMode
												  dequeue:YES];
			if ( event && [event type] != NSEventTypeApplicationDefined )
				[NSApp sendEvent:event];
		}
		state->drain();
	}
}

void TrayLoop::quit() {
	{
		std::lock_guard lock( mState->mutex );
		mState->quit = true;
	}
	CFRunLoopPerformBlock( CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
	  State::interrupt();
	} );
	CFRunLoopWakeUp( CFRunLoopGetMain() );
	if ( auto* wake = mState->wake.load() )
		wake();
}

void TrayLoop::setFramePump( std::function<void()> frame, void ( *wake )() ) {
	mState->frame = std::move( frame );
	mState->wake.store( mState->frame ? wake : nullptr );
}

} // namespace EE::System::SystemTray

#endif
