#include "utest.h"
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;

static Float iconHeightAt( UISceneNode* scene, Float sizeDp ) {
	return scene->findIcon( "folder" )
		->createDrawableDp( sizeDp, scene->getPixelDensity() )
		->getPixelsSize()
		.getHeight();
}

// Icons set by name are rasterized for the space they get, which is often known only after the
// icon attribute was read, and they follow later size changes.
UTEST( UIIconSizing, ImageIconByNameFollowsItsSize ) {
	UIApplication app(
		WindowSettings( 400, 300, "eepp - Icon Sizing Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString(
		R"xml(<Image id="img" icon="folder" layout_width="32dp" layout_height="32dp" />)xml" );
	ASSERT_TRUE( root != nullptr );
	scene->update( Time::Zero );
	auto* image = root->asType<UIImage>();
	ASSERT_TRUE( image->getDrawable() != nullptr );
	EXPECT_NEAR( image->getDrawable()->getPixelsSize().getHeight(), iconHeightAt( scene, 32 ),
				 0.5f );
	EXPECT_TRUE( static_cast<UIWidget*>( image )->getPropertyString( std::string( "icon" ) ) ==
				 "folder" );

	image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	image->setSize( 48, 48 );
	scene->update( Time::Zero );
	ASSERT_TRUE( image->getDrawable() != nullptr );
	EXPECT_NEAR( image->getDrawable()->getPixelsSize().getHeight(), iconHeightAt( scene, 48 ),
				 0.5f );

	// A drawable set directly replaces the named icon.
	image->setDrawable( DrawablePtr{} );
	EXPECT_TRUE( static_cast<UIWidget*>( image )->getPropertyString( std::string( "icon" ) ) ==
				 "" );
	image->setSize( 24, 24 );
	scene->update( Time::Zero );
	EXPECT_TRUE( image->getDrawable() == nullptr );
}

UTEST( UIIconSizing, PushButtonIconSizeIsAppliedAndReadable ) {
	UIApplication app(
		WindowSettings( 400, 300, "eepp - Icon Sizing Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString(
		R"xml(<PushButton id="btn" text="Open" icon="folder" icon-size="20dp" />)xml" );
	ASSERT_TRUE( root != nullptr );
	scene->update( Time::Zero );
	auto* button = root->asType<UIPushButton>();
	ASSERT_TRUE( button->getIcon()->getDrawable() != nullptr );
	EXPECT_NEAR( button->getIcon()->getDrawable()->getPixelsSize().getHeight(),
				 iconHeightAt( scene, 20 ), 0.5f );
	EXPECT_TRUE( static_cast<UIWidget*>( button )->getPropertyString(
					 std::string( "icon-size" ) ) == "20dp" );
	EXPECT_TRUE( static_cast<UIWidget*>( button )->getPropertyString( std::string( "icon" ) ) ==
				 "folder" );

	// The image keeps the button's size: growing the button does not resize a fixed-size icon.
	button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	button->setSize( 200, 60 );
	scene->update( Time::Zero );
	EXPECT_NEAR( button->getIcon()->getDrawable()->getPixelsSize().getHeight(),
				 iconHeightAt( scene, 20 ), 0.5f );

	// A drawable set directly replaces the named icon.
	button->setIcon( DrawablePtr{} );
	EXPECT_TRUE( static_cast<UIWidget*>( button )->getPropertyString( std::string( "icon" ) ) ==
				 "" );
}

UTEST( UIIconSizing, LateIconFitsBetweenPaddingAndCaption ) {
	UIApplication app(
		WindowSettings( 400, 300, "eepp - Late Icon Layout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	auto* scene = app.getUI();
	scene->setStyleSheet( "pushbutton { padding: 8dp; tint: #123456; } "
						  "pushbutton::icon { min-size: 18dp 18dp; margin-right: 4dp; }" );
	auto* button = UIPushButton::New();
	button->unsetFlags( UI_AUTO_SIZE );
	button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	button->setSize( 200, 40 );
	button->setHorizontalAlignment( UIHorizontalAlignment::Left );
	button->setText( "Open" );
	scene->flushDirtyStyleAndLayout();
	ASSERT_FALSE( button->hasIcon() );

	button->setIcon( DrawablePtr( Graphics::RectangleDrawable::New( {}, Sizef( 10, 10 ) ) ) );
	auto* icon = button->getIcon();
	EXPECT_EQ( icon->getPixelsSize().x, 18.f );
	EXPECT_EQ( icon->getPixelsPosition().x, 8.f );
	EXPECT_EQ( button->getTextView()->getPixelsPosition().x, 30.f );
}
