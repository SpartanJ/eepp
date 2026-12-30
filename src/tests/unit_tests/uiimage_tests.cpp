#include "utest.h"

#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/sprite.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uihtmlimage.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uisprite.hpp>
#include <eepp/ui/uitextureregion.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::UI;
using namespace EE::Window;

// The alpha of the tint and the opacity are separate values that multiply when drawing.
UTEST( UIImage, TintAndOpacityAreIndependent ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Image Tint Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* ui = app.getUI();
	Image white( 20u, 20u, 4u, Color::White );
	TexturePtr texture = TextureFactory::instance()->loadFromPixels(
		white.getPixelsPtr(), white.getWidth(), white.getHeight(), white.getChannels() );
	ASSERT_TRUE( texture != nullptr );

	auto* image = UIImage::New();
	image->setDrawable( texture );
	auto* html = UIHTMLImage::New();
	html->setDrawable( texture );
	auto* region = UITextureRegion::New();
	TextureRegionPtr textureRegion = TextureRegion::New( texture );
	region->setTextureRegion( textureRegion.get() );
	auto* sprite = UISprite::New();
	sprite->setSprite( Sprite::New( textureRegion.get() ) );

	const Color tint( 255, 0, 0, 128 );
	const auto getTint = [&]( UIWidget* widget ) {
		return widget == image	  ? image->getColor()
			   : widget == html	  ? html->getColor()
			   : widget == region ? region->getColor()
								  : sprite->getColor();
	};
	const auto setTint = [&]( UIWidget* widget, const Color& color ) {
		if ( widget == image )
			image->setColor( color );
		else if ( widget == html )
			html->setColor( color );
		else if ( widget == region )
			region->setColor( color );
		else
			sprite->setColor( color );
	};

	std::vector<UIWidget*> widgets{ image, html, region, sprite };
	for ( size_t i = 0; i < widgets.size(); i++ ) {
		UIWidget* widget = widgets[i];
		widget->setParent( ui->getRoot() );
		widget->setPixelsPosition( 40.f * i, 10 );
		widget->setPixelsSize( 20, 20 );
		setTint( widget, tint );
		EXPECT_EQ( 255.f, widget->getAlpha() );
		widget->setAlpha( 127.5f );
		EXPECT_TRUE( tint == getTint( widget ) );
		setTint( widget, Color::White );
		EXPECT_EQ( 127.5f, widget->getAlpha() );
		setTint( widget, tint );
	}
	ui->flushDirtyStyleAndLayout();

	const auto redAt = [&]( UIWidget* widget ) {
		app.getWindow()->setClearColor( RGB( 0, 0, 0 ) );
		app.getWindow()->clear();
		ui->getRoot()->setBackgroundColor( Color::Black );
		SceneManager::instance()->draw();
		GlobalBatchRenderer::instance()->draw();
		const Vector2f pos( widget->getPixelsPosition() );
		return (int)app.getWindow()->getFrontBufferImage().getPixel( pos.x + 10, pos.y + 10 ).r;
	};
	for ( UIWidget* widget : widgets ) {
		EXPECT_NEAR( 64, redAt( widget ), 2 );
		EXPECT_TRUE( tint == getTint( widget ) );
		widget->setAlpha( 255 );
		EXPECT_NEAR( 128, redAt( widget ), 2 );
		setTint( widget, Color( 255, 0, 0, 255 ) );
		EXPECT_NEAR( 255, redAt( widget ), 2 );
	}
}

UTEST( UIImage, StyledTintAndOpacityAreIndependent ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Styled Image Tint Test", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* ui = app.getUI();
	UIWidget* root = ui->loadLayoutFromString( R"xml(
		<vbox>
			<style>
			#a { tint: #FF000080; opacity: 0.5; }
			#b { opacity: 0.5; tint: #FF000080; }
			#b:disabled { opacity: 1; }
			#button { opacity: 0.5; tint: #FF000080; }
			</style>
			<image id="a" /><image id="b" /><pushbutton id="button" text="Button" />
		</vbox>
	)xml" );
	ui->flushDirtyStyleAndLayout();
	const Color tint( 255, 0, 0, 128 );
	for ( const char* id : { "#a", "#b" } ) {
		auto* image = root->querySelector( id )->asType<UIImage>();
		EXPECT_NEAR( 127.5f, image->getAlpha(), 0.5f );
		EXPECT_TRUE( tint == image->getColor() );
	}
	auto* b = root->querySelector( "#b" )->asType<UIImage>();
	b->setEnabled( false );
	ui->flushDirtyStyleAndLayout();
	EXPECT_EQ( 255.f, b->getAlpha() );
	EXPECT_TRUE( tint == b->getColor() );

	// An icon created later takes both from its button.
	auto* button = root->querySelector( "#button" )->asType<UIPushButton>();
	ASSERT_FALSE( button->hasIcon() );
	EXPECT_NEAR( 127.5f, button->getIcon()->getAlpha(), 0.5f );
	EXPECT_TRUE( tint == button->getIcon()->getColor() );
}
