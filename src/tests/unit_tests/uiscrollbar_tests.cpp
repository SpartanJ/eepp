#include "utest.h"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;

// Stylesheets select the step buttons by tag, so each tag must name the button's position.
UTEST( UIScrollBar, HorizontalStepButtonTagsMatchTheirPosition ) {
	UIApplication app(
		WindowSettings( 400, 300, "eepp - ScrollBar Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* scene = app.getUI();

	auto checkButtons = [&]( UIScrollBar* bar ) {
		bar->setScrollBarStyle( UIScrollBar::TwoButtons );
		bar->setSize( 200, 16 );
		scene->update( Time::Zero );
		UIWidget* left = bar->findByTag( "scrollbar::btnleft" );
		UIWidget* right = bar->findByTag( "scrollbar::btnright" );
		ASSERT_TRUE( left != nullptr && right != nullptr );
		EXPECT_LT( left->getPosition().x, right->getPosition().x );
	};

	auto* created = UIScrollBar::NewHorizontal();
	created->setParent( scene->getRoot() );
	checkButtons( created );

	auto* switched = UIScrollBar::NewVertical();
	switched->setParent( scene->getRoot() );
	switched->setOrientation( UIOrientation::Horizontal );
	checkButtons( switched );
}
