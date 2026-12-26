// PulseAudio includes <sys/param.h>, whose BSD macro collides with Sys::PlatformType::BSD.
#include <eepp/system/sys.hpp>

#include "pulseapi.hpp"

namespace EE::SystemAudio::Private {

PulseApi::~PulseApi() {
	if ( mLibrary )
		System::Sys::unloadObject( mLibrary );
}

std::string PulseApi::load() {
	mLibrary = System::Sys::loadObject( "libpulse.so.0", false );
	if ( !mLibrary )
		return "Cannot load libpulse.so.0. Install the PulseAudio client runtime.";

#define EE_PULSE_LOAD( name )                  \
	name = reinterpret_cast<decltype( name )>( \
		System::Sys::loadFunction( mLibrary, "pa_" #name, false ) );
#define EE_PULSE_REQUIRE( name ) \
	EE_PULSE_LOAD( name )        \
	if ( !name )                 \
		return "Missing required libpulse symbol pa_" #name;
	EE_PULSE_CORE( EE_PULSE_REQUIRE )
	EE_PULSE_OPTIONAL( EE_PULSE_LOAD )
	canMeter = true;
#define EE_PULSE_LOAD_METER( name ) \
	EE_PULSE_LOAD( name )           \
	canMeter &= name != nullptr;
	EE_PULSE_METERS( EE_PULSE_LOAD_METER )
#undef EE_PULSE_LOAD_METER
#undef EE_PULSE_REQUIRE
#undef EE_PULSE_LOAD
	return {};
}

} // namespace EE::SystemAudio::Private
