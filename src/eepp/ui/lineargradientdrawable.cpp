#include "gradientstopplacement.hpp"
#include <algorithm>
#include <cmath>

#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/math/math.hpp>
#include <eepp/ui/lineargradientdrawable.hpp>

namespace EE { namespace UI {

LinearGradientDrawable* LinearGradientDrawable::New() {
	return eeNew( LinearGradientDrawable, () );
}

LinearGradientDrawable* LinearGradientDrawable::NewRepeating() {
	return eeNew( LinearGradientDrawable, ( Graphics::Drawable::REPEATINGLINEARGRADIENT ) );
}

LinearGradientDrawable::LinearGradientDrawable( Graphics::Drawable::Type drawableType ) :
	Drawable( drawableType ) {}

DrawablePtr LinearGradientDrawable::clone() const {
	auto instance = makeResource<LinearGradientDrawable>( mDrawableType );
	instance->mColorStops = mColorStops;
	instance->mAngle = mAngle;
	instance->mSize = mSize;
	instance->mColor = mColor;
	instance->mPosition = mPosition;
	return instance;
}

Sizef LinearGradientDrawable::getSize() {
	return mSize;
}

Sizef LinearGradientDrawable::getPixelsSize() {
	return mSize;
}

void LinearGradientDrawable::draw() {
	draw( mPosition, mSize );
}

void LinearGradientDrawable::draw( const Vector2f& position ) {
	draw( position, mSize );
}

namespace {

// A corner of the part of the box one gradient band covers: its position in the box and its
// distance along the gradient line.
struct BandVertex {
	Vector2f pos;
	Float t;
};

using BandPolygon = SmallVector<BandVertex, 8>;

// Clips a convex polygon to the side of the line t = limit that keepAbove names.
void clipBand( const BandPolygon& in, BandPolygon& out, Float limit, bool keepAbove ) {
	out.clear();
	const size_t count = in.size();
	for ( size_t i = 0; i < count; i++ ) {
		const BandVertex& cur = in[i];
		const BandVertex& next = in[( i + 1 ) % count];
		const bool curInside = keepAbove ? cur.t >= limit : cur.t <= limit;
		const bool nextInside = keepAbove ? next.t >= limit : next.t <= limit;
		if ( curInside )
			out.push_back( cur );
		if ( curInside != nextInside ) {
			const Float f = ( limit - cur.t ) / ( next.t - cur.t );
			out.push_back( { cur.pos + ( next.pos - cur.pos ) * f, limit } );
		}
	}
}

Color lerpColor( const Color& a, const Color& b, Float f ) {
	return Color( (Uint8)( (Float)a.r + f * (Float)( b.r - a.r ) ),
				  (Uint8)( (Float)a.g + f * (Float)( b.g - a.g ) ),
				  (Uint8)( (Float)a.b + f * (Float)( b.b - a.b ) ),
				  (Uint8)( (Float)a.a + f * (Float)( b.a - a.a ) ) );
}

} // namespace

void LinearGradientDrawable::draw( const Vector2f& position, const Sizef& size ) {
	if ( mColorStops.size() < 2 || size.getWidth() <= 0 || size.getHeight() <= 0 )
		return;

	Float w = size.getWidth();
	Float h = size.getHeight();

	Float aRad = mAngle * EE_PI / 180.f;
	Float dx = std::sin( aRad );
	Float dy = -std::cos( aRad );

	Float cx = w * 0.5f;
	Float cy = h * 0.5f;

	// CSS: gradient-line endpoints are found by projecting each corner of the box onto the
	// gradient direction. For diagonal angles this gives a corner-to-corner line.
	const auto project = [&]( Float x, Float y ) { return ( x - cx ) * dx + ( y - cy ) * dy; };
	BandPolygon box;
	box.push_back( { { 0, 0 }, project( 0, 0 ) } );
	box.push_back( { { w, 0 }, project( w, 0 ) } );
	box.push_back( { { w, h }, project( w, h ) } );
	box.push_back( { { 0, h }, project( 0, h ) } );
	Float tMin = box[0].t;
	Float tMax = box[0].t;
	for ( const auto& corner : box ) {
		tMin = eemin( tMin, corner.t );
		tMax = eemax( tMax, corner.t );
	}

	if ( std::abs( tMax - tMin ) < 0.0001f )
		return;

	Float txLen = tMax - tMin;

	// Normalize all stops to [0,1] using the gradient-line pixel length
	SmallVector<ColorStop, 4> stops;
	stops.reserve( mColorStops.size() );
	for ( const auto& s : mColorStops ) {
		// One placed when drawn keeps its fraction of the way between its neighbours.
		stops.push_back( ColorStop( s.positioned ? s.getNormalized( txLen ) : s.value, s.color,
									CSS::StyleSheetLength::Percentage ) );
		stops.back().positioned = s.positioned;
	}
	// As CSS orders them: clamped, then the ones left for now placed between their neighbours.
	GradientStopPlacement::orderStops( stops );

	BatchRenderer* sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( BlendMode::Alpha() );
	sBR->quadsBegin();

	// Each band between two stops fills only the part of the box between its two lines across
	// the gradient: a convex polygon, drawn as a fan. Colors vary linearly along the gradient
	// line, so the colors at the polygon's corners interpolate exactly across it.
	BandPolygon above;
	BandPolygon band;
	const auto drawBand = [&]( Float p0, const Color& c0, Float p1, const Color& c1 ) {
		const Float t0 = tMin + p0 * txLen;
		const Float t1 = tMin + p1 * txLen;
		// A hard stop has no width.
		if ( t1 - t0 < 0.0001f )
			return;
		clipBand( box, above, t0, true );
		clipBand( above, band, t1, false );
		if ( band.size() < 3 )
			return;
		const auto colorAt = [&]( Float t ) {
			const Color c = lerpColor( c0, c1, ( t - t0 ) / ( t1 - t0 ) );
			return mColor.a == 255 ? c : Color( c ).blendAlpha( mColor.a );
		};
		// The fan's triangles go two to a quad (v0, v1, v2, v3): convex, as part of the band, and
		// with colors linear across it, so either of its diagonals splits it exactly. A band with
		// four corners, as any between lines parallel to the box's sides, is a single quad.
		const BandVertex& v0 = band[0];
		const Color k0 = colorAt( v0.t );
		size_t i = 1;
		for ( ; i + 2 < band.size(); i += 2 ) {
			const BandVertex& v1 = band[i];
			const BandVertex& v2 = band[i + 1];
			const BandVertex& v3 = band[i + 2];
			sBR->quadsSetColorFree( k0, colorAt( v1.t ), colorAt( v2.t ), colorAt( v3.t ) );
			sBR->batchQuadFree( position.x + v0.pos.x, position.y + v0.pos.y, position.x + v1.pos.x,
								position.y + v1.pos.y, position.x + v2.pos.x, position.y + v2.pos.y,
								position.x + v3.pos.x, position.y + v3.pos.y );
		}
		if ( i + 1 < band.size() ) {
			// One triangle is left: a quad whose last two corners coincide.
			const BandVertex& v1 = band[i];
			const BandVertex& v2 = band[i + 1];
			const Color k2 = colorAt( v2.t );
			sBR->quadsSetColorFree( k0, colorAt( v1.t ), k2, k2 );
			sBR->batchQuadFree( position.x + v0.pos.x, position.y + v0.pos.y, position.x + v1.pos.x,
								position.y + v1.pos.y, position.x + v2.pos.x, position.y + v2.pos.y,
								position.x + v2.pos.x, position.y + v2.pos.y );
		}
	};

	if ( isRepeating() ) {
		Float firstPos = stops.front().value;
		Float lastPos = stops.back().value;
		Float patternLen = lastPos - firstPos;
		// Nothing to repeat, or a pattern finer than a pixel: the color its repeats average to.
		if ( patternLen < 0.0001f || patternLen * txLen < 0.5f ) {
			const Color average( GradientStopPlacement::averageStopColor( stops ) );
			drawBand( 0.f, average, 1.f, average );
			sBR->draw();
			return;
		}

		int rStart = (int)std::floor( ( -firstPos ) / patternLen );
		int rEnd = (int)std::ceil( ( 1.f - lastPos ) / patternLen );
		const bool capped = rEnd - rStart > GradientStopPlacement::MaxRepeats;
		if ( capped )
			rEnd = rStart + GradientStopPlacement::MaxRepeats;

		for ( int r = rStart; r <= rEnd; r++ ) {
			Float repeatOff = (Float)r * patternLen;

			for ( size_t i = 0; i + 1 < stops.size(); i++ ) {
				Float p0 = stops[i].value + repeatOff;
				Float p1 = stops[i + 1].value + repeatOff;

				if ( p1 <= 0.f || p0 >= 1.f )
					continue;

				drawBand( p0, stops[i].color, p1, stops[i + 1].color );
			}
		}
		// Past the repeats drawn, the color they average to.
		if ( capped ) {
			const Color average( GradientStopPlacement::averageStopColor( stops ) );
			drawBand( (Float)rEnd * patternLen + lastPos, average, 1.f, average );
		}
	} else {
		// CSS: first and last color extend to the box boundaries (pad mode)
		if ( stops.front().value > 0.f )
			stops.insert( stops.begin(), ColorStop( 0.f, stops.front().color ) );
		if ( stops.back().value < 1.f )
			stops.push_back( ColorStop( 1.f, stops.back().color ) );

		for ( size_t i = 0; i + 1 < stops.size(); i++ )
			drawBand( stops[i].value, stops[i].color, stops[i + 1].value, stops[i + 1].color );
	}

	sBR->draw();
}

const std::vector<LinearGradientDrawable::ColorStop>&
LinearGradientDrawable::getColorStops() const {
	return mColorStops;
}

void LinearGradientDrawable::setColorStops( std::vector<ColorStop> stops ) {
	mColorStops = std::move( stops );
}

Float LinearGradientDrawable::getAngle() const {
	return mAngle;
}

void LinearGradientDrawable::setAngle( Float angleDegrees ) {
	mAngle = angleDegrees;
}

void LinearGradientDrawable::setSize( const Sizef& size ) {
	mSize = size;
}

bool LinearGradientDrawable::isRepeating() const {
	return mDrawableType == Graphics::Drawable::REPEATINGLINEARGRADIENT;
}

}} // namespace EE::UI
