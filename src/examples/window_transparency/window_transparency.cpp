#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <fstream>
#include <string_view>
#include <vector>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::Window;
using NativeWindow = EE::Window::Window;

namespace {

struct Options {
	GraphicsLibraryVersion renderer{ GLv_3CP };
	Uint32 samples{ 0 };
	bool check{ false };
	bool decorated{ false };
	bool fbo{ false };
	bool shared{ true };
	bool single{ false };
	bool transparentFirst{ false };
	const char* dump{ nullptr };
};

class TransparencyProbe {
  public:
	static bool pixel( NativeWindow& window, const char* label, int x, int y,
					   std::array<Uint8, 4> expected ) {
		std::array<Uint8, 4> actual{};
		FrameReadback read;
		read.pixels = actual.data();
		read.size = { 1, 1 };
		read.stride = actual.size();
		read.position = { x, static_cast<int>( window.getHeight() ) - 1 - y };
		read.format = FramePixelFormat::RGBA32;
		bool ok = window.readFrameBuffer( read );
		for ( size_t i = 0; i < actual.size(); ++i )
			ok &= std::abs( int( actual[i] ) - int( expected[i] ) ) <= 2;
		std::printf( "%s %-28s RGBA=%u,%u,%u,%u expected=%u,%u,%u,%u\n", ok ? "PASS" : "FAIL",
					 label, actual[0], actual[1], actual[2], actual[3], expected[0], expected[1],
					 expected[2], expected[3] );
		return ok;
	}

	static void printFormat( NativeWindow& window, const char* name ) {
		const auto* info = window.getWindowInfo();
		const auto& fb = info->Framebuffer;
		std::printf( "%s: GL=%s, renderer=%s, alpha=%u, samples=%u, formatKnown=%d, "
					 "transparentRequested=%d\n",
					 name, GLi->getVersion().c_str(), GLi->getRenderer().c_str(), fb.AlphaBits,
					 fb.Samples, fb.Known,
					 ( info->WindowConfig.Style & WindowStyle::Transparent ) != 0 );
	}

	static bool opaque( NativeWindow& window ) {
		window.setClearColor( RGB( 40, 80, 120 ) );
		window.clear();
		bool ok = pixel( window, "legacy RGB clear", 5, 5, { 40, 80, 120, 255 } );
		window.setClearColor( Color( 50, 100, 150, 64 ) );
		window.clear();
		ok &= pixel( window, "opaque RGBA clear", 5, 5, { 50, 100, 150, 255 } );
		return ok;
	}

	static bool transparent( NativeWindow& window, bool defaultClear ) {
		if ( !defaultClear )
			window.setClearColor( Color( 0, 0, 0, 0 ) );
		window.clear();
		bool ok = pixel( window, "transparent black", 5, 5, { 0, 0, 0, 0 } );
		window.setClearColor( Color( 200, 100, 50, 128 ) );
		window.clear();
		ok &= pixel( window, "premultiplied clear", 5, 5, { 100, 50, 25, 128 } );
		window.setClearColor( Color( 255, 128, 64, 0 ) );
		window.clear();
		ok &= pixel( window, "zero-alpha nonblack clear", 5, 5, { 0, 0, 0, 0 } );
		window.setClearColor( RGB( 30, 60, 90 ) );
		window.clear();
		ok &= pixel( window, "legacy RGB is opaque", 5, 5, { 30, 60, 90, 255 } );
		window.setClearColor( Color( 0, 0, 0, 0 ) );
		window.clear();
		Primitives p;
		p.setColor( Color( 255, 0, 0, 128 ) );
		p.drawRectangle( Rectf( 10, 10, 80, 80 ) );
		p.setColor( Color( 0, 0, 255, 128 ) );
		p.drawRectangle( Rectf( 40, 40, 110, 110 ) );
		p.setColor( Color::White );
		p.drawRectangle( Rectf( 50, 50, 60, 60 ) );
		GlobalBatchRenderer::instance()->draw();
		ok &= pixel( window, "red at 50%", 20, 20, { 128, 0, 0, 128 } );
		ok &= pixel( window, "blue over red", 45, 45, { 64, 0, 128, 192 } );
		ok &= pixel( window, "opaque white", 55, 55, { 255, 255, 255, 255 } );
		ok &= pixel( window, "untouched hole", 5, 5, { 0, 0, 0, 0 } );
		return ok;
	}

	static bool offscreenFBO( NativeWindow& window ) {
		window.setClearColor( Color( 20, 40, 80, 128 ) );
		auto fbo = FrameBuffer::New( 32, 32, false, false, false, 4, &window );
		if ( !fbo || !fbo->created() || !fbo->getTexture() ) {
			std::puts( "FAIL create RGBA FBO" );
			return false;
		}
		fbo->bind();
		fbo->clear();
		Primitives p;
		p.setColor( Color( 255, 0, 0, 128 ) );
		p.drawRectangle( Rectf( 0, 0, 32, 32 ) );
		GlobalBatchRenderer::instance()->draw();
		// FBO is uniformly red; use a direct read of its center (independent of window height).
		std::array<Uint8, 4> rgba{};
		bool ok = GLi->readPixels( 16, 16, 1, 1, Renderer::PixelFormat::RGBA32, rgba.data(), 4 );
		ok &= std::abs( int( rgba[0] ) - 128 ) <= 2 && rgba[1] == 0 && rgba[2] == 0 &&
			  std::abs( int( rgba[3] ) - 128 ) <= 2;
		std::printf( "%s FBO source-over RGBA=%u,%u,%u,%u\n", ok ? "PASS" : "FAIL", rgba[0],
					 rgba[1], rgba[2], rgba[3] );
		fbo->unbind();
		window.clear();
		ok &= pixel( window, "FBO restores window clear", 5, 5, { 10, 20, 40, 128 } );
		window.setClearColor( Color( 0, 0, 0, 0 ) );
		window.clear();
		// The texture is already premultiplied. The ordinary FBO draw uses Alpha(), which
		// applies alpha twice. Demonstrate this separately rather than changing its semantics.
		fbo->draw( { 0, 0 }, { 32, 32 } );
		GlobalBatchRenderer::instance()->draw();
		ok &= pixel( window, "legacy FBO draw double alpha", 16, 16, { 64, 0, 0, 128 } );
		window.clear();
		const BlendMode premultiplied( BlendMode::Factor::One,
									   BlendMode::Factor::OneMinusSrcAlpha );
		fbo->getTexture()->drawFast( 0, 0, 0, Vector2f::One, Color::White, premultiplied, 32, 32 );
		GlobalBatchRenderer::instance()->draw();
		ok &= pixel( window, "premultiplied FBO composite", 16, 16, { 128, 0, 0, 128 } );
		return ok;
	}

	static bool sceneCache( NativeWindow& window ) {
		auto* scene = UISceneNode::New( &window );
		SceneManager::instance()->add( scene );
		auto* widget = UIWidget::New();
		widget->setParent( scene->getRoot() );
		widget->setSize( 80, 80 );
		widget->setPosition( 10, 10 );
		widget->setBackgroundColor( Color( 255, 0, 0, 128 ) );
		window.setClearColor( Color( 0, 0, 0, 0 ) );
		bool ok = true;
		for ( bool cached : { false, true } ) {
			if ( cached )
				scene->enableFrameBuffer();
			scene->update( Time::Zero );
			window.clear();
			scene->draw();
			GlobalBatchRenderer::instance()->draw();
			ok &= pixel( window, cached ? "scene texture cache" : "direct UI scene", 30, 30,
						 { 128, 0, 0, 128 } );
		}
		scene->disableFrameBuffer();
		widget->setVisible( false );
		auto* uiwin = UIWindow::New();
		uiwin->setWindowFlags( UI_WIN_NO_DECORATION );
		uiwin->setParent( scene->getRoot() );
		uiwin->setSize( 80, 80 );
		uiwin->setPosition( 10, 10 );
		uiwin->setBackgroundColor( Color( 255, 0, 0, 128 ) );
		uiwin->show();
		uiwin->setAlpha( 255 );
		for ( bool cached : { false, true } ) {
			if ( cached )
				uiwin->setWindowFlags( UI_WIN_NO_DECORATION | UI_WIN_FRAME_BUFFER );
			scene->update( Time::Zero );
			window.clear();
			scene->draw();
			GlobalBatchRenderer::instance()->draw();
			ok &= pixel( window, cached ? "UIWindow texture cache" : "direct UIWindow", 30, 30,
						 { 128, 0, 0, 128 } );
		}
		SceneManager::instance()->remove( scene );
		eeDelete( scene );
		return ok;
	}

	static bool lcd( NativeWindow& window, FontTrueType& font ) {
		font.setAntialiasing( FontAntialiasing::Subpixel );
		if ( font.getGlyph( 'M', 24, false, false, 0 ).renderMode != GlyphRenderMode::Subpixel ) {
			std::puts( "SKIP LCD glyph unavailable" );
			return true;
		}
		Text lcdText( "Native alpha LCD", &font, 24 );
		lcdText.setFillColor( Color::White );
		window.setClearColor( Color( 0, 0, 0, 0 ) );
		window.clear();
		lcdText.draw( 8, 10 );
		GlobalBatchRenderer::instance()->draw();
		std::vector<Uint8> pixels( size_t( window.getWidth() ) * window.getHeight() * 4 );
		FrameReadback read;
		read.pixels = pixels.data();
		read.size = window.getSize();
		read.stride = size_t( window.getWidth() ) * 4;
		read.format = FramePixelFormat::RGBA32;
		bool ok = window.readFrameBuffer( read );
		size_t visible = 0, invalid = 0, opaque = 0;
		for ( size_t i = 0; i < pixels.size(); i += 4 ) {
			visible += pixels[i + 3] > 0;
			opaque += pixels[i + 3] >= 250;
			invalid += std::max( { pixels[i], pixels[i + 1], pixels[i + 2] } ) > pixels[i + 3] + 1;
		}
		ok &= visible > 0 && opaque > 0 && invalid == 0;
		std::printf( "%s LCD glyphs use grayscale coverage: visible=%zu opaque=%zu invalid=%zu\n",
					 ok ? "PASS" : "FAIL", visible, opaque, invalid );
		return ok;
	}

	static void reference( NativeWindow& window ) {
		window.setClearColor( RGB( 40, 45, 52 ) );
		window.clear();
		Primitives p;
		for ( int y = 0; y < static_cast<int>( window.getHeight() ); y += 56 ) {
			for ( int x = 0; x < static_cast<int>( window.getWidth() ); x += 56 ) {
				p.setColor( ( ( x + y ) / 56 ) % 2 ? Color( 220, 225, 230 )
												   : Color( 35, 65, 105 ) );
				p.drawRectangle( Rectf( x, y, x + 56, y + 56 ) );
			}
		}
	}

	static void demo( NativeWindow& window, Text& text, const TexturePtr& texture ) {
		window.setClearColor( Color( 0, 0, 0, 0 ) );
		window.clear();
		Primitives p;
		p.setColor( Color( 0, 0, 0, 120 ) );
		p.drawSoftShadow( Rectf( 30, 30, 390, 250 ), { 2, 6 }, 18, 16 );
		p.setColor( Color( 24, 32, 52, 205 ) );
		p.drawRoundedRectangle( Rectf( 30, 30, 390, 250 ), 0, Vector2f::One, 16 );
		p.setColor( Color( 255, 60, 60, 128 ) );
		p.drawRectangle( Rectf( 60, 90, 180, 175 ) );
		p.setColor( Color( 30, 140, 255, 128 ) );
		p.drawRectangle( Rectf( 115, 120, 235, 205 ) );
		p.setColor( Color( 255, 255, 255, 155 ) );
		p.drawRoundedRectangle( Rectf( 260, 95, 352, 180 ), 0, Vector2f::One, 12 );
		if ( texture )
			texture->drawFast( 276, 111, 0, Vector2f::One, Color::White, BlendMode::Alpha(), 60,
							   54 );
		text.draw( 48, 47 );
		GlobalBatchRenderer::instance()->draw();
	}

	static bool render( NativeWindow& window, Text& text, const TexturePtr& texture,
						FrameBufferUniquePtr* target ) {
		if ( !target ) {
			demo( window, text, texture );
			return true;
		}
		if ( !*target )
			*target = FrameBuffer::New( window.getWidth(), window.getHeight(), false, false, false,
										4, &window );
		if ( !*target || !( *target )->created() || !( *target )->getTexture() )
			return false;
		if ( ( *target )->getSize() != window.getSize() )
			( *target )->resize( window.getWidth(), window.getHeight() );
		( *target )->bind();
		demo( window, text, texture );
		( *target )->unbind();
		window.clear();
		const BlendMode premultiplied( BlendMode::Factor::One,
									   BlendMode::Factor::OneMinusSrcAlpha );
		( *target )->getTexture()->drawFast( 0, 0, 0, Vector2f::One, Color::White, premultiplied,
											 window.getWidth(), window.getHeight() );
		GlobalBatchRenderer::instance()->draw();
		return true;
	}

	static bool dump( NativeWindow& window, const char* filename ) {
		std::vector<Uint8> pixels( size_t( window.getWidth() ) * window.getHeight() * 4 );
		FrameReadback read;
		read.pixels = pixels.data();
		read.size = window.getSize();
		read.stride = size_t( window.getWidth() ) * 4;
		read.format = FramePixelFormat::RGBA32;
		if ( !window.readFrameBuffer( read ) )
			return false;
		std::ofstream out( filename, std::ios::binary );
		// PAM stores top-down rows of raw premultiplied RGBA (not straight-alpha PNG).
		out << "P7\nWIDTH " << read.size.x << "\nHEIGHT " << read.size.y
			<< "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
		for ( int y = read.size.y - 1; y >= 0; --y )
			out.write( reinterpret_cast<const char*>( pixels.data() + y * read.stride ),
					   read.stride );
		return out.good();
	}
};

} // namespace

EE_MAIN_FUNC int main( int argc, char** argv ) {
	Options options;
	for ( int i = 1; i < argc; ++i ) {
		std::string_view arg( argv[i] );
		if ( arg == "--check" )
			options.check = true;
		else if ( arg == "--gl2" )
			options.renderer = GLv_2;
		else if ( arg == "--gl3" )
			options.renderer = GLv_3;
		else if ( arg == "--gl3core" )
			options.renderer = GLv_3CP;
		else if ( arg == "--gles2" )
			options.renderer = GLv_ES2;
		else if ( arg == "--msaa" )
			options.samples = 4;
		else if ( arg == "--fbo" )
			options.fbo = true;
		else if ( arg == "--decorated" )
			options.decorated = true;
		else if ( arg == "--single" )
			options.single = true;
		else if ( arg == "--no-worker" )
			options.shared = false;
		else if ( arg == "--transparent-first" )
			options.transparentFirst = true;
		else if ( arg == "--dump" && i + 1 < argc )
			options.dump = argv[++i];
		else {
			std::fprintf( stderr, "Unknown option: %s\n", argv[i] );
			return EXIT_FAILURE;
		}
	}
	if ( !options.shared && !options.single ) {
		std::fputs(
			"--no-worker requires --single: eepp's renderer shares GPU resources across windows.\n",
			stderr );
		return EXIT_FAILURE;
	}
	Engine* engine = Engine::instance();
	const auto context =
		ContextSettings::desktop2D( false, 60, options.samples, options.renderer, options.shared );
	const Uint32 hidden = options.check ? WindowStyle::Hidden : 0;
	WindowSettings refSettings( 600, 440, "eepp opaque reference", WindowStyle::Default | hidden,
								WindowBackend::SDL3, 32, "", 1 );
	WindowSettings alphaSettings(
		420, 280, "eepp transparent proof of concept",
		WindowStyle::Transparent | WindowStyle::Resize | hidden |
			( options.decorated ? WindowStyle::Titlebar : WindowStyle::Borderless ),
		WindowBackend::SDL3, 32, "", 1 );
	NativeWindow* ref = nullptr;
	NativeWindow* alpha = nullptr;
	if ( options.single ) {
		alpha = engine->createWindow( alphaSettings, context );
	} else if ( options.transparentFirst ) {
		alpha = engine->createWindow( alphaSettings, context );
		ref = engine->createWindow( refSettings, context );
	} else {
		ref = engine->createWindow( refSettings, context );
		alpha = engine->createWindow( alphaSettings, context );
	}
	if ( ( !options.single && ( !ref || !ref->isOpen() ) ) || !alpha || !alpha->isOpen() ) {
		std::fprintf( stderr, "Window creation failed\n" );
		Engine::destroySingleton();
		return EXIT_FAILURE;
	}
	bool ok = true;
	if ( ref ) {
		auto binding = engine->makeWindowCurrent( ref );
		TransparencyProbe::printFormat( *ref, "opaque" );
		ok &= TransparencyProbe::opaque( *ref );
	}
	{
		auto binding = engine->makeWindowCurrent( alpha );
		TransparencyProbe::printFormat( *alpha, "transparent" );
		ok &= TransparencyProbe::transparent( *alpha, true );
		ok &= TransparencyProbe::offscreenFBO( *alpha );
		ok &= TransparencyProbe::sceneCache( *alpha );
		alpha->setClearColor( Color( 80, 40, 20, 128 ) );
		// SDL 3.4.22's offscreen EGL pbuffer does not grow on SDL_SetWindowSize.
		// Shrinking keeps all our sample coordinates inside its original backing storage.
		alpha->setSize( 400, 260 );
		alpha->clear();
		ok &=
			TransparencyProbe::pixel( *alpha, "clear survives resize", 5, 5, { 40, 20, 10, 128 } );
	}
	if ( ref ) {
		auto binding = engine->makeWindowCurrent( ref );
		ref->clear();
		ok &= TransparencyProbe::pixel( *ref, "opaque context restored", 5, 5,
										{ 50, 100, 150, 255 } );
	}
	{
		auto binding = engine->makeWindowCurrent( alpha );
		alpha->clear();
		ok &=
			TransparencyProbe::pixel( *alpha, "alpha context restored", 5, 5, { 40, 20, 10, 128 } );
		// Demo objects live only while their owning engine and active window are alive.
		auto font = FontTrueType::New( "transparency-demo", "assets/fonts/DejaVuSansMono.ttf" );
		if ( font && font->loaded() ) {
			ok &= TransparencyProbe::lcd( *alpha, *font );
			font->setAntialiasing( FontAntialiasing::Grayscale );
		} else {
			std::puts( "FAIL demo font unavailable" );
			ok = false;
		}
		Text text;
		text.setFont( font.get() );
		text.setFontSize( 20 );
		text.setString( "Per-pixel alpha" );
		text.setFillColor( Color::White );
		const Uint8 sample[] = { 255, 120, 25,	255, 0,	  255, 120, 128,
								 60,  120, 255, 128, 255, 255, 255, 255 };
		auto texture = TextureFactory::instance()->loadFromPixels( sample, 2, 2, 4 );
		FrameBufferUniquePtr target;
		ok &= TransparencyProbe::render( *alpha, text, texture, options.fbo ? &target : nullptr );
		if ( options.dump )
			ok &= TransparencyProbe::dump( *alpha, options.dump );
		if ( !options.check ) {
			if ( ref )
				ref->setPosition( 80, 80 );
			alpha->setPosition( 150, 140 );
			while ( alpha->isOpen() && ( !ref || ref->isOpen() ) ) {
				engine->updateInput();
				if ( !alpha->isOpen() || alpha->getInput()->isKeyDown( KEY_ESCAPE ) ||
					 ( ref && ( !ref->isOpen() || ref->getInput()->isKeyDown( KEY_ESCAPE ) ) ) )
					break;
				if ( ref ) {
					auto refBinding = engine->makeWindowCurrent( ref );
					TransparencyProbe::reference( *ref );
					ref->display();
				}
				if ( !TransparencyProbe::render( *alpha, text, texture,
												 options.fbo ? &target : nullptr ) ) {
					ok = false;
					break;
				}
				alpha->display();
				Sys::sleep( Milliseconds( 16 ) );
			}
		}
	}
	Engine::destroySingleton();
	return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
