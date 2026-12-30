#include <algorithm>
#include <eepp/graphics/batchrenderer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/clippingmask.hpp>
#include <eepp/graphics/renderer/openglext.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/texture.hpp>

namespace EE { namespace Graphics {

// Sampling the glyph page costs more per pixel than a solid fill. Above this area that outweighs
// the draw call saved: merging a window background made the frame of an integrated GPU 26% slower.
static constexpr Float MaxMergedSolidArea = 50000.f;

// Glyph pages start with a white 2x2 square. Its center is white with any texture filter.
static const Vector2f SolidTexel( 1.f, 1.f );

void BatchRenderer::setMergingEnabled( bool enabled ) {
	if ( enabled == mMergingEnabled )
		return;
	draw();
	mMergingEnabled = enabled;
}

BatchRenderer* BatchRenderer::New() {
	return eeNew( BatchRenderer, () );
}

BatchRenderer* BatchRenderer::New( const unsigned int& Prealloc ) {
	return eeNew( BatchRenderer, ( Prealloc ) );
}

BatchRenderer::BatchRenderer() {
	allocVertices( 4096 );
	init();
}

BatchRenderer::BatchRenderer( const unsigned int& Prealloc ) {
	allocVertices( Prealloc );
	init();
}

BatchRenderer::~BatchRenderer() {
	discard();
	eeSAFE_DELETE_ARRAY( mVertex );
}

void BatchRenderer::init() {
	quadsBegin();
}

void BatchRenderer::allocVertices( const unsigned int& size ) {
	eeSAFE_DELETE_ARRAY( mVertex );
	mVertex = eeNewArray( VertexData, size );
	mVertexSize = size;
	mNumVertex = 0;
}

// The vertices of these primitives connect to the previous ones: queuing two shapes joins them.
static bool isConnectedPrimitive( PrimitiveType type ) {
	return type != PRIMITIVE_QUADS && type != PRIMITIVE_TRIANGLES && type != PRIMITIVE_LINES &&
		   type != PRIMITIVE_POINTS;
}

void BatchRenderer::drawOpt() {
	if ( mForceRendering || isConnectedPrimitive( mCurrentMode ) )
		flush();
}

void BatchRenderer::draw() {
	flush();
	if ( mScissorPending )
		GLi->getClippingMask()->applyScissor();
}

void BatchRenderer::discard() {
	mNumVertex = 0;
	mTVertex = nullptr;
	mTexture = nullptr;
	mTextureOwner.reset();
	mSolid = true;
	mSolidArea = 0.f;
}

void BatchRenderer::setTexture( const Texture* texture, Texture::CoordinateType coordinateType ) {
	const bool canMerge =
		mMergingEnabled && mNumVertex != 0 && mCurrentMode == PRIMITIVE_QUADS && !mSubpixelText;

	if ( texture == nullptr && mTexture != nullptr && canMerge &&
		 mCoordinateType == Texture::CoordinateType::Pixels && mTexture->hasSolidTexels() ) {
		// Keep the glyph page: addVertices() decides for each quad.
		mSolid = true;
		return;
	}

	if ( mTexture != texture || mCoordinateType != coordinateType ) {
		// Pending solid quads already have the coordinates of the white texels.
		const bool solidsJoin = canMerge && mTexture == nullptr && texture != nullptr &&
								coordinateType == Texture::CoordinateType::Pixels &&
								texture->hasSolidTexels() && mSolidArea <= MaxMergedSolidArea;
		if ( !solidsJoin )
			flush();
		mTextureOwner.reset();
		mSubpixelText = false;
	}

	mTexture = texture;
	mCoordinateType = coordinateType;
	mSolid = texture == nullptr;
}

void BatchRenderer::setTexture( const TexturePtr& texture,
								Texture::CoordinateType coordinateType ) {
	setTexture( texture.get(), coordinateType );
	if ( texture && mTextureOwner != texture )
		mTextureOwner = texture;
}

void BatchRenderer::setBlendMode( const BlendMode& blend ) {
	if ( blend != mBlend )
		flush();

	if ( mBlend != blend )
		mBlend = blend;
}

void BatchRenderer::setSubpixelText( bool enabled ) {
	if ( enabled != mSubpixelText )
		flush();
	mSubpixelText = enabled;
}

Rectf BatchRenderer::getAddedBounds( unsigned int added ) const {
	const VertexData* vertex = &mVertex[mNumVertex];
	Rectf bounds( vertex->pos.x, vertex->pos.y, vertex->pos.x, vertex->pos.y );
	for ( unsigned int i = 1; i < added; ++i ) {
		const Vector2f& pos = vertex[i].pos;
		bounds.Left = eemin( bounds.Left, pos.x );
		bounds.Top = eemin( bounds.Top, pos.y );
		bounds.Right = eemax( bounds.Right, pos.x );
		bounds.Bottom = eemax( bounds.Bottom, pos.y );
	}
	return bounds;
}

void BatchRenderer::flushBefore( unsigned int added ) {
	const unsigned int first = mNumVertex;
	if ( first == 0 )
		return;
	const Texture* texture = mTexture;
	TexturePtr owner = mTextureOwner;
	flush();
	mTexture = texture;
	mTextureOwner = std::move( owner );
	std::copy( mVertex + first, mVertex + first + added, mVertex );
}

void BatchRenderer::mergeSolidQuads( unsigned int added ) {
	const Sizef size = getAddedBounds( added ).getSize();
	const Float area = size.getWidth() * size.getHeight();
	if ( mTexture != nullptr && area > MaxMergedSolidArea ) {
		flushBefore( added );
		mTexture = nullptr;
		mTextureOwner.reset();
	}
	mSolidArea += area;
	for ( unsigned int i = mNumVertex; i < mNumVertex + added; ++i )
		mVertex[i].tex = SolidTexel;
}

void BatchRenderer::resolveScissor( unsigned int added ) {
	const bool screenCoordinates = mRotation == 0.f && mScale == 1.f && mPosition == Vector2f::Zero;
	ClippingMask* clippingMask = GLi->getClippingMask();
	if ( mCurrentMode == PRIMITIVE_QUADS && screenCoordinates &&
		 clippingMask->scissorLeavesWhole( getAddedBounds( added ) ) )
		return;
	flushBefore( added );
	clippingMask->applyScissor();
}

void BatchRenderer::addVertices( const unsigned int& num ) {
	if ( mScissorPending )
		resolveScissor( num );

	if ( mSolid && mMergingEnabled && mCurrentMode == PRIMITIVE_QUADS )
		mergeSolidQuads( num );

	mNumVertex += num;

	if ( ( mNumVertex + num ) >= mVertexSize )
		growVertices( mVertexSize * 2 );
}

void BatchRenderer::growVertices( unsigned int size ) {
	VertexData* newVertex = eeNewArray( VertexData, size );
	std::copy_n( mVertex, mNumVertex, newVertex );
	eeSAFE_DELETE_ARRAY( mVertex );
	mVertex = newVertex;
	mVertexSize = size;
}

VertexData* BatchRenderer::reserveQuadVertices( unsigned int numVertices ) {
	setDrawMode( PRIMITIVE_QUADS, mForceBlendMode );

	const unsigned int needed = mNumVertex + numVertices;
	if ( needed >= mVertexSize )
		growVertices( eemax( mVertexSize * 2, needed + 1 ) );

	return &mVertex[mNumVertex];
}

void BatchRenderer::commitQuadVertices( unsigned int numVertices ) {
	addVertices( numVertices );
}

void BatchRenderer::setDrawMode( const PrimitiveType& Mode, const bool& Force ) {
	if ( Force && mCurrentMode != Mode ) {
		flush();
		mCurrentMode = Mode;
	}
}

void BatchRenderer::flush() {
	if ( mNumVertex == 0 ) {
		mTextureOwner.reset();
		return;
	}

	if ( GlobalBatchRenderer::instance() != this )
		GlobalBatchRenderer::instance()->draw();

	Uint32 NumVertex = mNumVertex;
	mNumVertex = 0;
	mSolidArea = 0.f;

	bool createMatrix = ( mRotation || mScale != 1.0f || mPosition.x || mPosition.y );

	BlendMode::setMode( mBlend );

	if ( mCurrentMode == PRIMITIVE_POINTS && NULL != mTexture ) {
		GLi->enable( GL_POINT_SPRITE );
		GLi->pointSize( (float)mTexture->getWidth() );
	}

	if ( createMatrix ) {
		GLi->loadIdentity();
		GLi->pushMatrix();

		GLi->translatef( mPosition.x + mCenter.x, mPosition.y + mCenter.y, 0.0f );
		GLi->rotatef( mRotation, 0.0f, 0.0f, 1.0f );
		GLi->scalef( mScale.x, mScale.y, 1.0f );
		GLi->translatef( -mCenter.x, -mCenter.y, 0.0f );
	}

	// The pointers below take the bytes that can be read from them. The ones that start after the
	// first member of the vertex have that much less left until the end of the array.
	Uint32 alloc = sizeof( VertexData ) * NumVertex;

	if ( NULL != mTexture ) {
		const_cast<Texture*>( mTexture )->bind( mCoordinateType );
		GLi->texCoordPointer( 2, GL_FP, sizeof( VertexData ),
							  reinterpret_cast<char*>( &mVertex[0] ) + sizeof( Vector2f ),
							  alloc - sizeof( Vector2f ) );
	} else {
		GLi->disable( GL_TEXTURE_2D );
		GLi->disableClientState( GL_TEXTURE_COORD_ARRAY );
	}

	GLi->vertexPointer( 2, GL_FP, sizeof( VertexData ), reinterpret_cast<char*>( &mVertex[0] ),
						alloc );
	GLi->colorPointer( 4, GL_UNSIGNED_BYTE, sizeof( VertexData ),
					   reinterpret_cast<char*>( &mVertex[0] ) + sizeof( Vector2f ) +
						   sizeof( Vector2f ),
					   alloc - sizeof( Vector2f ) * 2 );

	unsigned int drawMode = mCurrentMode;
	if ( !GLi->quadsSupported() && PRIMITIVE_QUADS == mCurrentMode )
		drawMode = PRIMITIVE_TRIANGLES;
	else if ( !GLi->quadsSupported() && PRIMITIVE_POLYGON == mCurrentMode )
		drawMode = PRIMITIVE_TRIANGLE_FAN;

	bool drawn = false;
	if ( mSubpixelText && NULL != mTexture ) {
		if ( mRotation == 0.f && mScale == 1.f )
			drawn = GLi->drawSubpixelArrays( drawMode, 0, NumVertex );
		if ( !drawn )
			drawn = GLi->drawSubpixelFallbackArrays( drawMode, 0, NumVertex );
	}
	if ( !drawn )
		GLi->drawArrays( drawMode, 0, NumVertex );

	if ( createMatrix ) {
		GLi->popMatrix();
	}

	if ( mCurrentMode == PRIMITIVE_POINTS && NULL != mTexture ) {
		GLi->disable( GL_POINT_SPRITE );
	}

	if ( NULL == mTexture ) {
		GLi->enable( GL_TEXTURE_2D );
		GLi->enableClientState( GL_TEXTURE_COORD_ARRAY );
	}

	mTextureOwner.reset();
	if ( mSolid )
		mTexture = nullptr;
}

void BatchRenderer::batchQuad( const Float& x, const Float& y, const Float& width,
							   const Float& height ) {
	if ( mNumVertex + ( GLi->quadsSupported() ? 3 : 5 ) >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_QUADS, mForceBlendMode );

	if ( GLi->quadsSupported() ) {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 4 );
	} else {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos = mVertex[mNumVertex].pos;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 4];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 5];
		mTVertex->pos = mVertex[mNumVertex + 2].pos;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 6 );
	}
}

void BatchRenderer::batchQuad( const Rectf& rect ) {
	if ( mNumVertex + ( GLi->quadsSupported() ? 3 : 5 ) >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_QUADS, mForceBlendMode );

	if ( GLi->quadsSupported() ) {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = rect.Left;
		mTVertex->pos.y = rect.Top;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = rect.Left;
		mTVertex->pos.y = rect.Bottom;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = rect.Right;
		mTVertex->pos.y = rect.Bottom;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = rect.Right;
		mTVertex->pos.y = rect.Top;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 4 );
	} else {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = rect.Left;
		mTVertex->pos.y = rect.Bottom;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = rect.Left;
		mTVertex->pos.y = rect.Top;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = rect.Right;
		mTVertex->pos.y = rect.Top;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos = mVertex[mNumVertex].pos;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 4];
		mTVertex->pos.x = rect.Right;
		mTVertex->pos.y = rect.Bottom;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 5];
		mTVertex->pos = mVertex[mNumVertex + 2].pos;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 6 );
	}
}

void BatchRenderer::batchQuadEx( Float x, Float y, Float width, Float height, Float angle,
								 Vector2f scale, OriginPoint originPoint ) {
	if ( mNumVertex + ( GLi->quadsSupported() ? 3 : 5 ) >= mVertexSize )
		return;

	if ( originPoint.OriginType == OriginPoint::OriginCenter ) {
		originPoint.x = width * 0.5f;
		originPoint.y = height * 0.5f;
	}

	if ( scale != 1.0f ) {
		x = x + originPoint.x - originPoint.x * scale.x;
		y = y + originPoint.y - originPoint.y * scale.y;
		width *= scale.x;
		height *= scale.y;
		originPoint *= scale;
	}

	originPoint.x += x;
	originPoint.y += y;

	setDrawMode( PRIMITIVE_QUADS, mForceBlendMode );

	if ( GLi->quadsSupported() ) {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];
		rotate( originPoint, &mTVertex->pos, angle );

		addVertices( 4 );
	} else {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = x;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos = mVertex[mNumVertex].pos;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 4];
		mTVertex->pos.x = x + width;
		mTVertex->pos.y = y + height;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];
		rotate( originPoint, &mTVertex->pos, angle );

		mTVertex = &mVertex[mNumVertex + 5];
		mTVertex->pos = mVertex[mNumVertex + 2].pos;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 6 );
	}
}

void BatchRenderer::batchQuadFree( const Float& x0, const Float& y0, const Float& x1,
								   const Float& y1, const Float& x2, const Float& y2,
								   const Float& x3, const Float& y3 ) {
	if ( mNumVertex + ( GLi->quadsSupported() ? 3 : 5 ) >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_QUADS, mForceBlendMode );

	if ( GLi->quadsSupported() ) {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = x0;
		mTVertex->pos.y = y0;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = x1;
		mTVertex->pos.y = y1;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = x2;
		mTVertex->pos.y = y2;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = x3;
		mTVertex->pos.y = y3;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 4 );
	} else {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = x1;
		mTVertex->pos.y = y1;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = x0;
		mTVertex->pos.y = y0;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = x3;
		mTVertex->pos.y = y3;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = x1;
		mTVertex->pos.y = y1;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 4];
		mTVertex->pos.x = x2;
		mTVertex->pos.y = y2;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 5];
		mTVertex->pos.x = x3;
		mTVertex->pos.y = y3;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 6 );
	}
}

void BatchRenderer::batchQuadFreeEx( const Float& x0, const Float& y0, const Float& x1,
									 const Float& y1, const Float& x2, const Float& y2,
									 const Float& x3, const Float& y3, const Float& Angle,
									 const Float& Scale ) {
	if ( mNumVertex + ( GLi->quadsSupported() ? 3 : 5 ) >= mVertexSize )
		return;

	Quad2f mQ;
	Vector2f QCenter;
	mQ.V[0].x = x0;
	mQ.V[1].x = x1;
	mQ.V[2].x = x2;
	mQ.V[3].x = x3;
	mQ.V[0].y = y0;
	mQ.V[1].y = y1;
	mQ.V[2].y = y2;
	mQ.V[3].y = y3;

	if ( Angle != 0 || Scale != 1.0f ) {
		QCenter = mQ.getCenter();
		mQ.rotate( Angle, QCenter );
		mQ.scale( Scale, QCenter );
	}

	setDrawMode( PRIMITIVE_QUADS, mForceBlendMode );

	if ( GLi->quadsSupported() ) {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = mQ[0].x;
		mTVertex->pos.y = mQ[0].y;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = mQ[1].x;
		mTVertex->pos.y = mQ[1].y;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = mQ[2].x;
		mTVertex->pos.y = mQ[2].y;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = mQ[3].x;
		mTVertex->pos.y = mQ[3].y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 4 );
	} else {
		mTVertex = &mVertex[mNumVertex];
		mTVertex->pos.x = mQ[1].x;
		mTVertex->pos.y = mQ[1].y;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 1];
		mTVertex->pos.x = mQ[0].x;
		mTVertex->pos.y = mQ[0].y;
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		mTVertex = &mVertex[mNumVertex + 2];
		mTVertex->pos.x = mQ[3].x;
		mTVertex->pos.y = mQ[3].y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		mTVertex = &mVertex[mNumVertex + 3];
		mTVertex->pos.x = mQ[1].x;
		mTVertex->pos.y = mQ[1].y;
		mTVertex->tex = mTexCoord[1];
		mTVertex->color = mVerColor[1];

		mTVertex = &mVertex[mNumVertex + 4];
		mTVertex->pos.x = mQ[2].x;
		mTVertex->pos.y = mQ[2].y;
		mTVertex->tex = mTexCoord[2];
		mTVertex->color = mVerColor[2];

		mTVertex = &mVertex[mNumVertex + 5];
		mTVertex->pos.x = mQ[3].x;
		mTVertex->pos.y = mQ[3].y;
		mTVertex->tex = mTexCoord[3];
		mTVertex->color = mVerColor[3];

		addVertices( 6 );
	}
}

void BatchRenderer::quadsBegin() {
	setDrawMode( PRIMITIVE_QUADS, true );
	quadsSetTexCoord( 0, 0, 1, 1 );
	quadsSetColor( Color::White );
}

void BatchRenderer::quadsSetColor( const Color& Color ) {
	mVerColor[0] = mVerColor[1] = mVerColor[2] = mVerColor[3] = Color;
}

void BatchRenderer::quadsSetColorFree( const Color& Color0, const Color& Color1,
									   const Color& Color2, const Color& Color3 ) {
	mVerColor[0] = Color0;
	mVerColor[1] = Color1;
	mVerColor[2] = Color2;
	mVerColor[3] = Color3;
}

void BatchRenderer::quadsSetTexCoord( const Float& tl_u, const Float& tl_v, const Float& br_u,
									  const Float& br_v ) {
	mTexCoord[0].x = tl_u;
	mTexCoord[0].y = tl_v;
	mTexCoord[1].x = tl_u;
	mTexCoord[1].y = br_v;

	mTexCoord[2].x = br_u;
	mTexCoord[2].y = br_v;
	mTexCoord[3].x = br_u;
	mTexCoord[3].y = tl_v;
}

void BatchRenderer::quadsSetTexCoord( const Rectf& region ) {
	quadsSetTexCoord( region.Left, region.Top, region.Right, region.Bottom );
}

void BatchRenderer::quadsSetTexCoordFree( const Float& x0, const Float& y0, const Float& x1,
										  const Float& y1, const Float& x2, const Float& y2,
										  const Float& x3, const Float& y3 ) {
	mTexCoord[0].x = x0;
	mTexCoord[0].y = y0;
	mTexCoord[1].x = x1;
	mTexCoord[1].y = y1;
	mTexCoord[2].x = x2;
	mTexCoord[2].y = y2;
	mTexCoord[3].x = x3;
	mTexCoord[3].y = y3;
}

void BatchRenderer::rotate( const Vector2f& center, Vector2f* point, const Float& angle ) {
	if ( angle ) {
		Float x = point->x - center.x;
		Float y = point->y - center.y;
		point->x = x * Math::cosAng( angle ) - y * Math::sinAng( angle ) + center.x;
		point->y = x * Math::sinAng( angle ) + y * Math::cosAng( angle ) + center.y;
	}
}

void BatchRenderer::pointsBegin() {
	setDrawMode( PRIMITIVE_POINTS, true );
	quadsSetTexCoord( 0, 0, 1, 1 );
	pointSetColor( Color::White );
}

void BatchRenderer::pointSetColor( const Color& color ) {
	mVerColor[0] = color;
}

void BatchRenderer::pointSetTexCoord( const Float& x, const Float& y ) {
	mTexCoord[0].x = x;
	mTexCoord[0].y = y;
}

void BatchRenderer::batchPoint( const Float& x, const Float& y,
								const PrimitiveType& primitiveType ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( primitiveType, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x;
	mTVertex->pos.y = y;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	addVertices( 1 );
}

void BatchRenderer::batchPointList( const std::vector<VertexData>& points,
									const PrimitiveType& primitiveType ) {
	setDrawMode( primitiveType, mForceBlendMode );

	unsigned int curNumVertex = mNumVertex;

	addVertices( points.size() );

	memcpy( (void*)&mVertex[curNumVertex], (void*)&points[0],
			sizeof( VertexData ) * points.size() );
}

void BatchRenderer::linesBegin() {
	setDrawMode( PRIMITIVE_LINES, true );
	quadsSetTexCoord( 0, 0, 1, 1 );
	pointSetColor( Color::White );
}

void BatchRenderer::linesSetColor( const Color& Color ) {
	quadsSetColor( Color );
}

void BatchRenderer::linesSetColorFree( const Color& Color0, const Color& Color1 ) {
	quadsSetColorFree( Color0, Color1, Color0, Color0 );
}

void BatchRenderer::batchLine( const Float& x0, const Float& y0, const Float& x1,
							   const Float& y1 ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_LINES, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	mTVertex = &mVertex[mNumVertex + 1];
	mTVertex->pos.x = x1;
	mTVertex->pos.y = y1;
	mTVertex->tex = mTexCoord[1];
	mTVertex->color = mVerColor[1];

	addVertices( 2 );
}

void BatchRenderer::lineLoopBegin() {
	setDrawMode( PRIMITIVE_LINE_LOOP, true );
	quadsSetTexCoord( 0, 0, 1, 1 );
	pointSetColor( Color::White );
}

void BatchRenderer::lineLoopSetColor( const Color& Color ) {
	quadsSetColor( Color );
}

void BatchRenderer::lineLoopSetColorFree( const Color& Color0, const Color& Color1 ) {
	quadsSetColorFree( Color0, Color1, Color0, Color0 );
}

void BatchRenderer::batchLineLoop( const Float& x0, const Float& y0, const Float& x1,
								   const Float& y1 ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_LINE_LOOP, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	mTVertex = &mVertex[mNumVertex + 1];
	mTVertex->pos.x = x1;
	mTVertex->pos.y = y1;
	mTVertex->tex = mTexCoord[1];
	mTVertex->color = mVerColor[1];

	addVertices( 2 );
}

void BatchRenderer::batchLineLoop( const Vector2f& vector1, const Vector2f& vector2 ) {
	batchLineLoop( vector1.x, vector1.y, vector2.x, vector2.y );
}

void BatchRenderer::batchLineLoop( const Float& x0, const Float& y0 ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_LINE_LOOP, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	addVertices( 1 );
}

void BatchRenderer::batchLineLoop( const Vector2f& vector1 ) {
	batchLineLoop( vector1.x, vector1.y );
}

void BatchRenderer::lineStripBegin() {
	setDrawMode( PRIMITIVE_LINE_STRIP, true );
	quadsSetTexCoord( 0, 0, 1, 1 );
	pointSetColor( Color::White );
}

void BatchRenderer::lineStripSetColor( const Color& Color ) {
	quadsSetColor( Color );
}

void BatchRenderer::lineStripSetColorFree( const Color& Color0, const Color& Color1 ) {
	quadsSetColorFree( Color0, Color1, Color0, Color0 );
}

void BatchRenderer::batchLineStrip( const Float& x0, const Float& y0, const Float& x1,
									const Float& y1 ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_LINE_STRIP, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	mTVertex = &mVertex[mNumVertex + 1];
	mTVertex->pos.x = x1;
	mTVertex->pos.y = y1;
	mTVertex->tex = mTexCoord[1];
	mTVertex->color = mVerColor[1];

	addVertices( 2 );
}

void BatchRenderer::batchLineStrip( const Vector2f& vector1, const Vector2f& vector2 ) {
	batchLineStrip( vector1.x, vector1.y, vector2.x, vector2.y );
}

void BatchRenderer::batchLineStrip( const Float& x0, const Float& y0 ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_LINE_STRIP, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	addVertices( 1 );
}

void BatchRenderer::batchLineStrip( const Vector2f& vector1 ) {
	batchLineStrip( vector1.x, vector1.y );
}

void BatchRenderer::triangleFanBegin() {
	setDrawMode( PRIMITIVE_TRIANGLE_FAN, true );
	triangleFanSetTexCoord( 0, 0, 0, 1, 1, 1 );
	triangleFanSetColor( Color::White );
}

void BatchRenderer::triangleFanSetColor( const Color& Color ) {
	quadsSetColor( Color );
}

void BatchRenderer::triangleFanSetColorFree( const Color& Color0, const Color& Color1,
											 const Color& Color2 ) {
	quadsSetColorFree( Color0, Color1, Color2, Color0 );
}

void BatchRenderer::triangleFanSetTexCoord( const Float& x0, const Float& y0, const Float& x1,
											const Float& y1, const Float& x2, const Float& y2 ) {
	mTexCoord[0].x = x0;
	mTexCoord[0].y = y0;
	mTexCoord[1].x = x1;
	mTexCoord[1].y = y1;
	mTexCoord[2].x = x2;
	mTexCoord[2].y = y2;
}

void BatchRenderer::batchTriangleFan( const Float& x0, const Float& y0, const Float& x1,
									  const Float& y1, const Float& x2, const Float& y2 ) {

	if ( mNumVertex + 3 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_TRIANGLE_FAN, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	mTVertex = &mVertex[mNumVertex + 1];
	mTVertex->pos.x = x1;
	mTVertex->pos.y = y1;
	mTVertex->tex = mTexCoord[1];
	mTVertex->color = mVerColor[1];

	mTVertex = &mVertex[mNumVertex + 2];
	mTVertex->pos.x = x2;
	mTVertex->pos.y = y2;
	mTVertex->tex = mTexCoord[2];
	mTVertex->color = mVerColor[2];

	addVertices( 3 );
}

void BatchRenderer::batchTriangleFan( const Float& x0, const Float& y0 ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_TRIANGLE_FAN, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	addVertices( 1 );
}

void BatchRenderer::trianglesBegin() {
	setDrawMode( PRIMITIVE_TRIANGLES, true );
	trianglesSetTexCoord( 0, 0, 0, 1, 1, 1 );
	trianglesSetColor( Color::White );
}

void BatchRenderer::trianglesSetColor( const Color& Color ) {
	quadsSetColor( Color );
}

void BatchRenderer::trianglesSetColorFree( const Color& Color0, const Color& Color1,
										   const Color& Color2 ) {
	quadsSetColorFree( Color0, Color1, Color2, Color0 );
}

void BatchRenderer::trianglesSetTexCoord( const Float& x0, const Float& y0, const Float& x1,
										  const Float& y1, const Float& x2, const Float& y2 ) {
	mTexCoord[0].x = x0;
	mTexCoord[0].y = y0;
	mTexCoord[1].x = x1;
	mTexCoord[1].y = y1;
	mTexCoord[2].x = x2;
	mTexCoord[2].y = y2;
}

void BatchRenderer::batchTriangle( const Float& x0, const Float& y0, const Float& x1,
								   const Float& y1, const Float& x2, const Float& y2 ) {

	if ( mNumVertex + 2 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_TRIANGLES, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x0;
	mTVertex->pos.y = y0;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	mTVertex = &mVertex[mNumVertex + 1];
	mTVertex->pos.x = x1;
	mTVertex->pos.y = y1;
	mTVertex->tex = mTexCoord[1];
	mTVertex->color = mVerColor[1];

	mTVertex = &mVertex[mNumVertex + 2];
	mTVertex->pos.x = x2;
	mTVertex->pos.y = y2;
	mTVertex->tex = mTexCoord[2];
	mTVertex->color = mVerColor[2];

	addVertices( 3 );
}

void BatchRenderer::polygonSetColor( const Color& Color ) {
	pointSetColor( Color );
}

void BatchRenderer::batchPolygon( const Polygon2f& Polygon ) {
	if ( Polygon.getSize() > mVertexSize )
		return;

	setDrawMode( PRIMITIVE_POLYGON, mForceBlendMode );

	for ( Uint32 i = 0; i < Polygon.getSize(); i++ ) {
		mTVertex = &mVertex[mNumVertex];

		mTVertex->pos = Polygon.getPosition() + Polygon[i];
		mTVertex->tex = mTexCoord[0];
		mTVertex->color = mVerColor[0];

		addVertices( 1 );
	}
}

void BatchRenderer::batchPolygonByPoint( const Float& x, const Float& y ) {
	if ( mNumVertex + 1 >= mVertexSize )
		return;

	setDrawMode( PRIMITIVE_POLYGON, mForceBlendMode );

	mTVertex = &mVertex[mNumVertex];
	mTVertex->pos.x = x;
	mTVertex->pos.y = y;
	mTVertex->tex = mTexCoord[0];
	mTVertex->color = mVerColor[0];

	addVertices( 1 );
}

void BatchRenderer::batchPolygonByPoint( const Vector2f& Vector ) {
	batchPolygonByPoint( Vector.x, Vector.y );
}

void BatchRenderer::setLineWidth( const Float& lineWidth ) {
	if ( mCurrentMode != PRIMITIVE_QUADS && lineWidth != GLi->getLineWidth() )
		flush();
	GLi->lineWidth( lineWidth );
}

Float BatchRenderer::getLineWidth() {
	float lw = 1;

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	glGetFloatv( GL_LINE_WIDTH, &lw );
#endif

	return lw;
}

void BatchRenderer::setPointSize( const Float& pointSize ) {
	if ( mCurrentMode == PRIMITIVE_POINTS && pointSize != GLi->pointSize() )
		flush();
	GLi->pointSize( pointSize );
}

Float BatchRenderer::getPointSize() {
	return GLi->pointSize();
}

void BatchRenderer::setForceBlendModeChange( const bool& Force ) {
	mForceBlendMode = Force;
}

const bool& BatchRenderer::getForceBlendModeChange() const {
	return mForceBlendMode;
}

}} // namespace EE::Graphics
