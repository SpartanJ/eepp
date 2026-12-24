#ifndef EE_GRAPHICS_ARCDRAWABLE
#define EE_GRAPHICS_ARCDRAWABLE

#include <eepp/config.hpp>
#include <eepp/graphics/primitivedrawable.hpp>

namespace EE { namespace Graphics {

class EE_API ArcDrawable : public PrimitiveDrawable {
  public:
	static ArcDrawable* New();

	static ArcDrawable* New( const Float& radius, Uint32 segmentsCount = 64,
							 const Float& arcAngle = 360.f, const Float& arcStartAngle = 0.f );

	ArcDrawable();

	ArcDrawable( const Float& radius, Uint32 segmentsCount = 64, const Float& arcAngle = 360.f,
				 const Float& arcStartAngle = 0.f );

	virtual Sizef getSize();

	virtual Sizef getPixelsSize();

	virtual void draw();

	virtual void draw( const Vector2f& position );

	virtual void draw( const Vector2f& position, const Sizef& size );

	virtual bool isStateful() { return false; }

	DrawablePtr clone() const;

	Float getRadius() const;

	void setRadius( const Float& radius );

	Float getArcAngle() const;

	void setArcAngle( const Float& arcAngle );

	Float getArcStartAngle() const;

	void setArcStartAngle( const Float& arcStartAngle );

	Uint32 getSegmentsCount() const;

	void setSegmentsCount( const Uint32& segmentsCount );

	const Vector2f& getOffset() const;

	void setOffset( const Vector2f& offset );

  protected:
	Float mRadius;
	Uint32 mSegmentsCount;
	Float mArcAngle;
	Float mArcStartAngle;
	Vector2f mOffset;
	//! Position plus offset as of the last draw: the arc's center.
	Vector2f mCenter;
	//! Whether the current vertex buffer holds indexed, antialiased PathTessellator triangles.
	bool mTessellated{ false };

	void updateVertex();

	virtual void onPositionChange();

	/** Builds full circles and line arcs with geometry antialiasing (PathTessellator).
	 * @return False for shapes the tessellator does not cover (partial filled pies), which
	 * keep the hard-edged fan. */
	bool tessellate( Float arcAngle );
};

}} // namespace EE::Graphics

#endif
