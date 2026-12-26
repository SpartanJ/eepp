#include "audiobackend.hpp"
#include <type_traits>
#include <utility>

namespace EE::SystemAudio::Private {

void Mailbox::push( Observation observation ) {
	bool notify;
	{
		std::lock_guard lock( mMutex );
		if ( !mOverflow ) {
			// Adjacent writes may replace each other. A removal, state change, or reply
			// stays in order with the observations on either side.
			const bool replaced = !mObservations.empty() &&
								  std::visit(
									  [&]( auto& item ) {
										  using T = std::decay_t<decltype( item )>;
										  if constexpr ( std::is_same_v<T, ObservedCard> ||
														 std::is_same_v<T, ObservedEndpoint> ||
														 std::is_same_v<T, ObservedStream> ) {
											  auto* last = std::get_if<T>( &mObservations.back() );
											  if ( last && last->key == item.key &&
												   last->value.id == item.value.id ) {
												  *last = std::move( item );
												  return true;
											  }
										  }
										  return false;
									  },
									  observation );
			if ( !replaced ) {
				if ( mObservations.size() >= 8192 )
					mOverflow = true;
				else
					mObservations.push_back( std::move( observation ) );
			}
		}
		notify = !mSignalled;
		mSignalled = true;
	}
	if ( notify )
		wake();
}

void Mailbox::sample( AudioMeterSample sample ) {
	bool notify = false;
	{
		std::lock_guard lock( mMutex );
		if ( auto it = mSamples.find( sample.target ); it != mSamples.end() ) {
			it->second = { sample, true };
			notify = !mSignalled;
			mSignalled = true;
		}
	}
	if ( notify )
		wake();
}

void Mailbox::track( AudioObjectId target, bool enabled ) {
	std::lock_guard lock( mMutex );
	if ( enabled )
		mSamples.try_emplace( target );
	else
		mSamples.erase( target );
}

void Mailbox::discardSample( AudioObjectId target ) {
	std::lock_guard lock( mMutex );
	if ( auto it = mSamples.find( target ); it != mSamples.end() )
		it->second.dirty = false;
}

bool Mailbox::drain( std::vector<Observation>& observations,
					 std::vector<AudioMeterSample>& samples ) {
	std::lock_guard lock( mMutex );
	observations.clear();
	observations.swap( mObservations );
	samples.clear();
	for ( auto& [id, slot] : mSamples ) {
		if ( slot.dirty ) {
			samples.push_back( slot.sample );
			slot.dirty = false;
		}
	}
	mSignalled = false;
	return std::exchange( mOverflow, false );
}

void Mailbox::clear() {
	std::lock_guard lock( mMutex );
	mObservations.clear();
	mSamples.clear();
	mOverflow = mSignalled = false;
}

} // namespace EE::SystemAudio::Private
