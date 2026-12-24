#include "spreadsheet.hpp"
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/ui/abstract/uiabstracttableview.hpp>
#include <eepp/ui/abstract/uiabstractview.hpp>
#include <eepp/ui/models/model.hpp>
#include <eepp/ui/models/modeleditingdelegate.hpp>
#include <eepp/ui/models/modelindex.hpp>
#include <eepp/ui/models/modelrole.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uiwidget.hpp>

using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::UI;

// Reference https://eugenkiss.github.io/7guis/tasks/#cells
EE_MAIN_FUNC int main( int, char** ) {
	UIApplication app( { 1280, 768, "eepp - 7GUIs - Cells" } );
	UIWidget* rlay = app.getUI()->loadLayoutFromString( R"xml(
	<style>
		.font_theme_normal { color: var(--font); }
		.font_theme_success { color: var(--theme-success); }
		.font_theme_warning { color: var(--theme-warning); }
		.font_theme_error { color: var(--theme-error); }
		#sheet tableview::cell {
			border-type: inside;
			border-right: 1dprd solid var(--button-border);
			border-bottom: 1dprd solid var(--button-border);
		}
		#sheet tableview::header::column { text-align: center; }
	</style>
	<RelativeLayout layout_width="match_parent" layout_height="match_parent">
		<TableView id="sheet" layout_width="match_parent" layout_height="match_parent" />
	</RelativeLayout>
	)xml" );
	auto table = rlay->find<UITableView>( "sheet" );
	auto model = std::make_shared<Spreadsheet>();
	table->setModel( model );
	table->setColumnsWidth( PixelDensity::dpToPx( 80 ) );
	table->setRowHeaderWidth( PixelDensity::dpToPx( 32 ) );
	table->setSelectionType( UITableView::SelectionType::Cell );
	table->setRowSearchByName( false );
	table->setEditable( true );
	table->setEditTriggers( UIAbstractView::EditTrigger::DoubleClicked |
							UIAbstractTableView::EditTrigger::EditKeyPressed );
	table->setEditShortcuts( { { KEY_F2 }, { KEY_RETURN }, { KEY_KP_ENTER } } );
	table->setSelection( model->index( 0, 0 ) );
	table->setFocus();
	table->on( Event::KeyDown, [table, model]( const Event* event ) {
		if ( table->getSelection().first().isValid() &&
			 event->asKeyEvent()->getKeyCode() == KEY_DELETE ) {
			model->cell( table->getSelection().first() ).clear();
			model->invalidate( Model::UpdateFlag::DontInvalidateIndexes );
		}
	} );
	table->onCreateEditingDelegate = [table,
									  model]( const ModelIndex& index ) -> ModelEditingDelegate* {
		auto ret = StringModelEditingDelegate::New();
		ret->setPullDataFrom( ModelRole::Custom );
		ret->onValueSet = [table, model, index] {
			if ( index.row() + 1 < static_cast<Int64>( model->rowCount() ) )
				table->setSelection( model->index( index.row() + 1, index.column() ) );
		};
		return ret;
	};
	return app.run();
}
