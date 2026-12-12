#include "utest.h"
#include <eepp/math/easing.hpp>
#include <eepp/scene/actions/delay.hpp>
#include <eepp/scene/actions/runnable.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/css/animationdefinition.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/css/stylesheetpropertyanimation.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/css/timingfunction.hpp>
#include <eepp/ui/css/transitiondefinition.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/window.hpp>
#include <limits>

using namespace EE;
using namespace EE::Math;
using namespace EE::Scene;
using namespace EE::Scene::Actions;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::CSS;
using namespace EE::Window;
using namespace EE::Math::easing;

UTEST( ActionPool, reusesCompletedActionSlots ) {
	Delay* first = Delay::New( Milliseconds( 1 ) );
	void* firstAddress = first;
	eeDelete( first );

	Delay* second = Delay::New( Milliseconds( 2 ) );
	EXPECT_EQ( static_cast<void*>( second ), firstAddress );
	eeDelete( second );
}

UTEST( ActionCallbacks, listenerMutationUsesEventSnapshot ) {
	Delay* action = Delay::New( Time::Zero );
	int callbackCount = 0;
	Uint32 firstCallback = 0;
	Uint32 secondCallback = 0;
	firstCallback = action->addEventListener( Action::OnStart, [&]( Action* sender, const auto& ) {
		++callbackCount;
		sender->removeEventListener( secondCallback );
	} );
	secondCallback = action->addEventListener( Action::OnStart, [&]( Action* sender, const auto& ) {
		++callbackCount;
		sender->removeEventListener( firstCallback );
	} );

	action->start();
	EXPECT_EQ( callbackCount, 2 );
	eeDelete( action );
}

UTEST( Transitions, compactShorthandParsesWithoutLosingSemantics ) {
	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty shorthand(
		specification->getProperty( PropertyId::Transition ),
		"opacity 150ms cubic-bezier(0.1, 0.2, 0.3, 0.4) 25ms, width 2s linear" );
	std::vector<const StyleSheetProperty*> properties{ &shorthand };

	ComputedTransitions transitions = ComputedTransitions::parse( properties );
	const auto* opacity = transitions.get( String::hash( "opacity" ) );
	const auto* width = transitions.get( String::hash( "width" ) );
	ASSERT_TRUE( nullptr != opacity );
	ASSERT_TRUE( nullptr != width );
	EXPECT_EQ( opacity->duration.asMilliseconds(), 150.0 );
	EXPECT_EQ( opacity->delay.asMilliseconds(), 25.0 );
	EXPECT_TRUE( opacity->timingFunction == Ease::CubizBezier );
	ASSERT_EQ( opacity->timingFunctionParameters.size(), 4u );
	EXPECT_EQ( opacity->timingFunctionParameters[2], 0.3 );
	EXPECT_EQ( width->duration.asSeconds(), 2.0 );
	EXPECT_TRUE( width->timingFunction == Ease::Linear );
}

UTEST( Transitions, longhandListsCycleIndependently ) {
	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty property( specification->getProperty( PropertyId::TransitionProperty ),
								 "opacity,width,height" );
	StyleSheetProperty duration( specification->getProperty( PropertyId::TransitionDuration ),
								 "1s,2s" );
	StyleSheetProperty delay( specification->getProperty( PropertyId::TransitionDelay ),
							  "10ms,20ms" );
	StyleSheetProperty timing( specification->getProperty( PropertyId::TransitionTimingFunction ),
							   "linear,quadratic-in,bounce-out" );
	std::vector<const StyleSheetProperty*> properties{ &property, &duration, &delay, &timing };

	ComputedTransitions transitions = ComputedTransitions::parse( properties );
	const auto* opacity = transitions.get( String::hash( "opacity" ) );
	const auto* width = transitions.get( String::hash( "width" ) );
	const auto* height = transitions.get( String::hash( "height" ) );
	ASSERT_TRUE( nullptr != opacity );
	ASSERT_TRUE( nullptr != width );
	ASSERT_TRUE( nullptr != height );
	EXPECT_EQ( opacity->duration.asSeconds(), 1.0 );
	EXPECT_EQ( width->duration.asSeconds(), 2.0 );
	EXPECT_EQ( height->duration.asSeconds(), 1.0 );
	EXPECT_EQ( height->delay.asMilliseconds(), 10.0 );
	EXPECT_TRUE( opacity->timingFunction == Ease::Linear );
	EXPECT_TRUE( width->timingFunction == Ease::QuadraticIn );
	EXPECT_TRUE( height->timingFunction == Ease::BounceOut );

	TransitionsMap compatibility = TransitionDefinition::parseTransitionProperties( properties );
	EXPECT_TRUE( compatibility["height"].getTimingFunction() == Ease::BounceOut );
}

UTEST( Transitions, allIsFallbackAndSpecificPropertyWins ) {
	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty shorthand( specification->getProperty( PropertyId::Transition ),
								  "all 1s linear, opacity 2s sine-in" );
	std::vector<const StyleSheetProperty*> properties{ &shorthand };
	ComputedTransitions transitions = ComputedTransitions::parse( properties );

	const auto* width = transitions.get( String::hash( "width" ) );
	const auto* opacity = transitions.get( String::hash( "opacity" ) );
	ASSERT_TRUE( nullptr != width );
	ASSERT_TRUE( nullptr != opacity );
	EXPECT_EQ( width->duration.asSeconds(), 1.0 );
	EXPECT_EQ( opacity->duration.asSeconds(), 2.0 );
	EXPECT_TRUE( opacity->timingFunction == Ease::SineIn );
}

UTEST( Transitions, allocationLightParserPreservesAcceptedSpelling ) {
	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty shorthand( specification->getProperty( PropertyId::Transition ),
								  "opacity +150MS CUBIC-BEZIER(0.1, 0.2, 0.3, 0.4) +25MS" );
	std::vector<const StyleSheetProperty*> properties{ &shorthand };

	ComputedTransitions transitions = ComputedTransitions::parse( properties );
	const auto* opacity = transitions.get( String::hash( "opacity" ) );
	ASSERT_TRUE( nullptr != opacity );
	EXPECT_EQ( opacity->duration.asMilliseconds(), 150.0 );
	EXPECT_EQ( opacity->delay.asMilliseconds(), 25.0 );
	EXPECT_TRUE( opacity->timingFunction == Ease::CubizBezier );
	EXPECT_EQ( opacity->timingFunctionParameters.size(), 4u );
	EXPECT_TRUE( TimingFunction::parse( "cubic-bezier(" ).interpolation == Ease::None );
}

UTEST( Animations, allocationLightShorthandPreservesSemantics ) {
	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty shorthand(
		specification->getProperty( PropertyId::Animation ),
		"fade +150MS CUBIC-BEZIER(0.1, 0.2, 0.3, 0.4) +25MS 3 alternate both paused, "
		"slide 2s linear" );
	std::vector<const StyleSheetProperty*> properties{ &shorthand };

	AnimationsMap animations = AnimationDefinition::parseAnimationProperties( properties );
	auto fade = animations.find( "fade" );
	auto slide = animations.find( "slide" );
	ASSERT_TRUE( fade != animations.end() );
	ASSERT_TRUE( slide != animations.end() );
	EXPECT_EQ( fade->second.getDuration().asMilliseconds(), 150.0 );
	EXPECT_EQ( fade->second.getDelay().asMilliseconds(), 25.0 );
	EXPECT_EQ( fade->second.getIterations(), 3 );
	EXPECT_TRUE( fade->second.getDirection() == AnimationDefinition::Alternate );
	EXPECT_TRUE( fade->second.getFillMode() == AnimationDefinition::Both );
	EXPECT_TRUE( fade->second.isPaused() );
	EXPECT_TRUE( fade->second.getTimingFunction() == Ease::CubizBezier );
	EXPECT_EQ( fade->second.getTimingFunctionParametersInline().size(), 4u );
	EXPECT_EQ( slide->second.getDuration().asSeconds(), 2.0 );
	EXPECT_EQ( slide->second.getDelay().asSeconds(), 0.0 );
}

UTEST( Animations, allocationLightLonghandListsCycleIndependently ) {
	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty names( specification->getProperty( PropertyId::AnimationName ),
							  "first,second,third" );
	StyleSheetProperty durations( specification->getProperty( PropertyId::AnimationDuration ),
								  "1s,2s" );
	StyleSheetProperty delays( specification->getProperty( PropertyId::AnimationDelay ),
							   "10ms,20ms" );
	StyleSheetProperty directions( specification->getProperty( PropertyId::AnimationDirection ),
								   "reverse,alternate" );
	StyleSheetProperty timing( specification->getProperty( PropertyId::AnimationTimingFunction ),
							   "linear,cubic-bezier(0.1, 0.2, 0.3, 0.4)" );
	std::vector<const StyleSheetProperty*> properties{ &names, &durations, &delays, &directions,
													   &timing };

	AnimationsMap animations = AnimationDefinition::parseAnimationProperties( properties );
	ASSERT_EQ( animations.size(), 3u );
	EXPECT_EQ( animations.at( "first" ).getDuration().asSeconds(), 1.0 );
	EXPECT_EQ( animations.at( "second" ).getDuration().asSeconds(), 2.0 );
	EXPECT_EQ( animations.at( "third" ).getDuration().asSeconds(), 1.0 );
	EXPECT_EQ( animations.at( "third" ).getDelay().asMilliseconds(), 10.0 );
	EXPECT_TRUE( animations.at( "first" ).getDirection() == AnimationDefinition::Reverse );
	EXPECT_TRUE( animations.at( "second" ).getDirection() == AnimationDefinition::Alternate );
	EXPECT_TRUE( animations.at( "third" ).getDirection() == AnimationDefinition::Reverse );
	EXPECT_TRUE( animations.at( "first" ).getTimingFunction() == Ease::Linear );
	EXPECT_TRUE( animations.at( "second" ).getTimingFunction() == Ease::CubizBezier );
	EXPECT_EQ( animations.at( "second" ).getTimingFunctionParametersInline().size(), 4u );
}

static AnimationsMap parseAnimationRules( std::string_view css ) {
	StyleSheetParser parser;
	parser.loadFromString( css );
	StyleSheetStyleVector rules;
	for ( const auto& rule : parser.getStyleSheet().getStyles() )
		rules.push_back( rule.get() );
	return AnimationDefinition::parseAnimationProperties(
		ElementDefinition( rules ).getAnimationProperties() );
}

UTEST( Animations, longhandsOverrideShorthandFields ) {
	const auto animations = parseAnimationRules( R"css(
		#target {
			animation: x 1s infinite cubic-bezier(0.1, 0.2, 0.3, 0.4);
			animation-play-state: paused;
			animation-delay: 50ms;
			animation-duration: 2s;
			animation-direction: reverse;
			animation-fill-mode: both;
			animation-iteration-count: 3;
			animation-timing-function: steps(4, end);
		}
	)css" );
	ASSERT_EQ( animations.size(), 1u );
	ASSERT_TRUE( animations.find( "x" ) != animations.end() );
	const auto& animation = animations.at( "x" );
	EXPECT_TRUE( animation.isPaused() );
	EXPECT_EQ( animation.getDelay().asMilliseconds(), 50.0 );
	EXPECT_EQ( animation.getDuration().asSeconds(), 2.0 );
	EXPECT_TRUE( animation.getDirection() == AnimationDefinition::Reverse );
	EXPECT_TRUE( animation.getFillMode() == AnimationDefinition::Both );
	EXPECT_EQ( animation.getIterations(), 3 );
	EXPECT_TRUE( animation.getTimingFunction() == Ease::Steps );
	ASSERT_EQ( animation.getTimingFunctionParametersInline().size(), 2u );
	EXPECT_EQ( animation.getTimingFunctionParametersInline()[0], 4.0 );
}

UTEST( Animations, longhandsFollowShorthandListOrder ) {
	const auto animations = parseAnimationRules( R"css(
		#target {
			animation: second 2s, first 1s;
			animation-delay: 25ms;
			animation-play-state: paused, running;
		}
	)css" );
	ASSERT_EQ( animations.size(), 2u );
	ASSERT_TRUE( animations.find( "second" ) != animations.end() );
	ASSERT_TRUE( animations.find( "first" ) != animations.end() );
	EXPECT_EQ( animations.at( "second" ).getDelay().asMilliseconds(), 25.0 );
	EXPECT_EQ( animations.at( "first" ).getDelay().asMilliseconds(), 25.0 );
	EXPECT_TRUE( animations.at( "second" ).isPaused() );
	EXPECT_FALSE( animations.at( "first" ).isPaused() );
}

UTEST( Animations, animationNameOverridesShorthandAndLastDuplicateWins ) {
	const auto animations = parseAnimationRules( R"css(
		#target {
			animation: first 1s, second 2s;
			animation-name: renamed, renamed;
			animation-delay: 25ms, 50ms;
		}
	)css" );
	ASSERT_EQ( animations.size(), 1u );
	ASSERT_TRUE( animations.find( "renamed" ) != animations.end() );
	EXPECT_EQ( animations.at( "renamed" ).getDuration().asSeconds(), 2.0 );
	EXPECT_EQ( animations.at( "renamed" ).getDelay().asMilliseconds(), 50.0 );
}

UTEST( Animations, animationNameDeterminesTheListLength ) {
	const auto shorter = parseAnimationRules( R"css(
		#target { animation: first 1s, second 2s; animation-name: only; }
	)css" );
	ASSERT_EQ( shorter.size(), 1u );
	ASSERT_TRUE( shorter.find( "only" ) != shorter.end() );
	EXPECT_EQ( shorter.at( "only" ).getDuration().asSeconds(), 1.0 );

	const auto longer = parseAnimationRules( R"css(
		#target {
			animation: first 1s paused, second 2s;
			animation-name: third, fourth, none, fifth, sixth;
		}
	)css" );
	ASSERT_EQ( longer.size(), 4u );
	ASSERT_TRUE( longer.find( "third" ) != longer.end() );
	ASSERT_TRUE( longer.find( "fourth" ) != longer.end() );
	ASSERT_TRUE( longer.find( "fifth" ) != longer.end() );
	ASSERT_TRUE( longer.find( "sixth" ) != longer.end() );
	EXPECT_EQ( longer.at( "third" ).getDuration().asSeconds(), 1.0 );
	EXPECT_EQ( longer.at( "fourth" ).getDuration().asSeconds(), 2.0 );
	EXPECT_EQ( longer.at( "fifth" ).getDuration().asSeconds(), 2.0 );
	EXPECT_EQ( longer.at( "sixth" ).getDuration().asSeconds(), 1.0 );
	EXPECT_TRUE( longer.at( "sixth" ).isPaused() );
}

UTEST( Animations, stylesheetRoundTripPreservesOrderAndImportance ) {
	StyleSheetParser parser;
	ASSERT_TRUE( parser.loadFromString( std::string_view{ R"css(
		#target {
			animation-duration: 3s;
			animation-play-state: paused !important;
			animation: spin 1s;
			animation-duration: 4s;
		}
	)css" } ) );
	const auto animations = parseAnimationRules( parser.getStyleSheet().print() );
	ASSERT_TRUE( animations.find( "spin" ) != animations.end() );
	EXPECT_EQ( animations.at( "spin" ).getDuration().asSeconds(), 4.0 );
	EXPECT_TRUE( animations.at( "spin" ).isPaused() );
}

UTEST( Animations, shorthandAndLonghandsCascadeBySpecificity ) {
	const auto animations = parseAnimationRules( R"css(
		#target { animation-duration: 2s; }
		#target { animation: x 1s; }
		#target { animation-duration: 3s; }
		.target { animation-delay: 50ms; animation-duration: 4s; animation: y 5s 1s; }
		.target { animation-delay: 100ms; }
	)css" );
	ASSERT_EQ( animations.size(), 1u );
	ASSERT_TRUE( animations.find( "x" ) != animations.end() );
	EXPECT_EQ( animations.at( "x" ).getDuration().asSeconds(), 3.0 );
	EXPECT_EQ( animations.at( "x" ).getDelay().asMilliseconds(), 0.0 );

	const auto moreSpecificLonghand = parseAnimationRules( R"css(
		#target { animation-duration: 3s; }
		.target { animation: x 1s; }
	)css" );
	ASSERT_TRUE( moreSpecificLonghand.find( "x" ) != moreSpecificLonghand.end() );
	EXPECT_EQ( moreSpecificLonghand.at( "x" ).getDuration().asSeconds(), 3.0 );
}

UTEST( Animations, laterShorthandResetsEqualSpecificityLonghands ) {
	const auto animations = parseAnimationRules( R"css(
		#target { animation-duration: 3s; }
		#target { animation-delay: 50ms; animation: x 1s; animation-play-state: paused; }
	)css" );
	ASSERT_TRUE( animations.find( "x" ) != animations.end() );
	EXPECT_EQ( animations.at( "x" ).getDuration().asSeconds(), 1.0 );
	EXPECT_EQ( animations.at( "x" ).getDelay().asMilliseconds(), 0.0 );
	EXPECT_TRUE( animations.at( "x" ).isPaused() );
}

UTEST( Animations, stepsFollowEveryJumpPosition ) {
	const auto steps = []( StepPosition position, double t ) {
		return stepsInterpolation( 4, position, t );
	};
	EXPECT_NEAR( steps( StepPosition::JumpEnd, 0.0 ), 0.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpEnd, 0.24 ), 0.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpEnd, 0.25 ), 0.25, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpEnd, 0.99 ), 0.75, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpEnd, 1.0 ), 1.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpStart, 0.0 ), 0.25, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpStart, 0.99 ), 1.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpStart, 1.0 ), 1.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpNone, 0.0 ), 0.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpNone, 0.5 ), 2.0 / 3.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpNone, 0.99 ), 1.0, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpBoth, 0.0 ), 0.2, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpBoth, 0.99 ), 0.8, 1e-9 );
	EXPECT_NEAR( steps( StepPosition::JumpBoth, 1.0 ), 1.0, 1e-9 );
}

UTEST( Animations, stepsParsing ) {
	const auto expectSteps = [&]( const char* text, int count, StepPosition position ) {
		const auto parsed = TimingFunction::parse( text );
		EXPECT_TRUE( parsed.interpolation == Ease::Steps );
		ASSERT_EQ( parsed.parameters.size(), 2u );
		EXPECT_EQ( static_cast<int>( parsed.parameters[0] ), count );
		EXPECT_TRUE( static_cast<StepPosition>( parsed.parameters[1] ) == position );
	};
	expectSteps( "steps(8)", 8, StepPosition::JumpEnd );
	expectSteps( " STEPS( 8 , END ) ", 8, StepPosition::JumpEnd );
	expectSteps( "steps(3, jump-end)", 3, StepPosition::JumpEnd );
	expectSteps( "steps(3, start)", 3, StepPosition::JumpStart );
	expectSteps( "steps(3, jump-start)", 3, StepPosition::JumpStart );
	expectSteps( "steps(2, jump-none)", 2, StepPosition::JumpNone );
	expectSteps( "steps(1, jump-both)", 1, StepPosition::JumpBoth );
	expectSteps( "step-start", 1, StepPosition::JumpStart );
	expectSteps( "step-end", 1, StepPosition::JumpEnd );
	for ( const char* invalid :
		  { "steps", "steps()", "steps(0)", "steps(-1)", "steps(1.5)", "steps(a)", "steps(,end)",
			"steps(2, middle)", "steps(2, end, end)", "steps(1, jump-none)", "steps(2," } ) {
		EXPECT_TRUE( TimingFunction::parse( invalid ).interpolation == Ease::None );
	}

	auto* specification = StyleSheetSpecification::instance();
	StyleSheetProperty shorthand( specification->getProperty( PropertyId::Animation ),
								  "spin 2s steps(12, jump-none) infinite" );
	std::vector<const StyleSheetProperty*> properties{ &shorthand };
	AnimationsMap animations = AnimationDefinition::parseAnimationProperties( properties );
	const auto spin = animations.find( "spin" );
	ASSERT_TRUE( spin != animations.end() );
	EXPECT_TRUE( spin->second.getTimingFunction() == Ease::Steps );
	EXPECT_EQ( spin->second.getTimingFunctionParametersInline().size(), 2u );
	EXPECT_EQ( spin->second.getIterations(), -1 );
}

UTEST( Animations, timingFunctionsSpanTheWholeValueRange ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Timing functions", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* widget = app.getUI()->loadLayoutFromString( "<widget />" );
	ASSERT_TRUE( widget != nullptr );
	const auto* rotation = StyleSheetSpecification::instance()->getProperty( "rotation" );

	const auto rotationAt = [&]( const char* timing, Float progress ) {
		const auto function = TimingFunction::parse( timing );
		StyleSheetPropertyAnimation::tweenProperty( widget, progress, rotation, "40", "280",
													function.interpolation, function.parameters, 0,
													false );
		return widget->getRotation();
	};
	EXPECT_NEAR( rotationAt( "cubic-bezier(0, 0, 1, 1)", 0.f ), 40.f, 0.01f );
	EXPECT_NEAR( rotationAt( "cubic-bezier(0, 0, 1, 1)", 0.5f ), 160.f, 0.01f );
	EXPECT_NEAR( rotationAt( "cubic-bezier(0, 0, 1, 1)", 1.f ), 280.f, 0.01f );
	EXPECT_NEAR( rotationAt( "cubic-bezier(0.2, 0.1, 0.2, 0.1)", 1.f ), 280.f, 0.01f );
	EXPECT_NEAR( rotationAt( "cubic-bezier", 0.5f ), 160.f, 0.01f );
	EXPECT_NEAR( rotationAt( "steps(4)", 0.3f ), 100.f, 0.01f );
	EXPECT_NEAR( rotationAt( "steps(4)", 1.f ), 280.f, 0.01f );
}

UTEST( Animations, steppedAnimationsOnlyInvalidateOnNewVisibleSteps ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Stepped animation", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox id="parent">
			<style>
				@keyframes spin {
					from { rotation: 0; }
					to { rotation: 360; }
				}
				#stepped { animation: spin 800ms steps(8) infinite; }
			</style>
			<widget id="stepped" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* stepped = root->find<UIWidget>( "stepped" );
	ASSERT_TRUE( stepped != nullptr );

	const auto frame = Milliseconds( 10 );
	for ( int settle = 0; settle < 5; ++settle )
		scene->update( frame );

	int changes = 0;
	stepped->on( Event::OnAngleChange, [&changes]( const Event* ) { ++changes; } );
	for ( int update = 0; update < 160; ++update ) // Two loops: 16 steps in 160 frames.
		scene->update( frame );
	// A frame landing exactly on the end of a loop also applies the last step before wrapping.
	EXPECT_TRUE( changes >= 15 && changes <= 18 );
	EXPECT_NEAR( std::fmod( stepped->getRotation(), 45.f ), 0.f, 0.01f );

	changes = 0;
	root->setVisible( false );
	for ( int update = 0; update < 100; ++update )
		scene->update( frame );
	EXPECT_EQ( changes, 0 );

	root->setVisible( true );
	for ( int update = 0; update < 20; ++update )
		scene->update( frame );
	EXPECT_TRUE( changes >= 1 && changes <= 3 );
}

static StyleSheetPropertyAnimation* findAnimation( UIWidget* widget, std::string_view name ) {
	for ( auto* action : widget->getActions() ) {
		if ( action->getId() != StyleSheetPropertyAnimation::ID )
			continue;
		auto* animation = static_cast<StyleSheetPropertyAnimation*>( action );
		if ( animation->getAnimationOrigin() == AnimationOrigin::Animation &&
			 animation->getAnimation().getName() == name )
			return animation;
	}
	return nullptr;
}

UTEST( Animations, reverseSamplesOriginalKeyframesAndEasing ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Reverse animation", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin {
					from { rotation: 0; }
					20% { rotation: 20; }
					to { rotation: 100; }
				}
				#target { animation: spin 1s quadratic-in both; animation-direction: reverse; }
			</style>
			<widget id="target" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* widget = root->find<UIWidget>( "target" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Time::Zero );
	EXPECT_NEAR( widget->getRotation(), 100.f, 0.01f );

	scene->update( Milliseconds( 400 ) );
	// Reverse samples 60%: halfway through the 20%-100% segment, then eased to one quarter.
	EXPECT_NEAR( widget->getRotation(), 40.f, 0.01f );
	scene->update( Milliseconds( 600 ) );
	EXPECT_NEAR( widget->getRotation(), 0.f, 0.01f );
	EXPECT_TRUE( findAnimation( widget, "spin" ) == nullptr );
}

UTEST( Animations, finitePlaybackCompletesAtTheFinalIterationBoundary ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Finite animation iterations", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin { from { rotation: 0; } to { rotation: 100; } }
				#target { animation: spin 1s both; animation-iteration-count: 2; }
			</style>
			<widget id="target" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* widget = root->find<UIWidget>( "target" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Time::Zero );
	auto* action = findAnimation( widget, "spin" );
	ASSERT_TRUE( action != nullptr );
	int completed = 0;
	action->addEventListener( Action::OnDone, [&]( Action*, const auto& ) { ++completed; } );

	scene->update( Seconds( 1 ) );
	EXPECT_NEAR( widget->getRotation(), 100.f, 0.01f );
	EXPECT_EQ( completed, 0 );
	ASSERT_TRUE( findAnimation( widget, "spin" ) == action );
	EXPECT_TRUE( action->getElapsed() == Seconds( 1 ) );

	scene->update( Milliseconds( 250 ) );
	EXPECT_NEAR( widget->getRotation(), 25.f, 0.01f );
	scene->update( Milliseconds( 750 ) );
	EXPECT_NEAR( widget->getRotation(), 100.f, 0.01f );
	EXPECT_EQ( completed, 1 );
	EXPECT_TRUE( findAnimation( widget, "spin" ) == nullptr );
}

UTEST( Animations, alternatingPlaybackKeepsDirectionAcrossSkippedIterations ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Alternating animation", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin { from { rotation: 0; } to { rotation: 100; } }
				#alternate { animation: spin 1s infinite alternate; }
				#reverse { animation: spin 1s infinite alternate-reverse; }
				#finite { animation: spin 1s 4 alternate both; }
			</style>
			<widget id="alternate" />
			<widget id="reverse" />
			<widget id="finite" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* alternate = root->find<UIWidget>( "alternate" );
	auto* reverse = root->find<UIWidget>( "reverse" );
	auto* finite = root->find<UIWidget>( "finite" );
	ASSERT_TRUE( alternate && reverse && finite );
	scene->update( Time::Zero );
	EXPECT_NEAR( alternate->getRotation(), 0.f, 0.01f );
	EXPECT_NEAR( reverse->getRotation(), 100.f, 0.01f );

	scene->update( Milliseconds( 2250 ) );
	EXPECT_NEAR( alternate->getRotation(), 25.f, 0.01f );
	EXPECT_NEAR( reverse->getRotation(), 75.f, 0.01f );
	EXPECT_NEAR( finite->getRotation(), 25.f, 0.01f );
	scene->update( Seconds( 1 ) );
	EXPECT_NEAR( alternate->getRotation(), 75.f, 0.01f );
	EXPECT_NEAR( reverse->getRotation(), 25.f, 0.01f );
	scene->update( Seconds( 3 ) );
	EXPECT_NEAR( alternate->getRotation(), 25.f, 0.01f );
	EXPECT_NEAR( reverse->getRotation(), 75.f, 0.01f );
	EXPECT_NEAR( finite->getRotation(), 0.f, 0.01f );
	EXPECT_TRUE( findAnimation( finite, "spin" ) == nullptr );

	// Seeking uses an absolute active time and resets the iteration parity on each call.
	auto* action = findAnimation( alternate, "spin" );
	ASSERT_TRUE( action != nullptr );
	action->setElapsed( Milliseconds( 1250 ) );
	scene->update( Time::Zero );
	EXPECT_NEAR( alternate->getRotation(), 75.f, 0.01f );
	action->setElapsed( Milliseconds( 250 ) );
	scene->update( Time::Zero );
	EXPECT_NEAR( alternate->getRotation(), 25.f, 0.01f );
}

UTEST( Animations, playStateLonghandPausesAndResumesWithoutRestarting ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Animation play state", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin {
					from { rotation: 0; }
					to { rotation: 180; }
				}
				#target { animation: spin 2s infinite; animation-play-state: paused; }
				#target.running { animation-play-state: running; }
			</style>
			<widget id="target" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* widget = root->find<UIWidget>( "target" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Time::Zero );
	auto* animation = findAnimation( widget, "spin" );
	ASSERT_TRUE( animation != nullptr );

	const auto frame = Milliseconds( 100 );
	const Float initialRotation = widget->getRotation();
	scene->update( frame );
	scene->update( frame );
	EXPECT_EQ( animation->getElapsed().asMicroseconds(), 0 );
	EXPECT_EQ( widget->getRotation(), initialRotation );

	widget->addClass( "running" );
	scene->update( Time::Zero );
	ASSERT_TRUE( findAnimation( widget, "spin" ) == animation );
	EXPECT_FALSE( animation->getAnimation().isPaused() );
	auto* clone = static_cast<StyleSheetPropertyAnimation*>( animation->clone() );
	clone->update( frame );
	EXPECT_TRUE( clone->getElapsed() == frame );
	eeDelete( clone );
	scene->update( frame );
	scene->update( frame );
	const auto elapsed = animation->getElapsed();
	const Float rotation = widget->getRotation();
	EXPECT_TRUE( elapsed == frame + frame );
	EXPECT_GT( rotation, initialRotation );

	widget->removeClass( "running" );
	scene->update( frame );
	ASSERT_TRUE( findAnimation( widget, "spin" ) == animation );
	EXPECT_TRUE( animation->getAnimation().isPaused() );
	EXPECT_TRUE( animation->getElapsed() == elapsed );
	EXPECT_EQ( widget->getRotation(), rotation );

	widget->addClass( "running" );
	scene->update( Time::Zero );
	ASSERT_TRUE( findAnimation( widget, "spin" ) == animation );
	EXPECT_TRUE( animation->getElapsed() == elapsed );
	scene->update( frame );
	EXPECT_TRUE( animation->getElapsed() == elapsed + frame );
	EXPECT_GT( widget->getRotation(), rotation );
}

UTEST( Animations, playStateListMatchesShorthandOrder ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Animation play state list", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin { from { rotation: 0; } to { rotation: 180; } }
				@keyframes fade { from { opacity: 1; } to { opacity: 0; } }
				#target {
					animation: spin 2s infinite, fade 2s infinite;
					animation-play-state: paused, running;
				}
				#target.swap { animation-play-state: running, paused; }
			</style>
			<widget id="target" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* widget = root->find<UIWidget>( "target" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Time::Zero );
	auto* spin = findAnimation( widget, "spin" );
	auto* fade = findAnimation( widget, "fade" );
	ASSERT_TRUE( spin != nullptr );
	ASSERT_TRUE( fade != nullptr );

	const auto frame = Milliseconds( 100 );
	scene->update( frame );
	EXPECT_TRUE( spin->getElapsed() == Time::Zero );
	EXPECT_TRUE( fade->getElapsed() == frame );

	widget->addClass( "swap" );
	scene->update( frame );
	ASSERT_TRUE( findAnimation( widget, "spin" ) == spin );
	ASSERT_TRUE( findAnimation( widget, "fade" ) == fade );
	EXPECT_TRUE( spin->getElapsed() == frame );
	EXPECT_TRUE( fade->getElapsed() == frame );
}

UTEST( Animations, zeroDurationAnimationsFinishWithTheirFillMode ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Zero duration animation", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin { from { rotation: 20; } to { rotation: 180; } }
				.instant { rotation: 60; animation: spin 2s infinite; animation-duration: 0s; }
				.delayed { animation-delay: 200ms; }
				#backwards { animation-fill-mode: backwards; }
				#forwards { animation-fill-mode: forwards; }
				#both { animation-fill-mode: both; animation-play-state: paused; }
				#both.running { animation-play-state: running; }
				#zero-count {
					animation-duration: 2s;
					animation-iteration-count: 0;
					animation-fill-mode: forwards;
				}
			</style>
			<widget id="none" class="instant" />
			<widget id="backwards" class="instant delayed" />
			<widget id="forwards" class="instant delayed" />
			<widget id="both" class="instant delayed" />
			<widget id="zero-count" class="instant delayed" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* none = root->find<UIWidget>( "none" );
	auto* backwards = root->find<UIWidget>( "backwards" );
	auto* forwards = root->find<UIWidget>( "forwards" );
	auto* both = root->find<UIWidget>( "both" );
	auto* zeroCount = root->find<UIWidget>( "zero-count" );
	ASSERT_TRUE( none && backwards && forwards && both && zeroCount );
	scene->update( Milliseconds( 100 ) );
	EXPECT_TRUE( findAnimation( none, "spin" ) == nullptr );
	EXPECT_EQ( none->getRotation(), 60.f );
	EXPECT_EQ( backwards->getRotation(), 20.f );
	EXPECT_EQ( forwards->getRotation(), 60.f );
	EXPECT_EQ( both->getRotation(), 20.f );
	EXPECT_EQ( zeroCount->getRotation(), 60.f );
	auto* action = findAnimation( forwards, "spin" );
	ASSERT_TRUE( action != nullptr );
	int completed = 0;
	action->addEventListener( Action::OnDone, [&]( Action*, const auto& ) { ++completed; } );

	scene->update( Milliseconds( 100 ) );
	EXPECT_TRUE( findAnimation( backwards, "spin" ) == nullptr );
	EXPECT_TRUE( findAnimation( forwards, "spin" ) == nullptr );
	EXPECT_EQ( completed, 1 );
	EXPECT_EQ( backwards->getRotation(), 60.f );
	EXPECT_EQ( forwards->getRotation(), 180.f );
	EXPECT_TRUE( findAnimation( zeroCount, "spin" ) == nullptr );
	EXPECT_EQ( zeroCount->getRotation(), 20.f );
	EXPECT_TRUE( findAnimation( both, "spin" ) != nullptr );
	EXPECT_EQ( both->getRotation(), 20.f );

	both->addClass( "running" );
	scene->update( Milliseconds( 200 ) );
	EXPECT_TRUE( findAnimation( both, "spin" ) == nullptr );
	EXPECT_EQ( both->getRotation(), 180.f );
}

UTEST( Animations, longhandVariablesResolvePerWidgetAndExpandLists ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Animation variables", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin { from { rotation: 0; } to { rotation: 180; } }
				@keyframes fade { from { opacity: 1; } to { opacity: 0; } }
				#fast { --durations: 2s, 3s; }
				#slow { --durations: 4s, 5s; }
				.target {
					animation: spin 1s infinite, fade 1s infinite;
					animation-duration: var(--durations);
				}
			</style>
			<vbox id="fast"><widget id="first" class="target" /></vbox>
			<vbox id="slow"><widget id="second" class="target" /></vbox>
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* first = root->find<UIWidget>( "first" );
	auto* second = root->find<UIWidget>( "second" );
	ASSERT_TRUE( first && second );
	scene->update( Milliseconds( 100 ) );
	auto* firstSpin = findAnimation( first, "spin" );
	auto* firstFade = findAnimation( first, "fade" );
	auto* secondSpin = findAnimation( second, "spin" );
	auto* secondFade = findAnimation( second, "fade" );
	ASSERT_TRUE( firstSpin && firstFade && secondSpin && secondFade );
	EXPECT_EQ( firstSpin->getTotalTime().asSeconds(), 2.0 );
	EXPECT_EQ( firstFade->getTotalTime().asSeconds(), 3.0 );
	EXPECT_EQ( secondSpin->getTotalTime().asSeconds(), 4.0 );
	EXPECT_EQ( secondFade->getTotalTime().asSeconds(), 5.0 );
}

UTEST( Animations, resumingDuringDelayPreservesUnderlyingValueUntilStart ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Delayed animation resume", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<style>
				@keyframes spin { from { rotation: 20; } to { rotation: 180; } }
				#target { rotation: 60; animation: spin 1s 1s infinite paused; }
				#target.running { animation-play-state: running; }
			</style>
			<widget id="target" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	auto* widget = root->find<UIWidget>( "target" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Milliseconds( 500 ) );
	EXPECT_EQ( widget->getRotation(), 60.f );
	widget->addClass( "running" );
	scene->update( Milliseconds( 100 ) );
	EXPECT_EQ( widget->getRotation(), 60.f );
	scene->update( Milliseconds( 900 ) );
	auto* animation = findAnimation( widget, "spin" );
	ASSERT_TRUE( animation != nullptr );
	EXPECT_TRUE( animation->getElapsed() == Time::Zero );
	EXPECT_EQ( widget->getRotation(), 20.f );
}

UTEST( Animations, animationIsCancelledWhenTheLastMatchingRuleStopsMatching ) {
	UIApplication app(
		WindowSettings( 200, 200, "eepp - Animation cancellation", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	scene->setStyleSheet( std::string( R"css(
		@keyframes spin { from { rotation: 20; } to { rotation: 180; } }
		.spinning { animation: spin 1s infinite; }
	)css" ) );
	auto* widget = scene->loadLayoutFromString( R"xml(<widget class="spinning" />)xml" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Milliseconds( 100 ) );
	ASSERT_TRUE( findAnimation( widget, "spin" ) != nullptr );
	EXPECT_GT( widget->getRotation(), 20.f );

	widget->removeClass( "spinning" );
	scene->update( Milliseconds( 100 ) );
	EXPECT_TRUE( findAnimation( widget, "spin" ) == nullptr );
	EXPECT_EQ( widget->getRotation(), 0.f );
}

UTEST( Animations, stepsSurviveTheLargestCounts ) {
	const int count = std::numeric_limits<int>::max();
	EXPECT_NEAR( stepsInterpolation( count, StepPosition::JumpBoth, 1.0 ), 1.0, 1e-9 );
	EXPECT_NEAR( stepsInterpolation( count, StepPosition::JumpStart, 1.0 ), 1.0, 1e-9 );
	EXPECT_NEAR( stepsInterpolation( count, StepPosition::JumpEnd, 0.5 ), 0.5, 1e-6 );
	EXPECT_NEAR( stepsInterpolation( count, StepPosition::JumpNone, 1.0 ), 1.0, 1e-9 );
}

UTEST( Animations, steppedRelativeValuesFollowLayout ) {
	UIApplication app(
		WindowSettings( 400, 200, "eepp - Stepped relative value", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	auto* parent = scene->loadLayoutFromString( R"xml(
		<widget id="parent" layout_width="100dp" layout_height="50dp">
			<style>
				@keyframes grow {
					from { width: 0%; }
					to { width: 100%; }
				}
				#child { animation: grow 10s step-start infinite; }
			</style>
			<widget id="child" layout_height="10dp" />
		</widget>
	)xml" );
	ASSERT_TRUE( parent != nullptr );
	auto* child = parent->find<UIWidget>( "child" );
	ASSERT_TRUE( child != nullptr );

	for ( int update = 0; update < 5; ++update )
		scene->update( Milliseconds( 10 ) );
	EXPECT_NEAR( child->getPixelsSize().getWidth(), parent->getPixelsSize().getWidth(), 0.5f );

	parent->setPixelsSize(
		Sizef( parent->getPixelsSize().getWidth() * 2, parent->getPixelsSize().getHeight() ) );
	for ( int update = 0; update < 5; ++update )
		scene->update( Milliseconds( 10 ) );
	EXPECT_NEAR( child->getPixelsSize().getWidth(), parent->getPixelsSize().getWidth(), 0.5f );
}
