#include <eepp/ui/roundedclipshape.hpp>
#include <eepp/ui/roundedgeometry.hpp>

namespace EE { namespace UI {

RoundedClipShape::RoundedClipShape() : Drawable( Drawable::ROUNDEDCLIPSHAPE ) {}

void RoundedClipShape::set( const BorderRadiuses& radius, const Vector2f& position,
							const Sizef& size ) {
	mPosition = position;
	if ( mSize != size || mRadius.topLeft != radius.topLeft ||
		 mRadius.topRight != radius.topRight || mRadius.bottomLeft != radius.bottomLeft ||
		 mRadius.bottomRight != radius.bottomRight ) {
		mSize = size;
		mRadius = radius;
		mNeedsUpdate = true;
	}
}

Sizef RoundedClipShape::getSize() {
	return mSize;
}

Sizef RoundedClipShape::getPixelsSize() {
	return mSize;
}

void RoundedClipShape::draw() {
	draw( mPosition, mSize );
}

void RoundedClipShape::draw( const Vector2f& position ) {
	draw( position, mSize );
}

void RoundedClipShape::draw( const Vector2f& position, const Sizef& size ) {
	if ( size != mSize ) {
		mSize = size;
		mNeedsUpdate = true;
	}
	if ( mNeedsUpdate ) {
		if ( !mVertexBuffer ) {
			mVertexBuffer = VertexBuffer::NewVertexArray(
				VERTEX_FLAGS_PRIMITIVE | VERTEX_FLAG_GET( VERTEX_FLAG_USE_INDICES ),
				PRIMITIVE_TRIANGLES );
		}
		RoundedGeometry::background( mVertexBuffer.get(), mRadius, Vector2f::Zero, mSize,
									 Color::White, false );
		mNeedsUpdate = false;
	}
	RoundedGeometry::drawAt( mVertexBuffer.get(), position );
}

bool RoundedClipShape::isStateful() {
	return false;
}

}} // namespace EE::UI
