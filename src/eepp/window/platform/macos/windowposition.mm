#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_MACOS

#include "windowposition.hpp"
#import <AppKit/AppKit.h>
#import <objc/runtime.h>

namespace EE::Window::Private {

namespace {

NSRect constrainBorderlessFrame( id window, SEL selector, NSRect frame, NSScreen* screen ) {
	if ( !( static_cast<NSWindow*>( window ).styleMask & NSWindowStyleMaskTitled ) )
		return frame;

	// Titled windows still use the original native constraint, including when KVO adds a
	// subclass above SDL's class. Skip classes inheriting our override to avoid recursion.
	Class original = object_getClass( window );
	while ( class_getMethodImplementation( original, selector ) ==
			reinterpret_cast<IMP>( constrainBorderlessFrame ) )
		original = class_getSuperclass( original );
	using ConstrainFrame = NSRect ( * )( id, SEL, NSRect, NSScreen* );
	return reinterpret_cast<ConstrainFrame>( class_getMethodImplementation( original, selector ) )(
		window, selector, frame, screen );
}

} // namespace

void WindowPosition::allowOffscreen( void* window ) {
	NSWindow* native = static_cast<NSWindow*>( window );
	if ( !native || ( native.styleMask & NSWindowStyleMaskTitled ) )
		return;

	// Add the inherited method to SDL's native class, preserving its focus, drag-and-drop
	// and context behavior. Do not change the instance's class: NSWindow keeps KVO observer
	// registrations tied to that class, and SDL removes its visibility observer at teardown.
	// The method is installed once per native class; later windows share it without state.
	const SEL selector = @selector( constrainFrameRect:toScreen: );
	Class type = object_getClass( native );
	class_addMethod( type, selector, reinterpret_cast<IMP>( constrainBorderlessFrame ),
					 method_getTypeEncoding( class_getInstanceMethod( type, selector ) ) );
}

} // namespace EE::Window::Private

#endif
