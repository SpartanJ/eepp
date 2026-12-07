#include "utest.h"
#include <algorithm>
#include <cmath>
#include <eepp/graphics/arcdrawable.hpp>
#include <eepp/graphics/circledrawable.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/pathtessellator.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <functional>
#include <limits>
#include <random>
#include <vector>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

/** Rasterizes a mesh the way GL fills triangles: samples at pixel centers, top-left rule for
 * shared edges, alpha interpolated across each triangle and composited with "over". The
 * buffer holds the resulting opacity of a single-colored shape on a transparent target. */
struct CoverageRaster {
	int width;
	int height;
	std::vector<float> alpha;

	CoverageRaster( int w, int h ) : width( w ), height( h ), alpha( w * h, 0.f ) {}

	float at( int x, int y ) const { return alpha[y * width + x]; }

	double total() const {
		double sum = 0;
		for ( float value : alpha )
			sum += value;
		return sum;
	}

	void draw( const PathMesh& mesh ) {
		for ( size_t i = 0; i + 2 < mesh.indices.size(); i += 3 )
			triangle( mesh, mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2] );
	}

	static bool topLeft( const Vector2f& a, const Vector2f& b ) {
		// For counter-clockwise triangles in y-down space: top edges run left, left edges up.
		return ( a.y == b.y && b.x < a.x ) || b.y < a.y;
	}

	void triangle( const PathMesh& mesh, Uint32 ia, Uint32 ib, Uint32 ic ) {
		Vector2f a = mesh.positions[ia], b = mesh.positions[ib], c = mesh.positions[ic];
		float aa = mesh.colors[ia].a / 255.f, ab = mesh.colors[ib].a / 255.f,
			  ac = mesh.colors[ic].a / 255.f;
		double area = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x );
		if ( area == 0 )
			return;
		if ( area > 0 ) {
			std::swap( b, c );
			std::swap( ab, ac );
			area = -area;
		}
		const int minX = std::max( 0, (int)std::floor( std::min( { a.x, b.x, c.x } ) ) );
		const int maxX = std::min( width - 1, (int)std::ceil( std::max( { a.x, b.x, c.x } ) ) );
		const int minY = std::max( 0, (int)std::floor( std::min( { a.y, b.y, c.y } ) ) );
		const int maxY = std::min( height - 1, (int)std::ceil( std::max( { a.y, b.y, c.y } ) ) );
		const auto edge = []( const Vector2f& p, const Vector2f& q, double x, double y ) {
			return ( q.x - p.x ) * ( y - p.y ) - ( q.y - p.y ) * ( x - p.x );
		};
		const bool tlA = topLeft( b, c ), tlB = topLeft( c, a ), tlC = topLeft( a, b );
		for ( int y = minY; y <= maxY; ++y ) {
			for ( int x = minX; x <= maxX; ++x ) {
				const double px = x + 0.5, py = y + 0.5;
				const double w0 = edge( b, c, px, py ), w1 = edge( c, a, px, py ),
							 w2 = edge( a, b, px, py );
				const auto inside = []( double w, bool tl ) { return w < 0 || ( w == 0 && tl ); };
				if ( !inside( w0, tlA ) || !inside( w1, tlB ) || !inside( w2, tlC ) )
					continue;
				const float src = static_cast<float>( ( w0 * aa + w1 * ab + w2 * ac ) / area );
				float& dst = alpha[y * width + x];
				dst = src + dst * ( 1.f - src );
			}
		}
	}
};

/** Exact box-filtered coverage of an ideal shape, estimated with 16×16 samples per pixel. */
CoverageRaster idealCoverage( int width, int height,
							  const std::function<bool( double, double )>& inside ) {
	CoverageRaster raster( width, height );
	constexpr int samples = 16;
	for ( int y = 0; y < height; ++y ) {
		for ( int x = 0; x < width; ++x ) {
			int hits = 0;
			for ( int sy = 0; sy < samples; ++sy )
				for ( int sx = 0; sx < samples; ++sx )
					hits += inside( x + ( sx + 0.5 ) / samples, y + ( sy + 0.5 ) / samples );
			raster.alpha[y * width + x] = hits / float( samples * samples );
		}
	}
	return raster;
}

float maxDifference( const CoverageRaster& a, const CoverageRaster& b ) {
	float worst = 0;
	for ( size_t i = 0; i < a.alpha.size(); ++i )
		worst = std::max( worst, std::abs( a.alpha[i] - b.alpha[i] ) );
	return worst;
}

bool validMesh( const PathMesh& mesh, Uint8 maxAlpha = 255 ) {
	if ( mesh.positions.size() != mesh.colors.size() || mesh.indices.size() % 3 != 0 )
		return false;
	for ( const auto& p : mesh.positions )
		if ( !std::isfinite( p.x ) || !std::isfinite( p.y ) )
			return false;
	for ( Uint32 index : mesh.indices )
		if ( index >= mesh.positions.size() )
			return false;
	for ( const auto& color : mesh.colors )
		if ( color.a > maxAlpha )
			return false;
	return true;
}

const Color kOpaque( 255, 255, 255, 255 );

} // namespace

UTEST( PathTessellator, randomPolylinesProduceValidMeshes ) {
	std::mt19937 random( 1234 );
	std::uniform_real_distribution<float> coordinate( -50.f, 50.f );
	PathMesh mesh;
	for ( float width : { 0.25f, 0.5f, 1.f, 2.f, 8.f } ) {
		for ( LineJoin join : { LineJoin::Miter, LineJoin::Bevel, LineJoin::Round } ) {
			for ( LineCap cap : { LineCap::Butt, LineCap::Square, LineCap::Round } ) {
				for ( bool closed : { false, true } ) {
					for ( bool antialias : { false, true } ) {
						std::vector<Vector2f> points( 3 + random() % 30 );
						for ( auto& point : points )
							point = Vector2f( coordinate( random ), coordinate( random ) );
						StrokeStyle style{ width, 4.f, join, cap };
						TessellationOptions options;
						options.antialias = antialias;
						mesh.clear();
						PathTessellator::strokePolyline( mesh, points.data(), points.size(), closed,
														 style, Color( 10, 20, 30, 200 ), options );
						EXPECT_TRUE( validMesh( mesh, 200 ) );
						EXPECT_FALSE( mesh.empty() );
					}
				}
			}
		}
	}
}

UTEST( PathTessellator, closedRunsWithChainedNearRepeats ) {
	// Each neighbour pair is a repeat, but the chain drifts past the repeat distance: the walk
	// over distinct points must still end at the run's last point (it used to step past it and
	// read beyond the array).
	const Vector2f chain[] = { { 10, 10 }, { 20, 0 }, { 0, 0 }, { 0.0009f, 0 }, { -0.0009f, 0 } };
	const Vector2f backToStart[] = { { 0, 0 }, { 20, 0 }, { 10, 10 }, { 0.0009f, 0 }, { 0, 0 } };
	const Vector2f drift[] = { { 10, 10 },	   { 20, 0 },	   { 0, 0 },	  { 0.0008f, 0 },
							   { 0.0016f, 0 }, { 0.0024f, 0 }, { 0.0032f, 0 } };
	const std::pair<const Vector2f*, size_t> runs[] = {
		{ chain, 5 }, { backToStart, 5 }, { drift, 7 } };
	for ( const auto& run : runs ) {
		for ( LineJoin join : { LineJoin::Miter, LineJoin::Bevel, LineJoin::Round } ) {
			StrokeStyle style;
			style.width = 2.f;
			style.join = join;
			PathMesh mesh;
			PathTessellator::strokePolyline( mesh, run.first, run.second, true, style, kOpaque );
			EXPECT_TRUE( validMesh( mesh ) );
			EXPECT_FALSE( mesh.empty() );
		}
		PathMesh fill;
		PathTessellator::fillConvex( fill, run.first, run.second, kOpaque );
		EXPECT_TRUE( validMesh( fill ) );
		EXPECT_FALSE( fill.empty() );
	}
}

UTEST( PathTessellator, degenerateInputs ) {
	PathMesh mesh;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	StrokeStyle style;
	style.width = 3.f;
	// Repeated points only: nothing to draw.
	const Vector2f same[] = { { 5, 5 }, { 5, 5 }, { 5.0000001f, 5 } };
	PathTessellator::strokePolyline( mesh, same, 3, false, style, kOpaque );
	EXPECT_TRUE( mesh.empty() );
	// A 180° reversal, repeats and a gap.
	const Vector2f messy[] = { { 0, 0 },   { 10, 0 },  { 10, 0 }, { 0, 0 },
							   { nan, 0 }, { 20, 20 }, { 30, 20 } };
	for ( LineJoin join : { LineJoin::Miter, LineJoin::Bevel, LineJoin::Round } ) {
		style.join = join;
		mesh.clear();
		PathTessellator::strokePolyline( mesh, messy, 7, false, style, kOpaque );
		EXPECT_TRUE( validMesh( mesh ) );
		EXPECT_FALSE( mesh.empty() );
	}
	// The gap splits the polyline: the same vertices as stroking both runs separately.
	style.join = LineJoin::Miter;
	mesh.clear();
	PathTessellator::strokePolyline( mesh, messy, 7, false, style, kOpaque );
	PathMesh split;
	PathTessellator::strokePolyline( split, messy, 4, false, style, kOpaque );
	PathTessellator::strokePolyline( split, messy + 5, 2, false, style, kOpaque );
	EXPECT_EQ( mesh.positions.size(), split.positions.size() );
	EXPECT_EQ( mesh.indices.size(), split.indices.size() );
	// A closed path with a gap is stroked as open runs; collinear fills are rejected.
	mesh.clear();
	const Vector2f line[] = { { 0, 0 }, { 5, 0 }, { 10, 0 } };
	PathTessellator::fillConvex( mesh, line, 3, kOpaque );
	EXPECT_TRUE( mesh.empty() );
	// Large coordinates stay finite.
	const Vector2f far[] = { { 1e6f, 1e6f }, { 1e6f + 10, 1e6f + 3 }, { 1e6f + 20, 1e6f } };
	PathTessellator::strokePolyline( mesh, far, 3, true, style, kOpaque );
	PathTessellator::fillConvex( mesh, far, 3, kOpaque );
	EXPECT_TRUE( validMesh( mesh ) );
}

UTEST( PathTessellator, convexFillCounts ) {
	// A regular hexagon: no corner below 60°, so no bevel vertices.
	std::vector<Vector2f> hexagon;
	for ( int i = 0; i < 6; ++i ) {
		const float angle = i * 3.14159265f / 3.f;
		hexagon.emplace_back( 50 + 20 * std::cos( angle ), 50 + 20 * std::sin( angle ) );
	}
	PathMesh mesh;
	TessellationOptions hard;
	hard.antialias = false;
	PathTessellator::fillConvex( mesh, hexagon.data(), hexagon.size(), kOpaque, hard );
	EXPECT_EQ( mesh.positions.size(), 6u );
	EXPECT_EQ( mesh.indices.size(), 3u * 4u );
	mesh.clear();
	PathTessellator::fillConvex( mesh, hexagon.data(), hexagon.size(), kOpaque );
	EXPECT_EQ( mesh.positions.size(), 12u );
	EXPECT_EQ( mesh.indices.size(), 3u * 4u + 6u * 6u );
	// Either winding gives the same coverage.
	CoverageRaster forward( 100, 100 ), backward( 100, 100 );
	forward.draw( mesh );
	std::vector<Vector2f> reversed( hexagon.rbegin(), hexagon.rend() );
	mesh.clear();
	PathTessellator::fillConvex( mesh, reversed.data(), reversed.size(), kOpaque );
	backward.draw( mesh );
	EXPECT_LT( maxDifference( forward, backward ), 0.02f );
}

UTEST( PathTessellator, strokeCoverageMatchesIdealLine ) {
	// Horizontal and diagonal strokes at fractional positions: per-pixel coverage close to the
	// box-filtered ideal and total coverage equal to width × length.
	for ( float width : { 0.5f, 1.f, 2.f, 4.5f } ) {
		for ( float offset : { 0.f, 0.25f, 0.5f } ) {
			const Vector2f line[] = { { 8.f, 20.3f + offset }, { 56.f, 20.3f + offset } };
			StrokeStyle style;
			style.width = width;
			PathMesh mesh;
			PathTessellator::strokePolyline( mesh, line, 2, false, style, kOpaque );
			CoverageRaster raster( 64, 40 );
			raster.draw( mesh );
			const double expected = width * 48.0;
			EXPECT_NEAR( raster.total(), expected, expected * 0.03 + 0.5 );
			if ( width >= 1.f ) {
				const float y = 20.3f + offset, half = width * 0.5f;
				const CoverageRaster ideal = idealCoverage( 64, 40, [&]( double px, double py ) {
					return px >= 8 && px <= 56 && py >= y - half && py <= y + half;
				} );
				EXPECT_LT( maxDifference( raster, ideal ), 0.26f );
			}
		}
	}
	const Vector2f diagonal[] = { { 10.f, 10.f }, { 50.3f, 37.7f } };
	StrokeStyle style;
	style.width = 2.f;
	PathMesh mesh;
	PathTessellator::strokePolyline( mesh, diagonal, 2, false, style, kOpaque );
	CoverageRaster raster( 64, 48 );
	raster.draw( mesh );
	const double length = std::hypot( 40.3, 27.7 );
	EXPECT_NEAR( raster.total(), 2.0 * length, 2.0 * length * 0.03 );
}

UTEST( PathTessellator, translucentJoinsHaveNoSeams ) {
	// Overlapping geometry under "over" blending raises alpha above the stroke's own alpha.
	const Color half( 255, 255, 255, 128 );
	const float alpha = 128 / 255.f;
	const Vector2f zigzag[] = { { 10, 40 }, { 30, 12 }, { 50, 40 }, { 70, 14 }, { 90, 40 } };
	for ( LineJoin join : { LineJoin::Miter, LineJoin::Bevel, LineJoin::Round } ) {
		for ( float width : { 0.75f, 3.f, 7.f } ) {
			StrokeStyle style;
			style.width = width;
			style.join = join;
			style.cap = LineCap::Round;
			PathMesh mesh;
			PathTessellator::strokePolyline( mesh, zigzag, 5, false, style, half );
			CoverageRaster raster( 100, 56 );
			raster.draw( mesh );
			float worst = 0;
			for ( float value : raster.alpha )
				worst = std::max( worst, value );
			EXPECT_LE( worst, alpha + 0.01f );
		}
	}
	// Collinear subdivision is invisible: same coverage as one segment.
	const Vector2f straight[] = { { 5, 10.4f }, { 25, 10.4f }, { 45, 10.4f }, { 60, 10.4f } };
	const Vector2f single[] = { { 5, 10.4f }, { 60, 10.4f } };
	StrokeStyle style;
	style.width = 2.5f;
	PathMesh many, one;
	PathTessellator::strokePolyline( many, straight, 4, false, style, half );
	PathTessellator::strokePolyline( one, single, 2, false, style, half );
	CoverageRaster a( 64, 20 ), b( 64, 20 );
	a.draw( many );
	b.draw( one );
	EXPECT_LT( maxDifference( a, b ), 0.01f );
}

namespace {

float distanceToSegment( const Vector2f& p, const Vector2f& a, const Vector2f& b ) {
	const Vector2f ab( b - a );
	const float lengthSq = ab.dot( ab );
	const float t = lengthSq > 0 ? std::clamp( ( p - a ).dot( ab ) / lengthSq, 0.f, 1.f ) : 0.f;
	const Vector2f closest( a + ab * t );
	return std::hypot( p.x - closest.x, p.y - closest.y );
}

/** Checks a translucent shape against its signed distance @p distance (negative inside):
 * pixel centers @p margin inside carry exactly the shape's alpha (no gap, no double blend),
 * pixel centers @p margin outside are empty, and no pixel exceeds the alpha. */
void expectBlendsOnce( utest_state_s& utest_state, int* utest_result, const PathMesh& mesh,
					   int width, int height, float alpha,
					   const std::function<float( const Vector2f& )>& distance, float margin,
					   const char* shape ) {
	CoverageRaster raster( width, height );
	raster.draw( mesh );
	int gaps = 0, overlaps = 0, spills = 0;
	for ( int y = 0; y < height; ++y ) {
		for ( int x = 0; x < width; ++x ) {
			const float value = raster.at( x, y );
			const float d = distance( Vector2f( x + 0.5f, y + 0.5f ) );
			overlaps += value > alpha + 0.01f;
			if ( d <= -margin )
				gaps += std::abs( value - alpha ) > 0.01f;
			else if ( d >= margin )
				spills += value > 0.004f;
		}
	}
	EXPECT_EQ_MSG( overlaps, 0, shape );
	EXPECT_EQ_MSG( gaps, 0, shape );
	EXPECT_EQ_MSG( spills, 0, shape );
}

} // namespace

UTEST( PathTessellator, translucentClosedShapesBlendOnce ) {
	const Color half( 255, 255, 255, 128 );
	const float alpha = 128 / 255.f;
	// Half a pixel of coverage ramp, plus room for curve flattening (0.25 px tolerance).
	const float strokeMargin = 0.55f;
	const float curveMargin = 0.85f;
	for ( float width : { 1.5f, 3.f, 6.5f } ) {
		const float half_width = width * 0.5f;
		// Closed polylines: the closing join at the first point must match every other join.
		const Vector2f square[] = {
			{ 10.3f, 10.6f }, { 50.2f, 10.6f }, { 50.2f, 40.1f }, { 10.3f, 40.1f } };
		const Vector2f triangle[] = { { 12.5f, 45.f }, { 40.25f, 8.5f }, { 55.f, 42.75f } };
		for ( LineJoin join : { LineJoin::Miter, LineJoin::Bevel, LineJoin::Round } ) {
			StrokeStyle style;
			style.width = width;
			style.join = join;
			for ( const auto& polygon :
				  { std::vector<Vector2f>( std::begin( square ), std::end( square ) ),
					std::vector<Vector2f>( std::begin( triangle ), std::end( triangle ) ) } ) {
				PathMesh mesh;
				PathTessellator::strokePolyline( mesh, polygon.data(), polygon.size(), true, style,
												 half );
				// Near corners the covered area depends on the join: a bevel cuts off points
				// within half a width of the vertex. Round joins cover them all, so only they
				// are checked there for gaps; overlaps are checked everywhere.
				expectBlendsOnce(
					utest_state, utest_result, mesh, 64, 56, alpha,
					[&]( const Vector2f& p ) {
						float d = 1e9f;
						for ( size_t i = 0; i < polygon.size(); ++i )
							d = std::min(
								d, distanceToSegment( p, polygon[i],
													  polygon[( i + 1 ) % polygon.size()] ) );
						const float inside = d - half_width;
						for ( const Vector2f& corner : polygon ) {
							const float fromCorner = std::hypot( p.x - corner.x, p.y - corner.y );
							if ( fromCorner < half_width * style.miterLimit + 1.f &&
								 ( inside >= 0 ||
								   ( join != LineJoin::Round && fromCorner > half_width * 0.5f ) ) )
								return 0.f;
						}
						return inside;
					},
					// Round joins are flattened curves: they get the curve margin.
					join == LineJoin::Round ? curveMargin : strokeMargin, "closed polyline" );
			}
		}
		// A densely sampled closed curve: many tiny joins in a row.
		std::vector<Vector2f> curve;
		for ( int i = 0; i < 96; ++i ) {
			const float angle = 2.f * 3.14159265f * i / 96;
			curve.emplace_back( 32.3f + 18.f * std::cos( angle ),
								28.6f + 13.f * std::sin( angle ) );
		}
		StrokeStyle style;
		style.width = width;
		PathMesh curveMesh;
		PathTessellator::strokePolyline( curveMesh, curve.data(), curve.size(), true, style, half );
		expectBlendsOnce(
			utest_state, utest_result, curveMesh, 64, 56, alpha,
			[&]( const Vector2f& p ) {
				float d = 1e9f;
				for ( size_t i = 0; i < curve.size(); ++i )
					d = std::min(
						d, distanceToSegment( p, curve[i], curve[( i + 1 ) % curve.size()] ) );
				return d - half_width;
			},
			strokeMargin, "dense closed curve" );
		// Rings and rounded rectangle outlines.
		const Vector2f center( 32.4f, 28.3f );
		PathMesh ring;
		PathTessellator::strokeCircle( ring, center, 16.f, width, half );
		expectBlendsOnce(
			utest_state, utest_result, ring, 64, 56, alpha,
			[&]( const Vector2f& p ) {
				return std::abs( std::hypot( p.x - center.x, p.y - center.y ) - 16.f ) - half_width;
			},
			curveMargin, "ring" );
		const Rectf box( 8.5f, 9.25f, 55.5f, 47.f );
		const float radius = 9.f;
		const auto roundedDistance = [&]( const Vector2f& p ) {
			// Signed distance to a rounded rectangle.
			const Vector2f c( ( box.Left + box.Right ) * 0.5f, ( box.Top + box.Bottom ) * 0.5f );
			const Vector2f q( std::abs( p.x - c.x ) - ( box.getWidth() * 0.5f - radius ),
							  std::abs( p.y - c.y ) - ( box.getHeight() * 0.5f - radius ) );
			const float outside = std::hypot( std::max( q.x, 0.f ), std::max( q.y, 0.f ) );
			return outside + std::min( std::max( q.x, q.y ), 0.f ) - radius;
		};
		PathMesh outline;
		PathTessellator::strokeRoundedRect( outline, box, radius, width, half );
		expectBlendsOnce(
			utest_state, utest_result, outline, 64, 56, alpha,
			[&]( const Vector2f& p ) { return std::abs( roundedDistance( p ) ) - half_width; },
			curveMargin, "rounded outline" );
		// An open arc with butt caps; outside is not checked near its ends.
		PathMesh arc;
		StrokeStyle arcStyle;
		arcStyle.width = width;
		PathTessellator::strokeArc( arc, center, 15.f, 30.f, 250.f, arcStyle, half );
		expectBlendsOnce(
			utest_state, utest_result, arc, 64, 56, alpha,
			[&]( const Vector2f& p ) {
				float angle = std::atan2( p.y - center.y, p.x - center.x ) * 180.f / 3.14159265f;
				if ( angle < 0 )
					angle += 360.f;
				const float ring =
					std::abs( std::hypot( p.x - center.x, p.y - center.y ) - 15.f ) - half_width;
				if ( angle >= 36.f && angle <= 274.f )
					return ring;
				return ring < 0 ? 0.f : ring;
			},
			curveMargin, "arc" );
	}
	// Fills: interior exactly at alpha, nothing outside.
	PathMesh disc;
	const Vector2f center( 31.7f, 27.2f );
	PathTessellator::fillCircle( disc, center, 19.f, half );
	expectBlendsOnce(
		utest_state, utest_result, disc, 64, 56, alpha,
		[&]( const Vector2f& p ) { return std::hypot( p.x - center.x, p.y - center.y ) - 19.f; },
		curveMargin, "disc" );
	PathMesh rounded;
	const Rectf box( 6.5f, 7.f, 57.f, 49.5f );
	PathTessellator::fillRoundedRect( rounded, box, 11.f, half );
	expectBlendsOnce(
		utest_state, utest_result, rounded, 64, 56, alpha,
		[&]( const Vector2f& p ) {
			const Vector2f c( ( box.Left + box.Right ) * 0.5f, ( box.Top + box.Bottom ) * 0.5f );
			const Vector2f q( std::abs( p.x - c.x ) - ( box.getWidth() * 0.5f - 11.f ),
							  std::abs( p.y - c.y ) - ( box.getHeight() * 0.5f - 11.f ) );
			return std::hypot( std::max( q.x, 0.f ), std::max( q.y, 0.f ) ) +
				   std::min( std::max( q.x, q.y ), 0.f ) - 11.f;
		},
		curveMargin, "rounded fill" );
}

UTEST( PathTessellator, circlesAndRingsKeepTheirArea ) {
	const float pi = 3.14159265f;
	for ( float radius : { 0.3f, 2.f, 4.f, 10.5f } ) {
		PathMesh mesh;
		const Vector2f center( 16.3f, 16.6f );
		PathTessellator::fillCircle( mesh, center, radius, kOpaque );
		EXPECT_TRUE( validMesh( mesh ) );
		CoverageRaster raster( 34, 34 );
		raster.draw( mesh );
		const double area = pi * radius * radius;
		EXPECT_NEAR( raster.total(), area, area * ( radius < 1.f ? 0.15 : 0.04 ) );
		if ( radius >= 2.f ) {
			const CoverageRaster ideal = idealCoverage( 34, 34, [&]( double x, double y ) {
				return std::hypot( x - center.x, y - center.y ) <= radius;
			} );
			EXPECT_LT( maxDifference( raster, ideal ), 0.26f );
		}
	}
	// The radio button ring: 6 px radius, 1 px stroke.
	PathMesh ring;
	PathTessellator::strokeCircle( ring, { 12, 12 }, 6.f, 1.f, kOpaque );
	CoverageRaster raster( 24, 24 );
	raster.draw( ring );
	EXPECT_NEAR( raster.total(), 2 * pi * 6.0, 2 * pi * 6.0 * 0.04 );
	EXPECT_LT( raster.at( 12, 12 ), 0.01f );
}

UTEST( PathTessellator, roundedRectanglesAndArcs ) {
	PathMesh mesh;
	PathTessellator::fillRoundedRect( mesh, Rectf( 4.5f, 4.5f, 60.5f, 30.5f ), 8.f, kOpaque );
	EXPECT_TRUE( validMesh( mesh ) );
	CoverageRaster raster( 66, 36 );
	raster.draw( mesh );
	const double area = 56.0 * 26.0 - ( 4.0 - 3.14159265 ) * 64.0;
	EXPECT_NEAR( raster.total(), area, area * 0.02 );
	// Fully round ends (radius = half height) and a zero radius are both valid.
	mesh.clear();
	PathTessellator::fillRoundedRect( mesh, Rectf( 0, 0, 40, 10 ), 50.f, kOpaque );
	PathTessellator::strokeRoundedRect( mesh, Rectf( 0, 0, 40, 10 ), 0.f, 1.f, kOpaque );
	StrokeStyle style;
	style.width = 2.f;
	style.cap = LineCap::Round;
	PathTessellator::strokeArc( mesh, { 20, 20 }, 10.f, -90.f, 270.f, style, kOpaque );
	EXPECT_TRUE( validMesh( mesh ) );
}

UTEST( PathTessellator, reusedMeshDoesNotReallocate ) {
	std::vector<Vector2f> points;
	for ( int i = 0; i < 256; ++i )
		points.emplace_back( i * 2.f, 20.f + 15.f * std::sin( i * 0.2f ) );
	StrokeStyle style;
	style.width = 1.5f;
	PathMesh mesh;
	PathTessellator::strokePolyline( mesh, points.data(), points.size(), false, style, kOpaque );
	const auto* positions = mesh.positions.data();
	const auto* indices = mesh.indices.data();
	const size_t vertexCount = mesh.positions.size();
	for ( int frame = 0; frame < 3; ++frame ) {
		mesh.clear();
		PathTessellator::strokePolyline( mesh, points.data(), points.size(), false, style,
										 kOpaque );
		EXPECT_EQ( mesh.positions.size(), vertexCount );
		EXPECT_EQ( positions, mesh.positions.data() );
		EXPECT_EQ( indices, mesh.indices.data() );
	}
}

UTEST( PathTessellator, circleSegmentsFollowTolerance ) {
	EXPECT_EQ( PathTessellator::circleSegments( 0.f, 0.25f ), 8u );
	EXPECT_EQ( PathTessellator::circleSegments( 1e9f, 0.25f ), 512u );
	Uint32 previous = 0;
	for ( float radius : { 1.f, 4.f, 16.f, 64.f, 256.f } ) {
		const Uint32 segments = PathTessellator::circleSegments( radius, 0.25f );
		EXPECT_GE( segments, previous );
		previous = segments;
		const double sagitta = radius * ( 1.0 - std::cos( 3.14159265358979 / segments ) );
		EXPECT_TRUE( segments == 8u || sagitta <= 0.2501 );
	}
}

UTEST( PathTessellator, circleDrawablesAreGeometryAntialiased ) {
	UIApplication app(
		WindowSettings{ 64, 64, "Circle Drawable Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	CircleDrawable circle;
	circle.setColor( Color::White );
	// Counts the pixels of one column through the shape that are partially and fully covered.
	const auto measure = [&]( ArcDrawable& shape ) {
		app.getWindow()->setClearColor( Color::Black );
		app.getWindow()->clear();
		shape.draw( Vector2f( 32.3f, 32.3f ), Sizef( 41.f, 41.f ) );
		GlobalBatchRenderer::instance()->draw();
		Image image = app.getWindow()->getFrontBufferImage();
		int partial = 0;
		int full = 0;
		for ( unsigned y = 0; y < 64 && y < image.getHeight(); ++y ) {
			const Uint8 value = image.getPixel( 40, y ).r;
			partial += value > 20 && value < 235;
			full += value >= 235;
		}
		return std::make_pair( partial, full );
	};
	const auto render = [&]( bool smooth, PrimitiveFillMode mode, Float lineWidth ) {
		circle.setSmooth( smooth );
		circle.setFillMode( mode );
		circle.setLineWidth( lineWidth );
		return measure( circle );
	};
	// Antialiased by default; the smooth flag no longer changes full circles.
	const auto fill = render( false, DRAW_FILL, 1.f );
	const auto smoothFill = render( true, DRAW_FILL, 1.f );
	EXPECT_GE( fill.first, 2 );
	EXPECT_EQ( smoothFill.first, fill.first );
	EXPECT_EQ( smoothFill.second, fill.second );
	// A wider ring must rebuild the tessellated vertices: line width is baked into them.
	const auto thinRing = render( false, DRAW_LINE, 1.f );
	const auto thickRing = render( false, DRAW_LINE, 6.f );
	EXPECT_GE( thinRing.first, 2 );
	EXPECT_GT( thickRing.second, thinRing.second + 4 );
	// Partial filled pies keep hard edges: their straight sides meet other shapes.
	ArcDrawable pie( 20.f, 64, 90.f, 0.f );
	pie.setColor( Color::White );
	const auto quarter = measure( pie );
	EXPECT_EQ( quarter.first, 0 );
	EXPECT_GT( quarter.second, 4 );
	// Switching back from the pie's hard fan to a tessellated circle rebuilds the buffer.
	pie.setArcAngle( 360.f );
	const auto whole = measure( pie );
	EXPECT_EQ( whole.first, fill.first );
	EXPECT_EQ( whole.second, fill.second );
}

namespace {

struct ExposedArc : ArcDrawable {
	using ArcDrawable::mVertexBuffer;
};

std::vector<Vector2f> arcVertices( ExposedArc& arc, const Vector2f& position ) {
	arc.draw( position, Sizef( 20, 20 ) );
	return arc.mVertexBuffer ? arc.mVertexBuffer->getPositionArray() : std::vector<Vector2f>{};
}

} // namespace

UTEST( PathTessellator, arcDrawableAnglesAndOffsets ) {
	UIApplication app(
		WindowSettings{ 64, 64, "Arc Drawable Test" },
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.f ) );
	// Angles past a full turn wrap, for line arcs and filled pies alike: 450° draws 90°.
	for ( PrimitiveFillMode mode : { DRAW_LINE, DRAW_FILL } ) {
		ExposedArc quarter, wrapped, twoTurns, full;
		for ( ExposedArc* arc : { &quarter, &wrapped, &twoTurns, &full } ) {
			arc->setFillMode( mode );
			arc->setLineWidth( 2 );
			arc->setArcStartAngle( 30 );
		}
		quarter.setArcAngle( 90 );
		wrapped.setArcAngle( 450 );
		twoTurns.setArcAngle( 720 );
		full.setArcAngle( 360 );
		const Vector2f at( 32, 32 );
		const auto quarterVertices = arcVertices( quarter, at );
		EXPECT_FALSE( quarterVertices.empty() );
		EXPECT_TRUE( arcVertices( wrapped, at ) == quarterVertices );
		EXPECT_TRUE( arcVertices( twoTurns, at ).empty() );
		// Exactly one turn stays a full circle (an indexed mesh, so vertex counts differ).
		EXPECT_FALSE( arcVertices( full, at ).empty() );
		EXPECT_TRUE( arcVertices( full, at ) != quarterVertices );
	}
	// An offset is applied once per draw, however often draw() reuses the stored position.
	for ( Float angle : { 90.f, 360.f } ) {
		ExposedArc arc;
		arc.setFillMode( DRAW_FILL );
		arc.setArcAngle( angle );
		arc.setOffset( Vector2f( 10, 0 ) );
		arc.setPosition( Vector2f( 20, 20 ) );
		arc.draw();
		const auto first = arc.mVertexBuffer->getPositionArray();
		for ( int i = 0; i < 3; ++i )
			arc.draw();
		EXPECT_EQ( arc.getPosition().x, 20.f );
		EXPECT_EQ( arc.getPosition().y, 20.f );
		EXPECT_TRUE( arc.mVertexBuffer->getPositionArray() == first );
	}
	GlobalBatchRenderer::instance()->draw();
}
