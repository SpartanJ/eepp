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
	using ActionList = SmallVector<Action*, 32>;

	ActionList mActions;
	ActionList mActionsRemoveList;
	mutable Mutex mMutex;
	std::atomic<bool> mUpdating;

	void update( const Time& time, Action** actions, size_t count );
};

}} // namespace EE::Scene

#endif
