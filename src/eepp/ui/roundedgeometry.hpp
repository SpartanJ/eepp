#ifndef EE_UI_ROUNDEDGEOMETRY_HPP
#define EE_UI_ROUNDEDGEOMETRY_HPP

#include <eepp/graphics/vertexbuffer.hpp>
#include <eepp/ui/border.hpp>

namespace EE { namespace UI {

/** Antialiased geometry for rounded UI backgrounds and borders, built with PathTessellator.
 * The target buffer must be indexed (VERTEX_FLAG_USE_INDICES) PRIMITIVE_TRIANGLES; its arrays
 * are reused. Straight edges at whole pixel positions stay sharp: the coverage ramp spans half a
 * pixel on each side of the edge, so the pixel centers it touches are fully in or fully out. */
class RoundedGeometry {
  public:
	/** Fills the rounded rectangle. @p radius is normalized here (CSS overlap scaling). Without
	 * @p antialias the shape ends exactly on its edge, with no coverage ramp. */
	static void background( VertexBuffer* vbo, const BorderRadiuses& radius, const Vector2f& pos,
							const Sizef& size, const Color& color, bool antialias = true );

	/** Draws @p vbo at @p position: geometry is built around the origin, so moving reuses it.
	 * GL polygon smoothing is suspended meanwhile, since it would fade the shared interior
	 * triangle edges of coverage-ramp geometry into seams. */
	static void drawAt( VertexBuffer* vbo, const Vector2f& position );

	/** Builds a rounded border whose four sides are solid with one width and color: a closed
	 * stroke along the middle of the border band.
	 * @return False, leaving @p vbo untouched, when the borders are not uniform, have no radius,
	 * or a corner is too tight for a centered stroke (a radius below half the width); the caller
	 * keeps the general border geometry then. */
	static bool uniformBorder( VertexBuffer* vbo, const Borders& borders, const Vector2f& pos,
							   const Sizef& size );
};

}} // namespace EE::UI

#endif
