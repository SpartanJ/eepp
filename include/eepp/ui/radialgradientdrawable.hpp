#ifndef EE_UI_RADIALGRADIENTDRAWABLE_HPP
#define EE_UI_RADIALGRADIENTDRAWABLE_HPP

#include <eepp/graphics/drawable.hpp>
#include <eepp/ui/lineargradientdrawable.hpp>
#include <vector>

namespace EE { namespace UI {

class EE_API RadialGradientDrawable : public Graphics::Drawable {
  public:
	using Length = CSS::StyleSheetLength;
	using GradientUnit = CSS::StyleSheetLength::Unit;

	using ColorStop = LinearGradientDrawable::ColorStop;

	enum ShapeType { CIRCLE, ELLIPSE };
	/** What the ending shape reaches; EXPLICIT_RADII for one with its own size, see setRadii(). */
	enum Extent { CLOSEST_SIDE, FARTHEST_SIDE, CLOSEST_CORNER, FARTHEST_CORNER, EXPLICIT_RADII };

	static RadialGradientDrawable* New();
	static RadialGradientDrawable* NewRepeating();

	RadialGradientDrawable(
		Graphics::Drawable::Type drawableType = Graphics::Drawable::RADIALGRADIENT );

	virtual Sizef getSize();

	virtual Sizef getPixelsSize();

	virtual void draw();

	virtual void draw( const Vector2f& position );

	virtual void draw( const Vector2f& position, const Sizef& size );

	virtual bool isStateful() { return false; }

	Graphics::DrawablePtr clone() const;

	const std::vector<ColorStop>& getColorStops() const;

	void setColorStops( std::vector<ColorStop> stops );

	ShapeType getShape() const;

	void setShape( ShapeType shape );

	Extent getExtent() const;

	void setExtent( Extent extent );

	const Vector2f& getCenter() const;

	const Vector2f& getCenterOffset() const;

	/** Sets the center: a fraction of the box on each axis, plus an offset in pixels. */
	void setCenter( const Vector2f& centerNormalized, const Vector2f& offset = Vector2f::Zero );

	const Vector2f& getRadii() const;

	const Vector2f& getRadiiOffset() const;

	/** Gives the ending shape its own size, instead of an extent: each radius a fraction of the
	 * box on its axis, plus pixels. A circle uses the horizontal one. */
	void setRadii( const Vector2f& radiiNormalized, const Vector2f& offset );

	void setSize( const Sizef& size );

	bool isRepeating() const;

  protected:
	std::vector<ColorStop> mColorStops;
	ShapeType mShape{ CIRCLE };
	Extent mExtent{ FARTHEST_CORNER };
	Vector2f mCenter{ 0.5f, 0.5f };
	Vector2f mCenterOffset;
	Vector2f mRadii;
	Vector2f mRadiiOffset;
	Sizef mSize;
};

}} // namespace EE::UI

#endif
