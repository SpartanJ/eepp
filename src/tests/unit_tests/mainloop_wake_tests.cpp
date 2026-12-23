#include "utest.h"
#include <atomic>
#include <chrono>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>
#include <thread>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

using SteadyClock = std::chrono::steady_clock;

/** Runs the loop the way an idle application does, with a long wait, until done() or the
 * timeout. Returns how long it took. */
template <typename Done>
std::chrono::milliseconds runIdleLoopUntil( UIApplication& app, Done done,
											std::chrono::milliseconds timeout ) {
	auto* input = app.getWindow()->getInput();
	auto* scene = app.getUI();
	const auto start = SteadyClock::now();
	const auto deadline = start + timeout;
	while ( !done() ) {
		const auto remaining =
			std::chrono::duration_cast<std::chrono::milliseconds>( deadline - SteadyClock::now() );
		if ( remaining.count() <= 0 )
			break;
		input->waitEvent( Milliseconds( static_cast<Int32>( remaining.count() ) ) );
		input->update();
		scene->update( Time::Zero );
	}
	return std::chrono::duration_cast<std::chrono::milliseconds>( SteadyClock::now() - start );
}

void settle( UIApplication& app ) {
	// Let window creation events pass, so they cannot stand in for the wake under test. Then wait
	// until the loop runs at its normal pace: macOS finalizes the windows of earlier tests on
	// its own threads, and the first turns of the run loop can block for seconds in a Core
	// Animation commit that waits for that teardown, which would be measured as a late wake.
	auto* input = app.getWindow()->getInput();
	const auto deadline = SteadyClock::now() + std::chrono::seconds( 15 );
	int quickPasses = 0;
	for ( int pass = 0; quickPasses < 5 && SteadyClock::now() < deadline; ++pass ) {
		const auto start = SteadyClock::now();
		input->update();
		app.getUI()->update( Time::Zero );
		input->waitEvent( Milliseconds( 10 ) );
		const bool quick = SteadyClock::now() - start < std::chrono::milliseconds( 100 );
		quickPasses = pass >= 5 && quick ? quickPasses + 1 : 0;
	}
	input->update();
}

} // namespace

UTEST( MainLoopWake, workerPostWakesIdleLoop ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Main Loop Wake Test", WindowStyle::Hidden ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	settle( app );

	// Twice: the second post comes after a processed frame and must wake again.
	for ( int round = 0; round < 2; ++round ) {
		std::atomic<bool> ran{ false };
		std::thread worker( [&] {
			Sys::sleep( Milliseconds( 50 ) );
			scene->runOnMainThread( [&] { ran = true; } );
		} );
		const auto elapsed =
			runIdleLoopUntil( app, [&] { return ran.load(); }, std::chrono::seconds( 3 ) );
		worker.join();
		EXPECT_TRUE( ran.load() );
		EXPECT_LT( elapsed.count(), 1000 );
	}
}

UTEST( MainLoopWake, burstOfWorkerPostsIsProcessedAndLaterPostsStillWake ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Main Loop Wake Burst Test", WindowStyle::Hidden ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	settle( app );

	constexpr int Posts = 10000;
	std::atomic<int> ran{ 0 };
	std::thread worker( [&] {
		for ( int i = 0; i < Posts; ++i )
			scene->runOnMainThread( [&] { ++ran; } );
	} );
	auto elapsed =
		runIdleLoopUntil( app, [&] { return ran.load() == Posts; }, std::chrono::seconds( 5 ) );
	worker.join();
	EXPECT_EQ( Posts, ran.load() );
	EXPECT_LT( elapsed.count(), 3000 );

	// The coalesced wake state was reset by the frames that processed the burst.
	std::atomic<bool> late{ false };
	std::thread lateWorker( [&] {
		Sys::sleep( Milliseconds( 50 ) );
		scene->runOnMainThread( [&] { late = true; } );
	} );
	elapsed = runIdleLoopUntil( app, [&] { return late.load(); }, std::chrono::seconds( 3 ) );
	lateWorker.join();
	EXPECT_TRUE( late.load() );
	EXPECT_LT( elapsed.count(), 1000 );
}
