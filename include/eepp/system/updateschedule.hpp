#ifndef EE_SYSTEM_UPDATESCHEDULE_HPP
#define EE_SYSTEM_UPDATESCHEDULE_HPP

#include <eepp/system/time.hpp>
#include <optional>

namespace EE { namespace System {

/** When a main loop must update again, as scenes report it (SceneManager::getNextUpdateTime())
 * and IdleWaiter::wait() uses it. Two separate facts, so that work paced by frames (a running
 * animation) does not hide a timer due before the next frame. */
struct UpdateSchedule {
	/** @return The time a timer reports once it is due (the smallest positive time): due now,
	 * but still a timer, so the loop runs the next update at once instead of pacing it by
	 * frames as it does Time::Zero. */
	static constexpr Time dueNow() { return Microseconds( 1 ); }

	/** @return A schedule of work updated every frame. */
	static UpdateSchedule frames() {
		UpdateSchedule schedule;
		schedule.everyFrame = true;
		return schedule;
	}

	/** @return A schedule of one timer, due in @p time (dueNow() when it is already due). */
	static UpdateSchedule timer( const Time& time ) {
		UpdateSchedule schedule;
		schedule.nextTimer = time > Time::Zero ? time : dueNow();
		return schedule;
	}

	/** Something needs updates at the frame rate (running animations), or is due now. The loop
	 * paces those by its frame interval. */
	bool everyFrame{ false };

	/** Time until the earliest timed work (timers, delays), measured when it was reported; no
	 * value for none. Always greater than zero. */
	std::optional<Time> nextTimer;

	/** Adds one deadline: Time::Zero for every frame, a positive time for a timer, no value for
	 * nothing. */
	UpdateSchedule& add( const std::optional<Time>& nextUpdate ) {
		if ( !nextUpdate )
			return *this;
		if ( *nextUpdate <= Time::Zero )
			everyFrame = true;
		else if ( !nextTimer || *nextUpdate < *nextTimer )
			nextTimer = *nextUpdate;
		return *this;
	}

	/** Adds another schedule. */
	UpdateSchedule& add( const UpdateSchedule& other ) {
		everyFrame |= other.everyFrame;
		if ( other.nextTimer )
			add( other.nextTimer );
		return *this;
	}

	/** @return Whether nothing is pending: the loop may wait for input indefinitely. */
	bool isEmpty() const { return !everyFrame && !nextTimer; }

	bool operator==( const UpdateSchedule& other ) const {
		return everyFrame == other.everyFrame && nextTimer == other.nextTimer;
	}

	bool operator!=( const UpdateSchedule& other ) const { return !( *this == other ); }
};

}} // namespace EE::System

#endif
