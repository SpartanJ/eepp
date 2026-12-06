#include <algorithm>
#include <eepp/math/easing.hpp>
#include <eepp/ui/border.hpp>
#include <eepp/ui/css/stylesheetpropertyanimation.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiwidget.hpp>

#include <eepp/scene/realtimeupdate.hpp>

using namespace EE::Math::easing;

namespace EE { namespace UI { namespace CSS {

inline double stepsProgress( const TimingFunction::Parameters& timingFunctionParameters,
							 const double& t ) {
	if ( timingFunctionParameters.size() != 2 )
		return stepsInterpolation( 1, StepPosition::JumpEnd, t );
	return stepsInterpolation( static_cast<int>( timingFunctionParameters[0] ),
							   static_cast<StepPosition>( timingFunctionParameters[1] ), t );
}

inline Float easingFn( const Ease::Interpolation& timingFunction,
					   const TimingFunction::Parameters& timingFunctionParameters, const double& t,
					   const double& b, const double& c, const double& d ) {
	if ( timingFunction == Ease::Interpolation::Steps )
		return b + c * stepsProgress( timingFunctionParameters, t / d );

	if ( timingFunction != Ease::Interpolation::CubizBezier )
		return easingCb[timingFunction]( t, b, c, d );

	// Timing functions map progress to progress: the value still spans the start and the end.
	if ( timingFunctionParameters.size() == 4 ) {
		return b + c * cubicBezierInterpolation(
						   timingFunctionParameters[0], timingFunctionParameters[1],
						   timingFunctionParameters[2], timingFunctionParameters[3], t / d );
	}

	return b + c * ( t / d );
}

void StyleSheetPropertyAnimation::tweenProperty(
	UIWidget* widget, const Float& normalizedProgress, const PropertyDefinition* property,
	const std::string& startValue, const std::string& endValue,
	const Ease::Interpolation& timingFunction,
	const TimingFunction::Parameters& timingFunctionParameters, const Uint32& propertyIndex,
	const bool& isDone ) {
	switch ( property->getType() ) {
		case PropertyType::NumberFloat:
		case PropertyType::NumberInt: {
			Float start = widget->convertLength( startValue, 0 );
			Float end = widget->convertLength( endValue, 0 );
			Float value = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
									start, end - start, 1.f );
			if ( property->getType() == PropertyType::NumberFloat ) {
				widget->applyProperty(
					StyleSheetProperty( property, String::fromFloat( value ), propertyIndex ) );
			} else {
				widget->applyProperty( StyleSheetProperty(
					property, String::format( "%d", static_cast<int>( value ) ), propertyIndex ) );
			}
			break;
		}
		case PropertyType::Color: {
			Color startColor( startValue );
			Color endColor( endValue );
			if ( startColor.getValue() == 0 ) {
				startColor = endColor;
				startColor.a = 0;
			}
			if ( endColor.getValue() == 0 ) {
				endColor = startColor;
				endColor.a = 0;
			}
			Float progress =
				easingFn( timingFunction, timingFunctionParameters, normalizedProgress, 0, 1, 1.f );
			Color resColor( startColor );
			resColor.r = static_cast<Uint8>( eemin(
				static_cast<Int32>( startColor.r + ( endColor.r - startColor.r ) * progress ),
				255 ) );
			resColor.g = static_cast<Uint8>( eemin(
				static_cast<Int32>( startColor.g + ( endColor.g - startColor.g ) * progress ),
				255 ) );
			resColor.b = static_cast<Uint8>( eemin(
				static_cast<Int32>( startColor.b + ( endColor.b - startColor.b ) * progress ),
				255 ) );
			resColor.a = static_cast<Uint8>( eemin(
				static_cast<Int32>( startColor.a + ( endColor.a - startColor.a ) * progress ),
				255 ) );
			widget->applyProperty(
				StyleSheetProperty( property, resColor.toHexString(), propertyIndex ) );
			break;
		}
		case PropertyType::NumberLength: {
			Float containerLength = widget->getPropertyRelativeTargetContainerLength(
				property->getRelativeTarget(), 0.f, propertyIndex );
			Float start = widget->convertLength( startValue, containerLength );
			Float end = widget->convertLength( endValue, containerLength );
			Float value = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
									start, end - start, 1.f );
			widget->applyProperty( StyleSheetProperty(
				property, widget->pixelsLengthToString( value ), propertyIndex ) );

			if ( isDone ) {
				widget->applyProperty( StyleSheetProperty( property, endValue, propertyIndex ) );
			}
			break;
		}
		case PropertyType::RadiusLength: {
			Sizef start( Borders::radiusFromString( widget, startValue ) );
			Sizef end( Borders::radiusFromString( widget, endValue ) );
			Float x = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.x, end.x - start.x, 1.f );
			Float y = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.y, end.y - start.y, 1.f );
			widget->applyProperty( StyleSheetProperty(
				property, String::fromFloat( x ) + " " + String::fromFloat( y ), propertyIndex ) );
			if ( isDone ) {
				widget->applyProperty( StyleSheetProperty( property, endValue, propertyIndex ) );
			}
			break;
		}
		case PropertyType::Vector2: {
			Vector2f start( StyleSheetProperty( property, startValue ).asVector2f() );
			Vector2f end( StyleSheetProperty( property, endValue ).asVector2f() );
			Float x = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.x, end.x - start.x, 1.f );
			Float y = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.y, end.y - start.y, 1.f );
			widget->applyProperty( StyleSheetProperty(
				property, String::fromFloat( x ) + " " + String::fromFloat( y ), propertyIndex ) );
			if ( isDone ) {
				widget->applyProperty( StyleSheetProperty( property, endValue, propertyIndex ) );
			}
			break;
		}
		case PropertyType::BackgroundSize: {
			Sizef start( widget->getBackground()
							 ->getLayer( propertyIndex )
							 ->calcDrawableSize( startValue ) );
			Sizef end(
				widget->getBackground()->getLayer( propertyIndex )->calcDrawableSize( endValue ) );
			Float x = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.x, end.x - start.x, 1.f );
			Float y = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.y, end.y - start.y, 1.f );
			widget->applyProperty( StyleSheetProperty(
				property, String::fromFloat( x, "px" ) + " " + String::fromFloat( y, "px" ),
				propertyIndex ) );
			if ( isDone ) {
				widget->applyProperty( StyleSheetProperty( property, endValue, propertyIndex ) );
			}
			break;
		}
		case PropertyType::ForegroundSize: {
			Sizef start( widget->getForeground()
							 ->getLayer( propertyIndex )
							 ->calcDrawableSize( startValue ) );
			Sizef end(
				widget->getForeground()->getLayer( propertyIndex )->calcDrawableSize( endValue ) );
			Float x = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.x, end.x - start.x, 1.f );
			Float y = easingFn( timingFunction, timingFunctionParameters, normalizedProgress,
								start.y, end.y - start.y, 1.f );
			widget->applyProperty( StyleSheetProperty(
				property, String::fromFloat( x, "px" ) + " " + String::fromFloat( y, "px" ),
				propertyIndex ) );
			if ( isDone ) {
				widget->applyProperty( StyleSheetProperty( property, endValue, propertyIndex ) );
			}
			break;
		}
		default:
			break;
	}
}

StyleSheetPropertyAnimation* StyleSheetPropertyAnimation::fromAnimationKeyframes(
	const AnimationDefinition& animation, const KeyframesDefinition& keyframes,
	const PropertyDefinition* propertyDef, UIWidget* widget, const Uint32& propertyIndex,
	const AnimationOrigin& ) {
	std::vector<std::string> properties;
	std::vector<Float> times;

	for ( auto& blockIt : keyframes.getKeyframeBlocks() ) {
		const KeyframesDefinition::KeyframeBlock& block = blockIt.second;
		auto propIt = block.properties.find( propertyDef->getId() );

		if ( propIt != block.properties.end() ) {
			properties.push_back( propIt->second.getValue() );
		} else {
			if ( properties.empty() ) {
				// Get the start value from the widget.
				properties.push_back( widget->getPropertyString( propertyDef, propertyIndex ) );
			} else {
				// If already exists get the start value from the previous keyframe block.
				properties.push_back( properties[properties.size() - 1] );
			}
		}

		times.push_back( block.normalizedTime );
	}

	return New( animation, propertyDef, properties, times, propertyIndex,
				AnimationOrigin::Animation );
}

bool StyleSheetPropertyAnimation::animationSupported( const PropertyType& type ) {
	switch ( type ) {
		case PropertyType::NumberFloat:
		case PropertyType::NumberInt:
		case PropertyType::NumberLength:
		case PropertyType::Color:
		case PropertyType::Vector2:
		case PropertyType::BackgroundSize:
		case PropertyType::ForegroundSize:
		case PropertyType::RadiusLength:
			return true;
		default:
			return false;
	}
}

StyleSheetPropertyAnimation* StyleSheetPropertyAnimation::New(
	const AnimationDefinition& animation, const PropertyDefinition* propertyDef,
	std::vector<std::string> states, std::vector<Float> animationStepsTime,
	const Uint32& propertyIndex, const AnimationOrigin& animationOrigin ) {
	return eeNew( StyleSheetPropertyAnimation, ( animation, propertyDef, states, animationStepsTime,
												 propertyIndex, animationOrigin ) );
}

StyleSheetPropertyAnimation* StyleSheetPropertyAnimation::New(
	const PropertyDefinition* property, const std::string& startValue, const std::string& endValue,
	const Uint32& propertyIndex, const Time& duration, const Time& delay,
	const Ease::Interpolation& timingFunction, const std::vector<double>& timingFunctionParameters,
	const AnimationOrigin& animationOrigin ) {
	TimingFunction::Parameters parameters;
	parameters.assign( timingFunctionParameters.begin(), timingFunctionParameters.end() );
	return New( property, startValue, endValue, propertyIndex, duration, delay, timingFunction,
				parameters, animationOrigin );
}

StyleSheetPropertyAnimation*
StyleSheetPropertyAnimation::New( const PropertyDefinition* property, const std::string& startValue,
								  const std::string& endValue, const Uint32& propertyIndex,
								  const Time& duration, const Time& delay,
								  const Ease::Interpolation& timingFunction,
								  const TimingFunction::Parameters& timingFunctionParameters,
								  const AnimationOrigin& animationOrigin ) {
	AnimationDefinition animation;
	animation.setDelay( delay );
	animation.setDuration( duration );
	animation.setTimingFunction( timingFunction );
	animation.setTimingFunctionParameters( timingFunctionParameters );
	return eeNew( StyleSheetPropertyAnimation,
				  ( animation, property, SmallVector<std::string, 4>{ startValue, endValue },
					SmallVector<Float, 4>{ 0, 1 }, propertyIndex, animationOrigin ) );
}

StyleSheetPropertyAnimation::StyleSheetPropertyAnimation( const AnimationDefinition& animation,
														  const PropertyDefinition* propertyDef,
														  std::vector<std::string> states,
														  std::vector<Float> animationStepsTime,
														  const Uint32& propertyIndex,
														  const AnimationOrigin& animationOrigin ) :
	mAnimation( animation ),
	mPropertyDef( propertyDef ),
	mStates( std::make_move_iterator( states.begin() ), std::make_move_iterator( states.end() ) ),
	mAnimationStepsTime( std::make_move_iterator( animationStepsTime.begin() ),
						 std::make_move_iterator( animationStepsTime.end() ) ),
	mPendingIterations( animation.getIterations() ),
	mPropertyIndex( propertyIndex ),
	mAnimationOrigin( animationOrigin ),
	mPaused( mAnimation.isPaused() ) {
	mId = ID;
}

StyleSheetPropertyAnimation::StyleSheetPropertyAnimation( const AnimationDefinition& animation,
														  const PropertyDefinition* propertyDef,
														  SmallVector<std::string, 4> states,
														  SmallVector<Float, 4> animationStepsTime,
														  const Uint32& propertyIndex,
														  const AnimationOrigin& animationOrigin ) :
	mAnimation( animation ),
	mPropertyDef( propertyDef ),
	mStates( std::move( states ) ),
	mAnimationStepsTime( std::move( animationStepsTime ) ),
	mPendingIterations( animation.getIterations() ),
	mPropertyIndex( propertyIndex ),
	mAnimationOrigin( animationOrigin ),
	mPaused( mAnimation.isPaused() ) {
	mId = ID;
}

void StyleSheetPropertyAnimation::start() {
	onStart();

	sendEvent( ActionType::OnStart );
}

void StyleSheetPropertyAnimation::stop() {
	onStop();

	sendEvent( ActionType::OnStop );
}

void StyleSheetPropertyAnimation::update( const Time& elapsed ) {
	if ( mPaused )
		return;

	// Resumed within the interval a real-time update covers (by the input that ended a sleep):
	// only the part after it counts, as for an action added then. Clamped, not subtracted:
	// ActionManager may already have cut the delta to when the animation was added, and the
	// later of the two times bounds it (see RealTimeUpdate::timeSince()).
	Time time = elapsed;
	if ( mResumedAtUs != 0 ) {
		if ( const auto since = Scene::Private::RealTimeUpdate::timeSince( mResumedAtUs );
			 since && *since < time )
			time = *since;
		mResumedAtUs = 0;
	}

	const Time delay = mAnimation.getDelay();
	const bool wasDelayed = mRealElapsed < delay;
	mRealElapsed += time;

	bool wasDone = false;

	if ( mRealElapsed >= delay ) {
		// Only the part of the step after the delay is active time: an update that spans the
		// whole delay (the loop slept through it) must not advance the animation by it.
		mElapsed += wasDelayed ? mRealElapsed - delay : time;

		if ( mPendingIterations > 0 ) {
			while ( mElapsed > mAnimation.getDuration() ) {
				if ( mPendingIterations > 0 ) {
					mPendingIterations--;

					if ( mPendingIterations > 0 ) {
						wasDone = true;
						mElapsed -= mAnimation.getDuration();
					} else {
						mElapsed = mAnimation.getDuration();
					}
				} else {
					break;
				}
			}
		} else if ( mPendingIterations == -1 ) {
			while ( mElapsed > mAnimation.getDuration() ) {
				mElapsed -= mAnimation.getDuration();
				wasDone = true;
			}
		}

		if ( wasDone && ( mPendingIterations > 0 || mPendingIterations == -1 ) ) {
			if ( mAnimation.getDirection() == AnimationDefinition::AnimationDirection::Alternate ||
				 mAnimation.getDirection() ==
					 AnimationDefinition::AnimationDirection::AlternateReverse ) {
				reverseAnimation();
			}
		}

		onUpdate( time );

		if ( isDone() ) {
			notifyClose();
		}
	}
}

bool StyleSheetPropertyAnimation::isDone() {
	return mElapsed.asMicroseconds() >= mAnimation.getDuration().asMicroseconds() &&
		   ( mPendingIterations == 0 || mPendingIterations != -1 );
}

Float StyleSheetPropertyAnimation::getCurrentProgress() {
	return eemin( mElapsed.asMilliseconds() / mAnimation.getDuration().asMilliseconds(), 1. );
}

Time StyleSheetPropertyAnimation::getTotalTime() {
	return mAnimation.getDuration();
}

Action* StyleSheetPropertyAnimation::clone() const {
	return eeNew( StyleSheetPropertyAnimation,
				  ( mAnimation, mPropertyDef, mStates, mAnimationStepsTime, mPropertyIndex,
					mAnimationOrigin ) );
}

Action* StyleSheetPropertyAnimation::reverse() const {
	SmallVector<std::string, 4> vcopy( mStates );
	std::reverse( vcopy.begin(), vcopy.end() );
	return eeNew( StyleSheetPropertyAnimation,
				  ( mAnimation, mPropertyDef, std::move( vcopy ), mAnimationStepsTime,
					mPropertyIndex, mAnimationOrigin ) );
}

const Uint32& StyleSheetPropertyAnimation::getPropertyIndex() const {
	return mPropertyIndex;
}

const std::string& StyleSheetPropertyAnimation::getStartValue() const {
	return mStates[0];
}

const std::string& StyleSheetPropertyAnimation::getEndValue() const {
	return mStates[mStates.size() - 1];
}

void StyleSheetPropertyAnimation::onStart() {
	if ( mRealElapsed >= mAnimation.getDelay() ) {
		onUpdate( Time::Zero );
	}
}

void StyleSheetPropertyAnimation::onUpdate( const Time& ) {
	if ( NULL != mNode && mNode->isWidget() ) {
		UIWidget* widget = mNode->asType<UIWidget>();

		Int32 curPos = 1;
		Float normalizedProgress = getCurrentProgress();

		for ( size_t i = 1; i < mAnimationStepsTime.size(); i++ ) {
			if ( normalizedProgress >= mAnimationStepsTime[i - 1] &&
				 normalizedProgress <= mAnimationStepsTime[i] ) {
				curPos = i;
				break;
			}
		}

		if ( curPos - 1 >= 0 && curPos < static_cast<Int32>( mStates.size() ) ) {
			Float relTime = mAnimationStepsTime[curPos] - mAnimationStepsTime[curPos - 1];
			Float curTime = normalizedProgress - mAnimationStepsTime[curPos - 1];
			Float relativeProgress = curTime / relTime;
			// Don't advance what nobody can see: a new step invalidates the scene even under a
			// hidden parent. Held steps need no such care, since unchanged values don't redraw,
			// and they must still apply: relative values depend on more than the progress.
			if ( mAnimation.getTimingFunction() == Ease::Interpolation::Steps && !isDone() &&
				 !widget->isMeOrParentTreeVisible() )
				return;
			tweenProperty( widget, relativeProgress, mPropertyDef, mStates[curPos - 1],
						   mStates[curPos], mAnimation.getTimingFunction(),
						   mAnimation.getTimingFunctionParametersInline(), mPropertyIndex,
						   isDone() );
		}
	}
}

void StyleSheetPropertyAnimation::onTargetChange() {
	if ( NULL != mNode && mNode->isWidget() && mAnimationOrigin == AnimationOrigin::Animation ) {
		if ( mAnimation.getFillMode() == AnimationDefinition::AnimationFillMode::None ) {
			UIWidget* widget = mNode->asType<UIWidget>();
			mFillModeValue = widget->getPropertyString( mPropertyDef, mPropertyIndex );
		} else if ( mAnimation.getFillMode() == AnimationDefinition::AnimationFillMode::Forwards ) {
			if ( mStates.empty() )
				return;
			switch ( mAnimation.getDirection() ) {
				case AnimationDefinition::AnimationDirection::Normal: {
					mFillModeValue = mStates[mStates.size() - 1];
					break;
				}
				case AnimationDefinition::AnimationDirection::Reverse: {
					mFillModeValue = mStates[0];
					break;
				}
				case AnimationDefinition::AnimationDirection::Alternate: {
					if ( mAnimation.getIterations() % 2 == 0 ) {
						mFillModeValue = mStates[0];
					} else {
						mFillModeValue = mStates[mStates.size() - 1];
					}
					break;
				}
				case AnimationDefinition::AnimationDirection::AlternateReverse: {
					if ( mAnimation.getIterations() % 2 == 0 ) {
						mFillModeValue = mStates[mStates.size() - 1];
					} else {

						mFillModeValue = mStates[0];
					}
					break;
				}
			}
		} else if ( mAnimation.getFillMode() ==
					AnimationDefinition::AnimationFillMode::Backwards ) {
			if ( mStates.empty() )
				return;
			if ( mAnimation.getDirection() == AnimationDefinition::AnimationDirection::Normal ||
				 mAnimation.getDirection() == AnimationDefinition::AnimationDirection::Alternate ) {
				mFillModeValue = mStates[0];
			} else {
				mFillModeValue = mStates[mStates.size() - 1];
			}
		}
	}
}

void StyleSheetPropertyAnimation::setElapsed( const Time& elapsed ) {
	mElapsed = elapsed;

	if ( mPendingIterations > 0 ) {
		while ( mElapsed > mAnimation.getDuration() ) {
			if ( mPendingIterations > 0 ) {
				mPendingIterations--;
				mElapsed = mAnimation.getDuration() - mElapsed;
			} else {
				break;
			}
		}
	}
}

const AnimationOrigin& StyleSheetPropertyAnimation::getAnimationOrigin() const {
	return mAnimationOrigin;
}

void StyleSheetPropertyAnimation::onResume() {
	mResumedAtUs = Scene::Private::RealTimeUpdate::now();
}

void StyleSheetPropertyAnimation::setRunning( const bool& running ) {
	if ( mPaused && running )
		onResume();
	mPaused = !running;
}

void StyleSheetPropertyAnimation::setPaused( const bool& paused ) {
	if ( mPaused && !paused )
		onResume();
	mPaused = paused;
	if ( !mPaused )
		onUpdate( Time::Zero );
}

void StyleSheetPropertyAnimation::notifyClose() {
	if ( mAnimationOrigin == AnimationOrigin::Animation && NULL != mNode && mNode->isWidget() ) {
		if ( mAnimation.getFillMode() != AnimationDefinition::AnimationFillMode::Both ) {
			UIWidget* widget = mNode->asType<UIWidget>();
			widget->applyProperty(
				StyleSheetProperty( mPropertyDef, mFillModeValue, mPropertyIndex ) );
		}
	}
}

const AnimationDefinition& StyleSheetPropertyAnimation::getAnimation() const {
	return mAnimation;
}

const Time& StyleSheetPropertyAnimation::getElapsed() const {
	return mElapsed;
}

void StyleSheetPropertyAnimation::prepareDirection() {
	if ( mAnimation.getDirection() == AnimationDefinition::AnimationDirection::Reverse ||
		 mAnimation.getDirection() == AnimationDefinition::AnimationDirection::AlternateReverse ) {
		reverseAnimation();
	}
}

void StyleSheetPropertyAnimation::reverseAnimation() {
	SmallVector<std::string, 4> reverseCopy( mStates );
	std::reverse( reverseCopy.begin(), reverseCopy.end() );
	mStates = std::move( reverseCopy );

	SmallVector<Float, 4> reverseTimes( mAnimationStepsTime );
	std::reverse( reverseTimes.begin(), reverseTimes.end() );
	for ( size_t i = 0; i < reverseTimes.size(); i++ ) {
		reverseTimes[i] = 1.f - reverseTimes[i];
	}
	mAnimationStepsTime = std::move( reverseTimes );
}

UpdateSchedule StyleSheetPropertyAnimation::getNextUpdateTime() {
	// Finished: the next update completes it.
	if ( isDone() )
		return UpdateSchedule::timer( UpdateSchedule::dueNow() );
	if ( mPaused )
		return {};
	// update() counts the time it is given against the delay first, so one update can cover the
	// rest of the animation-delay and start the animation where it should be.
	if ( mRealElapsed < mAnimation.getDelay() )
		return UpdateSchedule::timer( mAnimation.getDelay() - mRealElapsed );
	return UpdateSchedule::frames();
}

}}} // namespace EE::UI::CSS
