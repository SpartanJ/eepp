#include <algorithm>
#include <eepp/core.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/scene/actionmanager.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>

#include <eepp/scene/realtimeupdate.hpp>

namespace EE { namespace Scene {

ActionManager* ActionManager::New() {
	return eeNew( ActionManager, () );
}

ActionManager::ActionManager() : mUpdating( false ) {}

ActionManager::~ActionManager() {
	clear();
}

void ActionManager::addAction( Action* action ) {
	{
		Lock l( mMutex );

		if ( std::find( mActions.begin(), mActions.end(), action ) != mActions.end() )
			return;

		action->mAddedAtUs = Private::RealTimeUpdate::now();
		mActions.emplace_back( action );
	}

	// Work posted from another thread (runOnMainThread(), MainThreadExecutor, ...) must not wait
	// for the loop's next timeout. The main thread itself is awake and sees the action this tick.
	if ( !Window::Engine::isMainThread() )
		Window::Input::tryWakeUpEventLoop();
}

Action* ActionManager::getActionByTag( const Action::UniqueID& tag ) {
	Lock l( mMutex );

	for ( auto it = mActions.begin(); it != mActions.end(); ++it ) {
		Action* action = *it;

		if ( action->getTag() == tag )
			return action;
	}

	return NULL;
}

Action* ActionManager::getActionByTagFromTarget( Node* target, const Action::UniqueID& tag,
												 bool mustBePending ) {
	Lock l( mMutex );

	for ( Action* action : mActions ) {
		if ( action->getTarget() == target && action->getTag() == tag &&
			 ( !mustBePending || !action->isDone() ) )
			return action;
	}

	return NULL;
}

std::vector<Action*> ActionManager::getActionsFromTarget( Node* target ) {
	Lock l( mMutex );

	std::vector<Action*> actions;

	for ( auto it = mActions.begin(); it != mActions.end(); ++it ) {
		Action* action = *it;

		if ( action->getTarget() == target )
			actions.emplace_back( action );
	}

	return actions;
}

std::vector<Action*> ActionManager::getActionsByTagFromTarget( Node* target,
															   const Action::UniqueID& tag ) {
	Lock l( mMutex );
	std::vector<Action*> actions;

	for ( auto it = mActions.begin(); it != mActions.end(); ++it ) {
		Action* action = *it;

		if ( action->getTarget() == target && action->getTag() == tag )
			actions.emplace_back( action );
	}

	return actions;
}

void ActionManager::getActionsByTagFromTarget( Node* target, const Action::UniqueID& tag,
											   SmallVector<Action*, 4>& actions ) {
	Lock l( mMutex );
	for ( Action* action : mActions ) {
		if ( action->getTarget() == target && action->getTag() == tag )
			actions.emplace_back( action );
	}
}

bool ActionManager::removeActionByTag( const Action::UniqueID& tag ) {
	return removeAction( getActionByTag( tag ) );
}

bool ActionManager::removeActionsByTagFromTarget( Node* target, const Action::UniqueID& tag ) {
	ActionList removeList;

	{
		Lock l( mMutex );
		for ( auto it = mActions.begin(); it != mActions.end(); ++it ) {
			Action* action = *it;

			if ( action->getTarget() == target && action->getTag() == tag ) {
				removeList.emplace_back( *it );
			}
		}
	}

	for ( auto it = removeList.begin(); it != removeList.end(); ++it )
		removeAction( *it );

	return !removeList.empty();
}

void ActionManager::update( const Time& time, Action** actions, size_t count ) {
	Private::RealTimeUpdate::UpdatingActions updating( this );
	ActionList removeList;
	ActionList deferredRemoveList;

	// Copy the deferred remove list under lock to avoid data races during the loop.
	{
		Lock l( mMutex );
		if ( !mActionsRemoveList.empty() )
			deferredRemoveList = mActionsRemoveList;
	}

	for ( size_t i = 0; i < count; i++ ) {
		Action* action = actions[i];

		if ( std::find( deferredRemoveList.begin(), deferredRemoveList.end(), action ) !=
			 deferredRemoveList.end() )
			continue;

		// In a real-time update, an action added within the interval it covers (by the input
		// that ended a sleep) does not get the part before it existed (see RealTimeUpdate).
		Time actionTime = time;
		if ( action->mAddedAtUs != 0 ) {
			if ( const auto since = Private::RealTimeUpdate::timeSince( action->mAddedAtUs );
				 since && *since < actionTime )
				actionTime = *since;
			action->mAddedAtUs = 0;
		}
		action->update( actionTime );

		if ( action->isDone() ) {
			action->sendEvent( Action::ActionType::OnDone );

			removeList.emplace_back( action );
		}
	}

	mUpdating = false;

	// Atomically get the list of deferred removals and clear the shared list.
	{
		Lock l( mMutex );
		deferredRemoveList.clear(); // Reuse the vector
		deferredRemoveList.swap( mActionsRemoveList );
	}

	// Process actions that were queued for removal.
	for ( auto it = deferredRemoveList.begin(); it != deferredRemoveList.end(); ++it )
		removeAction( *it );

	// Process actions that finished during this update.
	for ( auto it = removeList.begin(); it != removeList.end(); ++it )
		removeAction( *it );
}

void ActionManager::update( const Time& time ) {
	if ( isEmpty() )
		return;

	mUpdating = true;
	size_t size;

	{
		Lock l( mMutex );
		size = mActions.size();
	}

	// Actions can be added during action updates, we need to only iterate the current actions
	ActionList actions;
	{
		Lock l( mMutex );
		actions = mActions;
	}
	update( time, actions.data(), size );
}

UpdateSchedule ActionManager::getNextUpdateTime() {
	Lock l( mMutex );
	UpdateSchedule schedule;
	// Every action: one that needs every frame must not hide an earlier timer.
	for ( Action* action : mActions ) {
		// Removed at the next update without being updated again.
		if ( std::find( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ) !=
			 mActionsRemoveList.end() )
			continue;
		schedule.add( action->getNextUpdateTime() );
	}
	return schedule;
}

std::size_t ActionManager::count() const {
	Lock l( mMutex );
	return mActions.size();
}

bool ActionManager::isEmpty() const {
	Lock l( mMutex );
	return mActions.empty();
}

void ActionManager::clear() {
	Lock l( mMutex );

	for ( auto it = mActions.begin(); it != mActions.end(); ++it ) {
		Action* action = *it;

		eeSAFE_DELETE( action );
	}

	mActions.clear();
}

bool ActionManager::removeAction( Action* action ) {
	if ( NULL != action ) {
		Lock l( mMutex );

		if ( !mUpdating ) {
			auto actionIt = std::find( mActions.begin(), mActions.end(), action );

			if ( actionIt != mActions.end() ) {
				mActions.erase( actionIt );

				eeSAFE_DELETE( action );
			}
		} else if ( std::find( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ) ==
					mActionsRemoveList.end() ) {
			mActionsRemoveList.emplace_back( action );
		}

		return true;
	}

	return false;
}

bool ActionManager::removeActions( const std::vector<Action*>& actions ) {
	size_t removed = 0;
	for ( auto& action : actions ) {
		if ( removeAction( action ) )
			removed++;
	}
	return removed == actions.size();
}

bool ActionManager::removeAllActionsFromTarget( Node* target ) {
	ActionList removeList;

	{
		Lock l( mMutex );
		for ( auto it = mActions.begin(); it != mActions.end(); ++it ) {
			Action* action = *it;

			if ( action->getTarget() == target ) {
				removeList.emplace_back( *it );
			}
		}
	}

	for ( auto it = removeList.begin(); it != removeList.end(); ++it )
		removeAction( *it );

	return !removeList.empty();
}

}} // namespace EE::Scene
