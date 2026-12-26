#include <algorithm>
#include <cmath>
#include <eepp/core/containers.hpp>
#include <eepp/graphics/batchrenderer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/pathtessellator.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/opengl.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/math/polygon2.hpp>

namespace EE { namespace Graphics {

namespace {

/** Per-thread tessellation scratch: shapes are batched immediately, so one mesh is enough and
 * keeps its capacity between calls. */
PathMesh& scratchMesh() {
	thread_local PathMesh mesh;
	mesh.clear();
	return mesh;
}

/** Appends an antialiased mesh to the global batch as plain triangles: the batch renderer is
 * not indexed, so each triangle carries its three vertices. */
void batchMesh( const PathMesh& mesh, const BlendMode& blendMode ) {
	if ( mesh.indices.empty() )
		return;
	auto sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( blendMode );
	sBR->trianglesBegin();
	for ( size_t i = 0; i + 2 < mesh.indices.size(); i += 3 ) {
		const Uint32 a = mesh.indices[i];
		const Uint32 b = mesh.indices[i + 1];
		const Uint32 c = mesh.indices[i + 2];
		sBR->trianglesSetColorFree( mesh.colors[a], mesh.colors[b], mesh.colors[c] );
		sBR->batchTriangle( mesh.positions[a].x, mesh.positions[a].y, mesh.positions[b].x,
							mesh.positions[b].y, mesh.positions[c].x, mesh.positions[c].y );
	}
}

/** The colors a caller gives to the corners of a triangle or quad, interpolated as the GPU
 * would: barycentrically over the triangle, or over the quad's triangles (0, 1, 2) and
 * (0, 2, 3). Points outside take the nearest edge's colors (coverage ramps reach half a pixel
 * past the shape). */
struct CornerColors {
	Vector2f points[4];
	Color colors[4];
	int count{ 3 };

	bool uniform() const {
		for ( int i = 1; i < count; ++i ) {
			if ( colors[i] != colors[0] )
				return false;
		}
		return true;
	}

	Color at( const Vector2f& point ) const {
		Float best[3] = { 1.f, 0.f, 0.f };
		int bestTriangle = 0;
		Float bestMin = -1e30f;
		for ( int triangle = 0; triangle < ( count == 4 ? 2 : 1 ); ++triangle ) {
			const Vector2f& a = points[0];
			const Vector2f& b = points[triangle + 1];
			const Vector2f& c = points[triangle + 2];
			const Float area = ( b - a ).cross( c - a );
			if ( std::abs( area ) < 1e-12f )
				continue;
			const Float wb = ( point - a ).cross( c - a ) / area;
			const Float wc = ( b - a ).cross( point - a ) / area;
			const Float weights[3] = { 1.f - wb - wc, wb, wc };
			const Float minimum = std::min( { weights[0], weights[1], weights[2] } );
			if ( minimum > bestMin ) {
				bestMin = minimum;
				bestTriangle = triangle;
				std::copy( weights, weights + 3, best );
			}
		}
		Float total = 0.f;
		for ( Float& weight : best ) {
			weight = std::max( weight, 0.f );
			total += weight;
		}
		const Color* triangleColors[3] = { &colors[0], &colors[bestTriangle + 1],
										   &colors[bestTriangle + 2] };
		Float rgba[4] = { 0, 0, 0, 0 };
		for ( int i = 0; i < 3; ++i ) {
			const Float weight = total > 0.f ? best[i] / total : ( i == 0 ? 1.f : 0.f );
			rgba[0] += weight * triangleColors[i]->r;
			rgba[1] += weight * triangleColors[i]->g;
			rgba[2] += weight * triangleColors[i]->b;
			rgba[3] += weight * triangleColors[i]->a;
		}
		return Color( static_cast<Uint8>( rgba[0] + 0.5f ), static_cast<Uint8>( rgba[1] + 0.5f ),
					  static_cast<Uint8>( rgba[2] + 0.5f ), static_cast<Uint8>( rgba[3] + 0.5f ) );
	}
};

/** Tessellates with @p tessellate (passed the color to build with) and applies @p corners: a
 * uniform color goes straight to the tessellator; otherwise the mesh is built opaque white, so
 * each vertex alpha holds its coverage, and every vertex takes the interpolated color scaled by
 * that coverage. */
template <typename Tessellate>
void tessellateColored( PathMesh& mesh, const CornerColors& corners, Tessellate&& tessellate ) {
	if ( corners.uniform() ) {
		tessellate( corners.colors[0] );
		return;
	}
	tessellate( Color::White );
	for ( size_t i = 0; i < mesh.positions.size(); ++i ) {
		Color color = corners.at( mesh.positions[i] );
		color.a = static_cast<Uint8>( color.a * mesh.colors[i].a / 255 );
		mesh.colors[i] = color;
	}
}

/** Strokes the closed outline through @p points, the way GL line loops join (miter, butt). */
void strokeOutline( PathMesh& mesh, const Vector2f* points, size_t count, Float width,
					const CornerColors& corners ) {
	StrokeStyle style;
	style.width = width;
	style.join = LineJoin::Miter;
	style.cap = LineCap::Butt;
	tessellateColored( mesh, corners, [&]( const Color& color ) {
		PathTessellator::strokePolyline( mesh, points, count, true, style, color );
	} );
}

void fillPolygon( PathMesh& mesh, const Vector2f* points, size_t count,
				  const CornerColors& corners ) {
	tessellateColored( mesh, corners, [&]( const Color& color ) {
		PathTessellator::fillConvex( mesh, points, count, color );
	} );
}

/** Whether every edge of the closed outline is horizontal or vertical: GL lines draw those
 * crisp on whole pixels, where a centered coverage ramp would spread over two pixel rows. */
bool axisAlignedOutline( const Vector2f* points, size_t count ) {
	for ( size_t i = 0; i < count; ++i ) {
		const Vector2f& a = points[i];
		const Vector2f& b = points[( i + 1 ) % count];
		if ( a.x != b.x && a.y != b.y )
			return false;
	}
	return true;
}

bool rightAngle( Float angle ) {
	return std::fmod( angle, 90.f ) == 0.f;
}

/** The corners of a rectangle scaled about its center and rotated by @p angle degrees, as
 * BatchRenderer::batchQuadEx places them: top-left, bottom-left, bottom-right, top-right. */
void transformedCorners( const Rectf& rect, Float angle, const Vector2f& scale,
						 Vector2f corners[4] ) {
	const Vector2f center( ( rect.Left + rect.Right ) * 0.5f, ( rect.Top + rect.Bottom ) * 0.5f );
	const Vector2f half( rect.getWidth() * 0.5f * scale.x, rect.getHeight() * 0.5f * scale.y );
	const Vector2f offsets[4] = {
		{ -half.x, -half.y }, { -half.x, half.y }, { half.x, half.y }, { half.x, -half.y } };
	const Float cosine = Math::cosAng( angle );
	const Float sine = Math::sinAng( angle );
	for ( int i = 0; i < 4; ++i ) {
		corners[i] = Vector2f( center.x + offsets[i].x * cosine - offsets[i].y * sine,
							   center.y + offsets[i].x * sine + offsets[i].y * cosine );
	}
}

} // namespace

Primitives::Primitives() :
	mFillMode( DRAW_FILL ), mBlendMode( BlendMode::Alpha() ), mLineWidth( 1.f ) {}

Primitives::~Primitives() {}

void Primitives::drawPoint( const Vector2f& p, const Float& pointSize ) {
	auto sBR = GlobalBatchRenderer::instance();
	sBR->setPointSize( pointSize );

	sBR->setTexture( NULL );
	sBR->pointsBegin();
	sBR->pointSetColor( mColor );

	sBR->batchPoint( p.x, p.y );

	drawBatch();
}

void Primitives::drawLine( const Line2f& line ) {
	// Diagonal lines are antialiased strokes; horizontal and vertical ones keep GL lines, which
	// stay one crisp pixel wide on whole-pixel coordinates.
	if ( line.V[0].x != line.V[1].x && line.V[0].y != line.V[1].y ) {
		StrokeStyle style;
		style.width = mLineWidth;
		style.cap = LineCap::Butt;
		PathMesh& mesh = scratchMesh();
		PathTessellator::strokePolyline( mesh, line.V, 2, false, style, mColor );
		batchMesh( mesh, mBlendMode );
		drawBatch();
		return;
	}

	auto sBR = GlobalBatchRenderer::instance();
	sBR->setLineWidth( mLineWidth );

	sBR->setTexture( NULL );
	sBR->linesBegin();
	sBR->linesSetColor( mColor );

	sBR->batchLine( line.V[0].x, line.V[0].y, line.V[1].x, line.V[1].y );

	drawBatch();
}

void Primitives::drawTriangle( const Triangle2f& t, const Color& Color1, const Color& Color2,
							   const Color& Color3 ) {
	const bool outline = mFillMode == DRAW_LINE;
	if ( outline ? !axisAlignedOutline( t.V, 3 ) : mFillAntialiasing ) {
		CornerColors corners;
		std::copy( t.V, t.V + 3, corners.points );
		corners.colors[0] = Color1;
		corners.colors[1] = Color2;
		corners.colors[2] = Color3;
		PathMesh& mesh = scratchMesh();
		if ( outline )
			strokeOutline( mesh, t.V, 3, mLineWidth, corners );
		else
			fillPolygon( mesh, t.V, 3, corners );
		batchMesh( mesh, mBlendMode );
		drawBatch();
		return;
	}

	auto sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( mBlendMode );

	switch ( mFillMode ) {
		case DRAW_LINE: {
			sBR->setLineWidth( mLineWidth );

			sBR->lineLoopBegin();

			sBR->lineLoopSetColorFree( Color1, Color2 );
			sBR->batchLineLoop( t.V[0].x, t.V[0].y, t.V[1].x, t.V[1].y );
			sBR->lineLoopSetColorFree( Color2, Color3 );
			sBR->batchLineLoop( t.V[1].x, t.V[1].y, t.V[2].x, t.V[2].y );
			break;
		}
		default:
		case DRAW_FILL: {
			sBR->trianglesBegin();

			sBR->trianglesSetColorFree( Color1, Color2, Color3 );
			sBR->batchTriangle( t.V[0].x, t.V[0].y, t.V[1].x, t.V[1].y, t.V[2].x, t.V[2].y );

			break;
		}
	}

	drawBatch();
}

void Primitives::drawTriangle( const Triangle2f& t ) {
	drawTriangle( t, mColor, mColor, mColor );
}

void Primitives::drawCircle( const Vector2f& p, const Float& radius, Uint32 ) {
	// Antialiased geometry; the segment count follows the radius (see
	// PathTessellator::circleSegments), so the legacy segment argument is not needed.
	PathMesh& mesh = scratchMesh();
	if ( mFillMode == DRAW_FILL )
		PathTessellator::fillCircle( mesh, p, radius, mColor );
	else
		PathTessellator::strokeCircle( mesh, p, radius, mLineWidth, mColor );
	batchMesh( mesh, mBlendMode );
	drawBatch();
}

void Primitives::drawArc( const Vector2f& p, const Float& radius, Uint32 segmentsCount,
						  const Float& arcAngle, const Float& arcStartAngle ) {
	if ( segmentsCount < 6 )
		segmentsCount = 6;
	segmentsCount = segmentsCount > 360 ? 360 : segmentsCount;

	Float angleShift = 360 / static_cast<Float>( segmentsCount );
	Float arcAngleA = arcAngle > 360 ? arcAngle - 360 * std::floor( arcAngle / 360 ) : arcAngle;
	// Angles past a full turn wrap (450° draws 90°, 720° nothing), as they always have.
	if ( std::abs( arcAngleA ) >= 360.f ) {
		drawCircle( p, radius );
		return;
	}
	if ( mFillMode == DRAW_LINE ) {
		// Line arcs are antialiased strokes of the line width. Partial filled pies keep hard
		// edges: their straight edges usually meet other shapes, where a coverage ramp would
		// leave a seam.
		StrokeStyle style;
		style.width = mLineWidth;
		PathMesh& mesh = scratchMesh();
		PathTessellator::strokeArc( mesh, p, radius, arcStartAngle, arcAngleA, style, mColor );
		batchMesh( mesh, mBlendMode );
		drawBatch();
		return;
	}
	auto sBR = GlobalBatchRenderer::instance();

	sBR->setTexture( NULL );

	switch ( mFillMode ) {
		case DRAW_LINE: {
			sBR->setLineWidth( mLineWidth );

			segmentsCount = Uint32( (Float)segmentsCount * (Float)eeabs( arcAngleA ) / 360 );
			Float startAngle = Math::radians( arcStartAngle );
			Float theta = Math::radians( arcAngleA ) / Float( segmentsCount - 1 );
			Float tangentialFactor = eetan( theta );
			Float radialFactor = eecos( theta );
			Float x = radius * eecos( startAngle );
			Float y = radius * eesin( startAngle );

			sBR->lineStripBegin();
			sBR->lineStripSetColor( mColor );

			for ( Uint32 ii = 0; ii < segmentsCount; ii++ ) {
				sBR->batchLineStrip( x + p.x, y + p.y );

				Float tx = -y;
				Float ty = x;

				x += tx * tangentialFactor;
				y += ty * tangentialFactor;

				x *= radialFactor;
				y *= radialFactor;
			}

			break;
		}
		case DRAW_FILL: {
			sBR->triangleFanBegin();
			sBR->triangleFanSetColor( mColor );

			for ( Float i = 0; i < arcAngleA; i += angleShift ) {
				Float startAngle = arcStartAngle + i;

				sBR->batchTriangleFan( p.x, p.y, p.x + radius * Math::sinAng( startAngle ),
									   p.y + radius * Math::cosAng( startAngle ),
									   p.x + radius * Math::sinAng( startAngle + angleShift ),
									   p.y + radius * Math::cosAng( startAngle + angleShift ) );
			}

			break;
		}
	}

	drawBatch();
}

void Primitives::drawRectangle( const Rectf& R, const Color& TopLeft, const Color& BottomLeft,
								const Color& BottomRight, const Color& TopRight, const Float& Angle,
								const Vector2f& Scale ) {
	// Rotated rectangles are antialiased, filled or outlined; at right angles they stay
	// pixel-aligned and keep the hard-edged quads and GL lines.
	if ( !rightAngle( Angle ) ) {
		CornerColors corners;
		corners.count = 4;
		transformedCorners( R, Angle, Scale, corners.points );
		corners.colors[0] = TopLeft;
		corners.colors[1] = BottomLeft;
		corners.colors[2] = BottomRight;
		corners.colors[3] = TopRight;
		PathMesh& mesh = scratchMesh();
		if ( mFillMode == DRAW_LINE )
			strokeOutline( mesh, corners.points, 4, mLineWidth, corners );
		else
			fillPolygon( mesh, corners.points, 4, corners );
		batchMesh( mesh, mBlendMode );
		drawBatch();
		return;
	}

	auto sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( mBlendMode );

	switch ( mFillMode ) {
		case DRAW_FILL: {
			sBR->quadsBegin();
			sBR->quadsSetColorFree( TopLeft, BottomLeft, BottomRight, TopRight );
			sBR->batchQuadEx( R.Left, R.Top, R.getWidth(), R.getHeight(), Angle, Scale );
			break;
		}
		case DRAW_LINE: {
			sBR->setLineWidth( mLineWidth );

			sBR->lineLoopBegin();
			sBR->lineLoopSetColorFree( TopLeft, BottomLeft );

			if ( Scale != 1.0f || Angle != 0.0f ) {
				Quad2f Q( R );
				Sizef size = const_cast<Rectf*>( &R )->getSize();

				Q.scale( Scale );
				Q.rotate( Angle, Vector2f( R.Left + size.getWidth() * 0.5f,
										   R.Top + size.getHeight() * 0.5f ) );

				sBR->batchLineLoop( Q[0].x, Q[0].y, Q[1].x, Q[1].y );
				sBR->lineLoopSetColorFree( BottomRight, TopRight );
				sBR->batchLineLoop( Q[2].x, Q[2].y, Q[3].x, Q[3].y );
			} else {
				sBR->batchLineLoop( R.Left, R.Top, R.Left, R.Bottom );
				sBR->lineLoopSetColorFree( BottomRight, TopRight );
				sBR->batchLineLoop( R.Right, R.Bottom, R.Right, R.Top );
			}

			break;
		}
	}

	drawBatch();
}

void Primitives::drawRectangle( const Rectf& R, const Float& Angle, const Vector2f& Scale ) {
	drawRectangle( R, mColor, mColor, mColor, mColor, Angle, Scale );
}

void Primitives::drawRectangle( const Rectf& R ) {
	auto sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( mBlendMode );

	switch ( mFillMode ) {
		case DRAW_FILL: {
			sBR->quadsBegin();
			sBR->quadsSetColor( mColor );
			sBR->batchQuad( R.Left, R.Top, R.getWidth(), R.getHeight() );
			break;
		}
		case DRAW_LINE: {
			sBR->setLineWidth( mLineWidth );
			sBR->lineLoopBegin();
			sBR->lineLoopSetColor( mColor );
			sBR->batchLineLoop( R.Left, R.Top, R.Left, R.Bottom );
			sBR->batchLineLoop( R.Right, R.Bottom, R.Right, R.Top );
			break;
		}
	}

	drawBatch();
}

void Primitives::drawRoundedRectangle( const Rectf& R, const Color& TopLeft,
									   const Color& BottomLeft, const Color& BottomRight,
									   const Color& TopRight, const Float& Angle,
									   const Vector2f& Scale, const unsigned int& Corners ) {
	Sizef size = const_cast<Rectf*>( &R )->getSize();
	Float xscalediff = size.getWidth() * Scale.x - size.getWidth();
	Float yscalediff = size.getHeight() * Scale.y - size.getHeight();
	Vector2f Center( R.Left + size.getWidth() * 0.5f + xscalediff,
					 R.Top + size.getHeight() * 0.5f + yscalediff );

	// Antialiased geometry. Rotation keeps the coverage valid, so the mesh is built upright and
	// its points rotated. Corners is the corner radius in pixels. The same box the legacy
	// polygon used.
	const Rectf rect( R.Left - xscalediff, R.Top - yscalediff, R.Left + size.getWidth(),
					  R.Top + size.getHeight() );
	// Per-corner colors blend across the box, as the GPU blends a gradient quad.
	CornerColors corners;
	corners.count = 4;
	corners.points[0] = { rect.Left, rect.Top };
	corners.points[1] = { rect.Left, rect.Bottom };
	corners.points[2] = { rect.Right, rect.Bottom };
	corners.points[3] = { rect.Right, rect.Top };
	corners.colors[0] = TopLeft;
	corners.colors[1] = BottomLeft;
	corners.colors[2] = BottomRight;
	corners.colors[3] = TopRight;
	PathMesh& mesh = scratchMesh();
	tessellateColored( mesh, corners, [&]( const Color& color ) {
		if ( mFillMode == DRAW_FILL )
			PathTessellator::fillRoundedRect( mesh, rect, Corners, color );
		else
			PathTessellator::strokeRoundedRect( mesh, rect, Corners, mLineWidth, color );
	} );
	if ( Angle != 0.f ) {
		for ( auto& point : mesh.positions )
			point.rotate( Angle, Center );
	}
	batchMesh( mesh, mBlendMode );
	drawBatch();
}

void Primitives::drawRoundedRectangle( const Rectf& R, const Float& Angle, const Vector2f& Scale,
									   const unsigned int& Corners ) {
	drawRoundedRectangle( R, mColor, mColor, mColor, mColor, Angle, Scale, Corners );
}

void Primitives::drawQuad( const Quad2f& q, const Color& Color1, const Color& Color2,
						   const Color& Color3, const Color& Color4, const Float& OffsetX,
						   const Float& OffsetY ) {
	CornerColors corners;
	corners.count = 4;
	for ( int i = 0; i < 4; ++i )
		corners.points[i] = Vector2f( OffsetX + q[i].x, OffsetY + q[i].y );
	const bool outline = mFillMode == DRAW_LINE;
	if ( outline ? !axisAlignedOutline( corners.points, 4 ) : mFillAntialiasing ) {
		corners.colors[0] = Color1;
		corners.colors[1] = Color2;
		corners.colors[2] = Color3;
		corners.colors[3] = Color4;
		PathMesh& mesh = scratchMesh();
		if ( outline )
			strokeOutline( mesh, corners.points, 4, mLineWidth, corners );
		else
			fillPolygon( mesh, corners.points, 4, corners );
		batchMesh( mesh, mBlendMode );
		drawBatch();
		return;
	}

	auto sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( mBlendMode );

	switch ( mFillMode ) {
		case DRAW_LINE: {
			sBR->setLineWidth( mLineWidth );

			sBR->lineLoopBegin();
			sBR->lineLoopSetColorFree( Color1, Color2 );
			sBR->batchLineLoop( OffsetX + q[0].x, OffsetY + q[0].y, OffsetX + q[1].x,
								OffsetY + q[1].y );
			sBR->lineLoopSetColorFree( Color2, Color3 );
			sBR->batchLineLoop( OffsetX + q[2].x, OffsetY + q[2].y, OffsetX + q[3].x,
								OffsetY + q[3].y );
			break;
		}
		case DRAW_FILL: {
			sBR->quadsBegin();
			sBR->quadsSetColorFree( Color1, Color2, Color3, Color4 );
			sBR->batchQuadFree( OffsetX + q[0].x, OffsetY + q[0].y, OffsetX + q[1].x,
								OffsetY + q[1].y, OffsetX + q[2].x, OffsetY + q[2].y,
								OffsetX + q[3].x, OffsetY + q[3].y );
			break;
		}
	}

	drawBatch();
}

void Primitives::drawQuad( const Quad2f& q, const Float& OffsetX, const Float& OffsetY ) {
	drawQuad( q, mColor, mColor, mColor, mColor, OffsetX, OffsetY );
}

void Primitives::drawPolygon( const Polygon2f& p ) {
	const bool outline = mFillMode == DRAW_LINE;
	if ( p.getSize() >= 3 && ( outline || mFillAntialiasing ) ) {
		// Polygons are short (shapes and editor outlines): the points go on the stack.
		SmallVector<Vector2f, 64> points;
		points.reserve( p.getSize() );
		for ( Uint32 i = 0; i < p.getSize(); ++i )
			points.push_back( p.getPosition() + p[i] );
		if ( !outline || !axisAlignedOutline( points.data(), points.size() ) ) {
			CornerColors corners;
			corners.colors[0] = corners.colors[1] = corners.colors[2] = mColor;
			PathMesh& mesh = scratchMesh();
			if ( outline )
				strokeOutline( mesh, points.data(), points.size(), mLineWidth, corners );
			else
				fillPolygon( mesh, points.data(), points.size(), corners );
			batchMesh( mesh, mBlendMode );
			drawBatch();
			return;
		}
	}

	auto sBR = GlobalBatchRenderer::instance();
	sBR->setTexture( NULL );
	sBR->setBlendMode( mBlendMode );

	switch ( mFillMode ) {
		case DRAW_LINE: {
			sBR->setLineWidth( mLineWidth );

			sBR->lineLoopBegin();
			sBR->lineLoopSetColor( mColor );

			for ( Uint32 i = 0; i < p.getSize(); i += 2 )
				sBR->batchLineLoop( p.getPosition() + p[i], p.getPosition() + p[i + 1] );

			break;
		}
		case DRAW_FILL: {
			sBR->polygonSetColor( mColor );
			sBR->batchPolygon( p );
			break;
		}
	}

	drawBatch();
}

void Primitives::drawBatch() {
	auto sBR = GlobalBatchRenderer::instance();
	if ( getForceDraw() )
		sBR->draw();
	else
		sBR->drawOpt();
}

void Primitives::setFillAntialiasing( bool antialias ) {
	mFillAntialiasing = antialias;
}

bool Primitives::isFillAntialiasing() const {
	return mFillAntialiasing;
}

void Primitives::setForceDraw( const bool& force ) {
	mForceDraw = force;

	if ( force )
		drawBatch();
}

bool Primitives::getForceDraw() const {
	return mForceDraw.value_or( !GlobalBatchRenderer::instance()->isMergingEnabled() );
}

void Primitives::setColor( const Color& Color ) {
	mColor = Color;
}

const Color& Primitives::getColor() {
	return mColor;
}

void Primitives::setFillMode( const PrimitiveFillMode& Mode ) {
	mFillMode = Mode;
}

const PrimitiveFillMode& Primitives::getFillMode() const {
	return mFillMode;
}

void Primitives::setBlendMode( const BlendMode& Mode ) {
	mBlendMode = Mode;
}

const BlendMode& Primitives::getBlendMode() const {
	return mBlendMode;
}

void Primitives::setLineWidth( const Float& width ) {
	mLineWidth = width;
}

const Float& Primitives::getLineWidth() const {
	return mLineWidth;
}

void Primitives::drawSoftShadow( const Rectf& boxRect, const Vector2f& shadowOffset,
								 Float shadowSize, Uint32 cornerSegments ) {
	if ( shadowSize <= 0.f )
		return;

	if ( cornerSegments == 0 )
		cornerSegments = 1;

	setForceDraw( false );

	// Define the start (opaque) and end (transparent) colors for the gradient
	Color beginC = mColor;
	Color endC( mColor.r, mColor.g, mColor.b, 0 );

	// Calculate the position of the main, solid part of the shadow
	Rectf shadowBox = boxRect;
	shadowBox.move( shadowOffset );

	// 1. Draw the central, solid part of the shadow
	// drawRectangle(const Rectf& R, const Color& TopLeft, const Color& BottomLeft, const Color&
	// BottomRight, const Color& TopRight)
	drawRectangle( shadowBox, beginC, beginC, beginC, beginC );

	// 2. Draw the four faded edge rectangles, using the correct (Left, Top, Right, Bottom)
	// constructor Top edge
	drawRectangle(
		Rectf( shadowBox.Left, shadowBox.Top - shadowSize, shadowBox.Right, shadowBox.Top ), endC,
		beginC, beginC, endC );

	// Bottom edge
	drawRectangle(
		Rectf( shadowBox.Left, shadowBox.Bottom, shadowBox.Right, shadowBox.Bottom + shadowSize ),
		beginC, endC, endC, beginC );

	// Left edge
	drawRectangle(
		Rectf( shadowBox.Left - shadowSize, shadowBox.Top, shadowBox.Left, shadowBox.Bottom ), endC,
		endC, beginC, beginC );

	// Right edge
	drawRectangle(
		Rectf( shadowBox.Right, shadowBox.Top, shadowBox.Right + shadowSize, shadowBox.Bottom ),
		beginC, beginC, endC, endC );

	// 3. Draw the four corners using triangle fans
	if ( cornerSegments > 0 ) {
		Float step =
			90.0f / static_cast<Float>( cornerSegments ); // Angle step for each triangle in the fan

		// Top-Left Corner
		Vector2f tlCenter( shadowBox.Left, shadowBox.Top );
		for ( Uint32 i = 0; i < cornerSegments; ++i ) {
			Float ang1 = 180.0f + i * step;
			Float ang2 = 180.0f + ( i + 1 ) * step;
			Vector2f p1( tlCenter.x + shadowSize * Math::cosAng( ang1 ),
						 tlCenter.y + shadowSize * Math::sinAng( ang1 ) );
			Vector2f p2( tlCenter.x + shadowSize * Math::cosAng( ang2 ),
						 tlCenter.y + shadowSize * Math::sinAng( ang2 ) );
			drawTriangle( Triangle2f( tlCenter, p1, p2 ), beginC, endC, endC );
		}

		// Top-Right Corner
		Vector2f trCenter( shadowBox.Right, shadowBox.Top );
		for ( Uint32 i = 0; i < cornerSegments; ++i ) {
			Float ang1 = 270.0f + i * step;
			Float ang2 = 270.0f + ( i + 1 ) * step;
			Vector2f p1( trCenter.x + shadowSize * Math::cosAng( ang1 ),
						 trCenter.y + shadowSize * Math::sinAng( ang1 ) );
			Vector2f p2( trCenter.x + shadowSize * Math::cosAng( ang2 ),
						 trCenter.y + shadowSize * Math::sinAng( ang2 ) );
			drawTriangle( Triangle2f( trCenter, p1, p2 ), beginC, endC, endC );
		}

		// Bottom-Left Corner
		Vector2f blCenter( shadowBox.Left, shadowBox.Bottom );
		for ( Uint32 i = 0; i < cornerSegments; ++i ) {
			Float ang1 = 90.0f + i * step;
			Float ang2 = 90.0f + ( i + 1 ) * step;
			Vector2f p1( blCenter.x + shadowSize * Math::cosAng( ang1 ),
						 blCenter.y + shadowSize * Math::sinAng( ang1 ) );
			Vector2f p2( blCenter.x + shadowSize * Math::cosAng( ang2 ),
						 blCenter.y + shadowSize * Math::sinAng( ang2 ) );
			drawTriangle( Triangle2f( blCenter, p1, p2 ), beginC, endC, endC );
		}

		// Bottom-Right Corner
		Vector2f brCenter( shadowBox.Right, shadowBox.Bottom );
		for ( Uint32 i = 0; i < cornerSegments; ++i ) {
			Float ang1 = 0.0f + i * step;
			Float ang2 = 0.0f + ( i + 1 ) * step;
			Vector2f p1( brCenter.x + shadowSize * Math::cosAng( ang1 ),
						 brCenter.y + shadowSize * Math::sinAng( ang1 ) );
			Vector2f p2( brCenter.x + shadowSize * Math::cosAng( ang2 ),
						 brCenter.y + shadowSize * Math::sinAng( ang2 ) );
			drawTriangle( Triangle2f( brCenter, p1, p2 ), beginC, endC, endC );
		}
	}

	drawBatch();
}

void Primitives::drawPixelPerfectLineRectangle( const Rectf& rect ) {
	auto fillMode = getFillMode();
	auto lw = getLineWidth();
	setFillMode( PrimitiveFillMode::DRAW_FILL );
	drawRectangle( { rect.getPosition(), { lw, rect.getHeight() } } );
	drawRectangle( { { rect.getPosition().x + lw, rect.getPosition().y },
	 				   { rect.getWidth() - lw, lw } } );
	drawRectangle( { { rect.getPosition().x + lw, rect.getPosition().y + rect.getHeight() - lw },
					   { rect.getWidth() - lw, lw } } );
	drawRectangle( { { rect.getPosition().x + rect.getWidth() - lw, rect.getPosition().y + lw },
					   { lw, rect.getHeight() - lw } } );
	setFillMode( fillMode );
}

}} // namespace EE::Graphics
