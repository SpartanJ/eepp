#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD

#include "waylandactivation.hpp"

#ifdef EE_HAS_WAYLAND_DRAG_SOURCE

#include <cstring>
#include <string>

namespace EE { namespace Window { namespace Private {

namespace {

// Object argument types are not needed to marshal requests.
const wl_interface* const NoTypes[] = { nullptr, nullptr };

const wl_interface TokenInterface = { "xdg_activation_token_v1", 1, 0, nullptr, 0, nullptr };

const wl_interface* const TokenTypes[] = { &TokenInterface };

const wl_message ActivationRequests[] = {
	{ "destroy", "", const_cast<const wl_interface**>( NoTypes ) },
	{ "get_activation_token", "n", const_cast<const wl_interface**>( TokenTypes ) },
	{ "activate", "so", const_cast<const wl_interface**>( NoTypes ) } };

const wl_interface ActivationInterface = { "xdg_activation_v1", 1, 3,
										   ActivationRequests,	0, nullptr };

constexpr uint32_t ActivationDestroy = 0;
constexpr uint32_t ActivationActivate = 2;

} // namespace

bool WaylandActivation::isGlobal( const char* interface ) {
	return std::strcmp( interface, ActivationInterface.name ) == 0;
}

void* WaylandActivation::bind( WaylandLibrary& library, wl_registry* registry, uint32_t name ) {
	return library.bind<void>( registry, name, &ActivationInterface, 1 );
}

void WaylandActivation::destroy( WaylandLibrary& library, void* activation ) {
	if ( activation )
		library.destroy( activation, ActivationDestroy );
}

void WaylandActivation::activate( WaylandLibrary& library, void* activation, void* surface,
								  std::string_view token ) {
	const std::string terminated( token );
	library.request( activation, ActivationActivate, terminated.c_str(), surface );
}

}}} // namespace EE::Window::Private

#endif

#endif
