#ifndef EE_SCENE_REALTIMEUPDATE_HPP
#define EE_SCENE_REALTIMEUPDATE_HPP

#include <eepp/config.hpp>
#include <eepp/system/time.hpp>
#include <optional>

namespace EE { namespace Scene {

class ActionManager;

namespace Private {

/** Internal: the wall-clock interval that the running real-time update covers.
 *
 * SceneManager::update() passes the time since its previous call, which can be a long sleep. An
 * action added within that interval (by the input that ended the sleep) must not receive the
 * part before it existed, or a new animation jumps ahead. Only the real-time loop knows where
 * its interval starts; updates with a caller-supplied elapsed time (manual stepping, tests) keep
 * that time. The interval applies only to the ActionManager the loop drives (a scene's own,
 * DrivenActions), while it updates (UpdatingActions): another manager stepped by hand inside
 * the update (from a callback) keeps its own elapsed time. Main thread. */
class RealTimeUpdate {
  public:
	/** Marks an update covering [@p intervalStartUs, @p intervalEndUs] (steady clock,
	 * microseconds) while alive. */
	RealTimeUpdate( Int64 intervalStartUs, Int64 intervalEndUs );

	~RealTimeUpdate();

	RealTimeUpdate( const RealTimeUpdate& ) = delete;

	RealTimeUpdate& operator=( const RealTimeUpdate& ) = delete;

	/** @return For a time @p us inside the running real-time update's interval, the time from
	 * @p us to the interval's end: the part of the update's delta that something added or
	 * resumed at @p us lived through. Nothing outside a real-time update, or for a time before
	 * the interval (the whole delta counts). Clamping a delta with it keeps the latest such
	 * time, so several of them (an action added, then resumed) do not subtract twice. */
	static std::optional<System::Time> timeSince( Int64 us );

	/** @return The steady clock now, in microseconds. */
	static Int64 now();

	/** While alive, @p manager is the one the running real-time update drives
	 * (SceneNode::updateScene()). Nests: restores the previous one. */
	class DrivenActions {
	  public:
		explicit DrivenActions( const ActionManager* manager );

		~DrivenActions();

		DrivenActions( const DrivenActions& ) = delete;

		DrivenActions& operator=( const DrivenActions& ) = delete;

	  private:
		const ActionManager* mPrevious;
	};

	/** While alive, @p manager is updating its actions (ActionManager::update()). Nests:
	 * restores the previous one. */
	class UpdatingActions {
	  public:
		explicit UpdatingActions( const ActionManager* manager );

		~UpdatingActions();

		UpdatingActions( const UpdatingActions& ) = delete;

		UpdatingActions& operator=( const UpdatingActions& ) = delete;

	  private:
		const ActionManager* mPrevious;
	};

  private:
	struct Interval {
		Int64 start;
		Int64 end;
	};
	std::optional<Interval> mPrevious;
};

} // namespace Private

}} // namespace EE::Scene

#endif
