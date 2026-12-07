#include <eepp/graphics/pathtessellator.hpp>

#include <eepp/core/small_vector.hpp>
#include <eepp/graphics/vertexbuffer.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace EE { namespace Graphics {

void PathMesh::clear() {
	positions.clear();
	colors.clear();
	indices.clear();
}

void PathMesh::swap( VertexBuffer& buffer ) {
	positions.swap( buffer.getPositionArray() );
	colors.swap( buffer.getColorArray() );
	indices.swap( buffer.getIndices() );
}

namespace {

constexpr Float kPi = 3.14159265358979323846f;
//! Points closer than a thousandth of a pixel are repeats.
constexpr Float kRepeatDistanceSq = 1e-6f;
//! Bound on the subdivision of one round join, cap or arc step sequence.
constexpr int kMaxArcSteps = 128;
constexpr Uint32 kNoVertex = std::numeric_limits<Uint32>::max();

bool isFinite( const Vector2f& point ) {
	return std::isfinite( point.x ) && std::isfinite( point.y );
}

//! Left normal of a unit direction (counter-clockwise in mathematical axes).
Vector2f leftNormal( const Vector2f& direction ) {
	return Vector2f( -direction.y, direction.x );
}

Color withCoverage( const Color& color, Float coverage ) {
	return Color( color.r, color.g, color.b,
				  static_cast<Uint8>( std::clamp( color.a * coverage + 0.5f, 0.f, 255.f ) ) );
}

template <typename T> void growFor( std::vector<T>& vector, size_t extra ) {
	// Geometric growth: shapes appended one by one must not reserve exactly each time.
	const size_t needed = vector.size() + extra;
	if ( needed > vector.capacity() )
		vector.reserve( std::max( needed, vector.capacity() * 2 ) );
}

class Emitter {
  public:
	explicit Emitter( PathMesh& mesh ) : mMesh( mesh ) {}

	//! Makes room for an estimate; false when the vertices could not be indexed with 32 bits.
	bool prepare( size_t vertices, size_t indices ) {
		const size_t base = mMesh.positions.size();
		if ( base > std::numeric_limits<Uint32>::max() ||
			 vertices > std::numeric_limits<Uint32>::max() - base )
			return false;
		growFor( mMesh.positions, vertices );
		growFor( mMesh.colors, vertices );
		growFor( mMesh.indices, indices );
		return true;
	}

	Uint32 vertex( const Vector2f& position, const Color& color ) {
		mMesh.positions.push_back( position );
		mMesh.colors.push_back( color );
		return static_cast<Uint32>( mMesh.positions.size() - 1 );
	}

	void triangle( Uint32 a, Uint32 b, Uint32 c ) {
		mMesh.indices.push_back( a );
		mMesh.indices.push_back( b );
		mMesh.indices.push_back( c );
	}

	void quad( Uint32 a, Uint32 b, Uint32 c, Uint32 d ) {
		triangle( a, b, c );
		triangle( a, c, d );
	}

	Uint32 vertexCount() const { return static_cast<Uint32>( mMesh.positions.size() ); }

  private:
	PathMesh& mMesh;
};

/** Offsets of a stroke's vertices across its direction, from the left edge to the right edge.
 * Without antialiasing: the two edges. Wider than the fringe: the two transparent outer edges
 * and the two opaque core edges, each ramp centered on the nominal edge. Up to the fringe: a
 * fringe-wide tent around a center vertex whose alpha keeps the line's total coverage equal
 * to width × alpha. */
struct CrossSection {
	Float offset[4];
	Color color[4];
	//! Color of the vertices placed on the path itself (join pivots and round cap centers).
	Color core;
	Float halfWidth;
	Float reach;
	Float fringeHalf;
	int count;
	//! Index of the vertex on the path itself, or -1.
	int center;
};

CrossSection crossSection( Float width, const Color& color, const TessellationOptions& options ) {
	CrossSection cs{};
	const Float half = width * 0.5f;
	const Color clear = withCoverage( color, 0.f );
	cs.halfWidth = half;
	cs.center = -1;
	if ( !options.antialias || !( options.fringe > 0.f ) ) {
		cs.count = 2;
		cs.offset[0] = half;
		cs.offset[1] = -half;
		cs.color[0] = cs.color[1] = cs.core = color;
		cs.reach = half;
		cs.fringeHalf = 0.f;
		return cs;
	}
	const Float fringe = options.fringe;
	cs.fringeHalf = fringe * 0.5f;
	if ( width > fringe ) {
		const Float inner = half - cs.fringeHalf;
		const Float outer = half + cs.fringeHalf;
		cs.count = 4;
		cs.offset[0] = outer;
		cs.offset[1] = inner;
		cs.offset[2] = -inner;
		cs.offset[3] = -outer;
		cs.color[0] = cs.color[3] = clear;
		cs.color[1] = cs.color[2] = cs.core = color;
		cs.reach = outer;
	} else {
		cs.count = 3;
		cs.center = 1;
		cs.offset[0] = fringe;
		cs.offset[1] = 0.f;
		cs.offset[2] = -fringe;
		cs.core = withCoverage( color, width / fringe );
		cs.color[0] = cs.color[2] = clear;
		cs.color[1] = cs.core;
		cs.reach = fringe;
	}
	return cs;
}

/** Indices of the cross-section vertices on one side, nearest to the path first. */
int sideVertices( const CrossSection& cs, Float side, int ( &out )[2] ) {
	int count = 0;
	if ( side > 0.f ) {
		for ( int k = cs.count / 2 - 1; k >= 0; --k )
			out[count++] = k;
	} else {
		for ( int k = ( cs.count + 1 ) / 2; k < cs.count; ++k )
			out[count++] = k;
	}
	return count;
}

/** Rotation applied repeatedly to subdivide arcs without trigonometry per vertex. */
struct ArcStep {
	Float cosStep;
	Float sinStep;
	//! Cosine of half a step: arcs stop once less than half a step remains.
	Float cosHalfStep;
};

ArcStep arcStepFor( Float radius, Float tolerance ) {
	const Float safeTolerance = std::max( tolerance, 1e-3f );
	Float step = kPi * 0.5f;
	if ( radius > safeTolerance )
		step = 2.f * std::acos( 1.f - safeTolerance / radius );
	step = std::clamp( step, 2.f * kPi / kMaxArcSteps, kPi * 0.5f );
	return { std::cos( step ), std::sin( step ), std::cos( step * 0.5f ) };
}

/** One ring of a fan: the vertices at one distance from the fan's center. */
struct FanRing {
	Float radius;
	Color color;
	Uint32 first;
	Uint32 last;
};

void connectFan( Emitter& emitter, Uint32 pivot, const Uint32* from, const Uint32* to,
				 int ringCount ) {
	emitter.triangle( pivot, from[0], to[0] );
	if ( ringCount > 1 )
		emitter.quad( from[0], from[1], to[1], to[0] );
}

/** Fills the wedge between two existing cross-sections: a triangle fan from @p pivot over the
 * innermost ring, and quads between rings. With @p step the wedge follows a circular arc
 * around @p center from @p from to @p to (unit directions), rotating counter-clockwise in
 * mathematical axes when @p rotation is positive; without it the wedge is a bevel. */
void emitFan( Emitter& emitter, const Vector2f& center, Uint32 pivot, const Vector2f& from,
			  const Vector2f& to, Float rotation, const FanRing* rings, int ringCount,
			  const ArcStep* step ) {
	Uint32 previous[2] = { rings[0].first, ringCount > 1 ? rings[1].first : 0 };
	if ( step ) {
		Vector2f direction( from );
		const Float sinStep = rotation * step->sinStep;
		for ( int i = 0; i < kMaxArcSteps; ++i ) {
			direction = Vector2f( direction.x * step->cosStep - direction.y * sinStep,
								  direction.x * sinStep + direction.y * step->cosStep );
			if ( rotation * direction.cross( to ) <= 0.f ||
				 direction.dot( to ) >= step->cosHalfStep )
				break;
			Uint32 next[2] = { 0, 0 };
			for ( int ring = 0; ring < ringCount; ++ring ) {
				next[ring] =
					emitter.vertex( center + direction * rings[ring].radius, rings[ring].color );
			}
			connectFan( emitter, pivot, previous, next, ringCount );
			previous[0] = next[0];
			previous[1] = next[1];
		}
	}
	const Uint32 last[2] = { rings[0].last, ringCount > 1 ? rings[1].last : 0 };
	connectFan( emitter, pivot, previous, last, ringCount );
}

/** Vertices of a stroke at one path point: the ones the incoming segment ends at and the ones
 * the outgoing segment starts from (the same vertices unless the join splits them). */
struct Station {
	Uint32 in[4];
	Uint32 out[4];
};

void emitSegment( Emitter& emitter, const CrossSection& cs, const Station& from,
				  const Station& to ) {
	for ( int k = 0; k + 1 < cs.count; ++k )
		emitter.quad( from.out[k], from.out[k + 1], to.in[k + 1], to.in[k] );
}

Station joinStation( Emitter& emitter, const CrossSection& cs, const StrokeStyle& style,
					 const ArcStep* roundStep, const Vector2f& point, const Vector2f& dirIn,
					 Float lengthIn, const Vector2f& dirOut, Float lengthOut ) {
	const Vector2f normalIn( leftNormal( dirIn ) );
	const Vector2f normalOut( leftNormal( dirOut ) );
	const Float onePlusCos = 1.f + normalIn.dot( normalOut );
	Station station;
	Vector2f miter;
	bool innerShared = false;
	if ( onePlusCos > 1e-6f ) {
		// Offsetting by o along the miter moves a vertex o·tan(turn/2) along each segment.
		// Each of a segment's two joins may use half of it before inner vertices cross.
		const Float sinTurn = std::abs( normalIn.cross( normalOut ) );
		innerShared = cs.reach * sinTurn <= onePlusCos * 0.5f * std::min( lengthIn, lengthOut );
		miter = ( normalIn + normalOut ) * ( 1.f / onePlusCos );
		// |miter|² = 2 / (1 + cos turn); the limit bounds |miter| (SVG miter ratio).
		const bool nearlyStraight = onePlusCos > 1.99999f;
		const bool miterFits = style.join == LineJoin::Miter &&
							   2.f <= style.miterLimit * style.miterLimit * onePlusCos;
		if ( innerShared && ( nearlyStraight || miterFits ) ) {
			for ( int k = 0; k < cs.count; ++k ) {
				station.in[k] = station.out[k] =
					emitter.vertex( point + miter * cs.offset[k], cs.color[k] );
			}
			return station;
		}
	}
	// The outer side of the turn is the side away from the outgoing direction.
	const Float side = normalIn.dot( dirOut ) > 0.f ? -1.f : 1.f;
	Uint32 pivot = kNoVertex;
	for ( int k = 0; k < cs.count; ++k ) {
		const Float offset = cs.offset[k];
		if ( k == cs.center ) {
			station.in[k] = station.out[k] = pivot = emitter.vertex( point, cs.color[k] );
		} else if ( ( offset > 0.f ) == ( side > 0.f ) || !innerShared ) {
			station.in[k] = emitter.vertex( point + normalIn * offset, cs.color[k] );
			station.out[k] = emitter.vertex( point + normalOut * offset, cs.color[k] );
		} else {
			station.in[k] = station.out[k] = emitter.vertex( point + miter * offset, cs.color[k] );
		}
	}
	int outer[2] = { 0, 0 };
	const int ringCount = sideVertices( cs, side, outer );
	if ( pivot == kNoVertex ) {
		if ( innerShared ) {
			int inner[2] = { 0, 0 };
			sideVertices( cs, -side, inner );
			pivot = station.in[inner[0]];
		} else {
			pivot = emitter.vertex( point, cs.core );
		}
	}
	FanRing rings[2];
	for ( int ring = 0; ring < ringCount; ++ring ) {
		const int k = outer[ring];
		rings[ring] = { std::abs( cs.offset[k] ), cs.color[k], station.in[k], station.out[k] };
	}
	const Vector2f from( normalIn * side );
	const Float rotation = from.cross( dirIn ) > 0.f ? 1.f : -1.f;
	emitFan( emitter, point, pivot, from, normalOut * side, rotation, rings, ringCount,
			 style.join == LineJoin::Round ? roundStep : nullptr );
	return station;
}

/** Cross-section at an open end. @p direction is the path direction of the end segment;
 * @p start says whether the cap faces backwards along it. */
Station capStation( Emitter& emitter, const CrossSection& cs, LineCap cap, const ArcStep* roundStep,
					const Vector2f& point, const Vector2f& direction, Float segmentLength,
					bool start ) {
	const Vector2f normal( leftNormal( direction ) );
	const Vector2f outward( start ? -direction : direction );
	Vector2f base( point );
	if ( cap == LineCap::Square )
		base += outward * cs.halfWidth;
	// Butt and square ends get a ramp along the path, centered on the end.
	const bool ramp = cs.fringeHalf > 0.f && cap != LineCap::Round;
	const Float pullback = ramp ? std::min( cs.fringeHalf, segmentLength * 0.5f ) : 0.f;
	const Vector2f stationCenter( base - outward * pullback );
	Station station;
	for ( int k = 0; k < cs.count; ++k ) {
		station.in[k] = station.out[k] =
			emitter.vertex( stationCenter + normal * cs.offset[k], cs.color[k] );
	}
	if ( ramp ) {
		const Vector2f edgeCenter( base + outward * cs.fringeHalf );
		const Color clear = withCoverage( cs.core, 0.f );
		Uint32 edge[4];
		for ( int k = 0; k < cs.count; ++k )
			edge[k] = emitter.vertex( edgeCenter + normal * cs.offset[k], clear );
		for ( int k = 0; k + 1 < cs.count; ++k )
			emitter.quad( station.in[k], station.in[k + 1], edge[k + 1], edge[k] );
	} else if ( cap == LineCap::Round ) {
		const Uint32 pivot =
			cs.center >= 0 ? station.in[cs.center] : emitter.vertex( point, cs.core );
		int left[2] = { 0, 0 };
		int right[2] = { 0, 0 };
		const int ringCount = sideVertices( cs, 1.f, left );
		sideVertices( cs, -1.f, right );
		FanRing rings[2];
		for ( int ring = 0; ring < ringCount; ++ring ) {
			rings[ring] = { std::abs( cs.offset[left[ring]] ), cs.color[left[ring]],
							station.in[left[ring]], station.in[right[ring]] };
		}
		const Float rotation = normal.cross( outward ) > 0.f ? 1.f : -1.f;
		emitFan( emitter, point, pivot, normal, -normal, rotation, rings, ringCount, roundStep );
	}
	return station;
}

//! Unit direction and length from @p from to @p to; the points must be distinct.
Vector2f directionTo( const Vector2f& from, const Vector2f& to, Float& length ) {
	const Vector2f delta( to - from );
	length = std::sqrt( delta.dot( delta ) );
	return delta * ( 1.f / length );
}

bool isRepeat( const Vector2f& a, const Vector2f& b ) {
	const Vector2f delta( b - a );
	return delta.dot( delta ) <= kRepeatDistanceSq;
}

/** Walks the distinct points of a run, skipping repeats of the point last returned. */
size_t nextDistinct( const Vector2f* points, size_t index, size_t end ) {
	size_t next = index + 1;
	while ( next < end && isRepeat( points[index], points[next] ) )
		++next;
	return next;
}

/** For a closed run: the end of the points before any trailing repeats of the first point
 * (the closing segment is implicit), and the last point nextDistinct() visits from the first.
 * Walking with nextDistinct() itself guarantees the loops waiting for lastDistinct reach it:
 * a chain of near-repeats can skip over points a backwards neighbour scan would pick. */
size_t closedRunEnd( const Vector2f* points, size_t count, size_t& lastDistinct ) {
	size_t end = count;
	while ( end > 1 && isRepeat( points[end - 1], points[0] ) )
		--end;
	for ( ;; ) {
		lastDistinct = 0;
		for ( size_t next = nextDistinct( points, 0, end ); next < end;
			  next = nextDistinct( points, next, end ) )
			lastDistinct = next;
		// The closing segment runs from lastDistinct back to the first point: it must not be
		// degenerate. Drop the trailing cluster when its anchor repeats the first point.
		if ( lastDistinct == 0 || !isRepeat( points[lastDistinct], points[0] ) )
			return end;
		end = lastDistinct;
	}
}

void strokeRun( Emitter& emitter, const CrossSection& cs, const StrokeStyle& style,
				const ArcStep* roundStep, const Vector2f* points, size_t count, bool closed ) {
	if ( count < 2 )
		return;
	size_t end = count;
	size_t lastDistinct = count - 1;
	if ( closed ) {
		end = closedRunEnd( points, count, lastDistinct );
		// Fewer than three distinct points cannot enclose anything: stroke them as open.
		closed = lastDistinct > 0 && nextDistinct( points, 0, end ) < lastDistinct;
		if ( !closed )
			end = count;
	}
	size_t current = nextDistinct( points, 0, end );
	if ( current >= end )
		return;
	Float lengthIn = 0.f;
	Vector2f dirIn( directionTo( points[0], points[current], lengthIn ) );
	Station first;
	Float closingLength = 0.f;
	Vector2f closingDir;
	if ( closed ) {
		closingDir = directionTo( points[lastDistinct], points[0], closingLength );
		first = joinStation( emitter, cs, style, roundStep, points[0], closingDir, closingLength,
							 dirIn, lengthIn );
	} else {
		first = capStation( emitter, cs, style.cap, roundStep, points[0], dirIn, lengthIn, true );
	}
	Station previous( first );
	for ( ;; ) {
		const size_t next = nextDistinct( points, current, end );
		const bool atLast = closed ? current == lastDistinct : next >= end;
		if ( atLast )
			break;
		Float lengthOut = 0.f;
		const Vector2f dirOut( directionTo( points[current], points[next], lengthOut ) );
		const Station station = joinStation( emitter, cs, style, roundStep, points[current], dirIn,
											 lengthIn, dirOut, lengthOut );
		emitSegment( emitter, cs, previous, station );
		previous = station;
		dirIn = dirOut;
		lengthIn = lengthOut;
		current = next;
	}
	if ( closed ) {
		const Station last = joinStation( emitter, cs, style, roundStep, points[current], dirIn,
										  lengthIn, closingDir, closingLength );
		emitSegment( emitter, cs, previous, last );
		emitSegment( emitter, cs, last, first );
	} else {
		const Station last = capStation( emitter, cs, style.cap, roundStep, points[current], dirIn,
										 lengthIn, false );
		emitSegment( emitter, cs, previous, last );
	}
}

/** Generates unit directions around a circle with one rotation per step. */
class CircleWalker {
  public:
	CircleWalker( Float startRadians, Float stepRadians ) :
		mDirection( std::cos( startRadians ), std::sin( startRadians ) ),
		mCos( std::cos( stepRadians ) ),
		mSin( std::sin( stepRadians ) ) {}

	const Vector2f& direction() const { return mDirection; }

	void advance() {
		mDirection = Vector2f( mDirection.x * mCos - mDirection.y * mSin,
							   mDirection.x * mSin + mDirection.y * mCos );
	}

  private:
	Vector2f mDirection;
	Float mCos;
	Float mSin;
};

/** Concentric closed rings around @p center, outermost first, joined by quads; with
 * @p centerColor, a fan from the center vertex fills the innermost ring. */
void emitRings( Emitter& emitter, const Vector2f& center, Uint32 segments, const Float* radii,
				const Color* colors, int ringCount, const Color* centerColor ) {
	const size_t indices = static_cast<size_t>( segments ) *
						   ( static_cast<size_t>( ringCount - 1 ) * 6 + ( centerColor ? 3 : 0 ) );
	if ( !emitter.prepare( static_cast<size_t>( segments ) * ringCount + 1, indices ) )
		return;
	const Uint32 centerIndex = centerColor ? emitter.vertex( center, *centerColor ) : 0;
	const Uint32 base = emitter.vertexCount();
	const Float step = 2.f * kPi / segments;
	// A polygon inscribed in a circle is smaller than it (10% at 8 sides). Scale the vertex
	// radius so each polygon has the circle's area: coverage stays right for small circles.
	const Float areaScale = std::sqrt( step / std::sin( step ) );
	CircleWalker walker( 0.f, step );
	for ( Uint32 i = 0; i < segments; ++i, walker.advance() ) {
		const Vector2f direction( walker.direction() * areaScale );
		for ( int ring = 0; ring < ringCount; ++ring )
			emitter.vertex( center + direction * radii[ring], colors[ring] );
	}
	const Uint32 stride = static_cast<Uint32>( ringCount );
	for ( Uint32 i = 0; i < segments; ++i ) {
		const Uint32 current = base + i * stride;
		const Uint32 next = base + ( ( i + 1 ) % segments ) * stride;
		for ( Uint32 ring = 0; ring + 1 < stride; ++ring )
			emitter.quad( current + ring, current + ring + 1, next + ring + 1, next + ring );
		if ( centerColor )
			emitter.triangle( centerIndex, current + stride - 1, next + stride - 1 );
	}
}

// Inline room for a rounded rectangle or an arc of typical UI size; larger ones spill to the heap.
using ContourPoints = SmallVector<Vector2f, 96>;

void roundedRectContour( ContourPoints& points, const Rectf& rect, Float radius, Float tolerance ) {
	const Float width = rect.getWidth();
	const Float height = rect.getHeight();
	radius = std::clamp( radius, 0.f, std::min( width, height ) * 0.5f );
	if ( !( radius > 0.f ) ) {
		points.push_back( Vector2f( rect.Left, rect.Top ) );
		points.push_back( Vector2f( rect.Right, rect.Top ) );
		points.push_back( Vector2f( rect.Right, rect.Bottom ) );
		points.push_back( Vector2f( rect.Left, rect.Bottom ) );
		return;
	}
	const Uint32 steps =
		std::max<Uint32>( 1, ( PathTessellator::circleSegments( radius, tolerance ) + 3 ) / 4 );
	const Vector2f centers[4] = { Vector2f( rect.Left + radius, rect.Top + radius ),
								  Vector2f( rect.Right - radius, rect.Top + radius ),
								  Vector2f( rect.Right - radius, rect.Bottom - radius ),
								  Vector2f( rect.Left + radius, rect.Bottom - radius ) };
	// Clockwise on screen (y down): each corner sweeps a quarter turn starting at 180°.
	for ( int corner = 0; corner < 4; ++corner ) {
		CircleWalker walker( kPi * ( 1.f + corner * 0.5f ), kPi * 0.5f / steps );
		for ( Uint32 i = 0; i <= steps; ++i, walker.advance() )
			points.push_back( centers[corner] + walker.direction() * radius );
	}
}

} // namespace

void PathTessellator::strokePolyline( PathMesh& mesh, const Vector2f* points, size_t count,
									  bool closed, const StrokeStyle& style, const Color& color,
									  const TessellationOptions& options ) {
	if ( !points || count < 2 || !( style.width > 0.f ) || !std::isfinite( style.width ) ||
		 color.a == 0 )
		return;
	const CrossSection cs = crossSection( style.width, color, options );
	ArcStep roundStep{};
	const ArcStep* round = nullptr;
	if ( style.join == LineJoin::Round || style.cap == LineCap::Round ) {
		roundStep = arcStepFor( cs.reach, options.curveTolerance );
		round = &roundStep;
	}
	// Ordinary joins use one cross-section per point; split joins add one more plus a pivot.
	Emitter emitter( mesh );
	const size_t perPoint = static_cast<size_t>( cs.count ) * 2 + 1;
	if ( count > std::numeric_limits<Uint32>::max() / perPoint ||
		 !emitter.prepare( count * static_cast<size_t>( cs.count ) + 2 * perPoint,
						   count * static_cast<size_t>( cs.count - 1 ) * 6 ) )
		return;
	size_t begin = 0;
	while ( begin < count ) {
		while ( begin < count && !isFinite( points[begin] ) )
			++begin;
		size_t end = begin;
		while ( end < count && isFinite( points[end] ) )
			++end;
		strokeRun( emitter, cs, style, round, points + begin, end - begin,
				   closed && begin == 0 && end == count );
		begin = end;
	}
}

void PathTessellator::fillConvex( PathMesh& mesh, const Vector2f* points, size_t count,
								  const Color& color, const TessellationOptions& options ) {
	if ( !points || count < 3 || color.a == 0 )
		return;
	double twiceArea = 0.0;
	for ( size_t i = 0; i < count; ++i ) {
		if ( !isFinite( points[i] ) )
			return;
		const Vector2f& next = points[i + 1 < count ? i + 1 : 0];
		twiceArea += static_cast<double>( points[i].x ) * next.y -
					 static_cast<double>( next.x ) * points[i].y;
	}
	size_t lastDistinct = 0;
	const size_t end = closedRunEnd( points, count, lastDistinct );
	const size_t second = nextDistinct( points, 0, end );
	if ( std::abs( twiceArea ) < 1e-9 || lastDistinct == 0 || second >= lastDistinct )
		return;
	Emitter emitter( mesh );
	const bool antialias = options.antialias && options.fringe > 0.f;
	if ( !emitter.prepare( count * ( antialias ? 3 : 1 ) + 1, count * ( antialias ? 12 : 3 ) ) )
		return;

	if ( !antialias ) {
		const Uint32 first = emitter.vertex( points[0], color );
		Uint32 previous = emitter.vertex( points[second], color );
		for ( size_t i = nextDistinct( points, second, end ); i < end;
			  i = nextDistinct( points, i, end ) ) {
			const Uint32 current = emitter.vertex( points[i], color );
			emitter.triangle( first, previous, current );
			previous = current;
		}
		return;
	}

	// Outward normals: the interior is to the left of each edge when the area is positive.
	const Float outwardSign = twiceArea > 0.0 ? -1.f : 1.f;
	const Float half = options.fringe * 0.5f;
	const Color clear = withCoverage( color, 0.f );
	const auto outwardNormal = [&]( size_t from, size_t to, Float& length ) {
		return leftNormal( directionTo( points[from], points[to], length ) ) * outwardSign;
	};
	Float closingLength = 0.f;
	const Vector2f closingNormal( outwardNormal( lastDistinct, 0, closingLength ) );

	// A shape whose inradius (2·area / perimeter, exact for regular polygons) is below half the
	// fringe would turn its inset ring inside out: draw a cone of equal total coverage instead.
	double perimeter = closingLength;
	Vector2f centroid( points[0] );
	size_t distinctCount = 1;
	for ( size_t i = 0, next = second; i != lastDistinct;
		  i = next, next = nextDistinct( points, i, end ) ) {
		perimeter += std::sqrt( ( points[next] - points[i] ).dot( points[next] - points[i] ) );
		centroid += points[next];
		++distinctCount;
	}
	const double area = std::abs( twiceArea ) * 0.5;
	if ( area * 2.0 / perimeter <= half ) {
		const double outerArea = area + perimeter * half + kPi * half * half;
		const Float coverage = static_cast<Float>( std::min( 1.0, 3.0 * area / outerArea ) );
		centroid *= 1.f / static_cast<Float>( distinctCount );
		const Uint32 center = emitter.vertex( centroid, withCoverage( color, coverage ) );
		Vector2f normalIn( closingNormal );
		Uint32 firstOuter = kNoVertex;
		Uint32 previous = kNoVertex;
		for ( size_t i = 0;; ) {
			const size_t next = i == lastDistinct ? 0 : nextDistinct( points, i, end );
			Float length = 0.f;
			const Vector2f normalOut( outwardNormal( i, next, length ) );
			Vector2f offset( normalIn + normalOut );
			const Float offsetLength = std::sqrt( offset.dot( offset ) );
			offset = offsetLength > 1e-6f ? offset * ( half / offsetLength ) : normalOut * half;
			const Uint32 outer = emitter.vertex( points[i] + offset, clear );
			if ( previous != kNoVertex )
				emitter.triangle( center, previous, outer );
			else
				firstOuter = outer;
			previous = outer;
			normalIn = normalOut;
			if ( i == lastDistinct )
				break;
			i = next;
		}
		emitter.triangle( center, previous, firstOuter );
		return;
	}

	// Inset (opaque) and outset (transparent) contours from adjacent offset-line
	// intersections; corners sharper than 60° get a beveled outset to bound the spike.
	Uint32 firstInner = kNoVertex, firstOuterIn = kNoVertex;
	Uint32 previousInner = kNoVertex, previousOuterOut = kNoVertex;
	Vector2f normalIn( closingNormal );
	for ( size_t i = 0;; ) {
		const size_t next = i == lastDistinct ? 0 : nextDistinct( points, i, end );
		Float length = 0.f;
		const Vector2f normalOut( outwardNormal( i, next, length ) );
		const Float onePlusCos = std::max( 1.f + normalIn.dot( normalOut ), 1e-6f );
		const Vector2f miter( ( normalIn + normalOut ) * ( 1.f / onePlusCos ) );
		const Uint32 inner = emitter.vertex( points[i] - miter * half, color );
		Uint32 outerIn;
		Uint32 outerOut;
		if ( miter.dot( miter ) <= 4.f ) {
			outerIn = outerOut = emitter.vertex( points[i] + miter * half, clear );
		} else {
			outerIn = emitter.vertex( points[i] + normalIn * half, clear );
			outerOut = emitter.vertex( points[i] + normalOut * half, clear );
			emitter.triangle( inner, outerIn, outerOut );
		}
		if ( previousInner != kNoVertex ) {
			emitter.quad( previousInner, previousOuterOut, outerIn, inner );
			if ( previousInner != firstInner )
				emitter.triangle( firstInner, previousInner, inner );
		} else {
			firstInner = inner;
			firstOuterIn = outerIn;
		}
		previousInner = inner;
		previousOuterOut = outerOut;
		normalIn = normalOut;
		if ( i == lastDistinct )
			break;
		i = next;
	}
	emitter.quad( previousInner, previousOuterOut, firstOuterIn, firstInner );
}

void PathTessellator::fillCircle( PathMesh& mesh, const Vector2f& center, Float radius,
								  const Color& color, const TessellationOptions& options ) {
	if ( !( radius > 0.f ) || !std::isfinite( radius ) || !isFinite( center ) || color.a == 0 )
		return;
	Emitter emitter( mesh );
	if ( !options.antialias || !( options.fringe > 0.f ) ) {
		const Float radii[1] = { radius };
		const Color colors[1] = { color };
		emitRings( emitter, center, circleSegments( radius, options.curveTolerance ), radii, colors,
				   1, &color );
		return;
	}
	const Float half = options.fringe * 0.5f;
	const Float outer = radius + half;
	const Uint32 segments = circleSegments( outer, options.curveTolerance );
	const Color clear = withCoverage( color, 0.f );
	if ( radius > half ) {
		const Float radii[2] = { outer, radius - half };
		const Color colors[2] = { clear, color };
		emitRings( emitter, center, segments, radii, colors, 2, &color );
	} else {
		// A cone over the outer disc with the same total coverage as the circle.
		const Color peak =
			withCoverage( color, std::min( 1.f, 3.f * radius * radius / ( outer * outer ) ) );
		const Float radii[1] = { outer };
		const Color colors[1] = { clear };
		emitRings( emitter, center, segments, radii, colors, 1, &peak );
	}
}

void PathTessellator::strokeCircle( PathMesh& mesh, const Vector2f& center, Float radius,
									Float width, const Color& color,
									const TessellationOptions& options ) {
	if ( !( radius > 0.f ) || !( width > 0.f ) || !std::isfinite( radius ) ||
		 !std::isfinite( width ) || !isFinite( center ) || color.a == 0 )
		return;
	const CrossSection cs = crossSection( width, color, options );
	if ( radius <= cs.halfWidth ) {
		fillCircle( mesh, center, radius + cs.halfWidth, color, options );
		return;
	}
	Float radii[4];
	for ( int k = 0; k < cs.count; ++k )
		radii[k] = std::max( 0.f, radius + cs.offset[k] );
	Emitter emitter( mesh );
	emitRings( emitter, center, circleSegments( radius + cs.reach, options.curveTolerance ), radii,
			   cs.color, cs.count, nullptr );
}

void PathTessellator::strokeArc( PathMesh& mesh, const Vector2f& center, Float radius,
								 Float startAngle, Float sweepAngle, const StrokeStyle& style,
								 const Color& color, const TessellationOptions& options ) {
	if ( !( radius > 0.f ) || !std::isfinite( sweepAngle ) || !std::isfinite( startAngle ) ||
		 sweepAngle == 0.f )
		return;
	if ( std::abs( sweepAngle ) >= 360.f ) {
		strokeCircle( mesh, center, radius, style.width, color, options );
		return;
	}
	const Uint32 fullSegments =
		circleSegments( radius + style.width * 0.5f + options.fringe, options.curveTolerance );
	const Uint32 segments = std::max<Uint32>(
		1, static_cast<Uint32>( std::ceil( fullSegments * std::abs( sweepAngle ) / 360.f ) ) );
	ContourPoints points;
	points.reserve( segments + 1 );
	const Float toRadians = kPi / 180.f;
	CircleWalker walker( startAngle * toRadians, sweepAngle * toRadians / segments );
	for ( Uint32 i = 0; i <= segments; ++i, walker.advance() )
		points.push_back( center + walker.direction() * radius );
	strokePolyline( mesh, points.data(), points.size(), false, style, color, options );
}

void PathTessellator::fillRoundedRect( PathMesh& mesh, const Rectf& rect, Float radius,
									   const Color& color, const TessellationOptions& options ) {
	if ( !( rect.getWidth() > 0.f ) || !( rect.getHeight() > 0.f ) )
		return;
	ContourPoints points;
	roundedRectContour( points, rect, radius, options.curveTolerance );
	fillConvex( mesh, points.data(), points.size(), color, options );
}

void PathTessellator::strokeRoundedRect( PathMesh& mesh, const Rectf& rect, Float radius,
										 Float width, const Color& color,
										 const TessellationOptions& options ) {
	if ( !( rect.getWidth() > 0.f ) || !( rect.getHeight() > 0.f ) )
		return;
	ContourPoints points;
	roundedRectContour( points, rect, radius, options.curveTolerance );
	StrokeStyle style;
	style.width = width;
	strokePolyline( mesh, points.data(), points.size(), true, style, color, options );
}

Uint32 PathTessellator::circleSegments( Float radius, Float tolerance ) {
	constexpr Uint32 minimum = 8;
	constexpr Uint32 maximum = 512;
	const Float safeTolerance = std::max( tolerance, 1e-3f );
	if ( !( radius > safeTolerance ) || !std::isfinite( radius ) )
		return minimum;
	// A chord of a segment spanning 2·a radians sits r·(1 − cos a) inside the circle.
	const Float halfAngle = std::acos( 1.f - safeTolerance / radius );
	const Float segments = std::ceil( kPi / halfAngle );
	return static_cast<Uint32>( std::clamp( segments, Float( minimum ), Float( maximum ) ) );
}

}} // namespace EE::Graphics
