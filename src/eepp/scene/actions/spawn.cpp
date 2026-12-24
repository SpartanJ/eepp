#include <eepp/core/memorymanager.hpp>
#include <eepp/scene/actions/spawn.hpp>

namespace EE { namespace Scene { namespace Actions {

Spawn* Spawn::New( const std::vector<Action*> spawn ) {
	return eeNew( Spawn, ( spawn ) );
}

Spawn* Spawn::New( Action* action, Action* action2 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2, action3 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3, Action* action4 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2, action3, action4 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3, Action* action4,
				   Action* action5 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2, action3, action4, action5 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3, Action* action4,
				   Action* action5, Action* action6 ) {
	return eeNew( Spawn,
				  ( ActionContainer{ action, action2, action3, action4, action5, action6 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3, Action* action4,
				   Action* action5, Action* action6, Action* action7 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2, action3, action4, action5, action6,
											action7 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3, Action* action4,
				   Action* action5, Action* action6, Action* action7, Action* action8 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2, action3, action4, action5, action6,
											action7, action8 } ) );
}

Spawn* Spawn::New( Action* action, Action* action2, Action* action3, Action* action4,
				   Action* action5, Action* action6, Action* action7, Action* action8,
				   Action* action9 ) {
	return eeNew( Spawn, ( ActionContainer{ action, action2, action3, action4, action5, action6,
											action7, action8, action9 } ) );
}

void Spawn::start() {
	for ( size_t i = 0; i < mSpawn.size(); i++ ) {
		mSpawn[i]->setTarget( getTarget() );
		mSpawn[i]->start();
	}

	sendEvent( ActionType::OnStart );
}

void Spawn::stop() {
	for ( size_t i = 0; i < mSpawn.size(); i++ )
		mSpawn[i]->stop();

	sendEvent( ActionType::OnStop );
}

void Spawn::update( const Time& time ) {
	if ( isDone() )
		return;

	bool allDone = true;

	for ( size_t i = 0; i < mSpawn.size(); i++ ) {
		mSpawn[i]->update( time );

		if ( !mSpawn[i]->isDone() ) {
			allDone = false;
		}
	}

	mAllDone = allDone;
}

bool Spawn::isDone() {
	return mAllDone;
}

Float Spawn::getCurrentProgress() {
	Float min = 1.f;

	for ( auto& spawn : mSpawn ) {
		min = eemin( min, spawn->getCurrentProgress() );
	}

	return min;
}

Time Spawn::getTotalTime() {
	Int64 max = 0.f;

	for ( auto& spawn : mSpawn ) {
		max = eemax( max, spawn->getTotalTime().asMicroseconds() );
	}

	return Microseconds( max );
}

Action* Spawn::clone() const {
	return eeNew( Spawn, ( mSpawn ) );
}

Action* Spawn::reverse() const {
	ActionContainer reversed;

	for ( auto it = mSpawn.rbegin(); it != mSpawn.rend(); ++it ) {
		reversed.push_back( *it );
	}

	return eeNew( Spawn, ( std::move( reversed ) ) );
}

Spawn::~Spawn() {
	for ( size_t i = 0; i < mSpawn.size(); i++ ) {
		Action* action = mSpawn[i];
		eeSAFE_DELETE( action );
	}
}

Spawn::Spawn( const std::vector<Action*> spawn ) :
	mSpawn( spawn.begin(), spawn.end() ), mAllDone( false ) {}

Spawn::Spawn( ActionContainer spawn ) : mSpawn( std::move( spawn ) ), mAllDone( false ) {}

UpdateSchedule Spawn::getNextUpdateTime() {
	if ( mAllDone )
		return UpdateSchedule::timer( UpdateSchedule::dueNow() );
	// Both facts of every child: an animation does not hide a timer that runs beside it.
	UpdateSchedule schedule;
	bool pending = false;
	for ( auto& spawn : mSpawn ) {
		if ( spawn->isDone() )
			continue;
		pending = true;
		schedule.add( spawn->getNextUpdateTime() );
	}
	// Every child finished: the next update completes the spawn.
	return pending ? schedule : UpdateSchedule::timer( UpdateSchedule::dueNow() );
}

}}} // namespace EE::Scene::Actions
