#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/ui/tools/textureatlaseditor.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/idlewaiter.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::Window;
using namespace EE::UI;
using namespace EE::UI::Tools;

EE::Window::Window* win = NULL;
UIMessageBox* MsgBox = NULL;
TextureAtlasEditor* Editor = NULL;

bool onCloseRequestCallback( EE::Window::Window* ) {
	if ( NULL != Editor && Editor->isEdited() ) {
		MsgBox = UIMessageBox::New(
			UIMessageBox::OK_CANCEL,
			"Do you really want to close the texture atlas editor?\nAll changes will be lost." );
		MsgBox->on( Event::OnConfirm, []( const Event* ) { win->close(); } );
		MsgBox->on( Event::OnClose, []( const Event* ) { MsgBox = NULL; } );
		MsgBox->setTitle( "Close Texture Atlas Editor?" );
		MsgBox->center();
		MsgBox->showWhenReady();
		return false;
	} else {
		return true;
	}
}

void mainLoop() {
	win->getInput()->update();

	if ( win->getInput()->isKeyUp( KEY_ESCAPE ) && NULL == MsgBox &&
		 onCloseRequestCallback( win ) ) {
		win->close();
	}

	UISceneNode* uiSceneNode = SceneManager::instance()->getUISceneNode();

	if ( win->getInput()->isKeyUp( KEY_F6 ) ) {
		uiSceneNode->setHighlightFocus( !uiSceneNode->getHighlightFocus() );
		uiSceneNode->setHighlightOver( !uiSceneNode->getHighlightOver() );
	}

	if ( win->getInput()->isKeyUp( KEY_F7 ) ) {
		uiSceneNode->setDrawBoxes( !uiSceneNode->getDrawBoxes() );
	}

	if ( win->getInput()->isKeyUp( KEY_F8 ) ) {
		uiSceneNode->setDrawDebugData( !uiSceneNode->getDrawDebugData() );
	}

	if ( win->getInput()->isKeyUp( KEY_F12 ) ) {
		UIWidgetInspector::create( uiSceneNode, PixelDensity::dpToPx( 16 ) );
	}

	SceneManager::instance()->update();

	// Waits for input, wake-ups and pending deadlines; sleeps while idle.
	static IdleWaiter idleWaiter;

	if ( uiSceneNode->invalidated() ) {
		win->clear();

		SceneManager::instance()->draw();

		win->display();
		if ( win->isVisible() )
			idleWaiter.markActive();
	} else {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
		idleWaiter.wait( win, false, SceneManager::instance()->getNextUpdateTime() );
#endif
	}
}

EE_MAIN_FUNC int main( int, char*[] ) {
	DisplayManager* displayManager = Engine::instance()->getDisplayManager();
	displayManager->enableScreenSaver();
	displayManager->enableMouseFocusClickThrough();
	displayManager->disableBypassCompositor();

	std::string resPath( Sys::getProcessPath() );

	win = Engine::instance()->createWindow(
		WindowSettings( 1280, 720, "eepp - Texture Atlas Editor", WindowStyle::Default,
						WindowBackend::Default, 32, resPath + "assets/icon/ee.png" ) );

	if ( win->isOpen() ) {
		win->setCloseRequestCallback( onCloseRequestCallback );

		UISceneNode* uiSceneNode = UISceneNode::New();

		SceneManager::instance()->add( uiSceneNode );

		{
			std::string pd;
			if ( PixelDensity::getPixelDensity() >= 1.5f )
				pd = "1.5x";
			else if ( PixelDensity::getPixelDensity() >= 2.f )
				pd = "2x";

			FontTrueTypePtr font = FontTrueType::New( "NotoSans-Regular",
													  resPath + "assets/fonts/NotoSans-Regular.ttf",
													  *uiSceneNode->getResourceScope() );

			/*UITheme* theme = UITheme::load( "uitheme" + pd, "uitheme" + pd, resPath +
			 * "assets/ui/uitheme" + pd + ".eta", font, resPath + "assets/ui/uitheme.css" );*/

			auto theme = UITheme::load( "uitheme", "uitheme", "", font.get(),
										resPath + "assets/ui/breeze.css" );

			uiSceneNode->combineStyleSheet( theme->getStyleSheet() );

			uiSceneNode->getUIThemeManager()
				->setDefaultEffectsEnabled( true )
				->setDefaultTheme( theme )
				->setDefaultFont( font.get() )
				->add( theme );
		}

		Editor = TextureAtlasEditor::New();

		win->runMainLoop( &mainLoop );
	}

	Engine::destroySingleton();

	MemoryManager::showResults();

	return EXIT_SUCCESS;
}
