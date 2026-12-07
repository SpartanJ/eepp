#include <eepp/graphics/blendmode.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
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

void RoundedClipShape::setTexture( Texture* texture, const Vector2f& textureOffset ) {
	const Sizef textureSize =
		texture ? Sizef( texture->getWidth(), texture->getHeight() ) : Sizef::Zero;
	if ( mTexture != texture || mTextureOffset != textureOffset || mTextureSize != textureSize ) {
		mTexture = texture;
		mTextureOffset = textureOffset;
		mTextureSize = textureSize;
		mNeedsTextureCoords = true;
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

void RoundedClipShape::updateTextureCoords() {
	auto& positions = mVertexBuffer->getPositionArray();
	auto& coords = mVertexBuffer->getTextureCoordArray( 0 );
	coords.resize( positions.size() );
	// The buffer is rendered with a y-up projection, so its rows run bottom to top in the texture
	// just as they do on screen: texel ( x, y ) is at ( x / width, y / height ).
	for ( size_t i = 0; i < positions.size(); ++i ) {
		coords[i] = Vector2f( ( positions[i].x + mTextureOffset.x ) / mTextureSize.getWidth(),
							  ( positions[i].y + mTextureOffset.y ) / mTextureSize.getHeight() );
	}
	mNeedsTextureCoords = false;
}

void RoundedClipShape::draw( const Vector2f& position, const Sizef& size ) {
	if ( !mTexture || mTextureSize.getWidth() <= 0 || mTextureSize.getHeight() <= 0 )
		return;

	if ( size != mSize ) {
		mSize = size;
		mNeedsUpdate = true;
	}

	if ( mNeedsUpdate ) {
		if ( !mVertexBuffer ) {
			mVertexBuffer = VertexBuffer::NewVertexArray(
				VERTEX_FLAGS_DEFAULT | VERTEX_FLAG_GET( VERTEX_FLAG_USE_INDICES ),
				PRIMITIVE_TRIANGLES );
		}
		RoundedGeometry::background( mVertexBuffer.get(), mRadius, Vector2f::Zero, mSize,
									 Color::White );
		// The texture is premultiplied, so the edge coverage scales its color as well.
		for ( Color& color : mVertexBuffer->getColorArray() )
			color = Color( color.a, color.a, color.a, color.a );
		mNeedsUpdate = false;
		mNeedsTextureCoords = true;
	}

	if ( mNeedsTextureCoords )
		updateTextureCoords();

	// The pending batch must not draw with this texture and blend mode.
	GlobalBatchRenderer::instance()->draw();
	const BlendMode previousBlend = BlendMode::getPreBlendFunc();
	mTexture->bind( Texture::CoordinateType::Normalized );
	BlendMode::setMode( BlendMode(
		BlendMode::Factor::One, BlendMode::Factor::OneMinusSrcAlpha, BlendMode::Equation::Add,
		BlendMode::Factor::One, BlendMode::Factor::OneMinusSrcAlpha, BlendMode::Equation::Add ) );
	RoundedGeometry::drawAt( mVertexBuffer.get(), position );
	BlendMode::setMode( previousBlend );
}

bool RoundedClipShape::isStateful() {
	return false;
}

}} // namespace EE::UI
