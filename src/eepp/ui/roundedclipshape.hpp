#ifndef EE_UI_ROUNDEDCLIPSHAPE_HPP
#define EE_UI_ROUNDEDCLIPSHAPE_HPP

#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/ui/border.hpp>

namespace EE { namespace UI {

/** Hard-edged rounded rectangle for ClippingMask: the stencil takes every rasterized fragment
 * whatever its alpha, so the mask must end exactly on the shape's edge, without the coverage ramp
 * the visible background has. The geometry is cached and rebuilt only when radii or size change. */
class RoundedClipShape : public Drawable {
  public:
	RoundedClipShape();

	/** Sets the shape; @p radius as UIBackgroundDrawable resolves it (not normalized yet). */
	void set( const BorderRadiuses& radius, const Vector2f& position, const Sizef& size );

	Sizef getSize() override;

	Sizef getPixelsSize() override;

	void draw() override;

	void draw( const Vector2f& position ) override;

	void draw( const Vector2f& position, const Sizef& size ) override;

	bool isStateful() override;

  protected:
	VertexBufferUniquePtr mVertexBuffer;
	BorderRadiuses mRadius;
	Sizef mSize;
	bool mNeedsUpdate{ true };
};

}} // namespace EE::UI

#endif
