#include <algorithm>
#include <eepp/graphics/blendmode.hpp>
#include <eepp/graphics/renderer/openglext.hpp>
#include <eepp/graphics/renderer/rendererglshader.hpp>
#include <eepp/graphics/renderer/rendererstackhelper.hpp>
#include <eepp/window/engine.hpp>

namespace EE { namespace Graphics {

RendererGLShader::RendererGLShader() :
	mProjectionMatrix_id( 0 ),
	mModelViewMatrix_id( 0 ),
	mTextureMatrix_id( 0 ),
	mTextureColorMode_id( -1 ),
	mTextureColorChannel_id( -1 ),
	mTextureColorMode( 0 ),
	mCurrentMode( GL_MODELVIEW ),
	mCurShader( NULL ),
	mShaderPrev( NULL ) {
	mStack = createMatrixStack();
}

Private::MatrixStack* RendererGLShader::createMatrixStack() {
	auto* stack = eeNew( Private::MatrixStack, () );
	stack->mProjectionMatrix.push( glm::mat4( 1.0f ) );
	stack->mModelViewMatrix.push( glm::mat4( 1.0f ) );
	stack->mTextureMatrix.push( glm::mat4( 1.0f ) );
	stack->mCurMatrix = &stack->mModelViewMatrix;
	return stack;
}

RendererGLShader::~RendererGLShader() {
	if ( !mMatrixOwner )
		eeSAFE_DELETE( mStack );
	for ( auto& state : mWindowMatrices )
		eeSAFE_DELETE( state.stack );
}

void RendererGLShader::onContextChanged() {
	if ( const auto* window = EE::Window::Engine::instance()->getCurrentWindow();
		 window && window != mMatrixOwner ) {
		// These matrices emulate native context-local GL stacks. A shared shader program's
		// uniforms still need reloading after every native context switch.
		if ( mMatrixOwner ) {
			for ( auto& state : mWindowMatrices ) {
				if ( state.window == mMatrixOwner ) {
					state.mode = mCurrentMode;
					break;
				}
			}
		}
		auto found =
			std::find_if( mWindowMatrices.begin(), mWindowMatrices.end(),
						  [window]( const auto& state ) { return state.window == window; } );
		if ( found != mWindowMatrices.end() ) {
			if ( !mMatrixOwner )
				eeSAFE_DELETE( mStack );
			mStack = found->stack;
			mCurrentMode = found->mode;
		} else {
			// Reuse the original stack for the very first window.
			if ( mMatrixOwner )
				mStack = createMatrixStack();
			mCurrentMode = GL_MODELVIEW;
			mWindowMatrices.push_back( { window, mStack, mCurrentMode } );
		}
		mMatrixOwner = window;
		matrixMode( mCurrentMode );
	}
	Renderer::onContextChanged();
}

void RendererGLShader::releaseWindowMatrices( const EE::Window::Window* window ) {
	auto* renderer = dynamic_cast<RendererGLShader*>( Renderer::existsSingleton() );
	if ( !renderer )
		return;
	auto& states = renderer->mWindowMatrices;
	auto found = std::find_if( states.begin(), states.end(),
							   [window]( const auto& state ) { return state.window == window; } );
	if ( found == states.end() )
		return;
	if ( renderer->mMatrixOwner == window ) {
		// Keep a valid unowned stack while the last/current context is being torn down.
		auto* stack = renderer->mStack;
		const auto reset = []( auto& matrices ) {
			while ( matrices.size() > 1 )
				matrices.pop();
			matrices.top() = glm::mat4( 1.0f );
		};
		reset( stack->mProjectionMatrix );
		reset( stack->mModelViewMatrix );
		reset( stack->mTextureMatrix );
		stack->mCurMatrix = &stack->mModelViewMatrix;
		renderer->mMatrixOwner = nullptr;
		renderer->mCurrentMode = GL_MODELVIEW;
	} else {
		eeSAFE_DELETE( found->stack );
	}
	states.erase( found );
}

const char* RendererGLShader::subpixelDualSourceFragmentShaderGLSL130() {
	return R"(#version 130
uniform sampler2D textureUnit0;
varying vec4 dgl_Color;
varying vec4 dgl_TexCoord[1];
out vec4 dgl_FragColor;
out vec4 dgl_FragCoverage;
void main() {
	vec3 coverage = texture2D( textureUnit0, dgl_TexCoord[0].xy ).rgb;
	float meanCoverage = dot( coverage, vec3( 1.0 / 3.0 ) );
	dgl_FragColor = vec4( dgl_Color.rgb, dgl_Color.a * meanCoverage );
	dgl_FragCoverage = vec4( dgl_Color.a * coverage, 0.0 );
}
)";
}

ShaderProgramPtr RendererGLShader::createSubpixelDualSourceShader(
	const std::string& vertexShader, const std::string& fragmentShader, bool bindFragmentOutputs ) {
	ShaderProgramPtr shader = ShaderProgram::New( "eepp-subpixel-dual-source-text" );
	const bool shaderEnsure = Shader::ensure();
	Shader::ensure( false );
	ShaderPtr vs( eeNew( VertexShader, ( vertexShader.c_str(), vertexShader.size() ) ),
				  ResourceDeleter<Shader>() );
	ShaderPtr fs( eeNew( FragmentShader, ( fragmentShader.c_str(), fragmentShader.size() ) ),
				  ResourceDeleter<Shader>() );
	Shader::ensure( shaderEnsure );
	if ( !shader || !vs->isValid() || !fs->isValid() )
		return {};
	shader->addShader( std::move( vs ) );
	shader->addShader( std::move( fs ) );
	if ( bindFragmentOutputs &&
		 ( !shader->bindFragDataLocationIndexed( 0, 0, "dgl_FragColor" ) ||
		   !shader->bindFragDataLocationIndexed( 0, 1, "dgl_FragCoverage" ) ) )
		return {};
	return shader->link() ? shader : ShaderProgramPtr{};
}

bool RendererGLShader::drawSubpixelDualSourceArrays( unsigned int mode, int first, int count ) {
	if ( !isExtension( EEGL_ARB_blend_func_extended ) &&
		 !isExtension( EEGL_EXT_blend_func_extended ) )
		return false;
	if ( !canUseSubpixelDualSourceShader() )
		return false;
	if ( !mSubpixelDualSourceShader && !mSubpixelDualSourceShaderInitializationAttempted ) {
		mSubpixelDualSourceShaderInitializationAttempted = true;
		mSubpixelDualSourceShader = createSubpixelDualSourceShader();
	}
	if ( !mSubpixelDualSourceShader )
		return false;
	ShaderProgram* previousShader = mCurShader;
	const BlendMode previousBlendMode = BlendMode::getPreBlendFunc();
	setShader( mSubpixelDualSourceShader.get() );
	blendFuncSeparate( GL_SRC1_COLOR, GL_ONE_MINUS_SRC1_COLOR, GL_ONE, GL_ONE_MINUS_SRC_ALPHA );
	drawArrays( mode, first, count );
	BlendMode::setMode( previousBlendMode, true );
	setShader( previousShader );
	return true;
}

bool RendererGLShader::setTextureColorMode( Int32 mode ) {
	if ( mTextureColorMode_id == -1 )
		return false;
	if ( mTextureColorMode != mode ) {
		mTextureColorMode = mode;
		mCurShader->setUniform( mTextureColorMode_id, mode );
		if ( mTextureColorChannel_id != -1 ) {
			mCurShader->setUniform( mTextureColorChannel_id, textureColorChannel( mode ) );
		}
	}
	return true;
}

void RendererGLShader::updateMatrix() {
	switch ( mCurrentMode ) {
		case GL_PROJECTION: {
			if ( -1 != mProjectionMatrix_id ) {
				mCurShader->setUniformMatrix( mProjectionMatrix_id,
											  &mStack->mProjectionMatrix.top()[0][0] );
			}

			break;
		}
		case GL_MODELVIEW: {
			if ( -1 != mModelViewMatrix_id ) {
				mCurShader->setUniformMatrix( mModelViewMatrix_id,
											  &mStack->mModelViewMatrix.top()[0][0] );
			}

			break;
		}
		case GL_TEXTURE: {
			if ( -1 != mTextureMatrix_id ) {
				mCurShader->setUniformMatrix( mTextureMatrix_id,
											  &mStack->mTextureMatrix.top()[0][0] );
			}

			break;
		}
	}
}

void RendererGLShader::pushMatrix() {
	mStack->mCurMatrix->push( mStack->mCurMatrix->top() );
	updateMatrix();
}

void RendererGLShader::popMatrix() {
	mStack->mCurMatrix->pop();
	updateMatrix();
}

void RendererGLShader::loadIdentity() {
	mStack->mCurMatrix->top() = glm::mat4( 1.0 );
	updateMatrix();
}

void RendererGLShader::multMatrixf( const float* m ) {
	mStack->mCurMatrix->top() *= toGLMmat4( m );
	updateMatrix();
}

void RendererGLShader::translatef( float x, float y, float z ) {
	mStack->mCurMatrix->top() *= glm::translate( glm::vec3( x, y, z ) );
	updateMatrix();
}

void RendererGLShader::rotatef( float angle, float x, float y, float z ) {
	mStack->mCurMatrix->top() *= glm::rotate( angle, glm::vec3( x, y, z ) );
	updateMatrix();
}

void RendererGLShader::scalef( float x, float y, float z ) {
	mStack->mCurMatrix->top() *= glm::scale( glm::vec3( x, y, z ) );
	updateMatrix();
}

void RendererGLShader::ortho( float left, float right, float bottom, float top, float zNear,
							  float zFar ) {
	mStack->mCurMatrix->top() *= glm::ortho( left, right, bottom, top, zNear, zFar );
	updateMatrix();
}

void RendererGLShader::lookAt( float eyeX, float eyeY, float eyeZ, float centerX, float centerY,
							   float centerZ, float upX, float upY, float upZ ) {
	mStack->mCurMatrix->top() *=
		glm::lookAt( glm::vec3( eyeX, eyeY, eyeZ ), glm::vec3( centerX, centerY, centerZ ),
					 glm::vec3( upX, upY, upZ ) );
	updateMatrix();
}

void RendererGLShader::perspective( float fovy, float aspect, float zNear, float zFar ) {
	mStack->mCurMatrix->top() *= glm::perspective( fovy, aspect, zNear, zFar );
	updateMatrix();
}

void RendererGLShader::loadMatrixf( const float* m ) {
	mStack->mCurMatrix->top() = toGLMmat4( m );
	updateMatrix();
}

void RendererGLShader::frustum( float left, float right, float bottom, float top, float near_val,
								float far_val ) {
	mStack->mCurMatrix->top() *= glm::frustum( left, right, bottom, top, near_val, far_val );
	updateMatrix();
}

void RendererGLShader::getCurrentMatrix( unsigned int mode, float* m ) {
	switch ( mode ) {
		case GL_PROJECTION:
		case GL_PROJECTION_MATRIX: {
			fromGLMmat4( mStack->mProjectionMatrix.top(), m );
			break;
		}
		case GL_MODELVIEW:
		case GL_MODELVIEW_MATRIX: {
			fromGLMmat4( mStack->mModelViewMatrix.top(), m );
			break;
		}
		case GL_TEXTURE:
		case GL_TEXTURE_MATRIX: {
			fromGLMmat4( mStack->mTextureMatrix.top(), m );
			break;
		}
	}
}

unsigned int RendererGLShader::getCurrentMatrixMode() {
	return mCurrentMode;
}

void RendererGLShader::matrixMode( unsigned int mode ) {
	mCurrentMode = mode;

	switch ( mCurrentMode ) {
		case GL_PROJECTION:
		case GL_PROJECTION_MATRIX: {
			mStack->mCurMatrix = &mStack->mProjectionMatrix;
			break;
		}
		case GL_MODELVIEW:
		case GL_MODELVIEW_MATRIX: {
			mStack->mCurMatrix = &mStack->mModelViewMatrix;
			break;
		}
		case GL_TEXTURE:
		case GL_TEXTURE_MATRIX: {
			mStack->mCurMatrix = &mStack->mTextureMatrix;
			break;
		}
	}
}

int RendererGLShader::project( float objx, float objy, float objz, const float modelMatrix[16],
							   const float projMatrix[16], const int viewport[4], float* winx,
							   float* winy, float* winz ) {
	glm::vec3 tv3( glm::project(
		glm::vec3( objx, objy, objz ), toGLMmat4( modelMatrix ), toGLMmat4( projMatrix ),
		glm::vec4( viewport[0], viewport[1], viewport[2], viewport[3] ) ) );

	if ( NULL != winx )
		*winx = tv3.x;

	if ( NULL != winy )
		*winy = tv3.y;

	if ( NULL != winz )
		*winz = tv3.z;

	return GL_TRUE;
}

int RendererGLShader::unProject( float winx, float winy, float winz, const float modelMatrix[16],
								 const float projMatrix[16], const int viewport[4], float* objx,
								 float* objy, float* objz ) {
	glm::vec3 tv3( glm::unProject(
		glm::vec3( winx, winy, winz ), toGLMmat4( modelMatrix ), toGLMmat4( projMatrix ),
		glm::vec4( viewport[0], viewport[1], viewport[2], viewport[3] ) ) );

	if ( NULL != objx )
		*objx = tv3.x;

	if ( NULL != objy )
		*objy = tv3.y;

	if ( NULL != objz )
		*objz = tv3.z;

	return GL_TRUE;
}

}} // namespace EE::Graphics
