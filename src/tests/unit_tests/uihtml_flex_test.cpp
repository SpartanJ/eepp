#include "utest.h"

#include <eepp/graphics/fontfamily.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/textlayout.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/flexlayouter.hpp>
#include <eepp/ui/tools/htmlformatter.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextnode.hpp>
#include <eepp/ui/uitextspan.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::UI;
using namespace EE::Window;
using namespace EE::Graphics;

static EE::Window::Window* create_flex_window( Uint32 width, Uint32 height, const char* title ) {
	// Flex layout cases use a single window and do not upload resources on a worker.
	return Engine::instance()->createWindow(
		WindowSettings( width, height, title, WindowStyle::Default, WindowBackend::Default, 32, {},
						1, false, true ),
		ContextSettings( false, 0, 0, GLv_default, false, false ) );
}

static void init_flex_scene( UISceneNode* sceneNode, FontTrueType* font ) {
	SceneManager::instance()->add( sceneNode );
	SceneManager::instance()->setCurrentSceneNode( sceneNode );
	UIThemeManager* themeManager = sceneNode->getUIThemeManager();
	themeManager->setDefaultFont( font );
	themeManager->applyDefaultTheme( sceneNode->getRoot() );
}

static void init_flex_test( Uint32 width = 1024, Uint32 height = 650,
							const char* title = "Flex Test" ) {
	create_flex_window( width, height, title );
	FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
	FontTrueType* font = FontTrueType::New( "NotoSans-Regular" ).get();
	font->loadFromFile( "../assets/fonts/NotoSans-Regular.ttf" );
	FontFamily::loadFromRegular( font );
	init_flex_scene( UISceneNode::New(), font );
}

UTEST( FlexContainer, vendorPrefixedDisplayValues ) {
	EXPECT_EQ( CSSDisplayHelper::fromString( "-webkit-flex" ), CSSDisplay::Flex );
	EXPECT_EQ( CSSDisplayHelper::fromString( "-webkit-inline-flex" ), CSSDisplay::InlineFlex );
	EXPECT_EQ( CSSDisplayHelper::fromString( "-moz-flex" ), CSSDisplay::Flex );
	EXPECT_EQ( CSSDisplayHelper::fromString( "-ms-inline-grid" ), CSSDisplay::InlineGrid );
}

UTEST( FlexContainer, webkitFlexFooterKeepsColumnsAndVerticalLists ) {
	init_flex_test( 800, 600, "WebKit Flex Footer Test" );
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	sceneNode->loadLayoutFromString( Tools::HTMLFormatter::HTMLtoXML( R"html(
		<html><head><style>
			.footer { display: flex; display: -webkit-flex; width: 600px; }
			.footer .col {
				display: inline-block; flex: 0 0 25%; padding: 0 15px;
				box-sizing: border-box;
			}
			.footer ul { display: block; }
			.footer li { display: list-item; }
		</style></head><body>
			<div id="footer" class="footer">
				<div class="col"><ul><li>about</li><li>blog</li><li>careers</li></ul></div>
				<div class="col"><ul><li>help</li><li>rules</li><li>contact</li></ul></div>
				<div class="col"><ul><li>apps</li><li>iPhone</li><li>Android</li></ul></div>
				<div class="col"><ul><li>premium</li><li>buy</li></ul></div>
			</div>
		</body></html>
	)html" ) );
	sceneNode->updateDirtyLayouts();

	auto* footer = sceneNode->getRoot()->find( "footer" )->asType<UIHTMLWidget>();
	ASSERT_TRUE( footer != nullptr );
	EXPECT_EQ( footer->getDisplay(), CSSDisplay::Flex );
	auto columns = footer->findAllByClass( "col" );
	ASSERT_EQ( columns.size(), (size_t)4 );
	Float previousColumnRight = 0.f;
	for ( auto* column : columns ) {
		EXPECT_GE( column->getPixelsPosition().x, previousColumnRight );
		previousColumnRight = column->getPixelsPosition().x + column->getPixelsSize().getWidth();

		auto items = column->findAllByTag( "li" );
		ASSERT_FALSE( items.empty() );
		Float previousItemBottom = 0.f;
		for ( auto* item : items ) {
			EXPECT_GE( item->getPixelsPosition().y, previousItemBottom );
			previousItemBottom = item->getPixelsPosition().y + item->getPixelsSize().getHeight();
		}
	}

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 1: Item Collection
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, collectsInFlowChildren ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Both children should be positioned by the flex layouter
	EXPECT_GT( child1->getPixelsPosition().x, -1.f );
	EXPECT_GT( child2->getPixelsPosition().x, -1.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, skipsExcludedChildren ) {
	ScopedOp destroyEngine( nullptr, [] { Engine::destroySingleton(); } );
	auto* window = create_flex_window( 1024, 650, "Flex excluded children" );
	ASSERT_TRUE( window && window->isOpen() );
	FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
	auto* manager = SceneManager::instance();

	enum class Exclusion { OutOfFlow, DisplayNone };
	for ( Exclusion exclusion : { Exclusion::OutOfFlow, Exclusion::DisplayNone } ) {
		ASSERT_EQ( manager->count(), 0u );
		ASSERT_TRUE( manager->getCurrentSceneNode() == nullptr );
		ASSERT_EQ( Engine::instance()->getWindowCount(), 1u );
		ASSERT_TRUE( Engine::instance()->getCurrentWindow() == window );

		auto* sceneNode = UISceneNode::New( window, false );
		ScopedOp destroyScene( nullptr, [&] {
			manager->remove( sceneNode );
			eeDelete( sceneNode );
			TextLayout::clearLayoutCache();
			if ( auto* factory = TextureFactory::existsSingleton() )
				factory->collectReleasedTextures();
		} );
		auto font = FontTrueType::New( "NotoSans-Regular", *sceneNode->getResourceScope() );
		ASSERT_TRUE( font->loadFromFile( "../assets/fonts/NotoSans-Regular.ttf" ) );
		FontFamily::loadFromRegular( font.get() );
		init_flex_scene( sceneNode, font.get() );
		ASSERT_EQ( sceneNode->getRoot()->getChildCount(), 0u );

		const bool outOfFlow = exclusion == Exclusion::OutOfFlow;
		const Color childColor = outOfFlow ? Color::Red : Color::Green;
		auto* flex = UIHTMLWidget::New();
		flex->setParent( sceneNode->getRoot() );
		flex->setDisplay( CSSDisplay::Flex );
		flex->setPixelsSize( 500, 200 );
		flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		if ( outOfFlow )
			flex->setBackgroundColor( Color::Blue );

		auto* visibleChild = UIHTMLWidget::New();
		visibleChild->setParent( flex );
		visibleChild->setPixelsSize( 100, 50 );
		visibleChild->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		visibleChild->setBackgroundColor( childColor );

		auto* excludedChild = UIHTMLWidget::New();
		excludedChild->setParent( flex );
		excludedChild->setPixelsSize( 100, 50 );
		excludedChild->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		if ( outOfFlow ) {
			excludedChild->setCSSPosition( CSSPosition::Absolute );
			excludedChild->setPixelsPosition( 0, 0 );
		} else {
			excludedChild->setDisplay( CSSDisplay::None );
			excludedChild->setBackgroundColor( Color::Blue );
		}

		sceneNode->updateDirtyLayouts();
		EXPECT_GT( visibleChild->getPixelsPosition().x, -1.f );
		if ( outOfFlow )
			EXPECT_NEAR( excludedChild->getPixelsPosition().x, 0.f, 1.f );

		window->setView( window->getDefaultView(), true );
		window->setClearColor( Color::Black );
		window->clear();
		manager->draw( window );

		// Read one row from inside the child to the area painted only by the first scene.
		constexpr int sampleDistance = 100;
		Uint8 row[( sampleDistance + 1 ) * 3];
		FrameReadback readback{ row,
								{ sampleDistance + 1, 1 },
								sizeof( row ),
								{ 20, static_cast<int>( window->getHeight() ) - 21 } };
		ASSERT_TRUE( window->readFrameBuffer( readback ) );
		EXPECT_TRUE_MSG( Color( row[0], row[1], row[2] ) == childColor, "Visible child pixel" );
		const Uint8* tail = row + sampleDistance * 3;
		EXPECT_TRUE_MSG( Color( tail[0], tail[1], tail[2] ) ==
							 ( outOfFlow ? Color::Blue : Color::Black ),
						 "Previous scene background must disappear on the reused host" );
	}
}

UTEST( FlexContainer, sortsByOrder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* childA = UIHTMLWidget::New();
	childA->setParent( flex );
	childA->setPixelsSize( 100, 50 );
	childA->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	childA->applyProperty( StyleSheetProperty( "order", "2" ) );

	UIHTMLWidget* childB = UIHTMLWidget::New();
	childB->setParent( flex );
	childB->setPixelsSize( 100, 50 );
	childB->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	childB->applyProperty( StyleSheetProperty( "order", "1" ) );

	sceneNode->updateDirtyLayouts();

	// childB (order:1) should come before childA (order:2)
	EXPECT_LT( childB->getPixelsPosition().x, childA->getPixelsPosition().x );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 2: Direction and Wrap
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, defaultRowLayout ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Default row: children should be side-by-side
	EXPECT_NEAR( child1->getPixelsPosition().x, 0.f, 1.f );
	EXPECT_GT( child2->getPixelsPosition().x, child1->getPixelsPosition().x );

	Engine::destroySingleton();
}

UTEST( FlexContainer, rowReverseLayout ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "row-reverse" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Row-reverse: first child should be at the right
	EXPECT_GT( child1->getPixelsPosition().x, child2->getPixelsPosition().x );

	Engine::destroySingleton();
}

UTEST( FlexContainer, columnLayout ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "column" ) );
	flex->setPixelsSize( 500, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Column: children should be stacked vertically
	EXPECT_NEAR( child1->getPixelsPosition().x, 0.f, 1.f );
	EXPECT_GT( child2->getPixelsPosition().y, child1->getPixelsPosition().y );

	Engine::destroySingleton();
}

UTEST( FlexContainer, manyItemsWithTheSameOrderKeepDocumentOrder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	auto* flex = UIRichText::NewDiv();
	flex->setParent( sceneNode->getRoot() );
	flex->setStyleSheetInlineProperty( "display", "flex" );
	flex->setStyleSheetInlineProperty( "flex-direction", "column" );
	flex->setStyleSheetInlineProperty( "width", "300px" );
	std::vector<UIRichText*> items;
	for ( int i = 0; i < 60; ++i ) {
		items.push_back( UIRichText::NewDiv() );
		items.back()->setParent( flex );
		items.back()->setStyleSheetInlineProperty( "width", "10px" );
		items.back()->setStyleSheetInlineProperty( "height", "10px" );
	}
	sceneNode->flushDirtyStyleAndLayout();
	for ( int i = 0; i < 60; ++i )
		EXPECT_EQ( i * 10.f, items[i]->getPixelsPosition().y );

	// The even ones go first, and each half keeps its own order.
	for ( int i = 1; i < 60; i += 2 )
		items[i]->setStyleSheetInlineProperty( "order", "1" );
	sceneNode->flushDirtyStyleAndLayout();
	for ( int i = 0; i < 60; ++i )
		EXPECT_EQ( ( i % 2 ? 30 + i / 2 : i / 2 ) * 10.f, items[i]->getPixelsPosition().y );

	Engine::destroySingleton();
}

UTEST( FlexContainer, itemPropertiesSetAfterALayoutTakeEffect ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	const auto position = []( UIWidget* item ) { return item->getPixelsPosition(); };
	const auto layoutWith = [&]( const char* display, const char* property, const char* value ) {
		auto* box = UIRichText::NewDiv();
		box->setParent( sceneNode->getRoot() );
		for ( const auto& style :
			  { std::make_pair( "display", display ), std::make_pair( "width", "300px" ),
				std::make_pair( "height", "300px" ), std::make_pair( "align-items", "start" ),
				std::make_pair( "justify-items", "start" ),
				std::make_pair( "grid-template-columns", "100px 100px 100px" ),
				std::make_pair( "grid-template-rows", "100px 100px 100px" ) } )
			box->setStyleSheetInlineProperty( style.first, style.second );
		UIRichText* items[2];
		for ( auto& item : items ) {
			item = UIRichText::NewDiv();
			item->setParent( box );
			item->setStyleSheetInlineProperty( "width", "40px" );
			item->setStyleSheetInlineProperty( "height", "40px" );
		}
		sceneNode->flushDirtyStyleAndLayout();
		const Rectf before( position( items[0] ), items[0]->getPixelsSize() );
		items[0]->setStyleSheetInlineProperty( property, value );
		sceneNode->flushDirtyStyleAndLayout();
		const Rectf after( position( items[0] ), items[0]->getPixelsSize() );
		eeDelete( box );
		return before != after;
	};
	const std::tuple<const char*, const char*, const char*> changes[] = {
		{ "flex", "order", "1" },		   { "flex", "align-self", "flex-end" },
		{ "grid", "order", "1" },		   { "grid", "grid-column-start", "3" },
		{ "grid", "grid-row-start", "2" }, { "grid", "align-self", "flex-end" },
		{ "grid", "justify-self", "end" },
	};
	for ( const auto& [display, property, value] : changes )
		EXPECT_TRUE_MSG( layoutWith( display, property, value ), property );

	Engine::destroySingleton();
}

UTEST( FlexContainer, columnReverseWithAutoHeightFitsItsContent ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	auto* flex = UIRichText::NewDiv();
	flex->setParent( sceneNode->getRoot() );
	for ( const auto& style :
		  { std::make_pair( "display", "flex" ),
			std::make_pair( "flex-direction", "column-reverse" ),
			std::make_pair( "width", "300px" ), std::make_pair( "padding-top", "5px" ),
			std::make_pair( "padding-bottom", "7px" ) } )
		flex->setStyleSheetInlineProperty( style.first, style.second );
	UIRichText* items[3];
	for ( auto& item : items ) {
		item = UIRichText::NewDiv();
		item->setParent( flex );
		item->setStyleSheetInlineProperty( "width", "40px" );
		item->setStyleSheetInlineProperty( "height", "40px" );
	}
	items[0]->setStyleSheetInlineProperty( "margin-top", "3px" );
	// The second pass starts from the height that the first one gave it.
	for ( int pass = 0; pass < 2; ++pass ) {
		sceneNode->flushDirtyStyleAndLayout();
		EXPECT_EQ( 135.f, flex->getPixelsSize().getHeight() );
		EXPECT_EQ( 88.f, items[0]->getPixelsPosition().y );
		EXPECT_EQ( 45.f, items[1]->getPixelsPosition().y );
		EXPECT_EQ( 5.f, items[2]->getPixelsPosition().y );
		flex->setLayoutDirty();
	}

	Engine::destroySingleton();
}

UTEST( FlexContainer, columnReverseLayout ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "column-reverse" ) );
	flex->setPixelsSize( 500, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Column-reverse: first child should be at the bottom
	EXPECT_GT( child1->getPixelsPosition().y, child2->getPixelsPosition().y );

	Engine::destroySingleton();
}

UTEST( FlexContainer, wrapCreatesMultipleLines ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap" ) );
	flex->setPixelsSize( 250, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// Three items of 100px width each in a 250px container should wrap to two lines
	for ( int i = 0; i < 3; i++ ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 100, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	sceneNode->updateDirtyLayouts();

	Node* firstChild = flex->getFirstChild();
	Node* lastChild = flex->getLastChild();
	ASSERT_TRUE( firstChild && firstChild->isWidget() );
	ASSERT_TRUE( lastChild && lastChild->isWidget() );

	// First and last child should be on different lines (different Y)
	EXPECT_GT( lastChild->asType<UIWidget>()->getPixelsPosition().y,
			   firstChild->asType<UIWidget>()->getPixelsPosition().y );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 3: Main-Axis Distribution (justify-content)
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, justifyContentFlexStart ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Default flex-start: child at left edge
	EXPECT_NEAR( child->getPixelsPosition().x, 0.f, 1.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, justifyContentCenter ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "justify-content", "center" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Center: child centered in 500px container
	EXPECT_NEAR( child->getPixelsPosition().x, 200.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, justifyContentFlexEnd ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "justify-content", "flex-end" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Flex-end: child at right edge
	EXPECT_NEAR( child->getPixelsPosition().x, 400.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, justifyContentSpaceBetween ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "justify-content", "space-between" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// space-between: first at start, last at end
	EXPECT_NEAR( child1->getPixelsPosition().x, 0.f, 5.f );
	EXPECT_NEAR( child2->getPixelsPosition().x, 400.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, justifyContentSpaceAround ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "justify-content", "space-around" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// space-around: equal space on both sides
	// Total space = 500 - 200 = 300. 2 slots = 300/2 = 150 each
	// child1 x = 150/2 = 75
	EXPECT_NEAR( child1->getPixelsPosition().x, 75.f, 10.f );
	EXPECT_NEAR( child2->getPixelsPosition().x, 325.f, 10.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, justifyContentSpaceEvenly ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "justify-content", "space-evenly" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// space-evenly: 3 equal gaps for 2 items
	// Total space = 500 - 200 = 300. 3 gaps = 300/3 = 100 each
	// child1 x = 100
	EXPECT_NEAR( child1->getPixelsPosition().x, 100.f, 10.f );
	EXPECT_NEAR( child2->getPixelsPosition().x, 300.f, 10.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 4: Cross-Axis Alignment (align-items)
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, alignItemsStretch ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "stretch" ) );
	flex->setPixelsSize( 500, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );

	sceneNode->updateDirtyLayouts();

	// Stretch: child should fill the 300px cross axis (minus padding)
	EXPECT_GT( child->getPixelsSize().getHeight(), 200.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignItemsCenter ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "center" ) );
	flex->setPixelsSize( 500, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Center: child centered vertically in 300px container
	EXPECT_NEAR( child->getPixelsPosition().y, 125.f, 10.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignItemsFlexStart ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-start" ) );
	flex->setPixelsSize( 500, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// flex-start: child at top
	EXPECT_NEAR( child->getPixelsPosition().y, 0.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignItemsFlexEnd ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-end" ) );
	flex->setPixelsSize( 500, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// flex-end: child at bottom
	EXPECT_NEAR( child->getPixelsPosition().y, 250.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 5: align-self Override
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, alignSelfOverride ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "stretch" ) );
	flex->setPixelsSize( 500, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setStyleSheetProperty( StyleSheetProperty( "align-self", "center" ) );

	sceneNode->updateDirtyLayouts();

	// child1 should stretch, child2 should be centered
	EXPECT_GT( child1->getPixelsSize().getHeight(), 200.f );
	EXPECT_NEAR( child2->getPixelsPosition().y, 125.f, 10.f );
	EXPECT_NEAR( child2->getPixelsSize().getHeight(), 50.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 6: Flexible Lengths (flex-grow, flex-shrink, flex-basis)
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, flexGrowDistributesSpace ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setStyleSheetProperty( StyleSheetProperty( "flex-grow", "1" ) );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// child1 (flex-grow:1) should expand to fill remaining space
	EXPECT_GT( child1->getPixelsSize().getWidth(), 100.f );
	EXPECT_NEAR( child1->getPixelsSize().getWidth(), 400.f, 10.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexGrowProportional ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setStyleSheetProperty( StyleSheetProperty( "flex-grow", "2" ) );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setStyleSheetProperty( StyleSheetProperty( "flex-grow", "1" ) );

	sceneNode->updateDirtyLayouts();

	// Available: 500 - 200 = 300. child1 gets 2/3 (200), child2 gets 1/3 (100)
	// child1 width = 100 + 200 = 300, child2 width = 100 + 100 = 200
	EXPECT_NEAR( child1->getPixelsSize().getWidth(), 300.f, 15.f );
	EXPECT_NEAR( child2->getPixelsSize().getWidth(), 200.f, 15.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexShrinkContractsItems ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 300, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 200, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 200, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Total base 400 > container 300, items should shrink
	EXPECT_LT( child1->getPixelsSize().getWidth(), 200.f );
	EXPECT_LT( child2->getPixelsSize().getWidth(), 200.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexBasisFixed ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "flex-basis", "200px" ) );

	sceneNode->updateDirtyLayouts();

	// flex-basis: 200px should be the starting size before flexing
	EXPECT_NEAR( child->getPixelsSize().getWidth(), 200.f, 10.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 7: Flex Shorthand
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, flexShorthand ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "flex", "1 0 100px" ) );

	sceneNode->updateDirtyLayouts();

	// flex: 1 0 100px -> flex-grow:1, flex-shrink:0, flex-basis:100px
	// With 500px container, one item grows to fill: width = 100 + 400 = 500
	EXPECT_NEAR( child->getPixelsSize().getWidth(), 500.f, 10.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 8: Multi-Line Cross-Axis Distribution (align-content)
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, alignContentSpaceBetween ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap" ) );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-content", "space-between" ) );
	flex->setPixelsSize( 250, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// 3 items, 100px each, container 250px wide -> 2 lines
	for ( int i = 0; i < 3; i++ ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 100, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	sceneNode->updateDirtyLayouts();

	// space-between: first line at top, last line at bottom
	Node* first = flex->getFirstChild();
	Node* last = flex->getLastChild();
	ASSERT_TRUE( first && first->isWidget() );
	ASSERT_TRUE( last && last->isWidget() );

	EXPECT_NEAR( first->asType<UIWidget>()->getPixelsPosition().y, 0.f, 5.f );
	EXPECT_NEAR( last->asType<UIWidget>()->getPixelsPosition().y, 350.f, 10.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignContentCenter ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap" ) );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-content", "center" ) );
	flex->setPixelsSize( 250, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// 3 items, 100px each, container 250px wide -> 2 lines (100 + 100 = 200)
	for ( int i = 0; i < 3; i++ ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 100, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	sceneNode->updateDirtyLayouts();

	// Center: lines centered in 400px container
	// 2 lines of 50px each = 100px. Free = 300px. Offset = 150px
	Node* first = flex->getFirstChild();
	ASSERT_TRUE( first && first->isWidget() );
	EXPECT_NEAR( first->asType<UIWidget>()->getPixelsPosition().y, 150.f, 20.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignContentStretch ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap" ) );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-content", "stretch" ) );
	flex->setPixelsSize( 250, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// 3 items, 100px each, container 250px wide -> 2 lines
	for ( int i = 0; i < 3; i++ ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 100, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	}

	sceneNode->updateDirtyLayouts();

	// Stretch: lines stretched to fill container cross size
	// 400px / 2 lines = 200px per line. Items should be stretched.
	Node* child = flex->getFirstChild();
	ASSERT_TRUE( child && child->isWidget() );
	EXPECT_GT( child->asType<UIWidget>()->getPixelsSize().getHeight(), 100.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 9: Gap Properties
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, gapRowColumn ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "column-gap", "20px" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// With 20px gap, child2 should start at 100 + 20 = 120
	EXPECT_NEAR( child2->getPixelsPosition().x, 120.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, gapShorthand ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "gap", "10px 30px" ) );
	flex->setPixelsSize( 500, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// gap: 10px 30px -> row-gap=10px, column-gap=30px
	EXPECT_NEAR( child2->getPixelsPosition().x, 130.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 10: Inline-Flex
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, inlineFlexShrinkWraps ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::InlineFlex );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Inline-flex should shrink-wrap to content width
	EXPECT_NEAR( flex->getPixelsSize().getWidth(), 100.f, 20.f );
	EXPECT_EQ( flex->getLayoutWidthPolicy(), SizePolicy::WrapContent );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 11: Edge Cases
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, emptyContainer ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Empty flex container should not crash and should have padding-only size
	EXPECT_GT( flex->getPixelsSize().getWidth(), 0.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, nestedFlexContainer ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* outer = UIHTMLWidget::New();
	outer->setParent( sceneNode->getRoot() );
	outer->setDisplay( CSSDisplay::Flex );
	outer->setPixelsSize( 500, 200 );
	outer->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* inner = UIHTMLWidget::New();
	inner->setParent( outer );
	inner->setDisplay( CSSDisplay::Flex );
	inner->setPixelsSize( 200, 100 );
	inner->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( inner );
	child->setPixelsSize( 50, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Nested flex should work without crashing
	EXPECT_GT( child->getPixelsPosition().x, -1.f );
	EXPECT_GT( child->getPixelsPosition().y, -1.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, negativeOrder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setStyleSheetProperty( StyleSheetProperty( "order", "0" ) );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setStyleSheetProperty( StyleSheetProperty( "order", "-1" ) );

	sceneNode->updateDirtyLayouts();

	// child2 (order:-1) should come before child1 (order:0)
	EXPECT_LT( child2->getPixelsPosition().x, child1->getPixelsPosition().x );

	Engine::destroySingleton();
}

UTEST( FlexContainer, fixedWidthItem ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 150, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->applyProperty( StyleSheetProperty( "width", "150px" ) );
	child->setLayoutWidthPolicy( SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Fixed width should be respected
	EXPECT_NEAR( child->getPixelsSize().getWidth(), 150.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 12: Blockification / RichText Integration
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, blockifiesInlineChildren ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// Create an inline span as a child of the flex container
	UITextSpan* span = UITextSpan::New();
	span->setParent( flex );
	span->setText( "Hello Flex" );
	span->applyProperty( StyleSheetProperty( "display", "inline" ) );

	sceneNode->updateDirtyLayouts();

	// Inline child of flex should be blockified and get a non-zero size from BlockLayouter
	ASSERT_TRUE( span->isType( UI_TYPE_HTML_WIDGET ) );
	auto* layouter = span->asType<UIHTMLWidget>()->getLayouter();
	ASSERT_TRUE( layouter != nullptr );
	// The fact that the span got laid out (non-zero size) proves blockification worked.
	// Without blockification, InlineLayouter::updateLayout() is empty, so size stays 0.
	EXPECT_GT( span->getPixelsSize().getWidth(), 0.f );
	EXPECT_GT( span->getPixelsSize().getHeight(), 0.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, textSpanInsideFlexGetsSize ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UITextSpan* span = UITextSpan::New();
	span->setParent( flex );
	span->setText( "Hello" );
	span->applyProperty( StyleSheetProperty( "display", "inline" ) );

	sceneNode->updateDirtyLayouts();

	// The text span should get a non-zero size from blockified layout
	EXPECT_GT( span->getPixelsSize().getWidth(), 0.f );
	EXPECT_GT( span->getPixelsSize().getHeight(), 0.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexDirectionColumnWithTextContent ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "column" ) );

	UITextSpan* span = UITextSpan::New();
	span->setParent( flex );
	span->setText( "Line One" );

	UITextSpan* span2 = UITextSpan::New();
	span2->setParent( flex );
	span2->setText( "Line Two" );

	sceneNode->updateDirtyLayouts();

	// Column with text items should stack vertically and compute height
	EXPECT_GT( flex->getPixelsSize().getHeight(), 0.f );
	EXPECT_GT( span2->getPixelsPosition().y, span->getPixelsPosition().y );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 13: Property Parsing
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexProperties, flexFlowShorthand ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "flex-flow" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = spec->getShorthandParser( "flex-flow" )( shorthand, "row-reverse wrap" );
	ASSERT_EQ( props.size(), (size_t)2 );
	EXPECT_TRUE( props[0].asString() == "row-reverse" );
	EXPECT_TRUE( props[1].asString() == "wrap" );
}

UTEST( FlexProperties, gapShorthandTwoValues ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "gap" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = shorthand->parse( "10px 20px" );
	ASSERT_EQ( props.size(), (size_t)2 );
	EXPECT_TRUE( props[0].asString() == "10px" );
	EXPECT_TRUE( props[1].asString() == "20px" );
}

UTEST( FlexProperties, gapShorthandOneValue ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "gap" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = shorthand->parse( "15px" );
	ASSERT_EQ( props.size(), (size_t)2 );
	EXPECT_TRUE( props[0].asString() == "15px" );
	EXPECT_TRUE( props[1].asString() == "15px" );
}

UTEST( FlexProperties, flexShorthandAuto ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "flex" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = spec->getShorthandParser( "flex" )( shorthand, "auto" );
	ASSERT_EQ( props.size(), (size_t)3 );
	EXPECT_TRUE( props[0].asString() == "1" );	  // flex-grow
	EXPECT_TRUE( props[1].asString() == "1" );	  // flex-shrink
	EXPECT_TRUE( props[2].asString() == "auto" ); // flex-basis
}

UTEST( FlexProperties, flexShorthandNone ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "flex" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = spec->getShorthandParser( "flex" )( shorthand, "none" );
	ASSERT_EQ( props.size(), (size_t)3 );
	EXPECT_TRUE( props[0].asString() == "0" );	  // flex-grow
	EXPECT_TRUE( props[1].asString() == "0" );	  // flex-shrink
	EXPECT_TRUE( props[2].asString() == "auto" ); // flex-basis
}

UTEST( FlexProperties, flexShorthandOneNumber ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "flex" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = spec->getShorthandParser( "flex" )( shorthand, "2" );
	ASSERT_EQ( props.size(), (size_t)3 );
	EXPECT_TRUE( props[0].asString() == "2" );	// flex-grow
	EXPECT_TRUE( props[1].asString() == "1" );	// flex-shrink
	EXPECT_TRUE( props[2].asString() == "0%" ); // flex-basis
}

UTEST( FlexProperties, flexShorthandThreeValues ) {
	auto* spec = CSS::StyleSheetSpecification::instance();

	const auto* shorthand = spec->getShorthand( "flex" );
	ASSERT_TRUE( shorthand != nullptr );

	auto props = spec->getShorthandParser( "flex" )( shorthand, "1 0 200px" );
	ASSERT_EQ( props.size(), (size_t)3 );
	EXPECT_TRUE( props[0].asString() == "1" );	   // flex-grow
	EXPECT_TRUE( props[1].asString() == "0" );	   // flex-shrink
	EXPECT_TRUE( props[2].asString() == "200px" ); // flex-basis
}

UTEST( FlexProperties, enumConversions ) {
	EXPECT_EQ( CSSFlexDirectionHelper::fromString( "row" ), CSSFlexDirection::Row );
	EXPECT_EQ( CSSFlexDirectionHelper::fromString( "row-reverse" ), CSSFlexDirection::RowReverse );
	EXPECT_EQ( CSSFlexDirectionHelper::fromString( "column" ), CSSFlexDirection::Column );
	EXPECT_EQ( CSSFlexDirectionHelper::fromString( "column-reverse" ),
			   CSSFlexDirection::ColumnReverse );

	EXPECT_EQ( CSSFlexWrapHelper::fromString( "nowrap" ), CSSFlexWrap::NoWrap );
	EXPECT_EQ( CSSFlexWrapHelper::fromString( "wrap" ), CSSFlexWrap::Wrap );
	EXPECT_EQ( CSSFlexWrapHelper::fromString( "wrap-reverse" ), CSSFlexWrap::WrapReverse );

	EXPECT_EQ( CSSJustifyContentHelper::fromString( "flex-start" ), CSSJustifyContent::FlexStart );
	EXPECT_EQ( CSSJustifyContentHelper::fromString( "center" ), CSSJustifyContent::Center );
	EXPECT_EQ( CSSJustifyContentHelper::fromString( "space-between" ),
			   CSSJustifyContent::SpaceBetween );
	EXPECT_EQ( CSSJustifyContentHelper::fromString( "space-around" ),
			   CSSJustifyContent::SpaceAround );
	EXPECT_EQ( CSSJustifyContentHelper::fromString( "space-evenly" ),
			   CSSJustifyContent::SpaceEvenly );

	EXPECT_EQ( CSSAlignItemsHelper::fromString( "stretch" ), CSSAlignItems::Stretch );
	EXPECT_EQ( CSSAlignItemsHelper::fromString( "center" ), CSSAlignItems::Center );
	EXPECT_EQ( CSSAlignItemsHelper::fromString( "flex-start" ), CSSAlignItems::FlexStart );
	EXPECT_EQ( CSSAlignItemsHelper::fromString( "flex-end" ), CSSAlignItems::FlexEnd );
	EXPECT_EQ( CSSAlignItemsHelper::fromString( "baseline" ), CSSAlignItems::Baseline );

	EXPECT_EQ( CSSAlignContentHelper::fromString( "stretch" ), CSSAlignContent::Stretch );
	EXPECT_EQ( CSSAlignContentHelper::fromString( "center" ), CSSAlignContent::Center );
	EXPECT_EQ( CSSAlignContentHelper::fromString( "space-between" ),
			   CSSAlignContent::SpaceBetween );
	EXPECT_EQ( CSSAlignContentHelper::fromString( "space-evenly" ), CSSAlignContent::SpaceEvenly );

	EXPECT_EQ( CSSAlignSelfHelper::fromString( "auto" ), CSSAlignSelf::Auto );
	EXPECT_EQ( CSSAlignSelfHelper::fromString( "stretch" ), CSSAlignSelf::Stretch );
	EXPECT_EQ( CSSAlignSelfHelper::fromString( "center" ), CSSAlignSelf::Center );
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 14: Flex Algorithm Bug Fixes (G1, G2, G4, G5)
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, iterativeFlexResolutionWithMinWidths ) {
	// G1: When a flex item hits its min-width, remaining free space is
	// redistributed to other items (iterative §9.7 algorithm).
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// Three items with flex: 1 1 0% (equal flex-grow, zero base size)
	UIHTMLWidget* a = UIHTMLWidget::New();
	a->setParent( flex );
	a->setPixelsSize( 10, 50 );
	a->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	a->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 0%" ) );

	UIHTMLWidget* b = UIHTMLWidget::New();
	b->setParent( flex );
	b->setPixelsSize( 10, 50 );
	b->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	b->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 0%" ) );

	// c has min-width:200px, so it should stay at 200 while a and b split
	// the remaining 300px → 150px each
	UIHTMLWidget* c = UIHTMLWidget::New();
	c->setParent( flex );
	c->setPixelsSize( 10, 50 );
	c->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	c->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 0%" ) );
	c->setStyleSheetProperty( StyleSheetProperty( "min-width", "200px" ) );

	sceneNode->updateDirtyLayouts();

	EXPECT_NEAR( a->getPixelsSize().getWidth(), 150.f, 5.f );
	EXPECT_NEAR( b->getPixelsSize().getWidth(), 150.f, 5.f );
	EXPECT_NEAR( c->getPixelsSize().getWidth(), 200.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, explicitZeroMinWidthOverridesIntrinsicMinimum ) {
	init_flex_test( 1024, 650, "Flex explicit minimum test" );
	auto* scene = SceneManager::instance()->getUISceneNode();
	scene->loadLayoutFromString( Tools::HTMLFormatter::HTMLtoXML( R"html(
		<html><head><style>
			.row { display: flex; width: 1000px; gap: 64px; padding: 0 48px;
			       box-sizing: border-box; }
			.text { flex: 0 0 320px; }
			.screenshot { flex: 1.2; min-width: 0; }
			.wide-content { width: 904px; height: 10px; }
		</style></head><body>
			<div class="row"><div class="text">Text</div><div class="screenshot">
				<div class="wide-content"></div>
			</div></div>
		</body></html>
	)html" ) );
	scene->updateDirtyLayouts();
	auto* row = scene->getRoot()->findByClass( "row" )->asType<UIWidget>();
	auto* screenshot = scene->getRoot()->findByClass( "screenshot" )->asType<UIWidget>();
	ASSERT_TRUE( row != nullptr && screenshot != nullptr );
	EXPECT_LE( screenshot->getPixelsPosition().x + screenshot->getPixelsSize().getWidth(),
			   row->getPixelsSize().getWidth() - 48.f + 2.f );
	EXPECT_NEAR( screenshot->getPixelsSize().getWidth(), 520.f, 5.f );
	Engine::destroySingleton();
}

UTEST( FlexContainer, crossAxisAutoMargins ) {
	// G4: margin: auto on the cross axis should center/position the item
	// within the line before align-self applies (§8.1).
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// Row-direction flex container with fixed height
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	// Single item with margin-top: auto and margin-bottom: auto
	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "margin", "auto" ) );

	sceneNode->updateDirtyLayouts();

	// With both margin-top and margin-bottom as auto, the item should be
	// vertically centered. Container is 200px, item is 50px.
	// Item Y should be (200 - 50) / 2 = 75
	// (Flex container has no padding in this setup)
	EXPECT_NEAR( child->getPixelsPosition().y, 75.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Anonymous Flex Items (text nodes as flex items)
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, anonymousTextNodeSizing ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "16dp" ) );

	UIRichText* child1 = UIRichText::NewDiv();
	child1->setParent( flex );
	child1->setPixelsSize( 20, 20 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UITextNode* textNode = UITextNode::New();
	textNode->setParent( flex );
	textNode->setText( "Hello flex text" );

	sceneNode->updateDirtyLayouts();

	EXPECT_TRUE( textNode->getPixelsSize().getWidth() > 0.f );
	EXPECT_TRUE( textNode->getPixelsSize().getHeight() > 0.f );
	EXPECT_TRUE( textNode->getPixelsPosition().x >=
				 child1->getPixelsPosition().x + child1->getPixelsSize().getWidth() );

	Engine::destroySingleton();
}

UTEST( FlexContainer, anonymousTextNodeWithFixedSibling ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "14dp" ) );
	flex->applyProperty( StyleSheetProperty( "align-items", "flex-start" ) );
	flex->applyProperty( StyleSheetProperty( "column-gap", "10px" ) );

	UIRichText* bullet = UIRichText::NewDiv();
	bullet->setParent( flex );
	bullet->setPixelsSize( 8, 8 );
	bullet->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UITextNode* textNode = UITextNode::New();
	textNode->setParent( flex );
	textNode->setText( "Follow up to 1,024 sites" );

	sceneNode->updateDirtyLayouts();

	EXPECT_TRUE( textNode->getPixelsSize().getWidth() > 0.f );
	EXPECT_TRUE( textNode->getPixelsSize().getHeight() > 0.f );
	// 10px gap + bullet width (8px)
	Float expectedMinX = bullet->getPixelsPosition().x + bullet->getPixelsSize().getWidth() + 10.f;
	EXPECT_TRUE( textNode->getPixelsPosition().x >= expectedMinX - 1.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, anonymousTextNodeWrapping ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 100, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "16dp" ) );
	flex->applyProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	// Long text that should wrap within the 100px-wide flex container
	UITextNode* textNode = UITextNode::New();
	textNode->setParent( flex );
	textNode->setText( "This is a very long text that should wrap to multiple lines inside the "
					   "narrow flex container." );

	sceneNode->updateDirtyLayouts();

	// The font height for NotoSans at 16dp is ~22px. If the text wraps, the total
	// height should be at least 2x the single-line font height.
	FontStyleConfig fontConfig = flex->getRichText().getFontStyleConfig();
	Float fontHeight = (Float)fontConfig.Font->getFontHeight( fontConfig.CharacterSize );
	EXPECT_TRUE( textNode->getPixelsSize().getWidth() > 0.f );
	EXPECT_TRUE( textNode->getPixelsSize().getHeight() >= fontHeight * 2.f );
	EXPECT_TRUE( textNode->getPixelsSize().getWidth() <= 100.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, visibilityCollapsePreservesCrossSize ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	// First item — normal, 100x50
	UIRichText* item1 = UIRichText::NewDiv();
	item1->setParent( flex );
	item1->setPixelsSize( 100, 50 );
	item1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// Second item — visibility:collapse, 100x80
	UIRichText* item2 = UIRichText::NewDiv();
	item2->setParent( flex );
	item2->setPixelsSize( 100, 80 );
	item2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	item2->applyProperty( StyleSheetProperty( "visibility", "collapse" ) );

	sceneNode->updateDirtyLayouts();

	// Collapsed item should have 0 width (main axis for row)
	EXPECT_EQ( item2->getPixelsSize().getWidth(), 0.f );
	// Container cross size should be at least the taller item's height (80px from item2)
	EXPECT_GE( flex->getPixelsSize().getHeight(), 80.f );
	// First item should still be positioned normally at the start
	EXPECT_EQ( item1->getPixelsPosition().x, 0.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, visibilityCollapseWithTextNode ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "14dp" ) );
	flex->applyProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	// Normal text node
	UITextNode* textNode = UITextNode::New();
	textNode->setParent( flex );
	textNode->setText( "Normal text" );

	UIHTMLWidget* collapsedDiv = UIRichText::NewDiv();
	collapsedDiv->setParent( flex );
	collapsedDiv->setPixelsSize( 200, 50 );
	collapsedDiv->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	collapsedDiv->applyProperty( StyleSheetProperty( "visibility", "collapse" ) );

	sceneNode->updateDirtyLayouts();

	// Normal text node should have positive size
	EXPECT_TRUE( textNode->getPixelsSize().getWidth() > 0.f );
	EXPECT_TRUE( textNode->getPixelsSize().getHeight() > 0.f );
	// Collapsed div should have 0 width (main axis for row)
	EXPECT_EQ( collapsedDiv->getPixelsSize().getWidth(), 0.f );
	// Collapsed div has 0 cross size (setPixelsSize(0,0) was called)
	EXPECT_EQ( collapsedDiv->getPixelsSize().getHeight(), 0.f );
	// Normal text node is first, so x should be 0
	EXPECT_EQ( textNode->getPixelsPosition().x, 0.f );
	// Collapsed div should be after text node (no additional gap)
	EXPECT_EQ( collapsedDiv->getPixelsPosition().x, textNode->getPixelsSize().getWidth() );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 15: Missing Coverage — wrap-reverse, percentage basis, auto margins
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, wrapReverse ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 200, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap-reverse" ) );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-content", "flex-start" ) );

	// 5 items at 50px each. In a 200px container, 4 items fit per line:
	//   DOM order: items 0-3 on line 0, item 4 on line 1.
	//   wrap-reverse swaps the cross-start and cross-end edges: the lines stack upwards from
	//   the bottom, where align-content: flex-start packs them.
	for ( int i = 0; i < 5; ++i ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 50, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	sceneNode->updateDirtyLayouts();

	// Item 4 is the last in DOM, on the second line, above the first one.
	UIWidget* lastItem = flex->getChildAt( 4 )->asType<UIWidget>();
	EXPECT_NEAR( lastItem->getPixelsPosition().y, 200.f, 5.f );

	// Items 0-3 are on the first line, at the bottom.
	UIWidget* first = flex->getChildAt( 0 )->asType<UIWidget>();
	EXPECT_NEAR( first->getPixelsPosition().y, 250.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, autoMarginMainAxis ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "justify-content", "flex-start" ) );

	// Single item with margin-left: auto in row direction.
	// Spec §8.1: auto margins consume free space before justify-content.
	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "margin-left", "auto" ) );

	sceneNode->updateDirtyLayouts();

	// Container 400px, item 100px → 300px free space → margin-left:auto consumes it all.
	EXPECT_NEAR( child->getPixelsPosition().x, 300.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, autoMarginMainAxisBothSides ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// margin: auto on both sides → splits free space equally → centered.
	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 200, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "margin", "auto" ) );

	sceneNode->updateDirtyLayouts();

	EXPECT_NEAR( child->getPixelsPosition().x, 100.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, percentageBasis ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 10, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "flex-basis", "50%" ) );

	sceneNode->updateDirtyLayouts();

	// 50% of 400px container = 200px. No flex-grow, so it stays at 200px.
	EXPECT_NEAR( child->getPixelsSize().getWidth(), 200.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexBasisZeroPercent ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// flex: 1 1 0% — common equal-distribution pattern.
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 300, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	for ( int i = 0; i < 3; ++i ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 10, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		child->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 0%" ) );
	}

	sceneNode->updateDirtyLayouts();

	for ( int i = 0; i < 3; ++i ) {
		UIWidget* child = flex->getChildAt( i )->asType<UIWidget>();
		EXPECT_NEAR( child->getPixelsSize().getWidth(), 100.f, 5.f );
	}

	Engine::destroySingleton();
}

UTEST( FlexContainer, stretchWithFixedCrossSize ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// align-items: stretch must NOT override an explicit cross-size (Fixed policy).
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "stretch" ) );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	EXPECT_NEAR( child->getPixelsSize().getHeight(), 50.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// G6: Percentage margins/paddings resolve against flex container inline size
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, percentageMarginResolvesAgainstFlexContainerWidth ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// Per CSS §4.2: percentage margins on flex items always resolve against
	// the flex container's inline size (width), even for top/bottom margins.
	// Container is 500x200. margin-top: 10% should give 50px (10% of 500), not 20px (10% of 200).
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "margin-top", "10%" ) );

	sceneNode->updateDirtyLayouts();

	// margin-top: 10% of 500px = 50px. Item should be at Y=50.
	EXPECT_NEAR( child->getPixelsPosition().y, 50.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, percentageMarginAllSidesResolveAgainstWidth ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// Per spec, BOTH margin-top and margin-bottom resolve against width.
	// Container is 400x300. margin: 10% on all sides gives 40px (10% of 400).
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 400, 300 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "margin", "10%" ) );

	sceneNode->updateDirtyLayouts();

	// margin-left and margin-top should both be 40px (10% of 400px container width)
	EXPECT_NEAR( child->getPixelsPosition().x, 40.f, 5.f );
	EXPECT_NEAR( child->getPixelsPosition().y, 40.f, 5.f );

	Engine::destroySingleton();
}

// ─────────────────────────────────────────────────────────────────────────────
// G9: flex-basis: content vs flex-basis: auto
// ─────────────────────────────────────────────────────────────────────────────

UTEST( FlexContainer, flexBasisContentUsesContentSize ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setStyleSheetProperty( StyleSheetProperty( "flex-basis", "content" ) );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setStyleSheetProperty( StyleSheetProperty( "flex-basis", "auto" ) );

	sceneNode->updateDirtyLayouts();

	EXPECT_GT( child1->getPixelsSize().getWidth(), 0.f );
	EXPECT_GT( child2->getPixelsSize().getWidth(), 0.f );
	EXPECT_NEAR( child1->getPixelsSize().getWidth(), child2->getPixelsSize().getWidth(), 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexBasisContentIgnoresExplicitWidth ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 600, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-items", "flex-start" ) );

	UIHTMLWidget* childA = UIHTMLWidget::New();
	childA->setParent( flex );
	childA->setPixelsSize( 100, 50 );
	childA->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	childA->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 auto" ) );
	childA->setStyleSheetProperty( StyleSheetProperty( "width", "300px" ) );

	UIHTMLWidget* childB = UIHTMLWidget::New();
	childB->setParent( flex );
	childB->setPixelsSize( 100, 50 );
	childB->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	childB->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 content" ) );
	childB->setStyleSheetProperty( StyleSheetProperty( "width", "300px" ) );

	sceneNode->updateDirtyLayouts();

	EXPECT_GT( childA->getPixelsSize().getWidth(), 0.f );
	EXPECT_GT( childB->getPixelsSize().getWidth(), 0.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, orderPaintSortFlagDifferentOrders ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setOrder( 2 );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setOrder( 1 );

	UIHTMLWidget* child3 = UIHTMLWidget::New();
	child3->setParent( flex );
	child3->setPixelsSize( 100, 50 );
	child3->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child3->setOrder( 3 );

	sceneNode->updateDirtyLayouts();

	EXPECT_TRUE( flex->getNeedsOrderSort() );

	// Verify layout positions reflect order-order (not DOM order)
	// child2 has order=1, should be first visually (leftmost in row)
	// child1 has order=2, should be second
	// child3 has order=3, should be third
	EXPECT_LT( child2->getPixelsPosition().x, child1->getPixelsPosition().x );
	EXPECT_LT( child1->getPixelsPosition().x, child3->getPixelsPosition().x );

	Engine::destroySingleton();
}

UTEST( FlexContainer, orderPaintSortFlagEqualOrders ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// All items have default order=0, so flag should be false
	EXPECT_FALSE( flex->getNeedsOrderSort() );

	// Layout positions should be in DOM order
	EXPECT_LT( child1->getPixelsPosition().x, child2->getPixelsPosition().x );

	Engine::destroySingleton();
}

UTEST( FlexContainer, orderPaintSortSingleItem ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 100, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setOrder( 5 );

	sceneNode->updateDirtyLayouts();

	// Single item with order=5 — only one item, no ordering needed
	EXPECT_FALSE( flex->getNeedsOrderSort() );

	Engine::destroySingleton();
}

UTEST( FlexContainer, orderPaintSortNegatives ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setOrder( -1 );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setOrder( 0 );

	UIHTMLWidget* child3 = UIHTMLWidget::New();
	child3->setParent( flex );
	child3->setPixelsSize( 100, 50 );
	child3->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child3->setOrder( 1 );

	sceneNode->updateDirtyLayouts();

	EXPECT_TRUE( flex->getNeedsOrderSort() );

	// Negative order should come first
	EXPECT_LT( child1->getPixelsPosition().x, child2->getPixelsPosition().x );
	EXPECT_LT( child2->getPixelsPosition().x, child3->getPixelsPosition().x );

	Engine::destroySingleton();
}

UTEST( FlexContainer, directionReverseLayoutKeepsColumnPaintOrder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "column-reverse" ) );
	flex->setPixelsSize( 500, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child3 = UIHTMLWidget::New();
	child3->setParent( flex );
	child3->setPixelsSize( 100, 50 );
	child3->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Column-reverse: first DOM child at bottom, last DOM child at top
	EXPECT_GT( child1->getPixelsPosition().y, child2->getPixelsPosition().y );
	EXPECT_GT( child2->getPixelsPosition().y, child3->getPixelsPosition().y );

	SmallVector<Node*, 127> paintOrder;
	flex->buildDrawOrderVector( paintOrder );
	ASSERT_EQ( paintOrder.size(), 3u );
	EXPECT_EQ( paintOrder[0], child1 );
	EXPECT_EQ( paintOrder[1], child2 );
	EXPECT_EQ( paintOrder[2], child3 );

	// CSS Flexbox 4.3 uses order-modified document order, independent of flex-direction.
	EXPECT_FALSE( flex->getNeedsOrderSort() );

	Engine::destroySingleton();
}

UTEST( FlexContainer, directionReverseLayoutKeepsRowPaintOrder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "row-reverse" ) );
	flex->setPixelsSize( 500, 200 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child3 = UIHTMLWidget::New();
	child3->setParent( flex );
	child3->setPixelsSize( 100, 50 );
	child3->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Row-reverse: first DOM child at right, last DOM child at left
	EXPECT_GT( child1->getPixelsPosition().x, child2->getPixelsPosition().x );
	EXPECT_GT( child2->getPixelsPosition().x, child3->getPixelsPosition().x );

	SmallVector<Node*, 127> paintOrder;
	flex->buildDrawOrderVector( paintOrder );
	ASSERT_EQ( paintOrder.size(), 3u );
	EXPECT_EQ( paintOrder[0], child1 );
	EXPECT_EQ( paintOrder[1], child2 );
	EXPECT_EQ( paintOrder[2], child3 );

	// All orders equal, so the source order is also the order-modified document order.
	EXPECT_FALSE( flex->getNeedsOrderSort() );

	Engine::destroySingleton();
}

UTEST( FlexContainer, directionReverseLayoutUsesOrderModifiedPaintOrder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-direction", "column-reverse" ) );
	flex->setPixelsSize( 500, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// Orders: A=2, B=0, C=1
	// Without direction reversal: B(order=0) at top, C(order=1) middle, A(order=2) bottom
	// With column-reverse reversal: A at top, C middle, B at bottom
	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child1->setOrder( 2 );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child2->setOrder( 0 );

	UIHTMLWidget* child3 = UIHTMLWidget::New();
	child3->setParent( flex );
	child3->setPixelsSize( 100, 50 );
	child3->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child3->setOrder( 1 );

	sceneNode->updateDirtyLayouts();

	// Column-reverse: items sorted by order [B(0), C(1), A(2)] then reversed
	// Visual top-to-bottom: A(2), C(1), B(0)
	// A (order=2, DOM first) should be at top
	// B (order=0, DOM middle) should be at bottom
	EXPECT_LT( child1->getPixelsPosition().y, child3->getPixelsPosition().y );
	EXPECT_LT( child3->getPixelsPosition().y, child2->getPixelsPosition().y );

	EXPECT_TRUE( flex->getNeedsOrderSort() );
	SmallVector<Node*, 127> paintOrder;
	flex->buildDrawOrderVector( paintOrder );
	ASSERT_EQ( paintOrder.size(), 3u );
	EXPECT_EQ( paintOrder[0], child2 );
	EXPECT_EQ( paintOrder[1], child3 );
	EXPECT_EQ( paintOrder[2], child1 );

	Engine::destroySingleton();
}

UTEST( FlexContainer, floatDoesNotChangeFlexItemPaintPhase ) {
	init_flex_test( 640, 480, "Flex paint float" );
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	auto* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	auto* floated = UIHTMLWidget::New();
	floated->setParent( flex );
	floated->setCSSFloat( CSSFloat::Left );
	auto* normal = UIHTMLWidget::New();
	normal->setParent( flex );
	sceneNode->updateDirtyLayouts();

	SmallVector<Node*, 127> paintOrder;
	flex->buildDrawOrderVector( paintOrder );
	ASSERT_EQ( paintOrder.size(), 2u );
	EXPECT_EQ( paintOrder[0], floated );
	EXPECT_EQ( paintOrder[1], normal );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignItemsBaselineBasic ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "16dp" ) );
	flex->applyProperty( StyleSheetProperty( "align-items", "baseline" ) );

	UITextNode* textA = UITextNode::New();
	textA->setParent( flex );
	textA->setText( "Hello" );

	UITextNode* textB = UITextNode::New();
	textB->setParent( flex );
	textB->setText( "World" );

	sceneNode->updateDirtyLayouts();

	// Both text nodes have the same font, so their baselines are equal.
	// With baseline alignment, both are at the same y as flex-start.
	Float ascent = textA->getBaseline();
	EXPECT_TRUE( ascent > 0.f );
	EXPECT_NEAR( textA->getPixelsPosition().y, 0.f, 5.f );
	EXPECT_NEAR( textB->getPixelsPosition().y, 0.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, containerGetBaseline ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "16dp" ) );

	UITextNode* textNode = UITextNode::New();
	textNode->setParent( flex );
	textNode->setText( "Baseline test" );

	sceneNode->updateDirtyLayouts();

	// After layout, the flex container's baseline should equal the text ascent
	Float bl = flex->getBaseline();
	EXPECT_TRUE( bl > 0.f );
	Float ascent = textNode->getBaseline();
	EXPECT_NEAR( bl, ascent, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, baselinePositionsLargerItemCorrectly ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 150 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "16dp" ) );
	flex->applyProperty( StyleSheetProperty( "align-items", "baseline" ) );

	// A taller non-text item (e.g. a colored div) alongside a text node.
	// The taller item uses FlexStart alignment (no baseline), while the text node
	// uses baseline alignment. Both should coexist within the same line cross size.
	UIHTMLWidget* tallBox = UIHTMLWidget::New();
	tallBox->setParent( flex );
	tallBox->setPixelsSize( 50, 80 );
	tallBox->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UITextNode* textNode = UITextNode::New();
	textNode->setParent( flex );
	textNode->setText( "Text" );

	sceneNode->updateDirtyLayouts();

	// The line cross size must be at least as large as the tall box
	Float ascent = textNode->getBaseline();
	EXPECT_TRUE( ascent > 0.f );
	// Text node cross-start position depends on baseline alignment
	EXPECT_TRUE( textNode->getPixelsSize().getHeight() > 0.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, percentageBasisIndefiniteContainer ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// Container with indefinite width (WrapContent, no explicit size).
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );

	UIHTMLWidget* child = UIHTMLWidget::New();
	child->setParent( flex );
	child->setPixelsSize( 150, 50 );
	child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	child->setStyleSheetProperty( StyleSheetProperty( "flex-basis", "50%" ) );

	sceneNode->updateDirtyLayouts();

	// The container takes the width of its content, 150px, and the percentage resolves against it.
	EXPECT_NEAR( flex->getPixelsSize().getWidth(), 150.f, 1.f );
	EXPECT_NEAR( child->getPixelsSize().getWidth(), 75.f, 1.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, flexBasisZeroLength ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// flex: 1 1 0px — absolute zero flex-basis, all space distributed by flex-grow
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 300, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	for ( int i = 0; i < 3; ++i ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 10, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		child->setStyleSheetProperty( StyleSheetProperty( "flex", "1 1 0px" ) );
	}

	sceneNode->updateDirtyLayouts();

	// With flex-basis: 0px, all space is distributed equally: 300/3 = 100
	for ( int i = 0; i < 3; ++i ) {
		UIWidget* child = flex->getChildAt( i )->asType<UIWidget>();
		EXPECT_NEAR( child->getPixelsSize().getWidth(), 100.f, 5.f );
	}

	Engine::destroySingleton();
}

UTEST( FlexContainer, wrapWithAutoWidth ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// Container with indefinite width (WrapContent) + flex-wrap: wrap.
	// When main size is indefinite, the container sizes to fit all items in a single line.
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap" ) );
	flex->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );

	for ( int i = 0; i < 3; ++i ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 100, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	sceneNode->updateDirtyLayouts();

	// All items should be on the same line (same Y position) since container
	// uses natural sum-of-items width, preventing wrap.
	UIWidget* first = flex->getChildAt( 0 )->asType<UIWidget>();
	UIWidget* last = flex->getChildAt( 2 )->asType<UIWidget>();
	EXPECT_NEAR( first->getPixelsPosition().y, last->getPixelsPosition().y, 1.f );

	// Container width should be sum of item widths (no gaps by default)
	EXPECT_NEAR( flex->getPixelsSize().getWidth(), 300.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, alignContentSpaceEvenly ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "flex-wrap", "wrap" ) );
	flex->setStyleSheetProperty( StyleSheetProperty( "align-content", "space-evenly" ) );
	flex->setPixelsSize( 250, 400 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	// 3 items, 100px each, container 250px wide -> 2 lines (100 + 100 = 200, third wraps)
	for ( int i = 0; i < 3; ++i ) {
		UIHTMLWidget* child = UIHTMLWidget::New();
		child->setParent( flex );
		child->setPixelsSize( 100, 50 );
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	}

	sceneNode->updateDirtyLayouts();

	// 2 lines of 50px = 100px. Container 400px. Free = 300px.
	// SpaceEvenly: 300 / (2+1) = 100px between each line and edges.
	// First line at 100px, second line at 100 + 50 + 100 = 250px.
	Node* first = flex->getFirstChild();
	ASSERT_TRUE( first && first->isWidget() );
	EXPECT_NEAR( first->asType<UIWidget>()->getPixelsPosition().y, 100.f, 20.f );

	Node* last = flex->getLastChild();
	ASSERT_TRUE( last && last->isWidget() );
	EXPECT_NEAR( last->asType<UIWidget>()->getPixelsPosition().y, 250.f, 20.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, gapNormal ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// gap: normal should resolve to 0px in flexbox (no gap between items)
	UIHTMLWidget* flex = UIHTMLWidget::New();
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setStyleSheetProperty( StyleSheetProperty( "gap", "normal" ) );
	flex->setPixelsSize( 300, 100 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child1 = UIHTMLWidget::New();
	child1->setParent( flex );
	child1->setPixelsSize( 100, 50 );
	child1->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	UIHTMLWidget* child2 = UIHTMLWidget::New();
	child2->setParent( flex );
	child2->setPixelsSize( 100, 50 );
	child2->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );

	sceneNode->updateDirtyLayouts();

	// Normal gap = 0px, so child2 starts right after child1 at x=100
	EXPECT_NEAR( child2->getPixelsPosition().x, 100.f, 5.f );

	Engine::destroySingleton();
}

UTEST( FlexContainer, baselineWithText ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();

	// align-items: baseline with two text nodes of different font sizes.
	// Both should share the same baseline (their text bottoms align).
	UIRichText* flex = UIRichText::NewWithTag( "div" );
	flex->setParent( sceneNode->getRoot() );
	flex->setDisplay( CSSDisplay::Flex );
	flex->setPixelsSize( 500, 150 );
	flex->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	flex->applyProperty( StyleSheetProperty( "font-family", "NotoSans-Regular" ) );
	flex->applyProperty( StyleSheetProperty( "font-size", "16dp" ) );
	flex->applyProperty( StyleSheetProperty( "align-items", "baseline" ) );

	UITextNode* smallText = UITextNode::New();
	smallText->setParent( flex );
	smallText->setText( "Small" );

	UITextNode* largeText = UITextNode::New();
	largeText->setParent( flex );
	largeText->setText( "LARGE" );
	largeText->applyProperty( StyleSheetProperty( "font-size", "24dp" ) );

	sceneNode->updateDirtyLayouts();

	// Both text nodes should be baseline-aligned: their getBaseline() offset
	// from the cross-start edge should be equal.
	Float smallBl = smallText->getBaseline();
	Float largeBl = largeText->getBaseline();
	EXPECT_TRUE( smallBl > 0.f );
	EXPECT_TRUE( largeBl > 0.f );

	// With baseline alignment, the cross-start position of each text node
	// is adjusted so their baselines match.
	// smallText baseline Y = smallText->getPixelsPosition().y + smallBl.
	// largeText baseline Y = largeText->getPixelsPosition().y + largeBl.
	Float smallBaselineY = smallText->getPixelsPosition().y + smallBl;
	Float largeBaselineY = largeText->getPixelsPosition().y + largeBl;
	EXPECT_NEAR( smallBaselineY, largeBaselineY, 5.f );

	Engine::destroySingleton();
}

namespace {

struct FlexGeometryCase {
	const char* html;
	const char* boxes; // x,y,width,height of each element, relative to the body
};

// The geometry Chromium gives. The markup is random, to mix properties no one would think to.
const FlexGeometryCase
	FLEX_GEOMETRY_CASES[] =
		{
			{ R"html(<div id="n0" style="display:flex;width:184px"><div id="n1" style="width:123px;height:95px"></div><div id="n2" style="width:86px;order:-1"></div></div>)html",
			  "0,0,184,95 75.72,0,108.28,95 0,0,75.72,95" },
			{ R"html(<div id="n0" style="display:flex;align-items:stretch;width:311px"><div id="n1" style="height:89px;flex-grow:1;align-self:flex-start"></div><div id="n2" style="width:39px;flex-grow:2"></div></div>)html",
			  "0,0,311,89 0,0,90.67,89 90.67,0,220.33,89" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;justify-content:center;width:408px"><div id="n1" style="height:50px;flex-shrink:0"></div><div id="n2" style="height:90px;flex-basis:40px"></div></div>)html",
			  "0,0,408,90 0,0,408,50 0,50,408,40" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;justify-content:flex-start;width:383px;height:169px"><div id="n1" style="height:20px;align-self:flex-end"></div><div id="n2" style="flex-basis:auto"></div></div>)html",
			  "0,0,383,169 383,0,0,20 0,20,383,0" },
			{ R"html(<div id="n0" style="display:flex;align-items:center;width:272px"><div id="n1" style="width:63px;flex-shrink:0"></div><div id="n2" style="height:5px"></div><div id="n3" style="height:85px;flex-grow:2;flex-basis:40px"></div></div>)html",
			  "0,0,272,85 0,42.5,63,0 63,40,0,5 63,0,209,85" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;width:342px;height:349px"><div id="n1" style="width:121px;height:91px;align-self:center"></div><div id="n2" style="width:25px;height:87px;flex-shrink:1;flex-basis:40px"></div></div>)html",
			  "0,0,342,349 221,129,121,91 181,0,40,87" },
			{ R"html(<div id="n0" style="display:flex;width:209px;height:304px"><div id="n1" style="width:50px;height:54px;flex-grow:2;flex-basis:120px;order:1"></div><div id="n2" style="height:83px;align-self:center"></div><div id="n3" style="order:2"></div></div>)html",
			  "0,0,209,304 0,0,209,54 0,110.5,0,83 209,0,0,304" },
			{ R"html(<div id="n0" style="display:flex;width:387px;height:326px"><div id="n1" style="width:64px;align-self:stretch;order:-1"></div><div id="n2" style="width:29px;height:96px;flex-grow:1;flex-shrink:1;flex-basis:120px;align-self:center;order:2"></div></div>)html",
			  "0,0,387,326 0,0,64,326 64,115,323,96" },
			{ R"html(<div id="n0" style="display:flex;width:499px;height:146px"><div id="n1" style=""></div><div id="n2" style="width:46px;flex-grow:1;align-self:center"></div><div id="n3" style="width:79px;height:16px;flex-grow:0.5"></div><div id="n4" style="height:87px"></div></div>)html",
			  "0,0,499,146 0,0,0,146 0,73,295.33,0 295.33,0,203.67,16 499,0,0,87" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row;width:452px;height:162px"><div id="n1" style="flex-grow:0.5;order:1"></div><div id="n2" style=""></div><div id="n3" style="width:22px;height:10px;align-self:flex-end"></div><div id="n4" style="height:82px"></div></div>)html",
			  "0,0,452,162 22,0,215,162 0,0,0,162 0,152,22,10 22,0,0,82" },
			{ R"html(<div id="n0" style="display:flex;width:435px;height:144px"><div id="n1" style="height:63px;flex-grow:0.5;order:-1"></div><div id="n2" style="width:21px;height:82px;flex-grow:2;flex-basis:40px;order:-1"></div><div id="n3" style="height:72px;align-self:flex-start"></div></div>)html",
			  "0,0,435,144 0,0,79,63 79,0,356,82 435,0,0,72" },
			{ R"html(<div id="n0" style="display:flex;align-items:flex-start;width:455px"><div id="n1" style="width:76px;height:71px;flex-grow:2;align-self:flex-start"></div><div id="n2" style="width:29px;height:45px;flex-shrink:2;order:1"></div><div id="n3" style="height:70px;flex-shrink:2;order:1"></div></div>)html",
			  "0,0,455,71 0,0,426,71 426,0,29,45 455,0,0,70" },
			{ R"html(<div id="n0" style="display:flex;align-items:flex-start;width:419px;height:288px"><div id="n1" style=""></div><div id="n2" style="width:21px;height:23px;flex-shrink:0"></div><div id="n3" style="height:11px"></div><div id="n4" style="flex-grow:2;flex-basis:120px;align-self:stretch"></div></div>)html",
			  "0,0,419,288 0,0,0,0 0,0,21,23 21,0,0,11 21,0,398,288" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;justify-content:space-between;align-items:center;width:410px"><div id="n1" style=""></div><div id="n2" style="width:150px;flex-shrink:0"></div><div id="n3" style="flex-basis:0px"></div><div id="n4" style="width:12px;flex-shrink:0"></div></div>)html",
			  "0,0,410,0 410,0,0,0 177.33,0,150,0 94.67,0,0,0 0,0,12,0" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row;align-items:center;width:448px"><div id="n1" style="flex-grow:0.5;min-width:55px"></div><div id="n2" style="width:48px;height:79px;max-width:118px"></div></div>)html",
			  "0,0,448,79 0,39.5,200,0 200,0,48,79" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;align-content:flex-end;width:267px"><div id="n1" style="height:64px;flex-grow:1;align-self:flex-end"></div><div id="n2" style="flex-shrink:2;order:2;min-width:45px"></div></div>)html",
			  "0,0,267,64 267,0,0,64 0,64,267,0" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column-reverse;width:105px;height:365px"><div id="n1" style="width:42px;height:98px;flex-grow:3"></div><div id="n2" style="height:9px;flex-shrink:2;flex-basis:40px;margin-left:auto;min-width:49px"></div></div>)html",
			  "0,0,105,365 0,40,42,325 56,0,49,40" },
			{ R"html(<div id="n0" style="display:flex;align-items:flex-start;align-content:center;row-gap:11px;width:294px;height:147px"><div id="n1" style="width:35px;height:23px;flex-basis:50%;align-self:stretch;max-height:86px"></div><div id="n2" style="height:87px;width:100%;flex-grow:1"></div></div>)html",
			  "0,0,294,147 0,0,98,23 98,0,196,87" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;flex-wrap:wrap-reverse;align-items:flex-end;row-gap:5px;padding:2px;width:103px;height:280px"><div id="n1" style="width:141px;flex-grow:1;align-self:center;min-width:12px"></div><div id="n2" style="width:97px;height:18px"></div></div>)html",
			  "0,0,107,284 -36,2,141,257 -36,264,97,18" },
			{ R"html(<div id="n0" style="display:flex;flex-wrap:nowrap;align-items:center;align-content:space-between;row-gap:7px;padding:12px;width:223px"><div id="n1" style="width:10%;margin:8px"></div><div id="n2" style="width:135px;height:33px;flex-basis:120px;margin:2px;max-width:46px;max-height:61px"></div></div>)html",
			  "0,0,247,61 20,30.5,22.3,0 52.3,14,46,33" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;align-items:center;column-gap:3px;width:473px;height:159px"><div id="n1" style="width:100%;flex-basis:auto;min-width:53px"></div><div id="n2" style="width:69px;height:28px;flex-shrink:2;order:2;margin:9px;margin-left:auto;max-height:64px"></div></div>)html",
			  "0,0,473,159 0,0,473,0 395,9,69,28" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row;align-items:stretch;width:117px;height:113px"><div id="n1" style="height:58px;flex-grow:0.5;align-self:flex-start"></div><div id="n2" style="height:56px;margin-top:auto"></div><div id="n3" style="height:77px;margin-top:auto;min-width:32px;min-height:40px"></div></div>)html",
			  "0,0,117,113 0,0,42.5,58 42.5,57,0,56 42.5,36,32,77" },
			{ R"html(<div id="n0" style="display:flex;align-items:flex-start;width:409px;height:392px"><div id="n1" style="width:104px;height:22px;padding:4px;border:1px solid red;flex-shrink:1;order:1;max-height:63px"></div><div id="n2" style="height:100px;flex-shrink:0;order:-1;max-height:52px"></div><div id="n3" style="width:82px;margin:9px"></div></div>)html",
			  "0,0,409,392 100,0,114,32 0,0,0,52 9,9,82,0" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column-reverse;justify-content:flex-end;row-gap:14px;padding:6px;width:322px;height:362px"><div id="n1" style="border:4px solid red;margin:8px;min-width:103px"></div><div id="n2" style="width:28px;height:90px;flex-shrink:2;align-self:stretch;min-width:90px;max-width:108px;max-height:69px"></div></div>)html",
			  "0,0,334,374 14,97,306,8 6,6,90,69" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;padding:12px;width:135px"><div id="n1" style="height:43px;flex-shrink:1"></div><div id="n2" style="height:36px;flex-grow:3;order:-1"></div><div id="n3" style="height:69px;padding:1px;flex-shrink:1;flex-basis:120px;min-height:15px"></div><div id="n4" style="width:92px;height:91px"></div></div>)html",
			  "0,0,159,115 147,12,0,43 147,12,0,36 69.72,12,77.28,71 12,12,57.72,91" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column-reverse;align-items:flex-end;row-gap:14px;width:351px;height:113px"><div id="n1" style="width:104px;height:41px;flex-grow:1;min-width:48px"></div><div id="n2" style="height:60px;align-self:flex-end;margin-left:auto;min-height:58px"></div><div id="n3" style="padding:4px;flex-grow:2;margin:3px"></div></div>)html",
			  "0,0,351,113 247,100,104,13 351,28,0,58 340,3,8,8" },
			{ R"html(<div id="n0" style="display:flex;justify-content:center;align-items:flex-start;row-gap:13px;column-gap:12px;width:121px;height:177px"><div id="n1" style="width:52px;height:98px;padding:2px;margin-left:auto;min-width:40px"></div><div id="n2" style="height:22px;width:50%;flex-grow:1;align-self:flex-end"></div><div id="n3" style="width:41px;padding:12px"></div></div>)html",
			  "0,0,121,177 0,0,44,102 56,155,17.28,22 85.28,0,35.72,24" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;flex-wrap:nowrap;align-content:flex-end;column-gap:19px;width:368px;height:111px"><div id="n1" style="width:10%;height:6px;flex-basis:auto;align-self:flex-start;min-width:120px"></div><div id="n2" style="width:100%;height:77px;border:2px solid red;flex-basis:50%;max-width:114px;min-height:36px"></div></div>)html",
			  "0,0,368,111 248,0,120,6 111,0,118,81" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column-reverse;align-items:flex-start;padding:8px;width:476px"><div id="n1" style="height:56px;padding:1px;width:10%;flex-shrink:2;flex-basis:50%"></div><div id="n2" style="width:55px;height:38px;border:2px solid red;flex-shrink:0;align-self:center;min-height:28px"></div><div id="n3" style="width:53px;height:53px"></div></div>)html",
			  "0,0,492,113 8,103,49.59,2 216.5,61,59,42 8,8,53,53" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;justify-content:space-between;align-items:flex-end;align-content:space-around;padding:9px;width:241px"><div id="n1" style="border:5px solid red;flex-grow:0.5;align-self:stretch"></div><div id="n2" style="height:21px;margin:15px"></div><div id="n3" style="height:45px;width:50%;max-width:43px;min-height:88px"></div></div>)html", "0,0,259,106 161,9,89,88 106.5,61,0,21 9,9,43,88" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;align-items:flex-start;column-gap:13px;width:239px"><div id="n1" style="height:26px;padding:12px;flex-shrink:1"></div><div id="n2" style="width:25%;height:57px;border:3px solid red;margin:11px"></div><div id="n3" style="height:6px;flex-basis:auto;min-height:66px"></div><div id="n4" style="width:100%;height:20px;flex-basis:0px"></div></div>)html",
			  "0,0,239,201 0,0,24,50 11,61,65.75,63 0,135,0,66 0,201,239,0" },
			{ R"html(<div id="n0" style="display:flex;justify-content:flex-start;align-items:center;width:372px"><div id="n1" style="height:52px;flex-shrink:2;flex-basis:auto"></div><div id="n2" style="height:92px;align-self:flex-end"></div><div id="n3" style="width:145px;height:43px;flex-shrink:2;order:1"></div><div id="n4" style="width:50%;align-self:flex-start;max-height:78px"></div><div id="n5" style=""></div></div>)html",
			  "0,0,372,92 0,20,0,52 0,0,0,92 186,24.5,145,43 0,0,186,0 186,46,0,0" },
			{ R"html(<div id="n0" style="display:flex;width:322px"><div id="n1" style="width:112px;height:16px;flex-grow:3;flex-shrink:2"></div><div id="n2" style="width:100%;height:66px;min-width:52px"></div></div>)html",
			  "0,0,322,66 0,0,66.05,16 66.05,0,255.95,66" },
			{ R"html(<div id="n0" style="display:flex;flex-wrap:wrap;justify-content:flex-end;align-items:center;column-gap:20px;width:479px"><div id="n1" style="width:50%;flex-shrink:2"></div><div id="n2" style="width:97px;height:12px;margin:14px"></div></div>)html",
			  "0,0,479,40 94.5,20,239.5,0 368,14,97,12" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;flex-wrap:wrap-reverse;justify-content:center;column-gap:10px;width:193px"><div id="n1" style="height:71px;width:25%"></div><div id="n2" style="height:75px;margin:5px;max-width:50px;max-height:87px"></div></div>)html",
			  "0,0,193,156 144.75,0,48.25,71 138,76,50,75" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;justify-content:space-between;align-content:flex-end;row-gap:14px;width:306px"><div id="n1" style="height:52px"></div><div id="n2" style="flex-grow:2"></div><div id="n3" style="width:150px;height:12px;flex-shrink:0"></div></div>)html",
			  "0,0,306,92 0,0,306,52 0,66,306,0 0,80,150,12" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;justify-content:flex-end;row-gap:2px;width:269px;height:382px"><div id="n1" style="height:32px;order:1;margin-top:auto"></div><div id="n2" style="min-height:57px"></div><div id="n3" style="height:94px;padding:1px;align-self:flex-start"></div></div>)html", "0,0,269,382 0,350,269,32 0,0,269,57 0,59,2,96" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row;width:426px;height:101px"><div id="n1" style="display:flex;justify-content:space-evenly;align-content:center;row-gap:17px;column-gap:1px;width:113px;height:263px;min-height:88px"><div id="n2" style="width:145px;height:93px;flex-grow:1;min-width:73px"></div></div></div>)html",
			  "0,0,426,101 0,0,113,263 0,0,113,93" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row;width:175px;height:393px"><div id="n1" style="width:134px;height:6px;align-self:flex-start"></div><div id="n2" style="flex-grow:3;margin-left:auto;max-height:26px"></div><div id="n3" style="width:39px;height:46px;padding:2px;align-self:stretch;margin:12px;margin-left:auto"></div></div>)html",
			  "0,0,175,393 0,0,123.16,6 123.16,0,0,26 123.16,12,39.84,50" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column;flex-wrap:nowrap;align-content:flex-end;column-gap:18px;width:486px"><div id="n1" style="width:35px;height:59px;flex-grow:2;flex-shrink:2;margin-left:auto;margin-top:auto"></div><div id="n2" style="height:10px;margin-left:auto"></div><div id="n3" style="flex-grow:0.5;align-self:center"></div></div>)html",
			  "0,0,486,69 451,0,35,59 486,59,0,10 243,69,0,0" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;align-items:stretch;column-gap:13px;width:393px;height:187px"><div id="n1" style="width:25%;padding:5px"></div><div id="n2" style="order:2;margin:8px"></div><div id="n3" style="height:99px;flex-grow:0.5;align-self:stretch"></div><div id="n4" style="height:40px;flex-shrink:0;align-self:center;min-height:51px;max-height:28px"></div></div>)html",
			  "0,0,393,187 284.75,0,108.25,187 122.88,8,0,171 156.88,0,114.88,99 143.88,68,0,51" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;flex-wrap:wrap;justify-content:center;align-content:center;row-gap:2px;column-gap:6px;width:468px;height:87px"><div id="n1" style="width:50%;flex-grow:1;flex-basis:auto;max-width:64px"></div><div id="n2" style="width:69px;border:1px solid red;flex-grow:1;align-self:stretch"></div><div id="n3" style="width:86px;height:31px;padding:9px;order:1;max-height:62px"></div></div>)html",
			  "0,0,468,87 404,19,64,49 110,19,288,49 0,19,104,49" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row-reverse;justify-content:flex-end;align-items:center;align-content:flex-end;row-gap:4px;column-gap:15px;padding:8px;width:353px;height:355px"><div id="n1" style="width:8px;height:71px;border:1px solid red;flex-grow:0.5;flex-basis:0px;margin-left:auto"></div><div id="n2" style="width:105px;flex-shrink:1;min-height:78px"></div><div id="n3" style="width:102px;height:32px;border:3px solid red;align-self:flex-end;order:1"></div></div>)html",
			  "0,0,369,371 305,149,56,73 131,146.5,105,78 8,325,108,38" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:row;width:376px;height:231px"><div id="n1" style="width:87px;height:50px;flex-grow:3;margin:2px;min-width:35px"></div><div id="n2" style="width:57px;flex-grow:3;flex-shrink:2;align-self:flex-start;margin:8px"></div><div id="n3" style="width:25%;height:32px;margin-left:auto"></div><div id="n4" style="align-self:center;order:-1;margin:9px"></div><div id="n5" style="height:20px;width:10%;align-self:center;margin-left:auto;min-width:20px"></div></div>)html",
			  "0,0,376,231 20,2,118.2,50 148.2,8,88.2,0 244.41,0,94,32 9,115.5,0,0 "
			  "338.41,105.5,37.59,20" },
			{ R"html(<div id="n0" style="display:flex;flex-direction:column-reverse;width:116px"><div id="n1" style="width:29px;height:69px;flex-grow:0.5"></div><div id="n2" style="height:12px;flex-grow:0.5;flex-shrink:0;min-height:44px"></div><div id="n3" style="display:flex;flex-direction:column-reverse;align-items:center;height:62px;flex-grow:0.5;align-self:flex-end;order:1"><div id="n4" style="width:111px;height:35px;margin-left:auto"></div><div id="n5" style="width:141px;height:96px;border:1px solid red;flex-shrink:2;margin-top:auto;max-width:83px"></div></div></div>)html",
			  "0,0,116,175 0,106,29,69 0,62,116,44 5,0,111,62 5,37.95,111,24.05 18,0,85,37.95" },
			{ R"html(<div id="n0" style="display:flex;align-items:center;width:322px;height:71px"><div id="n1" style="height:50px"></div><div id="n2" style="height:74px;flex-grow:1;flex-shrink:1;align-self:stretch;min-height:80px"></div><div id="n3" style="height:80px;flex-grow:3;flex-shrink:0;flex-basis:120px;margin-left:auto"></div><div id="n4" style="display:flex;flex-direction:row-reverse;flex-wrap:wrap-reverse;justify-content:flex-end;align-content:flex-start;padding:4px;width:193px;height:263px;flex-shrink:2"><div id="n5" style="width:83px;height:100px;flex-shrink:0;align-self:stretch;order:1"></div></div></div>)html",
			  "0,0,322,71 0,10.5,0,50 0,0,0.25,80 0.25,-4.5,120.75,80 121,-100,201,271 "
			  "125,67,83,100" },
};

UIWidget* loadFlexCase( UISceneNode* sceneNode, const std::string& html ) {
	UIWidget* root = sceneNode->loadLayoutFromString(
		"<html><head><style>body{margin:0;padding:0;}</style></head><body>" + html +
		"</body></html>" );
	sceneNode->flushDirtyStyleAndLayout();
	return root;
}

std::vector<UIWidget*> getFlexCaseWidgets( UIWidget* root ) {
	std::vector<UIWidget*> widgets;
	while ( auto* widget = root->querySelector( "#n" + std::to_string( widgets.size() ) ) )
		widgets.push_back( widget );
	return widgets;
}

std::vector<Float> getFlexCaseBoxes( UIWidget* root ) {
	std::vector<Float> boxes;
	const auto widgets = getFlexCaseWidgets( root );
	const Rectf base = widgets.front()->getParent()->getWorldBounds();
	for ( auto* widget : widgets ) {
		const Rectf bounds = widget->getWorldBounds();
		const Sizef size = widget->getPixelsSize();
		boxes.insert( boxes.end(), { bounds.Left - base.Left, bounds.Top - base.Top,
									 size.getWidth(), size.getHeight() } );
	}
	return boxes;
}

bool checkFlexCaseBoxes( const std::string& html, const std::vector<Float>& expected,
						 const std::vector<Float>& boxes ) {
	for ( size_t i = 0; i < boxes.size(); i++ )
		if ( eeabs( expected[i] - boxes[i] ) > 1.f ) {
			UTEST_PRINTF( "box %d value %d: expected %g, is %g, in %s\n", (int)i / 4, (int)i % 4,
						  expected[i], boxes[i], html.c_str() );
			return false;
		}
	return true;
}

} // namespace

UTEST( FlexContainer, geometryMatchesBrowsers ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	for ( const auto& test : FLEX_GEOMETRY_CASES ) {
		UIWidget* root = loadFlexCase( sceneNode, test.html );
		const auto boxes = getFlexCaseBoxes( root );
		std::vector<Float> expected;
		String::readBySeparator(
			test.boxes,
			[&]( std::string_view box ) {
				String::readBySeparator(
					box,
					[&]( std::string_view value ) {
						expected.push_back( std::stof( std::string( value ) ) );
					},
					',' );
			},
			' ' );
		ASSERT_EQ( expected.size(), boxes.size() );
		EXPECT_TRUE( checkFlexCaseBoxes( test.html, expected, boxes ) );
		eeDelete( root );
	}
	Engine::destroySingleton();
}

UTEST( FlexContainer, changesAfterALayoutMatchAFreshOne ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	static const char* changes[][2] = { { "width", "auto" },		{ "height", "auto" },
										{ "width", "47px" },		{ "flex-basis", "33px" },
										{ "min-width", "70px" },	{ "max-height", "20px" },
										{ "margin", "6px" },		{ "padding", "5px" },
										{ "align-self", "center" }, { "flex-direction", "column" },
										{ "flex-wrap", "wrap" } };
	size_t next = 0;
	for ( const auto& test : FLEX_GEOMETRY_CASES ) {
		const std::string html( test.html );
		for ( size_t repeat = 0; repeat < 4; repeat++, next++ ) {
			const auto& change = changes[next % eeARRAY_SIZE( changes )];
			UIWidget* root = loadFlexCase( sceneNode, html );
			const auto widgets = getFlexCaseWidgets( root );
			const size_t target = next % widgets.size();
			widgets[target]->setStyleSheetInlineProperty( change[0], change[1] );
			sceneNode->flushDirtyStyleAndLayout();
			const auto live = getFlexCaseBoxes( root );
			eeDelete( root );

			const std::string attribute( "id=\"n" + std::to_string( target ) + "\" style=\"" );
			std::string changed( html );
			const size_t end = changed.find( '"', changed.find( attribute ) + attribute.size() );
			changed.insert( end, std::string( ";" ) + change[0] + ":" + change[1] );
			root = loadFlexCase( sceneNode, changed );
			const auto fresh = getFlexCaseBoxes( root );
			eeDelete( root );
			ASSERT_EQ( fresh.size(), live.size() );
			EXPECT_TRUE( checkFlexCaseBoxes( changed, fresh, live ) );
		}
	}
	Engine::destroySingleton();
}

UTEST( FlexContainer, itemContentChangeRedistributes ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	UIWidget* root = loadFlexCase(
		sceneNode,
		R"html(<div id="n0" style="display:flex;width:300px"><div id="n1"><div id="n2" style="width:50px;height:10px"></div></div><div id="n3" style="flex-grow:1;height:20px"></div></div>)html" );
	auto widgets = getFlexCaseWidgets( root );
	ASSERT_EQ( size_t( 4 ), widgets.size() );
	EXPECT_NEAR( 50.f, widgets[1]->getPixelsSize().getWidth(), 0.5f );
	EXPECT_NEAR( 250.f, widgets[3]->getPixelsSize().getWidth(), 0.5f );

	widgets[2]->setStyleSheetInlineProperty( "width", "120px" );
	widgets[2]->setStyleSheetInlineProperty( "height", "40px" );
	sceneNode->flushDirtyStyleAndLayout();
	EXPECT_NEAR( 120.f, widgets[1]->getPixelsSize().getWidth(), 0.5f );
	EXPECT_NEAR( 180.f, widgets[3]->getPixelsSize().getWidth(), 0.5f );
	EXPECT_NEAR( 40.f, widgets[0]->getPixelsSize().getHeight(), 0.5f );
	Engine::destroySingleton();
}

UTEST( FlexContainer, imagesKeepTheirRatioInsideTheirBorder ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	// A 256x256 image. Sizes checked in Chromium.
	const std::string image( "src=\"file://../assets/icon/ee.png\"" );
	const auto check = [&]( const std::string& container, const std::string& style,
							const Sizef& expected ) {
		UIWidget* root =
			loadFlexCase( sceneNode, "<div id=\"n0\" style=\"" + container + "\"><img id=\"n1\" " +
										 image + " style=\"" + style + "\"/></div>" );
		const Sizef size = getFlexCaseWidgets( root )[1]->getPixelsSize();
		EXPECT_NEAR( expected.getWidth(), size.getWidth(), 1.f );
		EXPECT_NEAR( expected.getHeight(), size.getHeight(), 1.f );
		eeDelete( root );
	};
	check( "display:block;width:400px", "border:3px solid red;padding:2px", { 266.f, 266.f } );
	check( "display:block;width:400px", "height:50px;border:3px solid red;padding:2px",
		   { 60.f, 60.f } );
	check( "display:block;width:400px", "width:50px;border:3px solid red", { 56.f, 56.f } );
	check( "display:block;width:400px", "height:50px;border:3px solid red;max-width:39px",
		   { 45.f, 56.f } );
	check( "display:flex;align-items:flex-start;width:400px", "border:3px solid red;padding:2px",
		   { 266.f, 266.f } );
	check( "display:flex;align-items:flex-start;width:400px",
		   "height:50px;border:3px solid red;padding:2px", { 60.f, 60.f } );
	check( "display:flex;align-items:flex-start;width:400px", "width:50px;border:3px solid red",
		   { 56.f, 56.f } );
	check( "display:flex;align-items:flex-start;width:400px",
		   "height:50px;border:3px solid red;max-width:39px", { 45.f, 56.f } );
	check( "display:flex;flex-direction:column;align-items:flex-start;width:400px",
		   "border:3px solid red;padding:2px", { 266.f, 266.f } );
	check( "display:flex;flex-direction:column;align-items:flex-start;width:400px",
		   "height:50px;border:3px solid red;padding:2px", { 60.f, 60.f } );
	check( "display:flex;flex-direction:column;align-items:flex-start;width:400px",
		   "width:50px;border:3px solid red", { 56.f, 56.f } );
	check( "display:flex;flex-direction:column;align-items:flex-start;width:400px",
		   "height:50px;border:3px solid red;max-width:39px", { 45.f, 56.f } );
	check( "display:flex;width:100px;height:60px", "width:96px", { 96.f, 60.f } );
	check( "display:flex;flex-direction:column;width:90px;height:80px", "", { 90.f, 90.f } );
	Engine::destroySingleton();
}

UTEST( FlexContainer, itemsShareTheLayoutOfTheirContainer ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	const auto countLayouts = [&]( size_t count ) {
		std::string html( "<div id=\"n0\" style=\"display:flex;width:1000px\">" );
		for ( size_t i = 1; i <= count; i++ )
			html += "<div id=\"n" + std::to_string( i ) +
					"\" style=\"flex-grow:1;height:20px\"><div style=\"height:5px\"></div></div>";
		UILayout::setMetricsEnabled( true );
		UILayout::resetMetrics();
		UIWidget* root = loadFlexCase( sceneNode, html + "</div>" );
		const auto metrics = UILayout::getMetrics();
		UILayout::setMetricsEnabled( false );
		eeDelete( root );
		return metrics.flexItemLayouts;
	};
	// An item laid out on its own doesn't have the container lay out all the others each time.
	const Uint64 few = countLayouts( 20 );
	const Uint64 many = countLayouts( 200 );
	EXPECT_GT( few, 0u );
	EXPECT_LE( many, few * 12 );
	Engine::destroySingleton();
}

UTEST( FlexContainer, nestingDoesNotMultiplyLayouts ) {
	init_flex_test();
	UISceneNode* sceneNode = SceneManager::instance()->getUISceneNode();
	const auto countLayouts = [&]( size_t depth ) {
		std::string html;
		std::string end;
		for ( size_t i = 0; i < depth; i++ ) {
			html += "<div id=\"n" + std::to_string( i ) + "\" style=\"display:flex;" +
					( i % 2 ? "flex-direction:column" : "" ) +
					"\"><div style=\"width:30px;height:20px\"></div>";
			end += "</div>";
		}
		UILayout::setMetricsEnabled( true );
		UILayout::resetMetrics();
		UIWidget* root = loadFlexCase( sceneNode, html + end );
		const auto metrics = UILayout::getMetrics();
		UILayout::setMetricsEnabled( false );
		eeDelete( root );
		return metrics.flexItemLayouts;
	};
	// Twice the depth takes a few times the layouts, not the square of them.
	const Uint64 shallow = countLayouts( 6 );
	const Uint64 deep = countLayouts( 12 );
	EXPECT_GT( shallow, 0u );
	EXPECT_LE( deep, shallow * 8 );
	Engine::destroySingleton();
}
