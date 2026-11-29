#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_HAIKU || EE_PLATFORM == EE_PLATFORM_IOS || \
	EE_PLATFORM == EE_PLATFORM_ANDROID
#include "utest.hpp"
#include <array>
#include <ctime>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/uuid.hpp>

UTEST( SysProcess, inspectionReturnsCurrentProcessAndExactArgumentsWhenAvailable ) {
	using EE::System::Sys;
	const auto basic = Sys::getProcessInfo( Sys::getProcessID() );
	EXPECT_FALSE( basic.name.empty() );
	EXPECT_GT( basic.parentID, 0u );
	EXPECT_TRUE( basic.arguments.empty() );
	const auto full = Sys::getProcessInfo( Sys::getProcessID(), true );
	EXPECT_STREQ( basic.name.c_str(), full.name.c_str() );
	EXPECT_EQ( basic.parentID, full.parentID );
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_ANDROID
	EXPECT_FALSE( full.arguments.empty() );
#endif
	EXPECT_TRUE( Sys::getProcessInfo( 0, true ).name.empty() );
	EXPECT_EQ( Sys::getProcessInfo( 0, true ).parentID, 0u );
	EXPECT_TRUE(
		Sys::getProcessInfo( static_cast<EE::System::ProcessID>( -1 ), true ).arguments.empty() );
}

UTEST( SysProcess, workingDirectoryUsesTheProcessDirectory ) {
	using namespace EE::System;
	const auto cwd = Sys::getProcessWorkingDirectory( Sys::getProcessID() );
	ASSERT_FALSE( cwd.empty() );
	EXPECT_TRUE( FileSystem::getRealPath( cwd, true ) ==
				 FileSystem::getRealPath( FileSystem::getCurrentWorkingDirectory(), true ) );
	EXPECT_TRUE( Sys::getProcessWorkingDirectory( 0 ).empty() );
}

UTEST( SysProcess, strictLookupRequiresAnExecutableOrBareName ) {
	using namespace EE::System;
	const auto self = Sys::getProcessFilePath();
	ASSERT_FALSE( self.empty() );
	EXPECT_TRUE( Sys::which( self, {}, true ) == self );
	EXPECT_TRUE( Sys::which( "./example.exe", {}, true ).empty() );
	EXPECT_TRUE( Sys::which( FileSystem::getCurrentWorkingDirectory(), {}, true ).empty() );
}

#if EE_PLATFORM == EE_PLATFORM_WIN
UTEST( SysProcess, windowsEnvironmentResolvesCaseInsensitiveOverrides ) {
	using EE::String;
	using EE::System::Sys;
	constexpr std::string_view removed[]{ "systemroot" };
	const auto block =
		Sys::Windows::environment( { { "SYSTEMROOT", "caf\xC3\xA9" } }, false, removed );
	const auto expected = String( "SYSTEMROOT=caf\xC3\xA9" ).toWideString();
	EXPECT_TRUE( block == expected + std::wstring( 2, L'\0' ) );
	const char* key = "EEPP_UNIT_TEST_ENVIRONMENT";
	const auto previous = Sys::getEnv( key );
	ASSERT_TRUE( Sys::setEnv( key, "inherited" ) );
	const auto overridden =
		Sys::Windows::environment( { { "eepp_unit_test_environment", "caf\xC3\xA9" } } );
	constexpr std::string_view removedKey[]{ "eepp_unit_test_environment" };
	const auto erased = Sys::Windows::environment( {}, true, removedKey );
	EXPECT_TRUE( previous.empty() ? Sys::unsetEnv( key ) : Sys::setEnv( key, previous.c_str() ) );
	EXPECT_NE( overridden.find( String( "EEPP_UNIT_TEST_ENVIRONMENT=caf\xC3\xA9" ).toWideString() ),
			   std::wstring::npos );
	EXPECT_EQ( overridden.find( L"EEPP_UNIT_TEST_ENVIRONMENT=inherited" ), std::wstring::npos );
	EXPECT_EQ( erased.find( L"EEPP_UNIT_TEST_ENVIRONMENT=" ), std::wstring::npos );
}
#endif

UTEST( UUID, validatesCanonicalTextAcrossVersions ) {
	using EE::System::UUID;
	EXPECT_TRUE( UUID::isValidString( "19596D7A-C874-4D6B-8AB5-F7293E98A6CF" ) );
	EXPECT_TRUE( UUID::isValidString( "01a1e7e2-6b62-7b61-8b8d-91c9fec83be5" ) );
	EXPECT_FALSE( UUID::isValidString( "01a1e7e2-6b62-7b61-8b8d-91c9fec83be!" ) );
	EXPECT_FALSE( UUID::isValidString( "01a1e7e2-6b62-7b61-8b8d91c9fec83be55" ) );
	EXPECT_FALSE( UUID::fromString( "01a1e7e2-6b62-7b61-8b8d-91c9fec83be5" ).has_value() );
}

// getProcessCreationTime() is implemented on these platforms only; elsewhere it returns -1.
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_HAIKU
UTEST( SysProcess, creationTimeIsStableForTheSameProcess ) {
	using EE::System::Sys;
	// Process identity checks compare this value: it must not drift across a second boundary.
	const auto first = Sys::getProcessCreationTime( Sys::getProcessID() );
	ASSERT_GT( first, 0 );
#if EE_PLATFORM != EE_PLATFORM_HAIKU
	// Seconds since the epoch, no later than now (Haiku reports time since boot).
	EXPECT_LE( first, static_cast<EE::Int64>( std::time( nullptr ) ) );
#endif
	for ( int i = 0; i < 25; ++i ) {
		Sys::sleep( EE::System::Milliseconds( 50 ) );
		EXPECT_EQ( Sys::getProcessCreationTime( Sys::getProcessID() ), first );
	}
	EXPECT_EQ( Sys::getProcessCreationTime( static_cast<EE::System::ProcessID>( -1 ) ), -1 );
}
#endif

UTEST( SysProcess, cryptographicRandomnessUsesCallerStorageAndRejectsInvalidInput ) {
	using EE::System::Sys;
	std::array<unsigned char, 32> bytes{};
	ASSERT_TRUE( Sys::getRandomBytes( bytes.data(), bytes.size() ) );
	bool nonzero = false;
	for ( auto byte : bytes )
		nonzero |= byte != 0;
	EXPECT_TRUE( nonzero );
	EXPECT_TRUE( Sys::getRandomBytes( nullptr, 0 ) );
	EXPECT_FALSE( Sys::getRandomBytes( nullptr, 1 ) );
}

#endif
