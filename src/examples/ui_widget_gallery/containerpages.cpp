#include "containerpages.hpp"
#include "gallery.hpp"
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/mouseevent.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistackwidget.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uiviewpager.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/keycodes.hpp>

using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::Window;

namespace {

std::vector<GalleryPage> layoutPages() {
	return {
		{ "LinearLayout",
		  "Stacks children vertically (vbox) or horizontally (hbox). A child with a zero size and "
		  "a "
		  "weight takes a share of the remaining space.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<TextView class="demo-label" text="hbox with weights 1, 2 and 1" />
				<hbox class="demo-row" layout_width="match_parent" layout_height="48dp">
					<TextView class="demo-box" text="1" layout_width="0dp" layout_weight="1" layout_height="match_parent" />
					<TextView class="demo-box" text="2" layout_width="0dp" layout_weight="2" layout_height="match_parent" margin-left="8dp" />
					<TextView class="demo-box" text="1" layout_width="0dp" layout_weight="1" layout_height="match_parent" margin-left="8dp" />
				</hbox>
				<TextView class="demo-label" text="vbox with a header, a flexible body and a footer" />
				<vbox layout_width="match_parent" layout_height="0dp" layout_weight="1">
					<TextView class="demo-box" text="Header (wrap_content)" layout_width="match_parent" />
					<TextView class="demo-box" text="Body (0dp, weight 1)" layout_width="match_parent" layout_height="0dp" layout_weight="1" margin-top="8dp" />
					<TextView class="demo-box" text="Footer (wrap_content)" layout_width="match_parent" margin-top="8dp" />
				</vbox>
			</vbox>
		  )xml",
		  {} },
		{ "RelativeLayout",
		  "Positions children against the parent with layout_gravity, or against siblings with "
		  "layout_to_*_of.",
		  R"xml(
			<RelativeLayout layout_width="match_parent" layout_height="match_parent" class="demo-box">
				<TextView id="center" class="demo-box" text="Centered" layout_gravity="center" />
				<TextView class="demo-box" text="Top left" layout_gravity="top|left" />
				<TextView class="demo-box" text="Top right" layout_gravity="top|right" />
				<TextView class="demo-box" text="Bottom left" layout_gravity="bottom|left" />
				<TextView class="demo-box" text="Bottom right" layout_gravity="bottom|right" />
				<TextView class="demo-box" text="Right of centered" layout_to_right_of="center" layout_gravity="center_vertical" margin-left="8dp" />
				<TextView class="demo-box" text="Below centered" layout_to_bottom_of="center" layout_gravity="center_horizontal" margin-top="8dp" />
			</RelativeLayout>
		  )xml",
		  {} },
		{ "GridLayout",
		  "Lays children out in cells of equal size or weight. This is the native grid, not CSS "
		  "grid.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<TextView class="demo-label" text="Weighted columns, fixed 48dp rows" />
				<GridLayout layout_width="match_parent" layout_height="wrap_content" column-mode="weight" column-weight="0.25" row-mode="size" row-height="48dp" column-margin="8dp" row-margin="8dp">
					<TextView class="demo-box" text="1" />
					<TextView class="demo-box" text="2" />
					<TextView class="demo-box" text="3" />
					<TextView class="demo-box" text="4" />
					<TextView class="demo-box" text="5" />
					<TextView class="demo-box" text="6" />
					<TextView class="demo-box" text="7" />
				</GridLayout>
				<TextView class="demo-label" text="Fixed 64dp cells" margin-top="12dp" />
				<GridLayout layout_width="match_parent" layout_height="wrap_content" column-mode="size" row-mode="size" column-width="64dp" row-height="64dp">
					<Image src="file://assets/tiles/1.png" />
					<Image src="file://assets/tiles/2.png" />
					<Image src="file://assets/tiles/3.png" />
					<Image src="file://assets/tiles/4.png" />
					<Image src="file://assets/tiles/5.png" />
					<Image src="file://assets/tiles/6.png" />
				</GridLayout>
			</vbox>
		  )xml",
		  {} },
		{ "FlowLayout",
		  "Places children in a row and wraps to the next one when the width runs out. Resize the "
		  "sidebar to see the chips reflow.",
		  R"xml(
			<FlowLayout layout_width="match_parent" layout_height="wrap_content">
				<PushButton text="C++" margin="4dp" />
				<PushButton text="Lua" margin="4dp" />
				<PushButton text="Python" margin="4dp" />
				<PushButton text="Rust" margin="4dp" />
				<PushButton text="JavaScript" margin="4dp" />
				<PushButton text="TypeScript" margin="4dp" />
				<PushButton text="Go" margin="4dp" />
				<PushButton text="Zig" margin="4dp" />
				<PushButton text="Odin" margin="4dp" />
				<PushButton text="Haskell" margin="4dp" />
				<PushButton text="OCaml" margin="4dp" />
				<PushButton text="Kotlin" margin="4dp" />
				<PushButton text="Swift" margin="4dp" />
				<PushButton text="Objective-C" margin="4dp" />
				<PushButton text="Elixir" margin="4dp" />
				<PushButton text="Erlang" margin="4dp" />
				<PushButton text="Clojure" margin="4dp" />
				<PushButton text="Common Lisp" margin="4dp" />
				<PushButton text="Fortran" margin="4dp" />
				<PushButton text="COBOL" margin="4dp" />
			</FlowLayout>
		  )xml",
		  {} },
		{ "ScrollView",
		  "Scrolls content larger than itself. With touch-drag the content can also be dragged, "
		  "as on a touch screen.",
		  R"xml(
			<hbox layout_width="match_parent" layout_height="match_parent">
				<ScrollView id="scroll" layout_width="0dp" layout_weight="1" layout_height="match_parent" class="demo-box">
					<vbox layout_width="match_parent" layout_height="wrap_content">
						<TextView class="demo-box" text="Item 1" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 2" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 3" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 4" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 5" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 6" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 7" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 8" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 9" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 10" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 11" layout_width="match_parent" layout_height="40dp" margin-bottom="4dp" />
						<TextView class="demo-box" text="Item 12" layout_width="match_parent" layout_height="40dp" />
					</vbox>
				</ScrollView>
				<ScrollView layout_width="0dp" layout_weight="1" layout_height="match_parent" margin-left="12dp" class="demo-box" touch-drag="true">
					<Image src="file://assets/sprites/7.png" scale-type="none" />
				</ScrollView>
			</hbox>
		  )xml",
		  {} },
		{ "Splitter",
		  "Two resizable panes separated by a draggable divider. Splitters can be nested.",
		  R"xml(
			<Splitter layout_width="match_parent" layout_height="match_parent" orientation="horizontal" splitter-partition="30%">
				<TextView class="demo-box" text="Left pane" />
				<Splitter orientation="vertical" splitter-partition="60%">
					<TextView class="demo-box" text="Top right pane" />
					<TextView class="demo-box" text="Bottom right pane" />
				</Splitter>
			</Splitter>
		  )xml",
		  {} },
		{ "TabWidget", "A set of pages selected through tabs. These tabs can be closed.",
		  R"xml(
			<TabWidget id="tabs" layout_width="match_parent" layout_height="match_parent" tab-closable="true">
				<TextView id="tab1" class="demo-box" text="First page" />
				<TextView id="tab2" class="demo-box" text="Second page" />
				<TextView id="tab3" class="demo-box" text="Third page" />
				<Tab text="First" owns="tab1" icon="document-new" />
				<Tab text="Second" owns="tab2" />
				<Tab text="Third" owns="tab3" />
			</TabWidget>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  preview->find( "tabs" )->on( Event::OnTabSelected, [&gallery]( const Event* event ) {
				  auto* tabs = event->getNode()->asType<UITabWidget>();
				  if ( tabs->getTabSelected() )
					  gallery.log( "Tab selected: " + tabs->getTabSelected()->getText() );
			  } );
		  } },
		{ "StackWidget",
		  "Shows one child at a time. Unlike TabWidget it has no tabs; the application picks the "
		  "visible child.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<hbox class="demo-hrow">
					<PushButton id="show_red" text="Red" />
					<PushButton id="show_green" text="Green" />
					<PushButton id="show_blue" text="Blue" />
				</hbox>
				<StackWidget id="stack" layout_width="match_parent" layout_height="0dp" layout_weight="1">
					<TextView id="red" class="demo-box" text="Red page" background-color="#c0392b" />
					<TextView id="green" class="demo-box" text="Green page" background-color="#27ae60" />
					<TextView id="blue" class="demo-box" text="Blue page" background-color="#2980b9" />
				</StackWidget>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* stack = preview->find<UIStackWidget>( "stack" );
			  for ( const char* color : { "red", "green", "blue" } ) {
				  auto* page = preview->find<UIWidget>( color );
				  preview->find( std::string( "show_" ) + color )
					  ->onClick(
						  [stack, page]( const MouseEvent* ) { stack->setActiveWidget( page ); } );
			  }
		  } },
		{ "ViewPager", "Pages that are swiped with the mouse or touch. Drag the content sideways.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<ViewPager id="pager" layout_width="match_parent" layout_height="0dp" layout_weight="1">
					<TextView class="demo-box" text="Page 1: drag left" />
					<TextView class="demo-box" text="Page 2" />
					<TextView class="demo-box" text="Page 3" />
					<TextView class="demo-box" text="Page 4: drag right" />
				</ViewPager>
				<hbox class="demo-hrow" layout_gravity="center_horizontal" margin-top="8dp">
					<PushButton id="previous" icon="arrow-left-s" />
					<TextView id="page" text="1 / 4" />
					<PushButton id="next" icon="arrow-right-s" />
				</hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* pager = preview->find<UIViewPager>( "pager" );
			  auto* page = preview->find<UITextView>( "page" );
			  pager->on( Event::OnPageChanged, [pager, page, &gallery]( const Event* ) {
				  page->setText( String::format( "%d / %d", pager->getCurrentPage() + 1,
												 pager->getTotalPages() ) );
				  gallery.log(
					  String::format( "ViewPager page: %d", pager->getCurrentPage() + 1 ) );
			  } );
			  preview->find( "previous" )->onClick( [pager]( const MouseEvent* ) {
				  pager->setCurrentPage( eemax( 0, pager->getCurrentPage() - 1 ), true );
			  } );
			  preview->find( "next" )->onClick( [pager]( const MouseEvent* ) {
				  pager->setCurrentPage(
					  eemin( pager->getTotalPages() - 1, pager->getCurrentPage() + 1 ), true );
			  } );
		  } },
	};
}

// Windows are created by the page buttons, so their layout lives outside the page layout. The
// flags are filled in per window.
constexpr const char* WindowLayout = R"xml(
	<windowvbox layout_width="360dp" layout_height="220dp" window-flags="%s">
		<vbox layout_width="match_parent" layout_height="match_parent" padding="12dp">
			<TextView layout_width="match_parent" layout_height="0dp" layout_weight="1" word-wrap="true"
					  text="A window inside the application scene. Drag it by the title bar and resize it from its borders." />
			<PushButton id="close" text="Close" layout_gravity="right" />
		</vbox>
	</windowvbox>
)xml";

void openWindow( Gallery& gallery, const String& title, bool modal ) {
	const std::string layout(
		String::format( WindowLayout, modal ? "default|maximize|resizeable|shadow|modal"
											: "default|maximize|resizeable|shadow" ) );
	auto* window = gallery.getUI()->loadLayoutFromString( layout )->asType<UIWindow>();
	window->setTitle( title );
	window->find( "close" )->onClick( [window]( const MouseEvent* ) { window->closeWindow(); } );
	window->on( Event::OnWindowClose,
				[&gallery, title]( const Event* ) { gallery.log( "Window closed: " + title ); } );
	window->center();
	gallery.log( "Window opened: " + title );
}

std::vector<GalleryPage> windowPages() {
	return {
		{ "Window",
		  "Windows that live inside the application scene: movable, resizable, optionally modal.",
		  R"xml(
			<hbox class="demo-hrow">
				<PushButton id="open" text="Open window" icon="window" />
				<PushButton id="open_modal" text="Open modal window" />
			</hbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  preview->find( "open" )->onClick(
				  [&gallery]( const MouseEvent* ) { openWindow( gallery, "Window", false ); } );
			  preview->find( "open_modal" )->onClick( [&gallery]( const MouseEvent* ) {
				  openWindow( gallery, "Modal window", true );
			  } );
		  } },
		{ "MenuBar",
		  "An application menu bar. Its menus, check boxes, radio buttons, separators and "
		  "submenus are all declared in the layout.",
		  R"xml(
			<vbox layout_width="match_parent">
				<MenuBar id="menubar" layout_width="match_parent">
					<menu text="File">
						<item text="New" icon="document-new" />
						<item text="Open..." icon="document-open" />
						<submenu text="Recent">
							<item text="first.txt" />
							<item text="second.txt" />
						</submenu>
						<separator />
						<item text="Save" icon="document-save" />
						<separator />
						<item text="Quit" icon="quit" />
					</menu>
					<menu text="View">
						<checkbox text="Show sidebar" active="true" />
						<checkbox text="Show status bar" />
						<separator />
						<radiobutton text="Small icons" />
						<radiobutton text="Large icons" active="true" />
					</menu>
					<menu text="Help">
						<item text="About" icon="help" />
					</menu>
				</MenuBar>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* menuBar = preview->find<UIMenuBar>( "menubar" );
			  for ( Uint32 i = 0; i < menuBar->getButtonsCount(); ++i ) {
				  menuBar->getPopUpMenu( i )->on(
					  Event::OnItemClicked, [&gallery]( const Event* event ) {
						  gallery.log( "Menu item clicked: " +
									   event->getNode()->asType<UIMenuItem>()->getText() );
					  } );
			  }
		  } },
		{ "PopUpMenu", "A context menu. Right click the box, or use the button.",
		  R"xml(
			<vbox layout_width="match_parent">
				<TextView id="target" class="demo-box" text="Right click here" layout_width="320dp" layout_height="120dp" />
				<PushButton id="open" text="Open menu" margin-top="8dp" />
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  const auto showMenu = [&gallery]() {
				  UIPopUpMenu* menu = UIPopUpMenu::New();
				  menu->add(
					  "Cut",
					  gallery.getUI()->findIconDrawable( "cut", PixelDensity::dpToPxI( 16 ) ),
					  "Ctrl+X" );
				  menu->add(
					  "Copy",
					  gallery.getUI()->findIconDrawable( "copy", PixelDensity::dpToPxI( 16 ) ),
					  "Ctrl+C" );
				  menu->add(
					  "Paste",
					  gallery.getUI()->findIconDrawable( "paste", PixelDensity::dpToPxI( 16 ) ),
					  "Ctrl+V" );
				  menu->addSeparator();
				  menu->addCheckBox( "Word wrap", true );
				  menu->addRadioButton( "Left to right", true );
				  menu->addRadioButton( "Right to left" );
				  menu->addSeparator();
				  UIPopUpMenu* more = UIPopUpMenu::New();
				  more->add( "Select all" );
				  more->add( "Select line" );
				  menu->addSubMenu( "More", {}, more );
				  menu->on( Event::OnItemClicked, [&gallery]( const Event* event ) {
					  gallery.log( "PopUpMenu item clicked: " +
								   event->getNode()->asType<UIMenuItem>()->getText() );
				  } );
				  menu->showOverMouseCursor();
			  };
			  preview->find( "target" )
				  ->onClick( [showMenu]( const MouseEvent* ) { showMenu(); },
							 MouseButton::EE_BUTTON_RIGHT );
			  preview->find( "open" )->onClick( [showMenu]( const MouseEvent* ) { showMenu(); } );
		  } },
	};
}

} // namespace

void ContainerPages::add( Gallery& gallery ) {
	gallery.addCategory( "Layouts & containers", layoutPages() );
	gallery.addCategory( "Windows & menus", windowPages() );
}
