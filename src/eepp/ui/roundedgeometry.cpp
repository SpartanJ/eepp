#include <algorithm>
#include <cmath>
#include <eepp/core/containers.hpp>
#include <eepp/graphics/pathtessellator.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/ui/roundedgeometry.hpp>

namespace EE { namespace UI {

namespace {

constexpr Float kPi = 3.14159265358979323846f;
//! Typical rounded controls stay on the stack: four corners of up to 23 points each.
using Contour = SmallVector<Vector2f, 96>;

/** Appends the outline of a rectangle with elliptical corners, clockwise on screen (y down),
 * starting at the top-left corner. A zero corner contributes its single corner point. */
void roundedContour( Contour& points, const Rectf& rect, const BorderRadiuses& radius ) {
	const Sizef corners[4] = { radius.topLeft, radius.topRight, radius.bottomRight,
							   radius.bottomLeft };
	const Vector2f cornerPoints[4] = { { rect.Left, rect.Top },
									   { rect.Right, rect.Top },
									   { rect.Right, rect.Bottom },
									   { rect.Left, rect.Bottom } };
	// Unit vectors from each corner's ellipse center towards the corner point.
	const Vector2f outward[4] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	for ( int corner = 0; corner < 4; ++corner ) {
		const Sizef& r = corners[corner];
		if ( !( r.x > 0.f ) || !( r.y > 0.f ) ) {
			points.push_back( cornerPoints[corner] );
			continue;
		}
		const Vector2f center( cornerPoints[corner].x - outward[corner].x * r.x,
							   cornerPoints[corner].y - outward[corner].y * r.y );
		const Uint32 steps = std::max<Uint32>(
			1, ( PathTessellator::circleSegments( std::max( r.x, r.y ),
												  TessellationOptions().curveTolerance ) +
				 3 ) /
				   4 );
		// Each corner sweeps a quarter turn clockwise on screen, starting at 180° for the
		// top-left one; a rotation recurrence avoids per-point trigonometry.
		const Float start = kPi * ( 1.f + corner * 0.5f );
		const Float step = kPi * 0.5f / steps;
		Vector2f direction( std::cos( start ), std::sin( start ) );
		const Float cosStep = std::cos( step );
		const Float sinStep = std::sin( step );
		for ( Uint32 i = 0; i <= steps; ++i ) {
			points.emplace_back( center.x + direction.x * r.x, center.y + direction.y * r.y );
			direction = Vector2f( direction.x * cosStep - direction.y * sinStep,
								  direction.x * sinStep + direction.y * cosStep );
		}
	}
}

bool hasRadius( const BorderRadiuses& radius ) {
	return radius.topLeft != Sizef::Zero || radius.topRight != Sizef::Zero ||
		   radius.bottomLeft != Sizef::Zero || radius.bottomRight != Sizef::Zero;
}

/** Runs @p build on a mesh holding the buffer's own arrays, so rebuilds reuse their capacity. */
template <typename Build> void buildInto( VertexBuffer* vbo, Build&& build ) {
	PathMesh mesh;
	mesh.swap( *vbo );
	mesh.clear();
	build( mesh );
	mesh.swap( *vbo );
}

} // namespace

void RoundedGeometry::background( VertexBuffer* vbo, const BorderRadiuses& radius,
								  const Vector2f& pos, const Sizef& size, const Color& color,
								  bool antialias ) {
	buildInto( vbo, [&]( PathMesh& mesh ) {
		Contour points;
		roundedContour( points, Rectf( pos, size ), Borders::normalizeRadiuses( radius, size ) );
		TessellationOptions options;
		options.antialias = antialias;
		PathTessellator::fillConvex( mesh, points.data(), points.size(), color, options );
	} );
}

void RoundedGeometry::drawAt( VertexBuffer* vbo, const Vector2f& position ) {
	// A fully transparent shape, such as one in a popup fading in, tessellates to nothing.
	if ( vbo->getIndexCount() == 0 )
		return;
	const bool polygonSmooth = GLi->isPolygonSmooth();
	// bind() flushes the pending batch first, so the state change only affects this draw.
	vbo->bind();
	if ( polygonSmooth )
		GLi->polygonSmooth( false );
	GLi->translatef( position.x, position.y, 0 );
	vbo->draw();
	GLi->translatef( -position.x, -position.y, 0 );
	if ( polygonSmooth )
		GLi->polygonSmooth( true );
	vbo->unbind();
}

bool RoundedGeometry::uniformBorder( VertexBuffer* vbo, const Borders& borders, const Vector2f& pos,
									 const Sizef& size ) {
	const Border& top = borders.top;
	const auto same = [&top]( const Border& border ) {
		return border.width == top.width && border.color == top.color &&
			   border.style == BorderStyle::Solid;
	};
	if ( top.width <= 0 || top.style != BorderStyle::Solid || !same( borders.right ) ||
		 !same( borders.bottom ) || !same( borders.left ) || !hasRadius( borders.radius ) )
		return false;
	// Like the general geometry, a border never grows past half the box.
	const Float width =
		std::min<Float>( top.width, std::min( size.getWidth(), size.getHeight() ) * 0.5f );
	if ( !( width > 0.f ) )
		return false;
	const BorderRadiuses outer = Borders::normalizeRadiuses( borders.radius, size );
	const Float half = width * 0.5f;
	// The centerline has the outer radii minus half the width. A rounded corner tighter than
	// that cannot keep its rounded outer edge with a centered stroke.
	BorderRadiuses middle;
	const auto inset = [half]( const Sizef& r, Sizef& out ) {
		if ( r == Sizef::Zero ) {
			out = Sizef::Zero;
			return true;
		}
		if ( r.x < half || r.y < half )
			return false;
		out = Sizef( r.x - half, r.y - half );
		return true;
	};
	if ( !inset( outer.topLeft, middle.topLeft ) || !inset( outer.topRight, middle.topRight ) ||
		 !inset( outer.bottomRight, middle.bottomRight ) ||
		 !inset( outer.bottomLeft, middle.bottomLeft ) )
		return false;
	buildInto( vbo, [&]( PathMesh& mesh ) {
		Contour points;
		roundedContour( points,
						Rectf( pos.x + half, pos.y + half, pos.x + size.getWidth() - half,
							   pos.y + size.getHeight() - half ),
						middle );
		StrokeStyle style;
		style.width = width;
		style.join = LineJoin::Miter;
		PathTessellator::strokePolyline( mesh, points.data(), points.size(), true, style,
										 top.color );
	} );
	return true;
}

}} // namespace EE::UI
