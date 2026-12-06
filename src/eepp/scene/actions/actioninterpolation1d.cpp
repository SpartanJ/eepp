#include <eepp/scene/actions/actioninterpolation1d.hpp>
#include <eepp/scene/node.hpp>

namespace EE { namespace Scene { namespace Actions {

ActionInterpolation1d::ActionInterpolation1d() {}

void ActionInterpolation1d::setInterpolation( Interpolation1d interpolation ) {
	mInterpolation = interpolation;
}

void ActionInterpolation1d::start() {
	mInterpolation.start();

	onStart();

	sendEvent( ActionType::OnStart );
}

void ActionInterpolation1d::stop() {
	mInterpolation.stop();

	onStop();

	sendEvent( ActionType::OnStop );
}

void ActionInterpolation1d::update( const Time& time ) {
	mInterpolation.update( time );

	onUpdate( time );
}

bool ActionInterpolation1d::isDone() {
	return mInterpolation.ended();
}

Float ActionInterpolation1d::getCurrentProgress() {
	return mInterpolation.getCurrentProgress();
}

Time ActionInterpolation1d::getTotalTime() {
	return mInterpolation.getDuration();
}

Interpolation1d* ActionInterpolation1d::getInterpolation() {
	return &mInterpolation;
}

UpdateSchedule ActionInterpolation1d::getNextUpdateTime() {
	// Finished: the next update completes it.
	if ( isDone() )
		return UpdateSchedule::timer( UpdateSchedule::dueNow() );
	// Stopped (paused) interpolations wait for start().
	if ( !mInterpolation.isEnabled() )
		return {};
	return UpdateSchedule::frames();
}

}}} // namespace EE::Scene::Actions
