#include "traybackend.hpp"
#ifdef EE_SYSTRAY_SNI
#include "platform/sni/snisession.hpp"
#endif
#ifdef EE_SYSTRAY_XEMBED
#include "platform/xembed/xembedsession.hpp"
#endif
#if EE_PLATFORM == EE_PLATFORM_WIN
#include "platform/windows/win32session.hpp"
#elif EE_PLATFORM == EE_PLATFORM_MACOS
#include "platform/macos/cocoasession.hpp"
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
#include "platform/haiku/haikusession.hpp"
#endif
#include <eepp/window/runtime.hpp>

namespace EE::System::SystemTray::Private {

TrayBackends::Factory TrayBackends::sFactory;

TrayBackends::Candidates
TrayBackends::candidates( [[maybe_unused]] TrayBackendPreference preference ) {
	Candidates result;
	// Offscreen runtimes, used by tests and automation, must not put icons on the desktop.
	if ( !sFactory && Window::Runtime::isOffscreen() )
		return result;
#if EE_PLATFORM == EE_PLATFORM_WIN
	result.push_back( TrayBackend::Win32 );
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	result.push_back( TrayBackend::Cocoa );
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	result.push_back( TrayBackend::Haiku );
#else
#ifdef EE_SYSTRAY_SNI
	if ( preference != TrayBackendPreference::XEmbed )
		result.push_back( TrayBackend::StatusNotifierItem );
#endif
#ifdef EE_SYSTRAY_XEMBED
	if ( preference != TrayBackendPreference::StatusNotifierItem )
		result.push_back( TrayBackend::XEmbed );
#endif
#endif
	return result;
}

std::unique_ptr<TrayBackendSession>
TrayBackends::create( TrayBackend backend, std::shared_ptr<IconLink> link, Uint64 epoch,
					  std::shared_ptr<const IconSnapshot> snapshot ) {
	if ( sFactory )
		return sFactory( backend, std::move( link ), epoch, std::move( snapshot ) );
	switch ( backend ) {
#ifdef EE_SYSTRAY_SNI
		case TrayBackend::StatusNotifierItem:
			return std::make_unique<SniSession>( std::move( link ), epoch, std::move( snapshot ) );
#endif
#ifdef EE_SYSTRAY_XEMBED
		case TrayBackend::XEmbed:
			return std::make_unique<XEmbedSession>( std::move( link ), epoch,
													std::move( snapshot ) );
#endif
#if EE_PLATFORM == EE_PLATFORM_WIN
		case TrayBackend::Win32:
			return std::make_unique<Win32Session>( std::move( link ), epoch,
												   std::move( snapshot ) );
#elif EE_PLATFORM == EE_PLATFORM_MACOS
		case TrayBackend::Cocoa:
			return std::make_unique<CocoaSession>( std::move( link ), epoch,
												   std::move( snapshot ) );
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
		case TrayBackend::Haiku:
			return std::make_unique<HaikuSession>( std::move( link ), epoch,
												   std::move( snapshot ) );
#endif
		default:
			return nullptr;
	}
}

void TrayBackends::setFactory( Factory factory ) {
	sFactory = std::move( factory );
}

bool TrayBackends::recovers( TrayBackend backend ) {
	// The session bus may start or come back later; an X server that is missing or gone stays
	// so for this process.
	return backend == TrayBackend::StatusNotifierItem;
}

bool ConnectGate::enter( const std::function<bool()>& cancelled ) {
	std::unique_lock lock( mMutex );
	mChanged.wait( lock, [&] { return !mBusy || cancelled(); } );
	if ( cancelled() )
		return false;
	mBusy = true;
	return true;
}

void ConnectGate::leave() {
	{
		std::lock_guard lock( mMutex );
		mBusy = false;
	}
	mChanged.notify_all();
}

void ConnectGate::wake() {
	// Under the lock: a waiter between its check and its wait cannot miss this.
	std::lock_guard lock( mMutex );
	mChanged.notify_all();
}

} // namespace EE::System::SystemTray::Private
