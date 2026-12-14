#include "utest.hpp"
#include <eepp/system/filesystem.hpp>
#if defined( EE_PLATFORM_POSIX )
#include <sys/stat.h>
#include <unistd.h>
#endif
using namespace EE::System;

UTEST( FileSystem, privateTempDirectoryAndAtomicReplacement ) {
	struct Directory {
		std::string path{ FileSystem::createTempDirectory( "eepp-atomic-" ) };
		~Directory() {
			if ( !path.empty() )
				FileSystem::dirRemoveAll( path );
		}
	} directory;
	ASSERT_FALSE( directory.path.empty() );
	EXPECT_TRUE( FileSystem::isDirectory( directory.path ) );
#if defined( EE_PLATFORM_POSIX )
	struct stat info{};
	ASSERT_EQ( stat( directory.path.c_str(), &info ), 0 );
	EXPECT_EQ( info.st_mode & 0777u, 0700u );
#endif
	const auto path = directory.path + "/record";
	ASSERT_TRUE( FileSystem::fileWriteAtomic( path, "old" ) );
#if defined( EE_PLATFORM_POSIX )
	ASSERT_EQ( chmod( path.c_str(), 0600 ), 0 );
#endif
	const std::string replacement( "new\0record", 10 );
	ASSERT_TRUE( FileSystem::fileWriteAtomic( path, replacement, true ) );
	std::string data;
	ASSERT_TRUE( FileSystem::fileGet( path, data ) );
	EXPECT_TRUE( data == replacement );
#if defined( EE_PLATFORM_POSIX )
	ASSERT_EQ( stat( path.c_str(), &info ), 0 );
	EXPECT_EQ( info.st_mode & 0777u, 0600u );
#endif
	EXPECT_FALSE( FileSystem::fileWriteAtomic( path + "/impossible", "new" ) );
	ASSERT_TRUE( FileSystem::fileGet( path, data ) );
	EXPECT_TRUE( data == replacement );
	ASSERT_TRUE( FileSystem::fileWriteAtomic( path, "" ) );
	EXPECT_EQ( FileSystem::fileSize( path ), 0u );
	EXPECT_TRUE( FileSystem::createTempDirectory( "bad/path" ).empty() );
}

#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
UTEST( FileSystem, privateReadChecksPermissionsLinksAndSize ) {
	struct Directory {
		std::string path{ FileSystem::createTempDirectory( "eepp-private-read-" ) };
		~Directory() {
			if ( !path.empty() )
				FileSystem::dirRemoveAll( path );
		}
	} directory;
	ASSERT_FALSE( directory.path.empty() );
	const auto path = directory.path + "/record";
	EXPECT_TRUE( FileSystem::isPrivateFile( path, true ) );
	EXPECT_FALSE( FileSystem::isPrivateFile( path ) );
	EXPECT_FALSE( FileSystem::isPrivateFile( directory.path + "/", true ) );
	const std::string bytes( "a\0b", 3 );
	ASSERT_TRUE( FileSystem::fileWriteAtomicPrivate( path, bytes ) );
	std::string result = "previous";
	EXPECT_FALSE( FileSystem::fileGetPrivate( path, result, 2 ) );
	EXPECT_TRUE( result == "previous" );
	ASSERT_TRUE( FileSystem::fileGetPrivate( path, result, 3 ) );
	EXPECT_TRUE( result == bytes );
#if defined( EE_PLATFORM_POSIX )
	ASSERT_EQ( chmod( path.c_str(), 0644 ), 0 );
	EXPECT_FALSE( FileSystem::fileGetPrivate( path, result, 3 ) );
	ASSERT_EQ( chmod( path.c_str(), 0600 ), 0 );
	const auto alias = directory.path + "/alias";
	ASSERT_EQ( link( path.c_str(), alias.c_str() ), 0 );
	EXPECT_FALSE( FileSystem::fileGetPrivate( path, result, 3 ) );
	ASSERT_TRUE( FileSystem::fileRemove( alias ) );
	ASSERT_EQ( symlink( path.c_str(), alias.c_str() ), 0 );
	EXPECT_FALSE( FileSystem::isPrivateFile( alias, true ) );
#endif
}
#endif

UTEST( FileSystem, absolutePathsAndDriveRelativePaths ) {
	EXPECT_TRUE( FileSystem::isRelativePath( "relative" ) );
	EXPECT_TRUE( FileSystem::isRelativePath( "" ) );
	EXPECT_FALSE( FileSystem::isRelativePath( "/absolute" ) );
#if EE_PLATFORM == EE_PLATFORM_WIN
	EXPECT_FALSE( FileSystem::isRelativePath( "C:\\absolute" ) );
	EXPECT_FALSE( FileSystem::isRelativePath( "\\\\server\\share\\file" ) );
	EXPECT_FALSE( FileSystem::isRelativePath( "//server/share/file" ) );
	EXPECT_FALSE( FileSystem::isRelativePath( "C:relative" ) );
	EXPECT_FALSE( FileSystem::isRelativePath( "C:" ) );
	EXPECT_TRUE( FileSystem::isAbsoluteLocalPath( "C:\\absolute" ) );
	EXPECT_FALSE( FileSystem::isAbsoluteLocalPath( "C:relative" ) );
	EXPECT_FALSE( FileSystem::isAbsoluteLocalPath( "\\\\server\\share\\file" ) );
#else
	EXPECT_TRUE( FileSystem::isAbsoluteLocalPath( "/absolute" ) );
#endif
}

#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
UTEST( FileSystem, canonicalPathRequiresExistingTarget ) {
	struct Directory {
		std::string path{ FileSystem::createTempDirectory( "eepp-canonical-" ) };
		~Directory() {
			if ( !path.empty() )
				FileSystem::dirRemoveAll( path );
		}
	} directory;
	ASSERT_FALSE( directory.path.empty() );
	const auto file = directory.path + "/manual.md";
	ASSERT_TRUE( FileSystem::fileWrite( file, "# Manual" ) );
	const auto canonical = FileSystem::getCanonicalPath( file );
	ASSERT_FALSE( canonical.empty() );
	EXPECT_STDSTREQ( canonical, FileSystem::getCanonicalPath( directory.path + "/./manual.md" ) );
	const auto missing = directory.path + "/missing.md";
	EXPECT_TRUE( FileSystem::getCanonicalPath( missing ).empty() );
	EXPECT_FALSE( FileSystem::getRealPath( missing ).empty() );
#if defined( EE_PLATFORM_POSIX )
	const auto alias = directory.path + "/alias.md";
	ASSERT_EQ( symlink( "manual.md", alias.c_str() ), 0 );
	EXPECT_STDSTREQ( canonical, FileSystem::getCanonicalPath( alias ) );
	ASSERT_TRUE( FileSystem::fileRemove( file ) );
	EXPECT_TRUE( FileSystem::getCanonicalPath( alias ).empty() );
#endif
}
#endif
