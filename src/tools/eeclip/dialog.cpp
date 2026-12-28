#include "dialog.hpp"
#include "placement.hpp"

#include <algorithm>
#include <cmath>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/window.hpp>
#include <utility>

namespace EEClip {

using namespace EE::Math;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::Window;

namespace {

constexpr Uint32 FitTimer = 0x65656346;

constexpr const char* StyleSheet = R"css(
	.eeclip-note { font-size: 11dp; margin-top: 2dp; color: light-dark(#475163, #aeb8c7); }
	.eeclip-dialog { padding: 12dp; }
	.eeclip-row { margin-top: 10dp; }
)css";

} // namespace

Dialog::Dialog( UIApplication& app, const String& title, std::optional<Sizei> size ) : mApp( app ) {
	const auto& main = *app.getWindow();
	auto screenSize = size ? toScreen( main, *size ) : Sizei( 1, 1 );
	if ( size ) {
		const auto area = usableArea( main.getPosition() );
		screenSize.x = std::min( screenSize.x, area.getWidth() * 9 / 10 );
		screenSize.y = std::min( screenSize.y, area.getHeight() * 9 / 10 );
	}
	WindowSettings settings( screenSize.getWidth(), screenSize.getHeight(), title.toUtf8(),
							 WindowStyle::Titlebar | WindowStyle::Hidden |
								 ( size ? WindowStyle::Resize : 0u ) );
	const auto& info = *main.getWindowInfo();
	settings.Icon = info.WindowConfig.Icon;
	mWindow = UIWindow::NewInApplicationWindow( app, settings, UIWindow::SIMPLE_LAYOUT, {},
												info.ContextConfig );
	if ( !mWindow )
		return;
	const auto context = scene().makeCurrent();
	scene().setTranslator( app.getUI()->getTranslator() );
	scene().combineStyleSheet( StyleSheet );
	mWindow->setKeyBindingCommand( "closeWindow", [this] { hide(); } );
	mWindow->getKeyBindings().addKeybind( { KEY_ESCAPE }, "closeWindow" );
	scene().getWindow()->setCloseRequestCallback( [this]( EE::Window::Window* ) {
		hide();
		return false;
	} );
}

Dialog::~Dialog() {
	if ( mWindow )
		scene().getWindow()->setCloseRequestCallback( {} );
}

UISceneNode& Dialog::scene() const {
	return *mWindow->getUISceneNode();
}

UIWidget* Dialog::load( const std::string& layout ) {
	const auto context = scene().makeCurrent();
	mContent = scene().loadLayoutFromString( layout, mWindow->getContainer() );
	// The content can grow and wrap while the window is open.
	mContent->on( Event::OnSizeChange, [this]( const Event* ) {
		if ( mVisible )
			mWindow->debounce(
				[this] {
					// SDL raises the windows of a fixed size that it resizes on X11, above the one with
					// the focus.
					EE::Window::Window* focused = nullptr;
					Engine::instance()->forEachWindow( [&focused]( EE::Window::Window* window ) {
						if ( window->hasInputFocus() )
							focused = window;
					} );
					if ( fit() && focused )
						focused->raise();
				},
				Time::Zero, FitTimer );
	} );
	fit();
	return mContent;
}

bool Dialog::fit() {
	scene().updateDirtyStyles();
	scene().updateDirtyLayouts();
	if ( !mContent )
		return false;
	auto* host = scene().getWindow();
	const auto scale = host->getScale() > 0 ? host->getScale() : 1.f;
	const auto& pixels = mContent->getPixelsSize();
	const Sizei size( std::ceil( pixels.getWidth() / scale ),
					  std::ceil( pixels.getHeight() / scale ) );
	if ( host->getSizeInScreenCoordinates() == size )
		return false;
	host->setMinimumSize( size.getWidth(), size.getHeight() );
	host->setSize( size.getWidth(), size.getHeight() );
	return true;
}

void Dialog::show( std::string_view activationToken ) {
	auto* host = scene().getWindow();
	if ( !std::exchange( mVisible, true ) ) {
		const auto context = scene().makeCurrent();
		// It opens at its final size, also if the content changed while hidden.
		fit();
		// The display it was on may be gone.
		if ( mPosition && usableArea( *mPosition ).contains( *mPosition ) ) {
			host->setPosition( mPosition->x, mPosition->y );
		} else {
			const auto* main = mApp.getWindow();
			centerIn( *host,
					  usableArea( main->getPosition() + main->getInput()->queryMousePos() ) );
		}
		mWindow->setFocus();
		host->show();
	}
	host->activate( activationToken );
}

void Dialog::hide() {
	if ( !std::exchange( mVisible, false ) )
		return;
	auto* host = scene().getWindow();
	mPosition = host->getPosition();
	host->hide();
	if ( mOnHide )
		mOnHide();
}

} // namespace EEClip
