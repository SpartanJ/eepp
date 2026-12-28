#ifndef EE_WINDOW_PLATFORM_MACOS_PLATFORMHELPER_HPP
#define EE_WINDOW_PLATFORM_MACOS_PLATFORMHELPER_HPP

#include <eepp/config.hpp>
#include <eepp/math/rect.hpp>
#include <functional>
#include <string>

namespace EE { namespace Window { namespace Private {

class ApplicationReopenHandler {
  public:
	static bool setCallback( std::function<bool()> callback );
};

class WindowVisibility {
  public:
	static bool deferHide( void* window, Uint32 windowId, void ( *complete )( Uint32 ),
						   bool requestNativeExit = true );

	static void cancelHide( void* window );
};

bool setNativeScrollMomentumEnabled( bool enabled );

/** Calls wake, from another thread, when the process receives SIGINT or SIGTERM. SDL only takes note
 * of them until it pumps events, and signals do not interrupt the native wait. */
void wakeOnTerminationSignals( void ( *wake )() );

std::string getPersistentDisplayId( const Math::Rect& bounds );

Float getSystemUIFontSize();

Math::Sizeu getNativeDisplayPixelSize( const Math::Rect& bounds );

Float getPhysicalDisplayDPI( const Math::Rect& bounds );

Float getDisplayBackingScale( const Math::Rect& bounds );

Float getBackingDisplayDPI( const Math::Rect& bounds, Float windowBackingScale,
							Float* diagonalInches = nullptr );

bool setWindowTitleBarSeparatorVisible( void* window, bool visible );

bool setWindowTitleBarColor( void* window, Uint8 red, Uint8 green, Uint8 blue );

}}} // namespace EE::Window::Private

#endif // EE_WINDOW_PLATFORM_MACOS_PLATFORMHELPER_HPP
