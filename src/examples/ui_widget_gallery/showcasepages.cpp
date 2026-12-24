#include "showcasepages.hpp"
#include "gallery.hpp"
#include <eepp/scene/event.hpp>
#include <eepp/scene/mouseevent.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uislider.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uitreeview.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwindow.hpp>

using namespace EE::Scene;

namespace {

std::vector<GalleryPage> overviewPages() {
	return {
		{ "Theme showcase",
		  "Common widgets arranged as a preferences dialog, to compare themes and color schemes at "
		  "a glance. The slider drives the progress bar.",
		  R"xml(
			<vbox id="showcase" layout_width="match_parent" layout_height="match_parent">
				<style>
					#showcase_toolbar { padding: 4dp 0; }
					#showcase_toolbar > * { layout-gravity: center_vertical; margin-right: 4dp; }
					#showcase_body { margin-top: 6dp; margin-bottom: 8dp; }
					.showcase-form { padding: 10dp; }
					.showcase-form > * { margin-bottom: 8dp; }
					.showcase-field > * { layout-gravity: center_vertical; margin-right: 8dp; }
					.showcase-field > TextView { min-width: 96dp; }
					.showcase-actions > * { layout-gravity: center_vertical; margin-left: 6dp; }
				</style>
				<MenuBar id="showcase_menu" layout_width="match_parent">
					<menu text="File">
						<item text="New" icon="document-new" />
						<item text="Open..." icon="document-open" />
						<separator />
						<item text="Quit" icon="quit" />
					</menu>
					<menu text="Edit">
						<item text="Undo" icon="undo" />
						<item text="Redo" icon="redo" enabled="false" />
						<separator />
						<checkbox text="Live preview" active="true" />
					</menu>
					<menu text="View">
						<radiobutton text="Compact" active="true" />
						<radiobutton text="Comfortable" />
					</menu>
					<menu text="Help">
						<item text="About" icon="help" />
					</menu>
				</MenuBar>
				<hbox id="showcase_toolbar" layout_width="match_parent" layout_height="wrap_content">
					<PushButton icon="document-new" tooltip="New" />
					<PushButton icon="document-open" tooltip="Open" />
					<PushButton icon="document-save" tooltip="Save" />
					<SelectButton text="Bold" select-on-click="true" selected="true" />
					<SelectButton text="Italic" select-on-click="true" />
					<SelectButton text="Underline" select-on-click="true" />
					<Widget layout_width="0dp" layout_height="1dp" layout_weight="1" />
					<TextInput layout_width="200dp" hint="Search settings" />
				</hbox>
				<hbox id="showcase_body" layout_width="match_parent" layout_height="0dp" layout_weight="1">
					<TabWidget layout_width="0dp" layout_weight="1" layout_height="match_parent" margin-right="8dp">
						<vbox id="showcase_general" class="showcase-form" layout_width="match_parent" layout_height="match_parent">
							<hbox class="showcase-field">
								<TextView text="Theme:" />
								<DropDownList layout_width="200dp" selected-text="Haiku">
									<item>Haiku</item>
									<item>Breeze</item>
									<item>Cupertino</item>
									<item>Fluent</item>
									<item>Nocturne</item>
									<item>Win10</item>
								</DropDownList>
							</hbox>
							<hbox class="showcase-field">
								<TextView text="Font size:" />
								<SpinBox layout_width="80dp" min-value="6" max-value="72" value="12" />
								<ComboBox layout_width="112dp" text="Noto Sans">
									<item>Noto Sans</item>
									<item>DejaVu Sans</item>
								</ComboBox>
							</hbox>
							<hbox class="showcase-field">
								<TextView text="Name:" />
								<TextInput layout_width="200dp" text="Workspace" />
							</hbox>
							<CheckBox text="Automatically pick secondary colors" checked="true" />
							<CheckBox text="Show hidden files" />
							<RadioButton text="Native control appearance" selected="true" />
							<RadioButton text="Flat control appearance" />
							<hbox class="showcase-field">
								<TextView text="Intensity:" />
								<Slider id="showcase_slider" layout_width="200dp" orientation="horizontal" max-value="100" value="65" />
								<TextView id="showcase_value" text="65%" />
							</hbox>
							<ProgressBar id="showcase_progress" layout_width="match_parent" progress="65" display-percent="true" />
						</vbox>
						<vbox id="showcase_colors" class="showcase-form" layout_width="match_parent" layout_height="match_parent">
							<ListBox layout_width="match_parent" layout_height="0dp" layout_weight="1">
								<item>Panel background</item>
								<item>Control background</item>
								<item>Window tab</item>
								<item>Keyboard navigation</item>
							</ListBox>
						</vbox>
						<vbox id="showcase_notes" class="showcase-form" layout_width="match_parent" layout_height="match_parent">
							<TextEdit layout_width="match_parent" layout_height="0dp" layout_weight="1"
									  text="Multi-line text.&#10;Select some of it to see the selection color." />
						</vbox>
						<Tab text="General" owns="showcase_general" />
						<Tab text="Colors" owns="showcase_colors" />
						<Tab text="Notes" owns="showcase_notes" />
					</TabWidget>
					<vbox layout_width="0dp" layout_weight="1" layout_height="match_parent">
						<TableView id="showcase_table" layout_width="match_parent" layout_height="0dp" layout_weight="1" />
						<TreeView id="showcase_tree" layout_width="match_parent" layout_height="0dp" layout_weight="1" margin-top="8dp" />
					</vbox>
				</hbox>
				<hbox class="showcase-actions" layout_width="match_parent" layout_height="wrap_content">
					<PushButton id="showcase_window" text="Open window" icon="window" margin-left="0dp" />
					<PushButton text="Disabled" enabled="false" />
					<Widget layout_width="0dp" layout_height="1dp" layout_weight="1" />
					<PushButton text="Defaults" />
					<PushButton text="Revert" />
					<PushButton text="Apply" />
				</hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* slider = preview->find<UISlider>( "showcase_slider" );
			  auto* value = preview->find<UITextView>( "showcase_value" );
			  auto* progress = preview->find<UIProgressBar>( "showcase_progress" );
			  slider->on( Event::OnValueChange, [slider, value, progress]( const Event* ) {
				  const int percent = (int)slider->getValue();
				  value->setText( String::format( "%d%%", percent ) );
				  progress->setProgress( percent );
			  } );

			  auto table = Models::ItemVectorListOwnerModel<std::string>::create(
				  3, { { "Panel background", "Surface", "#D8D8D8" },
					   { "Control background", "Surface", "#DEDEDE" },
					   { "Window tab", "Decoration", "#FFCB00" },
					   { "Keyboard navigation", "Accent", "#0000E5" },
					   { "Control mark", "Accent", "#1B528C" },
					   { "Selected item", "Selection", "#BEBEBE" } } );
			  table->setColumnName( 0, "Color" );
			  table->setColumnName( 1, "Role" );
			  table->setColumnName( 2, "Value" );
			  auto* tableView = preview->find<UITableView>( "showcase_table" );
			  tableView->setAutoColumnsWidth( true );
			  tableView->setModel( table );
			  tableView->setSelection( table->index( 2, 0 ) );

			  auto tree = Models::StringMapModel<std::string>::createOrdered(
				  { { "Controls", { "Buttons", "Check boxes", "Sliders" } },
					{ "Decorations", { "Window tab", "Borders" } } } );
			  auto* treeView = preview->find<UITreeView>( "showcase_tree" );
			  treeView->setHeadersVisible( false );
			  treeView->setAutoExpandOnSingleColumn( true );
			  treeView->setModel( tree );
			  treeView->expandAll();

			  preview->find( "showcase_window" )->onClick( [&gallery]( const MouseEvent* ) {
				  auto* window = gallery.getUI()
									 ->loadLayoutFromString( R"xml(
					<windowvbox layout_width="320dp" layout_height="140dp" window-flags="default|maximize|shadow">
						<vbox layout_width="match_parent" layout_height="match_parent" padding="12dp">
							<TextView layout_width="match_parent" layout_height="0dp" layout_weight="1" word-wrap="true"
									  text="Apply the new appearance to all open windows?" />
							<hbox layout_gravity="right">
								<PushButton id="cancel" text="Cancel" margin-right="6dp" />
								<PushButton id="ok" text="Apply" />
							</hbox>
						</vbox>
					</windowvbox>
				  )xml" )
									 ->asType<UIWindow>();
				  window->setTitle( "Appearance" );
				  for ( const char* id : { "cancel", "ok" } ) {
					  window->find( id )->onClick(
						  [window]( const MouseEvent* ) { window->closeWindow(); } );
				  }
				  window->center();
				  gallery.log( "Showcase window opened" );
			  } );
		  } },
	};
}

} // namespace

void ShowcasePages::add( Gallery& gallery ) {
	gallery.addCategory( "Overview", overviewPages() );
}
