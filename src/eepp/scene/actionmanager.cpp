#include <algorithm>
#include <eepp/config.hpp>
#include <eepp/core/memorymanager.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/node.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <optional>
#include <type_traits>
#include <vector>

#include <eepp/scene/realtimeupdate.hpp>

namespace EE { namespace Scene {

// The action whose update or OnDone runs on this thread: it must not be deleted under itself.
// The actions running on this thread, innermost first: an update nested in one, such as that of
// the scene its node moved to, does not run it again, and none is deleted while it runs.
// Each also knows the manager holding it now: its node, and the scene that held it, can be gone
// once it returns (destroyed by the update of the scene it moved to).
struct RunningAction {
	Action* action;
	const RunningAction* outer;
	mutable ActionManager* owner;
};
static thread_local const RunningAction* tRunningActions = nullptr;

static const RunningAction* findRunning( const Action* action ) {
	for ( const RunningAction* running = tRunningActions; running; running = running->outer )
		if ( running->action == action )
			return running;
	return nullptr;
}

static bool isRunning( const Action* action ) {
	return findRunning( action ) != nullptr;
}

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
		if ( const RunningAction* running = findRunning( action ) )
			running->owner = this;

		// One moved away during this update and back again is this manager's once more.
		if ( mHasMovedActions ) {
			mActionsMovedList.erase(
				std::remove_if( mActionsMovedList.begin(), mActionsMovedList.end(),
								[action]( const auto& moved ) { return moved.action == action; } ),
				mActionsMovedList.end() );
			mHasMovedActions = !mActionsMovedList.empty();
		}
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
	ScopedOp depth( [this] { ++mUpdateDepth; }, [this] { --mUpdateDepth; } );
	ActionList removeList;
	ActionList deferredRemoveList;

	// Copy the deferred remove list under lock to avoid data races during the loop.
	{
		Lock l( mMutex );
		if ( !mActionsRemoveList.empty() )
			deferredRemoveList = mActionsRemoveList;
	}

	Uint64 deferredRemovals = mDeferredRemovals;
	for ( size_t i = 0; i < count; i++ ) {
		Action* action = actions[i];

		// An action an earlier one removed in this update takes no further step.
		if ( deferredRemovals != mDeferredRemovals ) {
			Lock l( mMutex );
			deferredRemovals = mDeferredRemovals;
			deferredRemoveList = mActionsRemoveList;
		}

		if ( std::find( deferredRemoveList.begin(), deferredRemoveList.end(), action ) !=
			 deferredRemoveList.end() )
			continue;

		const auto findMoved = [this]( Action* moved ) -> std::optional<MovedAction> {
			if ( !mHasMovedActions )
				return std::nullopt;
			Lock l( mMutex );
			for ( const auto& entry : mActionsMovedList ) {
				if ( entry.action == moved )
					return entry;
			}
			return std::nullopt;
		};
		if ( findMoved( action ) || isRunning( action ) )
			continue;

		// Finished by this update or by one it is nested in: it stays in the list until the
		// outermost update removes it, and takes no further step.
		{
			Lock l( mMutex );
			if ( std::find( mFinishedInUpdate.begin(), mFinishedInUpdate.end(), action ) !=
				 mFinishedInUpdate.end() )
				continue;
		}

		// In a real-time update, an action added within the interval it covers (by the input
		// that ended a sleep) does not get the part before it existed (see RealTimeUpdate).
		Time actionTime = time;
		if ( action->mAddedAtUs != 0 ) {
			if ( const auto since = Private::RealTimeUpdate::timeSince( action->mAddedAtUs );
				 since && *since < actionTime )
				actionTime = *since;
			action->mAddedAtUs = 0;
		}
		const RunningAction running{ action, tRunningActions, this };
		tRunningActions = &running;
		action->update( actionTime );
		const bool done = action->isDone();
		if ( done ) {
			{
				Lock l( mMutex );
				mFinishedInUpdate.emplace_back( action );
			}
			action->sendEvent( Action::ActionType::OnDone );
		}
		tRunningActions = running.outer;

		// Moved while it ran: it finished here, so the manager that holds it now, wherever its
		// node went on to, does not run it again. Held by none, it goes.
		if ( findMoved( action ) || running.owner != this ) {
			ActionManager* owner = running.owner;
			if ( nullptr == owner || owner == this || !owner->ownsAction( action ) ) {
				eeSAFE_DELETE( action );
			} else if ( done || owner->isRemovalPending( action ) ) {
				// A removal asked of the owner while the action ran finishes now: that manager
				// may have no update due to finish it.
				owner->removeAction( action );
			}
			continue;
		}

		if ( done )
			removeList.emplace_back( action );
	}

	// Inside another update of this manager: the actions this one finished wait for the outer
	// update, which skips them and removes them once it ends.
	if ( mUpdateDepth > 1 ) {
		Lock l( mMutex );
		for ( Action* action : removeList ) {
			if ( std::find( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ) ==
				 mActionsRemoveList.end() ) {
				mActionsRemoveList.emplace_back( action );
				++mDeferredRemovals;
			}
		}
		return;
	}

	mUpdating = false;

	// Atomically get the list of deferred removals and clear the shared list.
	{
		Lock l( mMutex );
		deferredRemoveList.clear(); // Reuse the vector
		deferredRemoveList.swap( mActionsRemoveList );
		mActionsMovedList.clear();
		mHasMovedActions = false;
		mFinishedInUpdate.clear();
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

		// A running one is held by none now: its update deletes it once it returns.
		if ( const RunningAction* running = findRunning( action ) ) {
			running->owner = nullptr;
			continue;
		}
		eeSAFE_DELETE( action );
	}

	mActions.clear();
}

bool ActionManager::removeAction( Action* action ) {
	if ( NULL != action ) {
		Lock l( mMutex );

		// A running action is deleted once it returns, by the update that removes it next.
		if ( !mUpdating && !isRunning( action ) ) {
			auto actionIt = std::find( mActions.begin(), mActions.end(), action );

			if ( actionIt != mActions.end() ) {
				mActions.erase( actionIt );
				mActionsRemoveList.erase(
					std::remove( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ),
					mActionsRemoveList.end() );

				eeSAFE_DELETE( action );
			}
		} else if ( std::find( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ) ==
					mActionsRemoveList.end() ) {
			mActionsRemoveList.emplace_back( action );
			++mDeferredRemovals;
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

void ActionManager::moveActionsFromTarget( Node* target, ActionManager* destination ) {
	if ( destination == this )
		return;
	ActionList moved;
	{
		Lock l( mMutex );
		for ( auto it = mActions.begin(); it != mActions.end(); ) {
			Action* action = *it;
			// One already removed, or finished by the update running now, is left for this manager
			// to remove. One done before it ran, as a delay of no length is, goes with its node.
			if ( action->getTarget() != target ||
				 std::find( mFinishedInUpdate.begin(), mFinishedInUpdate.end(), action ) !=
					 mFinishedInUpdate.end() ||
				 std::find( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ) !=
					 mActionsRemoveList.end() ) {
				++it;
				continue;
			}
			it = mActions.erase( it );
			moved.emplace_back( action );
			if ( mUpdating ) {
				mActionsMovedList.push_back( { action, destination } );
				mHasMovedActions = true;
			}
		}
	}
	for ( Action* action : moved ) {
		if ( destination ) {
			destination->addAction( action );
		} else if ( const RunningAction* running = findRunning( action ) ) {
			// With no scene to go to, it goes; the running one, once its update returns.
			running->owner = nullptr;
		} else {
			Action* deleted = action;
			eeSAFE_DELETE( deleted );
		}
	}
}

bool ActionManager::isRemovalPending( Action* action ) {
	Lock l( mMutex );
	return std::find( mActionsRemoveList.begin(), mActionsRemoveList.end(), action ) !=
		   mActionsRemoveList.end();
}

bool ActionManager::ownsAction( Action* action ) {
	Lock l( mMutex );
	return std::find( mActions.begin(), mActions.end(), action ) != mActions.end();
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
