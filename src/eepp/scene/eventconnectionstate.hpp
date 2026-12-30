#ifndef EE_SCENE_EVENTCONNECTIONSTATE_HPP
#define EE_SCENE_EVENTCONNECTIONSTATE_HPP

#include <algorithm>
#include <eepp/core/containers.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/scene/event.hpp>
#include <functional>
#include <utility>
#include <vector>

namespace EE { namespace Scene {

// Nodes own this registry strongly while EventConnection observes it weakly. Keeping callbacks in
// the shared state, rather than keeping a Node pointer in each connection, makes emitter-first
// destruction safe without relying on UIWidget::OnClose or extending the emitter's lifetime.
//
// Listeners run in place, without copying them, so a dispatch does not allocate. While one runs
// (see DispatchScope), the registry does not change its structure: a removed listener is only
// marked, so it is skipped from then on but the running callable is not destroyed, and an added
// listener waits in mPending, since inserting into the map may move the listeners being run. The
// outermost dispatch applies both when it ends. A listener added during a dispatch first runs in
// the next one, as in the DOM.
//
// Removed callables are always destroyed after the registry is consistent again, also outside a
// dispatch: their destructors may use it (a captured connection that disconnects another listener).
struct EventConnectionState {
	using EventCallback = std::function<void( const Event* )>;

	struct EventListener {
		Uint32 id;
		/** Removed during a dispatch: skipped, and erased when the dispatch ends. */
		bool removed{ false };
		EventCallback callback;
	};

	// Listener IDs increase monotonically, so appending preserves registration order and keeps the
	// collection sorted for lookup while avoiding one allocation per listener.
	// Around 94% of the events with listeners have a single one (measured in ecode, eefm and other
	// apps), and room for more is paid by each entry of the table, used or not.
	using EventListeners = SmallVector<EventListener, 1>;
	using EventsMap = UnorderedMap<Uint32, EventListeners>;

	/** Marks a dispatch in progress for its lifetime. Nested scopes are allowed; the outermost
	 * applies the changes deferred while they were open. */
	class DispatchScope {
	  public:
		explicit DispatchScope( EventConnectionState& state ) : mState( state ) {
			++mState.mDispatchDepth;
		}

		~DispatchScope() {
			if ( --mState.mDispatchDepth == 0 && mState.hasDeferredChanges() )
				mState.applyDeferredChanges();
		}

		DispatchScope( const DispatchScope& ) = delete;

		DispatchScope& operator=( const DispatchScope& ) = delete;

	  private:
		EventConnectionState& mState;
	};

	Uint32 add( Uint32 eventType, EventCallback callback ) {
		auto id = ++mNextId;
		if ( isDispatching() ) {
			mPending.push_back( { eventType, EventListener{ id, false, std::move( callback ) } } );
		} else {
			mEvents[eventType].emplace_back( EventListener{ id, false, std::move( callback ) } );
		}
		return id;
	}

	/** @return The listeners of @p eventType to run, nullptr if there are none. Valid while a
	 * DispatchScope is open; skip the ones marked removed. */
	EventListeners* listeners( Uint32 eventType ) {
		auto event = mEvents.find( eventType );
		return event != mEvents.end() && !event->second.empty() ? &event->second : nullptr;
	}

	bool hasListeners( Uint32 eventType ) const {
		auto event = mEvents.find( eventType );
		if ( event != mEvents.end() ) {
			for ( const auto& listener : event->second ) {
				if ( !listener.removed )
					return true;
			}
		}
		for ( const auto& pending : mPending ) {
			if ( pending.eventType == eventType && !pending.listener.removed )
				return true;
		}
		return false;
	}

	bool contains( Uint32 eventType, Uint32 callbackId ) const {
		auto event = mEvents.find( eventType );
		if ( event != mEvents.end() ) {
			auto listener = lowerBound( event->second, callbackId );
			if ( listener != event->second.end() && listener->id == callbackId )
				return !listener->removed;
		}
		for ( const auto& pending : mPending ) {
			if ( pending.listener.id == callbackId )
				return pending.eventType == eventType && !pending.listener.removed;
		}
		return false;
	}

	void remove( Uint32 eventType, Uint32 callbackId ) {
		auto event = mEvents.find( eventType );
		if ( event != mEvents.end() && removeFrom( event->second, callbackId ) )
			return;
		removePending( callbackId );
	}

	void remove( Uint32 callbackId ) {
		for ( auto& event : mEvents ) {
			if ( removeFrom( event.second, callbackId ) )
				return;
		}
		removePending( callbackId );
	}

	void removeAll( Uint32 eventType ) {
		auto event = mEvents.find( eventType );
		if ( !isDispatching() ) {
			if ( event == mEvents.end() )
				return;
			EventListeners released( std::move( event->second ) );
			event->second.clear();
			mEvents.erase( event );
			return;
		}
		if ( event != mEvents.end() ) {
			for ( auto& listener : event->second )
				markRemoved( listener );
		}
		for ( auto& pending : mPending ) {
			if ( pending.eventType == eventType )
				markRemoved( pending.listener );
		}
	}

	void clear() {
		if ( !isDispatching() ) {
			EventsMap released( std::move( mEvents ) );
			mEvents.clear();
			return;
		}
		for ( auto& event : mEvents ) {
			for ( auto& listener : event.second )
				markRemoved( listener );
		}
		for ( auto& pending : mPending )
			markRemoved( pending.listener );
	}

	bool isDispatching() const { return mDispatchDepth != 0; }

  private:
	struct PendingListener {
		Uint32 eventType;
		EventListener listener;
	};

	EventsMap mEvents;
	/** Listeners added during a dispatch, in ID order. Empty, without storage, otherwise. */
	std::vector<PendingListener> mPending;
	Uint32 mNextId{ 0 };
	Uint32 mDispatchDepth{ 0 };
	/** A listener of mEvents or mPending is marked removed. */
	bool mHasRemoved{ false };

	bool hasDeferredChanges() const { return mHasRemoved || !mPending.empty(); }

	void markRemoved( EventListener& listener ) {
		listener.removed = true;
		mHasRemoved = true;
	}

	/** @return Whether @p listeners held @p callbackId. */
	bool removeFrom( EventListeners& listeners, Uint32 callbackId ) {
		auto listener = lowerBound( listeners, callbackId );
		if ( listener == listeners.end() || listener->id != callbackId )
			return false;
		if ( isDispatching() ) {
			markRemoved( *listener );
		} else {
			EventCallback released( std::exchange( listener->callback, nullptr ) );
			listeners.erase( listener );
		}
		return true;
	}

	void removePending( Uint32 callbackId ) {
		// mPending only holds listeners while a dispatch runs, so they are only marked.
		for ( auto& pending : mPending ) {
			if ( pending.listener.id == callbackId ) {
				markRemoved( pending.listener );
				return;
			}
		}
	}

	void applyDeferredChanges() {
		// The callables of removed listeners are destroyed last, once the registry is consistent.
		SmallVector<EventCallback, 4> released;
		if ( mHasRemoved ) {
			mHasRemoved = false;
			for ( auto& event : mEvents )
				eraseRemoved( event.second, released );
		}
		for ( auto& pending : mPending ) {
			if ( pending.listener.removed ) {
				released.emplace_back( std::exchange( pending.listener.callback, nullptr ) );
			} else {
				mEvents[pending.eventType].emplace_back( std::move( pending.listener ) );
			}
		}
		mPending.clear();
	}

	static void eraseRemoved( EventListeners& listeners, SmallVector<EventCallback, 4>& released ) {
		size_t kept = 0;
		for ( size_t i = 0; i < listeners.size(); ++i ) {
			if ( listeners[i].removed ) {
				released.emplace_back( std::exchange( listeners[i].callback, nullptr ) );
			} else {
				if ( kept != i )
					listeners[kept] = std::move( listeners[i] );
				++kept;
			}
		}
		listeners.erase( listeners.begin() + kept, listeners.end() );
	}

	static EventListeners::iterator lowerBound( EventListeners& listeners, Uint32 callbackId ) {
		return std::lower_bound(
			listeners.begin(), listeners.end(), callbackId,
			[]( const EventListener& listener, Uint32 id ) { return listener.id < id; } );
	}

	static EventListeners::const_iterator lowerBound( const EventListeners& listeners,
													  Uint32 callbackId ) {
		return std::lower_bound(
			listeners.begin(), listeners.end(), callbackId,
			[]( const EventListener& listener, Uint32 id ) { return listener.id < id; } );
	}
};

}} // namespace EE::Scene

#endif
