#include "../../../tools/eeclip/autostart.hpp"
#include "../utest.hpp"
#include "../vfs_test_utils.hpp"

#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>

using namespace EE;
using namespace EE::System;
using namespace EEClip;

UTEST( EEClipAutostart, quotesTheProgram ) {
	EXPECT_STDSTREQ( Autostart::execLine( "/opt/my apps/eeclip", "--tray" ),
					 "Exec=\"/opt/my apps/eeclip\" --tray" );
	EXPECT_STDSTREQ( Autostart::execLine( R"(/a$b`c"d\e%f)", "--tray" ),
					 R"(Exec="/a\\$b\\`c\\"d\\\\e%%f" --tray)" );
}

#if EE_PLATFORM == EE_PLATFORM_LINUX
UTEST( EEClipAutostart, addsAndRemovesTheEntry ) {
	vfstest::TempDir config;
	const char* previous = getenv( "XDG_CONFIG_HOME" );
	const std::string saved = previous ? previous : "";
	setenv( "XDG_CONFIG_HOME", config.path.c_str(), 1 );
	const auto entry = Sys::getConfigPath( "autostart" ) + "/eeclip.desktop";
	EXPECT_TRUE( entry.starts_with( config.path ) );
	if ( entry.starts_with( config.path ) ) {
		EXPECT_FALSE( Autostart::isEnabled() );
		EXPECT_TRUE( Autostart::setEnabled( false ) );
		EXPECT_TRUE( Autostart::setEnabled( true ) );
		EXPECT_TRUE( Autostart::isEnabled() );
		EXPECT_TRUE( FileSystem::fileWrite( entry, "[Desktop Entry]\nHidden=true\n" ) );
		EXPECT_FALSE( Autostart::isEnabled() );
		EXPECT_TRUE( Autostart::setEnabled( false ) );
		EXPECT_FALSE( FileSystem::fileExists( entry ) );
	}
	if ( previous )
		setenv( "XDG_CONFIG_HOME", saved.c_str(), 1 );
	else
		unsetenv( "XDG_CONFIG_HOME" );
}
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_HAIKU
UTEST( EEClipAutostart, addsAndRemovesTheEntry ) {
	vfstest::TempDir home;
	const std::string saved = Sys::getEnv( "HOME" );
	setenv( "HOME", home.path.c_str(), 1 );
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const auto entry = home.path + "/Library/LaunchAgents/dev.ensoft.eeclip.plist";
#else
	const auto entry = home.path + "/config/settings/boot/launch/eeclip";
#endif
	EXPECT_FALSE( Autostart::isEnabled() );
	EXPECT_TRUE( Autostart::setEnabled( false ) );
	EXPECT_TRUE( Autostart::setEnabled( true ) );
	EXPECT_TRUE( Autostart::isEnabled() );
	EXPECT_TRUE( Autostart::setEnabled( true ) );
	EXPECT_TRUE( FileSystem::fileExists( entry ) );
#if EE_PLATFORM == EE_PLATFORM_MACOS
	EXPECT_EQ( system( ( "plutil -lint -s '" + entry + "'" ).c_str() ), 0 );
#endif
	EXPECT_TRUE( Autostart::setEnabled( false ) );
	EXPECT_FALSE( FileSystem::fileExists( entry ) );
	setenv( "HOME", saved.c_str(), 1 );
}
#endif
