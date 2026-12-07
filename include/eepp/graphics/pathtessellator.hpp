#ifndef EE_GRAPHICS_PATHTESSELLATOR_HPP
#define EE_GRAPHICS_PATHTESSELLATOR_HPP

#include <eepp/graphics/base.hpp>
#include <eepp/graphics/linestyle.hpp>
#include <eepp/system/color.hpp>
#include <vector>
using namespace EE::System;

namespace EE { namespace Graphics {

class VertexBuffer;

/** Indexed triangles in the structure-of-arrays layout VertexBuffer uses: one position and one
 * color per vertex, three indices per triangle.
 *
 * PathTessellator appends to a mesh and never reads its existing contents, so several shapes
 * can share one mesh and one draw call. clear() keeps the capacity: a mesh reused across frames
 * stops allocating once it has grown to its working size. */
struct EE_API PathMesh {
	std::vector<Vector2f> positions;
	std::vector<Color> colors;
	std::vector<Uint32> indices;

	/** Removes every vertex and index, keeping the allocated capacity. */
	void clear();

	bool empty() const { return indices.empty(); }

	/** Exchanges the three arrays with @p buffer's position, color and index arrays, without
	 * copying. The buffer must use VERTEX_FLAGS_PRIMITIVE plus VERTEX_FLAG_USE_INDICES and draw
	 * PRIMITIVE_TRIANGLES. Swapping a buffer's arrays in, appending and swapping back edits a
	 * buffer in place; the buffer still needs compile() or update() afterwards. */
	void swap( VertexBuffer& buffer );
};

/** Quality settings of PathTessellator, in the units of the tessellated coordinates. */
struct TessellationOptions {
	//! Width of the coverage ramp, centered on each edge.
	Float fringe{ 1.f };
	//! Largest distance allowed between a curve and its polygon approximation.
	Float curveTolerance{ 0.25f };
	//! Add the coverage ramp. Without it the output is the exact shape with hard edges.
	bool antialias{ true };
};

/** CPU tessellation of 2D strokes and fills into indexed triangles, with optional coverage
 * antialiasing built into the geometry.
 *
 * Antialiasing adds a ramp of TessellationOptions::fringe width centered on every exposed edge:
 * vertices on the inner side carry the color, vertices on the outer side carry zero alpha, and the
 * GPU interpolates between them. It needs no multisampling, extra render target, shader or texture,
 * so the output batches with any other untextured geometry. Colors use straight (non-premultiplied)
 * alpha: coverage scales only the alpha channel, as eepp's default BlendMode::Alpha() expects. The
 * result approximates pixel coverage; it is not exact area.
 *
 * Coordinates are physical pixels. The fringe and the curve tolerance are measured in the
 * coordinates given, so geometry drawn later through a scale must be tessellated in the final
 * pixel space (or with fringe and tolerance divided by the scale). Translations and rotations
 * keep the coverage valid.
 *
 * Work is linear in the number of points (curves add their subdivision), uses no trigonometry
 * per point and allocates only when the mesh has to grow. Paths are expected to be simple:
 * a stroke that crosses itself draws the overlap twice, which shows on translucent strokes.
 * The same holds inside a sharp turn whose neighboring segments are shorter than the inner
 * miter (roughly, a hook shorter than the stroke width): the two segment bodies then overlap
 * on the inner side instead of sharing a corner. fillConvex() requires a convex polygon. */
class EE_API PathTessellator {
  public:
	/** Strokes an open or closed polyline. Non-finite points split the polyline into separate
	 * open runs; repeated points are ignored. A width below the fringe is drawn as a fringe-wide
	 * line with proportionally lower alpha, which keeps its perceived weight. */
	static void strokePolyline( PathMesh& mesh, const Vector2f* points, size_t count, bool closed,
								const StrokeStyle& style, const Color& color,
								const TessellationOptions& options = TessellationOptions() );

	/** Fills a convex polygon given in either winding. Non-finite points reject the polygon;
	 * repeated points are ignored. A polygon too small for the inset ramp is drawn as a
	 * single cone of matching total coverage. */
	static void fillConvex( PathMesh& mesh, const Vector2f* points, size_t count,
							const Color& color,
							const TessellationOptions& options = TessellationOptions() );

	/** Fills a circle. */
	static void fillCircle( PathMesh& mesh, const Vector2f& center, Float radius,
							const Color& color,
							const TessellationOptions& options = TessellationOptions() );

	/** Strokes a circle of @p radius with a stroke centered on it. */
	static void strokeCircle( PathMesh& mesh, const Vector2f& center, Float radius, Float width,
							  const Color& color,
							  const TessellationOptions& options = TessellationOptions() );

	/** Strokes a circular arc. Angles are in degrees, clockwise on screen (y down) from the
	 * positive x axis; a sweep of 360 or more strokes the closed circle. */
	static void strokeArc( PathMesh& mesh, const Vector2f& center, Float radius, Float startAngle,
						   Float sweepAngle, const StrokeStyle& style, const Color& color,
						   const TessellationOptions& options = TessellationOptions() );

	/** Fills a rectangle with circular corners of @p radius, clamped to half the shorter side.
	 * Prefer the existing rectangle paths for pixel-aligned rectangles without radius. */
	static void fillRoundedRect( PathMesh& mesh, const Rectf& rect, Float radius,
								 const Color& color,
								 const TessellationOptions& options = TessellationOptions() );

	/** Strokes the outline of a rounded rectangle, centered on its edge. */
	static void strokeRoundedRect( PathMesh& mesh, const Rectf& rect, Float radius, Float width,
								   const Color& color,
								   const TessellationOptions& options = TessellationOptions() );

	/** Number of segments that keeps a full circle of @p radius within @p tolerance of the
	 * polygon approximating it, bounded to [8, 512]. */
	static Uint32 circleSegments( Float radius, Float tolerance );
};

}} // namespace EE::Graphics

#endif
