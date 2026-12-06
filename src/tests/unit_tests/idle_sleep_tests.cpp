#include "../../eepp/scene/offthreaddrawinvalidations.hpp"
#include "../../eepp/window/idleprivate.hpp"
#include "utest.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/scene/actions/fade.hpp>
#include <eepp/scene/actions/runnable.hpp>
#include <eepp/scene/actions/spawn.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/charts/uichart.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiloader.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idlewaiter.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

using SteadyClock = std::chrono::steady_clock;

Int64 msSince( SteadyClock::time_point start ) {
	return std::chrono::duration_cast<std::chrono::milliseconds>( SteadyClock::now() - start )
		.count();
}

UIApplication::Settings idleSettings( Time grace ) {
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.idle.enabled = true;
	settings.idle.idleGrace = grace;
	// Indefinite sleeps: a missing wake shows as the watchdog's 3 s, not the default 1 s cap.
	settings.idle.maxSleep = std::nullopt;
	return settings;
}

/** Wakes the loop every few seconds until destroyed, so a broken wake fails a test by its
 * assertions instead of hanging the suite in an indefinite sleep. */
class Watchdog {
  public:
	Watchdog() :
		mThread( [this] {
			std::unique_lock<std::mutex> lock( mMutex );
			while ( !mStop ) {
				if ( !mCondition.wait_for( lock, std::chrono::seconds( 3 ),
										   [this] { return mStop; } ) )
					Input::tryWakeUpEventLoop();
			}
		} ) {}

	~Watchdog() {
		{
			std::lock_guard<std::mutex> lock( mMutex );
			mStop = true;
		}
		mCondition.notify_all();
		mThread.join();
	}

  private:
	std::mutex mMutex;
	std::condition_variable mCondition;
	bool mStop{ false };
	std::thread mThread;
};

/** Runs frames until done(), checked after each frame, or the timeout; returns the number of
 * frames. A frame that processes work can go back to sleep before it returns: record times inside
 * callbacks, not after runFrame(). */
template <typename Done> int runFramesUntil( UIApplication& app, Done done, Int64 timeoutMs ) {
	const auto start = SteadyClock::now();
	int frames = 0;
	do {
		app.runFrame( UIApplication::FrameWait::Idle );
		++frames;
	} while ( !done() && msSince( start ) < timeoutMs );
	return frames;
}

/** EEPP_IDLE_SLEEP overrides the settings these tests check (EEPP_IDLE_SLEEP=strict sweeps). */
bool sleepOverriddenByEnvironment() {
	return std::getenv( "EEPP_IDLE_SLEEP" ) != nullptr;
}

InputEvent mouseEvent( UIApplication& app, InputEvent::EventType type ) {
	InputEvent event;
	event.Type = type;
	event.WinID = app.getWindow()->getWindowID();
	if ( type == InputEvent::MouseMotion ) {
		event.motion = {};
		event.motion.x = event.motion.y = 10;
	} else {
		event.button = {};
		event.button.button = EE_BUTTON_LEFT;
		event.button.x = event.button.y = 10;
	}
	return event;
}

} // namespace

UTEST( IdleSleep, sleepingLoopFiresTimersOnTimeWithFewFrames ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle sleep timers", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 200 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;

	std::atomic<bool> fired{ false };
	SteadyClock::time_point firedAt;
	const auto start = SteadyClock::now();
	app.getUI()->getRoot()->setTimeout(
		[&] {
			firedAt = SteadyClock::now();
			fired = true;
			// Lets the frame return instead of sleeping again.
			Input::tryWakeUpEventLoop();
		},
		Milliseconds( 1500 ) );
	int sleepingFrames = 0;
	runFramesUntil(
		app,
		[&] {
			sleepingFrames += app.getIdleWaiter().isSleeping() ? 1 : 0;
			return fired.load();
		},
		5000 );

	ASSERT_TRUE( fired.load() );
	EXPECT_GT( sleepingFrames, 0 );
	const auto firedAfter =
		std::chrono::duration_cast<std::chrono::milliseconds>( firedAt - start ).count();
	EXPECT_GE( firedAfter, 1500 );
	EXPECT_LT( firedAfter, 1650 );
	// Polling would take about 13 frames in the 1.3 s after the grace period; asleep, the loop
	// waits for the timer.
	EXPECT_LE( sleepingFrames, 3 );
}

UTEST( IdleSleep, animationDoesNotDelayAnEarlierTimer ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	// A hidden window asleep with a running animation updates every unfocusedWait (100 ms); a
	// timer due before that must not wait for the animation's next frame.
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Idle animation and timer", WindowStyle::Hidden ),
		idleSettings( Milliseconds( 200 ) ) );
	auto* root = app.getUI()->getRoot();
	ASSERT_TRUE( root != nullptr );
	Watchdog watchdog;
	auto* widget = UIWidget::New();
	widget->setParent( root );
	widget->runAction( Scene::Actions::Fade::New( 0.f, 1.f, Seconds( 60 ) ) );
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 2000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );

	Int64 slowestMs = 0;
	for ( int i = 0; i < 3; ++i ) {
		bool fired = false;
		Int64 firedAtMs = 0;
		const auto start = SteadyClock::now();
		widget->setTimeout(
			[&] {
				firedAtMs = msSince( start );
				fired = true;
			},
			Milliseconds( 30 ) );
		runFramesUntil( app, [&] { return fired; }, 2000 );
		ASSERT_TRUE( fired );
		slowestMs = eemax( slowestMs, firedAtMs );
	}
	// The same timer and an animation inside one spawn.
	for ( int i = 0; i < 3; ++i ) {
		bool fired = false;
		Int64 firedAtMs = 0;
		const auto start = SteadyClock::now();
		auto* spawn =
			Scene::Actions::Spawn::New( Scene::Actions::Fade::New( 0.f, 1.f, Seconds( 60 ) ),
										Scene::Actions::Runnable::New(
											[&] {
												firedAtMs = msSince( start );
												fired = true;
											},
											Milliseconds( 30 ) ) );
		widget->runAction( spawn );
		runFramesUntil( app, [&] { return fired; }, 2000 );
		widget->removeAction( spawn );
		ASSERT_TRUE( fired );
		slowestMs = eemax( slowestMs, firedAtMs );
	}
	EXPECT_TRUE( app.getIdleWaiter().isSleeping() );
	// On the animation's frame pace it would fire after about 100 ms.
	EXPECT_LT( slowestMs, 70 );
}

UTEST( IdleSleep, workerPostWakesSleepingLoop ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle sleep wake", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;

	std::atomic<bool> ran{ false };
	std::atomic<Int64> postedAtMs{ 0 };
	Int64 ranAtMs = 0;
	const auto start = SteadyClock::now();
	std::thread worker( [&] {
		std::this_thread::sleep_for( std::chrono::milliseconds( 1000 ) );
		postedAtMs = msSince( start );
		scene->runOnMainThread( [&] {
			ranAtMs = msSince( start );
			ran = true;
			Input::tryWakeUpEventLoop();
		} );
	} );
	int sleepingFrames = 0;
	runFramesUntil(
		app,
		[&] {
			sleepingFrames += app.getIdleWaiter().isSleeping() ? 1 : 0;
			return ran.load();
		},
		5000 );
	worker.join();

	ASSERT_TRUE( ran.load() );
	EXPECT_GT( sleepingFrames, 0 );
	EXPECT_LT( ranAtMs - postedAtMs.load(), 100 );
	// Asleep, nothing but the post wakes the loop: polling at the 100 ms frame rate would show
	// about 10 frames in the second; a stray window event may add one or two.
	EXPECT_LE( sleepingFrames, 5 );
}

UTEST( IdleSleep, eventInjectedWhileASecondaryWindowDrainsIsNotDelayed ) {
	// Each window's input frame clears the shared wake flag. The secondary window drains first;
	// an event its handler injects queues a wake that the primary window's frame then clears
	// and consumes, while the event waits in the secondary window's queue.
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Idle sleep two windows", WindowStyle::Hidden ),
		// No grace: the event's own activity would keep the loop polling and hide the lost wake.
		idleSettings( Time::Zero ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* secondaryScene = app.createWindow(
		WindowSettings( 320, 240, "eepp - Idle sleep secondary window", WindowStyle::Hidden ) );
	ASSERT_TRUE( secondaryScene != nullptr );
	auto* secondary = secondaryScene->getWindow();
	ASSERT_TRUE( secondary != app.getWindow() );
	ASSERT_TRUE( Engine::instance()->getCurrentWindow() == app.getWindow() );
	Watchdog watchdog;

	auto userEvent = [&]( int code ) {
		InputEvent event;
		event.Type = InputEvent::EventUser;
		event.WinID = secondary->getWindowID();
		event.user = {};
		event.user.code = code;
		return event;
	};
	const auto start = SteadyClock::now();
	std::optional<Int64> firstAtMs;
	std::optional<Int64> secondAtMs;
	const Uint32 callback = secondary->getInput()->pushCallback( [&]( InputEvent* event ) {
		if ( event->Type != InputEvent::EventUser )
			return;
		if ( event->user.code == 1 ) {
			firstAtMs = msSince( start );
			secondary->getInput()->enqueueEvent( userEvent( 2 ) );
		} else if ( event->user.code == 2 ) {
			secondAtMs = msSince( start );
		}
	} );

	// One input frame, run directly: the backend may also wake the next wait spuriously (X11
	// does), which would hide a lost wake from a timing check alone.
	secondary->getInput()->enqueueEvent( userEvent( 1 ) );
	// Serves the wake of the first event, so only the second one can keep the next wait short.
	EXPECT_TRUE( app.getIdleWaiter().wait( app.getWindow(), false, UpdateSchedule() ) ==
				 Time::Zero );
	Engine::instance()->updateInput();
	ASSERT_TRUE( firstAtMs.has_value() );
	EXPECT_FALSE( secondAtMs.has_value() );
	// The waiter decides not to wait.
	auto waited = app.getIdleWaiter().wait( app.getWindow(), false, UpdateSchedule() );
	EXPECT_TRUE( waited == Time::Zero );

	runFramesUntil( app, [&] { return secondAtMs.has_value(); }, 5000 );
	secondary->getInput()->popCallback( callback );
	ASSERT_TRUE( secondAtMs.has_value() );
	EXPECT_LT( *secondAtMs - *firstAtMs, 100 );
}

UTEST( IdleSleep, windowDestroyedDuringInputDispatchLeavesNoStaleInput ) {
	// A callback of a later window destroys an earlier one during the input frames: the input
	// pump and the wake handling that follows must only touch live windows. Checked with a
	// memory checker.
	UIApplication app( WindowSettings( 64, 64, "eepp - Idle input pump", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* engine = Engine::instance();
	auto* primary = engine->getCurrentWindow();
	const WindowSettings settings( 64, 64, "eepp - Idle input pump extra", WindowStyle::Hidden );
	auto* first = engine->createWindow( settings );
	auto* middle = engine->createWindow( settings );
	auto* last = engine->createWindow( settings );
	ASSERT_TRUE( first && middle && last );
	const Uint32 firstID = first->getWindowID();
	ASSERT_TRUE( firstID < middle->getWindowID() );
	engine->setCurrentWindow( last );
	bool destroyed = false;
	const Uint32 callback = middle->getInput()->pushCallback( [&]( InputEvent* event ) {
		if ( event->Type == InputEvent::EventsSent && !destroyed ) {
			destroyed = true;
			engine->destroyWindow( first );
		}
	} );
	engine->updateInput();
	EXPECT_TRUE( destroyed );
	EXPECT_TRUE( engine->getWindowID( firstID ) == nullptr );
	middle->getInput()->popCallback( callback );
	engine->setCurrentWindow( primary );
	engine->destroyWindow( middle );
	engine->destroyWindow( last );
}

UTEST( IdleSleep, textureReleasedOffThreadWakesTheLoop ) {
	// Observers such as the texture viewer poll the live-texture generation on frames.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle sleep texture", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	TextureFactory* factory = TextureFactory::instance();
	TexturePtr texture = factory->createEmptyTexture( 8, 8 );
	ASSERT_TRUE( texture != nullptr );

	// The first frames create textures of their own: compare with the generation at the release.
	std::atomic<Uint64> generationBefore{ 0 };
	std::atomic<Int64> releasedAtMs{ 0 };
	Int64 seenAtMs = 0;
	const auto start = SteadyClock::now();
	std::thread worker( [&] {
		std::this_thread::sleep_for( std::chrono::milliseconds( 1000 ) );
		generationBefore = factory->getLiveTextureGeneration();
		releasedAtMs = msSince( start );
		texture.reset();
	} );
	int sleepingFrames = 0;
	runFramesUntil(
		app,
		[&] {
			sleepingFrames += app.getIdleWaiter().isSleeping() ? 1 : 0;
			if ( 0 == releasedAtMs.load() ||
				 factory->getLiveTextureGeneration() == generationBefore.load() )
				return false;
			seenAtMs = msSince( start );
			return true;
		},
		5000 );
	worker.join();

	ASSERT_NE( Int64( 0 ), seenAtMs );
	EXPECT_GT( sleepingFrames, 0 );
	EXPECT_LT( seenAtMs - releasedAtMs.load(), 100 );
	EXPECT_LE( sleepingFrames, 3 );
}

UTEST( IdleSleep, disabledKeepsPolling ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	auto settings = idleSettings( Milliseconds( 100 ) );
	settings.idle.enabled = false;
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle sleep off", WindowStyle::Hidden ),
					   settings );
	ASSERT_TRUE( app.getUI() != nullptr );

	bool slept = false;
	const int frames = runFramesUntil(
		app,
		[&] {
			slept |= app.getIdleWaiter().isSleeping();
			return false;
		},
		1000 );
	EXPECT_FALSE( slept );
	EXPECT_GE( frames, 7 );
}

UTEST( IdleSleep, dueTimersRunWithoutWaitingAndFramesKeepTheirRate ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle wait rounding", WindowStyle::Hidden ),
					   idleSettings( Seconds( 30 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	IdleWaiter waiter;
	// Without a window the waiter only sleeps briefly and reports the wait it chose. A first wait
	// consumes wake requests other tests left.
	waiter.wait( nullptr, false, UpdateSchedule::timer( Milliseconds( 1 ) ) );

	// A timer already due runs in the next frame, without the 2 ms a timer wait takes...
	const auto due = UpdateSchedule::timer( UpdateSchedule::dueNow() );
	for ( int i = 0; i < 3; ++i ) {
		const auto waited = waiter.wait( nullptr, false, due );
		ASSERT_TRUE( waited.has_value() );
		EXPECT_EQ( Time::Zero.asMicroseconds(), waited->asMicroseconds() );
	}
	// ...unless it stays due: then it waits, and cannot spin the loop.
	auto waited = waiter.wait( nullptr, false, due );
	ASSERT_TRUE( waited.has_value() );
	EXPECT_GT( waited->asMicroseconds(), Time::Zero.asMicroseconds() );
	// Any other wait starts over.
	waiter.wait( nullptr, false, UpdateSchedule::timer( Milliseconds( 1 ) ) );
	waited = waiter.wait( nullptr, false, due );
	ASSERT_TRUE( waited.has_value() );
	EXPECT_EQ( Time::Zero.asMicroseconds(), waited->asMicroseconds() );

	// A frame-rate limit paces frames by its real frame time (6.94 ms at 144 fps), rounded to the
	// nearest millisecond, not truncated to 6 ms first (which ran at 166 fps).
	auto* window = app.getWindow();
	window->setFrameRateLimit( 144 );
	bool sawSeven = false;
	for ( int i = 0; i < 5; ++i ) {
		const auto frameWait = waiter.wait( window, true, UpdateSchedule() );
		ASSERT_TRUE( frameWait.has_value() );
		EXPECT_LE( frameWait->asMicroseconds(), Milliseconds( 7 ).asMicroseconds() );
		sawSeven |= *frameWait == Milliseconds( 7 );
	}
	EXPECT_TRUE( sawSeven );
}

UTEST( IdleSleep, hostedFramesWaitAtMostOneFrame ) {
	// A loop hosting the application with runFrame() runs again within a frame, even when the
	// application sleeps with no cap (and in strict mode); runFrame( FrameWait::Idle ) sleeps.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle hosted", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 3000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );

	Int64 longestMs = 0;
	for ( int i = 0; i < 5; ++i ) {
		const auto start = SteadyClock::now();
		app.runFrame();
		longestMs = eemax( longestMs, msSince( start ) );
	}
	// The unfocused frame interval is 100 ms.
	EXPECT_LT( longestMs, 300 );
	EXPECT_TRUE( app.getIdleWaiter().isSleeping() );

	// The idle wait is not bound to the frame: it sleeps until something wakes it (at the latest
	// the 3 s watchdog). Another wake (a window event) can end a sleep early, so it gets a few
	// tries; a frame-bounded wait (100 ms) fails all of them.
	if ( !sleepOverriddenByEnvironment() ||
		 std::string( std::getenv( "EEPP_IDLE_SLEEP" ) ) != "0" ) {
		Int64 longestIdleMs = 0;
		for ( int i = 0; i < 3 && longestIdleMs <= 300; ++i ) {
			const auto start = SteadyClock::now();
			app.runFrame( UIApplication::FrameWait::Idle );
			longestIdleMs = eemax( longestIdleMs, msSince( start ) );
		}
		EXPECT_GT( longestIdleMs, 300 );
	}
}

UTEST( IdleSleep, nestedHostedFramesKeepTheOuterBound ) {
	// A runFrame() nested in a frame's callbacks keeps its own wait policy: the outer bounded frame
	// still waits at most a frame after it.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle nested", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 3000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );

	bool nested = false;
	EventConnection ready = app.getUI()->onLayoutReady( [&] {
		if ( !nested ) {
			nested = true;
			app.runFrame();
		}
	} );
	app.getUI()->getRoot()->invalidateDraw();
	const auto start = SteadyClock::now();
	app.runFrame();
	const Int64 frameMs = msSince( start );
	ready.disconnect();
	ASSERT_TRUE( nested );
	// Two bounded frames of the unfocused 100 ms interval; an outer idle wait took the 3 s
	// watchdog.
	EXPECT_LT( frameMs, 500 );
}

UTEST( IdleSleep, frameBoundHoldsAfterRounding ) {
	// A timer just under a frame away rounds up past the frame (99.5 ms to 101 ms); a bounded wait
	// stays within the frame.
	IdleWaiter waiter;
	waiter.wait( nullptr, false, UpdateSchedule::timer( Milliseconds( 1 ) ) );
	const auto waited =
		waiter.wait( nullptr, false, UpdateSchedule::timer( Microseconds( 99500 ) ), true );
	ASSERT_TRUE( waited.has_value() );
	EXPECT_LE( waited->asMicroseconds(), Milliseconds( 100 ).asMicroseconds() );
	// Unbounded, the timer keeps its margin.
	const auto unbounded =
		waiter.wait( nullptr, false, UpdateSchedule::timer( Microseconds( 99500 ) ) );
	ASSERT_TRUE( unbounded.has_value() );
	EXPECT_EQ( Milliseconds( 101 ).asMicroseconds(), unbounded->asMicroseconds() );
}

UTEST( IdleSleep, keepAwakeHandlesDoNotOutliveTheirEngine ) {
	using EE::Window::Private::IdleKeepAwake;
	ASSERT_FALSE( IdleKeepAwake::isAnyActive() );
	IdleKeepAwake old = IdleKeepAwake::acquire();
	EXPECT_TRUE( IdleKeepAwake::isAnyActive() );
	// Engine shutdown forgets every handle.
	IdleKeepAwake::clear();
	EXPECT_FALSE( IdleKeepAwake::isAnyActive() );
	// A handle acquired after it counts; one from before is released without effect.
	IdleKeepAwake current = IdleKeepAwake::acquire();
	IdleKeepAwake moved = std::move( old );
	moved.release();
	EXPECT_TRUE( IdleKeepAwake::isAnyActive() );
	current.release();
	EXPECT_FALSE( IdleKeepAwake::isAnyActive() );
}

UTEST( IdleSleep, maxSleepCapsEachSleep ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	auto settings = idleSettings( Milliseconds( 100 ) );
	settings.idle.maxSleep = Milliseconds( 200 );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle sleep cap", WindowStyle::Hidden ),
					   settings );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;

	bool slept = false;
	const int frames = runFramesUntil(
		app,
		[&] {
			slept |= app.getIdleWaiter().isSleeping();
			return false;
		},
		1200 );
	EXPECT_TRUE( slept );
	EXPECT_GE( frames, 5 );
	EXPECT_LE( frames, 10 );
}

UTEST( IdleSleep, inputAndHeldButtonsAreActivityTimersAreNot ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Idle sleep activity", WindowStyle::Hidden ),
		idleSettings( Milliseconds( 150 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	// Keeps the loop turning every 50 ms; firing timers must not count as activity.
	app.getUI()->getRoot()->setInterval( [] {}, Milliseconds( 50 ) );
	auto& idle = app.getIdleWaiter();
	auto untilSleeping = [&] {
		return runFramesUntil( app, [&] { return idle.isSleeping(); }, 2000 );
	};

	untilSleeping();
	ASSERT_TRUE( idle.isSleeping() );

	app.getWindow()->getInput()->enqueueEvent( mouseEvent( app, InputEvent::MouseMotion ) );
	app.runFrame( UIApplication::FrameWait::Idle );
	EXPECT_FALSE( idle.isSleeping() );

	untilSleeping();
	ASSERT_TRUE( idle.isSleeping() );
	idle.markActive();
	app.runFrame( UIApplication::FrameWait::Idle );
	EXPECT_FALSE( idle.isSleeping() );

	// A held button keeps the loop active past the grace period.
	untilSleeping();
	ASSERT_TRUE( idle.isSleeping() );
	app.getWindow()->getInput()->enqueueEvent( mouseEvent( app, InputEvent::MouseButtonDown ) );
	bool slept = false;
	runFramesUntil(
		app,
		[&] {
			slept |= idle.isSleeping();
			return false;
		},
		500 );
	EXPECT_FALSE( slept );
	app.getWindow()->getInput()->enqueueEvent( mouseEvent( app, InputEvent::MouseButtonUp ) );
	untilSleeping();
	EXPECT_TRUE( idle.isSleeping() );
}

UTEST( IdleSleep, heldButtonKeepsActiveWithZeroGrace ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	// A zero grace sleeps right away, but a held button is a reason to stay active by itself.
	auto settings = idleSettings( Time::Zero );
	// Short sleeps keep the frames below quick.
	settings.idle.maxSleep = Milliseconds( 50 );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle zero grace", WindowStyle::Hidden ),
					   settings );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	auto& idle = app.getIdleWaiter();
	app.runFrame( UIApplication::FrameWait::Idle );
	app.runFrame( UIApplication::FrameWait::Idle );
	EXPECT_TRUE( idle.isSleeping() );

	app.getWindow()->getInput()->enqueueEvent( mouseEvent( app, InputEvent::MouseButtonDown ) );
	bool slept = false;
	runFramesUntil(
		app,
		[&] {
			slept |= idle.isSleeping();
			return false;
		},
		300 );
	EXPECT_FALSE( slept );
	app.getWindow()->getInput()->enqueueEvent( mouseEvent( app, InputEvent::MouseButtonUp ) );
	app.runFrame( UIApplication::FrameWait::Idle );
	app.runFrame( UIApplication::FrameWait::Idle );
	EXPECT_TRUE( idle.isSleeping() );
}

UTEST( IdleSleep, onlyVisibleFramesAreActivity ) {
	// A spinner in a hidden window redraws every frame, and must not keep the loop awake.
	{
		UIApplication app(
			WindowSettings( 320, 240, "eepp - Idle sleep hidden", WindowStyle::Hidden ),
			idleSettings( Milliseconds( 150 ) ) );
		ASSERT_TRUE( app.getUI() != nullptr );
		Watchdog watchdog;
		auto* loader = UILoader::New();
		loader->setParent( app.getUI()->getRoot() );
		loader->setIndeterminate( true )->setPixelsSize( 32, 32 );
		app.getUI()->getRoot()->setInterval( [] {}, Milliseconds( 50 ) );
		runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 2000 );
		EXPECT_TRUE( app.getIdleWaiter().isSleeping() );
	}
	// The same spinner on screen keeps it active.
	{
		UIApplication app( WindowSettings( 320, 240, "eepp - Idle sleep visible" ),
						   idleSettings( Milliseconds( 150 ) ) );
		ASSERT_TRUE( app.getUI() != nullptr );
		Watchdog watchdog;
		app.getWindow()->show();
		runFramesUntil( app, [&] { return app.getWindow()->isVisible(); }, 1000 );
		if ( !app.getWindow()->isVisible() )
			UTEST_SKIP( "The display does not map the window" );
		auto* loader = UILoader::New();
		loader->setParent( app.getUI()->getRoot() );
		loader->setIndeterminate( true )->setPixelsSize( 32, 32 );
		bool slept = false;
		runFramesUntil(
			app,
			[&] {
				slept |= app.getIdleWaiter().isSleeping();
				return false;
			},
			600 );
		EXPECT_FALSE( slept );
	}
}

UTEST( IdleSleep, enabledWithOneSecondCapByDefault ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	const IdleWaiter::Settings defaults;
	EXPECT_TRUE( defaults.enabled );
	ASSERT_TRUE( defaults.maxSleep.has_value() );
	EXPECT_TRUE( *defaults.maxSleep == Seconds( 1 ) );

	// With the default cap, asleep, the loop still runs about once a second.
	UIApplication::Settings settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
	settings.idle.idleGrace = Milliseconds( 100 );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle default cap", WindowStyle::Hidden ),
					   settings );
	ASSERT_TRUE( app.getUI() != nullptr );
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 2000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );
	const int frames = runFramesUntil( app, [] { return false; }, 2500 );
	EXPECT_GE( frames, 2 );
	EXPECT_LE( frames, 4 );
}

UTEST( IdleSleep, chartDataWrittenOffThreadWakesTheLoop ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle chart", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	auto* chart = Charts::UIChart::New();
	chart->setParent( app.getUI()->getRoot() );
	chart->setPixelsSize( 200, 120 );
	auto& series = chart->addLineSeries( "data" );
	auto source = std::make_shared<Charts::OwnedXYDataSource>();
	source->append( { 0, 0 } );
	series.setDataSource( source );
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 2000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );

	std::atomic<Int64> writtenAtMs{ 0 };
	const auto start = SteadyClock::now();
	std::thread worker( [&] {
		std::this_thread::sleep_for( std::chrono::milliseconds( 500 ) );
		source->append( { 1, 1 } );
		writtenAtMs = msSince( start );
	} );
	runFramesUntil( app, [&] { return writtenAtMs.load() > 0; }, 5000 );
	const Int64 returnedAtMs = msSince( start );
	worker.join();
	ASSERT_GT( writtenAtMs.load(), 0 );
	// Without the wake only the 3 s watchdog would end the sleep.
	EXPECT_LT( returnedAtMs - writtenAtMs.load(), 100 );

	// A main-thread write after the chart's scheduled update ran for the frame (here from a
	// layout-ready waiter, which runs after scheduled updates) needs the next frame too: the
	// frame that made it must not go to sleep.
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 2000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );
	bool appended = false;
	EventConnection ready = app.getUI()->onLayoutReady( [&] {
		if ( !appended ) {
			appended = true;
			source->append( { 2, 2 } );
		}
	} );
	const auto frameStart = SteadyClock::now();
	app.runFrame( UIApplication::FrameWait::Idle );
	const Int64 frameMs = msSince( frameStart );
	ready.disconnect();
	ASSERT_TRUE( appended );
	EXPECT_LT( frameMs, 100 );
}

namespace {

class BlinkingTextInput : public UITextInput {
  public:
	bool isWaitCursorShown() const { return mShowingWait; }

	void setBlinkStopDelay( const Time& delay ) { mCursorBlinkStopDelay = delay; }
};

} // namespace

UTEST( IdleSleep, textCursorStopsBlinkingAfterTheDelay ) {
	// The 30 s grace keeps the loop active while the test drives frames; strict mode replaces it.
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle blink", WindowStyle::Hidden ),
					   idleSettings( Seconds( 30 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	auto* input = new BlinkingTextInput();
	input->setParent( app.getUI()->getRoot() );
	input->setPixelsSize( 200, 24 );
	input->setFocus();
	ASSERT_TRUE( input->hasFocus() );
	input->setBlinkStopDelay( Milliseconds( 1200 ) );

	// Blinks (500 ms phases) until the delay, then stays visible.
	bool hidden = false;
	runFramesUntil(
		app,
		[&] {
			hidden |= !input->isWaitCursorShown();
			return false;
		},
		1100 );
	EXPECT_TRUE( hidden );
	runFramesUntil( app, [] { return false; }, 300 );
	bool hiddenAfterStop = false;
	runFramesUntil(
		app,
		[&] {
			hiddenAfterStop |= !input->isWaitCursorShown();
			return false;
		},
		1200 );
	EXPECT_FALSE( hiddenAfterStop );

	// Typing restarts the blinking.
	input->getDocument().textInput( "a" );
	hidden = false;
	runFramesUntil(
		app,
		[&] {
			hidden |= !input->isWaitCursorShown();
			return false;
		},
		900 );
	EXPECT_TRUE( hidden );
}

namespace {

class LogCapture : public LogReaderInterface {
  public:
	LogCapture() { Log::instance()->addLogReader( this ); }

	~LogCapture() { Log::instance()->removeLogReader( this ); }

	void writeLog( const std::string_view& text ) override {
		std::lock_guard<std::mutex> lock( mMutex );
		mText += text;
	}

	bool contains( const std::string& text ) {
		std::lock_guard<std::mutex> lock( mMutex );
		return mText.find( text ) != std::string::npos;
	}

  private:
	std::mutex mMutex;
	std::string mText;
};

/** Redraws when another thread sets its flag; the producer wakes the loop or not. */
class IdlePollingWidget : public UIWidget {
  public:
	std::atomic<bool> changed{ false };
	std::atomic<int> redraws{ 0 };

	IdlePollingWidget() : UIWidget( "idlepollingwidget" ) { subscribeScheduledUpdate(); }

	void scheduledUpdate( const Time& ) override {
		if ( changed.exchange( false ) ) {
			++redraws;
			invalidateDraw();
		}
	}
};

class IdleWakingWidget : public IdlePollingWidget {};

/** Polls a flag, and destroys itself in scheduledUpdate() when it is set. */
class IdleSelfDestroyingWidget : public UIWidget {
  public:
	std::atomic<bool> destroy{ false };
	/** Shared: a node a failed test leaves behind is destroyed with the app, after the test's
	 * locals. */
	std::shared_ptr<bool> destroyed;

	IdleSelfDestroyingWidget() : UIWidget( "idleselfdestroyingwidget" ) {
		subscribeScheduledUpdate();
	}

	~IdleSelfDestroyingWidget() override {
		if ( destroyed )
			*destroyed = true;
	}

	void scheduledUpdate( const Time& ) override {
		if ( destroy.exchange( false ) )
			delete this;
	}
};

class IdleOffThreadWidget : public UIWidget {
  public:
	IdleOffThreadWidget() : UIWidget( "idleoffthreadwidget" ) {}
};

/** A draw invalidator whose invalidate() override, once armed, destroys whichever of its two
 * children did not cause the call. */
class IdleChildKillingWidget : public UIWidget {
  public:
	IdleChildKillingWidget() : UIWidget( "idlechildkillingwidget" ) {}

	bool isDrawInvalidator() const override { return true; }

	void invalidate( Node* invalidator ) override {
		if ( armed && ( invalidator == first || invalidator == second ) ) {
			++childCalls;
			Node* other = invalidator == first ? second : first;
			if ( other ) {
				( other == first ? first : second ) = nullptr;
				delete other;
			}
		}
		UIWidget::invalidate( invalidator );
	}

	bool armed{ false };
	int childCalls{ 0 };
	Node* first{ nullptr };
	Node* second{ nullptr };
};

} // namespace

UTEST( IdleSleep, pollingScheduledUpdateIsReportedAfterCappedSleep ) {
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	auto settings = idleSettings( Milliseconds( 100 ) );
	settings.idle.maxSleep = Milliseconds( 300 );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle polling detector" ), settings );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	app.getWindow()->show();
	runFramesUntil( app, [&] { return app.getWindow()->isVisible(); }, 1000 );
	if ( !app.getWindow()->isVisible() )
		UTEST_SKIP( "The display does not map the window" );
	LogCapture log;
	auto* waking = new IdleWakingWidget();
	waking->setParent( app.getUI()->getRoot() );
	auto* polling = new IdlePollingWidget();
	polling->setParent( app.getUI()->getRoot() );
	auto& idle = app.getIdleWaiter();

	// A producer that wakes the loop is served at once and is not reported.
	runFramesUntil( app, [&] { return idle.isSleeping(); }, 2000 );
	ASSERT_TRUE( idle.isSleeping() );
	std::thread producer( [&] {
		std::this_thread::sleep_for( std::chrono::milliseconds( 150 ) );
		waking->changed = true;
		Input::tryWakeUpEventLoop();
	} );
	runFramesUntil( app, [&] { return waking->redraws.load() > 0; }, 2000 );
	producer.join();
	EXPECT_EQ( waking->redraws.load(), 1 );
	runFramesUntil( app, [&] { return idle.isSleeping(); }, 2000 );
	runFramesUntil( app, [] { return false; }, 700 );
	EXPECT_FALSE( log.contains( "IdleWakingWidget" ) );

	// One that only sets its flag is served by the capped frame, and reported. A capped sleep
	// that something else also ended (a window event of the visible window, the watchdog) serves
	// it without a report, so the poller sets its flag again, once per sleep, until reported.
	ASSERT_TRUE( idle.isSleeping() );
	std::atomic<bool> reported{ false };
	std::thread poller( [&] {
		while ( !reported ) {
			std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
			polling->changed = true;
			std::this_thread::sleep_for( std::chrono::milliseconds( 350 ) );
		}
	} );
	runFramesUntil( app, [&] { return log.contains( "IdlePollingWidget" ); }, 2000 );
	reported = true;
	poller.join();
	EXPECT_GE( polling->redraws.load(), 1 );
	EXPECT_TRUE( log.contains( "IdlePollingWidget" ) );
}

UTEST( IdleSleep, pollingNodeThatDestroysItselfIsReportedSafely ) {
	// The detector names the node after its scheduledUpdate(), which can destroy it: removing a
	// node changes the scene, so it is reported, from what was read before the update.
	if ( sleepOverriddenByEnvironment() )
		UTEST_SKIP( "EEPP_IDLE_SLEEP overrides the settings under test" );
	auto settings = idleSettings( Milliseconds( 100 ) );
	settings.idle.maxSleep = Milliseconds( 300 );
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle self-destroying poller" ), settings );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	app.getWindow()->show();
	runFramesUntil( app, [&] { return app.getWindow()->isVisible(); }, 1000 );
	if ( !app.getWindow()->isVisible() )
		UTEST_SKIP( "The display does not map the window" );
	LogCapture log;
	auto& idle = app.getIdleWaiter();

	// Only a sleep that the cap alone ended reports: another wake (a window event) serves the
	// flag unreported, so a few nodes may be needed.
	for ( int attempt = 0; attempt < 5 && !log.contains( "IdleSelfDestroyingWidget" ); ++attempt ) {
		auto destroyed = std::make_shared<bool>( false );
		auto* node = new IdleSelfDestroyingWidget();
		node->destroyed = destroyed;
		node->setId( "self-destroying" );
		node->setParent( app.getUI()->getRoot() );
		runFramesUntil( app, [&] { return idle.isSleeping(); }, 2000 );
		ASSERT_TRUE( idle.isSleeping() );
		std::thread setter( [node] {
			std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
			node->destroy = true;
		} );
		runFramesUntil( app, [&] { return *destroyed; }, 2000 );
		setter.join();
		ASSERT_TRUE( *destroyed );
	}
	EXPECT_TRUE( log.contains( "IdleSelfDestroyingWidget" ) );
	EXPECT_TRUE( log.contains( "self-destroying" ) );
}

namespace {

/** Closes its window from draw() once armed. */
class IdleClosingOnDrawWidget : public UIWidget {
  public:
	IdleClosingOnDrawWidget() : UIWidget( "idleclosingondrawwidget" ) {}

	void draw() override {
		UIWidget::draw();
		if ( armed ) {
			armed = false;
			if ( closedAt )
				*closedAt = std::chrono::steady_clock::now();
			getUISceneNode()->getWindow()->close();
		}
	}

	bool armed{ false };
	std::chrono::steady_clock::time_point* closedAt{ nullptr };
};

} // namespace

UTEST( IdleSleep, windowClosedWhileDrawingEndsTheRunPromptly ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle draw close", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	SteadyClock::time_point closedAt{};
	auto* closer = new IdleClosingOnDrawWidget();
	closer->setParent( app.getUI()->getRoot() );
	closer->setPixelsSize( 32, 32 );
	closer->closedAt = &closedAt;
	closer->setTimeout(
		[closer] {
			closer->armed = true;
			closer->invalidateDraw();
		},
		Milliseconds( 400 ) );
	app.run();
	ASSERT_TRUE( closedAt != SteadyClock::time_point{} );
	EXPECT_LT( msSince( closedAt ), 500 );
}

UTEST( IdleSleep, windowClosedByATimerEndsTheRunPromptly ) {
	// The quit policy applies to a window closed during the scene update, before the loop waits.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle timer close", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	Watchdog watchdog;
	SteadyClock::time_point closedAt{};
	app.getUI()->getRoot()->setTimeout(
		[&] {
			closedAt = SteadyClock::now();
			app.getWindow()->close();
		},
		Milliseconds( 400 ) );
	app.run();
	ASSERT_TRUE( closedAt != SteadyClock::time_point{} );
	EXPECT_LT( msSince( closedAt ), 500 );
}

UTEST( IdleSleep, offThreadInvalidationIsAppliedOnTheMainThreadAndWakesTheLoop ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle off-thread", WindowStyle::Hidden ),
					   idleSettings( Milliseconds( 100 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;
	LogCapture log;
	auto* widget = new IdleOffThreadWidget();
	widget->setParent( scene->getRoot() );
	const auto nothingDue = [&] { return !scene->getNextUpdateTime().everyFrame; };
	runFramesUntil( app, nothingDue, 2000 );
	ASSERT_TRUE( nothingDue() );

	// A busy worker (the main thread is blocked in join()) leaves work for the next update, which
	// applies it.
	std::thread burst( [&] {
		for ( int i = 0; i < 1000; ++i )
			widget->invalidateDraw();
	} );
	burst.join();
	EXPECT_FALSE( nothingDue() );
	app.runFrame( UIApplication::FrameWait::Idle );
	EXPECT_TRUE( nothingDue() );

	// A node destroyed with a request pending is forgotten: the update must not touch it.
	auto* doomed = new IdleOffThreadWidget();
	doomed->setParent( scene->getRoot() );
	app.runFrame( UIApplication::FrameWait::Idle );
	std::thread requester( [&] { doomed->invalidateDraw(); } );
	requester.join();
	EXPECT_FALSE( nothingDue() );
	delete doomed;
	EXPECT_TRUE( nothingDue() );
	app.runFrame( UIApplication::FrameWait::Idle );

	// The request wakes a sleeping loop.
	runFramesUntil( app, [&] { return app.getIdleWaiter().isSleeping(); }, 2000 );
	ASSERT_TRUE( app.getIdleWaiter().isSleeping() );
	std::atomic<Int64> invalidatedAtMs{ 0 };
	const auto start = SteadyClock::now();
	std::thread worker( [&] {
		std::this_thread::sleep_for( std::chrono::milliseconds( 300 ) );
		invalidatedAtMs = msSince( start );
		widget->invalidateDraw();
	} );
	runFramesUntil( app, [&] { return invalidatedAtMs.load() > 0; }, 5000 );
	const Int64 returnedAtMs = msSince( start );
	worker.join();
	ASSERT_GT( invalidatedAtMs.load(), 0 );
	// Without the wake only the 3 s watchdog would end the sleep.
	EXPECT_LT( returnedAtMs - invalidatedAtMs.load(), 100 );
	// The next frame applies it.
	EXPECT_FALSE( nothingDue() );
	Input::tryWakeUpEventLoop();
	app.runFrame( UIApplication::FrameWait::Idle );
	EXPECT_TRUE( nothingDue() );
	EXPECT_FALSE( log.contains( "IdleOffThreadWidget" ) );
}

UTEST( IdleSleep, offThreadInvalidationOfNodesInNoScene ) {
	// A worker reads no node state to request a redraw, so nodes in no scene are queued too: the
	// main thread ignores them, and a worker may destroy them while the queue is applied.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle no scene", WindowStyle::Hidden ),
					   idleSettings( Seconds( 30 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;
	const auto nothingDue = [&] { return !scene->getNextUpdateTime().everyFrame; };
	runFramesUntil( app, nothingDue, 2000 );
	ASSERT_TRUE( nothingDue() );

	Node* detached = Node::New();
	std::thread requester( [&] { detached->invalidateDraw(); } );
	requester.join();
	EXPECT_FALSE( nothingDue() );
	app.runFrame();
	EXPECT_TRUE( nothingDue() );
	delete detached;

	// Built, invalidated and destroyed on a worker while the main thread applies the queue.
	std::atomic<bool> done{ false };
	std::atomic<int> destroyed{ 0 };
	std::thread worker( [&] {
		const auto start = SteadyClock::now();
		while ( msSince( start ) < 300 ) {
			Node* node = Node::New();
			node->invalidateDraw();
			std::this_thread::yield();
			delete node;
			++destroyed;
		}
		done = true;
	} );
	while ( !done )
		scene->update( Milliseconds( 1 ) );
	worker.join();
	EXPECT_GT( destroyed.load(), 0 );
	app.runFrame();
	EXPECT_TRUE( nothingDue() );
}

namespace {

/** A draw invalidator whose invalidate() for its child, once armed, lets a worker forget the
 * child, then keeps invalidating for a while. */
class IdleSlowInvalidatorWidget : public UIWidget {
  public:
	IdleSlowInvalidatorWidget() : UIWidget( "idleslowinvalidatorwidget" ) {}

	bool isDrawInvalidator() const override { return true; }

	void invalidate( Node* invalidator ) override {
		if ( armed && invalidator == child ) {
			armed = false;
			{
				std::lock_guard<std::mutex> lock( mutex );
				applying = true;
			}
			changed.notify_all();
			std::this_thread::sleep_for( std::chrono::milliseconds( 150 ) );
			finished = true;
		}
		UIWidget::invalidate( invalidator );
	}

	std::atomic<bool> armed{ false };
	std::atomic<bool> finished{ false };
	bool applying{ false };
	std::mutex mutex;
	std::condition_variable changed;
	Node* child{ nullptr };
};

} // namespace

namespace {

/** A draw invalidator that counts invalidations per child, and can throw once for one of them or
 * run a callback when one arrives. */
class IdleCountingInvalidatorWidget : public UIWidget {
  public:
	IdleCountingInvalidatorWidget() : UIWidget( "idlecountinginvalidatorwidget" ) {}

	bool isDrawInvalidator() const override { return true; }

	void invalidate( Node* invalidator ) override {
		if ( invalidator == throwFor ) {
			throwFor = nullptr;
			throw std::runtime_error( "invalidate() failed" );
		}
		if ( invalidator == first || invalidator == second ) {
			++( invalidator == first ? firstCalls : secondCalls );
			if ( onChild )
				onChild( invalidator );
		}
		UIWidget::invalidate( invalidator );
	}

	Node* first{ nullptr };
	Node* second{ nullptr };
	Node* throwFor{ nullptr };
	int firstCalls{ 0 };
	int secondCalls{ 0 };
	std::function<void( Node* )> onChild;
};

} // namespace

UTEST( IdleSleep, offThreadInvalidationThatThrowsDoesNotStallLaterOnes ) {
	// An invalidate() that throws ends the batch: the rest stays queued, later requests apply.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle throw", WindowStyle::Hidden ),
					   idleSettings( Seconds( 30 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;
	auto* counter = new IdleCountingInvalidatorWidget();
	counter->setParent( scene->getRoot() );
	counter->first = Node::New();
	counter->first->setParent( counter );
	counter->second = Node::New();
	counter->second->setParent( counter );
	app.runFrame();
	const auto nothingDue = [&] { return !scene->getNextUpdateTime().everyFrame; };

	// Attaching the children invalidated them: count from here.
	counter->firstCalls = counter->secondCalls = 0;
	counter->throwFor = counter->first;
	std::thread worker( [&] {
		counter->first->invalidateDraw();
		counter->second->invalidateDraw();
	} );
	worker.join();
	bool threw = false;
	try {
		scene->update( Milliseconds( 16 ) );
	} catch ( const std::runtime_error& ) {
		threw = true;
	}
	EXPECT_TRUE( threw );

	// Whatever the batch had not reached is applied by the next update, and new requests too.
	std::thread again( [&] { counter->first->invalidateDraw(); } );
	again.join();
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 1, counter->firstCalls );
	EXPECT_EQ( 1, counter->secondCalls );
	EXPECT_TRUE( nothingDue() );
}

UTEST( IdleSleep, offThreadForgetRemovesANodeWaitingInTheRunningBatch ) {
	// The batch is taken from the queue as a whole: a worker forgetting a node the batch has not
	// reached yet, while it runs, removes it there.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle batch forget", WindowStyle::Hidden ),
					   idleSettings( Seconds( 30 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;
	auto* counter = new IdleCountingInvalidatorWidget();
	counter->setParent( scene->getRoot() );
	counter->first = Node::New();
	counter->first->setParent( counter );
	counter->second = Node::New();
	counter->second->setParent( counter );
	app.runFrame();

	// Attaching the children invalidated them: count from here.
	counter->firstCalls = counter->secondCalls = 0;
	std::thread worker( [&] {
		counter->first->invalidateDraw();
		counter->second->invalidateDraw();
	} );
	worker.join();
	// Whichever child the batch reaches first, another thread forgets the other one meanwhile.
	counter->onChild = [&]( Node* reached ) {
		counter->onChild = nullptr;
		Node* other = reached == counter->first ? counter->second : counter->first;
		std::thread forgetter(
			[other] { Scene::Private::OffThreadDrawInvalidations::forget( other ); } );
		forgetter.join();
	};
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 1, counter->firstCalls + counter->secondCalls );
}

UTEST( IdleSleep, offThreadForgetWaitsForTheNodeBeingApplied ) {
	// A worker destroying a node the main thread is invalidating from the queue waits for that
	// invalidation: Node::~Node() calls forget(), which must not return while the node is in use.
	UIApplication app( WindowSettings( 320, 240, "eepp - Idle forget", WindowStyle::Hidden ),
					   idleSettings( Seconds( 30 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;
	auto* slow = new IdleSlowInvalidatorWidget();
	slow->setParent( scene->getRoot() );
	slow->child = Node::New();
	slow->child->setParent( slow );
	app.runFrame();

	bool finishedWhenForgotten = false;
	std::thread worker( [&] {
		slow->child->invalidateDraw();
		slow->armed = true;
		std::unique_lock<std::mutex> lock( slow->mutex );
		slow->changed.wait( lock, [&] { return slow->applying; } );
		lock.unlock();
		Scene::Private::OffThreadDrawInvalidations::forget( slow->child );
		finishedWhenForgotten = slow->finished;
	} );
	// The worker queues the request before arming; apply it once it is armed.
	while ( !slow->armed )
		std::this_thread::yield();
	scene->update( Milliseconds( 16 ) );
	worker.join();
	EXPECT_TRUE( slow->finished.load() );
	EXPECT_TRUE( finishedWhenForgotten );
}

UTEST( IdleSleep, nodeDestroyedWhileOffThreadInvalidationsApplyIsSkipped ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Idle off-thread batch", WindowStyle::Hidden ),
		idleSettings( Milliseconds( 100 ) ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	Watchdog watchdog;
	auto* killer = new IdleChildKillingWidget();
	killer->setParent( scene->getRoot() );
	killer->first = new IdleOffThreadWidget();
	killer->first->setParent( killer );
	killer->second = new IdleOffThreadWidget();
	killer->second->setParent( killer );
	app.runFrame( UIApplication::FrameWait::Idle );
	app.runFrame( UIApplication::FrameWait::Idle );

	// Both children request on a worker; applying the first destroys the second, still queued in
	// the same batch. Under a memory checker, a stale request shows as an invalid read.
	Node* first = killer->first;
	Node* second = killer->second;
	std::thread worker( [&] {
		first->invalidateDraw();
		second->invalidateDraw();
	} );
	worker.join();
	killer->armed = true;
	scene->update( Milliseconds( 16 ) );
	killer->armed = false;
	EXPECT_EQ( 1, killer->childCalls );
	EXPECT_TRUE( ( killer->first == nullptr ) != ( killer->second == nullptr ) );
	app.runFrame( UIApplication::FrameWait::Idle );
}

UTEST( IdleSleep, offThreadEventDispatchIsReported ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Idle off-thread event", WindowStyle::Hidden ),
		idleSettings( Seconds( 30 ) ) );
	ASSERT_TRUE( app.getUI() != nullptr );
	LogCapture log;
	auto* widget = new IdleOffThreadWidget();
	widget->setParent( app.getUI()->getRoot() );
	std::atomic<int> calls{ 0 };
	widget->on( Event::OnValueChange, [&]( const Event* ) { ++calls; } );
	widget->sendCommonEvent( Event::OnValueChange );
	// Without listeners nothing runs on the worker, so nothing is reported.
	std::thread quiet( [&] { widget->sendCommonEvent( Event::OnClear ); } );
	quiet.join();
	EXPECT_FALSE( log.contains( "IdleOffThreadWidget" ) );
	std::thread worker( [&] { widget->sendCommonEvent( Event::OnValueChange ); } );
	worker.join();
	EXPECT_EQ( calls.load(), 2 );
	EXPECT_TRUE( log.contains( "IdleOffThreadWidget" ) );
}
