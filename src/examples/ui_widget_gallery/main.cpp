#include "containerpages.hpp"
#include "contentpages.hpp"
#include "controlpages.hpp"
#include "datapages.hpp"
#include "gallery.hpp"
#include "showcasepages.hpp"
#include "toolpages.hpp"
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/uiapplication.hpp>

using namespace EE::System;

// A tour of the eepp widgets. Every page shows a live demo and the XML layout that builds it.
// F11 opens the widget inspector.
EE_MAIN_FUNC int main( int, char** ) {
	UIApplication::Settings settings;
	// The font picker and the image viewer load their resources on worker threads.
	settings.threadPool = ThreadPool::createShared( eemax<int>( 2, Sys::getCPUCount() ) );
	UIApplication app( { 1280, 800, "eepp - Widget Gallery" }, settings );
	if ( !app.getWindow() || !app.getWindow()->isOpen() )
		return EXIT_FAILURE;

	Gallery gallery( app );
	ShowcasePages::add( gallery );
	ControlPages::add( gallery );
	ContainerPages::add( gallery );
	DataPages::add( gallery );
	ContentPages::add( gallery );
	ToolPages::add( gallery );
	gallery.show();

	return app.run();
}
