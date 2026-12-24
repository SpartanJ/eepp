#include "utest.h"
#include <eepp/core/memorymanager.hpp>
#include <eepp/scene/node.hpp>

#include <array>
#include <memory>
#include <vector>

using namespace EE;
using namespace EE::Scene;

namespace {

class EventEmitter : public Node {
  public:
	void emit( Uint32 eventType ) { sendCommonEvent( eventType ); }

	using Node::hasEventListener;

	using Node::onMouseWheel;
};

constexpr Uint32 TestEvent = Event::UserEvent;
constexpr Uint32 OtherTestEvent = Event::UserEvent + 1;

// Too large for the inline storage of std::function, and counts its copies.
struct CopyCountingCallback {
	int* copies;
	int* calls;
	std::array<char, 64> payload{};

	CopyCountingCallback( int* copies, int* calls ) : copies( copies ), calls( calls ) {}

	CopyCountingCallback( const CopyCountingCallback& other ) :
		copies( other.copies ), calls( other.calls ), payload( other.payload ) {
		++*copies;
	}

	CopyCountingCallback& operator=( const CopyCountingCallback& ) = delete;

	void operator()( const Event* ) const { ++*calls; }
};

// Removes other listeners when the last copy of the callable that owns it is destroyed, and
// records whether that owning listener had already left the registry by then.
struct RemoveOnDestruction {
	struct Result {
		/** Set only around the removal under test, so a failed check leaves teardown alone. */
		bool armed{ false };
		bool ran{ false };
		bool ownerWasAbsent{ false };
	};

	EventEmitter& emitter;
	std::vector<Uint32> callbackIds;
	Result& result;
	Uint32 ownerId{ 0 };

	RemoveOnDestruction( EventEmitter& emitter, std::vector<Uint32> callbackIds, Result& result ) :
		emitter( emitter ), callbackIds( std::move( callbackIds ) ), result( result ) {}

	RemoveOnDestruction( const RemoveOnDestruction& ) = delete;

	RemoveOnDestruction& operator=( const RemoveOnDestruction& ) = delete;

	~RemoveOnDestruction() {
		if ( !result.armed )
			return;
		result.ran = true;
		result.ownerWasAbsent = !emitter.hasEventListener( TestEvent, ownerId );
		emitter.removeEventListener( callbackIds );
	}
};

} // namespace

UTEST( EventConnection, disconnectsWhenDestroyed ) {
	EventEmitter emitter;
	int callbackCount = 0;
	{
		auto connection = emitter.connect( TestEvent, [&]( const Event* ) { ++callbackCount; } );
		EXPECT_TRUE( static_cast<bool>( connection ) );
		emitter.emit( TestEvent );
	}

	EXPECT_FALSE( emitter.hasEventsOfType( TestEvent ) );
	emitter.emit( TestEvent );
	EXPECT_EQ( callbackCount, 1 );
}

UTEST( EventConnection, expiresWhenEmitterIsDestroyed ) {
	auto emitter = eeNew( EventEmitter, () );
	auto connection = emitter->connect( TestEvent, []( const Event* ) {} );
	EXPECT_TRUE( static_cast<bool>( connection ) );

	eeDelete( emitter );
	EXPECT_FALSE( static_cast<bool>( connection ) );
	connection.disconnect();
}

UTEST( EventConnection, reflectsListenerRemovalByEmitter ) {
	EventEmitter emitter;
	auto connection = emitter.connect( TestEvent, []( const Event* ) {} );
	EXPECT_TRUE( static_cast<bool>( connection ) );

	emitter.removeEventsOfType( TestEvent );
	EXPECT_FALSE( static_cast<bool>( connection ) );
}

UTEST( EventConnection, moveAssignmentDisconnectsPreviousListener ) {
	EventEmitter firstEmitter;
	EventEmitter secondEmitter;
	int firstCallbackCount = 0;
	int secondCallbackCount = 0;
	EventConnection connection =
		firstEmitter.connect( TestEvent, [&]( const Event* ) { ++firstCallbackCount; } );

	connection = secondEmitter.connect( TestEvent, [&]( const Event* ) { ++secondCallbackCount; } );
	firstEmitter.emit( TestEvent );
	secondEmitter.emit( TestEvent );

	EXPECT_EQ( firstCallbackCount, 0 );
	EXPECT_EQ( secondCallbackCount, 1 );
}

UTEST( EventConnectionList, disconnectsAllListeners ) {
	EventEmitter emitter;
	int callbackCount = 0;
	EventConnectionList connections;
	connections += emitter.connect( TestEvent, [&]( const Event* ) { ++callbackCount; } );
	connections += emitter.connect( TestEvent, [&]( const Event* ) { ++callbackCount; } );
	EXPECT_EQ( connections.size(), 2u );

	emitter.emit( TestEvent );
	connections.clear();
	emitter.emit( TestEvent );

	EXPECT_EQ( callbackCount, 2 );
	EXPECT_TRUE( connections.empty() );
}

UTEST( EventConnection, callbackCanDisconnectItselfDuringDispatch ) {
	EventEmitter emitter;
	int callbackCount = 0;
	EventConnection connection;
	connection = emitter.connect( TestEvent, [&]( const Event* ) {
		++callbackCount;
		connection.disconnect();
	} );

	emitter.emit( TestEvent );
	emitter.emit( TestEvent );

	EXPECT_EQ( callbackCount, 1 );
	EXPECT_FALSE( static_cast<bool>( connection ) );
}

UTEST( EventConnection, callbackCanDisconnectAnotherDuringDispatch ) {
	EventEmitter emitter;
	int disconnectedCallbackCount = 0;
	EventConnection disconnectedConnection;
	auto disconnectingConnection =
		emitter.connect( TestEvent, [&]( const Event* ) { disconnectedConnection.disconnect(); } );
	disconnectedConnection =
		emitter.connect( TestEvent, [&]( const Event* ) { ++disconnectedCallbackCount; } );

	emitter.emit( TestEvent );
	emitter.emit( TestEvent );

	// As in the DOM, a listener removed during a dispatch does not run later in it.
	EXPECT_EQ( disconnectedCallbackCount, 0 );
}

UTEST( EventConnection, coexistsWithLegacyNumericListener ) {
	EventEmitter emitter;
	int scopedCallbackCount = 0;
	int legacyCallbackCount = 0;
	auto legacyId = emitter.on( TestEvent, [&]( const Event* ) { ++legacyCallbackCount; } );
	auto connection = emitter.connect( TestEvent, [&]( const Event* ) { ++scopedCallbackCount; } );

	connection.disconnect();
	emitter.emit( TestEvent );
	EXPECT_EQ( scopedCallbackCount, 0 );
	EXPECT_EQ( legacyCallbackCount, 1 );

	emitter.removeEventListener( legacyId );
	emitter.emit( TestEvent );
	EXPECT_EQ( legacyCallbackCount, 1 );
}

UTEST( EventConnection, clearEventListenerInvalidatesConnection ) {
	EventEmitter emitter;
	auto connection = emitter.connect( TestEvent, []( const Event* ) {} );

	emitter.clearEventListener();

	EXPECT_FALSE( static_cast<bool>( connection ) );
}

UTEST( EventConnection, emitterCanBeDestroyedDuringCallback ) {
	auto emitter = eeNew( EventEmitter, () );
	int callbackCount = 0;
	auto connection = emitter->connect( TestEvent, [&]( const Event* ) {
		++callbackCount;
		eeDelete( emitter );
		emitter = nullptr;
	} );

	emitter->emit( TestEvent );

	EXPECT_EQ( callbackCount, 1 );
	EXPECT_TRUE( emitter == nullptr );
	EXPECT_FALSE( static_cast<bool>( connection ) );
}

UTEST( EventConnection, emitterDestroyedDuringCallbackSkipsLaterListeners ) {
	auto emitter = eeNew( EventEmitter, () );
	int laterCallbackCount = 0;
	emitter->on( TestEvent, [&]( const Event* ) {
		eeDelete( emitter );
		emitter = nullptr;
	} );
	emitter->on( TestEvent, [&]( const Event* ) { ++laterCallbackCount; } );

	emitter->emit( TestEvent );

	EXPECT_TRUE( emitter == nullptr );
	EXPECT_EQ( laterCallbackCount, 0 );
}

UTEST( EventConnection, dispatchesListenersInRegistrationOrder ) {
	EventEmitter emitter;
	std::vector<int> order;
	auto third = emitter.connect( TestEvent, [&]( const Event* ) { order.emplace_back( 3 ); } );
	auto first = emitter.connect( TestEvent, [&]( const Event* ) { order.emplace_back( 1 ); } );
	auto second = emitter.connect( TestEvent, [&]( const Event* ) { order.emplace_back( 2 ); } );

	emitter.emit( TestEvent );

	EXPECT_EQ( order.size(), 3u );
	EXPECT_EQ( order[0], 3 );
	EXPECT_EQ( order[1], 1 );
	EXPECT_EQ( order[2], 2 );
}

UTEST( EventConnection, dispatchDoesNotCopyListeners ) {
	EventEmitter emitter;
	int copies = 0;
	int calls = 0;
	emitter.on( TestEvent, CopyCountingCallback( &copies, &calls ) );
	emitter.on( TestEvent, CopyCountingCallback( &copies, &calls ) );
	const int copiesAfterRegistration = copies;

	emitter.emit( TestEvent );
	emitter.emit( TestEvent );

	EXPECT_EQ( calls, 4 );
	EXPECT_EQ( copies, copiesAfterRegistration );
}

UTEST( EventConnection, listenerRemovedByIdDuringDispatchIsSkipped ) {
	EventEmitter emitter;
	int laterCallbackCount = 0;
	Uint32 laterId = 0;
	emitter.on( TestEvent, [&]( const Event* ) { emitter.removeEventListener( laterId ); } );
	laterId = emitter.on( TestEvent, [&]( const Event* ) { ++laterCallbackCount; } );

	emitter.emit( TestEvent );

	EXPECT_EQ( laterCallbackCount, 0 );
	EXPECT_FALSE( emitter.hasEventListener( TestEvent, laterId ) );
}

UTEST( EventConnection, listenerAddedDuringDispatchRunsFromTheNextOne ) {
	EventEmitter emitter;
	int sameTypeCount = 0;
	int otherTypeCount = 0;
	bool added = false;
	emitter.on( TestEvent, [&]( const Event* ) {
		if ( added )
			return;
		added = true;
		// A new event type inserts into the registry's map: it must wait until the dispatch ends.
		emitter.on( OtherTestEvent, [&]( const Event* ) { ++otherTypeCount; } );
		auto id = emitter.on( TestEvent, [&]( const Event* ) { ++sameTypeCount; } );
		EXPECT_TRUE( emitter.hasEventListener( TestEvent, id ) );
		EXPECT_TRUE( emitter.hasEventsOfType( OtherTestEvent ) );
	} );

	emitter.emit( TestEvent );
	EXPECT_EQ( sameTypeCount, 0 );

	emitter.emit( TestEvent );
	emitter.emit( OtherTestEvent );
	EXPECT_EQ( sameTypeCount, 1 );
	EXPECT_EQ( otherTypeCount, 1 );
}

UTEST( EventConnection, listenerAddedAndRemovedDuringDispatchNeverRuns ) {
	EventEmitter emitter;
	int addedCallbackCount = 0;
	emitter.on( TestEvent, [&]( const Event* ) {
		auto id = emitter.on( TestEvent, [&]( const Event* ) { ++addedCallbackCount; } );
		emitter.removeEventListener( id );
		EXPECT_FALSE( emitter.hasEventListener( TestEvent, id ) );
	} );

	emitter.emit( TestEvent );
	emitter.emit( TestEvent );

	EXPECT_EQ( addedCallbackCount, 0 );
}

UTEST( EventConnection, removingAllListenersDuringDispatchStopsIt ) {
	EventEmitter emitter;
	int laterCallbackCount = 0;
	emitter.on( TestEvent, [&]( const Event* ) { emitter.removeEventsOfType( TestEvent ); } );
	emitter.on( TestEvent, [&]( const Event* ) { ++laterCallbackCount; } );
	auto connection = emitter.connect( OtherTestEvent, [&]( const Event* ) {
		emitter.clearEventListener();
		EXPECT_FALSE( emitter.hasEventsOfType( OtherTestEvent ) );
	} );
	emitter.on( OtherTestEvent, [&]( const Event* ) { ++laterCallbackCount; } );

	emitter.emit( TestEvent );
	EXPECT_FALSE( emitter.hasEventsOfType( TestEvent ) );
	emitter.emit( OtherTestEvent );

	EXPECT_EQ( laterCallbackCount, 0 );
	EXPECT_FALSE( static_cast<bool>( connection ) );
}

UTEST( EventConnection, nestedDispatchSeesRemovalsOfTheOuterOne ) {
	EventEmitter emitter;
	bool nested = false;
	int laterCallbackCount = 0;
	Uint32 laterId = 0;
	emitter.on( TestEvent, [&]( const Event* ) {
		if ( nested )
			return;
		nested = true;
		emitter.removeEventListener( laterId );
		emitter.emit( TestEvent );
	} );
	laterId = emitter.on( TestEvent, [&]( const Event* ) { ++laterCallbackCount; } );
	int lastCallbackCount = 0;
	emitter.on( TestEvent, [&]( const Event* ) { ++lastCallbackCount; } );

	emitter.emit( TestEvent );
	emitter.emit( TestEvent );

	EXPECT_EQ( laterCallbackCount, 0 );
	// Once in the nested dispatch and once in each outer one; only the first one nests.
	EXPECT_EQ( lastCallbackCount, 3 );
}

UTEST( EventConnection, removedCallableDestructorCanRemoveAnotherListener ) {
	// Outside a dispatch too, each way of removing releases the callables only after it is done.
	for ( int way = 0; way < 3; ++way ) {
		// Before the emitter: a guard still registered at teardown must find it alive.
		RemoveOnDestruction::Result result;
		EventEmitter emitter;
		int victimCallbackCount = 0;
		auto countVictim = [&]( const Event* ) { ++victimCallbackCount; };
		// Victims next to the owner, in its list, and in the list of another event type.
		auto sameTypeVictim = emitter.on( TestEvent, countVictim );
		auto otherTypeVictim = emitter.on( OtherTestEvent, countVictim );
		// Built in place: a copied temporary would remove the victims during the setup.
		auto guard = std::make_shared<RemoveOnDestruction>(
			emitter, std::vector<Uint32>{ sameTypeVictim, otherTypeVictim }, result );
		guard->ownerId = emitter.on( TestEvent, [guard]( const Event* ) {} );
		const Uint32 ownerId = guard->ownerId;
		guard.reset();
		auto survivor = emitter.on( TestEvent, []( const Event* ) {} );
		ASSERT_TRUE( emitter.hasEventListener( TestEvent, sameTypeVictim ) );
		ASSERT_TRUE( emitter.hasEventListener( OtherTestEvent, otherTypeVictim ) );
		ASSERT_TRUE( emitter.hasEventListener( TestEvent, ownerId ) );
		ASSERT_FALSE( result.ran );

		result.armed = true;
		if ( way == 0 ) {
			emitter.removeEventListener( ownerId );
		} else if ( way == 1 ) {
			emitter.removeEventsOfType( TestEvent );
		} else {
			emitter.clearEventListener();
		}
		result.armed = false;

		EXPECT_TRUE( result.ran );
		EXPECT_TRUE( result.ownerWasAbsent );
		emitter.emit( TestEvent );
		emitter.emit( OtherTestEvent );
		EXPECT_EQ( victimCallbackCount, 0 );
		EXPECT_FALSE( emitter.hasEventListener( TestEvent, sameTypeVictim ) );
		EXPECT_FALSE( emitter.hasEventListener( OtherTestEvent, otherTypeVictim ) );
		EXPECT_EQ( emitter.hasEventListener( TestEvent, survivor ), way == 0 );
	}
}

UTEST( EventConnection, wheelListenerRegisteredDuringDispatchDoesNotConsumeIt ) {
	EventEmitter emitter;
	int wheelCallbackCount = 0;
	Uint32 nestedResult = 1;
	emitter.on( TestEvent, [&]( const Event* ) {
		emitter.on( Event::MouseWheel, [&]( const Event* ) { ++wheelCallbackCount; } );
		nestedResult = emitter.onMouseWheel( Vector2f( 0, 1 ), false );
	} );

	emitter.emit( TestEvent );
	EXPECT_EQ( nestedResult, 0u );
	EXPECT_EQ( wheelCallbackCount, 0 );

	EXPECT_EQ( emitter.onMouseWheel( Vector2f( 0, 1 ), false ), 1u );
	EXPECT_EQ( wheelCallbackCount, 1 );
}
