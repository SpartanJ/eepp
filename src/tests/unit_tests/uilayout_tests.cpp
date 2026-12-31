#include "utest.hpp"
#include <eepp/scene/eventdispatcher.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uilayoutcommandexecuter.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uiwidget.hpp>

using namespace EE;
using namespace EE::UI;

UTEST( UILayoutCommands, BuiltInLayoutsScopeCommandsAndLetUnhandledKeysBubble ) {
	UIApplication app( WindowSettings{ 320, 240, "Layout shortcuts" } );
	auto* scene = app.getUI();
	auto* root = scene->loadLayoutFromString( R"xml(
		<vboxce id="scope">
			<rellayce id="relative" />
			<hboxce id="horizontal"><widget id="focused" /></hboxce>
			<vboxce id="vertical" />
			<scrollviewce id="scroll" />
			<flowlayoutce id="flow" />
			<gridlayoutce id="grid" />
			<splitterce id="splitter" />
		</vboxce>
	)xml" );
	ASSERT_TRUE( root );
	auto* parentScope = dynamic_cast<UIVLinearLayoutCommandExecuter*>( root );
	ASSERT_TRUE( parentScope );

	const KeyBindings::Shortcut shortcut( KEY_F, KeyMod::getDefaultModifier() );
	int parentCalls = 0;
	parentScope->getKeyBindings().addKeybind( shortcut, "parent" );
	parentScope->setCommand( "parent", [&] { ++parentCalls; } );
	const struct {
		const char* id;
		Uint32 type;
	} variants[] = {
		{ "relative", UI_TYPE_RELATIVE_LAYOUT }, { "horizontal", UI_TYPE_LINEAR_LAYOUT },
		{ "vertical", UI_TYPE_LINEAR_LAYOUT },	 { "scroll", UI_TYPE_SCROLLVIEW },
		{ "flow", UI_TYPE_FLOW_LAYOUT },		 { "grid", UI_TYPE_GRID_LAYOUT },
		{ "splitter", UI_TYPE_SPLITTER } };
	for ( const auto& variant : variants ) {
		auto* widget = root->find<UIWidget>( variant.id );
		ASSERT_TRUE( widget && widget->isType( variant.type ) );
		auto* commands = dynamic_cast<WidgetCommandExecuter*>( widget );
		ASSERT_TRUE( commands );
		EXPECT_TRUE( widget->getOwnKeyBindings() == &commands->getKeyBindings() );

		int localCalls = 0;
		commands->getKeyBindings().addKeybind( shortcut, "local" );
		commands->setCommand( "local", [&] { ++localCalls; } );
		if ( auto* child = widget->find( "focused" ) )
			child->setFocus();
		else
			widget->setFocus();

		const auto previousParentCalls = parentCalls;
		auto* dispatcher = scene->getEventDispatcher();
		dispatcher->sendKeyDown( shortcut.key, SCANCODE_F, 0, shortcut.mod );
		EXPECT_EQ( 1, localCalls );
		EXPECT_EQ( previousParentCalls, parentCalls );
		commands->unsetCommand( "local" );
		dispatcher->sendKeyDown( shortcut.key, SCANCODE_F, 0, shortcut.mod );
		EXPECT_EQ( previousParentCalls + 1, parentCalls );
	}

	EXPECT_EQ( UIOrientation::Horizontal,
			   root->find<UILinearLayout>( "horizontal" )->getOrientation() );
	EXPECT_EQ( UIOrientation::Vertical,
			   root->find<UILinearLayout>( "vertical" )->getOrientation() );
}

UTEST( UINode, PixelSizesClampToZeroWithoutExplicitMinimums ) {
	for ( Float density : { 1.f, 2.f } ) {
		UIApplication app( WindowSettings( 320, 240, "Nonnegative pixel sizes" ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), density ) );
		auto* widget = UIWidget::New();
		const auto fitted = widget->fitMinMaxSizePx( { -20, -30 } );
		EXPECT_EQ( fitted.x, 0.f );
		EXPECT_EQ( fitted.y, 0.f );
		widget->setPixelsSize( -20, -30 );
		EXPECT_EQ( widget->getPixelsSize().x, 0.f );
		EXPECT_EQ( widget->getPixelsSize().y, 0.f );
		// Shrinking a padded container below its padding must not give its child a negative size.
		widget->setPixelsSize( 200, 0 );
		auto* child = UIWidget::New();
		child->setParent( widget );
		child->setPixelsSize( widget->getPixelsSize().x, widget->getPixelsSize().y - 4 );
		EXPECT_EQ( child->getPixelsSize().y, 0.f );
	}
}

UTEST( UINode, PixelMinimumsAndChangingEmConstraints ) {
	for ( Float density : { 1.f, 2.f } ) {
		UIApplication app( WindowSettings( 320, 240, "Pixel sizing constraints" ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), density ) );
		auto* widget = UIWidget::New();
		widget->setMinSize( { 10, 20 } );
		widget->setPixelsSize( -10, -10 );
		EXPECT_EQ( widget->getPixelsSize().x, 10 * density );
		EXPECT_EQ( widget->getPixelsSize().y, 20 * density );
		widget->setPixelsSize( 40 * density, 50 * density );
		EXPECT_EQ( widget->getPixelsSize().x, 40 * density );
		EXPECT_EQ( widget->getPixelsSize().y, 50 * density );

		auto* text = UITextView::New();
		text->setFontSize( 12 * density );
		auto* relative = UIWidget::New();
		relative->setParent( text );
		relative->setMinSizeEq( "1em", "1em" );
		relative->setMaxSizeEq( "1em", "1em" );
		for ( Uint32 fontSize : { 12u, 6u, 24u, 3u } ) {
			text->setFontSize( fontSize * density );
			relative->setPixelsSize( 100 * density, 100 * density );
			EXPECT_EQ( relative->getPixelsSize().x, fontSize * density );
			EXPECT_EQ( relative->getPixelsSize().y, fontSize * density );
		}
	}
}

// The limits only exist in the widgets that set one.
UTEST( UINodeSizeLimits, ApplyWithAndWithoutLimits ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - Size limits Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* widget = UIWidget::New();
	widget->setParent( app.getUI()->getRoot() );
	EXPECT_TRUE( Sizef::Zero == widget->getCurMinSize() );
	EXPECT_TRUE( widget->getMinWidthEq().empty() );
	EXPECT_TRUE( widget->getMaxHeightEq().empty() );

	widget->setPixelsSize( 50, 40 );
	EXPECT_TRUE( Sizef( 50, 40 ) == widget->getPixelsSize() );
	widget->setPixelsSize( -10, -20 );
	EXPECT_TRUE( Sizef::Zero == widget->getPixelsSize() );

	widget->setMinSize( { 30, 20 } );
	EXPECT_TRUE( Sizef( 30, 20 ) == widget->getPixelsSize() );
	widget->setMaxWidthEq( "60px" );
	widget->setMaxHeightEq( "70px" );
	widget->setPixelsSize( 100, 100 );
	EXPECT_TRUE( Sizef( 60, 70 ) == widget->getPixelsSize() );

	// Another tag drops the minimum, which can come from the rules of the old one.
	widget->setElementTag( "othertag" );
	EXPECT_TRUE( Sizef::Zero == widget->getCurMinSize() );
	EXPECT_STDSTREQ( std::string( "60px" ), widget->getMaxWidthEq() );

	widget->setMaxWidthEq( "none" );
	EXPECT_TRUE( widget->getMaxWidthEq().empty() );
	widget->setPixelsSize( 100, 100 );
	EXPECT_TRUE( Sizef( 100, 70 ) == widget->getPixelsSize() );
}

UTEST( UILinearLayout, AlignAgainstLayoutUsesParentPadding ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - UILinearLayout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* parent = UIWidget::New();
	parent->setPixelsSize( 200, 120 );
	parent->setPadding( { 10, 20, 30, 40 } );
	parent->setParent( app.getUI()->getRoot() );

	UILinearLayout* layout = UILinearLayout::NewVertical();
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setPixelsSize( 50, 20 );
	layout->setLayoutGravity( UI_HALIGN_CENTER | UI_VALIGN_CENTER );
	layout->setParent( parent );

	app.getUI()->updateDirtyLayouts();

	EXPECT_NEAR( 65.f, layout->getPixelsPosition().x, 0.1f );
	EXPECT_NEAR( 40.f, layout->getPixelsPosition().y, 0.1f );
}

// Each child that changes its size during a layout pass used to lay out all its siblings again, so
// the time it took to size a list grew with the square of its length.
UTEST( UILinearLayout, ChildrenResizedInALayoutPassUpdateTheListOnce ) {
	UIApplication app(
		WindowSettings( 640, 480, "eepp - UILinearLayout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UILinearLayout* list = UILinearLayout::NewVertical();
	list->setParent( app.getUI()->getRoot() );
	list->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	list->setPixelsSize( 400, 0 );

	const int count = 200;
	std::vector<UILinearLayout*> cards;
	std::vector<UITextView*> bodies;
	for ( int i = 0; i < count; i++ ) {
		UILinearLayout* card = UILinearLayout::NewHorizontal();
		card->setParent( list );
		card->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
		UILinearLayout* text = UILinearLayout::NewVertical();
		text->setParent( card );
		text->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
		text->setPixelsSize( 150 + i % 3 * 50, 0 );
		UITextView* body = UITextView::New();
		body->setParent( text );
		body->setWordWrap( true );
		body->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::WrapContent );
		body->setText( "A message that is long enough to need several lines in a narrow list, so "
					   "that its height depends on the width of the list that holds it." );
		cards.push_back( card );
		bodies.push_back( body );
	}
	Uint64 moves = 0;
	cards.back()->on( Event::OnPositionChange, [&moves]( const Event* ) { moves++; } );
	app.getUI()->updateDirtyLayouts();

	Float y = 0;
	for ( int i = 0; i < count; i++ ) {
		EXPECT_NEAR( y, cards[i]->getPixelsPosition().y, 0.1f );
		EXPECT_NEAR( list->getPixelsSize().getWidth(), cards[i]->getPixelsSize().getWidth(), 0.1f );
		EXPECT_GE( cards[i]->getPixelsSize().getHeight() + 0.1f,
				   bodies[i]->getPixelsSize().getHeight() );
		EXPECT_GT( bodies[i]->getPixelsSize().getHeight(), 0.f );
		y += eeceil( cards[i]->getPixelsSize().getHeight() );
	}
	EXPECT_NEAR( y, list->getPixelsSize().getHeight(), 0.1f );

	// The last card moves when the list is laid out, never once per card before it.
	EXPECT_GE( moves, (Uint64)1 );
	EXPECT_LE( moves, (Uint64)4 );
}

UTEST( UILinearLayout, CrossAxisAlignmentUsesOwnPadding ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - UILinearLayout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UILinearLayout* vertical = UILinearLayout::NewVertical();
	vertical->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	vertical->setPixelsSize( 200, 120 );
	vertical->setPadding( { 10, 20, 30, 40 } );
	vertical->setParent( app.getUI()->getRoot() );

	UIWidget* centered = UIWidget::New();
	centered->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	centered->setPixelsSize( 50, 20 );
	centered->setLayoutGravity( UI_HALIGN_CENTER );
	centered->setParent( vertical );

	UIWidget* right = UIWidget::New();
	right->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	right->setPixelsSize( 50, 20 );
	right->setLayoutGravity( UI_HALIGN_RIGHT );
	right->setParent( vertical );

	UILinearLayout* horizontal = UILinearLayout::NewHorizontal();
	horizontal->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	horizontal->setPixelsSize( 200, 120 );
	horizontal->setPadding( { 10, 20, 30, 40 } );
	horizontal->setParent( app.getUI()->getRoot() );

	UIWidget* middle = UIWidget::New();
	middle->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	middle->setPixelsSize( 50, 20 );
	middle->setLayoutGravity( UI_VALIGN_CENTER );
	middle->setParent( horizontal );

	UIWidget* bottom = UIWidget::New();
	bottom->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	bottom->setPixelsSize( 50, 20 );
	bottom->setLayoutGravity( UI_VALIGN_BOTTOM );
	bottom->setParent( horizontal );

	app.getUI()->updateDirtyLayouts();

	EXPECT_NEAR( 65.f, centered->getPixelsPosition().x, 0.1f );
	EXPECT_NEAR( 120.f, right->getPixelsPosition().x, 0.1f );
	EXPECT_NEAR( 40.f, middle->getPixelsPosition().y, 0.1f );
	EXPECT_NEAR( 60.f, bottom->getPixelsPosition().y, 0.1f );
}

UTEST( UILinearLayout, HorizontalWeightsNormalizeAcrossVisibleChildren ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - UILinearLayout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UILinearLayout* layout = UILinearLayout::NewHorizontal();
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setPixelsSize( 300, 100 );
	layout->setParent( app.getUI()->getRoot() );

	const auto addChild = [layout]( Float weight ) {
		UIWidget* child = UIWidget::New();
		child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		child->setPixelsSize( 0, 20 );
		child->setLayoutWeight( weight );
		child->setParent( layout );
		return child;
	};
	UIWidget* first = addChild( 1 );
	UIWidget* middle = addChild( 2 );
	UIWidget* last = addChild( 1 );

	app.getUI()->updateDirtyLayouts();
	EXPECT_NEAR( 75.f, first->getPixelsSize().getWidth(), 0.1f );
	EXPECT_NEAR( 150.f, middle->getPixelsSize().getWidth(), 0.1f );
	EXPECT_NEAR( 75.f, last->getPixelsSize().getWidth(), 0.1f );

	middle->setVisible( false );
	app.getUI()->updateDirtyLayouts();
	EXPECT_NEAR( 150.f, first->getPixelsSize().getWidth(), 0.1f );
	EXPECT_NEAR( 150.f, last->getPixelsSize().getWidth(), 0.1f );
}

UTEST( UILinearLayout, HorizontalWeightAccountsForFixedSiblingMargins ) {
	UIApplication app(
		WindowSettings( 480, 240, "eepp - UILinearLayout Margin Weight Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UIWidget* parent = UIWidget::New();
	parent->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	parent->setPixelsSize( 400, 100 );
	parent->setPadding( { 12, 0, 12, 0 } );
	parent->setParent( app.getUI()->getRoot() );

	UILinearLayout* layout = UILinearLayout::NewHorizontal();
	layout->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
	layout->setParent( parent );

	UIWidget* weighted = UIWidget::New();
	weighted->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	weighted->setPixelsSize( 0, 30 );
	weighted->setLayoutWeight( 1 );
	weighted->setParent( layout );

	for ( int i = 0; i < 3; ++i ) {
		UIWidget* fixed = UIWidget::New();
		fixed->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		fixed->setPixelsSize( 60, 30 );
		fixed->setLayoutMarginLeft( 8 );
		fixed->setParent( layout );
	}

	app.getUI()->updateDirtyLayouts();

	EXPECT_NEAR( 172.f, weighted->getPixelsSize().getWidth(), 0.1f );
	EXPECT_NEAR( 376.f, layout->getLastChild()->asType<UIWidget>()->getPixelsPosition().x + 60.f,
				 0.1f );
}

UTEST( UILinearLayout, VerticalWeightsNormalize ) {
	UIApplication app(
		WindowSettings( 320, 240, "eepp - UILinearLayout Test", WindowStyle::Default,
						WindowBackend::Default, 32 ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1 ) );

	UILinearLayout* layout = UILinearLayout::NewVertical();
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setPixelsSize( 100, 200 );
	layout->setParent( app.getUI()->getRoot() );

	UIWidget* first = UIWidget::New();
	first->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	first->setPixelsSize( 20, 0 );
	first->setLayoutWeight( 1 );
	first->setParent( layout );

	UIWidget* second = UIWidget::New();
	second->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	second->setPixelsSize( 20, 0 );
	second->setLayoutWeight( 3 );
	second->setParent( layout );

	app.getUI()->updateDirtyLayouts();
	EXPECT_NEAR( 50.f, first->getPixelsSize().getHeight(), 0.1f );
	EXPECT_NEAR( 150.f, second->getPixelsSize().getHeight(), 0.1f );
}

UTEST( UILinearLayout, FractionalWeightsAndMarginsKeepChildrenInside ) {
	for ( Float density : { 1.f, 1.25f, 1.5f, 2.f } ) {
		UIApplication app( WindowSettings( 640, 480, "Weighted pixel rounding",
										   WindowStyle::Default, WindowBackend::Default, 32 ),
						   UIApplication::Settings(
							   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), density ) );
		auto* ui = app.getUI();
		for ( auto orientation : { UIOrientation::Horizontal, UIOrientation::Vertical } ) {
			auto* layout = UILinearLayout::New();
			layout->setOrientation( orientation );
			layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
			layout->setPadding( { 1, 1, 1, 1 } );
			layout->setParent( ui->getRoot() );
			auto* first = UIWidget::New();
			auto* second = UIWidget::New();
			auto* trailing = UIWidget::New();
			for ( auto* child : { first, second, trailing } ) {
				child->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
				child->setLayoutMargin( { 6, 6, 4, 4 } );
				child->setParent( layout );
			}
			first->setLayoutWeight( 0.8f );
			second->setLayoutWeight( 0.2f );
			trailing->setSize( 19, 19 );
			for ( auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
				layout->setDirection( direction );
				for ( Float size : { 401.f, 203.f, 402.f } ) {
					layout->setSize( size, size );
					ui->flushDirtyStyleAndLayout();
					const bool horizontal = orientation == UIOrientation::Horizontal;
					const auto padding = layout->getPixelsPadding();
					for ( auto* child : { first, second, trailing } ) {
						const Float start = horizontal ? child->getPixelsPosition().x
													   : child->getPixelsPosition().y;
						const Float length =
							horizontal ? child->getPixelsSize().x : child->getPixelsSize().y;
						const Float end = horizontal ? layout->getPixelsSize().x - padding.Right
													 : layout->getPixelsSize().y - padding.Bottom;
						EXPECT_GE( start, horizontal ? padding.Left : padding.Top );
						EXPECT_LE( start + length, end + 0.01f );
					}
					const Float a =
						horizontal ? first->getPixelsSize().x : first->getPixelsSize().y;
					const Float b =
						horizontal ? second->getPixelsSize().x : second->getPixelsSize().y;
					EXPECT_NEAR( 0.8f, a / ( a + b ), 0.01f );
				}
			}
			eeDelete( layout );
		}
	}
}
