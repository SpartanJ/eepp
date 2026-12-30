#include "utest.hpp"
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiflowlayout.hpp>
#include <eepp/ui/uigridlayout.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uirelativelayout.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/window/window.hpp>

#include <algorithm>
#include <functional>
#include <random>
#include <vector>

using namespace EE;
using namespace EE::Math;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

class DrawProbe : public UIWidget {
  public:
	static DrawProbe* New( Node* parent, const Vector2f& pos, const Sizef& size ) {
		auto* probe = eeNew( DrawProbe, () );
		probe->setParent( parent );
		probe->setPixelsPosition( pos );
		probe->setPixelsSize( size );
		return probe;
	}

	void nodeDraw() override {
		++visits;
		UIWidget::nodeDraw();
	}

	void draw() override { ++draws; }

	int visits{ 0 };
	int draws{ 0 };
};

struct CullingScene {
	UIApplication app;
	UISceneNode* scene;

	CullingScene() :
		app(
			WindowSettings( 320, 240, "eepp - Draw culling", WindowStyle::Default,
							WindowBackend::Default, 32 ),
			UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) ),
		scene( app.getUI() ) {}

	void draw( std::initializer_list<DrawProbe*> probes ) {
		for ( auto* probe : probes )
			probe->visits = probe->draws = 0;
		scene->draw();
	}
};

} // namespace

UTEST( DrawCulling, outOfViewSubtreeIsNotVisitedUntilItScrollsIn ) {
	CullingScene test;
	auto* content = DrawProbe::New( test.scene->getRoot(), { 0, 0 }, { 100, 2000 } );
	auto* row = DrawProbe::New( content, { 0, 1000 }, { 100, 20 } );
	auto* cell = DrawProbe::New( row, { 10, 0 }, { 20, 20 } );
	auto* label = DrawProbe::New( cell, { 0, 0 }, { 20, 20 } );

	test.draw( { content, row, cell, label } );
	EXPECT_EQ( 1, content->draws );
	EXPECT_EQ( 1, row->visits );
	EXPECT_EQ( 0, row->draws );
	EXPECT_EQ( 0, cell->visits );
	EXPECT_EQ( 0, label->visits );

	content->setPixelsPosition( { 0, -950 } );
	test.draw( { row, cell, label } );
	EXPECT_EQ( 1, row->draws );
	EXPECT_EQ( 1, cell->draws );
	EXPECT_EQ( 1, label->draws );
	EXPECT_EQ( 50.f, label->getScreenPos().y );
	EXPECT_TRUE( test.scene->getRoot()->overFind( { 15, 55 } ) == label );
}

UTEST( DrawCulling, overflowingDescendantsAreStillDrawn ) {
	CullingScene test;
	auto* parent = DrawProbe::New( test.scene->getRoot(), { 0, -100 }, { 50, 50 } );
	auto* middle = DrawProbe::New( parent, { 0, 0 }, { 50, 50 } );
	auto* child = DrawProbe::New( middle, { 0, 0 }, { 50, 50 } );
	const auto drawn = [&] {
		test.draw( { parent, middle, child } );
		return child->draws == 1;
	};
	EXPECT_FALSE( drawn() );
	EXPECT_EQ( 0, middle->visits );

	child->setPixelsPosition( { 0, 120 } );
	EXPECT_TRUE( drawn() );
	child->setPixelsPosition( { 0, 0 } );
	EXPECT_FALSE( drawn() );
	child->setPixelsSize( { 50, 200 } );
	EXPECT_TRUE( drawn() );
	child->setVisible( false );
	EXPECT_FALSE( drawn() );
	child->setVisible( true );
	EXPECT_TRUE( drawn() );
	middle->setClipType( ClipType::ContentBox );
	EXPECT_FALSE( drawn() );
	middle->setClipType( ClipType::None );
	EXPECT_TRUE( drawn() );
	child->setParent( test.scene->getRoot() );
	EXPECT_TRUE( drawn() );
	EXPECT_EQ( 0, middle->visits );
	child->setParent( middle );
	EXPECT_TRUE( drawn() );

	child->setPixelsSize( { 50, 50 } );
	EXPECT_FALSE( drawn() );
	child->setScale( Vector2f( 5, 5 ) );
	EXPECT_TRUE( drawn() );
	child->setScale( Vector2f( 1, 1 ) );
	EXPECT_FALSE( drawn() );
	EXPECT_EQ( 0, middle->visits );
}

UTEST( DrawCulling, screenPositionListenersKeepBeingReported ) {
	CullingScene test;
	auto* parent = DrawProbe::New( test.scene->getRoot(), { 0, 10 }, { 50, 50 } );
	auto* child = DrawProbe::New( parent, { 0, 0 }, { 50, 50 } );
	parent->setPixelsPosition( { 0, -100 } );
	test.draw( { parent, child } );
	EXPECT_EQ( 0, child->visits );

	int updates = 0;
	child->on( Event::OnUpdateScreenPosition, [&]( const Event* ) { ++updates; } );
	parent->setPixelsPosition( { 0, -200 } );
	test.draw( { parent, child } );
	EXPECT_EQ( 1, updates );
}

// Whatever changes, culling must leave the drawn set as visiting every node would.
UTEST( DrawCulling, matchesAFullTraversalAfterRandomChanges ) {
	CullingScene test;
	std::mt19937 rng( 1234 );
	const auto random = [&rng]( int from, int to ) {
		return static_cast<int>( rng() % static_cast<unsigned>( to - from + 1 ) ) + from;
	};
	const auto randomPos = [&] {
		return random( 0, 2 ) ? Vector2f( random( 0, 20 ), random( 0, 20 ) )
							  : Vector2f( random( -400, 400 ), random( -400, 400 ) );
	};
	Node* root = test.scene->getRoot();
	std::vector<DrawProbe*> probes;
	for ( int i = 0; i < 60; ++i ) {
		Node* parent = i < 4 ? root : probes[random( 0, i - 1 )];
		probes.push_back(
			DrawProbe::New( parent, randomPos(), Sizef( random( 0, 150 ), random( 0, 150 ) ) ) );
	}

	int culled = 0;
	for ( int step = 0; step < 3000; ++step ) {
		for ( int changes = random( 1, 3 ); changes > 0; --changes ) {
			auto* probe = probes[random( 0, static_cast<int>( probes.size() ) - 1 )];
			switch ( random( 0, 7 ) ) {
				case 0:
				case 1:
					probe->setPixelsPosition( randomPos() );
					break;
				case 2:
					probe->setPixelsSize( Sizef( random( 0, 150 ), random( 0, 150 ) ) );
					break;
				case 3:
					probe->setVisible( random( 0, 3 ) != 0 );
					break;
				case 4:
					probe->setClipType( random( 0, 3 ) ? ClipType::None : ClipType::ContentBox );
					break;
				case 5:
					probe->setScale( Vector2f( 1, 1 ) * ( random( 0, 3 ) ? 1.f : 3.f ) );
					break;
				case 6:
					probe->setRotation( random( 0, 3 ) ? 0.f : 30.f );
					break;
				case 7: {
					Node* parent = probes[random( 0, static_cast<int>( probes.size() ) - 1 )];
					if ( parent != probe && !probe->isParentOf( parent ) )
						probe->setParent( parent );
					break;
				}
			}
		}

		for ( auto* probe : probes )
			probe->visits = probe->draws = 0;
		test.scene->draw();

		const Rectf view( test.scene->getVisibleWorldBounds() );
		int mismatches = 0;
		for ( auto* probe : probes ) {
			bool expected = probe->isVisible() && probe->getWorldBounds().intersect( view );
			for ( Node* node = probe->getParent(); node && node != root;
				  node = node->getParent() ) {
				if ( !node->isVisible() ||
					 ( node->isClipped() && !node->getWorldBounds().intersect( view ) ) )
					expected = false;
			}
			mismatches += expected != ( probe->draws == 1 );
			culled += probe->visits == 0;
		}
		ASSERT_EQ( 0, mismatches );
	}
	EXPECT_GT( culled, 0 );
}

UTEST( DrawCulling, linearLayoutVisitsOnlyTheChildrenInView ) {
	for ( const bool vertical : { true, false } ) {
		CullingScene test;
		auto* list = vertical ? UILinearLayout::NewVertical() : UILinearLayout::NewHorizontal();
		list->setParent( test.scene->getRoot() );
		list->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
		std::vector<DrawProbe*> rows;
		for ( int i = 0; i < 1000; ++i )
			rows.push_back( DrawProbe::New( list, { 0, 0 }, { 20, 20 } ) );
		test.scene->flushDirtyStyleAndLayout();

		const auto scrollTo = [&]( Float offset ) {
			list->setPixelsPosition( vertical ? Vector2f( 0, -offset ) : Vector2f( -offset, 0 ) );
		};
		const auto visits = [&] {
			for ( auto* row : rows )
				row->visits = row->draws = 0;
			test.scene->draw();
			int total = 0;
			for ( auto* row : rows )
				total += row->visits;
			return total;
		};
		const int inView = ( vertical ? 240 : 320 ) / 20;

		// The first draw visits all. From the next one only the view and its edges are.
		EXPECT_EQ( 1000, visits() );
		EXPECT_LE( visits(), inView + 2 );
		EXPECT_EQ( 1, rows[0]->draws );
		scrollTo( 1000 * 20 - inView * 20 );
		EXPECT_LE( visits(), inView + 2 );
		EXPECT_EQ( 1, rows[999]->draws );
		EXPECT_EQ( 0, rows[0]->draws );
		scrollTo( 5000 );
		EXPECT_LE( visits(), inView + 2 );
		EXPECT_EQ( 1, rows[251]->draws );

		// The remembered first child is deleted, and others take its place.
		for ( int i = 240; i < 260; ++i )
			eeDelete( rows[i] );
		rows.erase( rows.begin() + 240, rows.begin() + 260 );
		test.scene->flushDirtyStyleAndLayout();
		scrollTo( 5000 );
		EXPECT_EQ( 980, visits() );
		EXPECT_LE( visits(), inView + 2 );
		EXPECT_EQ( 1, rows[251]->draws );

		// Out of view itself, its child isn't.
		auto* overflowing = DrawProbe::New( rows[900], { 0, 0 }, { 10, 10 } );
		overflowing->setPixelsPosition( vertical ? Vector2f( 0, -900 * 20 + 5100 )
												 : Vector2f( -900 * 20 + 5100, 0 ) );
		for ( int i = 0; i < 3; ++i ) {
			overflowing->draws = 0;
			visits();
			EXPECT_EQ( 1, overflowing->draws );
		}
	}
}

namespace {

struct DrawLog {
	std::vector<Node*> visits;
	std::vector<Node*> draws;
};

template <typename Base> class LoggedProbe : public Base {
  public:
	LoggedProbe( DrawLog& log, const std::string& tag ) : Base( tag ), log( log ) {}

	void nodeDraw() override {
		log.visits.push_back( this );
		Base::nodeDraw();
	}

	void draw() override { log.draws.push_back( this ); }

	DrawLog& log;
};

enum class ChildStyle {
	Widget,	   // Sized and placed through the widget API.
	Html,	   // Sized through CSS.
	HtmlMixed, // As Html, some of them positioned, floated or with a z-index.
};

enum class Ordered { Never, SameSize, Always };

struct LayoutCase {
	const char* name;
	std::function<UILayout*()> create;
	ChildStyle style{ ChildStyle::Widget };
	// Scrolled mostly to the side.
	bool sideways{ false };
	// When its children advance along one axis, while nothing moves them.
	Ordered ordered{ Ordered::Never };
};

struct LayoutResult {
	int mismatches{ 0 };
	int firstMismatch{ -1 };
	int ranged{ 0 };
	int drawn{ 0 };
};

// Changes the layout and its children at random. Every frame must draw what visiting each child in
// order would, and in that order, since overlapping children stack by it.
LayoutResult compareWithFullTraversal( const LayoutCase& layoutCase, bool sameSize,
									   unsigned seed ) {
	CullingScene test;
	DrawLog log;
	LayoutResult result;
	std::mt19937 rng( seed );
	const auto random = [&rng]( int from, int to ) {
		return static_cast<int>( rng() % static_cast<unsigned>( to - from + 1 ) ) + from;
	};
	const auto pixels = [&]( int from, int to ) {
		return String::toString( random( from, to ) ) + "px";
	};
	const bool html = layoutCase.style != ChildStyle::Widget;
	const bool mixed = layoutCase.style == ChildStyle::HtmlMixed;

	// Scrolled through its parent, since a layout may place itself.
	auto* content = UIWidget::New();
	content->setParent( test.scene->getRoot() );
	content->setPixelsSize( { 3000, 6000 } );
	UILayout* layout = layoutCase.create();
	layout->setParent( content );

	std::vector<UIWidget*> children;
	const auto resize = [&]( UIWidget* child ) {
		if ( sameSize ) {
			child->setStyleSheetInlineProperty( "width", "40px" );
			child->setStyleSheetInlineProperty( "height", "40px" );
			child->setPixelsSize( { 40, 40 } );
		} else if ( html ) {
			child->setStyleSheetInlineProperty( "width", pixels( 1, 60 ) );
			child->setStyleSheetInlineProperty( "height", pixels( 1, 60 ) );
		} else {
			child->setPixelsSize( Sizef( random( 0, 60 ), random( 0, 60 ) ) );
		}
	};
	const auto place = [&]( UIWidget* child ) {
		if ( mixed ) {
			static const std::pair<const char*, const char*> styles[] = {
				{ "position", "static" }, { "position", "relative" }, { "position", "absolute" },
				{ "z-index", "2" },		  { "z-index", "-1" },		  { "z-index", "auto" },
				{ "float", "left" },	  { "float", "none" } };
			const auto& style = styles[random( 0, 7 )];
			child->setStyleSheetInlineProperty( style.first, style.second );
			child->setStyleSheetInlineProperty( "top", pixels( 0, 1500 ) );
			child->setStyleSheetInlineProperty( "left", pixels( 0, 300 ) );
		} else if ( html ) {
			child->setStyleSheetInlineProperty( "margin-top", pixels( -20, 20 ) );
		} else if ( layout->isType( UI_TYPE_RELATIVE_LAYOUT ) ) {
			child->setLayoutPixelsMargin( Rectf( random( 0, 500 ), random( 0, 1900 ), 0, 0 ) );
		} else {
			child->setLayoutPixelsMargin( Rectf( 0, random( -10, 20 ), 0, random( -10, 20 ) ) );
		}
	};
	const auto add = [&] {
		UIWidget* child =
			html ? static_cast<UIWidget*>( eeNew( LoggedProbe<UIRichText>, ( log, "div" ) ) )
				 : eeNew( LoggedProbe<UIWidget>, ( log, "widget" ) );
		child->setParent( layout );
		resize( child );
		if ( mixed || layout->isType( UI_TYPE_RELATIVE_LAYOUT ) )
			place( child );
		children.push_back( child );
	};
	while ( children.size() < 80 )
		add();
	// Nothing orders the children of a relative layout, but they can happen to be.
	const auto stackRelative = [&] {
		if ( !sameSize || !layout->isType( UI_TYPE_RELATIVE_LAYOUT ) )
			return;
		Float y = 0;
		for ( Node* node = layout->getFirstChild(); node; node = node->getNextNode(), y += 20 )
			node->asType<UIWidget>()->setLayoutPixelsMargin( Rectf( 0, y, 0, 0 ) );
	};
	stackRelative();
	test.scene->flushDirtyStyleAndLayout();

	for ( int step = 0; step < 1000; ++step ) {
		const int index = random( 0, static_cast<int>( children.size() ) - 1 );
		auto* child = children[index];
		bool relayout = true;
		// Half of the run only does what keeps the children where the layout puts them.
		switch ( random( 0, step < 500 ? 27 : 15 ) ) {
			case 0:
				resize( child );
				break;
			case 1:
				child->setVisible( !child->isVisible() );
				break;
			case 2:
				child->toPosition( random( 0, static_cast<int>( children.size() ) - 1 ) );
				break;
			case 3:
				eeDelete( child );
				children.erase( children.begin() + index );
				add();
				break;
			case 4:
				if ( step >= 500 )
					place( child );
				break;
			case 5:
				// Out of its place until the next layout.
				if ( step >= 500 )
					child->setPixelsPosition( random( -100, 600 ), random( -200, 3000 ) );
				relayout = false;
				break;
			case 6:
				if ( step >= 500 )
					child->setRotation( child->getRotation() == 0.f ? 30.f : 0.f );
				break;
			case 7:
				if ( step >= 500 ) {
					layout->setReverseDraw( !layout->isReverseDraw() );
					layout->setClipType( layout->isClipped() ? ClipType::None
															 : ClipType::ContentBox );
				}
				break;
			default:
				// Frames without changes and scrolls, for the kept order to be used.
				if ( random( 0, 1 ) ) {
					const Float along = -random( -100, 2500 ) + 0.25f;
					const Float across = random( 0, 3 ) ? 0.f : -random( -100, 600 );
					content->setPixelsPosition( layoutCase.sideways ? Vector2f( along, across )
																	: Vector2f( across, along ) );
				}
				relayout = false;
				break;
		}
		if ( relayout ) {
			stackRelative();
			test.scene->flushDirtyStyleAndLayout();
		}

		log.visits.clear();
		log.draws.clear();
		test.scene->draw();

		const Rectf view( test.scene->getVisibleWorldBounds() );
		std::vector<Node*> expected;
		size_t visible = 0;
		// A clipped layout out of view hides all of its children, also the ones outside of it.
		const bool shown = layout->isVisible() &&
						   ( !layout->isClipped() || layout->getWorldBounds().intersect( view ) );
		for ( Node* node = layout->getFirstChild(); node; node = node->getNextNode() ) {
			visible += node->isVisible();
			if ( shown && node->isVisible() && node->getWorldBounds().intersect( view ) )
				expected.push_back( node );
		}
		if ( layout->isReverseDraw() )
			std::reverse( expected.begin(), expected.end() );
		result.ranged += log.visits.size() < visible && !log.visits.empty();
		result.drawn += static_cast<int>( log.draws.size() );
		if ( mixed ) {
			// These paint in their stacking order, which isn't the order of the children.
			std::sort( expected.begin(), expected.end() );
			std::sort( log.draws.begin(), log.draws.end() );
		}
		if ( expected != log.draws ) {
			if ( result.mismatches++ == 0 )
				result.firstMismatch = step;
		}
	}
	return result;
}

template <typename Layout> std::function<UILayout*()> sized( Layout* ( *create )() ) {
	return [create]() -> UILayout* {
		auto* layout = create();
		layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		layout->setPixelsSize( { 600, 2000 } );
		return layout;
	};
}

std::function<UILayout*()> htmlBox( std::vector<std::pair<std::string, std::string>> styles ) {
	return [styles]() -> UILayout* {
		auto* box = UIRichText::NewDiv();
		box->setStyleSheetInlineProperty( "width", "300px" );
		for ( const auto& style : styles )
			box->setStyleSheetInlineProperty( style.first, style.second );
		return box;
	};
}

} // namespace

UTEST( DrawCulling, everyLayoutMatchesAFullTraversalAfterRandomChanges ) {
	const auto linear = []( UIOrientation orientation ) {
		return [orientation]() -> UILayout* {
			auto* layout = UILinearLayout::New();
			layout->setOrientation( orientation );
			layout->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
			return layout;
		};
	};
	const auto grid = []() -> UILayout* {
		auto* layout = UIGridLayout::New();
		layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		layout->setPixelsSize( { 600, 2000 } );
		layout->setColumnMode( UIGridLayout::Size )->setColumnWidth( 150 );
		layout->setRowMode( UIGridLayout::Size )->setRowHeight( 60 );
		return layout;
	};
	const auto flex = []( const char* direction, const char* wrap = "nowrap" ) {
		return htmlBox(
			{ { "display", "flex" }, { "flex-direction", direction }, { "flex-wrap", wrap } } );
	};
	using Style = ChildStyle;
	const LayoutCase cases[] = {
		{ "vertical", linear( UIOrientation::Vertical ), Style::Widget, false, Ordered::Always },
		{ "horizontal", linear( UIOrientation::Horizontal ), Style::Widget, true, Ordered::Always },
		{ "relative", sized( &UIRelativeLayout::New ), Style::Widget, false, Ordered::SameSize },
		{ "grid", grid, Style::Widget, false, Ordered::Always },
		{ "flow", sized( &UIFlowLayout::New ), Style::Widget, false, Ordered::SameSize },
		{ "html block", htmlBox( { { "display", "block" } } ), Style::Html, false,
		  Ordered::Always },
		{ "html flex", flex( "row" ), Style::Html },
		{ "html flex wrap", flex( "row", "wrap" ), Style::Html, false, Ordered::SameSize },
		{ "html flex column", flex( "column" ), Style::Html, false, Ordered::Always },
		{ "html flex column reverse", flex( "column-reverse" ), Style::Html },
		{ "html grid",
		  htmlBox( { { "display", "grid" }, { "grid-template-columns", "80px 80px 80px" } } ),
		  Style::Html, false, Ordered::SameSize },
		{ "html mixed", htmlBox( { { "display", "block" }, { "position", "relative" } } ),
		  Style::HtmlMixed },
	};
	for ( const auto& layoutCase : cases ) {
		for ( unsigned seed : { 1u, 2u, 3u, 4u } ) {
			const bool sameSize = seed % 2 == 0;
			const LayoutResult result = compareWithFullTraversal( layoutCase, sameSize, seed );
			EXPECT_EQ_MSG( 0, result.mismatches, layoutCase.name );
			EXPECT_GT_MSG( result.drawn, 1000, layoutCase.name );
			// The range must have been in use, or this tests nothing for them.
			if ( layoutCase.ordered == Ordered::Always ||
				 ( sameSize && layoutCase.ordered == Ordered::SameSize ) )
				EXPECT_GT_MSG( result.ranged, 30, layoutCase.name );
		}
	}
}

UTEST( DrawCulling, htmlPaintOrderFollowsVisibility ) {
	CullingScene test;
	DrawLog log;
	const auto add = [&]( Node* parent, const char* position ) {
		auto* child = eeNew( LoggedProbe<UIRichText>, ( log, "div" ) );
		child->setParent( parent );
		child->setStyleSheetInlineProperty( "width", "20px" );
		child->setStyleSheetInlineProperty( "height", "20px" );
		child->setStyleSheetInlineProperty( "position", position );
		return child;
	};
	auto* scope = UIRichText::NewDiv();
	scope->setParent( test.scene->getRoot() );
	scope->setStyleSheetInlineProperty( "width", "200px" );
	auto* shown = add( scope, "static" );
	auto* hidden = add( scope, "static" );
	auto* positioned = add( hidden, "relative" );
	auto* plain = eeNew( LoggedProbe<UIWidget>, ( log, "widget" ) );
	plain->setParent( scope );
	plain->setPixelsSize( { 20, 20 } );
	const auto drawn = [&]( Node* node ) {
		test.scene->flushDirtyStyleAndLayout();
		log.draws.clear();
		test.scene->draw();
		return std::count( log.draws.begin(), log.draws.end(), node );
	};
	hidden->setVisible( false );
	plain->setVisible( false );
	EXPECT_EQ( 0, drawn( hidden ) );
	EXPECT_EQ( 0, drawn( positioned ) );
	EXPECT_EQ( 0, drawn( plain ) );
	EXPECT_EQ( 1, drawn( shown ) );
	hidden->setVisible( true );
	EXPECT_EQ( 1, drawn( hidden ) );
	EXPECT_EQ( 1, drawn( positioned ) );
	plain->setVisible( true );
	EXPECT_EQ( 1, drawn( plain ) );
	hidden->setVisible( false );
	EXPECT_EQ( 0, drawn( hidden ) );
	EXPECT_EQ( 0, drawn( positioned ) );
}
