#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/renderer/openglext.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/vertexbufferogl.hpp>

namespace EE { namespace Graphics {

VertexBufferOGL::VertexBufferOGL( const Uint32& vertexFlags, PrimitiveType drawType,
								  const Int32& reserveVertexSize, const Int32& reserveIndexSize,
								  VertexBufferUsageType usageType ) :
	VertexBuffer( vertexFlags, drawType, reserveVertexSize, reserveIndexSize, usageType ) {}

void VertexBufferOGL::bind() {
	GlobalBatchRenderer::instance()->draw();
	setVertexStates();
}

bool VertexBufferOGL::compile() {
	return true;
}

void VertexBufferOGL::draw() {
	if ( VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_USE_INDICES ) ) {
		Int32 lSize = mElemDraw;

		if ( mElemDraw < 0 )
			lSize = getIndexCount();

		// An empty buffer, such as the mesh of a fully transparent shape, draws nothing: its
		// index array has no first element to point at.
		if ( lSize <= 0 || mIndexArray.empty() )
			return;

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
		// Emscripten's client-side array emulation (FULL_ES2) reads only 8 and 16-bit indices:
		// it drops a 32-bit indexed draw with a GL_INVALID_OPERATION that only glGetError sees.
		// The draw copies the indices into a GL buffer, so one scratch array serves every buffer.
		if ( getVertexCount() <= 65536 ) {
			static std::vector<Uint16> indices16;
			indices16.resize( lSize );
			for ( Int32 i = 0; i < lSize; ++i )
				indices16[i] = static_cast<Uint16>( mIndexArray[i] );
			GLi->drawElements( mDrawType, lSize, GL_UNSIGNED_SHORT, indices16.data() );
			return;
		}
#endif
		GLi->drawElements( mDrawType, lSize, GL_UNSIGNED_INT, &mIndexArray[0] );
	} else {
		GLi->drawArrays( mDrawType, 0, getVertexCount() );
	}
}

void VertexBufferOGL::setVertexStates() {
	Uint32 alloc = getVertexCount() * sizeof( Vector2f );
	Uint32 allocC = getVertexCount() * sizeof( Color );

	/// TEXTURES
	if ( GLi->isExtension( EEGL_ARB_multitexture ) ) {
		for ( Int32 i = 0; i < EE_MAX_TEXTURE_UNITS; i++ ) {
			if ( VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_TEXTURE0 + i ) ) {
				if ( mTexCoordArray[i].empty() )
					return;
				GLi->clientActiveTexture( GL_TEXTURE0 + i );
				GLi->enableClientState( GL_TEXTURE_COORD_ARRAY );

				GLi->texCoordPointer( VertexElementCount[VERTEX_FLAG_TEXTURE0 + i], GL_FP,
									  sizeof( Vector2f ), &mTexCoordArray[i][0], alloc );
			} else {
				if ( 0 == i ) {
					GLi->disable( GL_TEXTURE_2D );
					GLi->disableClientState( GL_TEXTURE_COORD_ARRAY );
					break;
				}
			}
		}
	} else {
		if ( VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_TEXTURE0 ) ) {
			if ( mTexCoordArray[0].empty() )
				return;
			GLi->enableClientState( GL_TEXTURE_COORD_ARRAY );
			GLi->texCoordPointer( VertexElementCount[VERTEX_FLAG_TEXTURE0], GL_FP,
								  sizeof( Vector2f ), &mTexCoordArray[0][0], alloc );
		} else {
			GLi->disable( GL_TEXTURE_2D );
			GLi->disableClientState( GL_TEXTURE_COORD_ARRAY );
		}
	}

	/// POSITION
	if ( VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_POSITION ) ) {
		if ( mPosArray.empty() )
			return;
		GLi->enableClientState( GL_VERTEX_ARRAY );
		GLi->vertexPointer( VertexElementCount[VERTEX_FLAG_POSITION], GL_FP, sizeof( Vector2f ),
							&mPosArray[0], alloc );
	} else {
		GLi->disableClientState( GL_VERTEX_ARRAY );
	}

	/// COLOR
	if ( VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_COLOR ) ) {
		if ( mColorArray.empty() )
			return;
		GLi->enableClientState( GL_COLOR_ARRAY );
		GLi->colorPointer( VertexElementCount[VERTEX_FLAG_COLOR], GL_UNSIGNED_BYTE,
						   sizeof( Uint8 ) * VertexElementCount[VERTEX_FLAG_COLOR], &mColorArray[0],
						   allocC );
	} else {
		GLi->disableClientState( GL_COLOR_ARRAY );
	}

	GLi->clientActiveTexture( GL_TEXTURE0 );
}

void VertexBufferOGL::unbind() {
	if ( !VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_TEXTURE0 ) ) {
		GLi->enable( GL_TEXTURE_2D );
		GLi->enableClientState( GL_TEXTURE_COORD_ARRAY );
	}

	if ( !VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_POSITION ) ) {
		GLi->enableClientState( GL_VERTEX_ARRAY );
	}

	if ( !VERTEX_FLAG_QUERY( mVertexFlags, VERTEX_FLAG_COLOR ) ) {
		GLi->enableClientState( GL_COLOR_ARRAY );
	}
}

void VertexBufferOGL::update( const Uint32&, bool ) {}

void VertexBufferOGL::reload() {}

}} // namespace EE::Graphics
