#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/resourcescope.hpp>
#include <eepp/scene/event.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/iconmanager.hpp>
#include <eepp/ui/tools/uifontpickerdialog.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiiconthememanager.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Tools;

EE_MAIN_FUNC int main( int, char** ) {
	UIApplication app( { 1280, 720, "eepp - UIFontPickerDialog Example" } );

	std::shared_ptr<ThreadPool> threadPool(
		ThreadPool::createShared( eemax<int>( 4, Sys::getCPUCount() ) ) );

	if ( !app.getWindow()->isOpen() )
		return EXIT_FAILURE;

	app.getUI()->setThreadPool( threadPool );
	ResourceScope& resourceScope = *app.getUI()->getResourceScope();
	FontTrueTypePtr remixIconFont =
		FontTrueType::New( "icon", "assets/fonts/remixicon.ttf", resourceScope );
	FontTrueTypePtr noniconsFont =
		FontTrueType::New( "nonicons", "assets/fonts/nonicons.ttf", resourceScope );
	FontTrueTypePtr codIconFont =
		FontTrueType::New( "codicon", "assets/fonts/codicon.ttf", resourceScope );
	app.getUI()->getUIIconThemeManager()->setCurrentTheme(
		IconManager::init( "icons", remixIconFont.get(), noniconsFont.get(), codIconFont.get() ) );

	UIFontPickerDialog* dialog = UIFontPickerDialog::New();
	dialog->setCloseShortcut( KEY_ESCAPE );
	dialog->setOnFontPicked( []( const UIFontSelection& selection ) {
		Log::info( "Selected font: %s (%s, face index: %u, size: %u)",
				   selection.font.family.c_str(), selection.font.path.c_str(),
				   selection.font.faceIndex, selection.size );
	} );
	dialog->center();
	dialog->show();

	app.getUI()->on( Event::KeyUp, [&app]( const Event* event ) {
		if ( event->asKeyEvent()->getKeyCode() == KEY_F11 )
			UIWidgetInspector::create( app.getUI() );
	} );

	return app.run();
}
