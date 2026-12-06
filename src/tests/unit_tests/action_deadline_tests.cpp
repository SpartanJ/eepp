#include "utest.h"
#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/actions/delay.hpp>
#include <eepp/scene/actions/fade.hpp>
#include <eepp/scene/actions/runnable.hpp>
#include <eepp/scene/actions/sequence.hpp>
#include <eepp/scene/actions/spawn.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/css/stylesheetpropertyanimation.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/window.hpp>
#include <vector>

using namespace EE;
using namespace EE::Scene;
using namespace EE::Scene::Actions;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

UIApplication::Settings testSettings() {
	return UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 );
}

/** The deadline is due within (max - slack, max]: the time since it was scheduled is unknown but
 * small. */
bool dueWithin( const std::optional<Time>& next, Time max, Time slack = Milliseconds( 150 ) ) {
	return next && *next <= max && *next > max - slack;
}

/** A scene schedule with only a timer, due within ( max - slack, max ]. */
bool dueWithin( const UpdateSchedule& schedule, Time max, Time slack = Milliseconds( 150 ) ) {
	return !schedule.everyFrame && dueWithin( schedule.nextTimer, max, slack );
}

/** Sleeps until Clock, which actions measure with, says @p time has passed: Sys::sleep() may
 * return a little early by that clock (Windows). */
void sleepFor( const Time& time ) {
	Clock clock;
	while ( clock.getElapsedTime() < time )
		Sys::sleep( Milliseconds( 1 ) );
}

/** Settles the scene: its first updates lay out, style and run start-up actions. */
void settle( UISceneNode* scene ) {
	for ( int i = 0; i < 5; ++i )
		scene->update( Milliseconds( 16 ) );
}

class StepAction : public Action {
  public:
	void start() override {}
	void stop() override {}
	void update( const Time& ) override {}
	bool isDone() override { return false; }
	Float getCurrentProgress() override { return 0.f; }
	Time getTotalTime() override { return Seconds( 1 ); }
};

} // namespace

UTEST( ActionDeadline, delayAndRunnableReportTheTimeLeft ) {
	Delay* delay = Delay::New( Milliseconds( 500 ) );
	delay->start();
	EXPECT_TRUE( dueWithin( delay->getNextUpdateTime(), Milliseconds( 500 ) ) );
	sleepFor( Milliseconds( 200 ) );
	EXPECT_TRUE( dueWithin( delay->getNextUpdateTime(), Milliseconds( 300 ) ) );
	sleepFor( Milliseconds( 350 ) );
	EXPECT_TRUE( delay->getNextUpdateTime() == UpdateSchedule::timer( UpdateSchedule::dueNow() ) );
	eeDelete( delay );

	int calls = 0;
	Runnable* runnable = Runnable::New( [&] { ++calls; }, Milliseconds( 300 ) );
	runnable->start();
	EXPECT_TRUE( dueWithin( runnable->getNextUpdateTime(), Milliseconds( 300 ) ) );
	sleepFor( Milliseconds( 320 ) );
	EXPECT_TRUE( runnable->getNextUpdateTime() ==
				 UpdateSchedule::timer( UpdateSchedule::dueNow() ) );
	runnable->update( Time::Zero );
	EXPECT_EQ( 1, calls );
	// Called: due at once to be completed and removed.
	EXPECT_TRUE( runnable->getNextUpdateTime() ==
				 UpdateSchedule::timer( UpdateSchedule::dueNow() ) );
	eeDelete( runnable );

	// Without a callback it completes when its delay passes, not at once.
	Runnable* empty = Runnable::New( {}, Seconds( 10 ) );
	empty->start();
	empty->update( Time::Zero );
	EXPECT_FALSE( empty->isDone() );
	EXPECT_TRUE( dueWithin( empty->getNextUpdateTime(), Seconds( 10 ) ) );
	eeDelete( empty );

	// A looping runnable is due again one period after each call.
	Runnable* interval = Runnable::New( [&] { ++calls; }, Milliseconds( 250 ), true );
	interval->start();
	sleepFor( Milliseconds( 270 ) );
	interval->update( Time::Zero );
	EXPECT_EQ( 2, calls );
	EXPECT_TRUE( dueWithin( interval->getNextUpdateTime(), Milliseconds( 250 ) ) );
	eeDelete( interval );
}

UTEST( ActionDeadline, unknownActionsNeedEveryFrame ) {
	StepAction action;
	EXPECT_TRUE( action.getNextUpdateTime() == UpdateSchedule::frames() );
	// Combining keeps both facts.
	UpdateSchedule schedule;
	EXPECT_TRUE( schedule.isEmpty() );
	schedule.add( UpdateSchedule::timer( Seconds( 2 ) ) )
		.add( UpdateSchedule::timer( Seconds( 1 ) ) );
	EXPECT_TRUE( schedule.nextTimer == Seconds( 1 ) );
	EXPECT_FALSE( schedule.everyFrame );
	schedule.add( UpdateSchedule::frames() );
	EXPECT_TRUE( schedule.everyFrame );
	EXPECT_TRUE( schedule.nextTimer == Seconds( 1 ) );
}

UTEST( ActionDeadline, animationsCompositesAndScenes ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Action deadlines", WindowStyle::Hidden ),
					   testSettings() );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	auto* widget = UIWidget::New();
	widget->setParent( scene->getRoot() );
	settle( scene );
	// Nothing scheduled: the loop may wait for input indefinitely.
	EXPECT_TRUE( SceneManager::instance()->getNextUpdateTime().isEmpty() );

	// A running animation needs every frame; a stopped one nothing.
	auto* fade = Fade::New( 0.f, 1.f, Seconds( 10 ) );
	widget->runAction( fade );
	EXPECT_TRUE( fade->getNextUpdateTime() == UpdateSchedule::frames() );
	EXPECT_TRUE( SceneManager::instance()->getNextUpdateTime().everyFrame );
	// A timer is reported next to it instead of being hidden by it.
	widget->setTimeout( [] {}, Milliseconds( 300 ) );
	{
		const auto schedule = SceneManager::instance()->getNextUpdateTime();
		EXPECT_TRUE( schedule.everyFrame );
		EXPECT_TRUE( dueWithin( schedule.nextTimer, Milliseconds( 300 ) ) );
	}
	widget->removeActions( widget->getActions() );
	widget->runAction( fade = Fade::New( 0.f, 1.f, Seconds( 10 ) ) );
	fade->stop();
	EXPECT_TRUE( fade->getNextUpdateTime().isEmpty() );
	EXPECT_TRUE( SceneManager::instance()->getNextUpdateTime().isEmpty() );
	widget->removeAction( fade );
	scene->update( Milliseconds( 16 ) );

	// A sequence waits for its current step; a spawn for its earliest pending child.
	auto* sequence = Sequence::New( Delay::New( Milliseconds( 400 ) ),
									Fade::New( 0.f, 1.f, Milliseconds( 100 ) ) );
	widget->runAction( sequence );
	EXPECT_TRUE( dueWithin( sequence->getNextUpdateTime(), Milliseconds( 400 ) ) );
	widget->removeAction( sequence );
	auto* spawn =
		Spawn::New( Delay::New( Milliseconds( 300 ) ), Delay::New( Milliseconds( 800 ) ) );
	widget->runAction( spawn );
	EXPECT_TRUE( dueWithin( spawn->getNextUpdateTime(), Milliseconds( 300 ) ) );
	sleepFor( Milliseconds( 320 ) );
	spawn->update( Time::Zero );
	EXPECT_TRUE( dueWithin( spawn->getNextUpdateTime(), Milliseconds( 480 ) ) );
	widget->removeAction( spawn );
	// An animation in a spawn does not hide a timer beside it.
	auto* mixed =
		Spawn::New( Fade::New( 0.f, 1.f, Seconds( 10 ) ), Delay::New( Milliseconds( 300 ) ) );
	widget->runAction( mixed );
	{
		const auto schedule = mixed->getNextUpdateTime();
		EXPECT_TRUE( schedule.everyFrame );
		EXPECT_TRUE( dueWithin( schedule.nextTimer, Milliseconds( 300 ) ) );
	}
	widget->removeAction( mixed );
	scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( SceneManager::instance()->getNextUpdateTime().isEmpty() );

	// Timers and posted work reach the scene manager.
	bool fired = false;
	widget->setTimeout( [&] { fired = true; }, Seconds( 2 ) );
	EXPECT_TRUE( dueWithin( SceneManager::instance()->getNextUpdateTime(), Seconds( 2 ) ) );
	widget->runOnMainThread( [] {} );
	// Posted work is a timer due now: the next update runs it at once, without frame pacing.
	{
		const auto schedule = SceneManager::instance()->getNextUpdateTime();
		EXPECT_FALSE( schedule.everyFrame );
		EXPECT_TRUE( schedule.nextTimer == UpdateSchedule::dueNow() );
	}
	scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( dueWithin( SceneManager::instance()->getNextUpdateTime(), Seconds( 2 ) ) );
	EXPECT_FALSE( fired );

	// Pending layout work is due at once.
	widget->setPixelsSize( 50, 50 );
	scene->getRoot()->asType<UIWidget>()->setLayoutWidthPolicy( SizePolicy::MatchParent );
	widget->setLayoutMargin( Rectf( 1, 1, 1, 1 ) );
	scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( dueWithin( SceneManager::instance()->getNextUpdateTime(), Seconds( 2 ) ) );
}

UTEST( ActionDeadline, cssAnimationDelayAndPause ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - CSS animation deadlines", WindowStyle::Hidden ),
		testSettings() );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox id="parent">
			<style>
				@keyframes fadein {
					from { opacity: 0; }
					to { opacity: 1; }
				}
				#delayed { animation: fadein 1s 3s; }
				#paused { animation: fadein 1s infinite paused; }
				#resumed { animation: fadein 200ms paused; }
				#late { animation: fadein 400ms paused; }
			</style>
			<widget id="delayed" />
			<widget id="paused" />
			<widget id="resumed" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	settle( scene );
	// The delayed animation sleeps through its animation-delay; the paused one needs nothing.
	const auto next = SceneManager::instance()->getNextUpdateTime();
	EXPECT_TRUE( dueWithin( next, Seconds( 3 ), Milliseconds( 300 ) ) );

	// One update spanning the rest of the delay starts the animation where it should be.
	scene->update( Seconds( 3 ) + Milliseconds( 100 ) );
	auto actions = scene->getActionManager()->getActionsFromTarget( root->find( "delayed" ) );
	ASSERT_EQ( actions.size(), 1u );
	// 100 ms of the 1 s animation ran, not the whole update.
	EXPECT_NEAR( actions[0]->getCurrentProgress(), 0.1f + 0.08f, 0.05f );
	EXPECT_TRUE( SceneManager::instance()->getNextUpdateTime().everyFrame );

	// A paused animation resumed by the input that ends a sleep counts from its resume, not
	// from the start of the interval the real-time update covers.
	auto resumedActions =
		scene->getActionManager()->getActionsFromTarget( root->find( "resumed" ) );
	ASSERT_EQ( resumedActions.size(), 1u );
	auto* resumed = static_cast<StyleSheetPropertyAnimation*>( resumedActions[0] );
	auto* manager = SceneManager::instance();
	manager->update();
	sleepFor( Milliseconds( 320 ) );
	resumed->setPaused( false );
	manager->update();
	// A finished animation is removed (and deleted) by that update.
	resumedActions = scene->getActionManager()->getActionsFromTarget( root->find( "resumed" ) );
	ASSERT_EQ( resumedActions.size(), 1u );
	EXPECT_LT( resumedActions[0]->getCurrentProgress(), 0.5f );

	// Added and resumed in the same interval, after part of it went by: the later of the two
	// bounds the time it gets, which is not cut twice.
	manager->update();
	sleepFor( Milliseconds( 150 ) );
	auto* late = UIWidget::New();
	late->setId( "late" );
	late->setParent( root );
	late->reloadStyle( true );
	auto lateActions = scene->getActionManager()->getActionsFromTarget( late );
	ASSERT_EQ( lateActions.size(), 1u );
	static_cast<StyleSheetPropertyAnimation*>( lateActions[0] )->setPaused( false );
	sleepFor( Milliseconds( 90 ) );
	manager->update();
	lateActions = scene->getActionManager()->getActionsFromTarget( late );
	ASSERT_EQ( lateActions.size(), 1u );
	// About 90 ms of 400 ms (more on a slow machine, never the 150 ms before it was added).
	EXPECT_GT( lateActions[0]->getCurrentProgress(), 0.15f );
	EXPECT_LT( lateActions[0]->getCurrentProgress(), 0.5f );
}

UTEST( ActionDeadline, embeddedScenesAndLateLayoutWaiters ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Embedded deadlines", WindowStyle::Hidden ),
					   testSettings() );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );

	// An embedded scene (a web view's document) is updated by its host's widgets, so its timers
	// are the host's deadlines.
	auto* embedded = UISceneNode::New();
	embedded->setParent( scene->getRoot() );
	auto* inner = UIWidget::New();
	inner->setParent( embedded->getRoot() );
	settle( scene );
	settle( embedded );
	EXPECT_TRUE( SceneManager::instance()->getNextUpdateTime().isEmpty() );
	inner->runOnMainThread( [] {}, Milliseconds( 300 ) );
	EXPECT_TRUE( dueWithin( scene->getNextUpdateTime(), Milliseconds( 300 ) ) );
	EXPECT_TRUE( dueWithin( SceneManager::instance()->getNextUpdateTime(), Milliseconds( 300 ) ) );
	inner->removeActions( inner->getActions() );
	settle( embedded );

	// A waiter added to a settled scene, also by another waiter's callback, is due at once.
	settle( scene );
	ASSERT_TRUE( scene->isStyleAndLayoutReady() );
	EXPECT_TRUE( scene->getNextUpdateTime().isEmpty() );
	int served = 0;
	// Connections disconnect when destroyed.
	std::vector<EventConnection> waiters;
	waiters.reserve( 2 );
	waiters.emplace_back( scene->onLayoutReady( [&] {
		++served;
		waiters.emplace_back( scene->onLayoutReady( [&] { ++served; } ) );
	} ) );
	EXPECT_TRUE( scene->getNextUpdateTime().everyFrame );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 1, served );
	EXPECT_TRUE( scene->getNextUpdateTime().everyFrame );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 2, served );
	EXPECT_TRUE( scene->getNextUpdateTime().isEmpty() );

	// A persistent listener of a settled scene is not pending work.
	EventConnection listener = scene->connect( Event::OnLayoutReady, []( const Event* ) {} );
	scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( scene->hasEventsOfType( Event::OnLayoutReady ) );
	EXPECT_TRUE( scene->getNextUpdateTime().isEmpty() );
}

UTEST( ActionDeadline, manualStepsInsideARealTimeUpdateKeepTheirTime ) {
	// The real-time interval applies to the scene's own actions, not to another ActionManager a
	// callback steps by hand during the update.
	UIApplication app( WindowSettings( 320, 240, "eepp - Action manual step", WindowStyle::Hidden ),
					   testSettings() );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	settle( scene );
	auto* target = UIWidget::New();
	target->setParent( scene->getRoot() );

	Float progress = -1.f;
	auto ready = scene->onLayoutReady( [&] {
		if ( progress >= 0.f )
			return;
		ActionManager* own = ActionManager::New();
		auto* fade = Fade::New( 0.f, 1.f, Milliseconds( 500 ) );
		fade->setTarget( target );
		fade->start();
		own->addAction( fade );
		own->update( Milliseconds( 100 ) );
		progress = fade->getCurrentProgress();
		eeDelete( own );
	} );
	target->invalidateDraw();
	SceneManager::instance()->update();
	ready.disconnect();
	EXPECT_NEAR( 0.2f, progress, 0.01f );
}

UTEST( ActionDeadline, actionAddedAfterAWaitCountsFromItsStart ) {
	UIApplication app( WindowSettings( 320, 240, "eepp - Action start", WindowStyle::Hidden ),
					   testSettings() );
	auto* scene = app.getUI();
	ASSERT_TRUE( scene != nullptr );
	auto* widget = UIWidget::New();
	widget->setParent( scene->getRoot() );
	settle( scene );
	auto* manager = SceneManager::instance();

	// A loop slept 300 ms; the input that woke it started an animation. The real-time update's
	// elapsed time covers the sleep, but the animation only existed for the end of it.
	manager->update();
	sleepFor( Milliseconds( 300 ) );
	auto* fade = Fade::New( 0.f, 1.f, Milliseconds( 200 ) );
	widget->runAction( fade );
	manager->update();
	EXPECT_FALSE( fade->isDone() );
	EXPECT_LT( fade->getCurrentProgress(), 0.5f );
	widget->removeAction( fade );

	// The same in a window created after the sleep: its scene has never been updated.
	auto* secondary = app.createWindow(
		WindowSettings( 320, 240, "eepp - Action start secondary", WindowStyle::Hidden ) );
	ASSERT_TRUE( secondary != nullptr );
	auto* secondaryWidget = UIWidget::New();
	secondaryWidget->setParent( secondary->getRoot() );
	manager->update();
	sleepFor( Milliseconds( 300 ) );
	auto* secondaryFade = Fade::New( 0.f, 1.f, Milliseconds( 200 ) );
	secondaryWidget->runAction( secondaryFade );
	manager->update();
	EXPECT_FALSE( secondaryFade->isDone() );
	EXPECT_LT( secondaryFade->getCurrentProgress(), 0.5f );
	secondaryWidget->removeAction( secondaryFade );

	// A caller that steps with its own elapsed time keeps it, whatever the wall clock did.
	scene->update( Milliseconds( 16 ) );
	sleepFor( Milliseconds( 70 ) );
	auto* stepped = Fade::New( 0.f, 1.f, Milliseconds( 500 ) );
	widget->runAction( stepped );
	scene->update( Milliseconds( 100 ) );
	EXPECT_NEAR( 0.2f, stepped->getCurrentProgress(), 0.01f );
	widget->removeAction( stepped );

	auto* fadeOut = Fade::New( 1.f, 0.f, Milliseconds( 500 ) );
	widget->runAction( fadeOut );
	scene->update( Seconds( 1 ) );
	EXPECT_GE( fadeOut->getCurrentProgress(), 1.f );
	widget->removeAction( fadeOut );
}
