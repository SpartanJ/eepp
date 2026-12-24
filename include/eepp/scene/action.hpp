#ifndef EE_SCENEACTION_HPP
#define EE_SCENEACTION_HPP

#include <cstddef>
#include <eepp/config.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/system/time.hpp>
#include <eepp/system/updateschedule.hpp>
#include <functional>
#include <optional>
using namespace EE::System;

namespace EE { namespace Scene {

class Node;

class EE_API Action {
  public:
	enum ActionType { OnStart, OnStop, OnDone, OnStep, OnDelete };

	typedef std::function<void( Action*, const ActionType& )> ActionCallback;

	using UniqueID = Uint64;

	Action() = default;

	virtual ~Action();

	/** Allocates actions from a shared size-class pool. Existing Action factories and ownership
	 * semantics are unchanged; completed slots are recycled by operator delete. */
	static void* operator new( std::size_t size );

	static void operator delete( void* ptr ) noexcept;

	static void operator delete( void* ptr, std::size_t size ) noexcept;

	static void* operator new( std::size_t, void* place ) noexcept { return place; }

	static void operator delete( void*, void* ) noexcept {}

	/** Starts the action. */
	virtual void start() = 0;

	/** Stops the actions (pause it, it will not reset the animation state). */
	virtual void stop() = 0;

	/** Update the action state (shouldn't be called manually unless you actually now what you are
	 * doing) */
	virtual void update( const Time& time ) = 0;

	/** @return If the action is completed. */
	virtual bool isDone() = 0;

	/** @return The current progress percentage. Normalized between 0 and 1. */
	virtual Float getCurrentProgress() = 0;

	/** The total action time. */
	virtual Time getTotalTime() = 0;

	/** When the action needs its next update(), so that an idle application loop can sleep until
	 * then.
	 * @return UpdateSchedule::frames() when it needs an update every frame (running animations,
	 * paced by the loop's frame rate); UpdateSchedule::timer() with the time left until it is due
	 * (a pending delay or runnable), or with UpdateSchedule::dueNow() once it is due or has to be
	 * updated once to complete; an empty schedule when it needs no update until something else
	 * changes it (a stopped or paused animation). Composite actions add their children's
	 * schedules, which can need both frames and a timer. The default, frames(), is right for any
	 * action that changes state on every update; override it to let the loop sleep. Called on the
	 * main thread. */
	virtual UpdateSchedule getNextUpdateTime();

	/** Clones the action. */
	virtual Action* clone() const;

	/** Clones and reverse the action sequence. Note: not all actions can be reversed. */
	virtual Action* reverse() const;

	/** @return The action custom flags. */
	Uint32 getFlags() const;

	/** Sets the action custom flags. */
	void setFlags( const Uint32& flags );

	/** @return The action tag. */
	UniqueID getTag() const;

	/** Sets a tag to identify and filter actions. */
	void setTag( const UniqueID& tag );

	/** The target node that the action is being applied. */
	Node* getTarget() const;

	/** Adds an event listener for a specific Action::ActionType.
	 * @param actionType The action type to receive the event notification.
	 * @param callback The callback to receive the event notification.
	 * @return An unique event callback ID. This can be use to remove the event listener with
	 * Action::removeEventListener.
	 */
	Uint32 addEventListener( const ActionType& actionType, const ActionCallback& callback );

	/** Same as Action::addEventListener */
	Action* on( const ActionType& actionType, const ActionCallback& callback );

	/** Removes an event listener previously added.
	 * @param callbackId The ID of the event listener returned by the Action::addEventListener call.
	 */
	void removeEventListener( const Uint32& callbackId );

	/** Manually emit an event of type Action::ActionType. */
	void sendEvent( const ActionType& actionType );

	/** Sets the action EE::Scene::Node target. */
	void setTarget( Node* target );

	/** Sets a unique ID to identify the action. */
	void setId( const Action::UniqueID& id );

	/** @return The unique action ID. */
	const Action::UniqueID& getId();

  protected:
	friend class Node;
	friend class ActionManager;
	struct ActionCallbackEntry {
		ActionType type;
		Uint32 id;
		ActionCallback callback;
	};
	using ActionCallbackMap = SmallVector<ActionCallbackEntry, 2>;

	Node* mNode{ nullptr };
	Action::UniqueID mId{ 0 };
	Action::UniqueID mTag{ 0 };
	Uint32 mFlags{ 0 };
	Uint32 mNumCallBacks{ 0 };
	ActionCallbackMap mCallbacks;
	/** When the action was added to its manager (steady clock, microseconds), until its first
	 * update; 0 afterwards. */
	Int64 mAddedAtUs{ 0 };

	virtual void onStart();

	virtual void onStop();

	virtual void onUpdate( const Time& time );

	virtual void onTargetChange();
};

}} // namespace EE::Scene

#endif
