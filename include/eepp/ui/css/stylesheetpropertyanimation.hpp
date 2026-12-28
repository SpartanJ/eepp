#ifndef EE_UI_CSS_STYLESHEETPROPERTYANIMATION_HPP
#define EE_UI_CSS_STYLESHEETPROPERTYANIMATION_HPP

#include <eepp/math/ease.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/ui/css/animationdefinition.hpp>
#include <eepp/ui/css/keyframesdefinition.hpp>
#include <eepp/ui/css/propertydefinition.hpp>

using namespace EE::Math;
using namespace EE::Scene;

namespace EE { namespace UI {
class UIWidget;
}} // namespace EE::UI

namespace EE { namespace UI { namespace CSS {

enum class AnimationOrigin : uint8_t { User, Animation, Transition };

class EE_API StyleSheetPropertyAnimation : public Action {
  public:
	static constexpr String::HashType ID = String::hash( "StyleSheetPropertyAnimation" );

	static void tweenProperty( UIWidget* widget, const Float& normalizedProgress,
							   const PropertyDefinition* property, const std::string& startValue,
							   const std::string& endValue,
							   const Ease::Interpolation& timingFunction,
							   const TimingFunction::Parameters& timingFunctionParameters,
							   const Uint32& propertyIndex, const bool& isDone );

	static StyleSheetPropertyAnimation* fromAnimationKeyframes(
		const AnimationDefinition& animation, const KeyframesDefinition& keyframes,
		const PropertyDefinition* propertyDef, UIWidget* widget, const Uint32& propertyIndex,
		const AnimationOrigin& animationOrigin = AnimationOrigin::Animation );

	static bool animationSupported( const PropertyType& type );

	static StyleSheetPropertyAnimation*
	New( const AnimationDefinition& animation, const PropertyDefinition* propertyDef,
		 std::vector<std::string> states, std::vector<Float> animationStepsTime,
		 const Uint32& propertyIndex, const AnimationOrigin& animationOrigin );

	static StyleSheetPropertyAnimation*
	New( const PropertyDefinition* property, const std::string& startValue,
		 const std::string& endValue, const Uint32& propertyIndex, const Time& duration,
		 const Time& delay, const Ease::Interpolation& timingFunction,
		 const std::vector<double>& timingFunctionParameters,
		 const AnimationOrigin& animationOrigin );

	static StyleSheetPropertyAnimation*
	New( const PropertyDefinition* property, const std::string& startValue,
		 const std::string& endValue, const Uint32& propertyIndex, const Time& duration,
		 const Time& delay, const Ease::Interpolation& timingFunction,
		 const TimingFunction::Parameters& timingFunctionParameters,
		 const AnimationOrigin& animationOrigin );

	void start() override;

	void stop() override;

	void update( const Time& time ) override;

	bool isDone() override;

	Float getCurrentProgress() override;

	Time getTotalTime() override;

	UpdateSchedule getNextUpdateTime() override;

	Action* clone() const override;

	Action* reverse() const override;

	const Uint32& getPropertyIndex() const;

	const std::string& getStartValue() const;

	const std::string& getEndValue() const;

	const Time& getElapsed() const;

	void setElapsed( const Time& elapsed );

	/** Applies the value of the current time again, the start value during the delay, without
	 * advancing. */
	void applyCurrentValue();

	const AnimationOrigin& getAnimationOrigin() const;

	void setRunning( const bool& running );

	void setPaused( const bool& paused );

	void notifyClose();

	const AnimationDefinition& getAnimation() const;

  protected:
	AnimationDefinition mAnimation;
	const PropertyDefinition* mPropertyDef;
	SmallVector<std::string, 4> mStates;
	SmallVector<Float, 4> mAnimationStepsTime;
	Time mRealElapsed;
	Time mElapsed;
	Int32 mPendingIterations;
	Uint32 mPropertyIndex;
	std::string mFillModeValue;
	AnimationOrigin mAnimationOrigin;
	bool mPaused;
	bool mOddIteration{ false };
	/** When a paused animation resumed (steady clock, microseconds), until its next update; 0
	 * otherwise. */
	Int64 mResumedAtUs{ 0 };

	void onResume();

	StyleSheetPropertyAnimation( const AnimationDefinition& animation,
								 const PropertyDefinition* propertyDef,
								 std::vector<std::string> states,
								 std::vector<Float> animationStepsTime, const Uint32& propertyIndex,
								 const AnimationOrigin& animationOrigin );

	StyleSheetPropertyAnimation( const AnimationDefinition& animation,
								 const PropertyDefinition* propertyDef,
								 SmallVector<std::string, 4> states,
								 SmallVector<Float, 4> animationStepsTime,
								 const Uint32& propertyIndex,
								 const AnimationOrigin& animationOrigin );

	void onStart() override;

	void onUpdate( const Time& time ) override;

	void onTargetChange() override;

	void prepareDirection();

	void reverseAnimation();

  private:
	void advanceIterations( const Time& elapsed );

	bool isInstantaneous() const;

	bool isReversedIteration( bool oddIteration ) const;

	Float getIterationProgress( bool reversed );

	const std::string& getFirstFillValue() const;

	const std::string& getLastFillValue() const;

	void finishInstantaneous( const Time& time );
};

}}} // namespace EE::UI::CSS

#endif // EE_UI_CSS_STYLESHEETPROPERTYANIMATION_HPP
