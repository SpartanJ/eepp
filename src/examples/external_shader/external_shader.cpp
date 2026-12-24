#include <eepp/core/memorymanager.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/blendmode.hpp>
#include <eepp/graphics/primitivetype.hpp>
#include <eepp/graphics/renderer/opengl.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/shader.hpp>
#include <eepp/graphics/shaderprogram.hpp>
#include <eepp/math/math.hpp>
#include <eepp/math/vector2.hpp>
#include <eepp/math/vector3.hpp>
#include <eepp/system/color.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/time.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Math;
using namespace EE::System;
using namespace EE::Window;

/// This example is based on the WebGL demo from http://minimal.be/lab/fluGL/
namespace Demo_ExternalShader {

#if defined( EE_ARM ) || EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
static Float sqrt_approx[20001];
#endif

static constexpr Uint32 ParticlesNum = 30000;

struct ExampleState {
	EE::Window::Window* win{ nullptr };
	Input* input{ nullptr };
	ShaderProgramPtr shaderProgram;
	bool shadersSupported{ false };
	Float halfWidth{ 0 };
	Float halfHeight{ 0 };
	Float aspectRatio{ 0 };
	std::vector<Vector3ff> vertices{ ParticlesNum };
	std::vector<Vector3ff> velocities{ ParticlesNum };
	std::vector<ColorAf> colors{ ParticlesNum };
};

void videoResize( ExampleState& state, EE::Window::Window* ) {
	auto* win = state.win;
	auto& shaderProgram = state.shaderProgram;
	/// Video Resize event will re-setup the 2D projection and states, so we must rebuild them.
	state.aspectRatio = (Float)win->getWidth() / (Float)win->getHeight();
	state.halfWidth = (Float)win->getWidth() / 2;
	state.halfHeight = (Float)win->getHeight() / 2;

	float fieldOfView = 30.0;
	float nearPlane = 1.0;
	float farPlane = 10000.0;
	float top = nearPlane * eetan( fieldOfView * EE_PI_360 );
	float bottom = -top;
	float right = top * state.aspectRatio;
	float left = -right;

	float a = ( right + left ) / ( right - left );
	float b = ( top + bottom ) / ( top - bottom );
	float c = ( farPlane + nearPlane ) / ( farPlane - nearPlane );
	float d = ( 2 * farPlane * nearPlane ) / ( farPlane - nearPlane );
	float x = ( 2 * nearPlane ) / ( right - left );
	float y = ( 2 * nearPlane ) / ( top - bottom );

	float perspectiveMatrix[16] = { x, 0, a, 0, 0, y, b, 0, 0, 0, c, d, 0, 0, -1, 0 };

	/// Load the our default projection
	GLi->matrixMode( GL_PROJECTION );
	GLi->loadMatrixf( perspectiveMatrix );
	GLi->matrixMode( GL_MODELVIEW );

	/// eepp enables some client states by default, and textures by default
	GLi->disable( GL_TEXTURE_2D );
	GLi->disableClientState( GL_TEXTURE_COORD_ARRAY );

	/// GL_VERTEX_ARRAY and GL_COLOR_ARRAY are needed, so we keep them enabled
	GLi->enableClientState( GL_VERTEX_ARRAY );
	GLi->enableClientState( GL_COLOR_ARRAY );

	/// Reset the default blend func ( by default eepp use BlendMode::Alpha() )
	BlendMode::setMode( BlendMode::Add() );

	/// Set the line width
	GLi->lineWidth( 2 );

	if ( state.shadersSupported ) {
		/// Rebind the Shader
		shaderProgram->bind();

		/// If you want to use the programmable-pipeline renderer you'll need to set up the
		/// projection and modelview matrix manually. Or if you want to use another name to the
		/// projection matrix or the modelview matrix ( eepp programmable-pipeline use
		/// dgl_ProjectionMatrix and dgl_ModelViewMatrix by default.
		if ( GLv_2 == GLi->version() ) {
			shaderProgram->setUniformMatrix( "dgl_ProjectionMatrix", perspectiveMatrix );

			/// Get the identity matrix and set it to the modelview matrix
			float modelMatrix[16];
			GLi->loadIdentity();
			GLi->getCurrentMatrix( GL_MODELVIEW_MATRIX, modelMatrix );

			shaderProgram->setUniformMatrix( "dgl_ModelViewMatrix", modelMatrix );
		}
	}
}

} // namespace Demo_ExternalShader
using namespace Demo_ExternalShader;

void mainLoop( ExampleState& state ) {
	auto* win = state.win;
	auto* imp = state.input;
	auto& vertices = state.vertices;
	auto& velocities = state.velocities;
	auto& colors = state.colors;
	const Float aspectRatio = state.aspectRatio;
	win->clear();

	imp->update();

	if ( imp->isKeyDown( KEY_ESCAPE ) ) {
		win->close();
	}

	if ( imp->isKeyUp( KEY_F ) ) {
		if ( win->isWindowed() ) {
			win->setSize( win->getDesktopResolution().getWidth(),
						  win->getDesktopResolution().getHeight(), false );
		} else {
			win->setSize( 960, 640, true );
			win->centerToDisplay();
		}
	}

	Float p;
	Vector2f mf = imp->getMousePos().asFloat();
	Float tratio = state.halfWidth / state.halfHeight;
	Float touchX = ( mf.x / state.halfWidth - 1 ) * tratio;
	Float touchY = -( mf.y / state.halfHeight - 1 );
	bool touch = imp->isMouseLeftPressed();

	for ( Uint32 i = 0; i < ParticlesNum; i += 2 ) {
		// copy old positions
		vertices[i].x = vertices[i + 1].x;
		vertices[i].y = vertices[i + 1].y;

		// inertia
		velocities[i].x *= velocities[i].z;
		velocities[i].y *= velocities[i].z;

		// horizontal
		p = vertices[i + 1].x;
		p += velocities[i].x;

		if ( p < -aspectRatio ) {
			p = -aspectRatio;
			velocities[i].x = eeabs( velocities[i].x );
		} else if ( p > aspectRatio ) {
			p = aspectRatio;
			velocities[i].x = -eeabs( velocities[i].x );
		}
		vertices[i + 1].x = p;

		// vertical
		p = vertices[i + 1].y;
		p += velocities[i].y;
		if ( p < -aspectRatio ) {
			p = -aspectRatio;
			velocities[i].y = eeabs( velocities[i].y );
		} else if ( p > aspectRatio ) {
			p = aspectRatio;
			velocities[i].y = -eeabs( velocities[i].y );
		}
		vertices[i + 1].y = p;

		if ( touch ) {
			Float dx = touchX - vertices[i].x;
			Float dy = touchY - vertices[i].y;
			Float distance = dx * dx + dy * dy;

#if !defined( EE_ARM ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
			Float d = eesqrt( distance );
#else
			Float d = sqrt_approx[(Int32)( distance * 1000 )];
#endif

			if ( d < 2.f ) {
				if ( d < 0.03f ) {
					vertices[i + 1].x = Math::randf( -1, 1 ) * aspectRatio;
					vertices[i + 1].y = Math::randf( -1, 1 );
					velocities[i].x = 0;
					velocities[i].y = 0;
				} else {
					dx /= d;
					dy /= d;
					d = ( 2 - d ) * 0.5;
					d *= d;
					velocities[i].x += dx * d * .01;
					velocities[i].y += dy * d * .01;
				}
			}
		}
	}

	/// VertexPointer assigns values by default to the attribute "dgl_Vertex"
	/// TextureCoordPointer to "dgl_MultiTexCoord0"
	GLi->vertexPointer( 3, GL_FLOAT, sizeof( Vector3ff ), reinterpret_cast<char*>( &vertices[0] ),
						ParticlesNum * sizeof( float ) * 3 );

	/// ColorPointer to "dgl_FrontColor"
	GLi->colorPointer( 4, GL_FP, sizeof( ColorAf ), reinterpret_cast<char*>( &colors[0] ),
					   ParticlesNum * sizeof( Float ) * 4 );

	/// Draw the lines
	GLi->drawArrays( PRIMITIVE_LINES, 0, ParticlesNum );

	/// Stop the simulation if the window is not visible
	while ( !win->isVisible() && win->isOpen() ) {
		imp->update(); /// To get the real state of the window you need to update the window input
		Sys::sleep( Milliseconds( 100 ) );
	}

	win->display();
}

static int run() {
	ExampleState state;
	auto& win = state.win;
	auto& shaderProgram = state.shaderProgram;
	auto& vertices = state.vertices;
	auto& velocities = state.velocities;
	auto& colors = state.colors;
	win = Engine::instance()->createWindow( WindowSettings( 960, 640, "eepp - External Shaders" ),
											ContextSettings( true ) );

	if ( !win->isOpen() )
		return EXIT_FAILURE;

	/// This will work without shaders too
	state.shadersSupported = GLi->shadersSupported();

	state.input = win->getInput();

	/// We really don't need shaders for this, but the purpose of the example is to show how to
	/// work with external shaders
	if ( state.shadersSupported ) {
		/// Disable the automatic shader conversion from fixed-pipeline to programmable-pipeline
		Shader::ensure( false );

		std::string fs( "#ifdef GL_ES\n\
				precision highp float;\n\
				#endif\n\
				varying	vec4 dgl_Color;\n\
				void main() { gl_FragColor = dgl_Color; }" );

		std::string vs( "#ifdef GL_ES\n\
				precision highp float;\n\
				#endif\n\
				attribute vec3 dgl_Vertex;\n\
				attribute vec4 dgl_FrontColor;\n\
				varying	vec4 dgl_Color;\n\
				uniform mat4 dgl_ProjectionMatrix;\n\
				uniform mat4 dgl_ModelViewMatrix;\n\
				void main()	{\n\
					dgl_Color	= dgl_FrontColor;\n\
					gl_Position = dgl_ProjectionMatrix * dgl_ModelViewMatrix * vec4(dgl_Vertex, 1.0);\n\
				}" );

		/// Since fixed-pipeline OpenGL use gl_FrontColor for glColorPointer, we need to replace
		/// the color attribute This is all to show how it works, in a real world scenario, you
		/// will choose to work fixed-pipeline or programmable-pipeline.
		if ( GLi->version() == GLv_2 ) {
			String::replaceAll( fs, "gl_FragColor = dgl_Color", "gl_FragColor = gl_FrontColor" );
		}

		/// Create the new shader program
		shaderProgram = ShaderProgram::New( vs.c_str(), vs.size(), fs.c_str(), fs.size() );
	}

	/// Set the projection
	videoResize( state, win );

	/// Push a window resize callback the reset the projection when needed
	win->pushResizeCallback(
		[&state]( EE::Window::Window* window ) { videoResize( state, window ); } );

	Uint32 i;

	for ( i = 0; i < ParticlesNum; i++ ) {
		vertices[i] = Vector3ff( 0, 0, 1.83f );
		velocities[i] = Vector3ff( ( Math::randf() * 2 - 1 ) * .05f,
								   ( Math::randf() * 2 - 1 ) * .05f, .93f + Math::randf() * .02f );
		colors[i] = ColorAf( Math::randf() * 0.5f, 0.1f, 0.8f, 0.5f );
	}

/** Optimized for ARM ( pre-cache sqrt ) */
#if defined( EE_ARM ) || EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	Float tFloat = 0;
	for ( int i = 0; i <= 20000; i++ ) {
		sqrt_approx[i] = eesqrt( tFloat );
		tFloat += 0.001;
	}
#endif

	win->runMainLoop( [&state] { mainLoop( state ); } );

	return EXIT_SUCCESS;
}

EE_MAIN_FUNC int main( int, char*[] ) {
	int result = run();

	Engine::destroySingleton();

	MemoryManager::showResults();

	return result;
}
