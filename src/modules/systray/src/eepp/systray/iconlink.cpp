#include "iconlink.hpp"
#include <algorithm>
#include <eepp/systray/trayicon.hpp>

namespace EE::System::SystemTray::Private {

IconLink::IconLink( Executor& executor, TrayIcon& owner ) :
	mExecutor( executor ), mOwner( &owner ) {}

void IconLink::status( Uint64 epoch, TrayBackend backend, TrayState state,
					   TrayCapabilities capabilities, TrayDiagnostic diagnostic ) {
	std::lock_guard lock( mMutex );
	if ( !mOwner )
		return;
	// Only each session's latest state matters. Two sessions can report at once while a
	// standby backend watches for a host.
	Status status{ std::move( diagnostic ), epoch, capabilities, backend, state };
	auto it = std::find_if( mStatuses.begin(), mStatuses.end(),
							[epoch]( const Status& queued ) { return queued.epoch == epoch; } );
	if ( it != mStatuses.end() )
		*it = std::move( status );
	else
		mStatuses.push_back( std::move( status ) );
	schedule();
}

void IconLink::event( Uint64 epoch, TrayEvent event ) {
	std::lock_guard lock( mMutex );
	if ( !mOwner || mInteractions.size() >= MaxQueuedInteractions )
		return;
	mInteractions.push_back( { std::move( event ), epoch, 0, Interaction::Kind::Event } );
	schedule();
}

void IconLink::menuAction( Uint64 epoch, TrayMenuItemId id, std::string activationToken ) {
	std::lock_guard lock( mMutex );
	if ( !mOwner || mInteractions.size() >= MaxQueuedInteractions )
		return;
	TrayEvent event;
	event.activationToken = std::move( activationToken );
	mInteractions.push_back( { std::move( event ), epoch, id, Interaction::Kind::MenuAction } );
	schedule();
}

void IconLink::hover( Uint64 epoch, bool entered, Math::Vector2i position ) {
	std::lock_guard lock( mMutex );
	if ( !mOwner || mInteractions.size() >= MaxQueuedInteractions )
		return;
	TrayEvent event;
	event.position = position;
	event.hasPosition = entered;
	mInteractions.push_back(
		{ std::move( event ), epoch, 0,
		  entered ? Interaction::Kind::HoverEnter : Interaction::Kind::HoverLeave } );
	schedule();
}

bool IconLink::check( Uint64 epoch, std::function<void()>& retry ) {
	if ( !mClaim || mClaim == epoch )
		return true;
	auto it = std::find_if( mWaiters.begin(), mWaiters.end(),
							[epoch]( const Waiter& waiter ) { return waiter.epoch == epoch; } );
	if ( it != mWaiters.end() )
		it->retry = std::move( retry );
	else
		mWaiters.push_back( { epoch, std::move( retry ) } );
	return false;
}

bool IconLink::claim( Uint64 epoch, std::function<void()> retry ) {
	std::lock_guard lock( mMutex );
	if ( !check( epoch, retry ) )
		return false;
	mClaim = epoch;
	return true;
}

void IconLink::release( Uint64 epoch ) {
	std::lock_guard lock( mMutex );
	mWaiters.erase(
		std::remove_if( mWaiters.begin(), mWaiters.end(),
						[epoch]( const Waiter& waiter ) { return waiter.epoch == epoch; } ),
		mWaiters.end() );
	if ( mClaim != epoch )
		return;
	mClaim = 0;
	for ( auto& waiter : mWaiters )
		waiter.retry();
	mWaiters.clear();
}

void IconLink::schedulePublish() {
	std::lock_guard lock( mMutex );
	if ( !mOwner )
		return;
	mPublish = true;
	schedule();
}

void IconLink::detach() {
	std::lock_guard lock( mMutex );
	mOwner = nullptr;
	mStatuses.clear();
	mInteractions.clear();
}

void IconLink::schedule() {
	// Called under the lock: detach() cannot complete while the executor is being used.
	if ( mScheduled )
		return;
	mScheduled = true;
	mExecutor.execute( [weak = weak_from_this()] {
		if ( auto link = weak.lock() )
			link->drain();
	} );
}

void IconLink::drain() {
	bool publish;
	SmallVector<Status, 2> statuses;
	std::vector<Interaction> interactions;
	{
		std::lock_guard lock( mMutex );
		mScheduled = false;
		if ( !mOwner )
			return;
		publish = std::exchange( mPublish, false );
		statuses.swap( mStatuses );
		interactions.swap( mInteractions );
	}
	// Each handler can destroy the icon, which detaches this link.
	if ( publish )
		mOwner->publish();
	for ( auto& status : statuses ) {
		if ( !mOwner )
			return;
		mOwner->handleStatus( status.epoch, status.backend, status.state, status.capabilities,
							  std::move( status.diagnostic ) );
	}
	for ( const auto& interaction : interactions ) {
		if ( !mOwner )
			break;
		if ( interaction.epoch != mOwner->mEpoch )
			continue;
		switch ( interaction.kind ) {
			case Interaction::Kind::Event:
				mOwner->handleEvent( interaction.event );
				break;
			case Interaction::Kind::MenuAction:
				mOwner->handleMenuAction( interaction.item, interaction.event.activationToken );
				break;
			case Interaction::Kind::HoverEnter:
			case Interaction::Kind::HoverLeave:
				mOwner->handleHover( interaction.kind == Interaction::Kind::HoverEnter,
									 interaction.event.position );
				break;
		}
	}
}

} // namespace EE::System::SystemTray::Private
