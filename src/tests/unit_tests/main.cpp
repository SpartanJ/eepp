#include "utest.h"

#include <cstdlib>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/uiapplication.hpp>

#if EE_PLATFORM == EE_PLATFORM_MACOS
#include <string_view>

static bool runsFullSuite( int argc, char* argv[] ) {
	constexpr std::string_view filterPrefix = "--filter=";
	std::string_view filter = "*";
	for ( int i = 1; i < argc; ++i ) {
		const std::string_view argument = argv[i];
		if ( argument.starts_with( filterPrefix ) )
			filter = argument.substr( filterPrefix.size() );
	}
	return !filter.empty() && filter.find_first_not_of( '*' ) == std::string_view::npos;
}
#endif

UTEST_STATE();

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	// Packaging checks need to exercise launchers whose cwd differs from the executable path.
	if ( const char* cwd = std::getenv( "EEPP_TEST_RESOURCE_CWD" ) )
		EE::System::FileSystem::changeWorkingDirectory( cwd );
	else
		EE::System::FileSystem::changeWorkingDirectory( EE::System::Sys::getProcessPath() );
	// Keep native rendering while isolating automatic PRIMARY publication from the desktop.
	EE::System::Sys::setEnv( "EEPP_DISABLE_NATIVE_PRIMARY_SELECTION", "1" );

	// The suite usually runs while the desktop is in use: no test can show a window, whatever style
	// it asks for. Tests that need a visible one are skipped, unless EEPP_WINDOW_HIDDEN=0 is set.
	if ( !std::getenv( "EEPP_WINDOW_HIDDEN" ) )
		EE::System::Sys::setEnv( "EEPP_WINDOW_HIDDEN", "1" );

#if EE_PLATFORM == EE_PLATFORM_MACOS
	// Temporary workaround for accelerated Cocoa OpenGL context churn, which can stall the
	// desktop even when SDL successfully destroys the contexts. The longer-term fix is to
	// reuse windows and GL contexts across compatible groups of rendering tests.
	if ( !std::getenv( "EEPP_FORCE_SOFTWARE_RENDERING" ) && runsFullSuite( argc, argv ) )
		EE::System::Sys::setEnv( "EEPP_FORCE_SOFTWARE_RENDERING", "1" );
#endif

	EE::UI::UIApplication::setSystemFontsEnabledByDefault( false );
	return utest_main( argc, argv );
}
