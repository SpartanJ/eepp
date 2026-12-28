#include <eepp/window/backend/SDL3/base.hpp>

#ifdef EE_BACKEND_SDL3

#include <eepp/window/backend/SDL3/x11transparency.hpp>

#if defined( EE_X11_PLATFORM ) && __has_include( <X11/Xlib.h> ) && __has_include( <X11/Xatom.h> )
// Include Xlib before graphics/window headers introduce eepp's classes with similar names.
#define Time X11NativeTime
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#if __has_include( <X11/extensions/Xrender.h> )
#include <X11/extensions/Xrender.h>
#define EE_HAS_XRENDER_TRANSPARENCY
#endif
#undef Time
#undef None
#undef Status
#include <cstdio>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>
#include <memory>

namespace EE { namespace Window { namespace Backend { namespace SDL3 {

using namespace EE::System;

bool X11Transparency::configure( SDL_Window* window ) {
	const auto props = SDL_GetWindowProperties( window );
	auto* display = static_cast<::Display*>(
		SDL_GetPointerProperty( props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr ) );
	const auto xid = static_cast<::Window>(
		SDL_GetNumberProperty( props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0 ) );
	if ( !display || !xid )
		return false;

	// SDL already selected the visual. Inspect the actual X11 window, not the display
	// mode returned by SDL_GetWindowPixelFormat(). Load X11 optionally, as our drag
	// backend does, so no new link-time dependency is introduced.
	static const std::unique_ptr<void, decltype( &Sys::unloadObject )> x11(
		Sys::loadObject( "libX11.so.6", false ), Sys::unloadObject );
	if ( !x11 ) {
		Log::warning( "Unable to verify X11 native transparency" );
		return true;
	}
	const auto getAttributes = reinterpret_cast<decltype( &::XGetWindowAttributes )>(
		Sys::loadFunction( x11.get(), "XGetWindowAttributes", false ) );
	const auto intern = reinterpret_cast<decltype( &::XInternAtom )>(
		Sys::loadFunction( x11.get(), "XInternAtom", false ) );
	const auto changeProperty = reinterpret_cast<decltype( &::XChangeProperty )>(
		Sys::loadFunction( x11.get(), "XChangeProperty", false ) );
	const auto flush =
		reinterpret_cast<decltype( &::XFlush )>( Sys::loadFunction( x11.get(), "XFlush", false ) );
	const auto selectionOwner = reinterpret_cast<decltype( &::XGetSelectionOwner )>(
		Sys::loadFunction( x11.get(), "XGetSelectionOwner", false ) );
	const auto screenNumber = reinterpret_cast<decltype( &::XScreenNumberOfScreen )>(
		Sys::loadFunction( x11.get(), "XScreenNumberOfScreen", false ) );

	if ( intern && changeProperty && flush ) {
		// SDL 3.4.22 requests bypass=1 for normal windows, including transparent ones.
		// Override only this window, not SDL's global hint or the user's compositor.
		const unsigned long bypass = 2;
		const Atom atom = intern( display, "_NET_WM_BYPASS_COMPOSITOR", False );
		changeProperty( display, xid, atom, XA_CARDINAL, 32, PropModeReplace,
						reinterpret_cast<const unsigned char*>( &bypass ), 1 );
		flush( display );
	}

	XWindowAttributes attrs{};
	if ( !getAttributes || !getAttributes( display, xid, &attrs ) ) {
		Log::warning( "Unable to query the X11 visual for a transparent window" );
		return true;
	}

#ifdef EE_HAS_XRENDER_TRANSPARENCY
	// XRender registers display-lifetime extension hooks in Xlib. Retain the library
	// until process shutdown, rather than unloading it while the SDL display is live.
	static const std::unique_ptr<void, decltype( &Sys::unloadObject )> xrender(
		Sys::loadObject( "libXrender.so.1", false ), Sys::unloadObject );
	if ( xrender ) {
		const auto findFormat = reinterpret_cast<decltype( &::XRenderFindVisualFormat )>(
			Sys::loadFunction( xrender.get(), "XRenderFindVisualFormat", false ) );
		const auto* format = findFormat ? findFormat( display, attrs.visual ) : nullptr;
		if ( format && ( format->type != PictTypeDirect || !format->direct.alphaMask ) ) {
			Log::error( "The X11 native window visual has no alpha channel" );
			return false;
		}
		if ( !format )
			Log::warning( "Unable to verify the XRender alpha mask" );
	} else {
		Log::warning( "XRender unavailable; native alpha mask not verified" );
	}

#else
	Log::warning( "XRender headers unavailable; native alpha mask not verified" );
#endif

	if ( selectionOwner && screenNumber && intern && attrs.screen ) {
		char selection[48];
		std::snprintf( selection, sizeof( selection ), "_NET_WM_CM_S%d",
					   screenNumber( attrs.screen ) );
		const Atom compositor = intern( display, selection, True );
		if ( !compositor || !selectionOwner( display, compositor ) )
			Log::warning( "No X11 compositor owns %s; native transparency may not be visible",
						  selection );
	}
	return true;
}

}}}} // namespace EE::Window::Backend::SDL3

#else

#include <eepp/system/log.hpp>

namespace EE { namespace Window { namespace Backend { namespace SDL3 {

using namespace EE::System;

bool X11Transparency::configure( SDL_Window* ) {
	Log::warning( "X11 headers unavailable; native transparency cannot be verified" );
	return true;
}

}}}} // namespace EE::Window::Backend::SDL3

#endif

#endif
