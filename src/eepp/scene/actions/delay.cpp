#include <eepp/core/memorymanager.hpp>
#include <eepp/scene/actions/delay.hpp>

namespace EE { namespace Scene { namespace Actions {

Delay* Delay::New( const Time& time ) {
	return eeNew( Delay, ( time ) );
}

void Delay::start() {
	mClock.restart();

	onStart();

	sendEvent( ActionType::OnStart );
}

void Delay::stop() {
	// 'Cause none of them can stop the time
	onStop();

	sendEvent( ActionType::OnStop );
}

void Delay::update( const Time& ) {}

bool Delay::isDone() {
	return mClock.getElapsedTime() >= mTime;
}

Float Delay::getCurrentProgress() {
	return !isDone() ? mClock.getElapsedTime().asMilliseconds() / mTime.asMilliseconds() : 1.f;
}

Time Delay::getTotalTime() {
	return mTime;
}

Action* Delay::clone() const {
	return New( mTime );
}

Action* Delay::reverse() const {
	return NULL; // or a time machine
}

void Delay::restart() {
	mClock.restart();
}

Delay::Delay( const Time& time ) : mTime( time ) {}

UpdateSchedule Delay::getNextUpdateTime() {
	// Due when the clock reaches the delay: the manager completes it in that update.
	const Time elapsed = mClock.getElapsedTime();
	return UpdateSchedule::timer( elapsed >= mTime ? Time::Zero : mTime - elapsed );
}

}}} // namespace EE::Scene::Actions
