#include <chrono>
#include <eepp/scene/realtimeupdate.hpp>

namespace EE { namespace Scene { namespace Private {

using namespace EE::System;

namespace {

struct RealTimeInterval {
	Int64 start;
	Int64 end;
};
std::optional<RealTimeInterval> sRealTimeInterval;
/** The manager the real-time update drives, and the one updating its actions now. */
const ActionManager* sDrivenActions{ nullptr };
const ActionManager* sUpdatingActions{ nullptr };

} // namespace

RealTimeUpdate::RealTimeUpdate( Int64 intervalStartUs, Int64 intervalEndUs ) {
	if ( sRealTimeInterval )
		mPrevious = Interval{ sRealTimeInterval->start, sRealTimeInterval->end };
	sRealTimeInterval = RealTimeInterval{ intervalStartUs, intervalEndUs };
}

RealTimeUpdate::~RealTimeUpdate() {
	if ( mPrevious )
		sRealTimeInterval = RealTimeInterval{ mPrevious->start, mPrevious->end };
	else
		sRealTimeInterval.reset();
}

std::optional<Time> RealTimeUpdate::timeSince( Int64 us ) {
	if ( !sRealTimeInterval || sUpdatingActions == nullptr || sUpdatingActions != sDrivenActions ||
		 us <= sRealTimeInterval->start )
		return {};
	return us >= sRealTimeInterval->end ? Time::Zero : Microseconds( sRealTimeInterval->end - us );
}

RealTimeUpdate::DrivenActions::DrivenActions( const ActionManager* manager ) :
	mPrevious( sDrivenActions ) {
	sDrivenActions = manager;
}

RealTimeUpdate::DrivenActions::~DrivenActions() {
	sDrivenActions = mPrevious;
}

RealTimeUpdate::UpdatingActions::UpdatingActions( const ActionManager* manager ) :
	mPrevious( sUpdatingActions ) {
	sUpdatingActions = manager;
}

RealTimeUpdate::UpdatingActions::~UpdatingActions() {
	sUpdatingActions = mPrevious;
}

Int64 RealTimeUpdate::now() {
	return std::chrono::duration_cast<std::chrono::microseconds>(
			   std::chrono::steady_clock::now().time_since_epoch() )
		.count();
}

}}} // namespace EE::Scene::Private
