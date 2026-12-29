#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#if defined( __GNUC__ ) || defined( __clang__ )
#include <cxxabi.h>
#endif
#include <eepp/core/containers.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idleprivate.hpp>
#include <eepp/window/idlewaiter.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

namespace EE { namespace Window {

namespace {

Time roundUpToMilliseconds( const Time& time ) {
	// Backends wait in whole milliseconds and truncate: a shorter wait would return before the
	// deadline and spin until it is due.
	return Microseconds( ( time.asMicroseconds() + 999 ) / 1000 * 1000 );
}

Time roundToMilliseconds( const Time& time ) {
	return Microseconds( ( time.asMicroseconds() + 500 ) / 1000 * 1000 );
}

/** Zero waits in a row for timers already due, after which they wait a millisecond: a timer that
 * stays due (work that reports itself due without running) must not spin the loop. */
constexpr int MaxDueNowZeroWaits = 3;

// IdleKeepAwake: the count is read lock-free; it changes, with the epoch, under the mutex.
std::mutex sKeepAwakeMutex;
std::atomic<int> sKeepAwakeCount{ 0 };
Uint32 sKeepAwakeEpoch{ 0 };

enum class SleepOverride { None, Disabled, Enabled, Strict };

SleepOverride sleepOverride() {
	static const SleepOverride value = [] {
		const char* env = std::getenv( "EEPP_IDLE_SLEEP" );
		if ( env && 0 == std::strcmp( env, "0" ) )
			return SleepOverride::Disabled;
		if ( env && 0 == std::strcmp( env, "1" ) )
			return SleepOverride::Enabled;
		if ( env && 0 == std::strcmp( env, "strict" ) ) {
			Log::info( "IdleWaiter: strict sleep mode (EEPP_IDLE_SLEEP=strict): 1 s grace, no "
					   "sleep cap; code that polls without waking the loop stops updating" );
			return SleepOverride::Strict;
		}
		return SleepOverride::None;
	}();
	return value;
}

const Time StrictIdleGrace = Seconds( 1 );

// IdleDiagnostics state, main thread except the reported sets.
bool sCapExpired{ false };
Clock sWaitEnd;
const Window* sIdleVisibleWindow{ nullptr };

/** What a diagnostic was already reported for, by hash: checking allocates nothing, and the
 * first entries are stored inline. A hash collision only silences a duplicate warning. Any
 * thread. */
class ReportedSet {
  public:
	/** @return Whether @p key was not reported yet; records it. */
	bool first( std::size_t key ) {
		std::lock_guard<std::mutex> lock( mMutex );
		return mReported.insert( key ).second;
	}

	void clear() {
		std::lock_guard<std::mutex> lock( mMutex );
		// A typed empty set: assigning {} would only clear it and keep its storage.
		mReported = SmallUnorderedSet<std::size_t>();
	}

  private:
	std::mutex mMutex;
	SmallUnorderedSet<std::size_t> mReported;
};

ReportedSet sReportedPolledChanges;
ReportedSet sReportedOffThreadEvents;

std::string describeType( const std::type_info& type ) {
#if defined( __GNUC__ ) || defined( __clang__ )
	int status = 0;
	char* demangled = abi::__cxa_demangle( type.name(), nullptr, nullptr, &status );
	if ( demangled ) {
		std::string name( demangled );
		std::free( demangled );
		return name;
	}
#endif
	return type.name();
}

std::string describeNode( const std::type_info& type, const std::string& id ) {
	std::string name = describeType( type );
	if ( !id.empty() )
		name += " (id \"" + id + "\")";
	return name;
}

bool idleLogEnabled() {
	static const bool value = [] {
		const char* env = std::getenv( "EEPP_IDLE_LOG" );
		return env && 0 == std::strcmp( env, "1" );
	}();
	return value;
}

} // namespace

namespace Private {

IdleWindowVisibility::IdleWindowVisibility( const Window& window ) :
	mPrevious( sIdleVisibleWindow ) {
	sIdleVisibleWindow = &window;
}

IdleWindowVisibility::~IdleWindowVisibility() {
	sIdleVisibleWindow = mPrevious;
}

bool IdleWindowVisibility::isVisible( const Window& window ) {
	return sIdleVisibleWindow == &window || window.isVisible();
}

IdleKeepAwake::IdleKeepAwake( IdleKeepAwake&& other ) noexcept :
	mEpoch( other.mEpoch ), mActive( other.mActive ) {
	other.mActive = false;
}

IdleKeepAwake& IdleKeepAwake::operator=( IdleKeepAwake&& other ) noexcept {
	if ( this != &other ) {
		release();
		mEpoch = other.mEpoch;
		mActive = other.mActive;
		other.mActive = false;
	}
	return *this;
}

IdleKeepAwake::~IdleKeepAwake() {
	release();
}

void IdleKeepAwake::release() {
	if ( !mActive )
		return;
	mActive = false;
	std::lock_guard<std::mutex> lock( sKeepAwakeMutex );
	if ( mEpoch == sKeepAwakeEpoch )
		sKeepAwakeCount.fetch_sub( 1, std::memory_order_acq_rel );
}

IdleKeepAwake IdleKeepAwake::acquire() {
	IdleKeepAwake handle;
	handle.mActive = true;
	{
		std::lock_guard<std::mutex> lock( sKeepAwakeMutex );
		handle.mEpoch = sKeepAwakeEpoch;
		sKeepAwakeCount.fetch_add( 1, std::memory_order_acq_rel );
	}
	// A sleeping loop would not notice the request until something else wakes it.
	Input::tryWakeUpEventLoop();
	return handle;
}

bool IdleKeepAwake::isAnyActive() {
	return sKeepAwakeCount.load( std::memory_order_acquire ) > 0;
}

void IdleKeepAwake::clear() {
	std::lock_guard<std::mutex> lock( sKeepAwakeMutex );
	++sKeepAwakeEpoch;
	sKeepAwakeCount.store( 0, std::memory_order_release );
}

void IdleDiagnostics::recordWait( bool capExpired ) {
	sCapExpired = capExpired;
	sWaitEnd.restart();
}

void IdleDiagnostics::clear() {
	sCapExpired = false;
	sWaitEnd.restart();
	sReportedPolledChanges.clear();
	sReportedOffThreadEvents.clear();
}

bool IdleDiagnostics::isCapExpiredFrame( Input* input ) {
	// Input that arrived after the wait ended is a reason of its own to change the scene.
	return sCapExpired &&
		   ( !input || input->getElapsedSinceLastEvent() > sWaitEnd.getElapsedTime() );
}

void IdleDiagnostics::reportPolledChange( const std::type_info& type, const std::string& id ) {
	if ( !sReportedPolledChanges.first( type.hash_code() ) )
		return;
	Log::warning( "IdleWaiter: %s changed the scene in its scheduledUpdate() in a frame that ran "
				  "only because a sleep reached its cap (IdleWaiter::Settings::maxSleep): it "
				  "polls state that changed without waking the loop, so the change shows up late. "
				  "Wake the loop where the state changes (Node::runOnMainThread(), "
				  "Input::tryWakeUpEventLoop()) or schedule the work (setTimeout(), "
				  "runOnMainThread() with a delay). EEPP_IDLE_SLEEP=strict removes the cap to "
				  "reproduce it.",
				  describeNode( type, id ) );
}

void IdleDiagnostics::reportOffThreadEvent( const std::type_info& type, const std::string& id,
											unsigned eventType ) {
	if ( !sReportedOffThreadEvents.first( hashCombine( type.hash_code(), eventType ) ) )
		return;
	Log::warning( "IdleWaiter: %s dispatched event %u to its listeners from a thread other than "
				  "the main thread, so their callbacks ran on that thread. Scene nodes are "
				  "main-thread only: send the event from Node::runOnMainThread().",
				  describeNode( type, id ), eventType );
}

} // namespace Private

IdleWaiter::IdleWaiter() {}

IdleWaiter::IdleWaiter( const Settings& settings ) : mSettings( settings ) {}

const IdleWaiter::Settings& IdleWaiter::getSettings() const {
	return mSettings;
}

void IdleWaiter::setSettings( const Settings& settings ) {
	mSettings = settings;
}

void IdleWaiter::markActive() {
	mActivityClock.restart();
}

bool IdleWaiter::isSleeping() const {
	return mSleeping;
}

std::optional<Time> IdleWaiter::wait( Window* window, bool presented,
									  const UpdateSchedule& schedule, bool atMostOneFrame ) {
	Time idle = mActivityClock.getElapsedTime();
	bool focused = false;
	bool held = false;
	if ( Engine* engine = Engine::existsSingleton() ) {
		engine->forEachWindow( [&]( Window* appWindow ) {
			Input* input = appWindow->getInput();
			if ( nullptr == input )
				return;
			idle = eemin( idle, input->getElapsedSinceLastEvent() );
			held |= input->getPressTrigger() != 0;
			focused |= appWindow->isOpen() && appWindow->hasFocus();
		} );
	}
	const bool keptAwake = Private::IdleKeepAwake::isAnyActive();
	// Reasons to stay active by themselves, whatever the grace (a zero grace sleeps at once).
	const bool forcedActive = keptAwake || ( held && mSettings.heldButtonKeepsActive );
	if ( forcedActive ) {
		markActive();
		idle = Time::Zero;
	}

	bool enabled = mSettings.enabled;
	Time idleGrace = mSettings.idleGrace;
	switch ( sleepOverride() ) {
		case SleepOverride::None:
			break;
		case SleepOverride::Disabled:
			enabled = false;
			break;
		case SleepOverride::Enabled:
			enabled = true;
			break;
		case SleepOverride::Strict:
			enabled = true;
			idleGrace = eemin( idleGrace, StrictIdleGrace );
			break;
	}
	// Strict mode never caps a sleep: polling code then stops instead of running late. A plain
	// Time and a flag: GCC 13 reports a false -Wmaybe-uninitialized for an optional copied here.
	const bool capSleep =
		mSettings.maxSleep.has_value() && sleepOverride() != SleepOverride::Strict;
	const Time maxSleep = mSettings.maxSleep.value_or( Time::Zero );

	const bool wasSleeping = mSleeping;
	mSleeping =
		enabled && !forcedActive && idle >= idleGrace && ( mSettings.sleepWhenFocused || !focused );
	if ( idleLogEnabled() && wasSleeping != mSleeping ) {
		if ( mSleeping ) {
			Log::info( "IdleWaiter %p: sleeping after %.2f s without activity", (void*)this,
					   idle.asSeconds() );
		} else {
			const char* reason = keptAwake								   ? "keep-awake handle"
								 : held && mSettings.heldButtonKeepsActive ? "held mouse button"
								 : idle < idleGrace						   ? "input or markActive()"
								 : !enabled								   ? "sleep mode disabled"
																		   : "focused window";
			Log::info( "IdleWaiter %p: awake (%s)", (void*)this, reason );
		}
	}

	Time frameWait = focused ? mSettings.focusedWait : mSettings.unfocusedWait;
	if ( presented && window ) {
		const Uint32 frameRateLimit = window->getFrameRateLimit();
		if ( frameRateLimit > 0 ) {
			// In microseconds: the wait is rounded to the nearest whole millisecond below, as
			// backends wait, so the rate averages out at the limit instead of always overshooting
			// it.
			const Time frame = Microseconds( 1000000 / frameRateLimit );
			const Time elapsed = mFrameClock.getElapsedTime();
			frameWait = elapsed < frame ? frame - elapsed : Time::Zero;
		} else if ( !mSleeping ) {
			// An uncapped window can pace itself through a synchronized buffer swap.
			frameWait = Time::Zero;
		}
	}

	std::optional<Time> waitTime;
	bool capped = false;
	bool timerWait = false;
	if ( mSleeping ) {
		// Asleep: work that needs every frame gets the slow frame rate, and the next timer its
		// time; with neither, indefinitely.
		if ( schedule.everyFrame )
			waitTime = mSettings.unfocusedWait;
		if ( schedule.nextTimer && ( !waitTime || *schedule.nextTimer < *waitTime ) ) {
			waitTime = *schedule.nextTimer;
			timerWait = true;
		}
		if ( capSleep && ( !waitTime || maxSleep < *waitTime ) ) {
			waitTime = maxSleep;
			capped = true;
			timerWait = false;
		}
	} else {
		// Active: a timer before the next frame is served on time.
		waitTime = frameWait;
		if ( schedule.nextTimer && *schedule.nextTimer < frameWait ) {
			waitTime = *schedule.nextTimer;
			timerWait = true;
		}
	}
	// A host that must run again within a frame bounds every wait to one. Not a sleep cap: a
	// bounded wait that expires says nothing about polling code.
	if ( atMostOneFrame && ( !waitTime || *waitTime > frameWait ) ) {
		waitTime = frameWait;
		capped = false;
		timerWait = false;
	}
	// A timer already due runs in the next frame, without waiting, unless that keeps happening.
	const bool dueNow = timerWait && *waitTime <= UpdateSchedule::dueNow();
	mDueNowZeroWaits = dueNow ? mDueNowZeroWaits + 1 : 0;
	if ( dueNow && mDueNowZeroWaits <= MaxDueNowZeroWaits ) {
		waitTime = Time::Zero;
	} else if ( waitTime && timerWait ) {
		waitTime = roundUpToMilliseconds( *waitTime );
		// Event waits can end a little early (Windows returns from a 1 ms wait at once): a frame
		// that wakes just before its timer is due finds nothing to do and waits again, spinning
		// until the timer is due. Waiting a millisecond past it fires the timer in one frame.
		*waitTime += Milliseconds( 1 );
	} else if ( waitTime ) {
		// Frame pacing and sleep waits: the nearest whole millisecond.
		waitTime = roundToMilliseconds( *waitTime );
	}
	// The frame bound holds after rounding too: a timer just under a frame away rounds up past
	// it (99.5 ms waits 101 ms). Bounded as a frame wait is rounded.
	if ( atMostOneFrame && waitTime ) {
		const Time frameBound = roundToMilliseconds( frameWait );
		if ( *waitTime > frameBound )
			waitTime = frameBound;
	}
	// A wake requested since the last wait can announce work this frame did not see, whose wake
	// event an input frame already consumed: an event injected into a window whose input frame
	// had run, or work a hosted loop (TrayLoop) queued. Run the next frame now instead of
	// sleeping on it.
	if ( Private::consumeWakeUpRequest() || Private::isWakeUpPending() )
		waitTime = Time::Zero;

	Clock sleepClock;
	bool capExpired = false;
	if ( !waitTime || *waitTime > Time::Zero ) {
		if ( window && window->getInput() ) {
			// Time::Zero waits indefinitely.
			window->getInput()->waitEvent( waitTime ? *waitTime : Time::Zero );
			// The next input frame processes everything submitted before it, so requests that
			// arrived during the wait are served.
			const bool woken = Private::consumeWakeUpRequest();
			// Nothing but the cap ended it: no wake-up is queued and it lasted the whole cap
			// (backends wait in whole milliseconds and may return a little early).
			capExpired = capped && !woken && !Private::isWakeUpPending() &&
						 sleepClock.getElapsedTime() + Milliseconds( 2 ) >= *waitTime;
		} else {
			// Nothing can interrupt this wait: keep it short.
			const Time cap = mSleeping ? mSettings.unfocusedWait : mSettings.focusedWait;
			Sys::sleep( waitTime ? eemin( *waitTime, cap ) : cap );
			Private::consumeWakeUpRequest();
		}
	}
	Private::IdleDiagnostics::recordWait( capExpired );
	if ( idleLogEnabled() && mSleeping ) {
		Log::info( "IdleWaiter %p: slept %.1f ms (limit %s)", (void*)this,
				   sleepClock.getElapsedTime().asMilliseconds(),
				   waitTime ? waitTime->toString().c_str() : "none" );
	}
	mFrameClock.restart();
	return waitTime;
}

}} // namespace EE::Window
