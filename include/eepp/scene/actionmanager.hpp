#ifndef EE_SCENEACTIONMANAGER_HPP
#define EE_SCENEACTIONMANAGER_HPP

#include <atomic>
#include <eepp/config.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/system/mutex.hpp>
#include <eepp/system/time.hpp>
#include <eepp/system/updateschedule.hpp>
#include <optional>
#include <vector>
using namespace EE::System;

namespace EE { namespace Scene {

class Action;
class Node;

class EE_API ActionManager {
  public:
	static ActionManager* New();

	ActionManager();

	~ActionManager();

	void addAction( Action* action );

	Action* getActionByTag( const Action::UniqueID& tag );

	Action* getActionByTagFromTarget( Node* target, const Action::UniqueID& tag,
									  bool mustBePending = false );

	bool removeActionByTag( const Action::UniqueID& tag );

	bool removeAction( Action* action );

	bool removeActions( const std::vector<EE::Scene::Action*>& actions );

	bool removeAllActionsFromTarget( Node* target );

	bool removeActionsByTagFromTarget( Node* target, const Action::UniqueID& tag );

	std::vector<Action*> getActionsFromTarget( Node* target );

	std::vector<Action*> getActionsByTagFromTarget( Node* target, const Action::UniqueID& tag );

	void getActionsByTagFromTarget( Node* target, const Action::UniqueID& tag,
									SmallVector<Action*, 4>& actions );

	void update( const Time& time );

	/** @return The managed actions' Action::getNextUpdateTime() answers: whether any needs every
	 * frame, and the earliest timer. Main thread only. */
	UpdateSchedule getNextUpdateTime();

	std::size_t count() const;

	bool isEmpty() const;

	void clear();

  protected:
	friend class Node;

	using ActionList = SmallVector<Action*, 32>;

	ActionList mActions;
	ActionList mActionsRemoveList;
	// Handed over to another manager, or to none, while this one updates: skipped for the rest of
	// the update, and finished by it when the move happened during the action's own update.
	struct EE_API MovedAction {
		Action* action;
		ActionManager* destination;
	};
	SmallVector<MovedAction, 4> mActionsMovedList;
	mutable Mutex mMutex;
	std::atomic<bool> mUpdating;
	std::atomic<bool> mHasMovedActions{ false };
	// The actions the update running now finished: they stay to be removed by it even when their
	// node moves to another scene.
	ActionList mFinishedInUpdate;
	// Counts removals deferred to the update, so that one running sees those queued after it began.
	std::atomic<Uint64> mDeferredRemovals{ 0 };
	// Updates running now, an action's own update of this manager inside another: only the
	// outermost one ends the update, as the records it clears are the outer one's too.
	Uint32 mUpdateDepth{ 0 };

	/** Hands the target's pending actions over to destination, which updates and owns them from
	 * then on, as when the target moves to another scene. */
	void moveActionsFromTarget( Node* target, ActionManager* destination );

	/** Whether a removal of the action waits for this manager's next update. */
	bool isRemovalPending( Action* action );

	/** Whether the action is one of this manager's. */
	bool ownsAction( Action* action );

	void update( const Time& time, Action** actions, size_t count );
};

}} // namespace EE::Scene

#endif
