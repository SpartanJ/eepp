#include "../../eepp/window/pixeldensitypolicy.hpp"
#include "utest.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <eepp/graphics/font.hpp>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/ninepatch.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/graphics/sprite.hpp>
#include <eepp/graphics/texturedrawable.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/network/http.hpp>
#include <eepp/scene/actions/resizeheight.hpp>
#include <eepp/scene/actions/resizewidth.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/inifile.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/css/mediaquery.hpp>
#include <eepp/ui/css/stylesheet.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/tools/htmlformatter.hpp>
#include <eepp/ui/tools/uidiffview.hpp>
#include <eepp/ui/tools/uifontpickerdialog.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/tools/uimergeview.hpp>
#include <eepp/ui/tools/uisettingspanel.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uicheckbox.hpp>
#include <eepp/ui/uicombobox.hpp>
#include <eepp/ui/uiconsole.hpp>
#include <eepp/ui/uidropdownlist.hpp>
#include <eepp/ui/uiflowlayout.hpp>
#include <eepp/ui/uigridlayout.hpp>
#include <eepp/ui/uihtmlimage.hpp>
#include <eepp/ui/uihtmltextinput.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uilistbox.hpp>
#include <eepp/ui/uiloader.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiprogressbar.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiradiobutton.hpp>
#include <eepp/ui/uirelativelayout.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/ui/uiscrollview.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <eepp/ui/uispinbox.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uisprite.hpp>
#include <eepp/ui/uistackwidget.hpp>
#include <eepp/ui/uisvg.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextedit.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uitreeview.hpp>
#include <eepp/ui/uiviewpager.hpp>
#include <eepp/ui/uiwebview.hpp>
#include <eepp/ui/uiwidgettable.hpp>
#include <eepp/ui/uiwidgettablerow.hpp>
#include <eepp/window/input.hpp>
#include <functional>
#include <future>
#include <limits>
#include <thread>
#include <type_traits>

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Network;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::CSS;
using namespace EE::UI::Tools;
using EE::Window::PixelDensityMode;

namespace {

const char DensityTestSvg[] = "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='6'>"
							  "<rect width='10' height='6' fill='red'/></svg>";

struct RestoreDensity {
	Float previous{ PixelDensity::getPixelDensity() };

	~RestoreDensity() { PixelDensity::setPixelDensity( previous ); }
};

struct DensityEnvironment {
	explicit DensityEnvironment( const char* variable = "EEPP_PIXEL_DENSITY" ) :
		variable( variable ), previous( Sys::getEnv( variable ) ) {}
	const char* variable;
	std::string previous;

	~DensityEnvironment() { Sys::setEnv( variable, previous.c_str() ); }
};

struct DensityApplication {
	RestoreDensity density;
	UIApplication app{
		WindowSettings( 1200, 1000, "Pixel Density Regression", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 1, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 2.f ) };
};

Float getPhysicalAutoBackingPPI( EE::Window::Window* window ) {
	const Float panelPPI = window->getPhysicalDisplayDPI();
#if EE_PLATFORM == EE_PLATFORM_MACOS
	if ( panelPPI > 0.f ) {
		DensityEnvironment rounding( "EEPP_PIXEL_DENSITY_ROUNDING" );
		Sys::setEnv( "EEPP_PIXEL_DENSITY_ROUNDING", "0" );
		const Float reference = window->getPixelDensityReferencePPI();
		window->setPixelDensityReferencePPI( 1.f );
		const Float backingPPI = window->getPixelDensity();
		window->setPixelDensityReferencePPI( reference );
		return backingPPI;
	}
#endif
	return panelPPI;
}

template <typename Base> class PasswordInputProbe : public Base {
  public:
	PasswordInputProbe() : Base() {}

	Text& visibleText() { return this->getVisibleTextCache(); }
};

class PixelSetterWidget : public UIWidget {
  public:
	PixelSetterWidget() : UIWidget( "pixel-setter-test" ) {}
	using UIWidget::setInternalPixelsHeight;
	using UIWidget::setInternalPixelsWidth;

	int sizeChanges{ 0 };

	void onSizeChange() override {
		++sizeChanges;
		UIWidget::onSizeChange();
	}

	int paddingChanges{ 0 };
	int marginChanges{ 0 };
	int densityChanges{ 0 };

  protected:
	void onPixelDensityChange( Float oldDensity, Float newDensity ) override {
		++densityChanges;
		UIWidget::onPixelDensityChange( oldDensity, newDensity );
	}

	void onPaddingChange() override {
		++paddingChanges;
		UIWidget::onPaddingChange();
	}

	void onMarginChange() override {
		++marginChanges;
		UIWidget::onMarginChange();
	}
};

class DensityListBox : public UIListBox {
  public:
	void recalculateRowHeight() {
		mRowHeight = 0;
		setRowHeight();
	}
};

class DensityEditor : public UICodeEditor {
  public:
	Float verticalThumb() const { return mVScrollBar->getValue(); }
};

class DensityScene : public UISceneNode {
  public:
	explicit DensityScene( EE::Window::Window* window ) : UISceneNode( window ) {}

	void setTestDPI( Float dpi ) { mDPI = dpi; }
};

class DensityReflowProbe : public UIWidget {
  public:
	DensityReflowProbe() : UIWidget( "density-reflow-probe" ) {}

	std::function<void( UIDensityReflow& )> capture;

  protected:
	virtual void onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
		UIWidget::onBeforePixelDensityReflow( reflow );
		if ( capture )
			capture( reflow );
	}
};

class DensityCreationWidget : public UIWidget {
  public:
	DensityCreationWidget() : UIWidget( "density-creation" ) {}

	UIWidget* victim{ nullptr };
	Node* reparentTo{ nullptr };
	UITextView* created{ nullptr };
	UIWindow* createdWindow{ nullptr };

  protected:
	void onPixelDensityChange( Float oldDensity, Float newDensity ) override {
		UIWidget::onPixelDensityChange( oldDensity, newDensity );
		if ( !created ) {
			if ( victim && reparentTo ) {
				victim->setParent( reparentTo );
				victim = nullptr;
			} else {
				eeSAFE_DELETE( victim );
			}
			created = UITextView::New();
			created->setParent( this );
			createdWindow = UIWindow::New();
			createdWindow->setParent( this );
			createdWindow->setSize( 160, 100 );
		}
	}
};

class DensityImage : public UIImage {
  public:
	DensityImage() : UIImage() {}

	Sizef destinationSize() const { return mDestSize; }
};

class DensityWebView : public UIWebView {
  public:
	DensityWebView() : UIWebView() {}
	using UIWebView::getDocumentViewportPixelsSize;
};

class DensityWidgetTable : public UIWidgetTable {
  public:
	void refreshSkinPadding() {
		autoPadding();
		containerResize();
	}
};

} // namespace

UTEST( PixelDensityContext, NestedScopesRestoreFallbackAndConversions ) {
	RestoreDensity restore;
	PixelDensity::setPixelDensity( 1.25f );
	EXPECT_EQ( PixelDensity::dpToPx( 8.f ), 10.f );
	{
		auto outer = PixelDensity::makeCurrent( 2.f );
		EXPECT_EQ( PixelDensity::dpToPx( 8.f ), 16.f );
		EXPECT_EQ( PixelDensity::pxToDp( 16.f ), 8.f );
		EXPECT_TRUE( PixelDensity::dpToPx( Sizef( 8, 12 ) ) == Sizef( 16, 24 ) );
		EXPECT_EQ( PixelDensity::toPxFromString( "8dp" ), 16.f );
		// Changing the fallback must not replace the active thread-local override.
		PixelDensity::setPixelDensity( 1.5f );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
		{
			auto inner = PixelDensity::makeCurrent( 1.75f );
			EXPECT_EQ( PixelDensity::dpToPx( 8.f ), 14.f );
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
		{
			auto integerZero = PixelDensity::makeCurrent( 0 );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 1.5f );
		}
		for ( Float density : { 0.f, -1.f, std::numeric_limits<Float>::infinity(),
								std::numeric_limits<Float>::quiet_NaN() } ) {
			auto fallback = PixelDensity::makeCurrent( density );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 1.5f );
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
	}
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.5f );
}

UTEST( PixelDensityContext, MovingGuardTransfersIdempotentRestoration ) {
	static_assert( !std::is_copy_constructible_v<PixelDensity::Context> );
	static_assert( !std::is_move_assignable_v<PixelDensity::Context> );
	// An active guard also links to the enclosing guard so destruction can snapshot both.
	static_assert( sizeof( PixelDensity::Context ) <= 2 * sizeof( void* ) + 2 * sizeof( Float ) );
	RestoreDensity restore;
	PixelDensity::setPixelDensity( 1.f );
	auto outer = PixelDensity::makeCurrent( 1.25f );
	{
		auto original = PixelDensity::makeCurrent( 2.f );
		{
			auto moved = std::move( original );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
			moved.restore();
			moved.restore();
			EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
	}
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
	{
		auto inner = PixelDensity::makeCurrent( 2.f );
		auto movedOuter = std::move( outer );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
		inner.restore();
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
		movedOuter.restore();
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
	}
	outer.restore();
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
}

UTEST( PixelDensityContext, WorkerScopesDoNotLeakAcrossThreads ) {
	RestoreDensity restore;
	PixelDensity::setPixelDensity( 1.25f );
	auto mainContext = PixelDensity::makeCurrent( 2.f );
	Float workerInitial{ 0.f }, workerScoped{ 0.f }, workerRestored{ 0.f };
	std::thread worker( [&] {
		workerInitial = PixelDensity::getPixelDensity();
		{
			auto workerContext = PixelDensity::makeCurrent( 1.75f );
			workerScoped = PixelDensity::dpToPx( 8.f );
		}
		workerRestored = PixelDensity::getPixelDensity();
	} );
	worker.join();
	EXPECT_EQ( workerInitial, 1.25f );
	EXPECT_EQ( workerScoped, 14.f );
	EXPECT_EQ( workerRestored, 1.25f );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
}

UTEST( PixelDensityContext, LiveSourcesTrackChangesAndRestoreNestedSnapshots ) {
	RestoreDensity restore;
	PixelDensity::setPixelDensity( 1.f );
	Float density = 1.25f;
	{
		auto binding = PixelDensity::bindCurrent( &density );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
		density = 2.f;
		EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
		{
			auto snapshot = PixelDensity::makeCurrent( 1.75f );
			density = 1.5f;
			EXPECT_EQ( PixelDensity::getPixelDensity(), 1.75f );
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.5f );
	}
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
}

UTEST( UISceneDensity, DestroyedSceneBindingsKeepTheirLastDensity ) {
	DensityApplication fixture;
	auto* scene = UISceneNode::New( fixture.app.getWindow() );
	scene->setPixelDensity( 1.5f );
	const Float* source = &scene->getPixelDensity();
	auto context = scene->makeCurrent();
	{
		auto suspended = PixelDensity::makeCurrent( 1.25f );
		auto active = PixelDensity::bindCurrent( source );
		scene->setPixelDensity( 1.75f );
		eeDelete( scene );
		EXPECT_NE( &PixelDensity::getPixelDensity(), source );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.75f );
		EXPECT_EQ( PixelDensity::dpToPx( 8.f ), 14.f );
	}
	EXPECT_NE( &PixelDensity::getPixelDensity(), source );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.75f );
}

UTEST( PerWindowDensity, DestroyedWindowBindingsKeepTheirLastDensity ) {
	DensityApplication fixture;
	auto* engine = Engine::instance();
	auto* window =
		engine->createWindow( WindowSettings( 320, 240, "Destroyed density binding",
											  WindowStyle::Default | WindowStyle::Hidden,
											  WindowBackend::Default, 32, {}, 1.5f, false, true ),
							  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( window != nullptr );
	engine->setCurrentWindow( fixture.app.getWindow() );
	auto context = engine->makeWindowCurrent( window );
	const Float* source = &window->getPixelDensity();
	window->setPixelDensityOverride( 1.75f );
	engine->destroyWindow( window );
	EXPECT_NE( &PixelDensity::getPixelDensity(), source );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.75f );
}

UTEST( PerWindowDensity, ContextSkipsDestroyedPreviousWindow ) {
	DensityApplication fixture;
	auto* engine = Engine::instance();
	auto* live = fixture.app.getWindow();
	auto* previous =
		engine->createWindow( WindowSettings( 320, 240, "Previous window binding",
											  WindowStyle::Default | WindowStyle::Hidden,
											  WindowBackend::Default, 32, {}, 1.5f, false, true ),
							  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( previous != nullptr );
	engine->setCurrentWindow( live );
	{
		auto outer = engine->makeWindowCurrent( previous );
		{
			auto repeated = engine->makeWindowCurrent( previous );
			{
				auto explicitDensity = PixelDensity::makeCurrent( 1.875f );
				{
					auto inner = engine->makeWindowCurrent( live );
					auto moved = std::move( inner );
					engine->destroyWindow( previous );
					EXPECT_EQ( engine->getCurrentWindow(), live );
				}
				EXPECT_EQ( PixelDensity::getPixelDensity(), 1.875f );
			}
			EXPECT_EQ( engine->getCurrentWindow(), live );
			EXPECT_EQ( PixelDensity::getPixelDensity(), live->getPixelDensity() );
			live->setPixelDensityOverride( 2.25f );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.25f );
		}
		EXPECT_EQ( engine->getCurrentWindow(), live );
		EXPECT_EQ( PixelDensity::getPixelDensity(), live->getPixelDensity() );
	}
	EXPECT_EQ( engine->getCurrentWindow(), live );
}

UTEST( UISceneDensity, ContextSkipsDestroyedPreviousScene ) {
	DensityApplication fixture;
	auto* manager = SceneManager::instance();
	auto* engine = Engine::instance();
	auto* original = manager->getCurrentSceneNode();
	auto* liveWindow = fixture.app.getWindow();
	auto* previousWindow =
		engine->createWindow( WindowSettings( 320, 240, "Previous scene binding",
											  WindowStyle::Default | WindowStyle::Hidden,
											  WindowBackend::Default, 32, {}, 1.5f, false, true ),
							  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( previousWindow != nullptr );
	engine->setCurrentWindow( liveWindow );
	auto live = std::unique_ptr<UISceneNode>( UISceneNode::New( liveWindow ) );
	live->setPixelDensity( 2.25f );
	auto* previous = UISceneNode::New( previousWindow );
	{
		auto outer = previous->makeCurrent();
		{
			auto repeated = previous->makeCurrent();
			{
				auto inner = live->makeCurrent();
				auto moved = std::move( inner );
				eeDelete( previous );
				EXPECT_EQ( manager->getCurrentSceneNode(), live.get() );
			}
			EXPECT_EQ( manager->getCurrentSceneNode(), live.get() );
			EXPECT_EQ( engine->getCurrentWindow(), liveWindow );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.25f );
			live->setPixelDensity( 2.5f );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.5f );
		}
		EXPECT_EQ( manager->getCurrentSceneNode(), live.get() );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 2.5f );
	}
	EXPECT_EQ( manager->getCurrentSceneNode(), original );
	{
		auto current = live->makeCurrent();
		live.reset();
		EXPECT_EQ( manager->getCurrentSceneNode(), nullptr );
	}
	EXPECT_EQ( manager->getCurrentSceneNode(), original );
	engine->destroyWindow( previousWindow );
}

UTEST( PerWindowDensity, IndependentWindowsAndNestedSceneContexts ) {
	RestoreDensity restore;
	DensityEnvironment environment;
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "" );
	UIApplication app(
		WindowSettings( 320, 240, "Density A", WindowStyle::Default, WindowBackend::Default, 32, {},
						1.f, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
								 std::nullopt, false ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr );
	ASSERT_TRUE( app.getUI() != nullptr );
	auto* sceneA = app.getUI();
	auto* sceneB =
		app.createWindow( WindowSettings( 320, 240, "Density B", WindowStyle::Default,
										  WindowBackend::Default, 32, {}, 2.f, false, true ),
						  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( sceneB != nullptr );
	EXPECT_EQ( sceneA->getPixelDensity(), 1.f );
	EXPECT_EQ( sceneB->getPixelDensity(), 2.f );
	EXPECT_EQ( sceneA->getUIThemeManager()->getDefaultFontSize(), 12.f );
	EXPECT_EQ( sceneB->getUIThemeManager()->getDefaultFontSize(), 24.f );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
	auto* engine = Engine::instance();
	{
		auto contextA = sceneA->makeCurrent();
		auto* widgetA = UIWidget::New();
		widgetA->setSize( 40, 20 );
		EXPECT_EQ( PixelDensity::dpToPx( 10.f ), 10.f );
		{
			auto contextB = sceneB->makeCurrent();
			auto* widgetB = UIWidget::New();
			widgetB->setSize( 40, 20 );
			EXPECT_EQ( widgetB->getUISceneNode(), sceneB );
			EXPECT_TRUE( widgetB->getSize() == widgetA->getSize() );
			EXPECT_TRUE( widgetB->getPixelsSize() == Sizef( 80, 40 ) );
			EXPECT_TRUE( widgetA->getPixelsSize() == Sizef( 40, 20 ) );
			EXPECT_EQ( PixelDensity::dpToPx( 10.f ), 20.f );
			EXPECT_EQ( engine->getCurrentWindow(), sceneB->getWindow() );
			EXPECT_EQ( sceneA->getMediaFeatures().pixelDensity, 1.f );
			EXPECT_EQ( sceneB->getMediaFeatures().pixelDensity, 2.f );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
			{
				SceneNode plainScene( app.getWindow() );
				auto plainContext = plainScene.makeCurrent();
				EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
				EXPECT_TRUE( SceneManager::instance()->getUISceneNode() == nullptr );
			}
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
			EXPECT_EQ( SceneManager::instance()->getUISceneNode(), sceneB );
			{
				auto fallbackContext = engine->makeWindowCurrent( nullptr );
				EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
				EXPECT_TRUE( engine->getCurrentWindow() == nullptr );
			}
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
			EXPECT_EQ( engine->getCurrentWindow(), sceneB->getWindow() );
			{
				// A scene constructed inside B must initialize A's metrics before its body runs.
				auto extraScene =
					std::unique_ptr<UISceneNode>( UISceneNode::New( app.getWindow() ) );
				EXPECT_EQ( extraScene->getUIThemeManager()->getDefaultFontSize(), 12.f );
				EXPECT_EQ( SceneManager::instance()->getUISceneNode(), sceneB );
			}
			{
				auto unrelatedDensity = PixelDensity::makeCurrent( 3.f );
				auto implicitScene = std::unique_ptr<UISceneNode>( UISceneNode::New() );
				EXPECT_EQ( implicitScene->getPixelDensity(), 2.f );
				EXPECT_EQ( implicitScene->getUIThemeManager()->getDefaultFontSize(), 24.f );
				EXPECT_EQ( PixelDensity::getPixelDensity(), 3.f );
			}
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
		EXPECT_EQ( engine->getCurrentWindow(), app.getWindow() );
		EXPECT_EQ( SceneManager::instance()->getUISceneNode(), sceneA );
		sceneB->update( Time::Zero );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
		EXPECT_TRUE( widgetA->getPixelsSize() == Sizef( 40, 20 ) );
	}
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
	{
		auto original = engine->makeWindowCurrent( sceneB->getWindow() );
		{
			auto moved = std::move( original );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
		EXPECT_EQ( engine->getCurrentWindow(), app.getWindow() );
	}
	{
		auto sceneContext = sceneB->makeCurrent();
		{
			auto moved = std::move( sceneContext );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
		}
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
		EXPECT_EQ( SceneManager::instance()->getUISceneNode(), sceneA );
	}
}

UTEST( PerWindowDensity, ApplicationOverrideAppliesToEveryWindow ) {
	RestoreDensity restore;
	DensityEnvironment environment;
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "1.75" );
	UIApplication app( WindowSettings( 320, 240, "Application Density", WindowStyle::Default,
									   WindowBackend::Default, 32, {}, 2.f, false, true ),
					   UIApplication::Settings(
						   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.25f, false ),
					   ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr );
	EXPECT_EQ( app.getWindow()->getPixelDensity(), 1.25f );
	EXPECT_EQ( app.getWindow()->getPixelDensityOverride(), 1.25f );
	EXPECT_TRUE( app.getWindow()->hasPixelDensityOverride() );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
	auto* secondary = app.createWindow(
		WindowSettings( 320, 240, "Secondary Application Density", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 2.f, false, true ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( secondary != nullptr );
	EXPECT_EQ( secondary->getPixelDensity(), 1.25f );
	EXPECT_EQ( secondary->getWindow()->getPixelDensityOverride(), 1.25f );
	EXPECT_EQ( secondary->getWindow()->getWindowInfo()->WindowConfig.PixelDensity, 2.f );
	EXPECT_EQ( secondary->getUIThemeManager()->getDefaultFontSize(), 15.f );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
}

UTEST( PerWindowDensity, WindowEnvironmentAndAutomaticPrecedence ) {
	RestoreDensity restore;
	DensityEnvironment environment;
	DensityEnvironment roundingEnvironment( "EEPP_PIXEL_DENSITY_ROUNDING" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "1.75" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_ROUNDING", "0" );
	UIApplication app(
		WindowSettings( 320, 240, "Window Density", WindowStyle::Default, WindowBackend::Default,
						32, {}, 1.25f, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
								 std::nullopt, false ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr );
	EXPECT_EQ( app.getWindow()->getPixelDensity(), 1.25f );
	auto* fromEnvironment =
		app.createWindow( WindowSettings( 320, 240, "Environment Density", WindowStyle::Default,
										  WindowBackend::Default, 32, {}, 0.f, false, true ),
						  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( fromEnvironment != nullptr );
	EXPECT_EQ( fromEnvironment->getPixelDensity(), 1.75f );
	EXPECT_EQ( fromEnvironment->getWindow()->getPixelDensityOverride(), 1.75f );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
	for ( const char* invalid : { "", "invalid", "0", "-1", "inf", "nan" } ) {
		Sys::setEnv( "EEPP_PIXEL_DENSITY", invalid );
		WindowSettings settings( 160, 120, "Automatic Density", WindowStyle::Default,
								 WindowBackend::Default, 32, {}, 0.f, false, true );
		settings.DensityMode = PixelDensityMode::DisplayScale;
		auto* automatic =
			app.createWindow( settings, ContextSettings( false, 0, 0, GLv_default, true, false ) );
		ASSERT_TRUE( automatic != nullptr );
		EXPECT_FALSE( automatic->getWindow()->hasPixelDensityOverride() );
		EXPECT_EQ( automatic->getPixelDensity(), automatic->getWindow()->getDisplayScale() );
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.25f );
	}
}

UTEST( PerWindowDensity, BestFitEstimatesMatchReferenceDisplays ) {
	using EE::Window::Private::estimateBestFitPixelDensity;
	const Float expected[][4] = {
		{ 1.f, 1.5f, 2.25f, 3.f },
		{ 1.25f, 1.5f, 2.25f, 3.f },
		{ 1.25f, 1.5f, 2.25f, 3.f },
	};
	const Float diagonals[] = { 24.f, 27.f, 32.f };
	const Sizef resolutions[] = { { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 5120, 2880 } };
	for ( size_t display = 0; display < 3; ++display ) {
		for ( size_t mode = 0; mode < 4; ++mode ) {
			const auto size = resolutions[mode];
			const Float ppi = std::hypot( size.x, size.y ) / diagonals[display];
			EXPECT_EQ( estimateBestFitPixelDensity( ppi, diagonals[display], 0.f, true ),
					   expected[display][mode] );
		}
	}
	EXPECT_EQ( estimateBestFitPixelDensity( 220.f, 15.4f, 0.f, true ), 2.25f );
	EXPECT_EQ( estimateBestFitPixelDensity( 254.f, 14.2f, 0.f, true ), 2.5f );
	EXPECT_EQ( estimateBestFitPixelDensity( 220.f, 15.4f, 0.f, false ), 220.f / 100.f );
	EXPECT_EQ( estimateBestFitPixelDensity( 108.8f, 27.f, 1.75f, true ), 1.75f );
	EXPECT_EQ( estimateBestFitPixelDensity( 108.8f, 27.f, 1.125f, true ), 1.5f );
	EXPECT_EQ( estimateBestFitPixelDensity( 0.f, 27.f, 0.f, true ), 0.f );
	EXPECT_EQ( estimateBestFitPixelDensity( 108.8f, 0.f, 0.f, true ), 0.f );
	EXPECT_EQ( estimateBestFitPixelDensity( 600.f, 27.f, 0.f, true ), 0.f );
}

UTEST( PerWindowDensity, BestFitModeRoundTripsAndRespectsTheEnvironment ) {
	using EEWindow = EE::Window::Window;
	DensityEnvironment modeEnvironment( "EEPP_PIXEL_DENSITY_MODE" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_MODE", "" );
	EXPECT_TRUE( EEWindow::getNewProfilePixelDensityMode() == PixelDensityMode::BestFit );
	EXPECT_STDSTREQ( EEWindow::pixelDensityModeToString( PixelDensityMode::BestFit ), "best-fit" );
	EXPECT_TRUE( EEWindow::pixelDensityModeFromString( "best-fit" ) == PixelDensityMode::BestFit );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_MODE", "physical-ppi" );
	EXPECT_TRUE( EEWindow::getNewProfilePixelDensityMode() == PixelDensityMode::Default );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_MODE", "best-fit" );
	WindowSettings settings( 320, 240, "Best Fit Environment" );
	UIApplication app(
		settings,
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 0.f ) );
	EXPECT_TRUE( app.getWindow()->getPixelDensityMode() == PixelDensityMode::BestFit );
}

UTEST( PerWindowDensity, AutomaticSourcesCanChangeLiveAndOverridesKeepPriority ) {
	RestoreDensity restore;
	DensityEnvironment densityEnvironment;
	DensityEnvironment modeEnvironment( "EEPP_PIXEL_DENSITY_MODE" );
	DensityEnvironment referenceEnvironment( "EEPP_PIXEL_DENSITY_REFERENCE_PPI" );
	DensityEnvironment roundingEnvironment( "EEPP_PIXEL_DENSITY_ROUNDING" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_MODE", "" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_REFERENCE_PPI", "" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_ROUNDING", "0" );
	WindowSettings settings( 320, 240, "Automatic Density Sources", WindowStyle::Default,
							 WindowBackend::Default, 32, {}, 0, false, true );
	UIApplication app(
		settings,
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 0.f ) );
	auto* window = app.getWindow();
	auto* scene = app.getUI();
	EXPECT_TRUE( window->getPixelDensityMode() == PixelDensityMode::BestFit );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_MODE", "display-scale" );
	window->setPixelDensityMode( PixelDensityMode::Default );
	EXPECT_TRUE( window->getPixelDensityMode() == PixelDensityMode::DisplayScale );
	EXPECT_EQ( window->getPixelDensity(), window->getDisplayScale() );
	window->setPixelDensityMode( PixelDensityMode::PhysicalPPI );
	scene->update( Time::Zero );
	const Float physicalDPI = getPhysicalAutoBackingPPI( window );
	const Float physicalDensity =
		physicalDPI > 0.f ? eemax( 1.f, physicalDPI / 96.f ) : window->getDisplayScale();
	EXPECT_EQ( window->getPixelDensity(), physicalDensity );
	EXPECT_EQ( scene->getPixelDensity(), physicalDensity );
	window->setPixelDensityReferencePPI( physicalDPI > 0.f ? physicalDPI * 2.f : 96.f );
	scene->update( Time::Zero );
	EXPECT_EQ( scene->getPixelDensity(), physicalDPI > 0.f ? 1.f : window->getDisplayScale() );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_REFERENCE_PPI", "82" );
	window->setPixelDensityReferencePPI( 0.f );
	scene->update( Time::Zero );
	EXPECT_EQ( window->getPixelDensityReferencePPI(), 82.f );
	EXPECT_EQ( scene->getPixelDensity(),
			   physicalDPI > 0.f ? eemax( 1.f, physicalDPI / 82.f ) : window->getDisplayScale() );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_REFERENCE_PPI", "invalid" );
	window->setPixelDensityReferencePPI( 0.f );
	EXPECT_EQ( window->getPixelDensityReferencePPI(), 96.f );
	window->setPixelDensityOverride( 1.75f );
	window->setPixelDensityMode( PixelDensityMode::DisplayScale );
	scene->update( Time::Zero );
	EXPECT_EQ( scene->getPixelDensity(), 1.75f );
	window->setPixelDensityOverride( 0.f );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_MODE", "physical-ppi" );
	window->setPixelDensityMode( PixelDensityMode::Default );
	scene->update( Time::Zero );
	EXPECT_TRUE( window->getPixelDensityMode() == PixelDensityMode::PhysicalPPI );
	EXPECT_EQ( scene->getPixelDensity(), physicalDensity );
	window->setPixelDensityMode( PixelDensityMode::DisplayScale );
	scene->update( Time::Zero );
	EXPECT_EQ( scene->getPixelDensity(), window->getDisplayScale() );
}

UTEST( PerWindowDensity, DisplayOverridesRoundTripAndReset ) {
	IniFile ini;
	ini.setValueF( "display_scale_overrides", "display-a", 1.61 );
	ini.setValueF( "display_scale_overrides", "display-b", 2 );
	ini.setValueF( "display_scale_overrides", "invalid", 12 );
	auto overrides = EE::Window::Window::loadDisplayDensityOverrides( ini );
	ASSERT_EQ( overrides.size(), 2u );
	EXPECT_EQ( overrides.at( "display-a" ), 1.61f );
	EXPECT_EQ( overrides.at( "display-b" ), 2.f );

	overrides.erase( "display-a" );
	EE::Window::Window::saveDisplayDensityOverrides( ini, overrides );
	EXPECT_FALSE( ini.keyValueExists( "display_scale_overrides", "display-a" ) );
	EXPECT_FALSE( ini.keyValueExists( "display_scale_overrides", "invalid" ) );
	EXPECT_TRUE( EE::Window::Window::loadDisplayDensityOverrides( ini ) == overrides );
}

UTEST( PerWindowDensity, DisplayOverrideAppliesToBothAutoModesAtStartupAndWhileRunning ) {
	DensityEnvironment environment;
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "" );
	RestoreDensity restore;
	UIApplication app(
		WindowSettings( 320, 240, "Display Density Override", WindowStyle::Default,
						WindowBackend::Default, 32, {}, 0.f, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 0.f ) );
	auto* window = app.getWindow();
	ASSERT_TRUE( window != nullptr );
	const auto key = window->getDisplayDensityKey();
	if ( key.empty() )
		UTEST_SKIP( "Persistent display identity is unavailable" );
	window->setPixelDensityOverride( 0.f );
	window->setPixelDensityMode( PixelDensityMode::DisplayScale );
	const Float systemScale = window->getPixelDensity();

	EXPECT_TRUE( window->setDisplayDensityOverride( "disconnected-display", 2.f ) );
	EXPECT_EQ( window->getPixelDensity(), systemScale );
	EXPECT_TRUE( window->setDisplayDensityOverride( key, 1.61f ) );
	EXPECT_EQ( window->getPixelDensity(), 1.61f );
	window->setPixelDensityMode( PixelDensityMode::PhysicalPPI );
	app.getUI()->update( Time::Zero );
	EXPECT_EQ( app.getUI()->getPixelDensity(), 1.61f );
	window->setPixelDensityOverride( 2.25f );
	EXPECT_EQ( window->getPixelDensity(), 2.25f );
	window->setPixelDensityOverride( 0.f );
	EXPECT_EQ( window->getPixelDensity(), 1.61f );

	WindowSettings savedSettings = window->getWindowInfo()->WindowConfig;
	savedSettings.Width = 320;
	savedSettings.Height = 240;
	savedSettings.PixelDensity = 0.f;
	savedSettings.Title = "Saved Display Density";
	auto* reopened = app.createWindow( savedSettings );
	ASSERT_TRUE( reopened != nullptr );
	ASSERT_TRUE( reopened->getWindow()->getDisplayDensityKey() == key );
	EXPECT_EQ( reopened->getWindow()->getPixelDensity(), 1.61f );

	window->setPixelDensityMode( PixelDensityMode::DisplayScale );
	EXPECT_FALSE( window->setDisplayDensityOverride( key, 0.9f ) );
	EXPECT_TRUE( window->setDisplayDensityOverride( key, 0.f ) );
	EXPECT_EQ( window->getPixelDensity(), systemScale );
	EXPECT_EQ( window->getDisplayDensityOverrides().size(), 1u );
}

UTEST( PerWindowDensity, PhysicalAutoRoundsToNearestQuarterUnlessDisabled ) {
	DensityEnvironment overrideEnvironment;
	DensityEnvironment roundingEnvironment( "EEPP_PIXEL_DENSITY_ROUNDING" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "" );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_ROUNDING", "" );
	DensityApplication fixture;
	auto* window = fixture.app.getWindow();
	auto* scene = fixture.app.getUI();
	window->setPixelDensityMode( PixelDensityMode::PhysicalPPI );
	window->setPixelDensityOverride( 0.f );
	const Float physicalDPI = getPhysicalAutoBackingPPI( window );
	if ( physicalDPI <= 0.f )
		UTEST_SKIP( "Physical display PPI is unavailable" );
	for ( const auto& [raw, expected] : { std::pair{ 1.41f, 1.5f }, std::pair{ 1.61f, 1.5f },
										  std::pair{ 1.89f, 2.f }, std::pair{ 2.61f, 2.5f } } ) {
		window->setPixelDensityReferencePPI( physicalDPI / raw );
		scene->update( Time::Zero );
		EXPECT_EQ( window->getPixelDensity(), expected );
		EXPECT_EQ( scene->getPixelDensity(), expected );
	}
	window->setPixelDensityOverride( 1.61f );
	EXPECT_EQ( window->getPixelDensity(), 1.61f );
	Sys::setEnv( "EEPP_PIXEL_DENSITY_ROUNDING", "0" );
	window->setPixelDensityOverride( 0.f );
	scene->update( Time::Zero );
	EXPECT_NEAR( scene->getPixelDensity(), 2.61f, 0.0001f );
}

UTEST( PerWindowDensity, UIOverridePreservesWindowSizeAndIniAuto ) {
	RestoreDensity restore;
	DensityEnvironment environment;
	Sys::setEnv( "EEPP_PIXEL_DENSITY", "" );
	UIApplication app( WindowSettings( 320, 240, "UI Override Dimensions", WindowStyle::Default,
									   WindowBackend::Default, 32, {}, 0.f, false, true ),
					   UIApplication::Settings(
						   Sys::getProcessPath() + ".." + FileSystem::getOSSlash(), 1.75f, false ),
					   ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr );
	EXPECT_EQ( app.getWindow()->getPixelDensity(), 1.75f );
	EXPECT_EQ( app.getWindow()->getWindowInfo()->WindowConfig.Width, 320u );
	EXPECT_EQ( app.getWindow()->getWindowInfo()->WindowConfig.Height, 240u );
	const std::string data = "[window]\npixeldensity=auto\nwidth=320\nheight=240\n";
	IniFile ini( reinterpret_cast<const Uint8*>( data.data() ), data.size() );
	auto settings = Engine::instance()->createWindowSettings( &ini, "window" );
	EXPECT_EQ( settings.PixelDensity, 0.f );
	EXPECT_EQ( settings.Width, 320u );
	EXPECT_EQ( settings.Height, 240u );
}

UTEST( PerWindowDensity, RawInputAndResizeUseTargetDensity ) {
	RestoreDensity restore;
	UIApplication app(
		WindowSettings( 320, 240, "Input Density A", WindowStyle::Default, WindowBackend::Default,
						32, {}, 1.f, false, true ),
		UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
								 std::nullopt, false ),
		ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( app.getWindow() != nullptr );
	auto* sceneB =
		app.createWindow( WindowSettings( 320, 240, "Input Density B", WindowStyle::Default,
										  WindowBackend::Default, 32, {}, 2.f, false, true ),
						  ContextSettings( false, 0, 0, GLv_default, true, false ) );
	ASSERT_TRUE( sceneB != nullptr );
	auto contextA = app.getUI()->makeCurrent();
	unsigned callbacks = 0;
	Float callbackDensity = 0.f;
	const auto callback = sceneB->getWindow()->getInput()->pushCallback( [&]( InputEvent* ) {
		++callbacks;
		callbackDensity = PixelDensity::getPixelDensity();
	} );
	InputEvent resize{};
	resize.Type = InputEvent::VideoResize;
	resize.WinID = sceneB->getWindow()->getWindowID();
	resize.resize.w = 800;
	resize.resize.h = 600;
	EXPECT_TRUE( app.getWindow()->getInput()->pushEvent( resize ) );
	EXPECT_EQ( callbacks, 1u );
	EXPECT_EQ( callbackDensity, 2.f );
	EXPECT_TRUE( sceneB->getSize() == Sizef( 400, 300 ) );
	EXPECT_TRUE( sceneB->getRoot()->getSize() == Sizef( 400, 300 ) );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
	EXPECT_EQ( Engine::instance()->getCurrentWindow(), app.getWindow() );
	EXPECT_EQ( SceneManager::instance()->getUISceneNode(), app.getUI() );
	sceneB->getWindow()->getInput()->popCallback( callback );
}

UTEST( UISceneDensity, RepeatedTransitionsRebuildLogicalAndPreservePhysicalGeometry ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	auto* bridge = Node::New();
	bridge->setParent( scene->getRoot() );
	UIWidget* logical;
	UIWidget* physical;
	{
		auto context = scene->makeCurrent();
		logical = UIWidget::New();
		logical->setParent( bridge );
		logical->setPosition( 8, 12 );
		logical->setSize( 80, 40 );
		logical->setPadding( Rectf( 2, 4, 6, 8 ) );
		logical->setPaddingPixelsLeft( 3.f );
		logical->setLayoutMargin( Rectf( 3, 5, 7, 9 ) );
		logical->setLayoutPixelsMarginRight( 4.f );
		physical = UIWidget::New();
		physical->setParent( bridge );
		physical->setPixelsPosition( 3, 5 );
		physical->setPixelsSize( 60, 30 );
	}
	const Sizef viewport = scene->getPixelsSize();
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		auto context = scene->makeCurrent();
		EXPECT_TRUE( scene->getPixelsSize() == viewport );
		EXPECT_TRUE( scene->getRoot()->getPixelsSize() == viewport );
		EXPECT_NEAR( scene->getRoot()->getSize().x, viewport.x / density, 0.01f );
		EXPECT_TRUE( logical->getSize() == Sizef( 80, 40 ) );
		EXPECT_TRUE( logical->getPixelsSize() == Sizef( 80 * density, 40 * density ) );
		EXPECT_TRUE( logical->getPixelsPosition() == Vector2f( 8 * density, 12 * density ) );
		EXPECT_EQ( logical->getPixelsPadding().Left, 3.f );
		EXPECT_EQ( logical->getPixelsPadding().Top, std::ceil( 4.f * density ) );
		EXPECT_EQ( logical->getLayoutPixelsMargin().Right, 4.f );
		EXPECT_EQ( logical->getLayoutPixelsMargin().Left, std::ceil( 3.f * density ) );
		EXPECT_TRUE( physical->getPixelsSize() == Sizef( 60, 30 ) );
		EXPECT_TRUE( physical->getPixelsPosition() == Vector2f( 3, 5 ) );
	}
}

UTEST( UISceneDensity, AnchorsFollowLogicalEdgesAndHitTestingUsesNewGeometry ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	UIWidget* stretch;
	UIWidget* corner;
	{
		auto context = scene->makeCurrent();
		const Sizef viewport = scene->getRoot()->getSize();
		stretch = UIWidget::New();
		stretch->setParent( scene->getRoot() );
		stretch->setPosition( 10, 15 );
		stretch->setSize( viewport.x - 30, viewport.y - 45 );
		stretch->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM );
		corner = UIWidget::New();
		corner->setParent( scene->getRoot() );
		corner->setPosition( viewport.x - 80, viewport.y - 70 );
		corner->setSize( 40, 30 );
		corner->setAnchors( UI_ANCHOR_RIGHT | UI_ANCHOR_BOTTOM );
	}
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		auto context = scene->makeCurrent();
		const Sizef viewport = scene->getRoot()->getSize();
		EXPECT_NEAR( stretch->getSize().x, viewport.x - 30.f, 0.01f );
		EXPECT_NEAR( stretch->getSize().y, viewport.y - 45.f, 0.01f );
		EXPECT_NEAR( corner->getPosition().x, viewport.x - 80.f, 0.01f );
		EXPECT_NEAR( corner->getPosition().y, viewport.y - 70.f, 0.01f );
		EXPECT_EQ( scene->overFind( corner->getPixelsPosition() + Vector2f( 10, 10 ) ), corner );
	}
}

UTEST( UISceneDensity, FontsResolveParentFirstAndPreserveCssPixels ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	UITextView* parent;
	UITextView* relative;
	UITextView* pixels;
	UITextView* dp;
	{
		auto context = scene->makeCurrent();
		parent = UITextView::New();
		parent->setId( "font-parent" );
		parent->setParent( scene->getRoot() );
		relative = UITextView::New();
		relative->setId( "relative-font" );
		relative->setParent( parent );
		pixels = UITextView::New();
		pixels->setId( "pixel-font" );
		pixels->setParent( scene->getRoot() );
		dp = UITextView::New();
		dp->setId( "dp-font" );
		dp->setParent( scene->getRoot() );
	}
	scene->setStyleSheet( R"css(
#font-parent { font-size: 16dp; }
#relative-font { font-size: 1.25em; }
#pixel-font { font-size: 14px; }
#dp-font { font-size: 14dp; }
)css" );
	scene->update( Time::Zero );
	const Float sharedDefault = scene->getUIThemeManager()->getDefaultTheme()->getDefaultFontSize();
	auto activeScene = scene->makeCurrent();
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( PixelDensity::getPixelDensity(), density );
		EXPECT_EQ( parent->getFontSize(), static_cast<Uint32>( 16.f * density ) );
		EXPECT_EQ( relative->getFontSize(), static_cast<Uint32>( 20.f * density ) );
		EXPECT_EQ( pixels->getFontSize(), 14u );
		EXPECT_EQ( dp->getFontSize(), static_cast<Uint32>( 14.f * density ) );
		EXPECT_EQ( scene->getUIThemeManager()->getDefaultTheme()->getDefaultFontSize(),
				   sharedDefault );
	}
}

UTEST( UISceneDensity, SharedThemeDefaultsDoNotDriftOnFractionalRoundTrips ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	auto* child = UISceneNode::New( fixture.app.getWindow() );
	child->setParent( scene->getRoot() );
	child->setPixelDensity( 1.25f );
	UITextView* hostText;
	UITextView* childText;
	{
		auto context = scene->makeCurrent();
		hostText = UITextView::New();
		hostText->setParent( scene->getRoot() );
	}
	{
		auto context = child->makeCurrent();
		childText = UITextView::New();
		childText->setParent( child->getRoot() );
	}
	const Float logicalSize = scene->getUIThemeManager()->getDefaultTheme()->getDefaultFontSizeDp();
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( hostText->getFontSize(), static_cast<Uint32>( logicalSize * density ) );
		EXPECT_EQ( childText->getFontSize(), static_cast<Uint32>( logicalSize * 1.25f ) );
	}
}

UTEST( UISceneDensity, EmbeddedScenesInheritOrOverrideIndependently ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	UISceneNode* inherited = UISceneNode::New( fixture.app.getWindow() );
	inherited->setParent( host->getRoot() );
	UISceneNode* overridden = UISceneNode::New( fixture.app.getWindow() );
	overridden->setParent( host->getRoot() );
	overridden->setPixelDensity( 1.25f );
	for ( Float density : { 1.f, 2.f, 1.5f } ) {
		host->setPixelDensity( density );
		EXPECT_EQ( inherited->getPixelDensity(), density );
		EXPECT_FALSE( inherited->hasPixelDensityOverride() );
		EXPECT_EQ( overridden->getPixelDensity(), 1.25f );
		EXPECT_TRUE( overridden->hasPixelDensityOverride() );
		{
			auto context = overridden->makeCurrent();
			EXPECT_EQ( PixelDensity::dpToPx( 8.f ), 10.f );
		}
	}
	overridden->clearPixelDensityOverride();
	EXPECT_EQ( overridden->getPixelDensity(), 1.5f );
	host->clearPixelDensityOverride();
	EXPECT_EQ( host->getPixelDensity(), fixture.app.getWindow()->getPixelDensity() );
	EXPECT_EQ( inherited->getPixelDensity(), host->getPixelDensity() );
	EXPECT_EQ( overridden->getPixelDensity(), host->getPixelDensity() );
}

UTEST( UISceneDensity, EmbeddedSceneCanReparentSiblingDuringReflow ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	auto* window = fixture.app.getWindow();
	auto destination = std::unique_ptr<UISceneNode>( UISceneNode::New( window ) );
	auto* first = UISceneNode::New( window );
	auto* moving = UISceneNode::New( window );
	auto* remaining = UISceneNode::New( window );
	first->setParent( host->getRoot() );
	moving->setParent( host->getRoot() );
	remaining->setParent( host->getRoot() );
	auto context = first->makeCurrent();
	auto* probe = eeNew( DensityReflowProbe, () );
	probe->capture = [&]( UIDensityReflow& ) { moving->setParent( destination->getRoot() ); };

	host->setPixelDensity( 1.5f );

	EXPECT_EQ( host->getChildUISceneNodes().size(), 2u );
	EXPECT_EQ( moving->getParent(), destination->getRoot() );
	EXPECT_EQ( moving->getPixelDensity(), 2.f );
	EXPECT_EQ( remaining->getPixelDensity(), 1.5f );
}

UTEST( UISceneDensity, EmbeddedSceneCanDeleteSiblingDuringReflow ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	auto* window = fixture.app.getWindow();
	auto* first = UISceneNode::New( window );
	auto* removed = UISceneNode::New( window );
	first->setParent( host->getRoot() );
	removed->setParent( host->getRoot() );
	auto context = first->makeCurrent();
	auto* probe = eeNew( DensityReflowProbe, () );
	probe->capture = [&]( UIDensityReflow& ) { eeSAFE_DELETE( removed ); };

	host->setPixelDensity( 1.5f );

	EXPECT_TRUE( removed == nullptr );
	ASSERT_EQ( host->getChildUISceneNodes().size(), 1u );
	EXPECT_EQ( host->getChildUISceneNodes().front(), first );
	EXPECT_EQ( first->getPixelDensity(), 1.5f );
}

UTEST( UISceneDensity, EmbeddedSceneCanCreateSiblingDuringReflow ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	auto* window = fixture.app.getWindow();
	auto* first = UISceneNode::New( window );
	auto* second = UISceneNode::New( window );
	first->setParent( host->getRoot() );
	second->setParent( host->getRoot() );
	auto context = first->makeCurrent();
	auto* probe = eeNew( DensityReflowProbe, () );
	UISceneNode* created = nullptr;
	probe->capture = [&]( UIDensityReflow& ) {
		created = UISceneNode::New( window );
		created->setParent( host->getRoot() );
	};

	host->setPixelDensity( 1.5f );

	ASSERT_TRUE( created != nullptr );
	EXPECT_EQ( host->getChildUISceneNodes().size(), 3u );
	EXPECT_EQ( created->getPixelDensity(), 1.5f );
	EXPECT_EQ( second->getPixelDensity(), 1.5f );
}

UTEST( UISceneDensity, DensityRequestedDuringChildPropagationAppliesOnNextUpdate ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	auto* child = UISceneNode::New( fixture.app.getWindow() );
	child->setParent( host->getRoot() );
	auto context = child->makeCurrent();
	auto* probe = eeNew( DensityReflowProbe, () );
	probe->capture = [&]( UIDensityReflow& reflow ) {
		if ( reflow.getNewDensity() == 1.5f )
			host->setPixelDensity( 1.25f );
	};

	host->setPixelDensity( 1.5f );
	EXPECT_EQ( host->getPixelDensity(), 1.5f );
	EXPECT_EQ( child->getPixelDensity(), 1.5f );
	host->update( Time::Zero );
	EXPECT_EQ( host->getPixelDensity(), 1.25f );
	EXPECT_EQ( child->getPixelDensity(), 1.25f );
}

UTEST( UISceneDensity, ReparentedWidgetSubtreeUsesDestinationDensity ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	host->setPixelDensity( 1.f );
	auto context = host->makeCurrent();
	auto* destination = UISceneNode::New( fixture.app.getWindow() );
	destination->setParent( host->getRoot() );
	destination->setPixelDensity( 2.f );
	destination->setStyleSheet( "#moved-css { font-size: 15dp; }" );
	auto* parent = UIWidget::New();
	parent->setSize( 100, 60 );
	auto* physical = UIWidget::New();
	physical->setParent( parent );
	physical->setPixelsSize( 37, 19 );
	auto* logical = UITextView::New();
	logical->setParent( parent );
	logical->setFontSize( 14 );
	auto* styled = UITextView::New();
	styled->setParent( parent );
	styled->setId( "moved-css" );
	parent->setParent( destination->getRoot() );
	destination->update( Time::Zero );
	EXPECT_EQ( parent->getPixelsSize().x, 200.f );
	EXPECT_EQ( physical->getPixelsSize().x, 37.f );
	EXPECT_EQ( logical->getFontSize(), 28u );
	EXPECT_EQ( styled->getFontSize(), 30u );

	parent->setParent( host->getRoot() );
	parent->setParent( destination->getRoot() );
	destination->update( Time::Zero );
	EXPECT_EQ( parent->getPixelsSize().x, 200.f );
	EXPECT_EQ( logical->getFontSize(), 28u );

	// A peer moves this widget before its original scene can repair its geometry.
	auto* mover = eeNew( DensityCreationWidget, () );
	auto* moved = UIWidget::New();
	moved->setSize( 100, 50 );
	mover->victim = moved;
	mover->reparentTo = destination->getRoot();
	host->setPixelDensity( 2.f );
	EXPECT_TRUE( moved->getUISceneNode() == destination );
	EXPECT_EQ( moved->getPixelsSize().x, 200.f );
}

UTEST( UISceneDensity, EmbeddedViewportsFollowReflowedParentBounds ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	host->setStyleSheet( "" );
	auto context = host->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( host->getRoot() );
	parent->setSize( 160, 100 );
	auto* inherited = UISceneNode::New( fixture.app.getWindow() );
	inherited->setParent( parent );
	auto* overridden = UISceneNode::New( fixture.app.getWindow() );
	overridden->setParent( parent );
	overridden->setPixelDensity( 1.25f );
	auto* web = eeNew( DensityWebView, () );
	web->setParent( host->getRoot() );
	web->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	web->setSize( 200, 120 );
	// WebView reconciles document extents and scrollbar visibility in scheduled updates.
	for ( int i = 0; i < 8; ++i )
		host->update( Milliseconds( 16 ) );
	for ( Float density : { 1.f, 2.f, 1.25f } ) {
		host->setPixelDensity( density );
		for ( int i = 0; i < 8; ++i )
			host->update( Milliseconds( 16 ) );
		EXPECT_TRUE( inherited->getPixelsSize() == parent->getPixelsSize() );
		EXPECT_TRUE( overridden->getPixelsSize() == parent->getPixelsSize() );
		EXPECT_EQ( overridden->getPixelDensity(), 1.25f );
		EXPECT_TRUE( web->getDocumentSceneNode()->getViewportPixelsSize() ==
					 web->getDocumentViewportPixelsSize() );
	}
}

UTEST( UISceneDensity, EmbeddedViewportResizeUpdatesMediaWithoutDensityReflow ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	auto* parent = UIWidget::New();
	parent->setSize( 160, 100 );
	auto* child = UISceneNode::New( fixture.app.getWindow() );
	child->setParent( parent );
	child->setPixelDensity( 1.25f );
	auto context = child->makeCurrent();
	auto* probe = eeNew( DensityReflowProbe, () );
	probe->setId( "viewport-probe" );
	int reflows = 0;
	probe->capture = [&]( UIDensityReflow& ) { ++reflows; };
	child->setPixelsSize( 40, 40 );
	child->setStyleSheet( "#viewport-probe { background-color: #ff0000; } "
						  "@media (min-width:100dp) { "
						  "#viewport-probe { background-color: #00ff00; } }" );
	EXPECT_TRUE( probe->getBackgroundColor() == Color::Red );

	child->update( Time::Zero );
	EXPECT_EQ( reflows, 0 );
	EXPECT_TRUE( child->getPixelsSize() == parent->getPixelsSize() );
	EXPECT_EQ( child->getSize().x, 256.f );
	EXPECT_TRUE( probe->getBackgroundColor() == Color( "#00ff00" ) );

	host->setPixelDensity( 1.f );
	EXPECT_EQ( reflows, 0 );
	EXPECT_TRUE( child->getPixelsSize() == parent->getPixelsSize() );
	EXPECT_EQ( child->getSize().x, 128.f );
}

UTEST( UISceneDensity, EmbeddedViewportResizeReappliesViewportLengths ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	host->setPixelDensity( 1.f );
	auto hostContext = host->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setSize( 200.f, 160.f );
	auto* child = UISceneNode::New( fixture.app.getWindow() );
	child->setParent( parent );
	auto context = child->makeCurrent();
	child->setPixelsSize( 100.f, 100.f );
	auto* widget = eeNew( DensityReflowProbe, () );
	widget->setId( "viewport-length" );
	int reflows = 0;
	widget->capture = [&]( UIDensityReflow& ) { ++reflows; };
	child->setStyleSheet( "#viewport-length { width: 50vw; height: 20dp; }" );
	EXPECT_EQ( widget->getPixelsSize().x, 50.f );
	child->update( Time::Zero );
	EXPECT_EQ( widget->getPixelsSize().x, 100.f );
	parent->setPixelsSize( 240.f, 160.f );
	child->update( Time::Zero );
	EXPECT_EQ( widget->getPixelsSize().x, 120.f );
	EXPECT_EQ( reflows, 0 );
}

UTEST( UISceneDensity, InternalPixelSettersPreserveTheOtherLogicalAxis ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.25f );
	auto context = scene->makeCurrent();
	auto* width = eeNew( PixelSetterWidget, () );
	auto* height = eeNew( PixelSetterWidget, () );
	width->setSize( 100.5f, 20.5f );
	height->setSize( 100.5f, 20.5f );
	width->setInternalPixelsWidth( 40.f );
	height->setInternalPixelsHeight( 30.f );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( width->getPixelsSize().x, 40.f );
	EXPECT_EQ( width->getPixelsSize().y, 41.f );
	EXPECT_EQ( height->getPixelsSize().x, 201.f );
	EXPECT_EQ( height->getPixelsSize().y, 30.f );
}

// The public setters give both axes their unit, even where the size stays: a size set in pixels
// after the same one in dp is in pixels, and the other way around.
UTEST( UISceneDensity, PublicSizeSettersSetTheUnitOfBothAxes ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* pixels = eeNew( PixelSetterWidget, () );
	auto* dp = eeNew( PixelSetterWidget, () );
	pixels->setSize( 100, 40 );
	dp->setPixelsSize( 100, 40 );
	const int pixelsChanges = pixels->sizeChanges;
	const int dpChanges = dp->sizeChanges;
	pixels->setPixelsSize( 100, 40 );
	dp->setSize( 100, 40 );
	// Only the unit changed: no size change is reported.
	EXPECT_EQ( pixelsChanges, pixels->sizeChanges );
	EXPECT_EQ( dpChanges, dp->sizeChanges );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 100.f, pixels->getPixelsSize().getWidth() );
	EXPECT_EQ( 40.f, pixels->getPixelsSize().getHeight() );
	EXPECT_EQ( 200.f, dp->getPixelsSize().getWidth() );
	EXPECT_EQ( 80.f, dp->getPixelsSize().getHeight() );
}

// Resizing one axis in pixels leaves the other in dp.
UTEST( UISceneDensity, OneAxisResizeKeepsTheOtherAxisUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* width = eeNew( PixelSetterWidget, () );
	auto* height = eeNew( PixelSetterWidget, () );
	width->setSize( 100, 40 );
	height->setSize( 100, 40 );
	width->setPixelsWidth( 120 );
	height->setPixelsHeight( 50 );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 120.f, width->getPixelsSize().getWidth() );
	EXPECT_EQ( 80.f, width->getPixelsSize().getHeight() );
	EXPECT_EQ( 200.f, height->getPixelsSize().getWidth() );
	EXPECT_EQ( 50.f, height->getPixelsSize().getHeight() );
}

// Resizing one axis in dp leaves the other in pixels.
UTEST( UISceneDensity, OneAxisResizeInDpKeepsTheOtherAxisInPixels ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* width = UIWidget::New();
	auto* height = UIWidget::New();
	width->setPixelsSize( 100, 40 );
	height->setPixelsSize( 100, 40 );
	EXPECT_TRUE( width == width->setWidth( 80 ) );
	EXPECT_TRUE( height == height->setHeight( 30 ) );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 160.f, width->getPixelsSize().getWidth() );
	EXPECT_EQ( 40.f, width->getPixelsSize().getHeight() );
	EXPECT_EQ( 100.f, height->getPixelsSize().getWidth() );
	EXPECT_EQ( 60.f, height->getPixelsSize().getHeight() );
}

// A layout matching its parent on one axis keeps the other axis in the unit it was given.
UTEST( UISceneDensity, MatchParentAxisLeavesTheOtherAxisUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setSize( 300, 200 );
	const std::vector<std::pair<std::string, UIWidget*>> layouts{
		{ "horizontal linear", UILinearLayout::NewHorizontal() },
		{ "vertical linear", UILinearLayout::NewVertical() },
		{ "relative", UIRelativeLayout::New() },
		{ "flow", UIFlowLayout::New() },
		{ "scroll view", UIScrollView::New() } };
	for ( const auto& [name, layout] : layouts ) {
		layout->setParent( parent );
		layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
		layout->setHeight( 20 );
	}
	scene->update( Milliseconds( 16 ) );
	for ( const auto& [name, layout] : layouts ) {
		EXPECT_EQ_MSG( 300.f, layout->getPixelsSize().getWidth(), name.c_str() );
		EXPECT_EQ_MSG( 20.f, layout->getPixelsSize().getHeight(), name.c_str() );
	}
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	for ( const auto& [name, layout] : layouts ) {
		EXPECT_EQ_MSG( 600.f, layout->getPixelsSize().getWidth(), name.c_str() );
		EXPECT_EQ_MSG( 40.f, layout->getPixelsSize().getHeight(), name.c_str() );
	}
}

// A layout keeps in pixels an axis matching its parent also when that axis did not change: a
// density change does not scale it away from its parent before the layout sizes it again, and a
// child anchored to both edges keeps the width it shares with it.
UTEST( UISceneDensity, UnchangedMatchParentAxisFollowsItsParent ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setPixelsSize( 300, 200 );
	auto* layout = UIRelativeLayout::New();
	layout->setParent( parent );
	layout->setSize( 300, 50 );
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	auto* child = UIWidget::New();
	child->setParent( layout );
	child->setPixelsSize( 300, 20 );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, layout->getPixelsSize().getWidth() );
	EXPECT_EQ( 200.f, layout->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, layout->getPixelsSize().getWidth() );
	EXPECT_EQ( 300.f, child->getPixelsSize().getWidth() );
}

// A maximum that caps an axis a layout does not size leaves that axis in its unit.
UTEST( UISceneDensity, MaximumCapLeavesAnAxisTheLayoutDoesNotSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setSize( 300, 400 );
	auto* row = UILinearLayout::NewHorizontal();
	row->setParent( parent );
	row->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	row->setMaxHeightEq( "300px" );
	row->setHeight( 200 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 200.f, row->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, row->getPixelsSize().getHeight() );
	// The capped size is the one kept, in dp: 150dp.
	scene->setPixelDensity( 1.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 150.f, row->getPixelsSize().getHeight() );
}

// A scroll view matching a parent that is not a layout has its new size when anything restored
// after the layout pass reads it, its parent included.
UTEST( UISceneDensity, ScrollViewHasItsSizeForItsParentsRestore ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = eeNew( DensityReflowProbe, () );
	parent->setParent( scene->getRoot() );
	parent->setSize( 300, 200 );
	auto* view = UIScrollView::New();
	view->setParent( parent );
	view->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, view->getPixelsSize().getWidth() );
	Float seen = 0.f;
	parent->capture = [&]( UIDensityReflow& reflow ) {
		reflow.restoreAfterLayout(
			[&]( const UIDensityReflow& ) { seen = view->getPixelsSize().getWidth(); } );
	};
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 600.f, seen );
}

// A layout matching its parent takes the parent's new size in the density change, before its
// children resolve their anchors against it: a child anchored to both edges follows it.
UTEST( UISceneDensity, AnchoredChildOfAMatchParentLayoutFollowsADensityChange ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setSize( 300, 200 );
	auto* layout = UIRelativeLayout::New();
	layout->setParent( parent );
	layout->setSize( 300, 50 );
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	auto* child = UIWidget::New();
	child->setParent( layout );
	child->setPixelsSize( 300, 20 );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, layout->getPixelsSize().getWidth() );
	EXPECT_EQ( 300.f, child->getPixelsSize().getWidth() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 600.f, layout->getPixelsSize().getWidth() );
	EXPECT_EQ( 600.f, child->getPixelsSize().getWidth() );
}

// A scroll view matching a plain parent that a layout resizes in the density change's layout pass
// has its new size when the callbacks restored after that pass read it.
UTEST( UISceneDensity, ScrollViewFollowsAParentALayoutResizesBeforeTheRestores ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* outer = UILinearLayout::NewVertical();
	outer->setParent( scene->getRoot() );
	outer->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	outer->setSize( 300, 200 );
	auto* parent = eeNew( DensityReflowProbe, () );
	parent->setParent( outer );
	parent->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	parent->setHeight( 100 );
	auto* view = UIScrollView::New();
	view->setParent( parent );
	view->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	scene->update( Milliseconds( 16 ) );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, parent->getPixelsSize().getWidth() );
	EXPECT_EQ( 300.f, view->getPixelsSize().getWidth() );
	Float seenParent = 0.f, seen = 0.f;
	parent->capture = [&]( UIDensityReflow& reflow ) {
		reflow.restoreAfterLayout( [&]( const UIDensityReflow& ) {
			seenParent = parent->getPixelsSize().getWidth();
			seen = view->getPixelsSize().getWidth();
		} );
	};
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 600.f, seenParent );
	EXPECT_EQ( 600.f, seen );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 600.f, view->getPixelsSize().getWidth() );
}

// An HTML element whose CSS sets its width only keeps its height in the unit it was given.
UTEST( UISceneDensity, CSSWidthLeavesTheHeightUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* widget = UIHTMLWidget::New();
	widget->setParent( scene->getRoot() );
	widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	widget->setStyleSheetInlineProperty( "width", "100px" );
	widget->setHeight( 30 );
	widget->setBoxSizing( CSSBoxSizing::BorderBox );
	EXPECT_EQ( 100.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 30.f, widget->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 60.f, widget->getPixelsSize().getHeight() );
}

// A block whose CSS sets its width keeps its height in the unit it was given across its layout
// passes.
UTEST( UISceneDensity, LaidOutBlockCSSWidthLeavesTheHeightUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	scene->loadLayoutFromString(
		R"html(<div id="density-block" style="width: 100px">Text</div>)html" );
	auto* widget = scene->getRoot()->find<UIWidget>( "density-block" );
	ASSERT_TRUE( widget != nullptr );
	scene->update( Milliseconds( 16 ) );
	widget->setLayoutHeightPolicy( SizePolicy::Fixed );
	widget->setHeight( 30 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 100.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 30.f, widget->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 60.f, widget->getPixelsSize().getHeight() );
}

// A wrap-content flow keeps the width of its content across a density change: it fills its
// parent only while it packs.
UTEST( UISceneDensity, WrapContentFlowKeepsItsContentWidth ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setPixelsSize( 300, 200 );
	auto* flow = UIFlowLayout::New();
	flow->setParent( parent );
	flow->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::Fixed );
	flow->setHeight( 50 );
	auto* child = UIWidget::New();
	child->setParent( flow );
	child->setPixelsSize( 100, 20 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 100.f, flow->getPixelsSize().getWidth() );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 100.f, flow->getPixelsSize().getWidth() );
	EXPECT_EQ( 100.f, child->getPixelsSize().getWidth() );
}

// A vertical layout matching the height of a plain parent with padding takes the same height
// from its growth step and its packing, and keeps it across a density change.
UTEST( UISceneDensity, VerticalLayoutMatchHeightInAPaddedPlainParent ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setSize( 300, 200 );
	parent->setPadding( Rectf( 0, 10, 0, 10 ) );
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( parent );
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 180.f, layout->getPixelsSize().getHeight() );
	Uint32 sizeEvents = 0;
	layout->on( Event::OnSizeChange, [&]( const Event* ) { ++sizeEvents; } );
	layout->setLayoutDirty( LayoutInvalidation::ContainerLayout );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 0u, sizeEvents );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 360.f, layout->getPixelsSize().getHeight() );
}

// A size in dp keeps within its limits at a new density, before any layout pass: a child
// anchored to it resolves against the limited size.
UTEST( UISceneDensity, DensityChangeKeepsADpSizeWithinItsLimits ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setSize( 300, 600 );
	auto* row = UIRelativeLayout::New();
	row->setParent( parent );
	row->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	row->setMaxHeightEq( "300px" );
	row->setHeight( 200 );
	auto* child = UIWidget::New();
	child->setParent( row );
	child->setPixelsSize( 50, 200 );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_BOTTOM );
	auto* plain = UIWidget::New();
	plain->setParent( scene->getRoot() );
	plain->setMaxHeightEq( "300px" );
	plain->setSize( 100, 200 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 200.f, row->getPixelsSize().getHeight() );
	EXPECT_EQ( 200.f, child->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, row->getPixelsSize().getHeight() );
	EXPECT_EQ( 300.f, child->getPixelsSize().getHeight() );
	EXPECT_EQ( 300.f, plain->getPixelsSize().getHeight() );
}

// A child of a plain widget that a linear layout sizes resolves a percentage limit against the
// parent's new size in a density change, not against the size the layout pass has yet to give.
UTEST( UISceneDensity, PercentageLimitResolvesAgainstALinearLayoutChildsNewSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setSize( 300, 200 );
	auto* parent = UIWidget::New();
	parent->setParent( layout );
	parent->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	parent->setHeight( 50 );
	auto* child = UIWidget::New();
	child->setParent( parent );
	scene->update( Milliseconds( 16 ) );
	child->setMaxWidthEq( "100%" );
	child->setSize( 200, 20 );
	EXPECT_EQ( 300.f, parent->getPixelsSize().getWidth() );
	EXPECT_EQ( 200.f, child->getPixelsSize().getWidth() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 600.f, parent->getPixelsSize().getWidth() );
	EXPECT_EQ( 400.f, child->getPixelsSize().getWidth() );
}

// An inline block whose CSS width is a percentage keeps its height in the unit it was given when
// the percentage resolves again.
UTEST( UISceneDensity, PercentageCSSWidthLeavesTheHeightUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	scene->loadLayoutFromString(
		R"html(<div id="density-outer" style="box-sizing: border-box; width: 200px">Text <div id="density-inner" style="display: inline-block; width: 50%">Inner</div></div>)html" );
	auto* outer = scene->getRoot()->find<UIWidget>( "density-outer" );
	auto* inner = scene->getRoot()->find<UIWidget>( "density-inner" );
	ASSERT_TRUE( outer != nullptr && inner != nullptr );
	scene->update( Milliseconds( 16 ) );
	inner->setLayoutHeightPolicy( SizePolicy::Fixed );
	inner->setHeight( 30 );
	scene->update( Milliseconds( 16 ) );
	const Float widthBefore = inner->getPixelsSize().getWidth();
	outer->setStyleSheetInlineProperty( "padding-left", "20px" );
	scene->update( Milliseconds( 16 ) );
	EXPECT_NE( widthBefore, inner->getPixelsSize().getWidth() );
	EXPECT_EQ( 30.f, inner->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 60.f, inner->getPixelsSize().getHeight() );
}

// A stack widget a linear layout sizes keeps its active page at its size across a density change:
// the layout pass resizes it through its setter.
UTEST( UISceneDensity, StackWidgetPageFollowsItsLinearLayoutSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setSize( 300, 200 );
	auto* stack = UIStackWidget::New();
	stack->setParent( layout );
	stack->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	stack->setHeight( 100 );
	auto* page = UIWidget::New();
	page->setParent( stack );
	stack->setActiveWidget( page );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, page->getPixelsSize().getWidth() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 600.f, stack->getPixelsSize().getWidth() );
	EXPECT_EQ( 600.f, page->getPixelsSize().getWidth() );
}

// A percentage limit resolves against the final size of a parent that a bordered linear layout
// sizes in a density change.
UTEST( UISceneDensity, PercentageLimitInABorderedLinearLayout ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setSize( 300, 200 );
	layout->setBorderEnabled( true );
	layout->setBorderWidth( 10 );
	auto* parent = UIWidget::New();
	parent->setParent( layout );
	parent->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	parent->setHeight( 50 );
	auto* child = UIWidget::New();
	child->setParent( parent );
	scene->update( Milliseconds( 16 ) );
	child->setMaxWidthEq( "100%" );
	child->setSize( 295, 20 );
	EXPECT_EQ( 295.f, child->getPixelsSize().getWidth() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 590.f, child->getPixelsSize().getWidth() );
}

// A percentage limit resolves against the final size of a pane a linear layout sizes by weight in
// a density change.
UTEST( UISceneDensity, PercentageLimitInAWeightedPane ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setSize( 300, 200 );
	UIWidget* panes[2];
	for ( auto*& pane : panes ) {
		pane = UIWidget::New();
		pane->setParent( layout );
		pane->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
		pane->setLayoutWeight( 0.5f );
	}
	auto* child = UIWidget::New();
	child->setParent( panes[0] );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 100.f, panes[0]->getPixelsSize().getHeight() );
	child->setMaxHeightEq( "100%" );
	child->setSize( 50, 80 );
	EXPECT_EQ( 80.f, child->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 200.f, panes[0]->getPixelsSize().getHeight() );
	EXPECT_EQ( 160.f, child->getPixelsSize().getHeight() );
}

// A decorated window anchored to both edges keeps its gaps after a density change: anchors size
// the whole window, decoration included.
UTEST( UISceneDensity, AnchoredWindowKeepsItsGaps ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	UIWindow::StyleConfig config;
	config.TitlebarAutoSize = false;
	config.TitlebarSize = Sizei( 0, 24 );
	config.BorderAutoSize = false;
	config.BorderSize = Sizei( 4, 4 );
	auto* window = UIWindow::NewOpt( UIWindow::SIMPLE_LAYOUT, config );
	window->setParent( scene->getRoot() );
	window->setSize( 300, 200 );
	const Float decoration = window->getSize().getWidth() - 300.f;
	const Float rootWidth = scene->getRoot()->getPixelsSize().getWidth();
	window->setPosition( 20, 20 );
	window->setSize( rootWidth - 40.f - decoration, 200 );
	EXPECT_EQ( rootWidth - 20.f,
			   window->getPixelsPosition().x + window->getPixelsSize().getWidth() );
	window->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 40.f, window->getPixelsPosition().x );
	EXPECT_EQ( rootWidth - 40.f,
			   window->getPixelsPosition().x + window->getPixelsSize().getWidth() );
}

// A limit the repair applies after the layout pass reaches the children that ask for size
// changes: a layout matching the panel follows it.
UTEST( UISceneDensity, LimitRepairReachesAMatchParentLayout ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* panel = UIWidget::New();
	panel->setParent( scene->getRoot() );
	panel->enableReportSizeChangeToChildren();
	panel->setMaxWidthEq( "300px" );
	panel->setSize( 200, 100 );
	auto* layout = UIRelativeLayout::New();
	layout->setParent( panel );
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 200.f, layout->getPixelsSize().getWidth() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, panel->getPixelsSize().getWidth() );
	EXPECT_EQ( 300.f, layout->getPixelsSize().getWidth() );
}

// A child a linear layout moves during a density change keeps the anchor distances it had: its
// repair resolves them against the final size.
UTEST( UISceneDensity, AnchoredChildOfALinearLayoutKeepsItsDistances ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setPixelsSize( 300, 400 );
	auto* header = UIWidget::New();
	header->setParent( layout );
	header->setSize( 100, 20 );
	auto* child = UIWidget::New();
	child->setParent( layout );
	child->setSize( 280, 50 );
	scene->update( Milliseconds( 16 ) );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 260.f, child->getPixelsSize().getWidth() );
}

// A child anchored inside a layout that its parent's repair resizes resolves against the layout's
// new pass.
UTEST( UISceneDensity, AnchoredChildResolvesAfterItsLayoutFollowsARepairedParent ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* host = UIWidget::New();
	host->setParent( scene->getRoot() );
	host->setPixelsSize( 600, 400 );
	auto* panel = UIWidget::New();
	panel->setParent( host );
	panel->enableReportSizeChangeToChildren();
	panel->setSize( 600, 200 );
	panel->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	auto* layout = UIRelativeLayout::New();
	layout->setParent( panel );
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	auto* child = UIWidget::New();
	child->setParent( layout );
	scene->update( Milliseconds( 16 ) );
	child->setPixelsSize( 600, 20 );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 600.f, panel->getPixelsSize().getWidth() );
	EXPECT_EQ( 600.f, layout->getPixelsSize().getWidth() );
	EXPECT_EQ( 600.f, child->getPixelsSize().getWidth() );
}

// A limit inside a hidden, collapsed layout is not resolved against its zero size: the child
// comes back at its size when the layout is shown.
UTEST( UISceneDensity, LimitInAHiddenLayoutWaitsForItsSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* host = UIWidget::New();
	host->setParent( scene->getRoot() );
	host->setPixelsSize( 300, 200 );
	auto* layout = UIRelativeLayout::New();
	layout->setParent( host );
	layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	auto* child = UIWidget::New();
	child->setParent( layout );
	scene->update( Milliseconds( 16 ) );
	child->setMaxWidthEq( "100%" );
	child->setSize( 120, 20 );
	EXPECT_EQ( 120.f, child->getPixelsSize().getWidth() );
	layout->setVisible( false );
	scene->update( Milliseconds( 16 ) );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	layout->setVisible( true );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 240.f, child->getPixelsSize().getWidth() );
}

// A child a relative layout centers and anchors to both edges keeps its gaps across a density
// change: the stretch starts from the gap it keeps, not from where the layout put it.
UTEST( UISceneDensity, CenteredAnchoredChildOfARelativeLayoutKeepsItsGaps ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* layout = UIRelativeLayout::New();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setPixelsSize( 600, 200 );
	auto* child = UIWidget::New();
	child->setParent( layout );
	child->setLayoutGravity( UI_HALIGN_CENTER | UI_VALIGN_TOP );
	child->setSize( 400, 20 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 100.f, child->getPixelsPosition().x );
	child->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 1.5f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, child->getPixelsSize().getWidth() );
	EXPECT_EQ( 150.f, child->getPixelsPosition().x );
}

// A parent the repair resizes does not move its anchored children by that change: they resolve
// from the gaps they keep, in their own repair.
UTEST( UISceneDensity, RepairedParentLeavesItsAnchoredChildrenToTheirRepair ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* host = UIWidget::New();
	host->setParent( scene->getRoot() );
	host->setPixelsSize( 400, 300 );
	auto* panel = UIWidget::New();
	panel->setParent( host );
	panel->enableReportSizeChangeToChildren();
	panel->setSize( 400, 200 );
	panel->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	auto* child = UIWidget::New();
	child->setParent( panel );
	child->setPixelsSize( 40, 20 );
	child->setPixelsPosition( 350, 0 );
	child->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 400.f, panel->getPixelsSize().getWidth() );
	EXPECT_EQ( 40.f, child->getPixelsSize().getWidth() );
	EXPECT_EQ( 380.f, child->getPixelsPosition().x + child->getPixelsSize().getWidth() );
}

// A widget a restore callback moves keeps the anchor gaps of that move.
UTEST( UISceneDensity, RestoreCallbackMoveRecordsItsAnchorGaps ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = eeNew( DensityReflowProbe, () );
	parent->setParent( scene->getRoot() );
	parent->setPixelsSize( 400, 300 );
	auto* child = UIWidget::New();
	child->setParent( parent );
	child->setPixelsSize( 40, 20 );
	child->setPixelsPosition( 350, 0 );
	child->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	parent->capture = [&]( UIDensityReflow& reflow ) {
		reflow.restoreAfterLayout(
			[&]( const UIDensityReflow& ) { child->setPixelsPosition( 300, 0 ); } );
	};
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 300.f, child->getPixelsPosition().x );
	parent->capture = nullptr;
	scene->setPixelDensity( 1.f );
	// A 60px gap at 2x is 30dp, 30px at 1x.
	EXPECT_EQ( 330.f, child->getPixelsPosition().x );
}

class CountingLinearLayout : public UILinearLayout {
  public:
	CountingLinearLayout() : UILinearLayout( "linearlayout", UIOrientation::Vertical ) {}

	Uint32 passes{ 0 };

	virtual void updateLayout() {
		++passes;
		UILinearLayout::updateLayout();
	}
};

// The repair after a density change lays a list out a bounded number of times, however many of
// its rows a limit resizes.
UTEST( UISceneDensity, RepairLaysOutAListABoundedNumberOfTimes ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* list = eeNew( CountingLinearLayout, () );
	list->setParent( scene->getRoot() );
	list->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	list->setPixelsSize( 300, 600 );
	std::vector<UIWidget*> rows;
	for ( int i = 0; i < 100; ++i ) {
		auto* row = UIWidget::New();
		row->setParent( list );
		rows.push_back( row );
	}
	scene->update( Milliseconds( 16 ) );
	for ( auto* row : rows ) {
		row->setMaxWidthEq( "100%" );
		row->setSize( 280, 5 );
	}
	scene->update( Milliseconds( 16 ) );
	list->passes = 0;
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 300.f, rows.back()->getPixelsSize().getWidth() );
	EXPECT_LE( list->passes, 6u );
}

// A scroll view anchored to its parent's right edge and matching it takes its new size before
// resolving its anchor against it.
UTEST( UISceneDensity, RightAnchoredScrollViewStaysInItsParent ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* panel = UIWidget::New();
	panel->setParent( scene->getRoot() );
	panel->setSize( 300, 200 );
	auto* view = UIScrollView::New();
	view->setParent( panel );
	view->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, view->getPixelsSize().getWidth() );
	view->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 600.f, view->getPixelsSize().getWidth() );
	EXPECT_EQ( 0.f, view->getPixelsPosition().x );
}

class DensityChildCreator : public UIWidget {
  public:
	DensityChildCreator() : UIWidget( "density-child-creator" ) {}

	UIWidget* created{ nullptr };

  protected:
	virtual void onPixelDensityChange( Float oldDensity, Float newDensity ) {
		UIWidget::onPixelDensityChange( oldDensity, newDensity );
		if ( created )
			return;
		created = UIWidget::New();
		created->setParent( this );
		created->setPixelsSize( 40, 20 );
		created->setPixelsPosition( getPixelsSize().getWidth() - 60.f, 0 );
		created->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	}
};

// A widget a density hook creates is repaired with the others: it keeps the anchor gap it was
// created with when the repair resizes its parent.
UTEST( UISceneDensity, WidgetCreatedDuringADensityChangeIsRepaired ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* host = UIWidget::New();
	host->setParent( scene->getRoot() );
	host->setPixelsSize( 400, 300 );
	auto* panel = eeNew( DensityChildCreator, () );
	panel->setParent( host );
	panel->enableReportSizeChangeToChildren();
	panel->setSize( 400, 200 );
	panel->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	ASSERT_TRUE( panel->created != nullptr );
	EXPECT_EQ( 400.f, panel->getPixelsSize().getWidth() );
	EXPECT_EQ( 340.f, panel->created->getPixelsPosition().x );
}

// A limit is not resolved on an axis a collapsed parent has no size on: the child keeps its width
// until the parent opens again.
UTEST( UISceneDensity, LimitOnACollapsedAxisWaitsForItsSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* pane = UIWidget::New();
	pane->setParent( scene->getRoot() );
	pane->setPixelsSize( 300, 600 );
	auto* child = UIWidget::New();
	child->setParent( pane );
	child->setMaxWidthEq( "100%" );
	child->setSize( 100, 20 );
	EXPECT_EQ( 100.f, child->getPixelsSize().getWidth() );
	pane->setPixelsSize( 0, 600 );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	pane->setPixelsSize( 300, 600 );
	EXPECT_EQ( 200.f, child->getPixelsSize().getWidth() );
}

// A limit applied on one axis leaves the other axis, on which a collapsed parent has no size yet,
// as it was.
UTEST( UISceneDensity, LimitOnOneAxisLeavesACollapsedAxisAlone ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* pane = UIWidget::New();
	pane->setParent( scene->getRoot() );
	pane->setPixelsSize( 300, 600 );
	auto* preview = UIWidget::New();
	preview->setParent( pane );
	preview->setMaxWidthEq( "100%" );
	preview->setMaxHeightEq( "300px" );
	preview->setSize( 100, 200 );
	EXPECT_EQ( 100.f, preview->getPixelsSize().getWidth() );
	pane->setPixelsSize( 0, 600 );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, preview->getPixelsSize().getHeight() );
	pane->setPixelsSize( 300, 600 );
	EXPECT_EQ( 200.f, preview->getPixelsSize().getWidth() );
}

// The anchor repair keeps a dp width in dp: with the anchor cleared, it follows the density again.
UTEST( UISceneDensity, ClearedAnchorLeavesADpWidth ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* parent = UIWidget::New();
	parent->setParent( scene->getRoot() );
	parent->setSize( 400, 300 );
	auto* panel = UIWidget::New();
	panel->setParent( parent );
	panel->setPosition( 20, 0 );
	panel->setSize( 360, 20 );
	panel->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 720.f, panel->getPixelsSize().getWidth() );
	panel->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP );
	scene->setPixelDensity( 1.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 360.f, panel->getPixelsSize().getWidth() );
}

// Anchored panels nested through layouts settle in one density change, however deep.
UTEST( UISceneDensity, NestedAnchoredPanelsSettleInOneChange ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* host = UIWidget::New();
	host->setParent( scene->getRoot() );
	host->setPixelsSize( 400, 600 );
	Node* parent = host;
	UIWidget* panels[5]{};
	for ( int i = 0; i < 5; ++i ) {
		auto* panel = UIWidget::New();
		panel->setParent( parent );
		panel->enableReportSizeChangeToChildren();
		panel->setSize( 400, 100 );
		panels[i] = panel;
		if ( i == 4 )
			break;
		auto* layout = UIRelativeLayout::New();
		layout->setParent( panel );
		layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
		parent = layout;
	}
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 400.f, panels[4]->getPixelsSize().getWidth() );
	for ( auto* panel : panels )
		panel->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	for ( auto* panel : panels )
		EXPECT_EQ( 400.f, panel->getPixelsSize().getWidth() );
}

// A size change the repair makes can run a handler that deletes a widget the repair has yet to
// reach: the repair skips it.
UTEST( UISceneDensity, RepairSkipsAWidgetDeletedDuringIt ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* panel = UIWidget::New();
	panel->setParent( scene->getRoot() );
	panel->setPixelsSize( 400, 300 );
	auto* stretched = UIWidget::New();
	stretched->setParent( panel );
	stretched->setPosition( 20, 0 );
	stretched->setSize( 360, 20 );
	stretched->setAnchors( UI_ANCHOR_LEFT | UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	UIWidget* sibling = UIWidget::New();
	sibling->setParent( panel );
	auto* grandchild = UIWidget::New();
	grandchild->setParent( sibling );
	stretched->on( Event::OnSizeChange, [&]( const Event* ) {
		if ( sibling ) {
			eeDelete( sibling );
			sibling = nullptr;
		}
	} );
	scene->setPixelDensity( 2.f );
	EXPECT_TRUE( sibling == nullptr );
	EXPECT_EQ( 320.f, stretched->getPixelsSize().getWidth() );
}

// A right-anchored scroll view whose width is not a whole number of dp keeps its gap exactly.
UTEST( UISceneDensity, RightAnchoredOddWidthKeepsItsGap ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* panel = UIWidget::New();
	panel->setParent( scene->getRoot() );
	panel->setPixelsSize( 641, 200 );
	panel->setPadding( Rectf( 10, 0, 10, 0 ) );
	auto* view = UIScrollView::New();
	view->setParent( panel );
	view->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	view->setPixelsPosition( 10, 0 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 621.f, view->getPixelsSize().getWidth() );
	view->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 601.f, view->getPixelsSize().getWidth() );
	EXPECT_EQ( 20.f, view->getPixelsPosition().x );
}

// An image that sizes its height from its width leaves the width in the unit it was given.
UTEST( UISceneDensity, PlainImageSizingItsHeightKeepsItsWidthUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	Image bitmap( 200, 100, 4, Color::Red );
	auto texture = TextureFactory::instance()->loadFromPixels(
		bitmap.getPixelsPtr(), bitmap.getWidth(), bitmap.getHeight(), bitmap.getChannels() );
	ASSERT_TRUE( texture != nullptr );
	auto context = scene->makeCurrent();
	auto* image = UIImage::New();
	image->setParent( scene->getRoot() );
	image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	image->setDrawable( texture );
	image->setWidth( 150 );
	EXPECT_EQ( 150.f, image->getPixelsSize().getWidth() );
	EXPECT_EQ( 75.f, image->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 300.f, image->getPixelsSize().getWidth() );
}

// A max-width that caps an image's fixed width leaves that width in its unit: the capped size is
// the one kept, in dp, and follows the density back.
UTEST( UISceneDensity, ImageMaxWidthCapKeepsTheWidthUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	Image bitmap( 200, 100, 4, Color::Red );
	auto texture = TextureFactory::instance()->loadFromPixels(
		bitmap.getPixelsPtr(), bitmap.getWidth(), bitmap.getHeight(), bitmap.getChannels() );
	ASSERT_TRUE( texture != nullptr );
	auto context = scene->makeCurrent();
	auto* image = UIImage::New();
	image->setParent( scene->getRoot() );
	image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	image->setMaxWidthEq( "200px" );
	image->setDrawable( texture );
	image->setWidth( 150 );
	EXPECT_EQ( 150.f, image->getPixelsSize().getWidth() );
	EXPECT_EQ( 75.f, image->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 200.f, image->getPixelsSize().getWidth() );
	EXPECT_EQ( 100.f, image->getPixelsSize().getHeight() );
	scene->setPixelDensity( 1.f );
	EXPECT_EQ( 100.f, image->getPixelsSize().getWidth() );
	EXPECT_EQ( 50.f, image->getPixelsSize().getHeight() );
}

UTEST( UISceneDensity, ImageAutoSizeUsesItsParentsReflowedWidth ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	Image bitmap( 300, 150, 4, Color::Red );
	auto texture = TextureFactory::instance()->loadFromPixels(
		bitmap.getPixelsPtr(), bitmap.getWidth(), bitmap.getHeight(), bitmap.getChannels() );
	ASSERT_TRUE( texture != nullptr );

	auto* layout = UILinearLayout::NewVertical();
	layout->setParent( scene->getRoot() );
	layout->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	layout->setSize( 220, 200 );
	auto* parent = UIWidget::New();
	parent->setParent( layout );
	parent->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	parent->setHeight( 150 );
	scene->update( Milliseconds( 16 ) );
	ASSERT_EQ( 220.f, parent->getPixelsSize().getWidth() );

	auto* wrapped = UIImage::New();
	wrapped->setParent( parent );
	wrapped->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
	wrapped->setMaxWidthEq( "50%" );
	wrapped->setDrawable( texture );
	wrapped->setPosition( 10, 0 );
	wrapped->setAnchors( UI_ANCHOR_TOP | UI_ANCHOR_RIGHT );
	auto* fixedWidth = UIImage::New();
	fixedWidth->setParent( parent );
	fixedWidth->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	fixedWidth->setMaxWidthEq( "50%" );
	fixedWidth->setDrawable( texture );
	fixedWidth->setWidth( 90 );
	scene->update( Milliseconds( 16 ) );
	ASSERT_TRUE( wrapped->getPixelsSize() == Sizef( 110, 55 ) );
	ASSERT_TRUE( fixedWidth->getPixelsSize() == Sizef( 90, 45 ) );

	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	ASSERT_EQ( 440.f, parent->getPixelsSize().getWidth() );
	EXPECT_TRUE( wrapped->getPixelsSize() == Sizef( 220, 110 ) );
	EXPECT_TRUE( fixedWidth->getPixelsSize() == Sizef( 180, 90 ) );
	EXPECT_EQ( 20.f, wrapped->getPixelsPosition().x );

	scene->setPixelDensity( 1.f );
	scene->update( Milliseconds( 16 ) );
	ASSERT_EQ( 220.f, parent->getPixelsSize().getWidth() );
	EXPECT_TRUE( wrapped->getPixelsSize() == Sizef( 110, 55 ) );
	EXPECT_TRUE( fixedWidth->getPixelsSize() == Sizef( 90, 45 ) );
	EXPECT_EQ( 10.f, wrapped->getPixelsPosition().x );
}

// A window takes the size of its content: resizing one axis adds the decoration to that axis
// only, and the other keeps its size however often it is called.
UTEST( UISceneDensity, WindowOneAxisResizeKeepsTheOtherAxis ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	UIWindow::StyleConfig config;
	config.TitlebarAutoSize = false;
	config.TitlebarSize = Sizei( 0, 24 );
	config.BorderAutoSize = false;
	config.BorderSize = Sizei( 4, 4 );
	auto* window = UIWindow::NewOpt( UIWindow::SIMPLE_LAYOUT, config );
	window->setParent( scene->getRoot() );
	window->setSize( 300, 200 );
	const Sizef full( window->getSize() );
	ASSERT_TRUE( full.y > 200.f );
	const Sizef decoration( full.x - 300.f, full.y - 200.f );
	window->setWidth( 320 );
	window->setWidth( 340 );
	EXPECT_EQ( 340.f + decoration.x, window->getSize().getWidth() );
	EXPECT_EQ( full.y, window->getSize().getHeight() );
	window->setHeight( 220 );
	window->setHeight( 240 );
	EXPECT_EQ( 340.f + decoration.x, window->getSize().getWidth() );
	EXPECT_EQ( 240.f + decoration.y, window->getSize().getHeight() );
}

// A window growing one axis to its minimum leaves the other in its unit.
UTEST( UISceneDensity, WindowMinimumKeepsTheOtherAxisUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 2.f );
	auto context = scene->makeCurrent();
	auto* window = UIWindow::New();
	window->setParent( scene->getRoot() );
	window->setMinWindowSize( 150, 50 );
	window->setSize( 300, 200 );
	const Float height = window->getSize().getHeight();
	window->setPixelsWidth( 10 );
	EXPECT_TRUE( window->getSize().getWidth() >= 150.f );
	EXPECT_EQ( height, window->getSize().getHeight() );
	scene->setPixelDensity( 1.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( height, window->getPixelsSize().getHeight() );
}

// Resizing a layout whose match-parent child waits to lay itself out tells that child's
// children of the size it takes.
UTEST( UISceneDensity, OneAxisResizeReachesTheChildrenOfAPendingLayout ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* outer = UIRelativeLayout::New();
	outer->setParent( scene->getRoot() );
	outer->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	outer->setSize( 200, 100 );
	scene->update( Milliseconds( 16 ) );
	auto* inner = UIRelativeLayout::New();
	inner->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::Fixed );
	inner->setHeight( 50 );
	inner->enableReportSizeChangeToChildren();
	auto* child = UIWidget::New();
	child->setParent( inner );
	int parentSizeChanges = 0;
	child->on( Event::OnParentSizeChange, [&]( const Event* ) { ++parentSizeChanges; } );
	inner->setParent( outer );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 200.f, inner->getPixelsSize().getWidth() );
	// Both wait to lay themselves out, the outer one first.
	outer->setWidth( 300 );
	UIWidget::New()->setParent( inner );
	parentSizeChanges = 0;
	outer->getSize();
	EXPECT_EQ( 300.f, inner->getPixelsSize().getWidth() );
	EXPECT_TRUE( parentSizeChanges > 0 );
}

// A layout that takes its parent's size in its own pass tells its children, whichever comes first:
// that pass, run by reading its size, or a resize from outside, which then finds it done.
UTEST( UISceneDensity, OwnSizeOfAMatchParentLayoutReachesItsChildren ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	const auto check = [&]( UILayout* layout, const char* name ) {
		auto* host = UIWidget::New();
		host->setParent( scene->getRoot() );
		host->setSize( 200, 100 );
		layout->setParent( host );
		layout->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
		layout->enableReportSizeChangeToChildren();
		auto* child = UIWidget::New();
		child->setParent( layout );
		scene->update( Milliseconds( 16 ) );
		ASSERT_EQ_MSG( 200.f, layout->getPixelsSize().getWidth(), name );
		int changes = 0;
		Float reportedWidth = 0;
		child->on( Event::OnParentSizeChange, [&]( const Event* ) {
			++changes;
			reportedWidth = layout->getPixelsSize().getWidth();
		} );
		host->setSize( 300, 100 );
		layout->setLayoutDirty();
		EXPECT_EQ_MSG( 300.f, layout->getSize().getWidth(), name );
		EXPECT_EQ_MSG( 1, changes, name );
		EXPECT_EQ_MSG( 300.f, reportedWidth, name );
		layout->setSize( 300, 100 );
		scene->update( Milliseconds( 16 ) );
		EXPECT_EQ_MSG( 1, changes, name );
		host->close();
		scene->update( Milliseconds( 16 ) );
	};
	check( UIRelativeLayout::New(), "relative" );
	check( UILinearLayout::NewVertical(), "vertical" );
	check( UILinearLayout::NewHorizontal(), "horizontal" );
	check( UIFlowLayout::New(), "flow" );
	check( UIGridLayout::New(), "grid" );
	check( UISplitter::New(), "splitter" );
}

// A scroll view matching a parent that is not a layout sizes itself: its children are told too.
UTEST( UISceneDensity, OwnSizeOfAMatchParentScrollViewReachesItsChildren ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* host = UIWidget::New();
	host->setParent( scene->getRoot() );
	host->setSize( 200, 100 );
	auto* view = UIScrollView::New();
	view->setParent( host );
	view->setLayoutSizePolicy( SizePolicy::MatchParent, SizePolicy::MatchParent );
	host->setSize( 220, 100 );
	scene->update( Milliseconds( 16 ) );
	scene->update( Milliseconds( 16 ) );
	ASSERT_EQ( 220.f, view->getPixelsSize().getWidth() );
	int changes = 0;
	view->getContainer()->on( Event::OnParentSizeChange, [&]( const Event* ) { ++changes; } );
	host->setSize( 300, 100 );
	scene->update( Milliseconds( 16 ) );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( 300.f, view->getPixelsSize().getWidth() );
	EXPECT_EQ( 1, changes );
}

// A window grown to its minimum keeps the unit its size was given in.
UTEST( UISceneDensity, WindowGrownToItsMinimumKeepsItsUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 2.f );
	auto context = scene->makeCurrent();
	UIWindow::StyleConfig config;
	config.TitlebarAutoSize = false;
	config.TitlebarSize = Sizei( 0, 24 );
	config.BorderAutoSize = false;
	config.BorderSize = Sizei( 4, 4 );
	auto* window = UIWindow::NewOpt( UIWindow::SIMPLE_LAYOUT, config );
	window->setParent( scene->getRoot() );
	window->setMinWindowSize( 150, 50 );
	window->setSize( 300, 200 );
	window->setWidth( 10 );
	const Float width = window->getSize().getWidth();
	EXPECT_TRUE( width >= 150.f );
	scene->setPixelDensity( 1.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( width, window->getPixelsSize().getWidth() );
}

namespace {
class ResizableWindow : public UIWindow {
  public:
	using UIWindow::internalSize;
};
} // namespace

// Dragging a window's edge past its maximum, which leaves its size as it was, leaves its unit too.
UTEST( UISceneDensity, WindowDragPastItsMaximumKeepsItsUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* window = eeNew( ResizableWindow, () );
	window->setParent( scene->getRoot() );
	window->setSize( 300, 200 );
	const Float width = window->getSize().getWidth();
	window->setMaxWidthEq( String::fromFloat( width, "dp" ) );
	window->internalSize(
		Sizef( window->getPixelsSize().getWidth() + 50, window->getPixelsSize().getHeight() ) );
	EXPECT_EQ( width, window->getPixelsSize().getWidth() );
	scene->setPixelDensity( 2.f );
	scene->update( Milliseconds( 16 ) );
	EXPECT_EQ( width * 2.f, window->getPixelsSize().getWidth() );
}

// An image that sizes its height from its width leaves the width in the unit it was given.
UTEST( UISceneDensity, ImageSizingItsHeightKeepsItsWidthUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	Image bitmap( 200, 100, 4, Color::Red );
	auto texture = TextureFactory::instance()->loadFromPixels(
		bitmap.getPixelsPtr(), bitmap.getWidth(), bitmap.getHeight(), bitmap.getChannels() );
	ASSERT_TRUE( texture != nullptr );
	auto context = scene->makeCurrent();
	auto* image = UIHTMLImage::New();
	image->setParent( scene->getRoot() );
	image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::WrapContent );
	image->setDrawable( texture );
	image->setWidth( 150 );
	EXPECT_EQ( 150.f, image->getPixelsSize().getWidth() );
	EXPECT_EQ( 75.f, image->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 300.f, image->getPixelsSize().getWidth() );
}

// Resizing one axis in pixels leaves the dp of the other, also one kept in pixels.
UTEST( UISceneDensity, PixelResizeKeepsTheOtherAxisDp ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* widget = UIWidget::New();
	widget->setPixelsSize( 100, 41 );
	scene->setPixelDensity( 2.f );
	const Float height = widget->getSize().getHeight();
	widget->setPixelsWidth( 120 );
	EXPECT_EQ( height, widget->getSize().getHeight() );
	EXPECT_EQ( 41.f, widget->getPixelsSize().getHeight() );
}

// An action resizing one axis of a widget leaves the other axis in its unit.
UTEST( UISceneDensity, ResizeActionKeepsTheOtherAxisUnit ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* width = UIWidget::New();
	auto* height = UIWidget::New();
	width->setPixelsSize( 100, 40 );
	height->setPixelsSize( 100, 40 );
	// Started at once, at their start value.
	width->runAction( Actions::ResizeWidth::New( 80, 80, Seconds( 1 ) ) );
	height->runAction( Actions::ResizeHeight::New( 30, 30, Seconds( 1 ) ) );
	EXPECT_EQ( 80.f, width->getPixelsSize().getWidth() );
	EXPECT_EQ( 30.f, height->getPixelsSize().getHeight() );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 40.f, width->getPixelsSize().getHeight() );
	EXPECT_EQ( 100.f, height->getPixelsSize().getWidth() );
}

// The resize of one axis is that call only: a size set from its size-change event, in dp, puts
// both axes in dp.
UTEST( UISceneDensity, SizeSetFromAOneAxisResizeEventSetsBothAxes ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* widget = eeNew( PixelSetterWidget, () );
	widget->setPixelsSize( 100, 40 );
	bool reentered = false;
	widget->on( Event::OnSizeChange, [&]( const Event* ) {
		if ( reentered )
			return;
		reentered = true;
		widget->setSize( widget->getSize() );
	} );
	widget->setPixelsWidth( 120 );
	EXPECT_TRUE( reentered );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 240.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 80.f, widget->getPixelsSize().getHeight() );
}

// A minimum that grows both axes of a size with one axis in pixels changes the size once, each
// axis keeping its unit.
UTEST( UISceneDensity, MinimumGrowsAMixedUnitSizeOnce ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* widget = eeNew( PixelSetterWidget, () );
	widget->setSize( 100, 40 );
	widget->setPixelsWidth( 100 );
	widget->sizeChanges = 0;
	widget->setMinSize( Sizef( 150, 60 ) );
	EXPECT_EQ( 1, widget->sizeChanges );
	EXPECT_EQ( 150.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 60.f, widget->getPixelsSize().getHeight() );
	widget->setMinSize( Sizef( 0, 0 ) );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( 150.f, widget->getPixelsSize().getWidth() );
	EXPECT_EQ( 120.f, widget->getPixelsSize().getHeight() );
}

UTEST( UISceneDensity, WindowViewportMinimumResolvesBeforeDensitySizeEnforcement ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	scene->setStyleSheet( "" );
	auto context = scene->makeCurrent();
	auto* window = UISettingsPanel::NewWindow( "Settings" );
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		for ( int i = 0; i < 4; ++i )
			scene->update( Milliseconds( 16 ) );
		EXPECT_LE( window->getPixelsSize().x, scene->getPixelsSize().x );
		EXPECT_LE( window->getPixelsSize().y, scene->getPixelsSize().y );
		EXPECT_LE( window->getMinWindowSize().x * density, scene->getPixelsSize().x * 0.9f + 1.f );
	}
}

UTEST( UISceneDensity, SettingsWindowFitsAndRecentersWhenViewportOrDisplayChanges ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.25f );
	scene->setViewportPixelsSize( { 1200.f, 1000.f } );
	auto context = scene->makeCurrent();
	auto* settings = UISettingsPanel::NewWindow( "Settings" );
	settings->show();
	const auto checkFit = [&] {
		scene->update( Time::Zero );
		const auto viewport = scene->getViewportPixelsSize();
		const auto size = settings->getPixelsSize();
		const auto position = settings->getPixelsPosition();
		EXPECT_LE( size.x, viewport.x );
		EXPECT_LE( size.y, viewport.y );
		EXPECT_NEAR( position.x, ( viewport.x - size.x ) / 2.f, 1.f );
		EXPECT_NEAR( position.y, ( viewport.y - size.y ) / 2.f, 1.f );
	};

	settings->setPixelsPosition( 190.f, 100.f );
	scene->setViewportPixelsSize( { 740.f, 480.f } );
	checkFit();
	const auto fittedSize = settings->getPixelsSize();

	settings->setPixelsPosition( 1.f, 2.f );
	scene->update( Time::Zero );
	EXPECT_TRUE( settings->getPixelsPosition() == Vector2f( 1.f, 2.f ) );
	fixture.app.getWindow()->setPixelDensityOverride( 1.5f );
	checkFit();
	EXPECT_EQ( scene->getPixelDensity(), 1.25f );
	EXPECT_TRUE( settings->getPixelsSize() == fittedSize );

	scene->setPixelDensity( 2.5f );
	checkFit();
	scene->setViewportPixelsSize( { 540.f, 360.f } );
	checkFit();
}

UTEST( UISceneDensity, CheckAndRadioIndicatorsKeepTheirLabelGap ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 2.f );
	auto context = scene->makeCurrent();
	auto* box = UICheckBox::New();
	auto* radio = UIRadioButton::New();
	for ( auto* control : { static_cast<UITextView*>( box ), static_cast<UITextView*>( radio ) } ) {
		control->setParent( scene->getRoot() );
		control->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
		control->setText( "Disable Welcome Screen" );
	}
	const auto gap = []( const UITextView* label, const UIWidget* indicator ) {
		return label->getRealAlignOffset().x + label->getPixelsPadding().Left -
			   indicator->getPixelsPosition().x - indicator->getPixelsSize().x;
	};

	for ( const Float density : { 2.f, 1.f, 1.25f, 2.f } ) {
		scene->setPixelDensity( density );
		scene->update( Time::Zero );
		EXPECT_NEAR( gap( box, box->getInactiveButton() ), box->getTextSeparation() * density,
					 0.01f );
		EXPECT_NEAR( gap( radio, radio->getInactiveButton() ), radio->getTextSeparation() * density,
					 0.01f );
	}
}

UTEST( UISceneDensity, SettingsControlsStayReachableWhenLogicalViewportNarrows ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* panel = UISettingsPanel::New( scene->getRoot() );
	panel->setPixelsSize( scene->getPixelsSize() );
	panel->addCategory( "appearance.fonts", "Appearance", "Fonts & Scale" );
	Float value = 1.f;
	panel->addFloat(
		{ "scale", "appearance.fonts", "UI Scale Factor",
		  "Scale the complete user interface without restarting the application." },
		1, 6, 0.1, [&] { return value; }, [&]( double scale ) { value = scale; } );
	panel->build();
	panel->setFilter( "scale" );
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		for ( int i = 0; i < 8; ++i )
			scene->update( Milliseconds( 16 ) );
		auto* row = panel->find<UIWidget>( "setting_scale" );
		ASSERT_TRUE( row != nullptr );
		auto* control = row->find<UIWidget>( "setting_control_widget" );
		ASSERT_TRUE( control != nullptr );
		EXPECT_TRUE( control->hasVisibility() );
		EXPECT_LE( control->getWorldBounds().Bottom, scene->getPixelsSize().y );
		EXPECT_GT( row->find<UIWidget>( "setting_name" )->getPixelsSize().x, 0.f );
	}
}

UTEST( UISceneDensity, SettingsScaleFactorTracksEffectiveWindowDensity ) {
	DensityApplication fixture;
	auto context = fixture.app.getUI()->makeCurrent();
	auto* scene = fixture.app.getUI();
	auto* window = fixture.app.getWindow();
	window->setPixelDensityOverride( 1.25f );
	Float setting = 0.f;
	auto mode = PixelDensityMode::DisplayScale;
	int saves = 0;
	auto* panel = UISettingsPanel::New( scene->getRoot() );
	panel->setPixelsSize( scene->getPixelsSize() );
	panel->addCategory( "appearance.fonts", "Appearance", "Fonts & Scale" );
	panel->addUIScaleSettings( "appearance.fonts", window, setting, mode, [&] { ++saves; } );
	panel->build();
	panel->setFilter( "UI Scale Factor" );
	scene->update( Time::Zero );
	auto* row = panel->find<UIWidget>( "setting_uiScaleFactor" );
	ASSERT_TRUE( row != nullptr );
	auto* factor = row->find<UISpinBox>( "setting_control_widget" );
	ASSERT_TRUE( factor != nullptr );
	EXPECT_EQ( factor->getValue(), 1.25 );

	window->setPixelDensityOverride( 2.f );
	scene->update( Time::Zero );
	EXPECT_EQ( factor->getValue(), 2.0 );
	EXPECT_EQ( setting, 0.f );
	EXPECT_EQ( saves, 0 );
	factor->setValue( 1.5 );
	scene->update( Time::Zero );
	EXPECT_EQ( factor->getValue(), 1.5 );
	EXPECT_EQ( setting, 1.5f );
	EXPECT_EQ( saves, 1 );
}

UTEST( UISceneDensity, RuntimeVisibilitySurvivesWhileChangedMediaStateApplies ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "#density-media-state { --show:true; visible:var(--show); } "
						  "#density-variable-state { --show:true; visible:var(--show); } "
						  "@media (pixel-density:2) { #density-media-state { --show:false; } }" );
	auto* shown = scene->loadLayoutFromString(
		"<vbox id='density-runtime-shown' visible='false' enabled='false' />" );
	auto* hidden = scene->loadLayoutFromString(
		"<vbox id='density-runtime-hidden' visible='true' enabled='true' />" );
	auto* media = scene->loadLayoutFromString( "<vbox id='density-media-state' />" );
	auto* var = scene->loadLayoutFromString( "<vbox id='density-variable-state' />" );
	scene->update( Time::Zero );
	shown->setVisible( true );
	shown->setEnabled( true );
	hidden->setVisible( false );
	hidden->setEnabled( false );
	var->setVisible( false );
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_TRUE( shown->isVisible() );
		EXPECT_TRUE( shown->isEnabled() );
		EXPECT_FALSE( hidden->isVisible() );
		EXPECT_FALSE( hidden->isEnabled() );
		EXPECT_FALSE( var->isVisible() );
		EXPECT_EQ( media->isVisible(), density != 2.f );
	}
}

UTEST( UISceneDensity, UnchangedKeyframeAnimationKeepsItsAction ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	auto* widget = UIWidget::New();
	widget->setId( "density-animation" );
	widget->setParent( scene->getRoot() );
	scene->setStyleSheet( R"css(
@keyframes density-fade { from { opacity: 0.2; } to { opacity: 1; } }
#density-animation { animation: density-fade 10s linear infinite; }
)css" );
	scene->update( Milliseconds( 500 ) );
	const auto actions = widget->getActions();
	ASSERT_FALSE( actions.empty() );
	scene->setPixelDensity( 1.25f );
	const auto after = widget->getActions();
	ASSERT_EQ( actions.size(), after.size() );
	for ( size_t i = 0; i < actions.size(); ++i )
		EXPECT_EQ( actions[i], after[i] );
}

UTEST( UISceneDensity, SharedMediaQueriesMatchEachSceneIndependently ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	StyleSheetParser parser;
	ASSERT_TRUE( parser.loadFromString( std::string_view{ R"css(
#media-density { background-color: #ff0000; }
@media (pixel-density: 1.25) and (resolution: 1.25dppx) {
  #media-density { background-color: #00ff00; }
}
@media (min-width: 700dp) { #media-density { width: 80dp; } }
)css" } ) );
	auto* child = UISceneNode::New( fixture.app.getWindow() );
	child->setParent( scene->getRoot() );
	child->setPixelDensity( 1.25f );
	UIWidget* hostWidget;
	UIWidget* childWidget;
	{
		auto context = scene->makeCurrent();
		hostWidget = UIWidget::New();
		hostWidget->setId( "media-density" );
		hostWidget->setParent( scene->getRoot() );
	}
	{
		auto context = child->makeCurrent();
		childWidget = UIWidget::New();
		childWidget->setId( "media-density" );
		childWidget->setParent( child->getRoot() );
	}
	scene->setStyleSheet( parser.getStyleSheet() );
	child->setStyleSheet( parser.getStyleSheet() );
	scene->update( Time::Zero );
	child->update( Time::Zero );
	EXPECT_TRUE( hostWidget->getBackgroundColor() == Color::Red );
	EXPECT_TRUE( childWidget->getBackgroundColor() == Color( "#00ff00" ) );
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_TRUE( hostWidget->getBackgroundColor() ==
					 ( density == 1.25f ? Color( "#00ff00" ) : Color::Red ) );
		EXPECT_TRUE( childWidget->getBackgroundColor() == Color( "#00ff00" ) );
		child->reloadStyle( true, true, true );
		EXPECT_TRUE( hostWidget->getBackgroundColor() ==
					 ( density == 1.25f ? Color( "#00ff00" ) : Color::Red ) );
	}
}

UTEST( UISceneDensity, StylesheetQueriesExposeTheirOwnActiveRules ) {
	StyleSheetParser parser;
	ASSERT_TRUE( parser.loadFromString( std::string_view{ R"css(
:root { --scale-marker: standard; }
@media (pixel-density: 2) { :root { --scale-marker: high; } }
)css" } ) );
	StyleSheet standard;
	standard = parser.getStyleSheet();
	StyleSheet high;
	high = parser.getStyleSheet();
	MediaFeatures features{};
	features.type = media_type_screen;
	features.pixelDensity = 1.f;
	standard.updateMediaLists( features );
	features.pixelDensity = 2.f;
	EXPECT_TRUE( high.updateMediaLists( features ) );
	auto rule = high.getStyleFromSelector( ":root", true );
	ASSERT_TRUE( rule && rule->getMediaQueryList() );
	EXPECT_TRUE( high.isMediaValid( rule->getMediaQueryList() ) );
	EXPECT_FALSE( standard.isMediaValid( rule->getMediaQueryList() ) );
	EXPECT_TRUE( standard.getStyleFromSelector( ":root", true ).get() != rule.get() );
}

UTEST( UISceneDensity, MediaLengthsResolveFromFeaturesWithoutAmbientWindow ) {
	MediaFeatures features{};
	features.type = media_type_screen;
	features.width = 600;
	features.height = 400;
	features.pixelDensity = 1.25f;
	features.resolution = 120;
	auto unrelatedDensity = PixelDensity::makeCurrent( 3.f );
	for ( const auto* source :
		  { "(min-width:600dp)", "(min-width:600px)", "(min-width:6.25in)", "(resolution:120dpi)",
			"(resolution:1.25dppx)", "(pixel-density:1.25)" } ) {
		auto query = MediaQuery::parse( source );
		ASSERT_TRUE( query != nullptr );
		EXPECT_TRUE( query->check( features ) );
	}
	auto excluded = MediaQuery::parse( "(max-width:599dp)" );
	ASSERT_TRUE( excluded != nullptr );
	EXPECT_FALSE( excluded->check( features ) );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 3.f );
}

UTEST( UISceneDensity, MediaResolutionPreservesFractionalDpi ) {
	MediaFeatures features{};
	features.type = media_type_screen;
	features.pixelDensity = 1.61f;
	features.resolution = features.pixelDensity * 96.f;
	for ( const auto* source : { "(resolution:1.61dppx)", "(min-resolution:154.5dpi)",
								 "(max-resolution:1.6125dppx)" } ) {
		auto query = MediaQuery::parse( source );
		ASSERT_TRUE( query );
		EXPECT_TRUE( query->check( features ) );
	}
	for ( const auto* source : { "(resolution:154dpi)", "(max-resolution:154.5dpi)",
								 "(min-resolution:1.6125dppx)", "(min-pixel-density:1.6125)" } ) {
		auto query = MediaQuery::parse( source );
		ASSERT_TRUE( query );
		EXPECT_FALSE( query->check( features ) );
	}
}

UTEST( UISceneDensity, MediaResolutionMatchesEquivalentDpiAndDppx ) {
	// 1.3 * 96 and the literal 124.8 round to adjacent floats.
	MediaFeatures features{};
	features.type = media_type_screen;
	features.pixelDensity = 1.3f;
	features.resolution = features.pixelDensity * 96.f;
	for ( const auto* source : { "(resolution:1.3dppx)", "(resolution:124.8dpi)",
								 "(min-resolution:124.8dpi)", "(max-resolution:124.8dpi)" } ) {
		auto query = MediaQuery::parse( source );
		ASSERT_TRUE( query );
		EXPECT_TRUE( query->check( features ) );
	}
}

UTEST( UISceneDensity, ProgrammaticBackgroundGeometryFollowsDensity ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* widget = UIWidget::New();
	widget->setParent( scene->getRoot() );
	widget->setPixelsSize( 100, 100 );
	widget->setBackgroundDrawable(
		TextureDrawable::New( TextureFactory::instance()->createEmptyTexture( 8, 8 ) ) );
	widget->setBackgroundSize( "16dp 20dp" );
	widget->setBackgroundPositionX( "5dp" );
	widget->setBackgroundPositionY( "6dp" );
	auto* layer = widget->setBackgroundFillEnabled( true )->getLayer( 0 );
	layer->setSize( widget->getPixelsSize() );
	EXPECT_TRUE( layer->getDrawableSize() == Sizef( 16, 20 ) );
	EXPECT_TRUE( layer->getOffset() == Vector2f( 5, 6 ) );
	scene->setPixelDensity( 2.f );
	EXPECT_TRUE( widget->getPixelsSize() == Sizef( 100, 100 ) );
	EXPECT_TRUE( layer->getDrawableSize() == Sizef( 32, 40 ) );
	EXPECT_TRUE( layer->getOffset() == Vector2f( 10, 12 ) );
}

UTEST( UISceneDensity, HtmlPixelsFollowTheirLogicalFontContract ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	auto* root = scene->loadLayoutFromString(
		HTMLFormatter::HTMLtoXML( "<html><body><span id='html-density-font' "
								  "style='font-size:14px'>text</span></body></html>" ) );
	ASSERT_TRUE( root != nullptr );
	auto* text = root->querySelector( "#html-density-font" )->asType<UIRichText>();
	ASSERT_TRUE( text != nullptr );
	for ( Float density : { 1.f, 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( text->getFontSize(), static_cast<Uint32>( 14.f * density ) );
	}
}

UTEST( UISceneDensity, CustomRestoreRunsAfterLayoutAtNewDensity ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	scene->setStyleSheet( R"css(
		#density-spacer { layout-width: 40dp; layout-height: 16dp; }
		@media (pixel-density: 2) { #density-spacer { layout-width: 80dp; } }
	)css" );
	auto context = scene->makeCurrent();
	auto* layout = scene->loadLayoutFromString( R"xml(
		<hbox layout_width="300dp" layout_height="40dp">
			<widget id="density-spacer" />
		</hbox>
	)xml" );
	ASSERT_TRUE( layout != nullptr );
	auto* probe = eeNew( DensityReflowProbe, () );
	probe->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	probe->setSize( 40, 16 );
	probe->setParent( layout );
	scene->update( Time::Zero );
	ASSERT_EQ( probe->getPixelsPosition().x, 40.f );
	int captures = 0;
	int restores = 0;
	probe->capture = [&]( UIDensityReflow& reflow ) {
		++captures;
		EXPECT_EQ( PixelDensity::getPixelDensity(), 1.f );
		EXPECT_EQ( reflow.getOldDensity(), 1.f );
		EXPECT_EQ( reflow.getNewDensity(), 2.f );
		EXPECT_EQ( probe->getPixelsPosition().x, 40.f );
		reflow.restoreAfterLayout( [&] {
			EXPECT_EQ( restores++, 0 );
			EXPECT_EQ( PixelDensity::getPixelDensity(), 2.f );
			EXPECT_EQ( probe->getPixelsPosition().x, 160.f );
		} );
		reflow.restoreAfterLayout( [&]( const UIDensityReflow& restore ) {
			EXPECT_EQ( restores++, 1 );
			EXPECT_TRUE( restore.isWidgetCurrent() );
			EXPECT_EQ( restore.getNewDensity(), 2.f );
		} );
	};
	auto ambientDensity = PixelDensity::makeCurrent( 3.f );
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( PixelDensity::getPixelDensity(), 3.f );
	EXPECT_EQ( captures, 1 );
	EXPECT_EQ( restores, 2 );
}

UTEST( UISceneDensity, CustomRestoreCancelsForDeletedReparentedAndClosingWidgets ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* destination = UISceneNode::New( fixture.app.getWindow() );
	destination->setParent( scene->getRoot() );
	destination->setPixelDensity( 1.f );
	auto* first = eeNew( DensityReflowProbe, () );
	first->setParent( scene->getRoot() );
	auto* removed = eeNew( DensityReflowProbe, () );
	removed->setParent( scene->getRoot() );
	auto* moved = eeNew( DensityReflowProbe, () );
	moved->setParent( scene->getRoot() );
	int captures = 0;
	int staleRestores = 0;
	const auto capture = [&]( UIDensityReflow& reflow ) {
		++captures;
		reflow.restoreAfterLayout( [&] { ++staleRestores; } );
	};
	removed->capture = capture;
	moved->capture = capture;
	first->capture = [&]( UIDensityReflow& reflow ) {
		reflow.restoreAfterLayout( [&]( const UIDensityReflow& restore ) {
			eeSAFE_DELETE( removed );
			moved->setParent( destination->getRoot() );
			first->close();
			EXPECT_FALSE( restore.isWidgetCurrent() );
		} );
		capture( reflow );
	};
	scene->setPixelDensity( 2.f );
	EXPECT_EQ( captures, 3 );
	EXPECT_EQ( staleRestores, 0 );
	EXPECT_TRUE( removed == nullptr );
	EXPECT_EQ( moved->getUISceneNode(), destination );
}

UTEST( UISceneDensity, ScrollPositionAndWrappedEditorAnchorSurviveReflow ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	UIScrollView* scroll;
	DensityEditor* editor;
	{
		auto context = scene->makeCurrent();
		scroll = UIScrollView::New();
		scroll->setParent( scene->getRoot() );
		scroll->setSize( 200, 160 );
		auto* content = UIWidget::New();
		content->setParent( scroll );
		content->setSize( 400, 2000 );
		editor = eeNew( DensityEditor, () );
		editor->setParent( scene->getRoot() );
		editor->setSize( 300, 180 );
		editor->setLineWrapMode( LineWrapMode::Word );
		String lines;
		for ( int i = 0; i < 200; ++i )
			lines +=
				"A sufficiently long document line with wrapping content and a stable anchor.\n";
		editor->getDocument().textInput( lines );
		scene->update( Time::Zero );
		scroll->getVerticalScrollBar()->setValue( 0.65f );
		editor->setScroll( { 0.f, editor->getLineHeight() * 100.25f }, false );
	}
	const auto anchor =
		editor->getDocumentView().getVisibleIndexPosition( Doc::VisibleIndex( 100 ) );
	for ( Float density : { 1.f, 2.f, 1.25f } ) {
		scene->setPixelDensity( density );
		EXPECT_NEAR( scroll->getVerticalScrollBar()->getValue(), 0.65f, 0.001f );
		const auto topIndex = static_cast<Doc::VisibleIndex>(
			static_cast<Int64>( std::floor( editor->getScroll().y / editor->getLineHeight() ) ) );
		const auto top = editor->getDocumentView().getVisibleIndexPosition( topIndex );
		EXPECT_EQ( top.line(), anchor.line() );
		ASSERT_GT( editor->getMaxScroll().y, 0.f );
		EXPECT_NEAR( editor->verticalThumb(), editor->getScroll().y / editor->getMaxScroll().y,
					 0.001f );
	}
}

UTEST( UISceneDensity, WrappedEditorKeepsScrollAnchorWhenViewportResizes ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	scene->setPixelDensity( 1.25f );
	auto context = scene->makeCurrent();
	auto* editor = eeNew( DensityEditor, () );
	editor->setParent( scene->getRoot() );
	editor->setPixelsSize( 300, 180 );
	editor->setLineWrapMode( LineWrapMode::Word );
	String lines;
	for ( int i = 0; i < 200; ++i )
		lines += "A sufficiently long document line with wrapping content and a stable anchor.\n";
	editor->getDocument().textInput( lines );
	scene->update( Time::Zero );

	const auto& view = editor->getDocumentView();
	const TextPosition anchor( 50, 0 );
	const auto lineHeight = editor->getLineHeight();
	const auto anchorOffset = [&] {
		return view.getLineYOffset( view.getVisibleLineRange( anchor ).visibleIndex, lineHeight );
	};
	const auto narrowOffset = anchorOffset();
	editor->setScroll( { 0.f, static_cast<Float>( narrowOffset ) }, false );
	editor->setPixelsSize( 700, 380 );
	scene->update( Time::Zero );
	ASSERT_LT( anchorOffset(), narrowOffset );
	EXPECT_NEAR( editor->getScroll().y, anchorOffset(), 1.f );
	EXPECT_NEAR( editor->verticalThumb(), editor->getScroll().y / editor->getMaxScroll().y,
				 0.001f );

	editor->setPixelsSize( 300, 180 );
	scene->update( Time::Zero );
	EXPECT_NEAR( editor->getScroll().y, narrowOffset, 1.f );
}

UTEST( UISceneDensity, HiddenWrappedEditorWithoutLayoutHasNoScrollAnchor ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	auto context = scene->makeCurrent();
	auto* editor = UICodeEditor::New();
	editor->setParent( scene->getRoot() );
	editor->setPixelsSize( 0, 0 );
	editor->setVisible( false );
	editor->setLineWrapMode( LineWrapMode::Word );
	ASSERT_GT( editor->getLineHeight(), 0.f );
	ASSERT_EQ( editor->getDocumentView().getVisibleLinesCount(), size_t{ 0 } );
	for ( Float density : { 1.5f, 1.f, 2.f } ) {
		scene->setPixelDensity( density );
		EXPECT_TRUE( std::isfinite( editor->getScroll().y ) );
	}
	// The editor can still construct its wrapped view when it becomes visible.
	editor->setSize( 300, 180 );
	editor->setVisible( true );
	editor->getDocument().textInput( "An editor opened after a density change.\n" );
	scene->update( Time::Zero );
	ASSERT_GT( editor->getDocumentView().getVisibleLinesCount(), size_t{ 0 } );
	scene->setPixelDensity( 1.25f );
	EXPECT_GT( editor->getDocumentView().getVisibleLinesCount(), size_t{ 0 } );
}

UTEST( PerWindowDensity, WindowChangesReachInheritingScenesBeforeUpdate ) {
	DensityApplication fixture;
	auto* window = fixture.app.getWindow();
	auto* scene = fixture.app.getUI();
	const Float fallback = PixelDensity::getPixelDensity();
	auto* probe = eeNew( PixelSetterWidget, () );
	probe->setParent( scene->getRoot() );
	const Uint32 version = window->getDisplayMetricsVersion();
	window->setPixelDensityOverride( 1.25f );
	EXPECT_GT( window->getDisplayMetricsVersion(), version );
	InputEvent displayChange{};
	displayChange.Type = InputEvent::Window;
	displayChange.WinID = window->getWindowID();
	displayChange.window.type = InputEvent::WindowDisplayChanged;
	for ( int i = 0; i < 3; ++i )
		window->getInput()->pushEvent( displayChange );
	Engine::instance()->updateInput();
	scene->update( Time::Zero );
	EXPECT_EQ( probe->densityChanges, 1 );
	EXPECT_EQ( scene->getPixelDensity(), 1.25f );
	scene->update( Time::Zero );
	EXPECT_EQ( probe->densityChanges, 1 );
	EXPECT_EQ( PixelDensity::getPixelDensity(), fallback );
	const Uint32 stableVersion = window->getDisplayMetricsVersion();
	EXPECT_FALSE( window->refreshPixelDensity() );
	EXPECT_EQ( window->getDisplayMetricsVersion(), stableVersion );
	scene->setPixelDensity( 1.75f );
	window->setPixelDensityOverride( 2.f );
	scene->update( Time::Zero );
	EXPECT_EQ( scene->getPixelDensity(), 1.75f );
	scene->clearPixelDensityOverride();
	EXPECT_EQ( scene->getPixelDensity(), 2.f );
	EXPECT_EQ( PixelDensity::getPixelDensity(), fallback );
}

UTEST( PerWindowDensity, DisplayDPIUpdatesWithoutChangingMediaResolution ) {
	DensityApplication fixture;
	auto* window = fixture.app.getWindow();
	auto* host = fixture.app.getUI();
	host->setPixelDensity( 1.25f );
	auto* hostProbe = eeNew( DensityReflowProbe, () );
	int reflows = 0;
	const auto countReflow = [&]( UIDensityReflow& ) { ++reflows; };
	hostProbe->capture = countReflow;
	auto* child = eeNew( DensityScene, ( window ) );
	child->setParent( host->getRoot() );
	host->update( Time::Zero );
	auto context = child->makeCurrent();
	auto* childProbe = eeNew( DensityReflowProbe, () );
	childProbe->capture = countReflow;
	childProbe->setId( "dpi-probe" );
	const Float displayDPI = child->getDPI();
	ASSERT_GT( displayDPI, 1.f );
	child->setTestDPI( 1.f );
	child->setStyleSheet( "#dpi-probe { background-color: #ff0000; } "
						  "@media (resolution:1.25dppx) { "
						  "#dpi-probe { background-color: #00ff00; } }" );
	EXPECT_TRUE( childProbe->getBackgroundColor() == Color( "#00ff00" ) );

	const auto version = window->getDisplayMetricsVersion();
	window->setPixelDensityOverride( 1.5f );
	EXPECT_GT( window->getDisplayMetricsVersion(), version );
	host->update( Time::Zero );
	EXPECT_EQ( host->getPixelDensity(), 1.25f );
	EXPECT_EQ( child->getPixelDensity(), 1.25f );
	EXPECT_EQ( reflows, 0 );
	EXPECT_EQ( child->getDPI(), displayDPI );
	EXPECT_TRUE( childProbe->getBackgroundColor() == Color( "#00ff00" ) );
}

UTEST( UISceneDensity, DefaultMetricsScaleAndExplicitPixelMetricsStayFixed ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	UITreeView* defaults;
	UITreeView* custom;
	UITabWidget* tabs;
	UICodeEditor* editor;
	{
		auto context = scene->makeCurrent();
		defaults = UITreeView::New();
		defaults->setParent( scene->getRoot() );
		custom = UITreeView::New();
		custom->setParent( scene->getRoot() );
		custom->setIndentWidth( 13.f );
		custom->setExpanderIconSize( 15 );
		custom->setIconSize( 19 );
		custom->setSortIconSize( 23 );
		custom->setDragBorderDistance( 7.f );
		tabs = UITabWidget::New();
		tabs->setParent( scene->getRoot() );
		editor = UICodeEditor::New();
		editor->setParent( scene->getRoot() );
		editor->setLineNumberPadding( 7.f, 9.f );
	}
	for ( Float density : { 1.f, 2.f, 1.25f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( defaults->getIndentWidth(), 6.f * density );
		EXPECT_EQ( defaults->getExpanderIconSize(), static_cast<size_t>( 12.f * density ) );
		EXPECT_EQ( defaults->getIconSize(), static_cast<size_t>( 12.f * density ) );
		EXPECT_EQ( defaults->getSortIconSize(), static_cast<size_t>( 20.f * density ) );
		EXPECT_EQ( defaults->getDragBorderDistance(), 8.f * density );
		EXPECT_EQ( custom->getIndentWidth(), 13.f );
		EXPECT_EQ( custom->getExpanderIconSize(), size_t{ 15 } );
		EXPECT_EQ( custom->getIconSize(), size_t{ 19 } );
		EXPECT_EQ( custom->getSortIconSize(), size_t{ 23 } );
		EXPECT_EQ( custom->getDragBorderDistance(), 7.f );
		EXPECT_EQ( tabs->getTabVerticalDragResistance(), 64.f * density );
		EXPECT_EQ( editor->getLineNumberPaddingLeft(), 7.f * density );
		EXPECT_EQ( editor->getLineNumberPaddingRight(), 9.f * density );
	}
}

// Rounded units are whole device pixels, so a declaration in one of them means a different dp
// length at each density, though its text stays the same.
UTEST( UISceneDensity, RoundedUnitsFollowTheDensity ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	scene->setStyleSheet( "#rounded { width: 15dprd; height: 7dpru; padding-left: 5dpr; }" );
	UIWidget* widget = nullptr;
	{
		auto context = scene->makeCurrent();
		widget = UIWidget::New();
		widget->setId( "rounded" );
		widget->setParent( scene->getRoot() );
	}
	scene->setPixelDensity( 1.f );
	for ( Float density : { 1.25f, 1.5f, 1.f, 1.75f } ) {
		scene->setPixelDensity( density );
		EXPECT_NEAR( widget->getPixelsSize().getWidth(), Math::roundDown( 15.f * density ),
					 0.001f );
		EXPECT_NEAR( widget->getPixelsSize().getHeight(), Math::roundUp( 7.f * density ), 0.001f );
		EXPECT_EQ( widget->getPixelsPadding().Left, std::round( 5.f * density ) );
	}
}

// Markup sizes in device pixels follow the density the same way: px stays, rounded dp re-rounds.
UTEST( UISceneDensity, MarkupDevicePixelSizesFollowTheDensity ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	scene->setStyleSheet( "" );
	UIWidget* widget = nullptr;
	{
		auto context = scene->makeCurrent();
		widget =
			scene
				->loadLayoutFromString(
					R"xml(<Widget id="marked" layout_width="15px" layout_height="15dprd" />)xml" )
				->asType<UIWidget>();
	}
	ASSERT_TRUE( widget != nullptr );
	for ( Float density : { 1.25f, 1.5f, 1.f, 1.75f } ) {
		scene->setPixelDensity( density );
		EXPECT_NEAR( widget->getPixelsSize().getWidth(), 15.f, 0.001f );
		EXPECT_NEAR( widget->getPixelsSize().getHeight(), Math::roundDown( 15.f * density ),
					 0.001f );
	}
}

// A part's margin in px moves it by the pixel it gives, also where two px margins round to the
// same dp: the owner places the part again.
UTEST( UISceneDensity, PartMarginInPixelsMovesThePart ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.5f );
	const auto sheet = []( int margin ) {
		return String::format( "ComboBox::button { margin-right: %dpx; width: 15px; }", margin );
	};
	scene->setStyleSheet( sheet( 8 ) );
	UIComboBox* combo = nullptr;
	{
		auto context = scene->makeCurrent();
		combo = scene->loadLayoutFromString( R"xml(<ComboBox lw="150dp" lh="24dp" />)xml" )
					->asType<UIComboBox>();
	}
	ASSERT_TRUE( combo != nullptr );
	scene->update( Milliseconds( 16 ) );
	const Float x8 = combo->getButton()->getPixelsPosition().x;
	// Only the part's margin changes.
	{
		auto context = scene->makeCurrent();
		combo->getButton()->setStyleSheetInlineProperty( "margin-right", "9px" );
	}
	scene->update( Milliseconds( 16 ) );
	EXPECT_NEAR( x8 - 1.f, combo->getButton()->getPixelsPosition().x, 0.001f );
}

UTEST( UISceneDensity, HooksCanCreateControlsAndDeletePendingPeers ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	auto* parent = eeNew( DensityCreationWidget, () );
	parent->setParent( scene->getRoot() );
	parent->victim = UIWidget::New();
	parent->victim->setParent( scene->getRoot() );
	scene->setPixelDensity( 1.f );
	ASSERT_TRUE( parent->created != nullptr );
	EXPECT_TRUE( parent->victim == nullptr );
	ASSERT_TRUE( parent->createdWindow != nullptr );
	EXPECT_GT( parent->createdWindow->getPixelsSize().y, 0.f );
	EXPECT_LT( parent->createdWindow->getPixelsSize().y, scene->getPixelsSize().y );
	EXPECT_EQ( parent->created->getFontSize(),
			   static_cast<Uint32>( scene->getUIThemeManager()->getDefaultFontSize() ) );
	scene->setPixelDensity( 1.25f );
	EXPECT_EQ( parent->created->getFontSize(),
			   static_cast<Uint32>( scene->getUIThemeManager()->getDefaultFontSize() ) );
}

UTEST( UISceneDensity, ImageDestinationCacheFollowsLogicalBounds ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	Image bitmap( 16, 12, 4, Color::Red );
	auto texture = TextureFactory::instance()->loadFromPixels(
		bitmap.getPixelsPtr(), bitmap.getWidth(), bitmap.getHeight(), bitmap.getChannels() );
	ASSERT_TRUE( texture != nullptr );
	DensityImage* image;
	{
		auto context = scene->makeCurrent();
		image = eeNew( DensityImage, () );
		image->setParent( scene->getRoot() );
		image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		image->setSize( 80, 40 );
		image->setScaleType( UIScaleType::Expand );
		image->setDrawable( texture );
	}
	for ( Float density : { 1.f, 2.f, 1.25f } ) {
		scene->setPixelDensity( density );
		EXPECT_TRUE( image->destinationSize() == Sizef( 80.f * density, 40.f * density ) );
	}
}

UTEST( UISceneDensity, LogicalCustomOriginsFollowDensity ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* wrapper = Node::New();
	wrapper->setParent( scene->getRoot() );
	auto* widget = UIWidget::New();
	widget->setParent( wrapper );
	wrapper->setRotation( 30.f, OriginPoint( 8.f, 12.f ) );
	wrapper->setScaleOriginPointPixels( OriginPoint( 3.f, 5.f ) );
	widget->setScale( 2.f, OriginPoint( 6.f, 4.f ) );
	for ( Float density : { 2.f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_NEAR( wrapper->getRotationOriginPoint().x, 8.f * density, 0.001f );
		EXPECT_NEAR( wrapper->getRotationOriginPoint().y, 12.f * density, 0.001f );
		EXPECT_EQ( wrapper->getScaleOriginPoint().x, 3.f );
		EXPECT_NEAR( widget->getScaleOriginPoint().x, 6.f * density, 0.001f );
	}
}

UTEST( UISceneDensity, EditorDropsProportionalWidthCacheOnFontChange ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto font = FontTrueType::New( "density-proportional" );
	ASSERT_TRUE(
		font->loadFromFile( Sys::getProcessPath() + "../assets/fonts/NotoSans-Regular.ttf" ) );
	auto* editor = UICodeEditor::New();
	editor->setParent( scene->getRoot() );
	editor->setFont( font.get() );
	editor->setFontSize( 20.f );
	editor->getDocument().textInput( "narrow iii and wide WWW" );
	const Float width = editor->getLineWidth( 0 );
	ASSERT_GT( width, 0.f );
	scene->setPixelDensity( 2.f );
	EXPECT_GT( editor->getLineWidth( 0 ), width * 1.8f );
	scene->setPixelDensity( 1.f );
	EXPECT_NEAR( editor->getLineWidth( 0 ), width, 1.f );
	eeDelete( editor );
}

UTEST( UISceneDensity, SharedSvgDataUrisKeepDensitySpecificRasters ) {
	DensityApplication fixture;
	auto resources = ResourceScope::New();
	DrawableResolver resolver( *resources );
	const std::string uri =
		"data:image/svg+xml," +
		URI::encode( "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='6'>"
					 "<rect width='10' height='6' fill='red'/></svg>" );
	DrawablePtr first;
	DrawablePtr second;
	{
		auto density = PixelDensity::makeCurrent( 1.f );
		first = resolver.resolve( uri );
		ASSERT_TRUE( first != nullptr );
		EXPECT_TRUE( first->getPixelsSize() == Sizef( 10, 6 ) );
	}
	{
		auto density = PixelDensity::makeCurrent( 2.f );
		second = resolver.resolve( uri );
		ASSERT_TRUE( second != nullptr );
		EXPECT_TRUE( second->getPixelsSize() == Sizef( 20, 12 ) );
		EXPECT_TRUE( first->getPixelsSize() == Sizef( 10, 6 ) );
	}
	{
		auto density = PixelDensity::makeCurrent( 1.f );
		auto cached = resolver.resolve( uri );
		ASSERT_TRUE( cached != nullptr );
		EXPECT_TRUE( cached->getPixelsSize() == Sizef( 10, 6 ) );
		EXPECT_TRUE( second->getPixelsSize() == Sizef( 20, 12 ) );
	}
}

UTEST( UISceneDensity, AsyncFileLookupJoinsAnInFlightTexture ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	auto context = scene->makeCurrent();
	scene->setThreadPool( nullptr );
	auto scope = scene->getResourceScope();
	const std::string key = "pending-file-texture.png";
	const std::string uri = "file://" + key;
	auto texture = TextureFactory::instance()->createEmptyTexture( 8, 6 );
	ASSERT_TRUE( texture != nullptr );

	std::promise<void> started;
	std::promise<void> finish;
	auto startedSignal = started.get_future();
	auto finishSignal = finish.get_future();
	auto worker = std::async( std::launch::async, [&] {
		return scope->findOrLoadTexture( key, [&] {
			started.set_value();
			// Let a blocking lookup fail the assertions instead of hanging the test.
			finishSignal.wait_for( std::chrono::seconds( 3 ) );
			return texture;
		} );
	} );
	startedSignal.wait();

	auto drawable = scene->getDrawableResolver().resolveAsync( uri );
	auto clone = drawable ? drawable->clone() : DrawablePtr{};
	auto* widget = UIWidget::New();
	widget->setParent( scene->getRoot() );
	auto* background = widget->setBackgroundFillEnabled( true );
	background->setDrawable( 0, clone );
	background->setDrawableSize( 0, "contain" );
	auto* layer = background->getLayer( 0 );
	layer->setSize( Sizef( 16, 12 ) );
	EXPECT_TRUE( drawable && drawable->getPixelsSize() == Sizef{} );
	EXPECT_TRUE( clone && clone->getPixelsSize() == Sizef{} );
	EXPECT_TRUE( layer->getDrawableSize() == Sizef{} );
	int changes = 0;
	DrawableResourceConnection connection;
	if ( clone ) {
		connection = static_cast<TextureDrawable*>( clone.get() )
						 ->connectResourceChange( [&]( DrawableResource& ) { ++changes; } );
	}

	finish.set_value();
	EXPECT_TRUE( worker.get() == texture );
	EXPECT_EQ( changes, 0 );
	scene->update( Milliseconds( 16 ) );

	EXPECT_TRUE( drawable && drawable->getPixelsSize() == Sizef( 8, 6 ) );
	EXPECT_TRUE( clone && clone->getPixelsSize() == Sizef( 8, 6 ) );
	EXPECT_TRUE( layer->getDrawableSize() == Sizef( 16, 12 ) );
	EXPECT_EQ( changes, 1 );
	EXPECT_TRUE( scope->findTexture( key ) == texture );
	auto cached = scene->getDrawableResolver().resolveAsync( uri );
	EXPECT_TRUE( cached && cached->getPixelsSize() == Sizef( 8, 6 ) );
}

UTEST( UISceneDensity, SyncFileLookupCanCompleteAQueuedAsyncLoad ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.5f );
	auto context = scene->makeCurrent();
	auto pool = ThreadPool::createShared( 1 );
	scene->setThreadPool( pool );

	const std::string path =
		Sys::getTempPath() + "eepp-async-file-" + String::toString( Sys::getSystemTime() ) + ".svg";
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( DensityTestSvg ) ) );
	ScopedOp removeFile( nullptr, [&] { FileSystem::fileRemove( path ); } );
	const std::string uri = URI::fromFSPath( path ).toString();

	std::promise<void> release;
	auto finish = release.get_future();
	// The single worker cannot start preparing the SVG until after the synchronous lookup.
	pool->run( [finish = std::move( finish )] { finish.wait_for( std::chrono::seconds( 3 ) ); } );

	auto& resolver = scene->getDrawableResolver();
	auto first = resolver.resolveAsync( uri );
	auto second = resolver.resolveAsync( uri );
	EXPECT_TRUE( first && first->getPixelsSize() == Sizef{} );
	EXPECT_TRUE( second && second->getPixelsSize() == Sizef{} );
	auto synchronous = resolver.resolve( uri );
	release.set_value();
	ASSERT_TRUE( synchronous && synchronous->getPixelsSize() == Sizef( 15, 9 ) );

	scene->update( Milliseconds( 16 ) );
	ASSERT_TRUE( first && second );
	EXPECT_TRUE( first->getPixelsSize() == Sizef( 15, 9 ) );
	EXPECT_TRUE( second->getPixelsSize() == Sizef( 15, 9 ) );
	const auto texture = static_cast<TextureDrawable*>( synchronous.get() )->getTexture();
	EXPECT_TRUE( static_cast<TextureDrawable*>( first.get() )->getTexture() == texture );
	EXPECT_TRUE( static_cast<TextureDrawable*>( second.get() )->getTexture() == texture );
}

UTEST( UISceneDensity, WorkerFileLookupDoesNotWaitBehindItsQueuedPreparation ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto pool = ThreadPool::createShared( 1 );
	scene->setThreadPool( pool );

	const std::string path = Sys::getTempPath() + "eepp-worker-file-" +
							 String::toString( Sys::getSystemTime() ) + ".svg";
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( DensityTestSvg ) ) );
	ScopedOp removeFile( nullptr, [&] { FileSystem::fileRemove( path ); } );
	const std::string uri = URI::fromFSPath( path ).toString();
	auto& resolver = scene->getDrawableResolver();

	std::promise<void> start;
	auto startSignal = start.get_future();
	std::promise<DrawablePtr> lookup;
	auto lookupResult = lookup.get_future();
	// The only worker requests the file synchronously while its preparation is queued behind it.
	pool->run( [&] {
		startSignal.wait_for( std::chrono::seconds( 3 ) );
		lookup.set_value( resolver.resolve( uri ) );
	} );
	auto pending = resolver.resolveAsync( uri );
	ASSERT_TRUE( pending && pending->getPixelsSize() == Sizef{} );
	start.set_value();
	ASSERT_TRUE( lookupResult.wait_for( std::chrono::seconds( 3 ) ) == std::future_status::ready );
	// Without a shared GL context the worker cannot upload, so it returns instead of waiting.
	auto joined = lookupResult.get();
	EXPECT_TRUE( !joined || joined->getPixelsSize() == Sizef( 10, 6 ) );

	std::promise<void> drained;
	auto drainedSignal = drained.get_future();
	pool->run( [&] { drained.set_value(); } );
	ASSERT_TRUE( drainedSignal.wait_for( std::chrono::seconds( 3 ) ) == std::future_status::ready );
	for ( int frame = 0; frame < 3 && pending->getPixelsSize() == Sizef{}; ++frame )
		scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( pending->getPixelsSize() == Sizef( 10, 6 ) );
}

// The short media type that themes use for their glyphs is the same image: it follows the drawn
// size.
UTEST( UISceneDensity, ShortSvgDataUrisRasterizeAtTheirDrawnSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	scene->setStyleSheet( R"css(#glyph {
		foreground-image: url("data:image/svg,<svg viewBox='0 0 24 24'><path d='M3 3H21V21Z' fill='white'/></svg>");
		foreground-size: 12dp 12dp;
	})css" );
	scene->loadLayoutFromString( R"xml(<Widget id="glyph" lw="24dp" lh="24dp" />)xml" );
	auto* widget = scene->find<UIWidget>( "glyph" );
	const auto rasterBecomes = [&]( const Sizef& size ) {
		Clock limit;
		while ( limit.getElapsedTime() < Seconds( 2 ) ) {
			scene->update( Milliseconds( 16 ) );
			auto context = scene->makeCurrent();
			scene->draw();
			const auto drawable = widget->getForeground()->getLayer( 0 )->getDrawable();
			if ( drawable && drawable->getDrawableType() == Drawable::TEXTUREDRAWABLE &&
				 static_cast<TextureDrawable*>( drawable.get() )->getPixelsSize() == size )
				return true;
			std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
		}
		return false;
	};
	EXPECT_TRUE( rasterBecomes( Sizef( 12, 12 ) ) );
	scene->setPixelDensity( 2.f );
	EXPECT_TRUE( rasterBecomes( Sizef( 24, 24 ) ) );
}

UTEST( UISceneDensity, SvgImagesRasterizeAtTheirDrawnSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.5f );
	auto context = scene->makeCurrent();
	const std::string path = Sys::getTempPath() + "eepp-svg-drawn-size-" +
							 String::toString( Sys::getSystemTime() ) + ".svg";
	ASSERT_TRUE( FileSystem::fileWrite(
		path, std::string_view( "<svg xmlns='http://www.w3.org/2000/svg' width='32' height='32'>"
								"<rect width='32' height='32' fill='red'/></svg>" ) ) );
	ScopedOp removeFile( nullptr, [&] { FileSystem::fileRemove( path ); } );

	auto createImage = [&]() {
		auto* image = UIImage::New();
		image->setParent( scene->getRoot() );
		image->setScaleType( UIScaleType::Expand );
		image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		image->setStyleSheetProperty(
			StyleSheetProperty( "src", URI::fromFSPath( path ).toString() ) );
		image->setSize( 10, 10 );
		return image;
	};
	auto textureOf = []( UIImage* image ) -> TexturePtr {
		const auto& drawable = image->getDrawable();
		return drawable && drawable->getDrawableType() == Drawable::TEXTUREDRAWABLE
				   ? static_cast<TextureDrawable*>( drawable.get() )->getTexture()
				   : TexturePtr{};
	};
	auto* first = createImage();
	auto* second = createImage();
	// The SVG first rasterizes at the scene density: 48x48 for a 15x15 image.
	ASSERT_TRUE( textureOf( first ) && textureOf( first )->getPixelsSize() == Sizef( 48, 48 ) );

	for ( int frame = 0; frame < 3; ++frame )
		scene->update( Milliseconds( 16 ) );
	auto texture = textureOf( first );
	ASSERT_TRUE( texture && texture->isVectorRaster() );
	EXPECT_TRUE( texture->getPixelsSize() == Sizef( 15, 15 ) );
	// Images drawn at the same size share one raster.
	EXPECT_TRUE( textureOf( second ) == texture );

	// A resize rasterizes again once the size settles. The debounce uses real time.
	first->setSize( 20, 20 );
	scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( textureOf( first )->getPixelsSize() == Sizef( 15, 15 ) );
	Clock settle;
	while ( textureOf( first )->getPixelsSize() != Sizef( 30, 30 ) &&
			settle.getElapsedTime() < Seconds( 2 ) ) {
		std::this_thread::sleep_for( std::chrono::milliseconds( 10 ) );
		scene->update( Milliseconds( 16 ) );
	}
	EXPECT_TRUE( textureOf( first )->getPixelsSize() == Sizef( 30, 30 ) );
	EXPECT_TRUE( textureOf( second )->getPixelsSize() == Sizef( 15, 15 ) );
}

UTEST( UISceneDensity, SvgImageRastersDecodeOnTheThreadPool ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.5f );
	auto context = scene->makeCurrent();
	auto pool = ThreadPool::createShared( 1 );
	scene->setThreadPool( pool );
	const std::string path =
		Sys::getTempPath() + "eepp-svg-async-" + String::toString( Sys::getSystemTime() ) + ".svg";
	ASSERT_TRUE( FileSystem::fileWrite(
		path, std::string_view( "<svg xmlns='http://www.w3.org/2000/svg' width='32' height='32'>"
								"<rect width='32' height='32' fill='red'/></svg>" ) ) );
	ScopedOp removeFile( nullptr, [&] { FileSystem::fileRemove( path ); } );
	const std::string dataUri =
		"data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='32' height='32'%3E"
		"%3Crect width='32' height='32' fill='blue'/%3E%3C/svg%3E";

	auto createImage = [&]( const std::string& source ) {
		auto* image = UIImage::New();
		image->setParent( scene->getRoot() );
		image->setScaleType( UIScaleType::Expand );
		image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		image->setStyleSheetProperty( StyleSheetProperty( "src", source ) );
		image->setSize( 10, 10 );
		return image;
	};
	auto pixelsOf = []( UIImage* image ) {
		const auto& drawable = image->getDrawable();
		return drawable && drawable->getDrawableType() == Drawable::TEXTUREDRAWABLE &&
					   static_cast<TextureDrawable*>( drawable.get() )->getTexture()
				   ? static_cast<TextureDrawable*>( drawable.get() )->getTexture()->getPixelsSize()
				   : Sizef{};
	};
	auto pumpUntil = [&]( const std::function<bool()>& done ) {
		Clock clock;
		while ( !done() && clock.getElapsedTime() < Seconds( 2 ) ) {
			std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
			scene->update( Milliseconds( 16 ) );
		}
	};
	auto holdWorker = [&]() {
		auto release = std::make_shared<std::promise<void>>();
		pool->run( [signal = release->get_future().share()] {
			signal.wait_for( std::chrono::seconds( 3 ) );
		} );
		return release;
	};

	auto* file = createImage( URI::fromFSPath( path ).toString() );
	auto* data = createImage( dataUri );
	auto release = holdWorker();
	for ( int frame = 0; frame < 3; ++frame )
		scene->update( Milliseconds( 16 ) );
	// The worker is busy: both images keep drawing their density raster meanwhile.
	EXPECT_TRUE( pixelsOf( file ) == Sizef( 48, 48 ) );
	EXPECT_TRUE( pixelsOf( data ) == Sizef( 48, 48 ) );
	release->set_value();
	pumpUntil( [&] {
		return pixelsOf( file ) == Sizef( 15, 15 ) && pixelsOf( data ) == Sizef( 15, 15 );
	} );
	EXPECT_TRUE( pixelsOf( file ) == Sizef( 15, 15 ) );
	EXPECT_TRUE( pixelsOf( data ) == Sizef( 15, 15 ) );

	// A raster finishing after its image dropped the source is ignored.
	auto* closing = createImage( dataUri );
	closing->setSize( 12, 12 );
	release = holdWorker();
	for ( int frame = 0; frame < 3; ++frame )
		scene->update( Milliseconds( 16 ) );
	closing->setStyleSheetProperty( StyleSheetProperty( "src", "" ) );
	release->set_value();
	std::promise<void> drained;
	auto drainedSignal = drained.get_future();
	pool->run( [&] { drained.set_value(); } );
	ASSERT_TRUE( drainedSignal.wait_for( std::chrono::seconds( 3 ) ) == std::future_status::ready );
	for ( int frame = 0; frame < 5; ++frame )
		scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( closing->getDrawable() == nullptr );
}

namespace {

const char SquareTestSvg[] = "<svg xmlns='http://www.w3.org/2000/svg' width='32' height='32'>"
							 "<rect width='32' height='32' fill='red'/></svg>";

struct SvgImageFixture {
	DensityApplication fixture;
	UISceneNode* scene{ fixture.app.getUI() };
	std::string path;

	explicit SvgImageFixture( Float density, std::string_view svg = SquareTestSvg ) {
		scene->setPixelDensity( density );
		path = Sys::getTempPath() + "eepp-svg-fixture-" + String::toString( Sys::getSystemTime() ) +
			   ".svg";
		FileSystem::fileWrite( path, svg );
	}

	~SvgImageFixture() { FileSystem::fileRemove( path ); }

	std::string uri() const { return URI::fromFSPath( path ).toString(); }

	UIImage* createImage( const std::string& source, UIScaleType scaleType, Sizef size,
						  Node* parent = nullptr ) {
		auto* image = UIImage::New();
		image->setParent( parent ? parent : scene->getRoot() );
		image->setScaleType( scaleType );
		image->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		image->setStyleSheetProperty( StyleSheetProperty( "src", source ) );
		image->setSize( size );
		return image;
	}

	static Sizef texturePixels( const DrawablePtr& drawable ) {
		return drawable && drawable->getDrawableType() == Drawable::TEXTUREDRAWABLE &&
					   static_cast<TextureDrawable*>( drawable.get() )->getTexture()
				   ? static_cast<TextureDrawable*>( drawable.get() )->getTexture()->getPixelsSize()
				   : Sizef{};
	}

	// Raster debounces use real time.
	void pumpUntil( const std::function<bool()>& done ) {
		Clock clock;
		while ( !done() && clock.getElapsedTime() < Seconds( 2 ) ) {
			std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
			scene->update( Milliseconds( 16 ) );
		}
	}
};

} // namespace

UTEST( UISceneDensity, SvgRasterActionOutlivesItsHelperInALeftScene ) {
	SvgImageFixture svg( 1.5f );
	auto context = svg.scene->makeCurrent();
	auto* other = UISceneNode::New( svg.fixture.app.getWindow(), false );
	SceneManager::instance()->add( other );
	// The first raster request is queued in the image's scene.
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 10, 10 } );
	EXPECT_TRUE( SvgImageFixture::texturePixels( image->getDrawable() ) == Sizef( 48, 48 ) );
	// Moving the image and dropping its source destroys the helper, but can only remove actions
	// from the scene the image is in now.
	image->setParent( other->getRoot() );
	image->setStyleSheetProperty( StyleSheetProperty( "src", "" ) );
	for ( int frame = 0; frame < 3; ++frame ) {
		svg.scene->update( Milliseconds( 16 ) );
		other->update( Milliseconds( 16 ) );
	}
	EXPECT_TRUE( image->getDrawable() == nullptr );
	SceneManager::instance()->remove( other );
	eeDelete( other );
}

UTEST( UISceneDensity, SvgLayerRasterDoesNotReplaceANewDrawable ) {
	SvgImageFixture svg( 1.5f );
	auto context = svg.scene->makeCurrent();
	auto* widget = UIWidget::New();
	widget->setParent( svg.scene->getRoot() );
	widget->setSize( 20, 20 );
	auto* background = widget->setBackgroundFillEnabled( true );
	background->setDrawable( 0, "url(" + svg.uri() + ")" );
	background->setDrawableSize( 0, "contain" );
	auto* layer = background->getLayer( 0 );
	// The container sizes its layers while drawing. Measuring the layer then queues a 30x30
	// raster of the 48x48 SVG.
	layer->setSize( Sizef( 30, 30 ) );
	EXPECT_NEAR( layer->getDrawableSize().getWidth(), 30.f, 0.5f );
	auto bitmap = TextureFactory::instance()->createEmptyTexture( 3, 3 );
	ASSERT_TRUE( bitmap != nullptr );
	layer->setDrawable( bitmap );
	for ( int frame = 0; frame < 3; ++frame ) {
		svg.scene->update( Milliseconds( 16 ) );
		layer->getDrawableSize();
	}
	ASSERT_EQ( layer->getDrawable()->getDrawableType(), Drawable::TEXTUREDRAWABLE );
	EXPECT_TRUE( static_cast<TextureDrawable*>( layer->getDrawable().get() )->getTexture() ==
				 bitmap );
}

UTEST( UISceneDensity, SvgFitInsideImageGrowsBackToItsNaturalSize ) {
	SvgImageFixture svg( 1.5f );
	auto context = svg.scene->makeCurrent();
	auto* image = svg.createImage( svg.uri(), UIScaleType::FitInside, { 10, 10 } );
	auto pixels = [&] { return SvgImageFixture::texturePixels( image->getDrawable() ); };
	svg.pumpUntil( [&] { return pixels() == Sizef( 15, 15 ); } );
	EXPECT_TRUE( pixels() == Sizef( 15, 15 ) );
	// The fit uses the SVG's natural 48x48, not the 15x15 raster it draws now.
	image->setSize( 20, 20 );
	svg.pumpUntil( [&] { return pixels() == Sizef( 30, 30 ); } );
	EXPECT_TRUE( pixels() == Sizef( 30, 30 ) );
}

UTEST( UISceneDensity, SvgRasterLimitAppliesToTheRasterSize ) {
	SvgImageFixture svg( 1.f, "<svg xmlns='http://www.w3.org/2000/svg' width='64' height='8'>"
							  "<rect width='64' height='8' fill='red'/></svg>" );
	auto context = svg.scene->makeCurrent();
	// The raster keeps the 8:1 aspect ratio, so an 8x80 box needs a 640x80 raster.
	auto* tall = svg.createImage( svg.uri(), UIScaleType::Expand, { 8, 80 } );
	svg.pumpUntil(
		[&] { return SvgImageFixture::texturePixels( tall->getDrawable() ) == Sizef( 640, 80 ); } );
	EXPECT_TRUE( SvgImageFixture::texturePixels( tall->getDrawable() ) == Sizef( 640, 80 ) );
	// An 8x600 box would need 4800x600, past the limit: the raster stays as it is.
	auto* taller = svg.createImage( svg.uri(), UIScaleType::Expand, { 8, 600 } );
	for ( int frame = 0; frame < 5; ++frame )
		svg.scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( SvgImageFixture::texturePixels( taller->getDrawable() ) == Sizef( 64, 8 ) );
}

UTEST( UISceneDensity, WebSvgSizesRasterizeFromOneDownload ) {
	SvgImageFixture svg( 1.f );
	auto context = svg.scene->makeCurrent();
	auto cache = WebResourceCache::New();
	svg.scene->setWebResourceCache( cache );
	int fetches = 0;
	cache->setFetcher(
		[&fetches]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			++fetches;
			auto status = Http::Response::Ok;
			complete( Http::Response::createFakeResponse( {}, status, SquareTestSvg ) );
		} );
	const std::string uri = "https://example.invalid/arrow.svg";
	std::vector<UIImage*> images;
	for ( Float size : { 10.f, 15.f, 20.f, 25.f } )
		images.push_back( svg.createImage( uri, UIScaleType::Expand, { size, size } ) );
	svg.pumpUntil( [&] {
		return std::all_of( images.begin(), images.end(), [&]( UIImage* image ) {
			return SvgImageFixture::texturePixels( image->getDrawable() ) == image->getPixelsSize();
		} );
	} );
	for ( auto* image : images ) {
		EXPECT_TRUE( SvgImageFixture::texturePixels( image->getDrawable() ) ==
					 image->getPixelsSize() );
	}
	// One download serves every size, and only the base image stays in the web cache.
	EXPECT_EQ( fetches, 1 );
	EXPECT_EQ( cache->getEntryCount(), 1u );
	EXPECT_EQ( cache->getRetainedBytes(), 32u * 32u * 4u + ( sizeof( SquareTestSvg ) - 1u ) );
}

UTEST( UISceneDensity, DeferredHtmlImageThatFailsDropsItsDrawable ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	auto context = scene->makeCurrent();
	scene->setThreadPool( ThreadPool::createShared( 1 ) );
	auto* image = UIHTMLImage::New();
	image->setParent( scene->getRoot() );
	image->setStyleSheetProperty( StyleSheetProperty( "defer", "true" ) );
	image->setStyleSheetProperty( StyleSheetProperty(
		"src", URI::fromFSPath( Sys::getTempPath() + "eepp-missing-image-" +
								String::toString( Sys::getSystemTime() ) + ".svg" )
				   .toString() ) );
	ASSERT_TRUE( image->getDrawable() != nullptr );
	// Without a drawable the image draws its alt text, as after a failed synchronous load.
	Clock clock;
	while ( image->getDrawable() && clock.getElapsedTime() < Seconds( 2 ) ) {
		std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
		scene->update( Milliseconds( 16 ) );
	}
	EXPECT_TRUE( image->getDrawable() == nullptr );
}

UTEST( UISceneDensity, ScaledWebBitmapServesLaterScalesAfterItsBaseRequestFails ) {
	DensityApplication fixture;
	auto context = fixture.app.getUI()->makeCurrent();
	auto cache = WebResourceCache::New();
	std::vector<WebResourceCache::FetchCompletion> completions;
	cache->setFetcher(
		[&completions]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			completions.emplace_back( std::move( complete ) );
		} );
	auto session = cache->createSession( cache->createPartition() );
	auto generation = cache->beginNavigation( session, URI( "https://example.invalid/" ) );
	std::string bitmap;
	ASSERT_TRUE( FileSystem::fileGet( Sys::getProcessPath() + "../assets/icon/ee.png", bitmap ) );
	WebResourceRequest request;
	request.uri = URI( "https://example.invalid/logo" );
	request.kind = WebResourceKind::Image;
	auto requestAt = [&]( Float scale ) {
		request.svgScale = scale;
		return cache->requestTexture( session, generation, request, {} );
	};

	requestAt( 1.f );
	auto second = requestAt( 2.f );
	ASSERT_EQ( completions.size(), 2u );
	// The 2x response is a bitmap, but the 1x request still holds the density-independent key.
	auto ok = Http::Response::Ok;
	completions[1]( Http::Response::createFakeResponse( {}, ok, bitmap ) );
	auto notFound = Http::Response::NotFound;
	completions[0]( Http::Response::createFakeResponse( {}, notFound, "" ) );
	ASSERT_TRUE( second && second->getImageWidth() > 1u );

	auto third = requestAt( 3.f );
	EXPECT_TRUE( third == second );
	EXPECT_EQ( completions.size(), 2u );
}

UTEST( UISceneDensity, WebSvgRasterOutlivesATemporaryResolver ) {
	SvgImageFixture svg( 1.f );
	auto context = svg.scene->makeCurrent();
	auto cache = WebResourceCache::New();
	svg.scene->setWebResourceCache( cache );
	WebResourceCache::FetchCompletion completion;
	cache->setFetcher(
		[&completion]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			completion = std::move( complete );
		} );
	TexturePtr raster;
	{
		DrawableResolver resolver( *svg.scene );
		EXPECT_TRUE( resolver.resolveSvgRaster( "https://example.invalid/arrow.svg", 0.5f,
												[&raster]( TexturePtr texture ) {
													raster = std::move( texture );
												} ) == nullptr );
	}
	// The response arrives after the resolver that asked for it is gone.
	ASSERT_TRUE( completion );
	auto ok = Http::Response::Ok;
	completion( Http::Response::createFakeResponse( {}, ok, SquareTestSvg ) );
	svg.pumpUntil( [&] { return raster != nullptr; } );
	ASSERT_TRUE( raster != nullptr );
	EXPECT_TRUE( raster->getPixelsSize() == Sizef( 16, 16 ) );
}

UTEST( UISceneDensity, WebSvgRastersStayInTheirCachePartition ) {
	SvgImageFixture svg( 1.f );
	auto context = svg.scene->makeCurrent();
	auto* other = UISceneNode::New( svg.fixture.app.getWindow(), false );
	other->setParent( svg.scene->getRoot() );
	other->setPixelDensity( 1.f );
	other->setResourceScope( svg.scene->getResourceScope() );
	auto cache = WebResourceCache::New();
	svg.scene->setWebResourceCache( cache, cache->createPartition() );
	other->setWebResourceCache( cache, cache->createPartition() );
	// Each partition downloads its own response for the URL: a 32x32 and then a 64x64 SVG.
	int fetches = 0;
	cache->setFetcher(
		[&fetches]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			auto ok = Http::Response::Ok;
			complete( Http::Response::createFakeResponse(
				{}, ok,
				fetches++ == 0 ? std::string( SquareTestSvg )
							   : std::string( "<svg xmlns='http://www.w3.org/2000/svg' "
											  "width='64' height='64'><rect width='64' "
											  "height='64' fill='blue'/></svg>" ) ) );
		} );
	const std::string url = "https://example.invalid/arrow.svg";
	auto rasterIn = [&]( UISceneNode* scene ) {
		TexturePtr raster;
		auto ready = [&raster]( TexturePtr texture ) { raster = std::move( texture ); };
		if ( auto texture = scene->getDrawableResolver().resolveSvgRaster( url, 0.5f, ready ) )
			raster = texture;
		svg.pumpUntil( [&] {
			other->update( Milliseconds( 16 ) );
			return raster != nullptr;
		} );
		return raster;
	};
	auto first = rasterIn( svg.scene );
	auto second = rasterIn( other );
	ASSERT_TRUE( first && second );
	EXPECT_EQ( fetches, 2 );
	EXPECT_TRUE( first->getPixelsSize() == Sizef( 16, 16 ) );
	EXPECT_TRUE( second->getPixelsSize() == Sizef( 32, 32 ) );
}

UTEST( UISceneDensity, SvgRasterLimitUsesTheSvgSize ) {
	// The 64.9x8 SVG rasterizes to 64x8. At 8x512 it would need trunc( 64.9 * 64 ) = 4153 pixels.
	SvgImageFixture svg( 1.f, "<svg xmlns='http://www.w3.org/2000/svg' width='64.9' height='8'>"
							  "<rect width='64.9' height='8' fill='red'/></svg>" );
	auto context = svg.scene->makeCurrent();
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 8, 512 } );
	for ( int frame = 0; frame < 5; ++frame )
		svg.scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( SvgImageFixture::texturePixels( image->getDrawable() ) == Sizef( 64, 8 ) );
}

UTEST( UISceneDensity, SvgFitInsideSizeDoesNotDependOnResizeHistory ) {
	SvgImageFixture svg( 1.5f,
						 "<svg xmlns='http://www.w3.org/2000/svg' width='37.3' "
						 "height='17.9'><rect width='37.3' height='17.9' fill='red'/></svg>" );
	auto context = svg.scene->makeCurrent();
	auto* fresh = svg.createImage( svg.uri(), UIScaleType::FitInside, { 12, 12 } );
	auto* resized = svg.createImage( svg.uri(), UIScaleType::FitInside, { 7, 7 } );
	auto pixels = []( UIImage* image ) {
		return SvgImageFixture::texturePixels( image->getDrawable() );
	};
	svg.pumpUntil( [&] { return pixels( resized ).x > 0 && pixels( resized ).x <= 11.f; } );
	resized->setSize( 12, 12 );
	svg.pumpUntil( [&] { return pixels( resized ) == pixels( fresh ); } );
	EXPECT_TRUE( pixels( resized ) == pixels( fresh ) );
}

UTEST( UISceneDensity, SvgResizeBackDropsTheQueuedRaster ) {
	SvgImageFixture svg( 1.5f );
	auto context = svg.scene->makeCurrent();
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 10, 10 } );
	auto pixels = [&] { return SvgImageFixture::texturePixels( image->getDrawable() ); };
	svg.pumpUntil( [&] { return pixels() == Sizef( 15, 15 ); } );
	ASSERT_TRUE( pixels() == Sizef( 15, 15 ) );
	// Growing queues a 30x30 raster; shrinking back before it runs leaves the 15x15 one in place.
	// A stale request would show the 30x30 raster until the image asked for 15x15 again.
	image->setSize( 20, 20 );
	svg.scene->update( Milliseconds( 16 ) );
	image->setSize( 10, 10 );
	bool showedStaleRaster = false;
	Clock clock;
	while ( clock.getElapsedTime() < Milliseconds( 400 ) ) {
		std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
		svg.scene->update( Milliseconds( 16 ) );
		showedStaleRaster |= pixels() == Sizef( 30, 30 );
	}
	EXPECT_FALSE( showedStaleRaster );
	EXPECT_TRUE( pixels() == Sizef( 15, 15 ) );
}

namespace {

const char FractionalTestSvg[] =
	"<svg xmlns='http://www.w3.org/2000/svg' width='37.3' "
	"height='17.9'><rect width='37.3' height='17.9' fill='red'/></svg>";

} // namespace

UTEST( UISceneDensity, SvgRerasterKeepsBackgroundLayout ) {
	SvgImageFixture svg( 1.5f, FractionalTestSvg );
	auto context = svg.scene->makeCurrent();
	// The 37.3x17.9 SVG rasterizes to 55x26 at 1.5x.
	auto* widget = UIWidget::New();
	widget->setParent( svg.scene->getRoot() );
	auto* background = widget->setBackgroundFillEnabled( true );
	background->setDrawable( 0, "url(" + svg.uri() + ")" );
	background->setDrawableSize( 0, "contain" );
	auto* layer = background->getLayer( 0 );
	layer->setSize( Sizef( 40, 40 ) );
	const Sizef backgroundSize = layer->getDrawableSize();
	svg.pumpUntil( [&] {
		layer->getDrawableSize();
		return SvgImageFixture::texturePixels( layer->getDrawable() ) != Sizef( 55, 26 );
	} );
	ASSERT_TRUE( SvgImageFixture::texturePixels( layer->getDrawable() ) != Sizef( 55, 26 ) );
	EXPECT_TRUE( layer->getDrawableSize() == backgroundSize );
}

UTEST( UISceneDensity, SvgRasterForAnEarlierSizeIsDroppedWhileTheNextWaits ) {
	SvgImageFixture svg( 1.5f );
	auto context = svg.scene->makeCurrent();
	auto pool = ThreadPool::createShared( 1 );
	svg.scene->setThreadPool( pool );
	auto release = std::make_shared<std::promise<void>>();
	pool->run( [signal = release->get_future().share()] {
		signal.wait_for( std::chrono::seconds( 3 ) );
	} );
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 10, 10 } );
	auto pixels = [&] { return SvgImageFixture::texturePixels( image->getDrawable() ); };
	// The 15x15 raster is requested and waits for the worker; then the image grows.
	for ( int frame = 0; frame < 3; ++frame )
		svg.scene->update( Milliseconds( 16 ) );
	image->setSize( 20, 20 );
	release->set_value();
	bool showedEarlierRaster = false;
	Clock clock;
	while ( pixels() != Sizef( 30, 30 ) && clock.getElapsedTime() < Seconds( 2 ) ) {
		std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
		svg.scene->update( Milliseconds( 16 ) );
		showedEarlierRaster |= pixels() == Sizef( 15, 15 );
	}
	EXPECT_FALSE( showedEarlierRaster );
	EXPECT_TRUE( pixels() == Sizef( 30, 30 ) );
}

UTEST( UISceneDensity, SvgRasterCoversItsDestinationDespiteFloatRounding ) {
	// 13 / 22 rounds down as a float, and 22 times it truncates to 12.
	SvgImageFixture svg( 1.f, "<svg xmlns='http://www.w3.org/2000/svg' width='22' height='22'>"
							  "<rect width='22' height='22' fill='red'/></svg>" );
	auto context = svg.scene->makeCurrent();
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 13, 13 } );
	svg.pumpUntil(
		[&] { return SvgImageFixture::texturePixels( image->getDrawable() ) != Sizef( 22, 22 ); } );
	EXPECT_TRUE( SvgImageFixture::texturePixels( image->getDrawable() ) == Sizef( 13, 13 ) );
}

UTEST( UISceneDensity, ImageCreateClearsItsSvgSize ) {
	const std::string source = "<svg xmlns='http://www.w3.org/2000/svg' width='32' height='15'>"
							   "<rect width='32' height='15' fill='red'/></svg>";
	Image image( reinterpret_cast<const Uint8*>( source.data() ),
				 static_cast<unsigned int>( source.size() ) );
	EXPECT_TRUE( image.getVectorSize() == Sizef( 32, 15 ) );
	image.create( 3, 4, 4 );
	EXPECT_TRUE( image.getVectorSize() == Sizef() );
}

UTEST( UISceneDensity, SvgNaturalSizeMatchesItsDecodedSize ) {
	// At 1.3x a 10-unit SVG decodes to 13 pixels: Image multiplies the floats before widening.
	SvgImageFixture svg( 1.3f, "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'>"
							   "<rect width='10' height='10' fill='red'/></svg>" );
	auto context = svg.scene->makeCurrent();
	// In a larger box the image draws at its natural size, which is its decoded raster.
	auto* image = svg.createImage( svg.uri(), UIScaleType::FitInside, { 20, 20 } );
	for ( int frame = 0; frame < 5; ++frame )
		svg.scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( SvgImageFixture::texturePixels( image->getDrawable() ) == Sizef( 13, 13 ) );
}

UTEST( UISceneDensity, SvgCollapsedImageDropsItsQueuedRaster ) {
	SvgImageFixture svg( 1.5f );
	auto context = svg.scene->makeCurrent();
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 10, 10 } );
	auto pixels = [&] { return SvgImageFixture::texturePixels( image->getDrawable() ); };
	svg.pumpUntil( [&] { return pixels() == Sizef( 15, 15 ); } );
	ASSERT_TRUE( pixels() == Sizef( 15, 15 ) );
	// Growing queues a 30x30 raster; collapsing before it runs must drop it. A zero size would
	// restore the natural size, so collapse to under a pixel instead.
	image->setSize( 20, 20 );
	svg.scene->update( Milliseconds( 16 ) );
	image->setSize( 0.5f, 0.5f );
	bool showedQueuedRaster = false;
	Clock clock;
	while ( clock.getElapsedTime() < Milliseconds( 400 ) ) {
		std::this_thread::sleep_for( std::chrono::milliseconds( 5 ) );
		svg.scene->update( Milliseconds( 16 ) );
		showedQueuedRaster |= pixels() == Sizef( 30, 30 );
	}
	EXPECT_FALSE( showedQueuedRaster );
}

UTEST( UISceneDensity, SvgRasterSizeBeyondIntRangeIsRejected ) {
	// The 4000x0.000001 SVG rasterizes to 4000x1. Drawn 4 pixels tall it would need
	// 4000 * 4e6 = 1.6e10 pixels across: the size must be rejected before it is narrowed to int,
	// which only a sanitizer can observe.
	SvgImageFixture svg( 1.f, "<svg xmlns='http://www.w3.org/2000/svg' width='4000' "
							  "height='0.000001'><rect width='4000' height='0.000001' "
							  "fill='red'/></svg>" );
	auto context = svg.scene->makeCurrent();
	auto* image = svg.createImage( svg.uri(), UIScaleType::Expand, { 4, 4 } );
	ASSERT_TRUE( image->getDrawable() != nullptr );
	ASSERT_EQ( image->getDrawable()->getDrawableType(), Drawable::TEXTUREDRAWABLE );
	auto* drawable = static_cast<TextureDrawable*>( image->getDrawable().get() );
	ASSERT_TRUE( drawable->getTexture() != nullptr );
	const TexturePtr base = drawable->getTexture();
	ASSERT_TRUE( base->isVectorRaster() );
	ASSERT_TRUE( base->getPixelsSize() == Sizef( 4000, 1 ) );
	for ( int frame = 0; frame < 5; ++frame )
		svg.scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( drawable->getTexture() == base );
}

UTEST( UISceneDensity, CancelledFilePreparationCanBeRetried ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto pool = ThreadPool::createShared( 1 );
	scene->setThreadPool( pool );

	const std::string path = Sys::getTempPath() + "eepp-cancelled-file-" +
							 String::toString( Sys::getSystemTime() ) + ".svg";
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( DensityTestSvg ) ) );
	ScopedOp removeFile( nullptr, [&] { FileSystem::fileRemove( path ); } );
	const std::string uri = URI::fromFSPath( path ).toString();

	auto& resolver = scene->getDrawableResolver();
	auto old = resolver.resolveAsync( uri );
	std::promise<void> prepared;
	auto preparedSignal = prepared.get_future();
	pool->run( [&] { prepared.set_value(); } );
	preparedSignal.wait();
	scene->invalidateAsyncResourceLoads();
	scene->update( Milliseconds( 16 ) );
	ASSERT_TRUE( old && old->getPixelsSize() == Sizef{} );

	std::string replacement( DensityTestSvg );
	String::replaceAll( replacement, "width='10'", "width='12'" );
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( replacement ) ) );
	auto ready = resolver.resolve( uri );
	EXPECT_TRUE( ready && ready->getPixelsSize() == Sizef( 12, 6 ) );
}

UTEST( UISceneDensity, ClearingSourceDetachesPendingLocalImages ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto pool = ThreadPool::createShared( 1 );
	scene->setThreadPool( pool );
	const std::string path = Sys::getTempPath() + "eepp-cleared-image-" +
							 String::toString( Sys::getSystemTime() ) + " local.svg";
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( DensityTestSvg ) ) );
	ScopedOp removeFile( nullptr, [&] { FileSystem::fileRemove( path ); } );
	URI file = URI::fromFSPath( path );
	file.setHost( "localhost" );
	const auto source = file.toString();

	std::promise<void> proceed;
	auto proceedSignal = proceed.get_future().share();
	pool->run( [proceedSignal] { proceedSignal.wait(); } );
	ScopedOp releaseWorker( nullptr, [&] { proceed.set_value(); } );
	auto* image = UIImage::New();
	auto* htmlImage = UIHTMLImage::New();
	for ( auto* widget :
		  { static_cast<UIWidget*>( image ), static_cast<UIWidget*>( htmlImage ) } ) {
		widget->setParent( scene->getRoot() );
		widget->setStyleSheetProperty( StyleSheetProperty( "defer", "true" ) );
		widget->setStyleSheetProperty( StyleSheetProperty( "src", source ) );
	}
	auto pending = image->getDrawable();
	ASSERT_TRUE( pending && pending->getPixelsSize() == Sizef{} );
	ASSERT_TRUE( htmlImage->getDrawable() && htmlImage->getDrawable()->getPixelsSize() == Sizef{} );
	image->setStyleSheetProperty( StyleSheetProperty( "src", "" ) );
	htmlImage->setStyleSheetProperty( StyleSheetProperty( "src", "" ) );
	EXPECT_FALSE( image->getDrawable() );
	EXPECT_FALSE( htmlImage->getDrawable() );
	auto ready = scene->getDrawableResolver().resolve( source );
	ASSERT_TRUE( ready && ready->getPixelsSize() == Sizef( 10, 6 ) );
	scene->update( Milliseconds( 16 ) );
	EXPECT_TRUE( pending->getPixelsSize() == Sizef( 10, 6 ) );
	EXPECT_FALSE( image->getDrawable() );
	EXPECT_FALSE( htmlImage->getDrawable() );
}

UTEST( UISceneDensity, FileSvgVariantsShareSourceWithoutChangingHtmlIntrinsicSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	const std::string path = Sys::getTempPath() + "eepp-density-raster-" +
							 String::toString( Sys::getSystemTime() ) + ".svg";
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( DensityTestSvg ) ) );
	ScopedOp cleanup( nullptr, [&] { FileSystem::fileRemove( path ); } );
	const std::string uri = URI::fromFSPath( path ).toString();
	auto* image = UIHTMLImage::New();
	image->setParent( scene->getRoot() );
	image->setStyleSheetProperty( StyleSheetProperty( "src", uri ) );
	auto first = image->getDrawable();
	ASSERT_TRUE( first != nullptr );
	EXPECT_EQ( first->getPixelsSize().x, 10.f );
	scene->setPixelDensity( 2.f );
	ASSERT_TRUE( image->getDrawable() != nullptr );
	EXPECT_EQ( image->getDrawable()->getPixelsSize().x, 20.f );
	EXPECT_EQ( image->getMaxIntrinsicWidth(), 20.f );
	EXPECT_EQ( first->getPixelsSize().x, 10.f );
	scene->setPixelDensity( 1.f );
	EXPECT_EQ( image->getMaxIntrinsicWidth(), 10.f );

	scene->setThreadPool( ThreadPool::createShared( 1 ) );
	scene->setPixelDensity( 1.5f );
	auto* deferred = UIHTMLImage::New();
	deferred->setParent( scene->getRoot() );
	deferred->setStyleSheetProperty( StyleSheetProperty( "defer", "true" ) );
	deferred->setStyleSheetProperty( StyleSheetProperty( "src", uri ) );
	Clock clock;
	while ( ( !deferred->getDrawable() || deferred->getDrawable()->getPixelsSize().x == 0 ) &&
			clock.getElapsedTime() < Seconds( 2 ) ) {
		scene->update( Milliseconds( 16 ) );
		Sys::sleep( Milliseconds( 1 ) );
	}
	ASSERT_TRUE( deferred->getDrawable() != nullptr );
	EXPECT_EQ( deferred->getDrawable()->getPixelsSize().x, 15.f );
	EXPECT_EQ( deferred->getMaxIntrinsicWidth(), 15.f );
}

UTEST( UISceneDensity, SharedWebSvgCacheKeepsSceneRasterVariants ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* child = UISceneNode::New( fixture.app.getWindow(), false );
	child->setParent( scene->getRoot() );
	child->setPixelDensity( 2.f );
	auto cache = WebResourceCache::New();
	scene->setWebResourceCache( cache, 24 );
	child->setWebResourceCache( cache, 24 );
	int fetches = 0;
	cache->setFetcher(
		[&fetches]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			++fetches;
			auto status = Http::Response::Ok;
			complete( Http::Response::createFakeResponse( {}, status, DensityTestSvg ) );
		} );
	WebResourceRequest request;
	request.uri = URI( "https://example.invalid/icon.svg?variant=red" );
	auto first = scene->requestWebTexture( request, {} );
	auto second = child->requestWebTexture( request, {} );
	ASSERT_TRUE( first && second );
	EXPECT_EQ( first->getImageWidth(), 10u );
	EXPECT_EQ( second->getImageWidth(), 20u );
	EXPECT_EQ( second->getRasterScale(), 2.f );
	EXPECT_TRUE( scene->requestWebTexture( request, {} ) == first );
	EXPECT_EQ( fetches, 2 );
	// Each entry keeps its SVG source to rasterize other drawn sizes.
	EXPECT_EQ( cache->getRetainedBytes(),
			   ( 10u * 6u + 20u * 12u ) * 4u + 2u * ( sizeof( DensityTestSvg ) - 1u ) );
}

UTEST( UISceneDensity, ExtensionlessWebSvgRefreshesAnImageAndBackground ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto cache = WebResourceCache::New();
	cache->setFetcher( []( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
		auto status = Http::Response::Ok;
		complete( Http::Response::createFakeResponse( {}, status, DensityTestSvg ) );
	} );
	scene->setWebResourceCache( cache );
	auto* root = scene->loadLayoutFromString( R"xml(
		<vbox>
			<Image id="picture" src="https://example.invalid/picture" />
			<vbox id="background" style="background-image: url('https://example.invalid/picture');" />
		</vbox>
	)xml" );
	ASSERT_TRUE( root );
	auto* pictureNode = root->find( "picture" );
	auto* backgroundNode = root->find( "background" );
	ASSERT_TRUE( pictureNode && pictureNode->isType( UI_TYPE_IMAGE ) );
	ASSERT_TRUE( backgroundNode && backgroundNode->isWidget() );
	auto* picture = pictureNode->asType<UIImage>();
	auto* background = backgroundNode->asType<UIWidget>();
	auto* layer = background->setBackgroundFillEnabled( true )->getLayer( 0 );
	ASSERT_TRUE( picture->getDrawable() && layer->getDrawable() );
	EXPECT_EQ( picture->getDrawable()->getPixelsSize().x, 10.f );
	EXPECT_EQ( layer->getDrawable()->getPixelsSize().x, 10.f );

	scene->setPixelDensity( 2.f );
	ASSERT_TRUE( picture->getDrawable() && layer->getDrawable() );
	EXPECT_EQ( picture->getDrawable()->getPixelsSize().x, 20.f );
	EXPECT_EQ( layer->getDrawable()->getPixelsSize().x, 20.f );
}

UTEST( UISceneDensity, ExtensionlessWebBitmapSharesItsTextureAcrossDensities ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 2.f );
	auto context = scene->makeCurrent();
	std::string bitmap;
	ASSERT_TRUE( FileSystem::fileGet( Sys::getProcessPath() + "../assets/icon/ee.png", bitmap ) );
	auto cache = WebResourceCache::New();
	int fetches = 0;
	WebResourceCache::FetchCompletion finish;
	cache->setFetcher(
		[&]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			++fetches;
			finish = std::move( complete );
		} );
	scene->setWebResourceCache( cache );
	WebResourceRequest request;
	request.uri = URI( "https://example.invalid/picture" );
	auto first = scene->requestWebTexture( request, {} );
	ASSERT_TRUE( first && finish );
	EXPECT_EQ( first->getImageWidth(), 1u );
	scene->setPixelDensity( 1.5f );
	EXPECT_TRUE( scene->requestWebTexture( request, {} ) == first );
	EXPECT_EQ( fetches, 1 );
	EXPECT_EQ( cache->getEntryCount(), size_t{ 1 } );
	auto status = Http::Response::Ok;
	finish( Http::Response::createFakeResponse( {}, status, bitmap ) );
	ASSERT_TRUE( first && first->getImageWidth() > 1u );
	EXPECT_EQ( first->getRasterScale(), 1.f );

	scene->setPixelDensity( 1.5f );
	EXPECT_TRUE( scene->requestWebTexture( request, {} ) == first );
	scene->setPixelDensity( 1.f );
	EXPECT_TRUE( scene->requestWebTexture( request, {} ) == first );
	EXPECT_EQ( fetches, 1 );
	EXPECT_EQ( cache->getEntryCount(), size_t{ 1 } );
}

UTEST( UISceneDensity, PendingWebSvgUsesTheLatestSceneDensity ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto cache = WebResourceCache::New();
	int fetches = 0;
	WebResourceCache::FetchCompletion finish;
	cache->setFetcher(
		[&]( const WebResourceRequest&, WebResourceCache::FetchCompletion complete ) {
			++fetches;
			finish = std::move( complete );
		} );
	scene->setWebResourceCache( cache );
	WebResourceRequest request;
	request.uri = URI( "https://example.invalid/picture" );
	auto texture = scene->requestWebTexture( request, {} );
	ASSERT_TRUE( texture && finish );
	scene->setPixelDensity( 2.f );
	EXPECT_TRUE( scene->requestWebTexture( request, {} ) == texture );
	auto status = Http::Response::Ok;
	finish( Http::Response::createFakeResponse( {}, status, DensityTestSvg ) );
	EXPECT_EQ( texture->getImageWidth(), 20u );
	EXPECT_EQ( texture->getRasterScale(), 2.f );
	EXPECT_TRUE( scene->requestWebTexture( request, {} ) == texture );
	EXPECT_EQ( fetches, 1 );
}

UTEST( UISceneDensity, SvgRerasterizesAtFinalPhysicalTargetSize ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	auto* root = scene->loadLayoutFromString( HTMLFormatter::HTMLtoXML(
		"<html><body><svg id='density-svg' xmlns='http://www.w3.org/2000/svg' "
		"width='10' height='10' viewBox='0 0 10 10' style='width:20px;height:20px'>"
		"<rect width='10' height='10' fill='red'/></svg></body></html>" ) );
	ASSERT_TRUE( root != nullptr );
	auto* svg = root->querySelector( "#density-svg" )->asType<UISvg>();
	ASSERT_TRUE( svg != nullptr );
	for ( Float density : { 1.f, 2.f, 1.25f } ) {
		scene->setPixelDensity( density );
		Clock clock;
		while ( clock.getElapsedTime() < Seconds( 2 ) ) {
			scene->update( Milliseconds( 16 ) );
			if ( svg->getDrawable() ) {
				auto* sprite = static_cast<Sprite*>( svg->getDrawable().get() );
				if ( sprite->getCurrentTextureRegion() &&
					 eeabs( sprite->getCurrentTextureRegion()->getTexture()->getImageWidth() -
							20.f * density ) <= 1.f )
					break;
			}
			Sys::sleep( Milliseconds( 1 ) );
		}
		ASSERT_TRUE( svg->getDrawable() != nullptr );
		auto* sprite = static_cast<Sprite*>( svg->getDrawable().get() );
		ASSERT_TRUE( sprite->getCurrentTextureRegion() != nullptr );
		EXPECT_NEAR( sprite->getCurrentTextureRegion()->getTexture()->getImageWidth(),
					 20.f * density, 1.f );
		EXPECT_NEAR( sprite->getCurrentTextureRegion()->getTexture()->getImageHeight(),
					 20.f * density, 1.f );
	}
}

UTEST( UISceneDensity, SvgWorkerCanFinishAfterWidgetDestruction ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	auto pool = ThreadPool::createShared( 1 );
	scene->setThreadPool( pool );
	std::atomic<bool> releaseWorker{ false };
	pool->run( [&] {
		while ( !releaseWorker.load() )
			std::this_thread::yield();
	} );
	auto* svg = scene->loadLayoutFromString(
		"<svg xmlns='http://www.w3.org/2000/svg' width='1024' height='1024' "
		"viewBox='0 0 16 16'><rect width='16' height='16' fill='red'/></svg>" );
	const auto tag = reinterpret_cast<Uint64>( svg );
	const bool queued = svg && pool->existsTagInQueue( tag );
	releaseWorker.store( true );
	ASSERT_TRUE( queued );
	Clock clock;
	while ( pool->existsTagInQueue( tag ) && clock.getElapsedTime() < Seconds( 2 ) )
		std::this_thread::yield();
	ASSERT_FALSE( pool->existsTagInQueue( tag ) );
	eeDelete( svg );
	std::atomic<bool> finished{ false };
	pool->run( [&] { finished.store( true ); } );
	clock.restart();
	while ( !finished.load() && clock.getElapsedTime() < Seconds( 2 ) )
		Sys::sleep( Milliseconds( 1 ) );
	// Join before the sentinel's state goes out of scope, including on a slow host.
	scene->setThreadPool( nullptr );
	pool.reset();
	EXPECT_TRUE( finished.load() );
	scene->update( Time::Zero );
}

UTEST( PixelDensityRegression, PasswordTextUsesResolvedFontSize ) {
	DensityApplication fixture;
	static_assert( sizeof( PasswordInputProbe<UITextInput> ) == sizeof( UITextInput ) );
	static_assert( sizeof( PasswordInputProbe<UIHTMLTextInput> ) == sizeof( UIHTMLTextInput ) );
	for ( Float density : { 1.f, 1.5f, 2.f } ) {
		PixelDensity::setPixelDensity( density );
		auto checkInput = [&]( auto* input ) {
			input->setParent( fixture.app.getUI() );
			input->setFontSize( PixelDensity::dpToPx( 16.f ) );
			input->setText( "secret" );
			input->setMode( UITextInput::TextInputMode::Password );
			EXPECT_EQ( input->visibleText().getCharacterSize(), input->getFontSize() );
			EXPECT_TRUE( input->visibleText().getFont() == input->getFont() );
			Text expected( input->visibleText().getString(), input->getFont(),
						   input->getFontSize() );
			EXPECT_NEAR( input->visibleText().getTextWidth(), expected.getTextWidth(), 0.01f );

			input->setFontSize( PixelDensity::dpToPx( 20.f ) );
			EXPECT_EQ( input->visibleText().getCharacterSize(), input->getFontSize() );
			input->setMode( UITextInput::TextInputMode::Normal );
			input->setMode( UITextInput::TextInputMode::Password );
			EXPECT_EQ( input->visibleText().getCharacterSize(), input->getFontSize() );
		};
		checkInput( eeNew( PasswordInputProbe<UITextInput>, () ) );
		checkInput( eeNew( PasswordInputProbe<UIHTMLTextInput>, () ) );
	}
}

UTEST( PixelDensityRegression, PixelPaddingUpdatesAndRepeatedValues ) {
	DensityApplication fixture;
	auto* widget = eeNew( PixelSetterWidget, () );
	widget->setParent( fixture.app.getUI() );
	const Rectf logical( 4, 6, 8, 10 );
	widget->setPadding( logical );
	int changes = widget->paddingChanges;
	// A pixel value equal to the previous DP value must still update the widget.
	widget->setPaddingPixels( logical );
	EXPECT_TRUE( widget->getPixelsPadding() == logical );
	EXPECT_TRUE( widget->getPadding() == Rectf( 2, 3, 4, 5 ) );
	EXPECT_EQ( widget->paddingChanges, changes + 1 );
	widget->setPaddingPixels( logical );
	EXPECT_EQ( widget->paddingChanges, changes + 1 );

	using Setter = UIWidget* (UIWidget::*)( const Float& );
	Setter setters[] = { &UIWidget::setPaddingPixelsLeft, &UIWidget::setPaddingPixelsTop,
						 &UIWidget::setPaddingPixelsRight, &UIWidget::setPaddingPixelsBottom };
	for ( auto setter : setters ) {
		widget->setPadding( Rectf( 4, 4, 4, 4 ) );
		changes = widget->paddingChanges;
		( widget->*setter )( 4 );
		EXPECT_EQ( widget->paddingChanges, changes + 1 );
		( widget->*setter )( 4 );
		EXPECT_EQ( widget->paddingChanges, changes + 1 );
		( widget->*setter )( 5 );
		const Rectf pixels = widget->getPixelsPadding();
		const Rectf dp = widget->getPadding();
		EXPECT_TRUE( dp == PixelDensity::pxToDp( pixels ).ceil() );
		EXPECT_EQ( pixels.Left + pixels.Top + pixels.Right + pixels.Bottom, 29.f );
	}
}

UTEST( PixelDensityRegression, PixelMarginsUpdateAndRepeatedValues ) {
	DensityApplication fixture;
	auto* widget = eeNew( PixelSetterWidget, () );
	widget->setParent( fixture.app.getUI() );
	const Rectf logical( 4, 6, 8, 10 );
	widget->setLayoutMargin( logical );
	int changes = widget->marginChanges;
	widget->setLayoutPixelsMargin( logical );
	EXPECT_TRUE( widget->getLayoutPixelsMargin() == logical );
	EXPECT_TRUE( widget->getLayoutMargin() == Rectf( 2, 3, 4, 5 ) );
	EXPECT_EQ( widget->marginChanges, changes + 1 );
	widget->setLayoutPixelsMargin( logical );
	EXPECT_EQ( widget->marginChanges, changes + 1 );

	using Setter = UIWidget* (UIWidget::*)( const Float& );
	Setter setters[] = { &UIWidget::setLayoutPixelsMarginLeft, &UIWidget::setLayoutPixelsMarginTop,
						 &UIWidget::setLayoutPixelsMarginRight,
						 &UIWidget::setLayoutPixelsMarginBottom };
	for ( auto setter : setters ) {
		widget->setLayoutMargin( Rectf( 4, 4, 4, 4 ) );
		changes = widget->marginChanges;
		( widget->*setter )( 4 );
		EXPECT_EQ( widget->marginChanges, changes + 1 );
		( widget->*setter )( 4 );
		EXPECT_EQ( widget->marginChanges, changes + 1 );
		( widget->*setter )( 5 );
		const Rectf pixels = widget->getLayoutPixelsMargin();
		EXPECT_TRUE( widget->getLayoutMargin() == PixelDensity::pxToDp( pixels ).ceil() );
		EXPECT_EQ( pixels.Left + pixels.Top + pixels.Right + pixels.Bottom, 29.f );
	}
}

UTEST( PixelDensityRegression, ButtonLayoutIncludesTrailingMargin ) {
	DensityApplication fixture;
	fixture.app.getUI()->setStyleSheet( StyleSheet{} );
	for ( Float density : { 1.f, 1.5f, 2.f, 3.f } ) {
		PixelDensity::setPixelDensity( density );
		auto* button = UIPushButton::New();
		button->setParent( fixture.app.getUI()->getRoot() );
		button->removeSkin();
		button->unsetFlags( UI_AUTO_SIZE | UI_AUTO_PADDING );
		button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		button->setPadding( Rectf::Zero );
		// Keep two visible items: their outer margins must remain part of the packed extent.
		button->setSize( 38, 24 );
		button->getIcon()->setSize( 12, 12 );
		auto* text = button->getTextView();
		text->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		text->setSize( 20, 10 );
		text->applyProperty( StyleSheetProperty( "margin-inline-start", "2dp" ) );
		text->applyProperty( StyleSheetProperty( "margin-inline-end", "4dp" ) );
		for ( auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
			button->setDirection( direction );
			for ( auto alignment : { UIHorizontalAlignment::Left, UIHorizontalAlignment::Center,
									 UIHorizontalAlignment::Right } ) {
				button->setHorizontalAlignment( alignment );
				EXPECT_EQ( button->getContentSize().x, PixelDensity::dpToPx( 38.f ) );
				EXPECT_EQ( button->updateLayout().x, PixelDensity::dpToPx( 38.f ) );
				EXPECT_EQ( text->getPixelsPosition().x,
						   PixelDensity::dpToPx( button->isRTL() ? 4.f : 14.f ) );
			}
		}
		eeDelete( button );
	}
}

UTEST( PixelDensityRegression, ButtonLayoutIgnoresMarginsOfLoneVisibleItem ) {
	DensityApplication fixture;
	fixture.app.getUI()->setStyleSheet( StyleSheet{} );
	for ( Float density : { 1.f, 1.5f, 2.f, 3.f } ) {
		PixelDensity::setPixelDensity( density );
		auto* button = UIPushButton::New();
		button->setParent( fixture.app.getUI()->getRoot() );
		button->removeSkin();
		button->unsetFlags( UI_AUTO_SIZE | UI_AUTO_PADDING );
		button->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		button->setPadding( Rectf( 4, 4, 4, 4 ) );
		button->setSize( 80, 24 );
		auto* icon = button->getIcon();
		icon->setSize( 12, 12 );
		auto* text = button->getTextView();
		text->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		text->setSize( 20, 10 );
		const Rectf declaredMargin( 2, 1, 6, 3 );
		icon->setLayoutMargin( declaredMargin );
		text->setLayoutMargin( declaredMargin );
		for ( auto orientation : { InnerWidgetOrientation::WidgetIconTextBox,
								   InnerWidgetOrientation::WidgetTextBoxIcon,
								   InnerWidgetOrientation::IconTextBoxWidget,
								   InnerWidgetOrientation::IconWidgetTextBox,
								   InnerWidgetOrientation::TextBoxIconWidget,
								   InnerWidgetOrientation::TextBoxWidgetIcon } ) {
			button->setInnerWidgetOrientation( orientation );
			for ( auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
				button->setDirection( direction );
				for ( bool showIcon : { true, false } ) {
					icon->setVisible( showIcon );
					text->setVisible( !showIcon );
					auto* visible = showIcon ? static_cast<UIWidget*>( icon ) : text;
					const Float width = visible->getPixelsSize().x;
					EXPECT_EQ( button->getContentSize().x, width + PixelDensity::dpToPx( 8.f ) );
					EXPECT_EQ( button->updateLayout().x, width + PixelDensity::dpToPx( 8.f ) );
					EXPECT_NEAR( visible->getPixelsPosition().x,
								 ( button->getPixelsSize().x - width ) * 0.5f, 0.01f );
					EXPECT_TRUE( visible->getLayoutMargin() == declaredMargin );
				}
			}
		}
		// An expanded lone label must also receive the space previously reserved for margins.
		button->setExpandTextView( true );
		EXPECT_EQ( button->updateLayout().x, button->getPixelsSize().x );
		EXPECT_EQ( text->getPixelsPosition().x, PixelDensity::dpToPx( 4.f ) );
		EXPECT_EQ( text->getPixelsSize().x, PixelDensity::dpToPx( 72.f ) );
		eeDelete( button );
	}
}

UTEST( PixelDensityRegression, ExpandedButtonsKeepAssignedWidths ) {
	DensityApplication fixture;
	auto* ui = fixture.app.getUI();
	for ( Float density : { 1.f, 1.25f, 1.5f, 2.f, 3.f } ) {
		PixelDensity::setPixelDensity( density );
		auto* row = ui->loadLayoutFromString( R"xml(
<hbox lw="400dp" lh="wc">
 <PushButton id="weighted_label" lw="0" layout_weight="0.8" lh="wc"
  expand-text="true" text-align="left" text-overflow="ellipsis" />
 <Widget id="remaining_space" lw="0" layout_weight="0.2" lh="10dp" />
</hbox>
)xml" )
						->asType<UILinearLayout>();
		auto* button = row->find<UIPushButton>( "weighted_label" );
		auto* remainder = row->find<UIWidget>( "remaining_space" );
		const String longLabel( 200, 'W' );
		for ( const auto& text : { longLabel, String( "Short" ), longLabel } ) {
			button->setText( text );
			ui->flushDirtyStyleAndLayout();
			EXPECT_NEAR( row->getPixelsSize().x * 0.8f, button->getPixelsSize().x, 0.01f );
			EXPECT_NEAR( row->getPixelsSize().x * 0.2f, remainder->getPixelsSize().x, 0.01f );
			EXPECT_EQ( 0.f, button->getTextView()->getRealAlignOffset().x );
		}
		// A directly assigned fixed width has the same contract, without a weighted parent.
		button->setParent( ui->getRoot() );
		button->setLayoutWeight( 0 );
		button->setSize( 100, button->getSize().y );
		button->setText( "" );
		button->setText( longLabel );
		ui->flushDirtyStyleAndLayout();
		EXPECT_EQ( PixelDensity::dpToPx( 100.f ), button->getPixelsSize().x );
		eeDelete( row );
		eeDelete( button );
	}
}

UTEST( PixelDensityRegression, TabCloseInlineEndMarginScalesWithDensity ) {
	DensityApplication fixture;
	auto* ui = fixture.app.getUI();
	ui->setStyleSheet( R"css(
		tab { skin: none; padding: 0dp; }
		tab::text { padding: 0dp; }
		tab::close { width: 10dp; height: 10dp; margin-inline-end: 4dp; }
	)css" );
	for ( Float density : { 1.f, 1.5f, 2.f, 3.f } ) {
		PixelDensity::setPixelDensity( density );
		auto* tabs = UITabWidget::New();
		tabs->setParent( ui->getRoot() );
		tabs->setSize( 300, 100 );
		tabs->setTabsClosable( true );
		auto* tab = tabs->add( "Close margin", UIWidget::New() );
		ui->flushDirtyStyleAndLayout();
		auto* close = tab->getCloseButton();
		for ( auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
			tabs->setDirection( direction );
			tab->updateLayout();
			const Float gap = tab->isRTL() ? close->getPixelsPosition().x
										   : tab->getPixelsSize().x - close->getPixelsPosition().x -
												 close->getPixelsSize().x;
			const Rectf& margin = close->getLayoutPixelsMargin();
			EXPECT_EQ( tab->isRTL() ? margin.Left : margin.Right, PixelDensity::dpToPx( 4.f ) );
			EXPECT_NEAR( gap, PixelDensity::dpToPx( 4.f ), 1.f );
		}
		eeDelete( tabs );
	}
}

UTEST( PixelDensityRegression, BreezeTabIconKeepsBalancedOuterMargins ) {
	DensityApplication fixture;
	auto* ui = fixture.app.getUI();
	for ( Float density : { 1.f, 1.5f, 2.f, 3.f } ) {
		PixelDensity::setPixelDensity( density );
		auto* tabs = UITabWidget::New();
		tabs->setParent( ui->getRoot() );
		tabs->setSize( 300, 100 );
		tabs->setTabsClosable( true );
		auto* tab = tabs->add( "breeze.css", UIWidget::New() );
		auto* icon = tab->getIcon();
		icon->setSize( 16, 16 );
		icon->setVisible( true );
		for ( auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
			tabs->setDirection( direction );
			ui->flushDirtyStyleAndLayout();
			tab->updateLayout();
			auto* close = tab->getCloseButton();
			const Float leadingGap =
				tab->isRTL()
					? tab->getPixelsSize().x - icon->getPixelsPosition().x - icon->getPixelsSize().x
					: icon->getPixelsPosition().x;
			const Float trailingGap = tab->isRTL()
										  ? close->getPixelsPosition().x
										  : tab->getPixelsSize().x - close->getPixelsPosition().x -
												close->getPixelsSize().x;
			EXPECT_NEAR( leadingGap, PixelDensity::dpToPx( 4.f ), 1.f );
			EXPECT_NEAR( trailingGap, PixelDensity::dpToPx( 4.f ), 1.f );
		}
		eeDelete( tabs );
	}
}

UTEST( UISceneDensity, TabContentsKeepTheirSpacingThroughDensityChanges ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 2.f );
	auto context = scene->makeCurrent();
	auto* tabs = UITabWidget::New();
	tabs->setParent( scene->getRoot() );
	tabs->setSize( 300, 100 );
	tabs->setTabsClosable( true );
	auto* tab = tabs->add( "Welcome", UIWidget::New() );
	tab->setIcon( DrawablePtr( RectangleDrawable::New( {}, Sizef( 32, 32 ) ) ) );
	tab->getIcon()->setSize( 16, 16 );
	scene->update( Time::Zero );

	for ( const Float density : { 2.f, 1.f, 1.25f, 2.f } ) {
		scene->setPixelDensity( density );
		scene->update( Time::Zero );
		auto* icon = tab->getIcon();
		auto* label = tab->getTextView();
		auto* close = tab->getCloseButton();
		EXPECT_NEAR( icon->getPixelsPosition().x, std::ceil( 4.f * density ), 1.f );
		EXPECT_NEAR( label->getPixelsPosition().x - icon->getPixelsPosition().x -
						 icon->getPixelsSize().x,
					 std::ceil( 2.f * density ), 1.f );
		EXPECT_NEAR( tab->getPixelsSize().x - close->getPixelsPosition().x -
						 close->getPixelsSize().x,
					 std::ceil( 4.f * density ), 1.f );
	}
}

UTEST( UISceneDensity, TabLabelUsesAvailableWidthAfterDensityChange ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	scene->combineStyleSheet( "tab > tab::text { text-overflow: ellipsis; }" );
	auto context = scene->makeCurrent();
	auto icon =
		UISVGIcon::New( "Square", "<svg width='16' height='16' xmlns='http://www.w3.org/2000/svg'>"
								  "<rect width='16' height='16' fill='white'/></svg>" );
	auto* tabs = UITabWidget::New();
	tabs->setParent( scene->getRoot() );
	tabs->setSize( 300, 100 );
	tabs->setTabsClosable( true );
	auto* tab = tabs->add( "Welcome", UIWidget::New(), icon->createDrawableDp( 16.f, 1.f ) );
	auto* label = tab->getTextView();

	for ( Float density : { 1.f, 1.5f, 1.f } ) {
		scene->setPixelDensity( density );
		scene->update( Time::Zero );
		EXPECT_TRUE( label->hasTextOverflow() );
		EXPECT_EQ( 16.f * density, tab->getIcon()->getPixelsSize().x );
		EXPECT_TRUE( label->getText() == label->getTextCache()->getString() );
	}

	tabs->setMaxTabWidth( "48dp" );
	scene->update( Time::Zero );
	EXPECT_TRUE( label->getText() != label->getTextCache()->getString() );
	tabs->setMaxTabWidth( "200dp" );
	scene->setPixelDensity( 1.5f );
	scene->update( Time::Zero );
	EXPECT_TRUE( label->getText() == label->getTextCache()->getString() );
}

UTEST( UISceneDensity, ExistingMenuIconsMatchFreshIconsAfterDensityChanges ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 2.5f );
	auto context = scene->makeCurrent();
	auto font = FontTrueType::New( "DensityMenuIcons", *scene->getResourceScope() );
	ASSERT_TRUE( font->loadFromFile( Sys::getProcessPath() + "../assets/fonts/nonicons.ttf" ) );
	auto icon = UIGlyphIcon::New( "Menu icon", font.get(), 61719 );
	auto* menu = UIPopUpMenu::New();
	menu->setParent( scene->getRoot() );
	const auto addIcon = [&]( UIMenu* target, Float density ) {
		return target->add( "Open File...", icon->createDrawableDp( 11.f, density ), "Ctrl+O" );
	};
	auto* item = addIcon( menu, 2.5f );
	for ( Float density : { 2.5f, 1.f, 1.25f, 2.5f } ) {
		scene->setPixelDensity( density );
		scene->update( Time::Zero );
		auto* freshMenu = UIPopUpMenu::New();
		freshMenu->setParent( scene->getRoot() );
		auto* freshItem = addIcon( freshMenu, density );
		scene->update( Time::Zero );
		auto* image = item->getIcon();
		auto* freshImage = freshItem->getIcon();
		ASSERT_TRUE( image->getDrawable() && freshImage->getDrawable() );
		EXPECT_TRUE( image->getDrawable()->getPixelsSize() ==
					 freshImage->getDrawable()->getPixelsSize() );
		EXPECT_TRUE( image->getPixelsSize() == freshImage->getPixelsSize() );
		EXPECT_TRUE( image->getPixelsPosition() == freshImage->getPixelsPosition() );
		EXPECT_NEAR( menu->getPixelsSize().getHeight(), freshMenu->getPixelsSize().getHeight(),
					 1.f );
		eeDelete( freshMenu );
	}
}

UTEST( UISceneDensity, LogicalImageIconsRerasterizeAndKeepTheirSizingPolicy ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto icon =
		UISVGIcon::New( "Square", "<svg width='16' height='16' xmlns='http://www.w3.org/2000/svg'>"
								  "<rect width='16' height='16' fill='white'/></svg>" );
	auto* natural = UIImage::New();
	auto* autoSized = UIImage::New();
	autoSized->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	auto* fixed = UIImage::New();
	fixed->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	fixed->setPixelsSize( 40, 30 );
	for ( auto* image : { natural, autoSized, fixed } )
		image->setDrawable( icon->createDrawableDp( 16.f, 1.f ) );

	auto* tree = UITreeView::New();
	tree->setStyleSheetProperty( StyleSheetProperty( "icon-size", "11dp" ) );
	tree->setStyleSheetProperty( StyleSheetProperty( "expander-icon-size", "11dp" ) );
	for ( Float density : { 1.f, 2.5f, 1.25f, 1.f } ) {
		scene->setPixelDensity( density );
		scene->update( Time::Zero );
		const Sizef expected( 16.f * density, 16.f * density );
		ASSERT_TRUE( natural->getDrawable() && autoSized->getDrawable() && fixed->getDrawable() );
		EXPECT_TRUE( natural->getDrawable()->getPixelsSize() == expected );
		EXPECT_TRUE( fixed->getDrawable()->getPixelsSize() == expected );
		EXPECT_TRUE( natural->getPixelsSize() == expected );
		EXPECT_TRUE( autoSized->getPixelsSize() == expected );
		EXPECT_TRUE( fixed->getPixelsSize() == Sizef( 40.f, 30.f ) );
		EXPECT_EQ( tree->getIconSize(), static_cast<size_t>( 11.f * density ) );
		EXPECT_EQ( tree->getExpanderIconSize(), static_cast<size_t>( 11.f * density ) );
	}
}

UTEST( PixelDensityRegression, BreezeButtonIconGapRequiresVisibleText ) {
	DensityApplication fixture;
	auto* ui = fixture.app.getUI();
	for ( Float density : { 1.f, 1.5f, 2.f, 3.f } ) {
		PixelDensity::setPixelDensity( density );
		for ( bool selectButton : { false, true } ) {
			auto* button = selectButton ? UISelectButton::New() : UIPushButton::New();
			button->setParent( ui->getRoot() );
			button->setText( "Edit build" );
			button->setTextAsFallback( true );
			button->setIcon( DrawablePtr( RectangleDrawable::New( {}, Sizef( 12, 12 ) ) ) );
			auto* icon = button->getIcon();
			icon->setSize( 12, 12 );
			auto* text = button->getTextView();
			for ( auto direction : { UIDirection::LeftToRight, UIDirection::RightToLeft } ) {
				button->setDirection( direction );
				const auto check = [&]( bool labelVisible ) {
					ui->flushDirtyStyleAndLayout();
					button->updateLayout();
					EXPECT_EQ( text->isVisible(), labelVisible );
					const Rectf& margin = icon->getLayoutPixelsMargin();
					EXPECT_EQ( button->isRTL() ? margin.Left : margin.Right,
							   PixelDensity::dpToPx( 4.f ) );
					if ( labelVisible ) {
						const Float gap =
							button->isRTL()
								? icon->getPixelsPosition().x - text->getPixelsPosition().x -
									  text->getPixelsSize().x
								: text->getPixelsPosition().x - icon->getPixelsPosition().x -
									  icon->getPixelsSize().x;
						EXPECT_NEAR( gap, PixelDensity::dpToPx( 4.f ), 1.f );
					} else {
						const Float left = icon->getPixelsPosition().x;
						const Float right =
							button->getPixelsSize().x - left - icon->getPixelsSize().x;
						EXPECT_NEAR( left, right, 1.f );
					}
				};
				check( false );
				button->setTextAsFallback( false );
				check( true );
				button->setText( "" );
				check( false );
				button->setText( "Edit build" );
				check( true );
				text->setVisible( false );
				check( false );
				text->setVisible( true );
				check( true );
				button->setTextAsFallback( true );
			}
			eeDelete( button );
		}
	}
}

UTEST( PixelDensityRegression, LoaderPagerAndMergeToolbarUseLogicalDefaults ) {
	DensityApplication fixture;
	auto* loader = UILoader::New();
	loader->setParent( fixture.app.getUI() );
	EXPECT_EQ( loader->getOutlineThickness(), 8.f );
	auto* viewer = UIImageViewer::New();
	viewer->setParent( fixture.app.getUI() );
	EXPECT_EQ( viewer->getLoader()->getOutlineThickness(), 6.f );
	EXPECT_EQ( viewer->getLoader()->getPixelsSize().x, 128.f );
	auto* pager = UIViewPager::New();
	pager->setParent( fixture.app.getUI() );
	EXPECT_EQ( pager->getDragResistance(), 8.f );
	auto* merge = UIMergeView::New();
	merge->setParent( fixture.app.getUI() );
	auto* button = merge->addToolbarAction( "dpi-test", "Test", {}, "", [] {} );
	EXPECT_EQ( button->getLayoutMargin().Right, 4.f );
	EXPECT_EQ( button->getLayoutPixelsMargin().Right, 8.f );
}

UTEST( PixelDensityRegression, ListBoxAutomaticRowHeightAddsLogicalPadding ) {
	DensityApplication fixture;
	auto* list = eeNew( DensityListBox, () );
	list->setParent( fixture.app.getUI() );
	list->getReferenceItem()->setFontSize( 16 );
	list->recalculateRowHeight();
	const auto& style = list->getReferenceItem()->getFontStyleConfig();
	const Uint32 fontHeight =
		style.getFont() ? style.getFont()->getFontHeight( style.getFontCharacterSize() ) : 12;
	EXPECT_EQ( list->getRowHeight(), static_cast<Uint32>( fontHeight / 2.f + 4 ) );
}

UTEST( PixelDensityRegression, MessageBoxControlsUseLogicalDimensions ) {
	DensityApplication fixture;
	auto* editBox = UIMessageBox::New( UIMessageBox::TEXT_EDIT, "Edit" );
	EXPECT_EQ( editBox->getTextEdit()->getSize().x, 600.f );
	EXPECT_EQ( editBox->getTextEdit()->getSize().y, 200.f );
	EXPECT_EQ( editBox->getTextEdit()->getPixelsSize().x, 1200.f );
	auto* dropdownBox = UIMessageBox::New( UIMessageBox::DROPDOWNLIST, "Choose" );
	EXPECT_EQ( dropdownBox->getDropDownList()->getSize().x, 200.f );
	EXPECT_EQ( dropdownBox->getDropDownList()->getPixelsSize().x, 400.f );
	auto* comboBox = UIMessageBox::New( UIMessageBox::COMBOBOX, "Choose" );
	EXPECT_EQ( comboBox->getComboBox()->getSize().x, 200.f );
	EXPECT_EQ( comboBox->getComboBox()->getPixelsSize().x, 400.f );
}

UTEST( PixelDensityRegression, FontPickerUsesLogicalSceneInset ) {
	DensityApplication fixture;
	fixture.app.getUI()->setSize( 600, 450 );
	const Sizef scene = fixture.app.getUI()->getSize();
	auto* dialog = UIFontPickerDialog::New();

	EXPECT_EQ( dialog->getMinWindowSize().x, scene.x - 32.f );
	EXPECT_EQ( dialog->getMinWindowSize().y, scene.y - 32.f );
}

UTEST( PixelDensityRegression, CodeEditorMatchesDefaultTextFontSize ) {
	RestoreDensity restoreDensity;
	for ( Float density : { 1.f, 1.5f, 2.f } ) {
		UIApplication app(
			WindowSettings( 1200, 1000, "Editor Default Font Size", WindowStyle::Default,
							WindowBackend::Default, 32, {}, 1, false, true ),
			UIApplication::Settings( Sys::getProcessPath() + ".." + FileSystem::getOSSlash(),
									 density ) );
		auto* ui = app.getUI();
		ui->setStyleSheet( "" );
		auto* manager = ui->getUIThemeManager();
		const auto verifyDefault = [&]( Uint32 expected ) {
			auto* text = UITextView::New();
			auto* editor = UICodeEditor::New();
			text->setParent( ui->getRoot() );
			editor->setParent( ui->getRoot() );
			ui->update( Time::Zero );
			EXPECT_EQ( text->getFontSize(), expected );
			EXPECT_EQ( editor->getFontSize(), static_cast<Float>( expected ) );
			editor->fontSizeGrow();
			editor->fontSizeReset();
			EXPECT_EQ( editor->getFontSize(), static_cast<Float>( text->getFontSize() ) );
			editor->applyProperty( StyleSheetProperty( "font-size", "14dp" ) );
			EXPECT_EQ( editor->getFontSize(), PixelDensity::dpToPx( 14.f ) );
			eeDelete( editor );
			eeDelete( text );
		};
		verifyDefault(
			static_cast<Uint32>( manager->getDefaultTheme()->getDefaultFontSizeDp() * density ) );
		manager->getDefaultTheme()->setDefaultFontSize( PixelDensity::dpToPx( 10.f ) );
		verifyDefault( 10.f * density );
		manager->setDefaultFontSize( 20.f * density );
		verifyDefault( 20.f * density );
		manager->setDefaultTheme( UIThemePtr{} );
		verifyDefault( 20.f * density );
	}
}

UTEST( UISceneDensity, ManagerFontSizeOverrideIsSceneLocal ) {
	DensityApplication fixture;
	auto* host = fixture.app.getUI();
	auto* child = UISceneNode::New( fixture.app.getWindow() );
	child->setParent( host->getRoot() );
	auto* manager = host->getUIThemeManager();
	auto* childManager = child->getUIThemeManager();
	const auto theme = manager->getDefaultThemeHandle();
	ASSERT_TRUE( theme && childManager->getDefaultTheme() == theme.get() );
	const Float themeFontSize = theme->getDefaultFontSize();
	const Float themeFontSizeDp = theme->getDefaultFontSizeDp();

	manager->setDefaultFontSize( 20.f );
	EXPECT_EQ( manager->getDefaultFontSize(), 20.f );
	for ( Float density : { 1.f, 1.25f, 2.f } ) {
		host->setPixelDensity( density );
		EXPECT_EQ( manager->getDefaultFontSize(), 10.f * density );
		EXPECT_EQ( childManager->getDefaultFontSize(), themeFontSizeDp * density );
		EXPECT_EQ( theme->getDefaultFontSize(), themeFontSize );
	}

	manager->setDefaultTheme( UIThemePtr{} );
	EXPECT_EQ( manager->getDefaultFontSize(), 20.f );
	manager->setDefaultFontSize( 22.f );
	EXPECT_EQ( manager->getDefaultFontSize(), 22.f );
	manager->setDefaultTheme( theme );
	EXPECT_EQ( manager->getDefaultFontSize(), 22.f );
}

UTEST( UISceneDensity, ThemeFontSizeCanUseAnExplicitDensity ) {
	auto context = PixelDensity::makeCurrent( 3.f );
	auto theme = UITheme::New( "density-theme", "density-theme" );
	theme->setDefaultFontSize( 20.f, 2.f );
	EXPECT_EQ( theme->getDefaultFontSize(), 20.f );
	EXPECT_EQ( theme->getDefaultFontSizeDp(), 10.f );
}

UTEST( UISceneDensity, ExplicitFontSizesMatchingThemeDefaultsKeepTheirSource ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( StyleSheet{} );
	scene->getUIThemeManager()->setDefaultFontSize( 22.f ); // 11dp at the fixture's 2x scale.
	scene->setPixelDensity( 1.25f );
	auto context = scene->makeCurrent();
	auto* root = scene->getRoot();
	auto* label = UITextView::New();
	auto* input = UITextInput::New();
	auto* editor = UICodeEditor::New();
	auto* edit = UITextEdit::New();
	auto* richText = UIRichText::New();
	auto* console = UIConsole::NewOpt( nullptr, false, false );
	for ( auto* widget :
		  std::initializer_list<UIWidget*>{ label, input, editor, edit, richText, console } )
		widget->setParent( root );

	EXPECT_EQ( label->getFontSize(), 13u );
	EXPECT_EQ( input->getFontSize(), 13u );
	EXPECT_EQ( editor->getFontSize(), 13.f );
	input->setFontSize( 13 );
	input->setHintFontSize( 13 );
	editor->setFontSize( 13.f );
	edit->setHintFontSize( 13 );
	richText->setFontSize( 13 );
	console->setFontSize( 13.f );

	for ( Float density : { 2.f, 1.25f, 2.f, 1.25f } ) {
		scene->setPixelDensity( density );
		const Float explicitSize = 13.f * ( density / 1.25f );
		const auto wholeSize = static_cast<Uint32>( explicitSize );
		EXPECT_EQ( label->getFontSize(), static_cast<Uint32>( 11.f * density ) );
		EXPECT_EQ( input->getFontSize(), wholeSize );
		EXPECT_EQ( input->getHintFontSize(), wholeSize );
		EXPECT_EQ( editor->getFontSize(), explicitSize );
		EXPECT_EQ( edit->getHintFontSize(), wholeSize );
		EXPECT_EQ( richText->getFontSize(), wholeSize );
		EXPECT_EQ( console->getFontSize(), static_cast<Float>( wholeSize ) );
	}

	editor->fontSizeGrow();
	scene->setPixelDensity( 2.f );
	EXPECT_GT( editor->getFontSize(), 13.f * ( 2.f / 1.25f ) );
	editor->fontSizeReset();
	EXPECT_EQ( editor->getFontSize(), 13.f * ( 2.f / 1.25f ) );
}

UTEST( PixelDensityRegression, BreezePreservesConfiguredCodeEditorFontSize ) {
	DensityApplication fixture;
	auto* ui = fixture.app.getUI();
	auto* editor = UICodeEditor::New();
	editor->setParent( ui->getRoot() );
	// ecode applies its configured size after creation, before deferred CSS is resolved.
	const Float configuredSize = PixelDensity::dpToPx( 17.f );
	editor->setFontSize( configuredSize );
	ui->update( Time::Zero );
	EXPECT_EQ( editor->getFontSize(), configuredSize );
	editor->reloadStyle( true, true, true, true, true );
	ui->update( Time::Zero );
	EXPECT_EQ( editor->getFontSize(), configuredSize );
	// Settings changes must also survive subsequent theme/style reloads.
	const Float changedSize = PixelDensity::dpToPx( 19.f );
	editor->setFontSize( changedSize );
	editor->reloadStyle( true, true, true, true, true );
	ui->update( Time::Zero );
	EXPECT_EQ( editor->getFontSize(), changedSize );
	eeDelete( editor );
}

UTEST( PixelDensityRegression, EditorLineNumberPaddingScalesExactlyOnce ) {
	DensityApplication fixture;
	auto* editor = UICodeEditor::New();
	editor->setParent( fixture.app.getUI() );
	editor->setLineNumberPadding( 3, 5 );
	EXPECT_EQ( editor->getLineNumberPaddingLeft(), 6.f );
	EXPECT_EQ( editor->getLineNumberPaddingRight(), 10.f );
	editor->setLineNumberPadding( 3, 5 );
	EXPECT_EQ( editor->getLineNumberPaddingLeft(), 6.f );
	EXPECT_EQ( editor->getLineNumberPaddingRight(), 10.f );
	EXPECT_EQ( editor->getLineNumberWidth(),
			   eeceil( editor->getLineNumberDigits() * editor->getGlyphWidth() + 16.f ) );
}

UTEST( PixelDensityRegression, EditorTextOriginSnapsWithFractionalPluginSpace ) {
	struct FractionalSpacePlugin : UICodeEditorPlugin {
		std::string getId() override { return "fractional-space"; }
		std::string getTitle() override { return ""; }
		std::string getDescription() override { return ""; }
		bool isReady() const override { return true; }
		void onRegister( UICodeEditor* editor ) override {
			editor->registerGutterSpace( this, 5.4f, 0 );
			editor->registerTopSpace( this, 26.6f, 0 );
		}
		void onUnregister( UICodeEditor* editor ) override {
			editor->unregisterGutterSpace( this );
			editor->unregisterTopSpace( this );
		}
	} plugin;
	DensityApplication fixture;
	auto* ui = fixture.app.getUI();
	auto* editor = UICodeEditor::New();
	editor->setParent( ui->getRoot() );
	editor->setPixelsSize( 400, 200 );
	editor->getDocument().textInput( "first\nsecond" );
	editor->registerPlugin( &plugin );
	ui->update( Time::Zero );

	const auto origin = editor->getScreenScroll();
	EXPECT_EQ( origin.x, std::round( origin.x ) );
	EXPECT_EQ( origin.y - editor->getScreenStart().y, 27.f );
	const auto secondLine = editor->getScreenPosition( { 1, 0 } ).getPosition();
	EXPECT_EQ( secondLine.y, origin.y + editor->getLineHeight() );
	EXPECT_TRUE( editor->resolveScreenPosition( secondLine ) == Doc::TextPosition( 1, 0 ) );
}

UTEST( PixelDensityRegression, DiffGuttersUsePhysicalGlyphWidthAndGrowWithLineNumbers ) {
	DensityApplication fixture;
	auto* diff = UIDiffView::New();
	diff->setParent( fixture.app.getUI() );
	for ( bool large : { false, true, false } ) {
		diff->loadFromPatch( large
								 ? "--- a/test\n+++ b/test\n@@ -100000,1 +100000,1 @@\n-old\n+new\n"
								 : "--- a/test\n+++ b/test\n@@ -1,1 +1,1 @@\n-old\n+new\n" );
		const int digits = large ? 6 : 5;
		EXPECT_EQ( diff->getEditor()->getPluginsGutterSpace(),
				   diff->getEditor()->getGlyphWidth() * ( digits * 2 + 1 ) );
		diff->setViewMode( UIDiffView::ViewMode::SideBySide );
		for ( auto* editor : { diff->getLeftEditor(), diff->getRightEditor() } ) {
			EXPECT_EQ( editor->getPluginsGutterSpace(), editor->getGlyphWidth() * digits );
			editor->setFontSize( 18 );
			EXPECT_EQ( editor->getPluginsGutterSpace(), editor->getGlyphWidth() * digits );
		}
		diff->setViewMode( UIDiffView::ViewMode::Unified );
	}
}

UTEST( PixelDensityRegression, DiffImagesUseNativePixelsAndOnlyShrinkToFit ) {
	DensityApplication fixture;
	fixture.app.getUI()->setThreadPool( ThreadPool::createShared( 2 ) );
	const std::string oldPath( Sys::getTempPath() + "eepp-diff-density-old.png" );
	const std::string newPath( Sys::getTempPath() + "eepp-diff-density-new.png" );
	// Odd dimensions expose rounding errors when undoing fractional pixel density.
	Image oldImage( 81, 51, 4, Color::Red );
	Image newImage( 81, 51, 4, Color::Blue );
	ASSERT_TRUE( oldImage.saveToFile( oldPath, Image::SaveType::PNG ) );
	ASSERT_TRUE( newImage.saveToFile( newPath, Image::SaveType::PNG ) );

	for ( Float density : { 1.f, 1.5f, 2.f } ) {
		PixelDensity::setPixelDensity( density );
		auto* diff = UIDiffView::New();
		diff->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		diff->setPixelsSize( 400, 200 );
		diff->loadFromFile( oldPath, newPath );
		auto* left = diff->getLeftImageViewer();
		auto* right = diff->getRightImageViewer();
		ASSERT_TRUE( left && right );
		const auto waitForImages = [&] {
			Clock clock;
			while ( ( !left->getImage()->getDrawable() || !right->getImage()->getDrawable() ) &&
					clock.getElapsedTime() < Seconds( 5 ) ) {
				SceneManager::instance()->update( Seconds( 1.f / 60.f ) );
				Sys::sleep( Milliseconds( 1 ) );
			}
			return left->getImage()->getDrawable() && right->getImage()->getDrawable();
		};
		ASSERT_TRUE( waitForImages() );
		for ( auto* viewer : { left, right } ) {
			EXPECT_EQ( 81.f, viewer->getImage()->getPixelsSize().x );
			EXPECT_EQ( 51.f, viewer->getImage()->getPixelsSize().y );
		}

		diff->setPixelsSize( 80, 100 );
		for ( auto* viewer : { left, right } ) {
			EXPECT_EQ( 40.f, viewer->getImage()->getPixelsSize().x );
			EXPECT_EQ( 25.f, viewer->getImage()->getPixelsSize().y );
		}
		diff->setPixelsSize( 400, 20 );
		for ( auto* viewer : { left, right } ) {
			EXPECT_EQ( 31.f, viewer->getImage()->getPixelsSize().x );
			EXPECT_EQ( 20.f, viewer->getImage()->getPixelsSize().y );
		}

		diff->setPixelsSize( 400, 200 );
		diff->setViewMode( UIDiffView::ViewMode::Unified );
		const auto viewers = diff->findAllByType<UIImageViewer>( UI_TYPE_IMAGE_VIEWER );
		ASSERT_EQ( size_t{ 3 }, viewers.size() );
		auto* visualDiff = viewers[2]->getImage();
		ASSERT_TRUE( visualDiff->getDrawable() );
		EXPECT_EQ( 81.f, visualDiff->getPixelsSize().x );
		EXPECT_EQ( 51.f, visualDiff->getPixelsSize().y );
		diff->setPixelsSize( 40, 100 );
		EXPECT_EQ( 40.f, visualDiff->getPixelsSize().x );
		EXPECT_EQ( 25.f, visualDiff->getPixelsSize().y );
		diff->setPixelsSize( 400, 200 );
		EXPECT_EQ( 81.f, visualDiff->getPixelsSize().x );
		EXPECT_EQ( 51.f, visualDiff->getPixelsSize().y );
		diff->setViewMode( UIDiffView::ViewMode::SideBySide );
		ASSERT_TRUE( waitForImages() );
		for ( auto* viewer : { left, right } ) {
			EXPECT_EQ( 81.f, viewer->getImage()->getPixelsSize().x );
			EXPECT_EQ( 51.f, viewer->getImage()->getPixelsSize().y );
		}
		eeDelete( diff );
	}
	FileSystem::fileRemove( oldPath );
	FileSystem::fileRemove( newPath );
}

UTEST( PixelDensityRegression, TableContainerPaddingAndOriginStayLogical ) {
	DensityApplication fixture;
	auto* table = eeNew( DensityWidgetTable, () );
	table->setParent( fixture.app.getUI() );
	table->unsetFlags( UI_AUTO_PADDING );
	table->setSize( 200, 100 );
	table->setPadding( Rectf( 3, 4, 5, 6 ) );
	EXPECT_TRUE( table->getContainerPadding() == Rectf( 3, 4, 5, 6 ) );
	EXPECT_EQ( table->getContainer()->getPosition().x, 3.f );
	EXPECT_EQ( table->getContainer()->getPosition().y, 4.f );
	EXPECT_EQ( table->getContainer()->getPixelsPosition().x, 6.f );
	EXPECT_EQ( table->getContainer()->getPixelsPosition().y, 8.f );
	unsigned char pixels[20 * 30 * 4] = {};
	auto texture = TextureFactory::instance()->loadFromPixels( pixels, 20, 30, 4 );
	auto skin = UISkin::New( "table-dpi-test" );
	skin->setStateDrawable( UIState::StateFlagNormal, NinePatch::New( texture, 2, 4, 6, 8, 2.f ) );
	table->setSkin( skin.get() );
	table->setFlags( UI_AUTO_PADDING );
	table->refreshSkinPadding();
	const Rectf expected = PixelDensity::pxToDp( skin->getBorderSize() ) + table->getPadding();
	EXPECT_TRUE( table->getContainerPadding() == expected );
	EXPECT_EQ( table->getContainer()->getPosition().x, expected.Left );
	EXPECT_EQ( table->getContainer()->getPosition().y, expected.Top );
}

UTEST( PixelDensityRegression, SideBySideDiffScalesEachEditorsFontOnce ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI()->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* diff = UIDiffView::New();
	diff->setViewMode( UIDiffView::ViewMode::SideBySide );
	diff->loadFromStrings( "old\n", "new\n" );
	diff->getLeftEditor()->setFontSize( 16 );
	EXPECT_EQ( 16.f, diff->getRightEditor()->getFontSize() );
	for ( Float density : { 2.f, 1.5f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( 16.f * density, diff->getLeftEditor()->getFontSize() );
		EXPECT_EQ( 16.f * density, diff->getRightEditor()->getFontSize() );
	}
	diff->getRightEditor()->setFontSize( 18 );
	EXPECT_EQ( 18.f, diff->getLeftEditor()->getFontSize() );
}

UTEST( PixelDensityRegression, ListBoxRemeasuresTextAfterFontReflow ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI()->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* list = UIListBox::New();
	list->setSize( 120, 72 );
	list->addListBoxItems( std::vector<String>( 12, "A list item wider than the viewport" ) );
	scene->update( Time::Zero );
	const auto width = list->getMaxTextWidth();
	ASSERT_GT( width, 120u );
	list->getHorizontalScrollBar()->setValue( 0.5f );
	scene->setPixelDensity( 2.f );
	EXPECT_GT( list->getMaxTextWidth(), width * 1.5f );
	EXPECT_EQ( 0.5f, list->getHorizontalScrollBar()->getValue() );
	scene->setPixelDensity( 1.f );
	EXPECT_EQ( width, list->getMaxTextWidth() );
}

UTEST( PixelDensityRegression, ProgressFillerAndSpriteAlignmentReflow ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI()->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* progress = UIProgressBar::New();
	progress->setSize( 200, 20 );
	progress->setPadding( { 4, 3, 4, 3 } );
	progress->setProgress( 50 );
	auto drawable = Sprite::New();
	drawable->addFrame( TextureFactory::instance()->createEmptyTexture( 20, 10 ) );
	auto* sprite = UISprite::New();
	sprite->setSprite( drawable );
	sprite->unsetFlags( UI_AUTO_SIZE );
	sprite->setHorizontalAlign( UI_HALIGN_CENTER );
	sprite->setSize( 100, 50 );
	auto* region = drawable->getCurrentTextureRegion();
	ASSERT_TRUE( region );
	scene->update( Time::Zero );
	for ( Float density : { 2.f, 1.5f, 1.f } ) {
		scene->setPixelDensity( density );
		EXPECT_EQ( 96.f * density, progress->getFiller()->getPixelsSize().x );
		EXPECT_EQ( 4.f * density, progress->getFiller()->getPixelsPosition().x );
		EXPECT_EQ( ( sprite->getPixelsSize().x - region->getPixelsSize().x ) / 2.f,
				   sprite->getAlignOffset().x );
	}
}

UTEST( PixelDensityRegression, ImageViewerKeepsPanAndZoomDuringReflow ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI()->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* viewer = UIImageViewer::New();
	viewer->setSize( 200, 100 );
	viewer->setAutoFitOnSizeChange( true );
	viewer->setUseNativeImageSize( true );
	auto* image = viewer->getImage();
	image->setDrawable( TextureFactory::instance()->createEmptyTexture( 20, 10 ) );
	image->setPixelsSize( 20, 10 );
	image->setPixelsPosition( 100, 48 );
	image->setScale( 2.f );
	scene->setPixelDensity( 2.f );
	EXPECT_TRUE( image->getPixelsSize() == Sizef( 20, 10 ) );
	EXPECT_TRUE( image->getPixelsPosition() == Vector2f( 200, 98 ) );
	EXPECT_TRUE( image->getScale() == Vector2f( 2, 2 ) );
	scene->setPixelDensity( 1.f );
	EXPECT_TRUE( image->getPixelsPosition() == Vector2f( 100, 48 ) );
}

UTEST( PixelDensityRegression, TableViewportAndSelectedPageReflow ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI()->setPixelDensity( 1.f );
	auto context = scene->makeCurrent();
	auto* table = UIWidgetTable::New();
	table->unsetFlags( UI_AUTO_PADDING );
	table->setSize( 200, 100 );
	table->setPadding( { 4, 3, 4, 3 } );
	table->setColumnsCount( 1 )->setRowHeight( 20 );
	table->setVerticalScrollMode( ScrollBarMode::AlwaysOff );
	table->setHorizontalScrollMode( ScrollBarMode::AlwaysOff );
	auto* row = UIWidgetTableRow::New();
	row->setParent( table->getContainer() );
	row->setColumn( 0, UIWidget::New() );
	table->add( row );

	auto* pager = UIViewPager::New();
	pager->setSize( 200, 100 );
	for ( int i = 0; i < 2; ++i )
		UIWidget::New()->setParent( pager );
	auto* pages = pager->getFirstChild()->asType<UINode>();
	int pageChanges = 0;
	pager->on( Event::OnPageChanged, [&]( const Event* ) { ++pageChanges; } );
	pager->setCurrentPage( 1, true );
	for ( Float density : { 2.f, 1.f } ) {
		scene->setPixelDensity( density );
		scene->update( Seconds( 1 ) );
		EXPECT_EQ( 192.f * density, table->getContainer()->getPixelsSize().x );
		EXPECT_EQ( 4.f * density, table->getContainer()->getPixelsPosition().x );
		EXPECT_EQ( 1, pager->getCurrentPage() );
		EXPECT_EQ( -200.f * density, pages->getPixelsPosition().x );
		EXPECT_EQ( 1, pageChanges );
	}
}

UTEST( UISceneDensity, ParentOwnedChildSizesSurviveDensityReflow ) {
	DensityApplication fixture;
	auto* scene = fixture.app.getUI();
	scene->setStyleSheet( "" );
	UITabWidget* tabs;
	UIWidget* page;
	UIWidget* first;
	UIWidget* last;
	{
		auto context = scene->makeCurrent();
		auto* root = scene->loadLayoutFromString( R"xml(
<vbox lw="mp" lh="mp">
	<TabWidget id="tabs" lw="mp" lh="0" lw8="1" />
	<Splitter lw="mp" lh="200dp" orientation="horizontal" splitter-partition="100dp">
		<vbox id="first" lw="0" lh="0" />
		<vbox id="last" lw="0" lh="0" />
	</Splitter>
</vbox>
		)xml" );
		tabs = root->find<UITabWidget>( "tabs" );
		// The tab widget owns its page's size policies; the page declares wrap_content.
		page = scene->loadLayoutFromString( R"xml(<vbox id="page" lw="mp" lh="wc" />)xml", tabs );
		tabs->add( "Page", page );
		first = root->find<UIWidget>( "first" );
		last = root->find<UIWidget>( "last" );
	}
	scene->update( Time::Zero );
	EXPECT_TRUE( page->getLayoutHeightPolicy() == SizePolicy::Fixed );
	EXPECT_TRUE( page->getPixelsSize() == tabs->getContainerNode()->getPixelsSize() );
	for ( Float density : { 1.f, 2.f, 1.25f } ) {
		scene->setPixelDensity( density );
		scene->update( Time::Zero );
		EXPECT_TRUE( page->getLayoutHeightPolicy() == SizePolicy::Fixed );
		EXPECT_TRUE( page->getPixelsSize() == tabs->getContainerNode()->getPixelsSize() );
		EXPECT_GT( first->getPixelsSize().getHeight(), 0.f );
		EXPECT_GT( last->getPixelsSize().getWidth(), 0.f );
	}
}
