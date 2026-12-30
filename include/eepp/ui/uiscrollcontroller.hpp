#ifndef EE_UI_UISCROLLCONTROLLER_HPP
#define EE_UI_UISCROLLCONTROLLER_HPP

#include <array>
#include <eepp/math/vector2.hpp>
#include <eepp/system/time.hpp>

using namespace EE::Math;
using namespace EE::System;

namespace EE { namespace UI {

/**
 * @brief Allocation-free, frame-rate-independent scroll motion state.
 *
 * The controller operates in pixel coordinates but deliberately does not own a widget. This lets
 * virtualized views, translated child views, and text editors share the same motion without
 * forcing them into a common rendering hierarchy.
 */
class EE_API UIScrollController {
  public:
	UIScrollController();

	/** Synchronizes the controller with an externally changed scroll position and stops motion. */
	void setPosition( const Vector2f& position, const Vector2f& maxPosition );

	/** Adds a wheel displacement. Returns false when the target cannot move in either axis. */
	bool scrollBy( const Vector2f& delta, const Vector2f& currentPosition,
				   const Vector2f& maxPosition, bool smooth, Float durationScale = 1.f );

	/** Starts direct manipulation at the current scroll position. */
	void beginDrag( const Vector2f& position, const Vector2f& maxPosition );

	/** Applies a drag displacement and records a filtered release velocity. */
	bool dragBy( const Vector2f& delta, const Time& elapsed, const Vector2f& maxPosition );

	/** Transitions a direct manipulation into inertial motion. */
	void endDrag();

	/** Advances smooth or inertial motion. Returns true when the position changed. */
	bool update( const Time& elapsed, const Vector2f& maxPosition );

	/** Stops all pending motion at the current controller position. */
	void stop();

	bool isActive() const;

	bool isDragging() const;

	Vector2f getPosition() const;

	/** The position without rounding. Past 16 million pixels a Float only holds even positions, so
	 * short steps would round away or grow. */
	const Vector2d& getPrecisePosition() const;

	/** Where a smooth wheel scroll will end. getPosition() gets there over a few frames, and a new
	 * wheel step moves the target further from here, not from the position on screen. Without a
	 * wheel scroll in progress it's the same as the position, also while dragging or in inertia. */
	Vector2f getTarget() const;

	const Vector2f& getVelocity() const;

	Time getWheelScrollDuration() const;

	/** Sets the duration used to visually interpolate one wheel displacement. */
	void setWheelScrollDuration( const Time& duration );

	Vector2f getDragDeceleration() const;

	void setDragDeceleration( const Vector2f& deceleration );

  protected:
	/** Moves to a position that a widget reports. Widgets hold it as Float: when it is only the
	 * rounded current position, the precise one stays. */
	void syncPosition( const Vector2f& position, const Vector2f& maxPosition );

	enum class Mode : Uint8 { Idle, Smooth, Dragging, Momentum };
	struct SmoothTween {
		Vector2f delta;
		Float elapsed{ 0.f };
		Float duration{ 0.f };
	};

	Vector2d mPosition;
	Vector2d mTarget;
	Vector2f mVelocity;
	Vector2f mDragDeceleration{ 5.f, 5.f };
	std::array<SmoothTween, 32> mSmoothTweens;
	Time mWheelScrollDuration{ Milliseconds( 100 ) };
	Uint32 mSmoothTweenCount{ 0 };
	Mode mMode{ Mode::Idle };
};

}} // namespace EE::UI

#endif // EE_UI_UISCROLLCONTROLLER_HPP
