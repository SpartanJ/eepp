#include "utest.h"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistackwidget.hpp>
#include <eepp/ui/uitabwidget.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;

// Pages fill their container even when they would otherwise wrap their content.
UTEST( UIPageContainers, TabWidgetPagesFillTheContainer ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Tab Pages Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString( R"xml(
<TabWidget id="tabs" layout_width="400dp" layout_height="300dp">
	<TextView id="first" text="First page" />
	<TextView id="second" text="Second page" />
	<Tab text="First" owns="first" />
	<Tab text="Second" owns="second" />
</TabWidget>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	scene->update( Time::Zero );
	auto* tabs = root->asType<UITabWidget>();
	const Sizef container = tabs->getContainerNode()->getSize();
	EXPECT_GT( container.getWidth(), 300.f );
	UIWidget* first = root->find( "first" )->asType<UIWidget>();
	EXPECT_TRUE( first->getSize() == container );

	tabs->setTabSelected( 1 );
	scene->update( Time::Zero );
	EXPECT_TRUE( root->find( "second" )->asType<UIWidget>()->getSize() == container );
}

UTEST( UIPageContainers, StackWidgetPagesFillTheStack ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Stack Pages Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString( R"xml(
<StackWidget id="stack" layout_width="400dp" layout_height="300dp">
	<TextView id="first" text="First page" />
	<TextView id="second" text="Second page" />
</StackWidget>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	scene->update( Time::Zero );
	auto* stack = root->asType<UIStackWidget>();
	EXPECT_TRUE( root->find( "first" )->asType<UIWidget>()->getSize() == stack->getSize() );

	stack->setActiveWidget( root->find( "second" )->asType<UIWidget>() );
	scene->update( Time::Zero );
	EXPECT_TRUE( root->find( "second" )->asType<UIWidget>()->getSize() == stack->getSize() );
}
