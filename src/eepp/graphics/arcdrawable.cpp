#include <eepp/graphics/arcdrawable.hpp>
#include <eepp/graphics/pathtessellator.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/vertexbuffer.hpp>

namespace EE { namespace Graphics {

ArcDrawable* ArcDrawable::New() {
	return eeNew( ArcDrawable, () );
}

ArcDrawable* ArcDrawable::New( const Float& radius, Uint32 segmentsCount, const Float& arcAngle,
							   const Float& arcStartAngle ) {
	return eeNew( ArcDrawable, ( radius, segmentsCount, arcAngle, arcStartAngle ) );
}

ArcDrawable::ArcDrawable() :
	PrimitiveDrawable( Drawable::ARC ),
	mRadius( 0 ),
	mSegmentsCount( 64 ),
	mArcAngle( 360 ),
	mArcStartAngle( 0 ) {}

ArcDrawable::ArcDrawable( const Float& radius, Uint32 segmentsCount, const Float& arcAngle,
						  const Float& arcStartAngle ) :
	PrimitiveDrawable( Drawable::ARC ),
	mRadius( radius ),
	mSegmentsCount( segmentsCount ),
	mArcAngle( arcAngle ),
	mArcStartAngle( arcStartAngle ) {
	if ( mSegmentsCount < 6 )
		mSegmentsCount = 6;
	mSegmentsCount = mSegmentsCount > 360 ? 360 : mSegmentsCount;
}

DrawablePtr ArcDrawable::clone() const {
	auto instance = makeResource<ArcDrawable>( mRadius, mSegmentsCount, mArcAngle, mArcStartAngle );
	instance->mOffset = mOffset;
	instance->mFillMode = mFillMode;
	instance->mBlendMode = mBlendMode;
	instance->mLineWidth = mLineWidth;
	instance->mSmooth = mSmooth;
	instance->mColor = mColor;
	instance->mPosition = mPosition;
	return instance;
}

Sizef ArcDrawable::getSize() {
	return Sizef( mRadius * 2, mRadius * 2 );
}

Sizef ArcDrawable::getPixelsSize() {
	return Sizef( mRadius * 2, mRadius * 2 );
}

void ArcDrawable::draw() {
	draw( mPosition );
}

void ArcDrawable::draw( const Vector2f& position ) {
	draw( position, getSize() );
}

void ArcDrawable::draw( const Vector2f& position, const Sizef& size ) {
	if ( size.getWidth() * 0.5f != mRadius ) {
		mRadius = size.getWidth() * 0.5f;
		mNeedsUpdate = true;
	}

	// mPosition keeps the position as given: storing the offset center there made draw(), which
	// passes mPosition back in, add the offset again on every call.
	mPosition = position;
	// Tessellated geometry is built around the origin and translated when drawn, so moving the
	// shape reuses it; only the legacy pie vertices hold the center.
	const Vector2f center( mOffset + position );
	if ( mCenter != center ) {
		mCenter = center;
		if ( !mTessellated )
			mNeedsUpdate = true;
	}

	// Bring the vertices up to date first: whether they are tessellated decides how to draw.
	if ( mNeedsUpdate )
		updateVertex();

	if ( !mTessellated ) {
		// The vertices are current: the base class sees an unchanged position and draws them.
		PrimitiveDrawable::draw( position, size );
		return;
	}

	// The vertices carry their own coverage ramps, so no GL polygon smoothing, even when the
	// caller enabled it (UINodeDrawable does for background-smooth): it would fade the shared
	// interior triangle edges into visible seams. bind() flushes the pending batch first.
	const bool polygonSmooth = GLi->isPolygonSmooth();
	mVertexBuffer->bind();
	if ( polygonSmooth )
		GLi->polygonSmooth( false );
	GLi->translatef( center.x, center.y, 0 );
	mVertexBuffer->draw();
	GLi->translatef( -center.x, -center.y, 0 );
	if ( polygonSmooth )
		GLi->polygonSmooth( true );
	mVertexBuffer->unbind();
}

void ArcDrawable::onPositionChange() {
	// draw() compares the resulting center with the one the vertices were built for.
}

Float ArcDrawable::getRadius() const {
	return mRadius;
}

void ArcDrawable::setRadius( const Float& radius ) {
	if ( mRadius != radius ) {
		mRadius = radius;
		mNeedsUpdate = true;
	}
}

Float ArcDrawable::getArcAngle() const {
	return mArcAngle;
}

void ArcDrawable::setArcAngle( const Float& arcAngle ) {
	if ( mArcAngle != arcAngle ) {
		mArcAngle = arcAngle;
		mNeedsUpdate = true;
	}
}

Float ArcDrawable::getArcStartAngle() const {
	return mArcStartAngle;
}

void ArcDrawable::setArcStartAngle( const Float& arcStartAngle ) {
	if ( mArcStartAngle != arcStartAngle ) {
		mArcStartAngle = arcStartAngle;
		mNeedsUpdate = true;
	}
}

Uint32 ArcDrawable::getSegmentsCount() const {
	return mSegmentsCount;
}

void ArcDrawable::setSegmentsCount( const Uint32& segmentsCount ) {
	mSegmentsCount = segmentsCount;
	if ( mSegmentsCount < 6 )
		mSegmentsCount = 6;
	mSegmentsCount = mSegmentsCount > 360 ? 360 : mSegmentsCount;
	mNeedsUpdate = true;
}

const Vector2f& ArcDrawable::getOffset() const {
	return mOffset;
}

void ArcDrawable::setOffset( const Vector2f& offset ) {
	// Like a position change: draw() rebuilds the legacy vertices when the center moves.
	mOffset = offset;
}

bool ArcDrawable::tessellate( Float arcAngle ) {
	const bool fullCircle = std::abs( arcAngle ) >= 360.f;
	if ( mFillMode == DRAW_FILL && !fullCircle )
		return false;

	if ( !mTessellated || mRecreateVertexBuffer ) {
		mVertexBuffer = VertexBuffer::NewVertexArray(
			VERTEX_FLAGS_PRIMITIVE | VERTEX_FLAG_GET( VERTEX_FLAG_USE_INDICES ),
			PRIMITIVE_TRIANGLES );
		mRecreateVertexBuffer = false;
		mTessellated = true;
	}

	// Tessellate into the buffer's own arrays, so a rebuild reuses their capacity.
	PathMesh mesh;
	mesh.swap( *mVertexBuffer );
	mesh.clear();
	// Around the origin: draw() translates to the current position.
	if ( mFillMode == DRAW_FILL ) {
		PathTessellator::fillCircle( mesh, Vector2f::Zero, mRadius, mColor );
	} else if ( fullCircle ) {
		PathTessellator::strokeCircle( mesh, Vector2f::Zero, mRadius, mLineWidth, mColor );
	} else {
		StrokeStyle style;
		style.width = mLineWidth;
		PathTessellator::strokeArc( mesh, Vector2f::Zero, mRadius, mArcStartAngle, arcAngle, style,
									mColor );
	}
	mesh.swap( *mVertexBuffer );
	return true;
}

void ArcDrawable::updateVertex() {
	Float arcAngleA = mArcAngle > 360 ? mArcAngle - 360 * std::floor( mArcAngle / 360 ) : mArcAngle;

	// Angles past a full turn wrap (450° draws 90°, 720° nothing), as they always have.
	if ( tessellate( arcAngleA ) ) {
		mNeedsUpdate = false;
		return;
	}

	if ( mTessellated ) {
		mTessellated = false;
		mRecreateVertexBuffer = true;
	}

	prepareVertexBuffer( mFillMode == DRAW_LINE ? PRIMITIVE_LINE_STRIP : PRIMITIVE_TRIANGLE_FAN );

	Float angleShift = 360 / static_cast<Float>( mSegmentsCount );

	switch ( mFillMode ) {
		case DRAW_LINE: {
			Uint32 segmentsCount =
				Uint32( (Float)mSegmentsCount * (Float)eeabs( arcAngleA ) / 360 );
			Float startAngle = Math::radians( mArcStartAngle );
			Float theta = Math::radians( arcAngleA ) / Float( segmentsCount - 1 );
			Float tangentialFactor = eetan( theta );
			Float radialFactor = eecos( theta );
			Float x = mRadius * eecos( startAngle );
			Float y = mRadius * eesin( startAngle );

			for ( Uint32 ii = 0; ii < segmentsCount; ii++ ) {
				mVertexBuffer->addVertex( Vector2f( x + mCenter.x, y + mCenter.y ) );
				mVertexBuffer->addColor( mColor );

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
			for ( Float i = 0; i < arcAngleA; i += angleShift ) {
				Float startAngle = mArcStartAngle + i;

				mVertexBuffer->addVertex( Vector2f( mCenter.x, mCenter.y ) );
				mVertexBuffer->addColor( mColor );

				mVertexBuffer->addVertex(
					Vector2f( mCenter.x + mRadius * Math::sinAng( startAngle ),
							  mCenter.y + mRadius * Math::cosAng( startAngle ) ) );
				mVertexBuffer->addColor( mColor );

				mVertexBuffer->addVertex(
					Vector2f( mCenter.x + mRadius * Math::sinAng( startAngle + angleShift ),
							  mCenter.y + mRadius * Math::cosAng( startAngle + angleShift ) ) );
				mVertexBuffer->addColor( mColor );
			}

			break;
		}
	}

	mNeedsUpdate = false;
}

}} // namespace EE::Graphics
