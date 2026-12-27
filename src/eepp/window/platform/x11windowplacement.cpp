#include "x11windowplacement.hpp"
#include <eepp/config.hpp>

#if ( EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD ) && \
	__has_include( <X11/Xlib.h> ) && __has_include( <X11/Xutil.h> )
#define EE_HAS_X11_WINDOW_PLACEMENT
#include <algorithm>
#include <chrono>
#include <eepp/window/draganddrop/x11errorscope.hpp>
#include <eepp/window/draganddrop/x11library.hpp>
#include <optional>
#include <thread>
#include <vector>
#define Time X11NativeTime
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#undef Time
#endif

namespace EE { namespace Window { namespace Private {

#ifdef EE_HAS_X11_WINDOW_PLACEMENT

namespace {

/** A window manager that never answers delays the window by this much. */
constexpr auto FrameExtentsTimeout = std::chrono::milliseconds( 50 );

struct X11Functions {
	X11Library library;
	decltype( &::XSetErrorHandler ) XSetErrorHandler{};
	decltype( &::XSync ) XSync{};
	decltype( &::XInternAtom ) XInternAtom{};
	decltype( &::XGetWindowProperty ) XGetWindowProperty{};
	decltype( &::XDeleteProperty ) XDeleteProperty{};
	decltype( &::XSendEvent ) XSendEvent{};
	decltype( &::XGetWMNormalHints ) XGetWMNormalHints{};
	decltype( &::XSetWMNormalHints ) XSetWMNormalHints{};
	decltype( &::XMoveWindow ) XMoveWindow{};
	decltype( &::XFree ) XFree{};

	bool load() {
		if ( !library.load() )
			return false;
		const auto function = [this]( auto& target, const char* name ) {
			target = library.loadFunction<std::remove_reference_t<decltype( target )>>( name );
			return target != nullptr;
		};
		return function( XSetErrorHandler, "XSetErrorHandler" ) && function( XSync, "XSync" ) &&
			   function( XInternAtom, "XInternAtom" ) &&
			   function( XGetWindowProperty, "XGetWindowProperty" ) &&
			   function( XDeleteProperty, "XDeleteProperty" ) &&
			   function( XSendEvent, "XSendEvent" ) &&
			   function( XGetWMNormalHints, "XGetWMNormalHints" ) &&
			   function( XSetWMNormalHints, "XSetWMNormalHints" ) &&
			   function( XMoveWindow, "XMoveWindow" ) && function( XFree, "XFree" );
	}

	/** Reads a property of 32 bit items, which Xlib returns as longs. */
	std::vector<unsigned long> property( Display* display, ::Window window, Atom name,
										 Atom type ) const {
		Atom actualType = 0;
		int format = 0;
		unsigned long count = 0, remaining = 0;
		unsigned char* data = nullptr;
		std::vector<unsigned long> values;
		if ( XGetWindowProperty( display, window, name, 0, 1024, False, type, &actualType, &format,
								 &count, &remaining, &data ) == Success &&
			 data && actualType == type && format == 32 ) {
			const auto* items = reinterpret_cast<const unsigned long*>( data );
			values.assign( items, items + count );
		}
		if ( data )
			XFree( data );
		return values;
	}

	/** The left and top borders that the window manager will add to an unmapped window. */
	Math::Vector2i frameOffset( Display* display, ::Window window ) const {
		const auto root = DefaultRootWindow( display );
		const auto request = XInternAtom( display, "_NET_REQUEST_FRAME_EXTENTS", False );
		const auto extents = XInternAtom( display, "_NET_FRAME_EXTENTS", False );
		const auto supported =
			property( display, root, XInternAtom( display, "_NET_SUPPORTED", False ), XA_ATOM );
		if ( std::find( supported.begin(), supported.end(), request ) == supported.end() )
			return {};
		// The value from the last time the window was mapped may be out of date.
		XDeleteProperty( display, window, extents );
		XEvent event{};
		event.xclient.type = ClientMessage;
		event.xclient.window = window;
		event.xclient.message_type = request;
		event.xclient.format = 32;
		XSendEvent( display, root, False, SubstructureNotifyMask | SubstructureRedirectMask,
					&event );
		const auto deadline = std::chrono::steady_clock::now() + FrameExtentsTimeout;
		do {
			const auto sides = property( display, window, extents, XA_CARDINAL );
			if ( sides.size() == 4 )
				return { static_cast<int>( sides[0] ), static_cast<int>( sides[2] ) };
			std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
		} while ( std::chrono::steady_clock::now() < deadline );
		return {};
	}
};

} // namespace

void setX11InitialPosition( void* nativeDisplay, unsigned long window,
							const Math::Vector2i& position ) {
	static X11Functions x11;
	static const bool loaded = x11.load();
	if ( !loaded || !nativeDisplay || !window )
		return;
	auto* display = static_cast<Display*>( nativeDisplay );
	XErrorScope errors( x11, display );
	// The hint places the outer corner of the frame, as the window has the default gravity.
	const auto outer = position - x11.frameOffset( display, window );
	XSizeHints hints{};
	long supplied = 0;
	x11.XGetWMNormalHints( display, window, &hints, &supplied );
	hints.flags |= USPosition;
	hints.x = outer.x;
	hints.y = outer.y;
	x11.XSetWMNormalHints( display, window, &hints );
	x11.XMoveWindow( display, window, outer.x, outer.y );
}

#else

void setX11InitialPosition( void*, unsigned long, const Math::Vector2i& ) {}

#endif

}}} // namespace EE::Window::Private
