#include "gradientstopplacement.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/math/math.hpp>
#include <eepp/ui/radialgradientdrawable.hpp>

namespace EE { namespace UI {

RadialGradientDrawable* RadialGradientDrawable::New() {
	return eeNew( RadialGradientDrawable, () );
}

RadialGradientDrawable* RadialGradientDrawable::NewRepeating() {
	return eeNew( RadialGradientDrawable, ( Graphics::Drawable::REPEATINGRADIALGRADIENT ) );
}

RadialGradientDrawable::RadialGradientDrawable( Graphics::Drawable::Type drawableType ) :
	Drawable( drawableType ) {}

DrawablePtr RadialGradientDrawable::clone() const {
	auto instance = makeResource<RadialGradientDrawable>( mDrawableType );
	instance->mColorStops = mColorStops;
	instance->mShape = mShape;
	instance->mExtent = mExtent;
	instance->mCenter = mCenter;
	instance->mCenterOffset = mCenterOffset;
	instance->mRadii = mRadii;
	instance->mRadiiOffset = mRadiiOffset;
	instance->mSize = mSize;
	instance->mColor = mColor;
	instance->mPosition = mPosition;
	return instance;
}

Sizef RadialGradientDrawable::getSize() {
	return mSize;
}

Sizef RadialGradientDrawable::getPixelsSize() {
	return mSize;
}

void RadialGradientDrawable::draw() {
	draw( mPosition, mSize );
}

void RadialGradientDrawable::draw( const Vector2f& position ) {
	draw( position, mSize );
}

namespace {

struct GradientVertex {
	Float x, y;
	Float r, g, b, a;
};

GradientVertex lerpVertex( const GradientVertex& p, const GradientVertex& q, Float t ) {
	return { p.x + ( q.x - p.x ) * t, p.y + ( q.y - p.y ) * t, p.r + ( q.r - p.r ) * t,
			 p.g + ( q.g - p.g ) * t, p.b + ( q.b - p.b ) * t, p.a + ( q.a - p.a ) * t };
}

/** Keeps the part of a convex polygon on one side of an axis-aligned line, interpolating the
 * colors of the vertices it adds. */
int clipPolygon( const GradientVertex* in, int count, GradientVertex* out, bool vertical,
				 Float bound, bool keepGreater ) {
	const auto inside = [&]( const GradientVertex& v ) {
		const Float c = vertical ? v.x : v.y;
		return keepGreater ? c >= bound : c <= bound;
	};
	int written = 0;
	for ( int i = 0; i < count; ++i ) {
		const GradientVertex& cur = in[i];
		const GradientVertex& next = in[( i + 1 ) % count];
		const bool curIn = inside( cur );
		const bool nextIn = inside( next );
		if ( curIn )
			out[written++] = cur;
		if ( curIn != nextIn ) {
			const Float c0 = vertical ? cur.x : cur.y;
			const Float c1 = vertical ? next.x : next.y;
			out[written++] = lerpVertex( cur, next, ( bound - c0 ) / ( c1 - c0 ) );
		}
	}
	return written;
}

Color toColor( const GradientVertex& v ) {
	const auto channel = []( Float c ) {
		return static_cast<Uint8>( std::clamp( c + 0.5f, 0.f, 255.f ) );
	};
	return Color( channel( v.r ), channel( v.g ), channel( v.b ), channel( v.a ) );
}

} // namespace

void RadialGradientDrawable::draw( const Vector2f& position, const Sizef& size ) {
	if ( mColorStops.size() < 2 || size.getWidth() <= 0 || size.getHeight() <= 0 )
		return;

	const Float w = size.getWidth();
	const Float h = size.getHeight();
	const Float cx = mCenter.x * w + mCenterOffset.x;
	const Float cy = mCenter.y * h + mCenterOffset.y;

	// The ending shape's radii: its own, or reaching what the extent names. The distances to the
	// nearest or farthest side on each axis, which are to the nearest or farthest corner too,
	// also from a center outside the box.
	Float rx;
	Float ry;
	if ( mExtent == EXPLICIT_RADII ) {
		rx = eemax( 0.f, mRadii.x * w + mRadiiOffset.x );
		ry = mShape == CIRCLE ? rx : eemax( 0.f, mRadii.y * h + mRadiiOffset.y );
	} else {
		const bool closest = mExtent == CLOSEST_SIDE || mExtent == CLOSEST_CORNER;
		const bool side = mExtent == CLOSEST_SIDE || mExtent == FARTHEST_SIDE;
		const Float left = std::abs( cx );
		const Float right = std::abs( w - cx );
		const Float top = std::abs( cy );
		const Float bottom = std::abs( h - cy );
		rx = closest ? eemin( left, right ) : eemax( left, right );
		ry = closest ? eemin( top, bottom ) : eemax( top, bottom );
		if ( mShape == CIRCLE ) {
			if ( side )
				rx = closest ? eemin( rx, ry ) : eemax( rx, ry );
			else
				rx = std::sqrt( rx * rx + ry * ry );
			ry = rx;
		} else if ( !side ) {
			// The ellipse through the corner, with the proportions of the one by side.
			rx *= std::numbers::sqrt2_v<Float>;
			ry *= std::numbers::sqrt2_v<Float>;
		}
	}

	BatchRenderer* sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( BlendMode::Alpha() );
	sBR->quadsBegin();

	const Float left = position.x;
	const Float top = position.y;
	const Float right = position.x + w;
	const Float bottom = position.y + h;
	const auto blended = [this]( const Color& c ) {
		return mColor.a == 255 ? c : Color( c ).blendAlpha( mColor.a );
	};

	// A degenerate ending shape: the box is the last color.
	if ( !( rx > 0.0001f ) || !( ry > 0.0001f ) ) {
		const Color last = blended( mColorStops.back().color );
		sBR->quadsSetColorFree( last, last, last, last );
		sBR->batchQuadFree( left, top, left, bottom, right, bottom, right, top );
		sBR->draw();
		return;
	}

	// The stops along the gradient ray, the horizontal radius.
	const auto stops = GradientStopPlacement::resolveStops( mColorStops, rx );

	// How far along the ray the farthest corner of the box is: everything to it is painted.
	Float cover = 0.f;
	for ( const Vector2f& corner :
		  { Vector2f( 0, 0 ), Vector2f( w, 0 ), Vector2f( 0, h ), Vector2f( w, h ) } ) {
		const Float dx = ( corner.x - cx ) / rx;
		const Float dy = ( corner.y - cy ) / ry;
		cover = eemax( cover, std::sqrt( dx * dx + dy * dy ) );
	}

	const int SEGMENTS = 48;
	const Float angleStep = 2.f * EE_PI / (Float)SEGMENTS;
	// The rings are polygons inside their circles: the outermost reaches the corners only once
	// its edges, and not its vertices, are past them.
	cover /= std::cos( angleStep * 0.5f );
	Float cosVals[SEGMENTS + 1];
	Float sinVals[SEGMENTS + 1];
	for ( int j = 0; j <= SEGMENTS; j++ ) {
		const Float angle = (Float)j * angleStep;
		cosVals[j] = std::cos( angle );
		sinVals[j] = std::sin( angle );
	}

	// One band between two distances along the ray, its color going from c0 to c1: its
	// segments, kept inside the box.
	const auto band = [&]( Float t0, Float t1, const Color& c0, const Color& c1 ) {
		if ( t1 - t0 < 0.00001f )
			return;
		const Color fc0 = blended( c0 );
		const Color fc1 = blended( c1 );
		const auto vertex = [&]( Float t, int j, const Color& c ) {
			return GradientVertex{ position.x + cx + t * rx * cosVals[j],
								   position.y + cy + t * ry * sinVals[j],
								   (Float)c.r,
								   (Float)c.g,
								   (Float)c.b,
								   (Float)c.a };
		};
		for ( int j = 0; j < SEGMENTS; j++ ) {
			GradientVertex quad[4] = { vertex( t0, j, fc0 ), vertex( t1, j, fc1 ),
									   vertex( t1, j + 1, fc1 ), vertex( t0, j + 1, fc0 ) };
			bool inside = true;
			for ( const auto& v : quad )
				inside = inside && v.x >= left && v.x <= right && v.y >= top && v.y <= bottom;
			if ( inside ) {
				sBR->quadsSetColorFree( fc0, fc1, fc1, fc0 );
				sBR->batchQuadFree( quad[0].x, quad[0].y, quad[1].x, quad[1].y, quad[2].x,
									quad[2].y, quad[3].x, quad[3].y );
				continue;
			}
			GradientVertex a[8], b[8];
			int count = clipPolygon( quad, 4, a, true, left, true );
			count = clipPolygon( a, count, b, true, right, false );
			count = clipPolygon( b, count, a, false, top, true );
			count = clipPolygon( a, count, b, false, bottom, false );
			// A fan of triangles, each drawn as a quad with its last vertex twice.
			for ( int k = 1; k + 1 < count; ++k ) {
				const Color v0 = toColor( b[0] );
				const Color v1 = toColor( b[k] );
				const Color v2 = toColor( b[k + 1] );
				sBR->quadsSetColorFree( v0, v1, v2, v2 );
				sBR->batchQuadFree( b[0].x, b[0].y, b[k].x, b[k].y, b[k + 1].x, b[k + 1].y,
									b[k + 1].x, b[k + 1].y );
			}
		}
	};

	const auto colorAt = []( const ColorStop& s0, const ColorStop& s1, Float t ) {
		const Float span = s1.value - s0.value;
		const Float f = span > 0.00001f ? ( t - s0.value ) / span : 0.f;
		const auto mix = [f]( Uint8 c0, Uint8 c1 ) {
			return static_cast<Uint8>( std::clamp( c0 + f * ( c1 - c0 ) + 0.5f, 0.f, 255.f ) );
		};
		return Color( mix( s0.color.r, s1.color.r ), mix( s0.color.g, s1.color.g ),
					  mix( s0.color.b, s1.color.b ), mix( s0.color.a, s1.color.a ) );
	};

	if ( isRepeating() ) {
		const Float firstPos = stops.front().value;
		const Float lastPos = stops.back().value;
		const Float patternLen = lastPos - firstPos;
		// Nothing to repeat, or a pattern finer than a pixel: the color its repeats average to.
		if ( patternLen < 0.0001f || patternLen * rx < 0.5f ) {
			const Color average( GradientStopPlacement::averageStopColor( stops ) );
			band( 0.f, cover, average, average );
			sBR->draw();
			return;
		}
		int rStart = (int)std::floor( -lastPos / patternLen );
		int rEnd = (int)std::ceil( ( cover - firstPos ) / patternLen );
		const bool capped = rEnd - rStart > GradientStopPlacement::MaxRepeats;
		if ( capped )
			rEnd = rStart + GradientStopPlacement::MaxRepeats;
		const Float drawnTo = capped ? eemin( cover, (Float)rEnd * patternLen + lastPos ) : cover;
		for ( int r = rStart; r <= rEnd; r++ ) {
			const Float offset = (Float)r * patternLen;
			for ( size_t i = 0; i + 1 < stops.size(); i++ ) {
				const Float p0 = stops[i].value + offset;
				const Float p1 = stops[i + 1].value + offset;
				const Float t0 = eemax( 0.f, p0 );
				const Float t1 = eemin( drawnTo, p1 );
				if ( t1 <= t0 )
					continue;
				band( t0, t1, colorAt( stops[i], stops[i + 1], t0 - offset ),
					  colorAt( stops[i], stops[i + 1], t1 - offset ) );
			}
		}
		// Past the repeats drawn, the color they average to.
		if ( capped ) {
			const Color average( GradientStopPlacement::averageStopColor( stops ) );
			band( drawnTo, cover, average, average );
		}
	} else {
		// Inside the first stop, its color; between stops, their gradient; beyond the last, its
		// color, to the box's farthest corner.
		band( 0.f, eemin( cover, stops.front().value ), stops.front().color, stops.front().color );
		for ( size_t i = 0; i + 1 < stops.size(); i++ ) {
			const Float t0 = stops[i].value;
			const Float t1 = eemin( cover, stops[i + 1].value );
			if ( t1 <= t0 )
				continue;
			band( t0, t1, stops[i].color, colorAt( stops[i], stops[i + 1], t1 ) );
		}
		band( stops.back().value, cover, stops.back().color, stops.back().color );
	}

	sBR->draw();
}

const std::vector<RadialGradientDrawable::ColorStop>&
RadialGradientDrawable::getColorStops() const {
	return mColorStops;
}

void RadialGradientDrawable::setColorStops( std::vector<ColorStop> stops ) {
	mColorStops = std::move( stops );
}

RadialGradientDrawable::ShapeType RadialGradientDrawable::getShape() const {
	return mShape;
}

void RadialGradientDrawable::setShape( ShapeType shape ) {
	mShape = shape;
}

RadialGradientDrawable::Extent RadialGradientDrawable::getExtent() const {
	return mExtent;
}

void RadialGradientDrawable::setExtent( Extent extent ) {
	mExtent = extent;
}

const Vector2f& RadialGradientDrawable::getCenter() const {
	return mCenter;
}

const Vector2f& RadialGradientDrawable::getCenterOffset() const {
	return mCenterOffset;
}

void RadialGradientDrawable::setCenter( const Vector2f& centerNormalized, const Vector2f& offset ) {
	mCenter = centerNormalized;
	mCenterOffset = offset;
}

const Vector2f& RadialGradientDrawable::getRadii() const {
	return mRadii;
}

const Vector2f& RadialGradientDrawable::getRadiiOffset() const {
	return mRadiiOffset;
}

void RadialGradientDrawable::setRadii( const Vector2f& radiiNormalized, const Vector2f& offset ) {
	mExtent = EXPLICIT_RADII;
	mRadii = radiiNormalized;
	mRadiiOffset = offset;
}

void RadialGradientDrawable::setSize( const Sizef& size ) {
	mSize = size;
}

bool RadialGradientDrawable::isRepeating() const {
	return mDrawableType == Graphics::Drawable::REPEATINGRADIALGRADIENT;
}

}} // namespace EE::UI
