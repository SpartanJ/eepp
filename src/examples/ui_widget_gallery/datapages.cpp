#include "datapages.hpp"
#include "gallery.hpp"
#include <cmath>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/scene/mouseevent.hpp>
#include <eepp/ui/abstract/uiabstractview.hpp>
#include <eepp/ui/charts/uichart.hpp>
#include <eepp/ui/charts/xydatasource.hpp>
#include <eepp/ui/models/filesystemmodel.hpp>
#include <eepp/ui/models/itemlistmodel.hpp>
#include <eepp/ui/models/observablelistmodel.hpp>
#include <eepp/ui/models/sortingproxymodel.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uilistview.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uitreeview.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/uiwidgettable.hpp>
#include <eepp/ui/uiwidgettablerow.hpp>

using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::UI::Charts;

namespace {

void logSelection( UIAbstractView* view, Gallery& gallery, const char* name ) {
	view->setOnSelection( [view, &gallery, name]( const Models::ModelIndex& index ) {
		gallery.log( String::format( "%s selected: %s", name,
									 view->getModel()->data( index ).toString().c_str() ) );
	} );
}

std::vector<GalleryPage> viewPages() {
	return {
		{ "ListView", "A one-column view of a model. This one is backed by an ObservableVector.",
		  R"xml(
			<vbox layout_width="match_parent" layout_height="match_parent">
				<ListView id="list" layout_width="match_parent" layout_height="0dp" layout_weight="1" />
				<hbox class="demo-hrow" margin-top="8dp">
					<TextInput id="item" layout_width="240dp" hint="New item" />
					<PushButton id="add" text="Add" icon="add" />
					<PushButton id="remove" text="Remove selected" icon="delete-bin" />
				</hbox>
			</vbox>
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  // Shared with the button callbacks; the model retains the storage itself.
			  auto items = std::make_shared<ObservableVector<std::string>>(
				  std::initializer_list<std::string>{ "Build eepp", "Run the unit tests",
													  "Update the documentation",
													  "Package a release" } );
			  auto* list = preview->find<UIListView>( "list" );
			  list->setModel( Models::ObservableListModel<std::string>::create( *items ) );
			  logSelection( list, gallery, "ListView" );
			  auto* input = preview->find<UITextInput>( "item" );
			  const auto add = [items, input] {
				  auto text = input->getText().toUtf8();
				  if ( !text.empty() ) {
					  items->pushBack( std::move( text ) );
					  input->setText( "" );
				  }
			  };
			  input->on( Event::OnPressEnter, [add]( const Event* ) { add(); } );
			  preview->find( "add" )->onClick( [add]( const MouseEvent* ) { add(); } );
			  preview->find( "remove" )->onClick( [items, list]( const MouseEvent* ) {
				  auto selected = list->getSelection().first();
				  if ( selected.isValid() )
					  items->erase( selected.row() );
			  } );
		  } },
		{ "TableView", "A multi-column view of a model. Click a column header to sort.",
		  R"xml(
			<TableView id="table" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto model = Models::ItemVectorListOwnerModel<std::string>::create(
				  4, { { "eepp", "Framework", "C++", "MIT" },
					   { "ecode", "Code editor", "C++", "MIT" },
					   { "eterm", "Terminal emulator", "C++", "MIT" },
					   { "eefm", "File manager", "C++", "MIT" },
					   { "eproc", "System monitor", "C++", "MIT" },
					   { "eeiv", "Image viewer", "C++", "MIT" } } );
			  model->setColumnName( 0, "Name" );
			  model->setColumnName( 1, "Kind" );
			  model->setColumnName( 2, "Language" );
			  model->setColumnName( 3, "License" );
			  auto* table = preview->find<UITableView>( "table" );
			  table->setModel( Models::SortingProxyModel::New( model ) );
			  table->setAutoColumnsWidth( true );
			  logSelection( table, gallery, "TableView" );
		  } },
		{ "TreeView", "A hierarchical view of a model. This one browses the assets directory.",
		  R"xml(
			<TreeView id="tree" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& gallery ) {
			  auto* tree = preview->find<UITreeView>( "tree" );
			  auto model = Models::FileSystemModel::New(
				  "assets", Models::FileSystemModel::Mode::FilesAndDirectories, {}, nullptr,
				  gallery.getUI()->getThreadPool() );
			  tree->setModel( model );
			  tree->setColumnsHidden(
				  { Models::FileSystemModel::Column::Icon, Models::FileSystemModel::Column::Owner,
					Models::FileSystemModel::Column::Group, Models::FileSystemModel::Column::Inode,
					Models::FileSystemModel::Column::SymlinkTarget,
					Models::FileSystemModel::Column::Permissions,
					Models::FileSystemModel::Column::ModificationTime,
					Models::FileSystemModel::Column::Path },
				  true );
			  tree->setExpandersAsIcons( true );
			  tree->setAutoColumnsWidth( true );
			  logSelection( tree, gallery, "TreeView" );
		  } },
		{ "WidgetTable", "A table whose cells are arbitrary widgets, built from C++.",
		  R"xml(
			<WidgetTable id="table" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* table = preview->find<UIWidgetTable>( "table" );
			  table->setColumnsCount( 3 );
			  table->setRowHeight( PixelDensity::dpToPxI( 32 ) );
			  table->setColumnWidth( 0, PixelDensity::dpToPxI( 160 ) );
			  table->setColumnWidth( 1, PixelDensity::dpToPxI( 200 ) );
			  table->setColumnWidth( 2, PixelDensity::dpToPxI( 120 ) );
			  const char* tasks[] = { "Download", "Extract", "Compile", "Link", "Package" };
			  int progress = 100;
			  for ( const char* task : tasks ) {
				  auto* row = UIWidgetTableRow::New();
				  table->add( row );
				  auto* name = UITextView::New();
				  name->setText( task );
				  row->setColumn( 0, name );
				  auto* bar = UIProgressBar::New();
				  bar->setProgress( progress );
				  bar->setDisplayPercent( true );
				  row->setColumn( 1, bar );
				  auto* done = UICheckBox::New();
				  done->setText( "Done" );
				  done->setChecked( progress == 100 );
				  row->setColumn( 2, done );
				  progress = eemax( 0, progress - 30 );
			  }
		  } },
		{ "Chart", "Line charts with axes, tooltips and zoom. Hover, drag and use the wheel.",
		  R"xml(
			<Chart id="chart" layout_width="match_parent" layout_height="match_parent" />
		  )xml",
		  []( UIWidget* preview, Gallery& ) {
			  auto* chart = preview->find<UIChart>( "chart" );
			  chart->xAxis().setLabel( "Time (s)" );
			  chart->yAxis().setLabel( "Amplitude" );
			  const auto wave = []( double phase, double frequency ) {
				  std::vector<ChartPoint> points;
				  points.reserve( 400 );
				  for ( size_t i = 0; i < 400; ++i ) {
					  const double x = static_cast<double>( i ) * 0.05;
					  points.push_back( { x, std::sin( x * frequency + phase ) } );
				  }
				  return points;
			  };
			  auto& sine = chart->addLineSeries( "Sine" );
			  sine.setColor( Color( 83, 179, 255 ) );
			  sine.setWidth( 2.f );
			  sine.setFilled( true );
			  sine.setPoints( wave( 0, 1 ) );
			  auto& cosine = chart->addLineSeries( "Cosine x2" );
			  cosine.setColor( Color( 255, 177, 77 ) );
			  cosine.setWidth( 2.f );
			  cosine.setPoints( wave( EE_PI / 2, 2 ) );
		  } },
	};
}

} // namespace

void DataPages::add( Gallery& gallery ) {
	gallery.addCategory( "Data views", viewPages() );
}
