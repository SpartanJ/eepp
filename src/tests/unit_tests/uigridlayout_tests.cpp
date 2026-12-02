#include "utest.h"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uigridlayout.hpp>
#include <eepp/ui/uiscenenode.hpp>

using namespace EE;
using namespace EE::System;
using namespace EE::UI;

// Weighted columns are sized from the grid's own width, not its parent's when only the height
// wraps, and the margins between the columns come out of that width.
UTEST( UIGridLayout, WeightedColumnsUseOwnWidthAndFitTheirMargins ) {
	UIApplication app(
		WindowSettings( 800, 600, "eepp - Grid Layout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );
	UISceneNode* scene = app.getUI();
	UIWidget* root = scene->loadLayoutFromString( R"xml(
<vbox layout_width="600dp" layout_height="match_parent">
	<GridLayout id="grid" layout_width="400dp" layout_height="wrap_content"
				column-mode="weight" column-weight="0.25" column-margin="8dp"
				row-mode="size" row-height="20dp">
		<widget id="a" /><widget id="b" /><widget id="c" /><widget id="d" />
	</GridLayout>
</vbox>
	)xml" );
	ASSERT_TRUE( root != nullptr );
	scene->update( Time::Zero );

	const Float cellWidth = ( 400.f - 3 * 8.f ) / 4.f;
	for ( const char* id : { "a", "b", "c", "d" } ) {
		UIWidget* cell = root->find( id )->asType<UIWidget>();
		EXPECT_NEAR( cell->getSize().getWidth(), cellWidth, 0.01f );
		EXPECT_NEAR( cell->getPosition().y, 0.f, 0.01f );
	}
	EXPECT_NEAR( root->find( "d" )->getPosition().x, 3 * ( cellWidth + 8.f ), 0.01f );
	EXPECT_NEAR( root->find( "grid" )->getSize().getHeight(), 20.f, 0.01f );
}
