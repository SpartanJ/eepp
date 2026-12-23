#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_WIN

#include <eepp/system/monotonicclock.hpp>
#include <eepp/system/time.hpp>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "utest.hpp"
#include "vfs_test_utils.hpp"
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <eepp/system/directorypack.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/packfileindex.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/zip.hpp>
#include <eepp/vfs.hpp>
#include <eepp/vfs/providers/localioscheduler.hpp>
#include <eepp/vfs/providers/localprovider.hpp>
#include <eepp/vfs/providers/mtpprovider.hpp>
#include <eepp/vfs/watchers/localwatchbackend.hpp>
#include <eepp/vfs/watchers/pollingwatchbackend.hpp>
#include <mutex>
#include <optional>
#include <thread>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include <eepp/vfs/mtp/mtpdiscovery.hpp>
#endif

#if EE_PLATFORM != EE_PLATFORM_WIN
#include <fcntl.h>
#include <sys/stat.h> // umask
#include <unistd.h>	  // symlink, link
#endif

#if defined( __linux__ )
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif

using namespace EE;
using namespace EE::VFS;
using namespace EE::System;
using namespace vfstest;

// ---------------------------------------------------------------------------------------------
// Value types
// ---------------------------------------------------------------------------------------------

UTEST( VFSFileInfo, unknownMetadataIsDistinguishableFromZero ) {
	VFSFileInfo info;
	EXPECT_FALSE( info.size().has_value() );
	EXPECT_FALSE( info.modifiedTime().has_value() );
	info.setSize( 0 ).setModifiedTime( 0 ).setPermissions( 0 );
	EXPECT_TRUE( info.size().has_value() );
	EXPECT_EQ( 0u, *info.size() );
	EXPECT_TRUE( info.permissions().has_value() );
	EXPECT_FALSE( info.uid().has_value() );
	EXPECT_FALSE( info.allocatedSize().has_value() );
	EXPECT_FALSE( info.identity().has_value() );
	info.setAllocatedSize( 0 ).setIdentity( { 0, 0 }, false );
	ASSERT_TRUE( info.allocatedSize() );
	EXPECT_EQ( 0u, *info.allocatedSize() );
	ASSERT_TRUE( info.identity() );
	EXPECT_EQ( 0u, info.identity()->file );
	EXPECT_FALSE( info.hasMultipleLinks() );
	info.setIdentity( { 1, 2 } );
	EXPECT_TRUE( info.hasMultipleLinks() );
}

UTEST( VFSFileInfo, revisionsCompare ) {
	FileRevision empty;
	EXPECT_FALSE( empty.matches( empty ) );
	auto a = FileRevision::fromValues( { 1, 2, 3 } );
	auto b = FileRevision::fromValues( { 1, 2, 3 } );
	auto c = FileRevision::fromValues( { 1, 2, 4 } );
	EXPECT_TRUE( a.matches( b ) );
	EXPECT_FALSE( a.matches( c ) );
	EXPECT_EQ( 24u, a.size() );
	EXPECT_EQ( 48u, a.toHexString().size() );
}

UTEST( VFSFileInfo, symlinkTargetResolution ) {
	VFSFileInfo info;
	URI link( "sftp://host/a/b/link" );
	info.symlinkTarget = "../c/target #x";
	auto resolved = info.symlinkTargetURI( link );
	EXPECT_TRUE( resolved.has_value() );
	EXPECT_STDSTREQ( "/a/c/target #x", resolved->getPath() );
	EXPECT_STDSTREQ( "host", resolved->getHost() );
	info.symlinkTarget = "/abs/./t";
	EXPECT_STDSTREQ( "/abs/t", info.symlinkTargetURI( link )->getPath() );
}

UTEST( VFSFileInfo, layout ) {
	// Four strings + inline revision/storage/scalars. No per-entry optional allocations or URI.
	EXPECT_EQ( 16u, sizeof( FileIdentity ) );
	EXPECT_LE( sizeof( VFSFileInfo ), 4 * sizeof( std::string ) + 112 );
	printf( "  VFSFileInfo: %zu bytes; FileIdentity: %zu; DirectoryStats: %zu\n",
			sizeof( VFSFileInfo ), sizeof( FileIdentity ), sizeof( DirectoryStats ) );
}

// ---------------------------------------------------------------------------------------------
// Providers
// ---------------------------------------------------------------------------------------------

UTEST( VFSProvider, localConformance ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	providerConformance( utest_result, vfs, tmp.uri() );
}

UTEST( VFSProvider, memoryConformanceSynchronous ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putDirectory( URI( "mem://t/base" ) );
	providerConformance( utest_result, vfs, URI( "mem://t/base" ) );
}

UTEST( VFSProvider, memoryConformanceAsynchronous ) {
	auto pool = ThreadPool::createShared( 1 );
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>( "mem", pool.get() );
	vfs.registerProvider( mem );
	mem->putDirectory( URI( "mem://t/base" ) );
	providerConformance( utest_result, vfs, URI( "mem://t/base" ) );
	vfs.unregisterProvider( "mem" );
}

UTEST( VFSProvider, unknownSchemeIsUnsupported ) {
	VirtualFileSystem vfs;
	auto result = waitFor( vfs.stat( URI( "nope://x/y" ) ) );
	EXPECT_TRUE( result.hasError() );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( result ) );
	auto relative = waitFor( vfs.stat( URI( "relative/path" ) ) );
	EXPECT_EQ( VFSErrorCode::InvalidURI, codeOf( relative ) );
}

#if EE_PLATFORM == EE_PLATFORM_LINUX
UTEST( VFSProvider, mtpBusyCheckIgnoresClaimedADBInterfaces ) {
	TempDir tmp;
	const auto device = tmp.path + "2-1";
	const auto adb = device + "/2-1:1.0";
	const auto mtp = device + "/2-1:1.1";
	const auto usbfs = tmp.path + "usbfs";
	ASSERT_TRUE( FileSystem::makeDir( adb, true ) );
	ASSERT_TRUE( FileSystem::makeDir( mtp ) );
	ASSERT_TRUE( FileSystem::makeDir( usbfs ) );
	ASSERT_TRUE( FileSystem::fileWrite( adb + "/interface", "ADB\n" ) );
	ASSERT_TRUE( FileSystem::fileWrite( mtp + "/bInterfaceClass", "06\n" ) );
	ASSERT_TRUE( FileSystem::fileWrite( mtp + "/bInterfaceSubClass", "01\n" ) );
	ASSERT_TRUE( FileSystem::fileWrite( mtp + "/bInterfaceProtocol", "01\n" ) );
	ASSERT_EQ( 0, symlink( usbfs.c_str(), ( adb + "/driver" ).c_str() ) );
	EXPECT_FALSE( MTPDiscovery::interfaceClaimed( device ) );
	ASSERT_EQ( 0, symlink( usbfs.c_str(), ( mtp + "/driver" ).c_str() ) );
	EXPECT_TRUE( MTPDiscovery::interfaceClaimed( device ) );
	ASSERT_EQ( 0, unlink( ( mtp + "/driver" ).c_str() ) );
	EXPECT_FALSE( MTPDiscovery::interfaceClaimed( device ) );
}

UTEST( VFSProvider, mtpRejectsStaleTargetsAndProtectsTheDeviceCatalog ) {
	VirtualFileSystem vfs;
	vfs.registerProvider( std::make_shared<MTPProvider>( vfs.ioPool() ) );
	const URI root( "mtp:/" );
	const auto catalog = waitFor( vfs.stat( root ) );
	ASSERT_TRUE( catalog.hasValue() );
	EXPECT_TRUE( catalog.value().isDirectory() );
	EXPECT_FALSE( vfs.capabilities( root ).has( VFSCapability::Write ) );

	const URI old( "mtp:/Disconnected%20test%20device/Internal%20shared%20storage/ROM.zip" );
	const auto opened = waitFor( vfs.open( old, OpenFlags::Write | OpenFlags::Create ) );
	EXPECT_TRUE( opened.hasError() );
	const auto code = codeOf( opened );
	EXPECT_TRUE( code == VFSErrorCode::ConnectionLost || code == VFSErrorCode::Unsupported );

	CancellationSource cancel;
	cancel.cancel();
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor( vfs.openDirectory( root, {}, cancel.token() ) ) ) );
}
#endif

UTEST( VFSProvider, localMetadataAndRevisions ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI file = tmp.uri().withAppendedSegment( "rev.txt" );
	EXPECT_TRUE( writeString( vfs, file, "one" ) );
	auto first = waitFor( vfs.stat( file ) );
	EXPECT_TRUE( first.hasValue() );
	EXPECT_TRUE( first.value().size().has_value() );
	EXPECT_EQ( 3u, *first.value().size() );
	EXPECT_TRUE( first.value().modifiedTime().has_value() );
	EXPECT_FALSE( first.value().revision.empty() );
	EXPECT_STDSTREQ( "rev.txt", first.value().name );
	// Atomic replacement changes the revision even with identical size.
	EXPECT_TRUE( writeString( vfs, file, "two" ) );
	auto second = waitFor( vfs.stat( file ) );
	EXPECT_FALSE( first.value().revision.matches( second.value().revision ) );
	// Hidden files.
	EXPECT_TRUE( writeString( vfs, tmp.uri().withAppendedSegment( ".hidden" ), "" ) );
	auto hidden = waitFor( vfs.stat( tmp.uri().withAppendedSegment( ".hidden" ) ) );
	EXPECT_TRUE( hidden && hidden.value().hidden );
	// UTF-8 names round-trip.
	URI utf8 = tmp.uri().withAppendedSegment( "\xc3\xa1rbol-\xe6\x97\xa5.txt" );
	EXPECT_TRUE( writeString( vfs, utf8, "u" ) );
	auto listed = waitFor( vfs.listAll( tmp.uri() ) );
	bool found = false;
	for ( const auto& entry : listed.value() )
		found = found || entry.name == "\xc3\xa1rbol-\xe6\x97\xa5.txt";
	EXPECT_TRUE( found );
	auto space = waitFor( vfs.spaceInfo( tmp.uri() ) );
	EXPECT_TRUE( space && space.value().capacity > 0 );
}

#if defined( __HAIKU__ )
UTEST( VFSLocal, birthTimeMatchesNativeHaikuStatInStatAndListings ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	const URI file = tmp.uri().withAppendedSegment( "birth.txt" );
	ASSERT_TRUE( writeString( vfs, file, "created" ) );
	struct stat native;
	ASSERT_EQ( 0, ::lstat( file.getFSPath().c_str(), &native ) );
	auto info = waitFor( vfs.stat( file ) );
	ASSERT_TRUE( info );
	ASSERT_TRUE( info.value().createdTime() );
	EXPECT_EQ( native.st_crtime, *info.value().createdTime() );
	auto entries = waitFor( vfs.listAll( tmp.uri() ) );
	ASSERT_TRUE( entries );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_TRUE( info.value().createdTime() == entries.value()[0].createdTime() );
}
#endif

#if defined( __linux__ ) && defined( SYS_statx ) && defined( STATX_BTIME )
UTEST( VFSLocal, birthTimeMatchesNativeStatxInStatAndListings ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI file = tmp.uri().withAppendedSegment( "birth.txt" );
	ASSERT_TRUE( writeString( vfs, file, "created" ) );
	struct statx native;
	if ( ::syscall( SYS_statx, AT_FDCWD, file.getFSPath().c_str(), AT_SYMLINK_NOFOLLOW,
					STATX_BASIC_STATS | STATX_BTIME, &native ) != 0 )
		UTEST_SKIP( "statx is unavailable on this kernel" );
	auto info = waitFor( vfs.stat( file ) );
	ASSERT_TRUE( info );
	EXPECT_EQ( bool( native.stx_mask & STATX_BTIME ), info.value().createdTime().has_value() );
	if ( native.stx_mask & STATX_BTIME )
		EXPECT_EQ( native.stx_btime.tv_sec, *info.value().createdTime() );
	auto entries = waitFor( vfs.listAll( tmp.uri() ) );
	ASSERT_TRUE( entries );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_TRUE( info.value().createdTime() == entries.value()[0].createdTime() );
	EXPECT_TRUE( info.value().revision.matches( entries.value()[0].revision ) );
	EXPECT_EQ( native.stx_atime.tv_sec, *info.value().accessedTime() );
	// procfs exposes no birth time; it must remain unknown rather than becoming ctime.
	URI proc( "file:///proc/self/status" );
	if ( ::syscall( SYS_statx, AT_FDCWD, proc.getFSPath().c_str(), 0,
					STATX_BASIC_STATS | STATX_BTIME, &native ) == 0 &&
		 !( native.stx_mask & STATX_BTIME ) ) {
		auto procInfo = waitFor( vfs.stat( proc ) );
		ASSERT_TRUE( procInfo );
		EXPECT_FALSE( procInfo.value().createdTime() );
	}
	// Force the old-kernel path only on this disposable I/O worker.
	auto pool = ThreadPool::createShared( 1 );
	auto installed = pool->submit( [] {
		sock_filter instructions[] = {
			BPF_STMT( BPF_LD | BPF_W | BPF_ABS, offsetof( seccomp_data, nr ) ),
			BPF_JUMP( BPF_JMP | BPF_JEQ | BPF_K, SYS_statx, 0, 1 ),
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS ),
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ALLOW ),
		};
		sock_fprog program{ 4, instructions };
		return ::prctl( PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0 ) == 0 &&
			   ::prctl( PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program ) == 0;
	} );
	auto supported = std::move( installed ).get();
	if ( !supported || !*supported ) {
		printf( "  seccomp unavailable: cannot force statx ENOSYS\n" );
		return;
	}
	auto scheduler = std::make_shared<LocalIOScheduler>(
		pool, Seconds( 1 ),
		[]( const std::string& ) -> std::optional<LocalIOScheduler::NetworkMount> {
			return std::nullopt;
		} );
	LocalProvider provider( scheduler );
	auto fallback = waitFor( provider.stat( file, {}, {} ) );
	ASSERT_TRUE( fallback );
	EXPECT_FALSE( fallback.value().createdTime() );
	EXPECT_TRUE( fallback.value().size() == info.value().size() );
	EXPECT_TRUE( fallback.value().revision.matches( info.value().revision ) );
	auto directory = waitFor( provider.openDirectory( tmp.uri(), {}, {} ) );
	ASSERT_TRUE( directory );
	auto batch = waitFor( directory.value().read() );
	ASSERT_TRUE( batch );
	ASSERT_EQ( 1u, batch.value().entries.size() );
	EXPECT_FALSE( batch.value().entries[0].createdTime() );
	EXPECT_TRUE( batch.value().entries[0].revision.matches( info.value().revision ) );
}
#endif

#if EE_PLATFORM != EE_PLATFORM_WIN
UTEST( VFSLocal, recursiveRemovalThroughParentSymlinksHasAnExplicitMountPolicy ) {
	TempDir tmp;
	VirtualFileSystem local;
	auto canonical = waitFor( local.canonicalize( tmp.uri() ) );
	ASSERT_TRUE( canonical );
	const URI root = std::move( canonical ).value();
	const URI real = root.withAppendedSegment( "real" );
	const URI alias = root.withAppendedSegment( "alias" );
	ASSERT_TRUE( waitFor( local.makeDir( real ) ) );
	ASSERT_EQ( 0, ::symlink( real.getFSPath().c_str(), alias.getFSPath().c_str() ) );
	const URI tree = real.withAppendedSegment( "tree" );
	const URI viaLink = alias.withAppendedSegment( "tree" );
	ASSERT_TRUE( waitFor( local.makeDir( tree ) ) );
	ASSERT_TRUE( writeString( local, tree.withAppendedSegment( "file" ), "keep" ) );
	ASSERT_TRUE( waitFor( local.remove( viaLink, RemoveOptions{ true } ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( local.stat( tree ) ) ) );
	ASSERT_TRUE( waitFor( local.makeDir( tree ) ) );
	ASSERT_TRUE( writeString( local, tree.withAppendedSegment( "file" ), "keep" ) );
	const std::string mount = root.getFSPath();
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>(
		pool, Seconds( 2 ),
		[mount]( const std::string& path ) -> std::optional<LocalIOScheduler::NetworkMount> {
			if ( path.starts_with( mount ) )
				return LocalIOScheduler::NetworkMount{ mount, "testserver:/share" };
			return std::nullopt;
		} );
	VirtualFileSystem::Config config;
	config.registerDefaultProviders = false;
	VirtualFileSystem network( config );
	network.registerProvider( std::make_shared<LocalProvider>( scheduler ) );
	auto removed = waitFor( network.remove( viaLink, RemoveOptions{ true } ) );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( removed ) );
	EXPECT_STDSTREQ( "keep", readString( local, tree.withAppendedSegment( "file" ) ) );
	// The real directory remains removable on the same network lane.
	ASSERT_TRUE( waitFor( network.remove( tree, RemoveOptions{ true } ) ) );
}

UTEST( VFSLocal, recursiveRemovalDoesNotUsePathnameTraversal ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	const URI tree = tmp.uri().withAppendedSegment( "tree" );
	const URI outside = tmp.uri().withAppendedSegment( "outside" );
	ASSERT_TRUE( waitFor( vfs.makeDir( tree ) ) );
	ASSERT_TRUE( waitFor( vfs.makeDir( outside ) ) );
	ASSERT_TRUE( writeString( vfs, outside.withAppendedSegment( "precious" ), "keep" ) );
	auto pool = ThreadPool::createShared( 1 );
	class SwappingProvider : public LocalProvider {
	  public:
		SwappingProvider( std::shared_ptr<LocalIOScheduler> scheduler, URI tree, URI outside ) :
			LocalProvider( std::move( scheduler ) ),
			tree( std::move( tree ) ),
			outside( std::move( outside ) ) {}

		VFSTask<VFSFileInfo> stat( const URI& uri, const StatOptions& options,
								   CancellationToken token ) override {
			return LocalProvider::stat( uri, options, token )
				.then( InlineExecutor::instance(),
					   [this, uri, options]( VFSResult<VFSFileInfo>&& result ) {
						   // Reproduce the old walker's stat/openDirectory gap. It must never use
						   // this path for a provider offering descriptor-bound recursive removal.
						   if ( uri == tree && !options.followSymlinks && result )
							   swap();
						   return std::move( result );
					   } );
		}

		VFSTask<void> remove( const URI& uri, const RemoveOptions& options,
							  CancellationToken token ) override {
			if ( uri == tree && options.recursive )
				swap(); // Also exercise a root replaced before native traversal starts.
			return LocalProvider::remove( uri, options, std::move( token ) );
		}

		void swap() {
			if ( swapped )
				return;
			swapped =
				::rename( tree.getFSPath().c_str(),
						  tree.getParent().withAppendedSegment( "aside" ).getFSPath().c_str() ) ==
					0 &&
				::symlink( outside.getFSPath().c_str(), tree.getFSPath().c_str() ) == 0;
		}

		URI tree;
		URI outside;
		bool swapped{ false };
	};
	auto provider = std::make_shared<SwappingProvider>(
		std::make_shared<LocalIOScheduler>( pool, Seconds( 5 ) ), tree, outside );
	vfs.registerProvider( provider );
	auto result = waitFor( vfs.remove( tree, RemoveOptions{ true } ) );
	EXPECT_TRUE( result );
	EXPECT_TRUE( provider->swapped );
	EXPECT_STDSTREQ( "keep", readString( vfs, outside.withAppendedSegment( "precious" ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound,
			   codeOf( waitFor( vfs.stat( tree, StatOptions{ false } ) ) ) );
}

UTEST( VFSLocal, recursiveRemovalPreservesLinkTargetsAndHonorsCancellation ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	const URI tree = tmp.uri().withAppendedSegment( "tree" );
	const URI nested = tree.withAppendedSegment( "nested" );
	const URI outside = tmp.uri().withAppendedSegment( "outside" );
	const URI outsideDir = tmp.uri().withAppendedSegment( "outside-dir" );
	ASSERT_TRUE( waitFor( vfs.makeDirs( nested ) ) );
	ASSERT_TRUE( waitFor( vfs.makeDirs( outsideDir ) ) );
	ASSERT_TRUE( writeString( vfs, nested.withAppendedSegment( "file" ), "delete" ) );
	ASSERT_TRUE( writeString( vfs, outside, "keep" ) );
	ASSERT_TRUE( writeString( vfs, outsideDir.withAppendedSegment( "keep" ), "keep" ) );
	ASSERT_EQ( 0,
			   ::symlink( outside.getFSPath().c_str(), ( nested.getFSPath() + "/link" ).c_str() ) );
	ASSERT_EQ( 0, ::symlink( "missing", ( nested.getFSPath() + "/broken" ).c_str() ) );
	CancellationSource cancellation;
	cancellation.cancel();
	auto progress = std::make_shared<RemoveProgress>();
	const URI directoryLink = nested.withAppendedSegment( "directory-link" );
	ASSERT_EQ( 0, ::symlink( outsideDir.getFSPath().c_str(), directoryLink.getFSPath().c_str() ) );
	EXPECT_TRUE( waitFor( vfs.countRemovalItems( { directoryLink }, progress ) ) );
	ASSERT_TRUE( progress->itemsTotal() );
	EXPECT_EQ( 1u, *progress->itemsTotal() );
	EXPECT_TRUE( waitFor( vfs.countRemovalItems( { tree }, progress ) ) );
	ASSERT_TRUE( progress->itemsTotal() );
	EXPECT_EQ( 6u, *progress->itemsTotal() );
	EXPECT_EQ( 0u, progress->itemsRemoved.load() );
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor(
				   vfs.remove( tree, RemoveOptions{ true }, cancellation.token(), progress ) ) ) );
	EXPECT_EQ( 0u, progress->itemsRemoved.load() );
	EXPECT_STDSTREQ( "delete", readString( vfs, nested.withAppendedSegment( "file" ) ) );
	EXPECT_TRUE( waitFor( vfs.remove( tree, RemoveOptions{ true }, {}, progress ) ) );
	EXPECT_EQ( 6u, progress->itemsRemoved.load() );
	EXPECT_STDSTREQ( "keep", readString( vfs, outside ) );
	EXPECT_STDSTREQ( "keep", readString( vfs, outsideDir.withAppendedSegment( "keep" ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( vfs.stat( tree ) ) ) );
#if defined( O_SEARCH ) || defined( O_PATH )
	// Removing a known entry does not require permission to list its parent directory.
	ASSERT_EQ( 0, ::chmod( tmp.path.c_str(), 0300 ) );
	auto removed = waitFor( vfs.remove( outside, RemoveOptions{ true } ) );
	EXPECT_EQ( 0, ::chmod( tmp.path.c_str(), 0700 ) );
	EXPECT_TRUE( removed );
#endif
}

UTEST( VFSLocal, recursiveRemovalKeepsOpenedAncestorsDuringReplacement ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	const std::string tree = tmp.path + "tree";
	const std::string outside = tmp.path + "outside";
	ASSERT_TRUE( FileSystem::makeDir( tree ) );
	ASSERT_TRUE( FileSystem::makeDir( outside ) );
	// More than the generic walker's 512-entry batch. Matching names make any redirection
	// destructive and observable, including after enumeration has already started.
	for ( size_t i = 0; i < 1200; ++i ) {
		const std::string name = String::format( "/%zu", i );
		ASSERT_TRUE( FileSystem::fileWrite( tree + name, std::string_view( "delete" ) ) );
		ASSERT_TRUE( FileSystem::fileWrite( outside + name, std::string_view( "keep" ) ) );
	}
	std::atomic<bool> done{ false };
	bool swapped = false;
	std::thread replacer( [&] {
		while ( !done.load() && ::access( ( tree + "/0" ).c_str(), F_OK ) == 0 )
			std::this_thread::yield();
		if ( !done.load() && ::rename( tree.c_str(), ( tmp.path + "aside" ).c_str() ) == 0 )
			swapped = ::symlink( outside.c_str(), tree.c_str() ) == 0;
	} );
	auto result = waitFor( vfs.remove( URI::fromFSPath( tree ), RemoveOptions{ true } ) );
	done = true;
	replacer.join();
	// Between the rename and the symlink there is nothing at the path.
	EXPECT_TRUE( result || result.error().is( VFSErrorCode::ChangedExternally ) ||
				 result.error().is( VFSErrorCode::NotDirectory ) ||
				 result.error().is( VFSErrorCode::NotFound ) );
	// The operation may finish before the replacer runs; outside bytes must survive either way.
	for ( size_t i = 0; i < 1200; ++i ) {
		std::string bytes;
		EXPECT_TRUE( FileSystem::fileGet( String::format( "%s/%zu", outside, i ), bytes ) );
		EXPECT_STDSTREQ( "keep", bytes );
	}
	if ( swapped )
		EXPECT_EQ( 0, ::unlink( tree.c_str() ) ); // TempDir cleanup must not follow our test link.
}

UTEST( VFSProvider, localSymlinks ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI target = tmp.uri().withAppendedSegment( "target" );
	EXPECT_TRUE( waitFor( vfs.makeDir( target ) ).hasValue() );
	EXPECT_TRUE( writeString( vfs, target.withAppendedSegment( "inner.txt" ), "inner" ) );
	std::string linkPath = tmp.path + "link";
	EXPECT_EQ( 0, symlink( "target", linkPath.c_str() ) );
	URI link = URI::fromFSPath( linkPath );

	auto followed = waitFor( vfs.stat( link ) );
	EXPECT_TRUE( followed && followed.value().type == FileType::Directory );
	EXPECT_FALSE( followed.value().size() );
	auto lstat = waitFor( vfs.stat( link, StatOptions{ false } ) );
	EXPECT_TRUE( lstat && lstat.value().type == FileType::Symlink );
	EXPECT_EQ( FileType::Directory, lstat.value().targetType );
	EXPECT_STDSTREQ( "target", lstat.value().symlinkTarget );
	EXPECT_TRUE( lstat.value().isDirectory() );

	auto listed = waitFor( vfs.listAll( tmp.uri() ) );
	for ( const auto& entry : listed.value() ) {
		if ( entry.name == "link" ) {
			EXPECT_EQ( FileType::Symlink, entry.type );
			EXPECT_EQ( FileType::Directory, entry.targetType );
		}
	}

	auto canonical = waitFor( vfs.canonicalize( link ) );
	EXPECT_TRUE( canonical.hasValue() );
	EXPECT_STDSTREQ( "target", canonical.value().getLastPathSegment() );

	// Recursive remove deletes the link, never the target's content.
	EXPECT_TRUE( waitFor( vfs.remove( link, RemoveOptions{ true } ) ).hasValue() );
	EXPECT_STDSTREQ( "inner", readString( vfs, target.withAppendedSegment( "inner.txt" ) ) );

	// Saving through a file symlink keeps the link and writes the target.
	URI fileTarget = tmp.uri().withAppendedSegment( "real.txt" );
	EXPECT_TRUE( writeString( vfs, fileTarget, "v1" ) );
	std::string fileLink = tmp.path + "alias.txt";
	EXPECT_EQ( 0, symlink( "real.txt", fileLink.c_str() ) );
	EXPECT_TRUE( writeString( vfs, URI::fromFSPath( fileLink ), "v2" ) );
	auto aliasInfo = waitFor( vfs.stat( URI::fromFSPath( fileLink ), StatOptions{ false } ) );
	EXPECT_TRUE( aliasInfo && aliasInfo.value().isSymlink() );
	EXPECT_STDSTREQ( "v2", readString( vfs, fileTarget ) );
}

UTEST( VFSProvider, localPermissionsArePreserved ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI script = tmp.uri().withAppendedSegment( "run.sh" );
	EXPECT_TRUE( writeString( vfs, script, "#!/bin/sh" ) );
	EXPECT_TRUE( waitFor( vfs.setPermissions( script, 0750 ) ).hasValue() );
	// Atomic rewrite keeps the mode of the replaced file.
	EXPECT_TRUE( writeString( vfs, script, "#!/bin/sh\necho" ) );
	auto info = waitFor( vfs.stat( script ) );
	EXPECT_EQ( 0750u, *info.value().permissions() );
}
#endif

// ---------------------------------------------------------------------------------------------
// Orchestration
// ---------------------------------------------------------------------------------------------

UTEST( VFSProvider, ownershipIDResolutionValidatesInputAndPreservesEmptyFields ) {
	VirtualFileSystem vfs;
	vfs.registerProvider( std::make_shared<MemoryProvider>() );
	const URI uri( "mem:///ownership" );
	auto ids = waitFor( vfs.resolveOwnership( uri, "0", "42" ) );
	ASSERT_TRUE( ids.hasValue() );
	ASSERT_TRUE( ids.value().uid.has_value() );
	ASSERT_TRUE( ids.value().gid.has_value() );
	EXPECT_EQ( 0u, *ids.value().uid );
	EXPECT_EQ( 42u, *ids.value().gid );
	ids = waitFor( vfs.resolveOwnership( uri, "", "" ) );
	ASSERT_TRUE( ids.hasValue() );
	EXPECT_FALSE( ids.value().uid.has_value() );
	EXPECT_FALSE( ids.value().gid.has_value() );
	for ( const auto& invalid : { "-1", "4294967295", "4294967296", "12x", "remote-user" } ) {
		auto result = waitFor( vfs.resolveOwnership( uri, invalid, "" ) );
		ASSERT_FALSE( result.hasValue() );
		EXPECT_TRUE( result.error().is( VFSErrorCode::InvalidOperation ) );
	}
	CancellationSource cancel;
	cancel.cancel();
	auto cancelled = waitFor( vfs.resolveOwnership( uri, "0", "0", cancel.token() ) );
	ASSERT_FALSE( cancelled.hasValue() );
	EXPECT_TRUE( cancelled.error().is( VFSErrorCode::Cancelled ) );
}

UTEST( VFSProvider, ownershipChangesAreOptional ) {
	VirtualFileSystem vfs;
	auto memory = std::make_shared<MemoryProvider>();
	vfs.registerProvider( memory );
	URI file( "mem:///ownership" );
	memory->putFile( file, "data" );
	auto result = waitFor( vfs.setOwnership( file, 42, std::nullopt ) );
	ASSERT_FALSE( result.hasValue() );
	EXPECT_TRUE( result.error().is( VFSErrorCode::Unsupported ) );
	EXPECT_FALSE( vfs.capabilities( file ).has( VFSCapability::Ownership ) );
}

#if EE_PLATFORM != EE_PLATFORM_WIN
UTEST( VFSProvider, localOwnershipNamesResolveOffTheCallerThread ) {
	TempDir temp;
	VirtualFileSystem vfs;
	auto file = temp.uri().withAppendedSegment( "owned" );
	ASSERT_TRUE( waitFor( vfs.writeAll( file, "data" ) ).hasValue() );
	auto info = waitFor( vfs.stat( file ) );
	ASSERT_TRUE( info.hasValue() );
	ASSERT_FALSE( info.value().owner.empty() );
	ASSERT_FALSE( info.value().group.empty() );
	auto names = waitFor( vfs.resolveOwnership( file, info.value().owner, info.value().group ) );
	ASSERT_TRUE( names.hasValue() );
	ASSERT_TRUE( names.value().uid.has_value() );
	ASSERT_TRUE( names.value().gid.has_value() );
	EXPECT_EQ( *info.value().uid(), *names.value().uid );
	EXPECT_EQ( *info.value().gid(), *names.value().gid );
	auto numeric =
		waitFor( vfs.resolveOwnership( file, std::to_string( *info.value().uid() ), "" ) );
	ASSERT_TRUE( numeric.hasValue() );
	ASSERT_TRUE( numeric.value().uid.has_value() );
	EXPECT_EQ( *info.value().uid(), *numeric.value().uid );
	EXPECT_FALSE( numeric.value().gid.has_value() );
	auto invalid = waitFor( vfs.resolveOwnership( file, "eepp-nonexistent-account-for-test", "" ) );
	EXPECT_FALSE( invalid.hasValue() );
	const auto nul = info.value().owner + std::string( 1, '\0' ) + "suffix";
	EXPECT_FALSE( waitFor( vfs.resolveOwnership( file, nul, "" ) ).hasValue() );
}

UTEST( VFSProvider, localOwnershipPreservesUnspecifiedIDsAndHonorsCancellation ) {
	TempDir temp;
	VirtualFileSystem vfs;
	auto file = temp.uri().withAppendedSegment( "owned" );
	ASSERT_TRUE( waitFor( vfs.writeAll( file, "data" ) ).hasValue() );
	auto before = waitFor( vfs.stat( file ) );
	ASSERT_TRUE( before.hasValue() );
	ASSERT_TRUE( before.value().uid().has_value() );
	ASSERT_TRUE( before.value().gid().has_value() );
	const auto uid = before.value().uid();
	const auto gid = before.value().gid();
	ASSERT_TRUE( waitFor( vfs.setOwnership( file, uid, std::nullopt ) ).hasValue() );
	auto after = waitFor( vfs.stat( file ) );
	ASSERT_TRUE( after.hasValue() );
	EXPECT_EQ( *uid, *after.value().uid() );
	EXPECT_EQ( *gid, *after.value().gid() );
	ASSERT_TRUE( waitFor( vfs.setOwnership( file, std::nullopt, gid ) ).hasValue() );
	after = waitFor( vfs.stat( file ) );
	ASSERT_TRUE( after.hasValue() );
	EXPECT_EQ( *uid, *after.value().uid() );
	EXPECT_EQ( *gid, *after.value().gid() );
	CancellationSource cancel;
	cancel.cancel();
	auto cancelled = waitFor( vfs.setOwnership( file, uid, gid, cancel.token() ) );
	ASSERT_FALSE( cancelled.hasValue() );
	EXPECT_TRUE( cancelled.error().is( VFSErrorCode::Cancelled ) );
}
#endif

UTEST( VFSOrchestration, writeAllDetectsExternalChanges ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI file = tmp.uri().withAppendedSegment( "doc.txt" );
	auto saved = waitFor( vfs.writeAll( file, std::string_view( "v1" ) ) );
	EXPECT_TRUE( saved.hasValue() );
	FileRevision revision = saved.value().revision;

	// A save with the current revision succeeds and yields a new revision.
	WriteOptions options;
	options.expectedRevision = revision;
	auto resaved = waitFor( vfs.writeAll( file, std::string_view( "v2" ), options ) );
	EXPECT_TRUE( resaved.hasValue() );
	EXPECT_FALSE( resaved.value().revision.matches( revision ) );

	// Someone else changes the file; saving with the stale revision is refused.
	EXPECT_TRUE( FileSystem::fileWrite( tmp.path + "doc.txt", std::string_view( "external!" ) ) );
	options.expectedRevision = resaved.value().revision;
	auto conflict = waitFor( vfs.writeAll( file, std::string_view( "v3" ), options ) );
	EXPECT_TRUE( conflict.hasError() );
	EXPECT_EQ( VFSErrorCode::ChangedExternally, codeOf( conflict ) );
	EXPECT_STDSTREQ( "external!", readString( vfs, file ) );

	// No temporary files are left behind.
	auto listed = waitFor( vfs.listAll( tmp.uri() ) );
	EXPECT_EQ( 1u, listed.value().size() );

	// Expected revision on a missing file is a conflict too.
	options.expectedRevision = revision;
	auto removed = waitFor( vfs.writeAll( tmp.uri().withAppendedSegment( "gone.txt" ),
										  std::string_view( "x" ), options ) );
	EXPECT_EQ( VFSErrorCode::ChangedExternally, codeOf( removed ) );
}

UTEST( VFSOrchestration, writeAllCreateParentsAndMakeDirs ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI deep =
		tmp.uri().withAppendedSegment( "a" ).withAppendedSegment( "b" ).withAppendedSegment( "c" );
	EXPECT_TRUE( waitFor( vfs.makeDirs( deep ) ).hasValue() );
	EXPECT_TRUE( waitFor( vfs.makeDirs( deep ) ).hasValue() );
	auto info = waitFor( vfs.stat( deep ) );
	EXPECT_TRUE( info && info.value().isDirectory() );

	WriteOptions options;
	options.createParents = true;
	URI nested = tmp.uri().withAppendedSegment( "x" ).withAppendedSegment( "y.txt" );
	EXPECT_TRUE( waitFor( vfs.writeAll( nested, std::string_view( "ok" ), options ) ).hasValue() );
	EXPECT_STDSTREQ( "ok", readString( vfs, nested ) );

	// makeDirs through a file fails with NotDirectory.
	auto through = waitFor( vfs.makeDirs( nested.withAppendedSegment( "z" ) ) );
	EXPECT_EQ( VFSErrorCode::NotDirectory, codeOf( through ) );
}

UTEST( VFSOrchestration, recursiveRemovalCountsSuccessfulEntriesBeforeFailure ) {
	const URI tree( "mem://test/tree" );
	auto progress = std::make_shared<RemoveProgress>();
	class Provider : public MemoryProvider {
	  public:
		URI blocked;
		Uint64 countBeforeFailure{ 0 };
		std::shared_ptr<RemoveProgress> progress;

		VFSTask<void> remove( const URI& uri, const RemoveOptions& options,
							  CancellationToken token ) override {
			if ( uri == blocked ) {
				countBeforeFailure = progress->itemsRemoved.load();
				return readyError<void>( VFSErrorCode::PermissionDenied, uri );
			}
			return MemoryProvider::remove( uri, options, std::move( token ) );
		}
	};
	VirtualFileSystem vfs;
	auto provider = std::make_shared<Provider>();
	provider->blocked = tree;
	provider->progress = progress;
	provider->putFile( tree.withAppendedSegment( "nested" ).withAppendedSegment( "file" ), "" );
	vfs.registerProvider( provider );

	auto result = waitFor( vfs.remove( tree, RemoveOptions{ true }, {}, progress ) );
	EXPECT_EQ( VFSErrorCode::PermissionDenied, codeOf( result ) );
	EXPECT_EQ( 2u, provider->countBeforeFailure );
	EXPECT_EQ( 2u, progress->itemsRemoved.load() );

	provider->blocked = URI();
	EXPECT_TRUE( waitFor( vfs.remove( tree, {}, {}, progress ) ) );
	EXPECT_EQ( 3u, progress->itemsRemoved.load() );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( vfs.remove( tree, {}, {}, progress ) ) ) );
	EXPECT_EQ( 3u, progress->itemsRemoved.load() );
}

UTEST( VFSOrchestration, countsLocalRemovalBatchBeforeDeletingAndFallsBackOnIncompleteScan ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	const URI tree = tmp.uri().withAppendedSegment( "tree" );
	const URI nested = tree.withAppendedSegment( "nested" );
	const URI single = tmp.uri().withAppendedSegment( "single" );
	ASSERT_TRUE( waitFor( vfs.makeDirs( nested ) ) );
	ASSERT_TRUE( writeString( vfs, nested.withAppendedSegment( ".hidden" ), "" ) );
	ASSERT_TRUE( writeString( vfs, single, "" ) );
	auto progress = std::make_shared<RemoveProgress>();

	CancellationSource cancellation;
	cancellation.cancel();
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor(
				   vfs.countRemovalItems( { tree, single }, progress, cancellation.token() ) ) ) );
	EXPECT_FALSE( progress->itemsTotal() );
	EXPECT_TRUE( waitFor( vfs.countRemovalItems( { tree, single }, progress ) ) );
	ASSERT_TRUE( progress->itemsTotal() );
	EXPECT_EQ( 4u, *progress->itemsTotal() );
	EXPECT_EQ( 0u, progress->itemsRemoved.load() );

	EXPECT_TRUE( waitFor(
		vfs.countRemovalItems( { tree, tmp.uri().withAppendedSegment( "missing" ) }, progress ) ) );
	EXPECT_FALSE( progress->itemsTotal() );
	EXPECT_TRUE( waitFor( vfs.stat( single ) ) );
	EXPECT_TRUE( waitFor( vfs.remove( tree, RemoveOptions{ true }, {}, progress ) ) );
	EXPECT_EQ( 3u, progress->itemsRemoved.load() );
}

UTEST( VFSOrchestration, skipsCountingRemoteRootsAndNestedNetworkMounts ) {
	TempDir tmp;
	const URI tree = tmp.uri().withAppendedSegment( "tree" );
	const URI mounted = tree.withAppendedSegment( "mounted" );
	ASSERT_TRUE( FileSystem::makeDir( mounted.getFSPath(), true ) );
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>(
		pool, Seconds( 5 ),
		[&mounted]( const std::string& path ) -> std::optional<LocalIOScheduler::NetworkMount> {
			if ( URI::fromFSPath( path ).isSameOrChildOf( mounted ) )
				return LocalIOScheduler::NetworkMount{ mounted.getFSPath(), "test" };
			return std::nullopt;
		} );
	VirtualFileSystem vfs;
	vfs.registerProvider( std::make_shared<LocalProvider>( scheduler ) );
	auto progress = std::make_shared<RemoveProgress>();
	EXPECT_TRUE( waitFor( vfs.countRemovalItems( { URI( "sftp://unused/tree" ) }, progress ) ) );
	EXPECT_FALSE( progress->itemsTotal() );
	EXPECT_TRUE( waitFor( vfs.countRemovalItems( { mounted }, progress ) ) );
	EXPECT_FALSE( progress->itemsTotal() );
	EXPECT_TRUE( waitFor( vfs.countRemovalItems( { tree }, progress ) ) );
	EXPECT_FALSE( progress->itemsTotal() );
	EXPECT_TRUE( FileSystem::isDirectory( mounted.getFSPath() ) );
}

UTEST( VFSOrchestration, streamSizeLimits ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://r/big" ), std::string( 1000, 'x' ) );
	auto ok = readFile( vfs, URI( "mem://r/big" ) );
	EXPECT_EQ( 1000u, ok.value().size() );
	auto limited = readFile( vfs, URI( "mem://r/big" ), {}, 999 );
	EXPECT_EQ( VFSErrorCode::InvalidOperation, codeOf( limited ) );
	auto missing = readFile( vfs, URI( "mem://r/none" ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( missing ) );
}

UTEST( VFSOrchestration, listAllLargeSynchronousDirectoryDoesNotRecurse ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putDirectory( URI( "mem://l/d" ) );
	for ( int i = 0; i < 20000; ++i )
		mem->putFile( URI( "mem://l/d/f" + String::toString( i ) ), "" );
	auto listed = waitFor( vfs.listAll( URI( "mem://l/d" ) ) );
	EXPECT_EQ( 20000u, listed.value().size() );
}

UTEST( VFSTransfer, crossProviderCopyAndProgress ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://s/tree/a.txt" ), "aaaa" );
	mem->putFile( URI( "mem://s/tree/sub/b.txt" ), std::string( 600 * 1024, 'b' ) );
	mem->putDirectory( URI( "mem://s/tree/empty" ) );

	TestLoop loop;
	URI destination = tmp.uri().withAppendedSegment( "copy" );
	CopyOptions options;
	options.chunkSize = 64 * 1024;
	Transfer transfer = vfs.copy( URI( "mem://s/tree" ), destination, options );
	std::atomic<int> updates{ 0 };
	TransferProgress last;
	auto subscription = transfer.onProgress(
		[&]( const TransferProgress& progress ) {
			++updates;
			last = progress;
		},
		&loop );
	auto completion = transfer.completion();
	EXPECT_TRUE( loop.runUntil( [&] { return !completion.isPending(); } ) );
	auto result = std::move( completion ).takeValue();
	EXPECT_TRUE( result.hasValue() );
	EXPECT_EQ( 2u, result.value().filesTransferred );
	EXPECT_EQ( 3u, result.value().directoriesCreated );
	EXPECT_EQ( 4u + 600 * 1024, result.value().bytesTransferred );
	loop.drain();
	EXPECT_GT( updates.load(), 0 );
	EXPECT_EQ( 2u, last.filesDone );
	EXPECT_TRUE( last.filesTotal && *last.filesTotal == 2 );
	EXPECT_TRUE( last.bytesTotal && *last.bytesTotal == 4u + 600 * 1024 );
	EXPECT_EQ( 4u + 600 * 1024, last.bytesDone );
	EXPECT_STDSTREQ( "aaaa", readString( vfs, destination.withAppendedSegment( "a.txt" ) ) );
	auto big =
		readFile( vfs, destination.withAppendedSegment( "sub" ).withAppendedSegment( "b.txt" ) );
	EXPECT_EQ( 600u * 1024, big.value().size() );
	auto emptyDir = waitFor( vfs.stat( destination.withAppendedSegment( "empty" ) ) );
	EXPECT_TRUE( emptyDir && emptyDir.value().isDirectory() );
	// Sources untouched by a copy.
	EXPECT_TRUE( mem->fileContent( URI( "mem://s/tree/a.txt" ) ).has_value() );

	// Copy again: Fail policy refuses, Skip skips, Overwrite replaces.
	auto failAgain = waitFor( vfs.copy( URI( "mem://s/tree" ), destination ).completion() );
	EXPECT_EQ( VFSErrorCode::AlreadyExists, codeOf( failAgain ) );
	options.overwrite = OverwritePolicy::Skip;
	auto skipped = waitFor( vfs.copy( URI( "mem://s/tree" ), destination, options ).completion() );
	EXPECT_EQ( 2u, skipped.value().filesSkipped );
	mem->putFile( URI( "mem://s/tree/a.txt" ), "new" );
	options.overwrite = OverwritePolicy::Overwrite;
	auto replaced = waitFor( vfs.copy( URI( "mem://s/tree" ), destination, options ).completion() );
	EXPECT_TRUE( replaced.hasValue() );
	EXPECT_STDSTREQ( "new", readString( vfs, destination.withAppendedSegment( "a.txt" ) ) );
}

UTEST( VFSTransfer, batchCopyReportsOneProgressForEveryEntry ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://s/a" ), std::string( 100, 'a' ) );
	mem->putFile( URI( "mem://s/tree/b" ), std::string( 200, 'b' ) );
	mem->putFile( URI( "mem://s/tree/c" ), std::string( 300, 'c' ) );
	mem->putFile( URI( "mem://s/d" ), std::string( 400, 'd' ) );
	mem->putDirectory( URI( "mem://t/out" ) );
	TestLoop loop;
	// Holds the first copy on its conflict, so that the subscription sees the batch from there.
	mem->putFile( URI( "mem://t/out/a" ), "old" );
	TaskResolver<VFSResult<ConflictResolution>> resolve;
	std::atomic<bool> asked{ false };
	std::vector<TransferEntry> entries;
	for ( const auto* name : { "a", "tree", "d" } )
		entries.push_back( { URI( std::string( "mem://s/" ) + name ),
							 URI( std::string( "mem://t/out/" ) + name ) } );
	auto transfer = vfs.copy( std::move( entries ), {}, [&]( TransferConflict, CancellationToken ) {
		auto task = VFSTask<ConflictResolution>::create( resolve );
		asked = true;
		return task;
	} );
	ASSERT_TRUE( loop.runUntil( [&] { return asked.load(); } ) );
	bool wholeTotals = true, ordered = true;
	TransferProgress last;
	auto subscription = transfer.onProgress( [&]( const TransferProgress& progress ) {
		wholeTotals = wholeTotals && progress.filesTotal == Uint64( 4 ) &&
					  progress.bytesTotal == Uint64( 1000 );
		ordered =
			ordered && progress.filesDone >= last.filesDone && progress.bytesDone >= last.bytesDone;
		last = progress;
	} );
	resolve( Ok( ConflictResolution{ {}, ConflictAction::Overwrite } ) );
	auto result = waitFor( transfer.completion() );
	subscription.reset();
	ASSERT_TRUE( result );
	EXPECT_EQ( 4u, result.value().filesTransferred );
	EXPECT_EQ( 1000u, result.value().bytesTransferred );
	EXPECT_FALSE( result.value().renamed );
	EXPECT_TRUE( wholeTotals );
	EXPECT_TRUE( ordered );
	EXPECT_EQ( 4u, last.filesDone );
	EXPECT_EQ( 1000u, last.bytesDone );
	EXPECT_EQ( 100u, readString( vfs, URI( "mem://t/out/a" ) ).size() );
	EXPECT_EQ( 300u, readString( vfs, URI( "mem://t/out/tree/c" ) ).size() );

	auto empty = waitFor( vfs.copy( std::vector<TransferEntry>{} ).completion() );
	ASSERT_TRUE( empty );
	EXPECT_EQ( 0u, empty.value().filesTransferred );
}

UTEST( VFSTransfer, batchMoveRenamesAndCopiesEntries ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://s/a" ), "aa" );
	mem->putFile( URI( "mem://s/tree/b" ), "bbb" );
	mem->putFile( URI( "mem://s/c" ), "c" );
	mem->putDirectory( URI( "mem://s/out" ) );
	auto renamed = waitFor( vfs.move( { { URI( "mem://s/a" ), URI( "mem://s/out/a" ) },
										{ URI( "mem://s/tree" ), URI( "mem://s/out/tree" ) } } )
								.completion() );
	ASSERT_TRUE( renamed );
	EXPECT_TRUE( renamed.value().renamed );
	EXPECT_EQ( 0u, renamed.value().bytesTransferred );

	// Only the entry that leaves the provider needs its content copied.
	const URI local = tmp.uri().withAppendedSegment( "tree" );
	auto transfer = vfs.move(
		{ { URI( "mem://s/out/tree" ), local }, { URI( "mem://s/c" ), URI( "mem://s/out/c" ) } } );
	TransferProgress last;
	TestLoop loop;
	auto subscription =
		transfer.onProgress( [&]( const TransferProgress& progress ) { last = progress; }, &loop );
	auto mixed = waitFor( transfer.completion() );
	loop.drain();
	ASSERT_TRUE( mixed );
	EXPECT_FALSE( mixed.value().renamed );
	EXPECT_EQ( 3u, mixed.value().bytesTransferred );
	EXPECT_EQ( 2u, last.filesDone );
	EXPECT_TRUE( last.filesTotal == Uint64( 2 ) );
	EXPECT_TRUE( last.bytesTotal == Uint64( 3 ) );
	EXPECT_STDSTREQ( "bbb", readString( vfs, local.withAppendedSegment( "b" ) ) );
	EXPECT_STDSTREQ( "c", readString( vfs, URI( "mem://s/out/c" ) ) );
	for ( const auto* gone : { "mem://s/out/tree", "mem://s/c" } )
		EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( vfs.stat( URI( gone ) ) ) ) );
}

UTEST( VFSTransfer, overlappingBatchEntriesRunInOrder ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://s/tree/sub/a" ), "a" );
	mem->putFile( URI( "mem://s/tree/b" ), "b" );
	// The folder is scanned once its child is gone, not before.
	auto nested =
		waitFor( vfs.move( { { URI( "mem://s/tree/sub" ), tmp.uri().withAppendedSegment( "sub" ) },
							 { URI( "mem://s/tree/" ), tmp.uri().withAppendedSegment( "tree" ) } } )
					 .completion() );
	ASSERT_TRUE( nested );
	EXPECT_EQ( 2u, nested.value().filesTransferred );
	EXPECT_STDSTREQ( "a", readString( vfs, tmp.uri().withAppendedSegment( "sub/a" ) ) );
	EXPECT_STDSTREQ( "b", readString( vfs, tmp.uri().withAppendedSegment( "tree/b" ) ) );

	// Two entries for one destination: the second one finds the first.
	mem->putFile( URI( "mem://x/f" ), "first" );
	mem->putFile( URI( "mem://y/f" ), "second" );
	const URI shared = tmp.uri().withAppendedSegment( "f" );
	EXPECT_EQ( VFSErrorCode::AlreadyExists,
			   codeOf( waitFor(
				   vfs.copy( { { URI( "mem://x/f" ), shared }, { URI( "mem://y/f" ), shared } } )
					   .completion() ) ) );
	EXPECT_STDSTREQ( "first", readString( vfs, shared ) );
}

UTEST( VFSTransfer, skippedDirectoriesStillCompleteTheProgress ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://s/skip/a" ), "aaaa" );
	mem->putFile( URI( "mem://s/skip/sub/b" ), "bbbb" );
	mem->putFile( URI( "mem://s/c" ), "cc" );
	mem->putDirectory( URI( "mem://t/skip" ) );
	auto transfer = vfs.copy( { { URI( "mem://s/skip" ), URI( "mem://t/skip" ) },
								{ URI( "mem://s/c" ), URI( "mem://t/c" ) } },
							  {}, []( TransferConflict, CancellationToken ) {
								  return readyValue<ConflictResolution>(
									  ConflictResolution{ {}, ConflictAction::Skip } );
							  } );
	TransferProgress last;
	TestLoop loop;
	auto subscription =
		transfer.onProgress( [&]( const TransferProgress& progress ) { last = progress; }, &loop );
	auto result = waitFor( transfer.completion() );
	loop.drain();
	ASSERT_TRUE( result );
	EXPECT_EQ( 1u, result.value().filesSkipped );
	EXPECT_EQ( 1u, result.value().filesTransferred );
	EXPECT_EQ( 3u, last.filesDone );
	EXPECT_TRUE( last.filesTotal == Uint64( 3 ) );
	EXPECT_EQ( 10u, last.bytesDone );
	EXPECT_TRUE( last.bytesTotal == Uint64( 10 ) );
}

UTEST( VFSTransfer, directoryMergeRequiresExplicitFileOverwrite ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	const URI source( "mem://s/tree" );
	const URI nested = tmp.uri().withAppendedSegment( "nested" );
	const URI file = nested.withAppendedSegment( "file.txt" );
	mem->putDirectory( source.withAppendedSegment( "empty" ) );
	mem->putFile( source.withAppendedSegment( "nested" ).withAppendedSegment( "file.txt" ), "new" );
	ASSERT_TRUE( waitFor( vfs.makeDir( nested ) ) );
	ASSERT_TRUE( waitFor( vfs.writeAll( tmp.uri().withAppendedSegment( "unrelated" ), "keep" ) ) );
	// The ordinary Fail policy still rejects the existing root directory.
	EXPECT_EQ( VFSErrorCode::AlreadyExists,
			   codeOf( waitFor( vfs.copy( source, tmp.uri() ).completion() ) ) );
	CopyOptions options;
	options.overwrite = OverwritePolicy::MergeDirectories;
	auto copied = waitFor( vfs.copy( source, tmp.uri(), options ).completion() );
	ASSERT_TRUE( copied );
	EXPECT_EQ( 1u, copied.value().filesTransferred );
	EXPECT_STDSTREQ( "new", readString( vfs, file ) );
	EXPECT_STDSTREQ( "keep", readString( vfs, tmp.uri().withAppendedSegment( "unrelated" ) ) );
	ASSERT_TRUE(
		waitFor( vfs.stat( tmp.uri().withAppendedSegment( "empty" ) ) ).value().isDirectory() );

	ASSERT_TRUE( waitFor( vfs.writeAll( file, "existing" ) ) );
	auto conflict = waitFor( vfs.copy( source, tmp.uri(), options ).completion() );
	ASSERT_FALSE( conflict );
	EXPECT_EQ( VFSErrorCode::AlreadyExists, conflict.error().code );
	EXPECT_TRUE( conflict.error().uri == file );
	EXPECT_STDSTREQ( "existing", readString( vfs, file ) );
	// The policy also protects a file copied directly, without a directory root.
	EXPECT_EQ(
		VFSErrorCode::AlreadyExists,
		codeOf( waitFor(
			vfs.copy( source.withAppendedSegment( "nested" ).withAppendedSegment( "file.txt" ),
					  file, options )
				.completion() ) ) );
	options.overwrite = OverwritePolicy::Overwrite;
	ASSERT_TRUE( waitFor( vfs.copy( source, tmp.uri(), options ).completion() ) );
	EXPECT_STDSTREQ( "new", readString( vfs, file ) );
}

UTEST( VFSTransfer, resolvesNestedConflictsWithoutRestartingTheTree ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	for ( const auto* name : { "a.txt", "b.txt", "c.txt" } ) {
		mem->putFile( URI( std::string( "mem://test/source/sub/" ) + name ), "new" );
		mem->putFile( URI( std::string( "mem://test/destination/sub/" ) + name ), "old" );
	}
	int files = 0, folders = 0;
	CopyOptions options;
	TransferConflictResolver onConflict;
	onConflict = [&]( const TransferConflict& conflict, CancellationToken ) {
		ConflictResolution decision;
		if ( conflict.sourceInfo.isDirectory() ) {
			++folders;
			decision.action = ConflictAction::Overwrite;
		} else {
			++files;
			const auto name = conflict.source.getLastPathSegment();
			decision.action = name == "a.txt"	? ConflictAction::Skip
							  : name == "b.txt" ? ConflictAction::Overwrite
												: ConflictAction::Rename;
		}
		return readyValue<ConflictResolution>( std::move( decision ) );
	};
	auto result = waitFor(
		vfs.copy( URI( "mem://test/source" ), URI( "mem://test/destination" ), options, onConflict )
			.completion() );
	ASSERT_TRUE( result );
	EXPECT_EQ( 2, folders );
	EXPECT_EQ( 3, files );
	EXPECT_EQ( 2u, result.value().filesTransferred );
	EXPECT_EQ( 1u, result.value().filesSkipped );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/destination/sub/a.txt" ) ) );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/destination/sub/b.txt" ) ) );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/destination/sub/c.txt" ) ) );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/destination/sub/c (1).txt" ) ) );
}

UTEST( VFSTransfer, interactiveMoveKeepsSkippedSourcesAndRenamesWithoutConflicts ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://test/source/a" ), "new" );
	mem->putFile( URI( "mem://test/destination/a" ), "old" );
	CopyOptions options;
	TransferConflictResolver onConflict;
	onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>( ConflictResolution{ {}, ConflictAction::Skip } );
	};
	auto skipped = waitFor( vfs.move( URI( "mem://test/source/a" ),
									  URI( "mem://test/destination/a" ), options, onConflict )
								.completion() );
	ASSERT_TRUE( skipped );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/source/a" ) ) );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/destination/a" ) ) );
	auto moved = waitFor( vfs.move( URI( "mem://test/source/a" ), URI( "mem://test/destination/b" ),
									options, onConflict )
							  .completion() );
	ASSERT_TRUE( moved );
	EXPECT_TRUE( moved.value().renamed );
	EXPECT_EQ( VFSErrorCode::NotFound,
			   codeOf( waitFor( vfs.stat( URI( "mem://test/source/a" ) ) ) ) );
}

UTEST( VFSTransfer, interactiveOverwriteUsesNativeMovesAndRejectsTypeReplacement ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://test/source" ), "new" );
	mem->putFile( URI( "mem://test/destination" ), "old" );
	CopyOptions options;
	TransferConflictResolver onConflict;
	onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>(
			ConflictResolution{ {}, ConflictAction::Overwrite } );
	};
	auto moved = waitFor(
		vfs.move( URI( "mem://test/source" ), URI( "mem://test/destination" ), options, onConflict )
			.completion() );
	ASSERT_TRUE( moved );
	EXPECT_TRUE( moved.value().renamed );
	EXPECT_EQ( 0u, moved.value().bytesTransferred );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/destination" ) ) );
	mem->putDirectory( URI( "mem://test/folder" ) );
	EXPECT_EQ( VFSErrorCode::IsDirectory,
			   codeOf( waitFor( vfs.copy( URI( "mem://test/destination" ),
										  URI( "mem://test/folder" ), options, onConflict )
									.completion() ) ) );
	EXPECT_EQ( VFSErrorCode::NotDirectory,
			   codeOf( waitFor( vfs.copy( URI( "mem://test/folder" ),
										  URI( "mem://test/destination" ), options, onConflict )
									.completion() ) ) );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/destination" ) ) );
}

UTEST( VFSTransfer, interactiveDirectoryMoveAsksOncePerConflictAndKeepsSkippedEntries ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://test/source/skip" ), "new" );
	mem->putFile( URI( "mem://test/source/move" ), "move" );
	mem->putFile( URI( "mem://test/destination/skip" ), "old" );
	int folders = 0, files = 0;
	TransferConflictResolver onConflict = [&]( const TransferConflict& conflict,
											   CancellationToken ) {
		const bool folder = conflict.sourceInfo.isDirectory();
		folder ? ++folders : ++files;
		return readyValue<ConflictResolution>(
			ConflictResolution{ {}, folder ? ConflictAction::Overwrite : ConflictAction::Skip } );
	};
	auto moved = waitFor(
		vfs.move( URI( "mem://test/source" ), URI( "mem://test/destination" ), {}, onConflict )
			.completion() );
	ASSERT_TRUE( moved );
	EXPECT_EQ( 1, folders );
	EXPECT_EQ( 1, files );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/source/skip" ) ) );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/destination/skip" ) ) );
	EXPECT_STDSTREQ( "move", readString( vfs, URI( "mem://test/destination/move" ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound,
			   codeOf( waitFor( vfs.stat( URI( "mem://test/source/move" ) ) ) ) );
}

UTEST( VFSTransfer, overwriteOlderOnlyReplacesAnOlderDestination ) {
	class TimedProvider : public MemoryProvider {
	  public:
		Int64 destinationTime{ 40 };

		VFSTask<VFSFileInfo> stat( const URI& uri, const StatOptions& options,
								   CancellationToken token ) override {
			return MemoryProvider::stat( uri, options, token )
				.then( [time = uri.getLastPathSegment() == "source" ? 20 : destinationTime](
						   VFSResult<VFSFileInfo>&& result ) {
					if ( result )
						result.value().setModifiedTime( time );
					return std::move( result );
				} );
		}
	};
	VirtualFileSystem vfs;
	auto mem = std::make_shared<TimedProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://test/source" ), "new" );
	mem->putFile( URI( "mem://test/destination" ), "old" );
	CopyOptions options;
	TransferConflictResolver onConflict;
	onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>(
			ConflictResolution{ {}, ConflictAction::OverwriteOlder } );
	};
	auto skipped = waitFor(
		vfs.copy( URI( "mem://test/source" ), URI( "mem://test/destination" ), options, onConflict )
			.completion() );
	ASSERT_TRUE( skipped );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/destination" ) ) );
	mem->destinationTime = 10;
	auto overwritten = waitFor(
		vfs.copy( URI( "mem://test/source" ), URI( "mem://test/destination" ), options, onConflict )
			.completion() );
	ASSERT_TRUE( overwritten );
	EXPECT_EQ( 0u, overwritten.value().filesSkipped );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/destination" ) ) );
}

UTEST( VFSTransfer, conflictRenameValidatesNamesAndNeverReplacesExistingCandidates ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://test/source.txt" ), "new" );
	mem->putFile( URI( "mem://test/file.txt" ), "old" );
	mem->putFile( URI( "mem://test/file (1).txt" ), "keep" );
	CopyOptions options;
	TransferConflictResolver onConflict;
	onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>( ConflictResolution{ {}, ConflictAction::Rename } );
	};
	ASSERT_TRUE( waitFor( vfs.copy( URI( "mem://test/source.txt" ), URI( "mem://test/file.txt" ),
									options, onConflict )
							  .completion() ) );
	EXPECT_STDSTREQ( "keep", readString( vfs, URI( "mem://test/file (1).txt" ) ) );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/file (2).txt" ) ) );
	onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>(
			ConflictResolution{ "../escape", ConflictAction::Rename } );
	};
	EXPECT_EQ( VFSErrorCode::InvalidURI,
			   codeOf( waitFor( vfs.copy( URI( "mem://test/source.txt" ),
										  URI( "mem://test/file.txt" ), options, onConflict )
									.completion() ) ) );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/file.txt" ) ) );
}

UTEST( VFSTransfer, conflictRenameProtectsACandidateCreatedDuringPublication ) {
	class RacingProvider : public MemoryProvider {
	  public:
		VFSTask<void> rename( const URI& from, const URI& to, const RenameOptions& options,
							  CancellationToken token ) override {
			if ( !mCollided && to.getLastPathSegment() == "file (1).txt" ) {
				mCollided = true;
				putFile( to, "concurrent file" );
			}
			return MemoryProvider::rename( from, to, options, std::move( token ) );
		}

	  private:
		bool mCollided{ false };
	};
	for ( const auto action :
		  { ConflictAction::Rename, ConflictAction::Skip, ConflictAction::Overwrite } ) {
		VirtualFileSystem vfs;
		auto mem = std::make_shared<RacingProvider>();
		vfs.registerProvider( mem );
		mem->putFile( URI( "mem://test/source.txt" ), "new" );
		mem->putFile( URI( "mem://test/file.txt" ), "old" );
		CopyOptions options;
		options.overwrite = OverwritePolicy::Overwrite;
		TaskResolver<VFSResult<ConflictResolution>> resolve;
		auto pending = VFSTask<ConflictResolution>::create( resolve );
		TransferConflictResolver onConflict = [&, first = true]( const TransferConflict&,
																 CancellationToken ) mutable {
			if ( first ) {
				first = false;
				return std::move( pending );
			}
			return readyValue<ConflictResolution>( ConflictResolution{ {}, action } );
		};
		auto transfer = vfs.copy( URI( "mem://test/source.txt" ), URI( "mem://test/file.txt" ),
								  options, onConflict );
		TransferProgress last;
		bool bounded = true;
		// Hold the first decision until subscribed, so even a fast worker is observed.
		auto subscription = transfer.onProgress( [&]( const TransferProgress& progress ) {
			last = progress;
			bounded =
				bounded && ( !progress.bytesTotal || progress.bytesDone <= *progress.bytesTotal );
		} );
		resolve( Ok( ConflictResolution{ {}, ConflictAction::Rename } ) );
		auto result = waitFor( transfer.completion() );
		ASSERT_TRUE( result );
		EXPECT_TRUE( bounded );
		EXPECT_EQ( 3u, last.bytesDone );
		EXPECT_EQ( 1u, last.filesDone );
		EXPECT_EQ( action == ConflictAction::Skip ? 0u : 3u, result.value().bytesTransferred );
		EXPECT_EQ( action == ConflictAction::Skip ? 1u : 0u, result.value().filesSkipped );
		EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/file.txt" ) ) );
		EXPECT_STDSTREQ( action == ConflictAction::Overwrite ? "new" : "concurrent file",
						 readString( vfs, URI( "mem://test/file (1).txt" ) ) );
		if ( action == ConflictAction::Rename ) {
			EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://test/file (1) (1).txt" ) ) );
		}
	}
}

UTEST( VFSTransfer, cancellingWhileAConflictDecisionIsPendingDoesNotWaitForTheUI ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://test/source" ), "new" );
	mem->putFile( URI( "mem://test/destination" ), "old" );
	TaskResolver<VFSResult<ConflictResolution>> resolve;
	auto pending = VFSTask<ConflictResolution>::create( resolve );
	std::atomic<bool> requested{ false };
	CopyOptions options;
	TransferConflictResolver onConflict;
	onConflict = [&]( const TransferConflict&, CancellationToken ) {
		requested = true;
		return std::move( pending );
	};
	auto transfer = vfs.copy( URI( "mem://test/source" ), URI( "mem://test/destination" ), options,
							  onConflict );
	auto completion = transfer.completion();
	TestLoop loop;
	EXPECT_TRUE( loop.runUntil( [&] { return requested.load(); } ) );
	transfer.cancel();
	EXPECT_TRUE( loop.runUntil( [&] { return completion.isReady(); } ) );
	resolve( Ok( ConflictResolution{} ) );
	EXPECT_EQ( VFSErrorCode::Cancelled, codeOf( waitFor( std::move( completion ) ) ) );
	EXPECT_STDSTREQ( "old", readString( vfs, URI( "mem://test/destination" ) ) );
}

UTEST( VFSTransfer, moveNeverRemovesUncopiedSources ) {
	VirtualFileSystem vfs;
	auto memA = std::make_shared<MemoryProvider>( "mema" );
	auto memB = std::make_shared<MemoryProvider>( "memb" );
	vfs.registerProvider( memA );
	vfs.registerProvider( memB );
	memA->putFile( URI( "mema://x/src/keep.txt" ), "source-keep" );
	memA->putFile( URI( "mema://x/src/move.txt" ), "source-move" );
	memB->putFile( URI( "memb://x/dst/keep.txt" ), "destination" );

	CopyOptions options;
	options.overwrite = OverwritePolicy::Skip;
	auto result =
		waitFor( vfs.move( URI( "mema://x/src" ), URI( "memb://x/dst" ), options ).completion() );
	EXPECT_TRUE( result.hasValue() );
	EXPECT_FALSE( result.value().renamed );
	EXPECT_EQ( 1u, result.value().filesTransferred );
	EXPECT_EQ( 1u, result.value().filesSkipped );
	// The moved file left the source; the skipped one (and its directory) stayed.
	EXPECT_FALSE( memA->fileContent( URI( "mema://x/src/move.txt" ) ).has_value() );
	EXPECT_STDSTREQ( "source-keep", *memA->fileContent( URI( "mema://x/src/keep.txt" ) ) );
	EXPECT_STDSTREQ( "destination", *memB->fileContent( URI( "memb://x/dst/keep.txt" ) ) );
	EXPECT_STDSTREQ( "source-move", *memB->fileContent( URI( "memb://x/dst/move.txt" ) ) );
}

UTEST( VFSTransfer, sameProviderMoveRenames ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://m/a/f.txt" ), "f" );
	Uint64 before = mem->operationCount();
	auto result = waitFor( vfs.move( URI( "mem://m/a" ), URI( "mem://m/b" ) ).completion() );
	EXPECT_TRUE( result.hasValue() && result.value().renamed );
	EXPECT_EQ( before + 1, mem->operationCount() );
	EXPECT_STDSTREQ( "f", *mem->fileContent( URI( "mem://m/b/f.txt" ) ) );
	// A directory cannot be copied into itself.
	auto self = waitFor( vfs.copy( URI( "mem://m/b" ), URI( "mem://m/b/inner" ) ).completion() );
	EXPECT_EQ( VFSErrorCode::InvalidOperation, codeOf( self ) );
}

UTEST( VFSTransfer, nativeMoveDoesNotRequireRemoveCapability ) {
	class RenameOnlyProvider : public MemoryProvider {
	  public:
		ProviderCapabilities capabilities( const URI& uri ) const override {
			return MemoryProvider::capabilities( uri ).set( VFSCapability::Remove, false );
		}
	};
	VirtualFileSystem vfs;
	auto mem = std::make_shared<RenameOnlyProvider>();
	vfs.registerProvider( mem );
	const URI source( "mem://m/source" );
	const URI destination( "mem://m/destination" );
	mem->putFile( source, "source" );
	auto moved = waitFor( vfs.move( source, destination ).completion() );
	ASSERT_TRUE( moved.hasValue() );
	EXPECT_TRUE( moved.value().renamed );
	EXPECT_FALSE( mem->fileContent( source ).has_value() );
	EXPECT_STDSTREQ( "source", readString( vfs, destination ) );

	// A rejected native rename must not fall back to copying when removal is unavailable.
	mem->putFile( source, "keep source" );
	CopyOptions options;
	options.overwrite = OverwritePolicy::Skip;
	moved = waitFor( vfs.move( source, destination, options ).completion() );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( moved ) );
	EXPECT_STDSTREQ( "keep source", readString( vfs, source ) );
	EXPECT_STDSTREQ( "source", readString( vfs, destination ) );
}

UTEST( VFSTransfer, cancellation ) {
	VirtualFileSystem vfs;
	auto pool = ThreadPool::createShared( 1 );
	// Asynchronous provider so the transfer is still running when cancelled.
	auto mem = std::make_shared<MemoryProvider>( "mem", pool.get() );
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://c/big" ), std::string( 8 * 1024 * 1024, 'z' ) );
	CopyOptions options;
	options.chunkSize = 4096;
	Transfer transfer = vfs.copy( URI( "mem://c/big" ), URI( "mem://c/copy" ), options );
	auto completion = transfer.completion();
	transfer.cancel();
	auto result = waitFor( std::move( completion ) );
	EXPECT_TRUE( result.hasError() );
	EXPECT_EQ( VFSErrorCode::Cancelled, codeOf( result ) );
	// The partial destination is removed.
	EXPECT_FALSE( mem->fileContent( URI( "mem://c/copy" ) ).has_value() );
	vfs.unregisterProvider( "mem" );
}

// ---------------------------------------------------------------------------------------------
// res:// provider
// ---------------------------------------------------------------------------------------------

UTEST( VFSResource, matchesPackFileIndex ) {
	TempDir tmp;
	// A directory pack feeds the same index as zip packs (see zipPackWithSeveralFiles).
	FileSystem::makeDir( tmp.path + "pack/vfs-test/fonts", true );
	FileSystem::makeDir( tmp.path + "pack/vfs-test/themes", true );
	FileSystem::fileWrite( tmp.path + "pack/vfs-test/fonts/a.ttf",
						   std::string_view( "font-data" ) );
	FileSystem::fileWrite( tmp.path + "pack/vfs-test/themes/x.css", std::string_view( "css" ) );
	DirectoryPack pack;
	EXPECT_TRUE( pack.open( tmp.path + "pack" ) );
	auto* index = PackFileIndex::instance();
	EXPECT_TRUE( index->fileExists( "vfs-test/fonts/a.ttf" ) );
	EXPECT_TRUE( index->directoryExists( "vfs-test/fonts" ) );

	VirtualFileSystem vfs;
	auto info = waitFor( vfs.stat( URI( "res:///vfs-test/fonts/a.ttf" ) ) );
	EXPECT_TRUE( info && info.value().isRegularFile() );
	auto dirInfo = waitFor( vfs.stat( URI( "res:///vfs-test" ) ) );
	EXPECT_TRUE( dirInfo && dirInfo.value().isDirectory() );
	auto missing = waitFor( vfs.stat( URI( "res:///vfs-test/nope" ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( missing ) );

	auto listed = waitFor( vfs.listAll( URI( "res:///vfs-test" ) ) );
	auto names = sortedNames( listed.value() );
	EXPECT_EQ( 2u, names.size() );
	if ( names.size() != 2 )
		return;
	EXPECT_STDSTREQ( "fonts", names[0] );
	EXPECT_STDSTREQ( "themes", names[1] );
	// Same files as the legacy index API.
	auto legacy = index->filesGetInPath( "vfs-test/fonts" );
	auto fonts = waitFor( vfs.listAll( URI( "res:///vfs-test/fonts" ) ) );
	EXPECT_EQ( legacy.size(), fonts.value().size() );

	EXPECT_STDSTREQ( "font-data", readString( vfs, URI( "res:///vfs-test/fonts/a.ttf" ) ) );
	auto write = waitFor( vfs.writeAll( URI( "res:///vfs-test/new" ), std::string_view( "x" ) ) );
	EXPECT_TRUE( write.hasError() );
	auto mk = waitFor( vfs.makeDir( URI( "res:///vfs-test/dir" ) ) );
	EXPECT_EQ( VFSErrorCode::ReadOnly, codeOf( mk ) );

	pack.close();
	EXPECT_FALSE( index->directoryExists( "vfs-test" ) );
	auto gone = waitFor( vfs.stat( URI( "res:///vfs-test/fonts/a.ttf" ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( gone ) );
}

UTEST( VFSResource, zipPackWithSeveralFiles ) {
	TempDir tmp;
	std::string zipPath = tmp.path + "pack.zip";
	{
		// All queued sources must survive until finalization, including empty entries.
		// Older per-entry rewrites could fail on Windows and silently drop later files.
		Zip zip;
		ASSERT_TRUE( zip.create( zipPath ) );
		std::vector<Uint8> a{ 'a', '1' }, b{ 'b', '2' }, c{ 'c', '3' };
		EXPECT_TRUE( zip.addFile( a, "vfs-zip/a.txt" ) );
		EXPECT_TRUE( zip.addFile( b, "vfs-zip/sub/b.txt" ) );
		EXPECT_TRUE( zip.addFile( c, "vfs-zip/sub/c.txt" ) );
		std::vector<Uint8> empty;
		EXPECT_TRUE( zip.addFile( empty, "vfs-zip/empty.txt" ) );
		EXPECT_TRUE( zip.addFile( empty, "vfs-zip/empty-dir/" ) );
		EXPECT_TRUE( zip.close() );
	}

	Zip zip;
	ASSERT_TRUE( zip.open( zipPath ) );
	EXPECT_EQ( 4u, zip.getFileList().size() );
	std::vector<Uint8> data;
	EXPECT_TRUE( zip.extractFileToMemory( "vfs-zip/sub/c.txt", data ) );
	EXPECT_STDSTREQ( "c3", std::string( data.begin(), data.end() ) );

	VirtualFileSystem vfs;
	EXPECT_STDSTREQ( "a1", readString( vfs, URI( "res:///vfs-zip/a.txt" ) ) );
	EXPECT_STDSTREQ( "b2", readString( vfs, URI( "res:///vfs-zip/sub/b.txt" ) ) );
	EXPECT_STDSTREQ( "", readString( vfs, URI( "res:///vfs-zip/empty.txt" ) ) );
	EXPECT_FALSE( PackFileIndex::instance()->fileExists( "vfs-zip/empty-dir" ) );
	auto listed = waitFor( vfs.listAll( URI( "res:///vfs-zip/sub" ) ) );
	ASSERT_TRUE( listed.hasValue() );
	EXPECT_EQ( 2u, listed.value().size() );
	zip.close();
}

// ---------------------------------------------------------------------------------------------
// Watching
// ---------------------------------------------------------------------------------------------

UTEST( VFSWatch, localEventsAreDeliveredThroughExecutor ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto opened = waitFor( vfs.watch( tmp.uri(), WatchOptions{ true } ) );
	EXPECT_TRUE( opened.hasValue() );
	if ( !opened )
		return;
	// Declared before the watch: destroyed after it, which stops delivering to them first.
	TestLoop loop;
	EventCollector collector;
	WatchHandle watch( std::move( opened ).value() );
	EXPECT_TRUE( watch.status() == WatchStatus::Active || watch.status() == WatchStatus::Polling );
	watch.onEvents( loop, collector.callback() );

	EXPECT_TRUE( FileSystem::fileWrite( tmp.path + "a.txt", std::string_view( "1" ) ) );
	EXPECT_TRUE( loop.runUntil( [&] { return collector.has( WatchEventType::Added, "a.txt" ); } ) );

	FileSystem::makeDir( tmp.path + "sub" );
	EXPECT_TRUE( loop.runUntil( [&] { return collector.has( WatchEventType::Added, "sub" ); } ) );
	Sys::sleep( Milliseconds( 50 ) );
	EXPECT_TRUE( FileSystem::fileWrite( tmp.path + "sub/b.txt", std::string_view( "2" ) ) );
	EXPECT_TRUE(
		loop.runUntil( [&] { return collector.has( WatchEventType::Added, "sub/b.txt" ); } ) );

	EXPECT_TRUE( FileSystem::fileRemove( tmp.path + "a.txt" ) );
	EXPECT_TRUE(
		loop.runUntil( [&] { return collector.has( WatchEventType::Removed, "a.txt" ); } ) );

	// A burst is coalesced into few batches.
	int before = collector.batches.load();
	for ( int i = 0; i < 50; ++i ) {
		FileSystem::fileWrite( tmp.path + "burst" + String::toString( i ),
							   std::string_view( "x" ) );
	}
	EXPECT_TRUE(
		loop.runUntil( [&] { return collector.has( WatchEventType::Added, "burst49" ); } ) );
	EXPECT_LT( collector.batches.load() - before, 50 );

	// After reset no callback runs anymore.
	watch.reset();
	int after = collector.batches.load();
	FileSystem::fileWrite( tmp.path + "late.txt", std::string_view( "x" ) );
	Sys::sleep( Milliseconds( 200 ) );
	loop.drain();
	EXPECT_EQ( after, collector.batches.load() );
}

UTEST( VFSWatch, twoWatchesOnTheSameDirectoryShareNotifications ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto a = waitFor( vfs.watch( tmp.uri() ) );
	auto b = waitFor( vfs.watch( tmp.uri() ) );
	EXPECT_TRUE( a.hasValue() && b.hasValue() );
	if ( !a || !b )
		return;
	// Declared before the watch: destroyed after it, which stops delivering to them first.
	TestLoop loop;
	EventCollector ca, cb;
	WatchHandle wa( std::move( a ).value() );
	WatchHandle wb( std::move( b ).value() );
	wa.onEvents( loop, ca.callback() );
	wb.onEvents( loop, cb.callback() );
	FileSystem::fileWrite( tmp.path + "shared.txt", std::string_view( "x" ) );
	EXPECT_TRUE( loop.runUntil( [&] {
		return ca.has( WatchEventType::Added, "shared.txt" ) &&
			   cb.has( WatchEventType::Added, "shared.txt" );
	} ) );
	// Dropping one keeps the other alive.
	wa.reset();
	FileSystem::fileWrite( tmp.path + "second.txt", std::string_view( "x" ) );
	EXPECT_TRUE( loop.runUntil( [&] { return cb.has( WatchEventType::Added, "second.txt" ); } ) );
}

UTEST( VFSWatch, pollingBackendForProvidersWithoutNotifications ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putFile( URI( "mem://w/dir/existing.txt" ), "1" );
	WatchOptions options;
	options.pollingInterval = Milliseconds( 20 );
	options.recursive = true;
	auto opened = waitFor( vfs.watch( URI( "mem://w/dir" ), options ) );
	EXPECT_TRUE( opened.hasValue() );
	if ( !opened )
		return;
	// Declared before the watch: destroyed after it, which stops delivering to them first.
	TestLoop loop;
	EventCollector collector;
	WatchHandle watch( std::move( opened ).value() );
	EXPECT_EQ( WatchStatus::Polling, watch.status() );
	watch.onEvents( loop, collector.callback() );

	mem->putFile( URI( "mem://w/dir/new.txt" ), "2" );
	mem->putFile( URI( "mem://w/dir/sub/deep.txt" ), "3" );
	EXPECT_TRUE(
		loop.runUntil( [&] { return collector.has( WatchEventType::Added, "sub/deep.txt" ); } ) );
	EXPECT_TRUE( collector.has( WatchEventType::Added, "new.txt" ) );
	mem->putFile( URI( "mem://w/dir/existing.txt" ), "changed" );
	EXPECT_TRUE( loop.runUntil(
		[&] { return collector.has( WatchEventType::Modified, "existing.txt" ); } ) );
	waitFor( vfs.remove( URI( "mem://w/dir/new.txt" ) ) );
	EXPECT_TRUE(
		loop.runUntil( [&] { return collector.has( WatchEventType::Removed, "new.txt" ); } ) );

	// Losing the root reports a rescan.
	waitFor( vfs.remove( URI( "mem://w/dir" ), RemoveOptions{ true } ) );
	EXPECT_TRUE(
		loop.runUntil( [&] { return collector.has( WatchEventType::RescanRequired, "" ); } ) );
}

UTEST( VFSWatch, unsupportedWithoutPolling ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	mem->putDirectory( URI( "mem://u/d" ) );
	WatchOptions options;
	options.allowPolling = false;
	auto result = waitFor( vfs.watch( URI( "mem://u/d" ), options ) );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( result ) );
}

// ---------------------------------------------------------------------------------------------
// Data safety: copies, moves and saves never lose existing data
// ---------------------------------------------------------------------------------------------

namespace {

/** Every read fails: a copy from it fails after the destination was opened. */
class FailingReadHandle : public FileHandleImpl {
  public:
	VFSTask<size_t> read( Uint64, std::span<Uint8>, CancellationToken ) override {
		return readyError<size_t>( VFSErrorCode::IO, URI(), "injected read failure" );
	}

	VFSTask<size_t> write( Uint64, std::span<const Uint8>, CancellationToken ) override {
		return readyError<size_t>( VFSErrorCode::IO, URI() );
	}

	VFSTask<void> truncate( Uint64 ) override { return readyValue<void>(); }

	VFSTask<void> flush() override { return readyValue<void>(); }

	VFSTask<VFSFileInfo> stat() override {
		return readyError<VFSFileInfo>( VFSErrorCode::Unsupported, URI() );
	}

	VFSTask<void> close() override { return readyValue<void>(); }

	ProviderCapabilities capabilities() const override { return {}; }
};

class FailingReadProvider : public MemoryProvider {
  public:
	FailingReadProvider() : MemoryProvider( "fault" ) {}

	VFSTask<FileHandle> open( const URI& uri, const OpenOptions&, CancellationToken ) override {
		return readyValue<FileHandle>( uri, std::make_shared<FailingReadHandle>() );
	}
};

class NonAtomicMemoryProvider : public MemoryProvider {
  public:
	ProviderCapabilities capabilities( const URI& uri ) const override {
		auto caps = MemoryProvider::capabilities( uri );
		return caps.set( VFSCapability::AtomicReplace, false );
	}
};

/** Publishes another application's destination after the transfer's existence check. */
class RacingReadHandle : public FailingReadHandle {
  public:
	explicit RacingReadHandle( std::shared_ptr<MemoryProvider> destination ) :
		mDestination( std::move( destination ) ) {}

	VFSTask<size_t> read( Uint64 offset, std::span<Uint8> data, CancellationToken ) override {
		if ( offset != 0 )
			return readyValue<size_t>( 0 );
		mDestination->putFile( URI( "mem://t/destination" ), "concurrently created data" );
		data[0] = 'x';
		return readyValue<size_t>( 1 );
	}

  private:
	std::shared_ptr<MemoryProvider> mDestination;
};

class RacingReadProvider : public MemoryProvider {
  public:
	explicit RacingReadProvider( std::shared_ptr<MemoryProvider> destination ) :
		MemoryProvider( "race" ), mDestination( std::move( destination ) ) {}

	VFSTask<FileHandle> open( const URI& uri, const OpenOptions&, CancellationToken ) override {
		return readyValue<FileHandle>( uri, std::make_shared<RacingReadHandle>( mDestination ) );
	}

  private:
	std::shared_ptr<MemoryProvider> mDestination;
};

} // namespace

UTEST( VFSSafety, unsafeReplacementIsRefusedWithoutAtomicReplace ) {
	VirtualFileSystem vfs;
	auto destination = std::make_shared<NonAtomicMemoryProvider>();
	auto source = std::make_shared<FailingReadProvider>();
	vfs.registerProvider( destination );
	vfs.registerProvider( source );
	source->putFile( URI( "fault://t/source" ), "new content" );
	destination->putFile( URI( "mem://t/destination" ), "valuable data" );
	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	auto result = waitFor(
		vfs.copy( URI( "fault://t/source" ), URI( "mem://t/destination" ), options ).completion() );
	ASSERT_FALSE( result.hasValue() );
	EXPECT_EQ( VFSErrorCode::Unsupported, result.error().code );
	EXPECT_STDSTREQ( "valuable data", *destination->fileContent( URI( "mem://t/destination" ) ) );
	// A new file still needs only a no-replace rename, not atomic replacement support.
	auto memory = std::make_shared<MemoryProvider>( "source" );
	memory->putFile( URI( "source://t/file" ), "new content" );
	vfs.registerProvider( memory );
	EXPECT_TRUE(
		waitFor( vfs.copy( URI( "source://t/file" ), URI( "mem://t/new" ) ).completion() ) );
	EXPECT_STDSTREQ( "new content", *destination->fileContent( URI( "mem://t/new" ) ) );
}

UTEST( VFSSafety, concurrentDestinationRespectsFailAndSkip ) {
	for ( auto policy :
		  { OverwritePolicy::Fail, OverwritePolicy::Skip, OverwritePolicy::MergeDirectories } ) {
		VirtualFileSystem vfs;
		auto destination = std::make_shared<MemoryProvider>();
		auto source = std::make_shared<RacingReadProvider>( destination );
		source->putFile( URI( "race://t/source" ), "x" );
		vfs.registerProvider( destination );
		vfs.registerProvider( source );
		CopyOptions options;
		options.overwrite = policy;
		auto result =
			waitFor( vfs.move( URI( "race://t/source" ), URI( "mem://t/destination" ), options )
						 .completion() );
		if ( policy != OverwritePolicy::Skip ) {
			ASSERT_FALSE( result.hasValue() );
			EXPECT_EQ( VFSErrorCode::AlreadyExists, result.error().code );
		} else {
			ASSERT_TRUE( result.hasValue() );
			EXPECT_EQ( 1u, result.value().filesSkipped );
			EXPECT_EQ( 0u, result.value().sourcesRemoved );
		}
		EXPECT_STDSTREQ( "concurrently created data",
						 *destination->fileContent( URI( "mem://t/destination" ) ) );
		EXPECT_TRUE( source->fileContent( URI( "race://t/source" ) ).has_value() );
	}
}

UTEST( VFSSafety, failedOverwriteKeepsTheDestination ) {
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	auto fault = std::make_shared<FailingReadProvider>();
	vfs.registerProvider( mem );
	vfs.registerProvider( fault );
	fault->putFile( URI( "fault://t/source" ), "new content" );
	mem->putFile( URI( "mem://t/file" ), "valuable data" );
	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	auto result = waitFor(
		vfs.copy( URI( "fault://t/source" ), URI( "mem://t/file" ), options ).completion() );
	EXPECT_FALSE( result.hasValue() );
	EXPECT_STDSTREQ( "valuable data", readString( vfs, URI( "mem://t/file" ) ) );
	// No temporary is left behind.
	auto listed = waitFor( vfs.listAll( URI( "mem://t/" ) ) );
	ASSERT_TRUE( listed.hasValue() );
	EXPECT_EQ( 1u, listed.value().size() );
}

UTEST( VFSSafety, writeAllCreateParentsWithOneOrchestrationThread ) {
	// writeAll() runs on the orchestration pool: creating the parents must not wait on another
	// job of that pool.
	VirtualFileSystem::Config config;
	config.registerDefaultProviders = false;
	config.orchestrationThreads = 1;
	VirtualFileSystem vfs( config );
	vfs.registerProvider( std::make_shared<MemoryProvider>() );
	WriteOptions options;
	options.createParents = true;
	auto task = vfs.writeAll( URI( "mem://t/new/dir/file" ), std::string_view( "data" ), options );
	ASSERT_EQ( TaskState::Ready, task.waitFor( Seconds( 5 ).toChrono() ) );
	EXPECT_TRUE( std::move( task ).takeValue().hasValue() );
	EXPECT_STDSTREQ( "data", readString( vfs, URI( "mem://t/new/dir/file" ) ) );
}

#if EE_PLATFORM != EE_PLATFORM_WIN

UTEST( VFSTransfer, interactiveSymlinkMoveRemainsANativeRename ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto source = tmp.uri().withAppendedSegment( "source-link" );
	auto destination = tmp.uri().withAppendedSegment( "destination" );
	ASSERT_EQ( 0, ::symlink( "target", source.getFSPath().c_str() ) );
	ASSERT_TRUE( waitFor( vfs.writeAll( destination, "old" ) ) );
	TransferConflictResolver onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>(
			ConflictResolution{ {}, ConflictAction::Overwrite } );
	};
	auto moved = waitFor( vfs.move( source, destination, {}, onConflict ).completion() );
	ASSERT_TRUE( moved );
	EXPECT_TRUE( moved.value().renamed );
	auto link = waitFor( vfs.stat( destination, StatOptions{ false } ) );
	ASSERT_TRUE( link );
	EXPECT_TRUE( link.value().isSymlink() );
	EXPECT_STDSTREQ( "target", link.value().symlinkTarget );
}

UTEST( VFSTransfer, renamedDirectoryCannotAliasItsSource ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	auto source = tmp.uri().withAppendedSegment( "source" );
	auto inside = source.withAppendedSegment( "inside" );
	auto destination = tmp.uri().withAppendedSegment( "destination" );
	auto alias = tmp.uri().withAppendedSegment( "alias" );
	ASSERT_TRUE( waitFor( vfs.makeDirs( inside ) ) );
	ASSERT_TRUE( waitFor( vfs.makeDir( destination ) ) );
	ASSERT_EQ( 0, ::symlink( inside.getFSPath().c_str(), alias.getFSPath().c_str() ) );
	TransferConflictResolver onConflict = []( const TransferConflict&, CancellationToken ) {
		return readyValue<ConflictResolution>(
			ConflictResolution{ "alias", ConflictAction::Rename } );
	};
	auto copied = waitFor( vfs.copy( source, destination, {}, onConflict ).completion() );
	EXPECT_EQ( VFSErrorCode::InvalidOperation, codeOf( copied ) );
	EXPECT_TRUE( waitFor( vfs.stat( inside ) ).hasValue() );
}

UTEST( VFSSafety, copyOntoAHardLinkKeepsTheSource ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI source = tmp.uri().withAppendedSegment( "file" );
	URI alias = tmp.uri().withAppendedSegment( "hardlink" );
	ASSERT_TRUE( waitFor( vfs.writeAll( source, std::string_view( "valuable data" ) ) ) );
	const int linked = ::link( source.getFSPath().c_str(), alias.getFSPath().c_str() );
	if ( linked != 0 && ( errno == EPERM || errno == ENOTSUP || errno == EOPNOTSUPP ) )
		UTEST_SKIP( "File system has no hard links" );
	ASSERT_EQ( 0, linked );
	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	waitFor( vfs.copy( source, alias, options ).completion() );
	EXPECT_STDSTREQ( "valuable data", readString( vfs, source ) );
	EXPECT_STDSTREQ( "valuable data", readString( vfs, alias ) );
}

UTEST( VFSSafety, copyOntoASymlinkToTheSourceFails ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI source = tmp.uri().withAppendedSegment( "file" );
	URI alias = tmp.uri().withAppendedSegment( "link" );
	ASSERT_TRUE( waitFor( vfs.writeAll( source, std::string_view( "valuable data" ) ) ) );
	ASSERT_EQ( 0, ::symlink( source.getFSPath().c_str(), alias.getFSPath().c_str() ) );
	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	auto result = waitFor( vfs.copy( source, alias, options ).completion() );
	EXPECT_EQ( VFSErrorCode::InvalidOperation, codeOf( result ) );
	EXPECT_STDSTREQ( "valuable data", readString( vfs, source ) );
}

UTEST( VFSSafety, movingADirectorySymlinkAcrossProvidersKeepsItsTarget ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	vfs.registerProvider( std::make_shared<MemoryProvider>() );
	URI real = tmp.uri().withAppendedSegment( "real" );
	URI link = tmp.uri().withAppendedSegment( "link" );
	ASSERT_TRUE( waitFor( vfs.makeDirs( real ) ) );
	ASSERT_TRUE(
		waitFor( vfs.writeAll( real.withAppendedSegment( "file" ), std::string_view( "data" ) ) ) );
	ASSERT_EQ( 0, ::symlink( real.getFSPath().c_str(), link.getFSPath().c_str() ) );
	auto result = waitFor( vfs.move( link, URI( "mem://t/moved" ) ).completion() );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( result ) );
	EXPECT_STDSTREQ( "data", readString( vfs, real.withAppendedSegment( "file" ) ) );
	EXPECT_TRUE( waitFor( vfs.stat( link, StatOptions{ false } ) ).hasValue() );
}

UTEST( VFSSafety, atomicSaveKeepsTheExactMode ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	URI file = tmp.uri().withAppendedSegment( "file" );
	ASSERT_TRUE( waitFor( vfs.writeAll( file, std::string_view( "v1" ) ) ) );
	ASSERT_TRUE( waitFor( vfs.setPermissions( file, 0777 ) ) );
	mode_t mask = ::umask( 0077 );
	auto saved = waitFor( vfs.writeAll( file, std::string_view( "v2" ) ) );
	::umask( mask );
	ASSERT_TRUE( saved.hasValue() );
	EXPECT_EQ( 0777u, *saved.value().permissions() );
	EXPECT_STDSTREQ( "v2", readString( vfs, file ) );
}

#endif

UTEST( VFSWatch, localRegistrationRunsOnThePool ) {
	// Registering touches the filesystem (slow mounts block): it must not run on the caller's
	// (UI) thread. With the backend's pool busy, watch() returns a pending task.
	TempDir tmp;
	auto pool = ThreadPool::createShared( 1 );
	std::mutex gate;
	std::unique_lock<std::mutex> hold( gate );
	pool->run( [&gate] { std::lock_guard<std::mutex> wait( gate ); } );
	auto backend = std::make_shared<LocalWatchBackend>( pool );
	WatchManager manager;
	manager.registerBackend( "file", backend );
	auto task = manager.watch( tmp.uri() );
	EXPECT_EQ( TaskState::Pending, task.state() );
	hold.unlock();
	ASSERT_EQ( TaskState::Ready, task.waitFor( Seconds( 5 ).toChrono() ) );
	auto handle = std::move( task ).takeValue();
	ASSERT_TRUE( handle.hasValue() );
	EXPECT_EQ( WatchStatus::Active, handle.value().status() );
	handle.value().reset();
}

namespace {

/** open() blocks until released: a transfer reading from it keeps its thread busy. */
class GatedProvider : public MemoryProvider {
  public:
	GatedProvider() : MemoryProvider( "gated" ) {}

	VFSTask<FileHandle> open( const URI& uri, const OpenOptions& options,
							  CancellationToken token ) override {
		{
			std::unique_lock<std::mutex> lock( mMutex );
			mOpened = true;
			mChanged.notify_all();
			mChanged.wait( lock, [this] { return mReleased; } );
		}
		return MemoryProvider::open( uri, options, std::move( token ) );
	}

	void waitOpened() {
		std::unique_lock<std::mutex> lock( mMutex );
		mChanged.wait_for( lock, Seconds( 5 ).toChrono(), [this] { return mOpened; } );
	}

	void release() {
		std::lock_guard<std::mutex> lock( mMutex );
		mReleased = true;
		mChanged.notify_all();
	}

  private:
	std::mutex mMutex;
	std::condition_variable mChanged;
	bool mOpened{ false };
	bool mReleased{ false };
};

} // namespace

UTEST( VFSSafety, transfersDoNotDelayOtherOperations ) {
	// Copies run on their own pool: with every transfer thread busy, saves still complete.
	VirtualFileSystem::Config config;
	config.registerDefaultProviders = false;
	config.orchestrationThreads = 1;
	config.transferThreads = 1;
	VirtualFileSystem vfs( config );
	auto mem = std::make_shared<MemoryProvider>();
	auto gated = std::make_shared<GatedProvider>();
	vfs.registerProvider( mem );
	vfs.registerProvider( gated );
	gated->putFile( URI( "gated://t/big" ), std::string( 1024, 'x' ) );
	Transfer transfer = vfs.copy( URI( "gated://t/big" ), URI( "mem://t/copy" ) );
	gated->waitOpened();
	auto saved = vfs.writeAll( URI( "mem://t/other" ), std::string_view( "data" ) );
	EXPECT_EQ( TaskState::Ready, saved.waitFor( Seconds( 5 ).toChrono() ) );
	gated->release();
	auto done = transfer.completion();
	ASSERT_EQ( TaskState::Ready, done.waitFor( Seconds( 5 ).toChrono() ) );
	EXPECT_TRUE( std::move( done ).takeValue().hasValue() );
}

// ---------------------------------------------------------------------------------------------
// Network mounts: an unreachable server never blocks local folders, and its calls time out
// ---------------------------------------------------------------------------------------------

namespace {

/** Holds the calls that wait on it, like a server that stopped answering, until opened. */
class Gate {
  public:
	void wait() {
		std::unique_lock<std::mutex> lock( mMutex );
		mOpened.wait( lock, [this] { return mOpen; } );
	}

	/** @return Whether it opened within timeout. */
	bool waitFor( Time timeout ) {
		std::unique_lock<std::mutex> lock( mMutex );
		return mOpened.wait_for( lock, timeout.toChrono(), [this] { return mOpen; } );
	}

	void open() {
		std::lock_guard<std::mutex> lock( mMutex );
		mOpen = true;
		mOpened.notify_all();
	}

  private:
	std::mutex mMutex;
	std::condition_variable mOpened;
	bool mOpen{ false };
};

/** Paths under /net are on a network mount; everything else is local. */
std::optional<LocalIOScheduler::NetworkMount> fakeNetworkMount( const std::string& path ) {
	if ( path.rfind( "/net", 0 ) == 0 )
		return LocalIOScheduler::NetworkMount{ "/net", "server:/export" };
	return std::nullopt;
}

std::atomic<int> sResolvedTwice{ 0 };

} // namespace

UTEST( LocalIOScheduler, hungMountTimesOutWithoutBlockingLocalCalls ) {
	sResolvedTwice = 0;
	auto previous = TaskDiagnostics::setHandler( []( TaskDiagnostic diagnostic ) {
		if ( diagnostic == TaskDiagnostic::ResolvedTwice )
			++sResolvedTwice;
	} );
	const auto timeout = Milliseconds( 200 );
	auto pool = ThreadPool::createShared( 2 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, timeout, &fakeNetworkMount );
	auto gate = std::make_shared<Gate>();
	auto hung = [gate]() -> VFSResult<int> {
		gate->wait();
		return Ok( 1 );
	};
	ASSERT_TRUE( scheduler->routeFor( "/net/folder" ).isNetworkMount() );
	ASSERT_FALSE( scheduler->routeFor( "/home/user" ).isNetworkMount() );

	// Both lane threads hang, and a third call waits behind them.
	const auto started = MonotonicClock::now();
	auto first = scheduler->submit<int>( "/net/a", hung );
	auto second = scheduler->submit<int>( "/net/b", hung );
	auto queued = scheduler->submit<int>( "/net/c", []() -> VFSResult<int> { return Ok( 3 ); } );

	// Meanwhile local calls run on the pool as usual.
	auto local = waitFor(
		scheduler->submit<int>( "/home/user", []() -> VFSResult<int> { return Ok( 7 ); } ) );
	ASSERT_TRUE( local.hasValue() );
	EXPECT_EQ( 7, local.value() );

	// The hung calls and the one queued behind them fail once the timeout passes.
	auto firstResult = waitFor( std::move( first ) );
	auto queuedResult = waitFor( std::move( queued ) );
	auto secondResult = waitFor( std::move( second ) );
	const auto waited = MonotonicClock::now() - started;
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( firstResult ) );
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( secondResult ) );
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( queuedResult ) );
	EXPECT_TRUE( !firstResult &&
				 firstResult.error().message == "server:/export is not responding" );
	EXPECT_TRUE( waited >= Milliseconds( 200 ) );
	EXPECT_TRUE( waited < Seconds( 5 ) );

	// While the mount does not answer, new calls fail at once instead of waiting.
	const auto rejectedAt = MonotonicClock::now();
	auto rejected =
		waitFor( scheduler->submit<int>( "/net/d", []() -> VFSResult<int> { return Ok( 4 ); } ) );
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( rejected ) );
	EXPECT_TRUE( MonotonicClock::now() - rejectedAt < Milliseconds( 100 ) );

	// The server answers again: the late results are discarded, and the mount works again.
	gate->open();
	VFSResult<int> recovered = Err( VFSError( VFSErrorCode::Unknown ) );
	const auto deadline = MonotonicClock::now() + Seconds( 5 );
	while ( !recovered && MonotonicClock::now() < deadline ) {
		recovered = waitFor(
			scheduler->submit<int>( "/net/e", []() -> VFSResult<int> { return Ok( 5 ); } ) );
		if ( !recovered )
			Sys::sleep( Milliseconds( 10 ) );
	}
	ASSERT_TRUE( recovered.hasValue() );
	EXPECT_EQ( 5, recovered.value() );
	scheduler.reset();
	EXPECT_EQ( 0, sResolvedTwice.load() );
	TaskDiagnostics::setHandler( previous );
}

UTEST( LocalIOScheduler, shutdownLeavesHungCallsBehind ) {
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Seconds( 60 ), &fakeNetworkMount );
	auto gate = std::make_shared<Gate>();
	auto hung = [gate]() -> VFSResult<int> {
		gate->wait();
		return Ok( 1 );
	};
	// Both lane threads hang; a third call waits behind them.
	auto first = scheduler->submit<int>( "/net/a", hung );
	auto second = scheduler->submit<int>( "/net/b", hung );
	auto queued = scheduler->submit<int>( "/net/c", []() -> VFSResult<int> { return Ok( 3 ); } );
	Sys::sleep( Milliseconds( 50 ) );
	// Destroying the scheduler does not wait for the hung calls, and fails the queued one.
	const auto destroyedAt = MonotonicClock::now();
	scheduler.reset();
	EXPECT_TRUE( MonotonicClock::now() - destroyedAt < Seconds( 1 ) );
	EXPECT_EQ( VFSErrorCode::Cancelled, codeOf( waitFor( std::move( queued ) ) ) );
	// The detached threads still complete their calls when the server answers.
	gate->open();
	EXPECT_TRUE( waitFor( std::move( first ) ).hasValue() );
	EXPECT_TRUE( waitFor( std::move( second ) ).hasValue() );
}

UTEST( LocalIOScheduler, timedOutCallNeverWritesIntoTheCallersMemory ) {
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler =
		std::make_shared<LocalIOScheduler>( pool, Milliseconds( 100 ), &fakeNetworkMount );
	auto gate = std::make_shared<Gate>();
	auto finished = std::make_shared<Gate>();
	auto committed = std::make_shared<std::atomic<bool>>( false );
	// The work runs on, past the timeout; its result must not reach the caller's buffer, which
	// the caller may have released once told TimedOut.
	auto task = scheduler->submitCommitted<int>(
		scheduler->routeFor( "/net/file" ),
		[gate, finished]() -> VFSResult<int> {
			gate->wait();
			finished->open();
			return Ok( 1 );
		},
		[committed]( VFSResult<int>&& result ) {
			*committed = true;
			return std::move( result );
		} );
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( waitFor( std::move( task ) ) ) );
	gate->open();
	finished->wait();
	Sys::sleep( Milliseconds( 50 ) );
	EXPECT_FALSE( committed->load() );
	// In time, it commits.
	VFSResult<int> late = Err( VFSError( VFSErrorCode::Unknown ) );
	const auto deadline = MonotonicClock::now() + Seconds( 5 );
	while ( !late && MonotonicClock::now() < deadline ) {
		late = waitFor( scheduler->submitCommitted<int>(
			scheduler->routeFor( "/net/file" ), []() -> VFSResult<int> { return Ok( 2 ); },
			[committed]( VFSResult<int>&& result ) {
				*committed = true;
				return std::move( result );
			} ) );
	}
	ASSERT_TRUE( late.hasValue() );
	EXPECT_TRUE( committed->load() );
}

UTEST( LocalIOScheduler, slowTimeoutCompletionNeverDelaysOtherMounts ) {
	// Two mounts, both hanging.
	auto lookup = []( const std::string& path ) -> std::optional<LocalIOScheduler::NetworkMount> {
		for ( const char* root : { "/neta", "/netb" } ) {
			if ( path.rfind( root, 0 ) == 0 )
				return LocalIOScheduler::NetworkMount{ root, root };
		}
		return std::nullopt;
	};
	// One worker: the timeouts must not wait for it.
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Milliseconds( 50 ), lookup );
	auto gate = std::make_shared<Gate>();
	auto slowFinish = std::make_shared<Gate>();
	struct ReleaseGates {
		Gate& work;
		Gate& callback;

		~ReleaseGates() {
			work.open();
			callback.open();
		}
	} release{ *gate, *slowFinish };
	auto hung = [gate]() -> VFSResult<int> {
		gate->wait();
		return Ok( 1 );
	};
	// The first mount's timeout runs a completion that takes long (a close that waits, say).
	auto slowStarted = std::make_shared<Gate>();
	scheduler->submit<int>( "/neta/x", hung )
		.onComplete( [slowStarted, slowFinish]( std::optional<VFSResult<int>> ) {
			slowStarted->open();
			slowFinish->wait();
		} );
	ASSERT_TRUE( slowStarted->waitFor( Seconds( 5 ) ) );
	// Meanwhile the other mount's calls still time out on time.
	auto other = scheduler->submit<int>( "/netb/x", hung );
	const auto state = other.waitFor( Seconds( 2 ).toChrono() );
	EXPECT_EQ( TaskState::Ready, state );
	if ( state == TaskState::Ready )
		EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( waitFor( std::move( other ) ) ) );
	// Release both gates on every exit, including a failed assertion. A blocked callback is
	// observable without a fixed multi-second sleep or stranded background test threads.
}

UTEST( LocalIOScheduler, lastOwnerReleasedByALaneCallTearsDown ) {
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler =
		std::make_shared<LocalIOScheduler>( pool, Milliseconds( 100 ), &fakeNetworkMount );
	auto gate = std::make_shared<Gate>();
	auto destroyed = std::make_shared<Gate>();
	// Holds the scheduler, like a file handle's call; signals once the scheduler is gone.
	struct Owner {
		std::shared_ptr<LocalIOScheduler> scheduler;
		std::shared_ptr<Gate> destroyed;
		~Owner() {
			scheduler.reset();
			if ( destroyed )
				destroyed->open();
		}
	};
	auto owner = std::make_shared<Owner>();
	owner->scheduler = scheduler;
	owner->destroyed = destroyed;
	auto task = scheduler->submit<int>( "/net/a", [gate, owner]() -> VFSResult<int> {
		gate->wait();
		return Ok( 1 );
	} );
	owner.reset();
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( waitFor( std::move( task ) ) ) );
	// The call recovers after the timeout, holding the last owner: the lane's thread tears the
	// scheduler down.
	scheduler.reset();
	gate->open();
	EXPECT_TRUE( destroyed->waitFor( Seconds( 5 ) ) );
}

UTEST( LocalIOScheduler, neverOwnsThePool ) {
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Seconds( 5 ), &fakeNetworkMount );
	// A call that holds the last scheduler reference ends on a pool worker: the pool, owned
	// elsewhere, is not destroyed there.
	auto task = scheduler->submit<int>(
		"/home/user", [owner = scheduler]() -> VFSResult<int> { return Ok( 1 ); } );
	scheduler.reset();
	EXPECT_TRUE( waitFor( std::move( task ) ).hasValue() );
	std::weak_ptr<ThreadPool> weak = pool;
	auto other = std::make_shared<LocalIOScheduler>( weak, Seconds( 5 ), &fakeNetworkMount );
	pool.reset();
	EXPECT_TRUE( weak.expired() );
	// Once its owner releases the pool, every call fails instead of running: the file system is
	// shutting down, on network mounts too.
	auto ran = std::make_shared<std::atomic<bool>>( false );
	auto work = [ran]() -> VFSResult<int> {
		*ran = true;
		return Ok( 1 );
	};
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor( other->submit<int>( "/home/user", work ) ) ) );
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor( other->submit<int>( "/net/file", work ) ) ) );
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor( other->submitResolved<int>( "/net/file", true, work ) ) ) );
	EXPECT_EQ( VFSErrorCode::Cancelled,
			   codeOf( waitFor( other->submitCommitted<int>(
				   other->routeFor( "/net/file" ), work,
				   []( VFSResult<int>&& result ) { return std::move( result ); } ) ) ) );
	EXPECT_FALSE( ran->load() );
}

UTEST( LocalIOScheduler, localTemporaryFolderIsNotANetworkMount ) {
	TempDir tmp;
	EXPECT_FALSE( LocalIOScheduler::findNetworkMount( tmp.path ).has_value() );
}

UTEST( LocalIOScheduler, renameBetweenRoutesNeverWaitsOnTheOtherMount ) {
	TempDir tmp;
	const std::string mount = tmp.path + "net";
	ASSERT_TRUE( FileSystem::makeDir( mount ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "local.txt", "local" ) );
	ASSERT_TRUE( FileSystem::fileWrite( mount + "/a.txt", "a" ) );
	// The "net" folder stands in for a network mount: its calls run on a lane.
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>(
		pool, Seconds( 5 ),
		[mount]( const std::string& path ) -> std::optional<LocalIOScheduler::NetworkMount> {
			if ( path.rfind( mount, 0 ) == 0 )
				return LocalIOScheduler::NetworkMount{ mount, "server:/export" };
			return std::nullopt;
		} );
	LocalProvider provider( scheduler );
	// Into the mount: answered at once as crossing file systems (the VFS then copies), without a
	// call that would look the mount up.
	auto across = waitFor( provider.rename( URI::fromFSPath( tmp.path + "local.txt" ),
											URI::fromFSPath( mount + "/local.txt" ), {}, {} ) );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( across ) );
	EXPECT_TRUE( FileSystem::fileExists( tmp.path + "local.txt" ) );
	// Within the mount it renames, on the mount's lane.
	// Overwrite: the destination is absent, and the route is under test, not no-replace support.
	auto within = waitFor( provider.rename( URI::fromFSPath( mount + "/a.txt" ),
											URI::fromFSPath( mount + "/b.txt" ), { true }, {} ) );
	EXPECT_TRUE( within.hasValue() );
	EXPECT_TRUE( FileSystem::fileExists( mount + "/b.txt" ) );
}

#if EE_PLATFORM != EE_PLATFORM_WIN
UTEST( LocalIOScheduler, linksIntoAMountRunOnItsLane ) {
	TempDir tmp;
	// Physical paths: the stand-in mount is matched by prefix, after the links are followed.
	char* real = ::realpath( tmp.path.c_str(), nullptr );
	ASSERT_TRUE( real != nullptr );
	const std::string base = std::string( real ) + "/";
	::free( real );
	const std::string mount = base + "net";
	ASSERT_TRUE( FileSystem::makeDir( mount ) );
	ASSERT_TRUE( FileSystem::makeDir( base + "dir" ) );
	ASSERT_TRUE( FileSystem::fileWrite( base + "local.txt", "local" ) );
	ASSERT_EQ( 0, ::symlink( mount.c_str(), ( base + "link" ).c_str() ) );
	ASSERT_EQ( 0, ::symlink( "link", ( base + "link2" ).c_str() ) );
	auto lookup =
		[mount]( const std::string& path ) -> std::optional<LocalIOScheduler::NetworkMount> {
		if ( path.rfind( mount, 0 ) == 0 )
			return LocalIOScheduler::NetworkMount{ mount, "server:/export" };
		return std::nullopt;
	};
	EXPECT_TRUE( ( mount + "/a.txt" ) ==
				 LocalIOScheduler::resolvePath( base + "link/a.txt", true, lookup ) );
	EXPECT_TRUE( mount == LocalIOScheduler::resolvePath( base + "dir/../link2", true, lookup ) );
	EXPECT_TRUE( ( base + "link" ) ==
				 LocalIOScheduler::resolvePath( base + "link", false, lookup ) );

	// The mount's server stops answering: both lane threads hang, and the mount counts as not
	// responding.
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Milliseconds( 100 ), lookup );
	auto gate = std::make_shared<Gate>();
	auto hung = [gate]() -> VFSResult<int> {
		gate->wait();
		return Ok( 1 );
	};
	auto first = scheduler->submit<int>( mount + "/a", hung );
	auto second = scheduler->submit<int>( mount + "/b", hung );
	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( waitFor( std::move( first ) ) ) );
	LocalProvider provider( scheduler );

	// Calls through the links run on the mount's lane: they fail at once, as the mount's own do,
	// instead of hanging on the shared pool.
	StatOptions follow;
	follow.followSymlinks = true;
	EXPECT_EQ( VFSErrorCode::TimedOut,
			   codeOf( waitFor( provider.stat( URI::fromFSPath( base + "link" ), follow, {} ) ) ) );
	EXPECT_EQ(
		VFSErrorCode::TimedOut,
		codeOf( waitFor( provider.stat( URI::fromFSPath( base + "link2" ), follow, {} ) ) ) );
	EXPECT_EQ(
		VFSErrorCode::TimedOut,
		codeOf( waitFor( provider.openDirectory( URI::fromFSPath( base + "link" ), {}, {} ) ) ) );
	EXPECT_EQ( VFSErrorCode::TimedOut,
			   codeOf( waitFor(
				   provider.stat( URI::fromFSPath( base + "link/a.txt" ), StatOptions{}, {} ) ) ) );
	// A move through a link into the mount crosses file systems, answered without the mount.
	EXPECT_EQ( VFSErrorCode::Unsupported,
			   codeOf( waitFor( provider.rename( URI::fromFSPath( base + "local.txt" ),
												 URI::fromFSPath( base + "link/local.txt" ), {},
												 {} ) ) ) );
	// The links themselves, and the local files, are local.
	StatOptions noFollow;
	noFollow.followSymlinks = false;
	auto linkInfo = waitFor( provider.stat( URI::fromFSPath( base + "link" ), noFollow, {} ) );
	ASSERT_TRUE( linkInfo.hasValue() );
	EXPECT_TRUE( linkInfo.value().type == FileType::Symlink );
	EXPECT_TRUE(
		waitFor( provider.stat( URI::fromFSPath( base + "local.txt" ), follow, {} ) ).hasValue() );

	EXPECT_EQ( VFSErrorCode::TimedOut, codeOf( waitFor( std::move( second ) ) ) );
	gate->open();
}
#endif

namespace {

class ReleasePollingBackendSink : public WatchSink {
  public:
	URI uri;
	std::mutex gate;
	std::shared_ptr<PollingWatchBackend> backend;

	void push( WatchEvent&& ) override {}

	void push( std::vector<WatchEvent>&& ) override {}

	void rescanRequired() override {}

	void setStatus( WatchStatus ) override {
		std::lock_guard<std::mutex> lock( gate );
		backend.reset();
	}

	const URI& root() const override { return uri; }
};

} // namespace

UTEST( VFSWatch, pollingCallbackCanReleaseTheLastBackendOwner ) {
	VirtualFileSystem vfs;
	auto memory = std::make_shared<MemoryProvider>();
	vfs.registerProvider( memory );
	const URI root( "mem://polling-teardown/dir" );
	memory->putFile( root.withAppendedSegment( "file" ), "contents" );
	auto sink = std::make_shared<ReleasePollingBackendSink>();
	sink->uri = root;
	sink->backend = std::make_shared<PollingWatchBackend>( vfs );
	std::weak_ptr<PollingWatchBackend> weak = sink->backend;
	std::unique_lock<std::mutex> hold( sink->gate );
	auto task = sink->backend->watch( root, {}, sink );
	hold.unlock();
	ASSERT_EQ( TaskState::Ready, task.waitFor( Seconds( 5 ).toChrono() ) );
	ASSERT_TRUE( waitFor( std::move( task ) ).hasValue() );
	EXPECT_TRUE( weak.expired() );
}

#if EE_PLATFORM != EE_PLATFORM_WIN
UTEST( VFSTransfer, batchEntriesOverlappingThroughASymlinkRunInOrder ) {
	TempDir tmp;
	const URI base = tmp.uri();
	ASSERT_TRUE( FileSystem::makeDir( tmp.path + "real/sub", true ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "new.txt", std::string_view( "new" ) ) );
	ASSERT_EQ( 0, ::symlink( "real", ( tmp.path + "alias" ).c_str() ) );
	VirtualFileSystem vfs;
	// The later source is a link to the folder that receives the first entry.
	ASSERT_TRUE( waitFor(
		vfs.copy( { { base.withAppendedSegment( "new.txt" ),
					  base.withAppendedSegment( "real/new.txt" ) },
					{ base.withAppendedSegment( "alias" ), base.withAppendedSegment( "out" ) } } )
			.completion() ) );
	EXPECT_STDSTREQ( "new", readString( vfs, base.withAppendedSegment( "out/new.txt" ) ) );
	// The first destination goes through the link, and the later source does not.
	ASSERT_TRUE( waitFor( vfs.copy( { { base.withAppendedSegment( "new.txt" ),
										base.withAppendedSegment( "alias/sub/other.txt" ) },
									  { base.withAppendedSegment( "real/sub" ),
										base.withAppendedSegment( "out2" ) } } )
							  .completion() ) );
	EXPECT_STDSTREQ( "new", readString( vfs, base.withAppendedSegment( "out2/other.txt" ) ) );
	// A moved child is gone from its folder, also when they are spelled differently.
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	ASSERT_TRUE(
		waitFor( vfs.move( { { base.withAppendedSegment( "alias/sub" ), URI( "mem://t/sub" ) },
							 { base.withAppendedSegment( "real" ), URI( "mem://t/real" ) } } )
					 .completion() ) );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://t/sub/other.txt" ) ) );
	EXPECT_STDSTREQ( "new", readString( vfs, URI( "mem://t/real/new.txt" ) ) );
}

UTEST( VFSTransfer, batchOverlapKeepsLiteralEscapesInNames ) {
	TempDir tmp;
	ASSERT_TRUE( FileSystem::makeDir( tmp.path + "real" ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "new.txt", std::string_view( "new" ) ) );
	ASSERT_EQ( 0, ::symlink( "real", ( tmp.path + "alias%20name" ).c_str() ) );
	VirtualFileSystem vfs;
	URI alias = tmp.uri().withAppendedSegment( "alias%20name" );
	alias.setRawPath( alias.getPath() + "/" );
	ASSERT_TRUE( waitFor( vfs.copy( { { tmp.uri().withAppendedSegment( "new.txt" ),
										tmp.uri().withAppendedSegment( "real/new.txt" ) },
									  { alias, tmp.uri().withAppendedSegment( "out" ) } } )
							  .completion() ) );
	EXPECT_STDSTREQ( "new", readString( vfs, tmp.uri().withAppendedSegment( "out/new.txt" ) ) );
}

UTEST( VFSTransfer, copiedPermissionsBelongToTheCopiedContent ) {
	TempDir tmp;
	const URI base = tmp.uri();
	ASSERT_TRUE( FileSystem::makeDir( tmp.path + "tree" ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "shared", std::string_view( "public" ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "private", std::string_view( "secret" ) ) );
	ASSERT_EQ( 0, ::chmod( ( tmp.path + "shared" ).c_str(), 0644 ) );
	ASSERT_EQ( 0, ::chmod( ( tmp.path + "private" ).c_str(), 0600 ) );
	ASSERT_EQ( 0, ::symlink( "../shared", ( tmp.path + "tree/link" ).c_str() ) );
	VirtualFileSystem vfs;
	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	// The first entry replaces what the link names after the tree was scanned.
	ASSERT_TRUE( waitFor(
		vfs.copy( { { base.withAppendedSegment( "private" ), base.withAppendedSegment( "shared" ) },
					{ base.withAppendedSegment( "tree" ), base.withAppendedSegment( "copy" ) } },
				  options )
			.completion() ) );
	const URI copied = base.withAppendedSegment( "copy/link" );
	EXPECT_STDSTREQ( "secret", readString( vfs, copied ) );
	auto info = waitFor( vfs.stat( copied ) );
	ASSERT_TRUE( info );
	EXPECT_EQ( 0600u, info.value().permissions().value_or( 0 ) );
}

UTEST( VFSTransfer, linkedFilesUseTheirTargetMetadata ) {
	TempDir tmp;
	const std::string target = tmp.path + "target";
	ASSERT_TRUE( FileSystem::makeDir( tmp.path + "tree" ) );
	ASSERT_TRUE( FileSystem::fileWrite( target, std::string( 1024 * 1024, 'x' ) ) );
	ASSERT_EQ( 0, ::chmod( target.c_str(), 0600 ) );
	ASSERT_EQ( 0, ::symlink( "../target", ( tmp.path + "tree/link" ).c_str() ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "first", std::string_view( "1234" ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( tmp.path + "gate", std::string_view( "old" ) ) );
	VirtualFileSystem vfs;
	// The conflict of the first entry holds the batch until the progress is observed.
	TaskResolver<VFSResult<ConflictResolution>> resolve;
	std::atomic<bool> asked{ false };
	CopyOptions options;
	options.chunkSize = 64 * 1024;
	auto transfer = vfs.copy(
		{ { tmp.uri().withAppendedSegment( "first" ), tmp.uri().withAppendedSegment( "gate" ) },
		  { tmp.uri().withAppendedSegment( "tree" ), tmp.uri().withAppendedSegment( "copy" ) } },
		options, [&]( TransferConflict, CancellationToken ) {
			auto task = VFSTask<ConflictResolution>::create( resolve );
			asked = true;
			return task;
		} );
	TestLoop loop;
	ASSERT_TRUE( loop.runUntil( [&] { return asked.load(); } ) );
	bool exact = true;
	TransferProgress last;
	auto subscription = transfer.onProgress( [&]( const TransferProgress& progress ) {
		exact = exact && progress.bytesTotal == Uint64( 4 + 1024 * 1024 );
		last = progress;
	} );
	resolve( Ok( ConflictResolution{ {}, ConflictAction::Overwrite } ) );
	auto result = waitFor( transfer.completion() );
	subscription.reset();
	ASSERT_TRUE( result );
	EXPECT_TRUE( exact );
	EXPECT_EQ( 4u + 1024 * 1024, last.bytesDone );
	// The copy is as private as the file it came from, not as open as the link.
	auto copied = waitFor( vfs.stat( tmp.uri().withAppendedSegment( "copy/link" ) ) );
	ASSERT_TRUE( copied );
	EXPECT_EQ( 0600u, copied.value().permissions().value_or( 0 ) );
}

UTEST( VFSTransfer, specialEntriesProducePartialResultsAndMovesKeepOriginals ) {
	TempDir tmp;
	std::string tree = tmp.path + "tree";
	ASSERT_TRUE( FileSystem::makeDir( tree + "/dir", true ) );
	ASSERT_TRUE( FileSystem::fileWrite( tree + "/file", std::string_view( "data" ) ) );
	ASSERT_EQ( 0, ::symlink( "file", ( tree + "/file-link" ).c_str() ) );
	ASSERT_EQ( 0, ::symlink( "dir", ( tree + "/dir-link" ).c_str() ) );
	ASSERT_EQ( 0, ::symlink( "missing", ( tree + "/dangling" ).c_str() ) );
	ASSERT_EQ( 0, ::mkfifo( ( tree + "/fifo" ).c_str(), 0600 ) );
	VirtualFileSystem vfs;
	auto mem = std::make_shared<MemoryProvider>();
	vfs.registerProvider( mem );
	for ( bool move : { false, true } ) {
		URI target( move ? "mem://partial/moved" : "mem://partial/copied" );
		auto transfer = move ? vfs.move( URI::fromFSPath( tree ), target )
							 : vfs.copy( URI::fromFSPath( tree ), target );
		TransferProgress last;
		TestLoop loop;
		auto subscription = transfer.onProgress(
			[&]( const TransferProgress& progress ) { last = progress; }, &loop );
		auto result = waitFor( transfer.completion() );
		loop.drain();
		ASSERT_TRUE( result );
		// A copied link transfers its target's content, not the size of the link.
		EXPECT_TRUE( last.filesTotal == last.filesDone );
		EXPECT_TRUE( last.bytesTotal == last.bytesDone );
		EXPECT_TRUE( result.value().partial() );
		EXPECT_EQ( move ? 4u : 3u, result.value().filesSkipped );
		// A link to a regular file is copied as its content; directory links are not followed.
		if ( !move ) {
			EXPECT_STDSTREQ( "data", readString( vfs, target.withAppendedSegment( "file-link" ) ) );
		} else {
			EXPECT_TRUE( waitFor(
				vfs.stat( URI::fromFSPath( tree + "/file-link" ), StatOptions{ false } ) ) );
		}
		for ( const char* name : { "dir-link", "dangling", "fifo" } ) {
			EXPECT_TRUE(
				waitFor( vfs.stat( URI::fromFSPath( tree + "/" + name ), StatOptions{ false } ) ) );
		}
	}
}
#endif

namespace {

/** Creates a competing file precisely when the completed temporary is about to be published. */
class PublicationRaceLocalProvider : public LocalProvider {
  public:
	using LocalProvider::LocalProvider;
	bool racePublication{ false };
	bool noReplaceUnavailable{ false };

	VFSTask<void> rename( const URI& from, const URI& to, const RenameOptions& options,
						  CancellationToken token ) override {
		if ( racePublication ) {
			racePublication = false;
			if ( !FileSystem::fileWrite( to.getFSPath(), std::string_view( "competitor" ) ) )
				return readyError<void>( VFSErrorCode::IO, to, "Cannot create competing file" );
		}
		if ( noReplaceUnavailable && !options.overwrite ) {
			return readyError<void>( VFSErrorCode::Unsupported, from,
									 "Test provider has no native no-replace rename" );
		}
		return LocalProvider::rename( from, to, options, std::move( token ) );
	}
};

void checkLocalNoReplacePublication( int* utest_result,
									 const std::shared_ptr<LocalIOScheduler>& scheduler,
									 bool noReplaceUnavailable = false ) {
	VirtualFileSystem::Config config;
	config.registerDefaultProviders = false;
	VirtualFileSystem vfs( config );
	auto provider = std::make_shared<PublicationRaceLocalProvider>( scheduler );
	provider->noReplaceUnavailable = noReplaceUnavailable;
	vfs.registerProvider( provider );
	for ( bool move : { false, true } ) {
		TempDir tmp;
		const URI source = tmp.uri().withAppendedSegment( "source" );
		const URI destination = tmp.uri().withAppendedSegment( "destination" );
		ASSERT_TRUE( writeString( vfs, source, "source" ) );
		auto transfer = move ? vfs.move( source, destination ) : vfs.copy( source, destination );
		ASSERT_TRUE( waitFor( transfer.completion() ) );
		EXPECT_STDSTREQ( "source", readString( vfs, destination ) );
		EXPECT_EQ( move, !waitFor( vfs.stat( source ) ) );

		ASSERT_TRUE( writeString( vfs, source, "keep source" ) );
		auto before = waitFor( vfs.stat( destination ) );
		ASSERT_TRUE( before );
		auto refused = move ? vfs.move( source, destination ) : vfs.copy( source, destination );
		EXPECT_EQ( VFSErrorCode::AlreadyExists, codeOf( waitFor( refused.completion() ) ) );
		EXPECT_STDSTREQ( "source", readString( vfs, destination ) );
		EXPECT_STDSTREQ( "keep source", readString( vfs, source ) );
		auto after = waitFor( vfs.stat( destination ) );
		ASSERT_TRUE( after );
		EXPECT_TRUE( before.value().revision.matches( after.value().revision ) );

		ASSERT_TRUE( waitFor( vfs.remove( destination ) ) );
		provider->racePublication = true;
		auto raced = move ? vfs.move( source, destination ) : vfs.copy( source, destination );
		EXPECT_EQ( VFSErrorCode::AlreadyExists, codeOf( waitFor( raced.completion() ) ) );
		EXPECT_FALSE( provider->racePublication );
		EXPECT_STDSTREQ( "competitor", readString( vfs, destination ) );
		EXPECT_STDSTREQ( "keep source", readString( vfs, source ) );
		auto listed = waitFor( vfs.listAll( tmp.uri() ) );
		ASSERT_TRUE( listed );
		EXPECT_TRUE( sortedNames( listed.value() ) ==
					 std::vector<std::string>( { "destination", "source" } ) );
	}
}

} // namespace

UTEST( VFSLocal, noReplaceCopyAndMovePreserveCompetingDestinations ) {
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Seconds( 5 ) );
	checkLocalNoReplacePublication( utest_result, scheduler );
}

UTEST( VFSLocal, atomicWritesAndCopiesSupportLongBasenames ) {
	TempDir tmp;
	VirtualFileSystem vfs;
	const URI source = tmp.uri().withAppendedSegment( "source" );
	bool tested = false;
	for ( size_t length : { 240u, 250u } ) {
		ASSERT_TRUE( writeString( vfs, source, "copied" ) );
		const URI file = tmp.uri().withAppendedSegment( std::string( length, 'a' ) );
#if EE_PLATFORM == EE_PLATFORM_WIN
		// A native open is the prerequisite: legacy MAX_PATH failures may be reported as
		// ERROR_PATH_NOT_FOUND instead of ERROR_FILENAME_EXCED_RANGE on Windows runners.
		const auto native = String::fromUtf8( file.getFSPath() ).toWideString();
		HANDLE handle = CreateFileW( native.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
									 FILE_ATTRIBUTE_NORMAL, nullptr );
		if ( handle == INVALID_HANDLE_VALUE ) {
			const DWORD error = GetLastError();
			printf( "  Native long-path probe: error=%lu, path length=%zu\n",
					static_cast<unsigned long>( error ), native.size() );
			if ( native.size() >= MAX_PATH &&
				 ( error == ERROR_FILENAME_EXCED_RANGE || error == ERROR_PATH_NOT_FOUND ||
				   error == ERROR_INVALID_NAME ) )
				continue;
			ASSERT_TRUE( handle != INVALID_HANDLE_VALUE );
		}
		ASSERT_TRUE( CloseHandle( handle ) );
		ASSERT_TRUE( DeleteFileW( native.c_str() ) );
#endif
		// Once the platform can create the destination, every VFS failure is a regression.
		auto probe = waitFor(
			vfs.open( file, OpenFlags::Write | OpenFlags::Create | OpenFlags::Exclusive ) );
		if ( !probe ) {
			printf( "  VFS long-path probe: %s (native=%lld)\n", probe.error().toString().c_str(),
					static_cast<long long>( probe.error().nativeCode ) );
		}
		ASSERT_TRUE( probe );
		tested = true;
		ASSERT_TRUE( waitFor( probe.value().close() ) );
		ASSERT_TRUE( writeString( vfs, file, "atomic save" ) );
		EXPECT_STDSTREQ( "atomic save", readString( vfs, file ) );
		ASSERT_TRUE( waitFor( vfs.remove( file ) ) );
		ASSERT_TRUE( waitFor( vfs.copy( source, file ).completion() ) );
		EXPECT_STDSTREQ( "copied", readString( vfs, file ) );
		auto before = waitFor( vfs.stat( file ) );
		ASSERT_TRUE( before );
		EXPECT_EQ( VFSErrorCode::AlreadyExists,
				   codeOf( waitFor( vfs.copy( source, file ).completion() ) ) );
		auto after = waitFor( vfs.stat( file ) );
		ASSERT_TRUE( after );
		EXPECT_TRUE( before.value().revision.matches( after.value().revision ) );
		CopyOptions options;
		options.overwrite = OverwritePolicy::Overwrite;
		ASSERT_TRUE( writeString( vfs, source, "overwritten" ) );
		ASSERT_TRUE( waitFor( vfs.copy( source, file, options ).completion() ) );
		EXPECT_STDSTREQ( "overwritten", readString( vfs, file ) );
		ASSERT_TRUE( waitFor( vfs.remove( file ) ) );
		auto listed = waitFor( vfs.listAll( tmp.uri() ) );
		ASSERT_TRUE( listed );
		EXPECT_TRUE( sortedNames( listed.value() ) == std::vector<std::string>( { "source" } ) );
	}
	if ( !tested )
		UTEST_SKIP( "Native filesystem/API configuration cannot create long destination paths" );
}

#if EE_PLATFORM != EE_PLATFORM_WIN
UTEST( VFSLocal, privatePublicationWorksWithoutNativeNoReplace ) {
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Seconds( 5 ) );
	checkLocalNoReplacePublication( utest_result, scheduler, true );
}

UTEST( VFSLocal, copyRemoveFallbackPreservesAReplacedPublicSource ) {
	class ReplacingSourceProvider : public LocalProvider {
	  public:
		using LocalProvider::LocalProvider;
		URI source;
		URI replacement;
		bool replaced{ false };

		VFSTask<void> rename( const URI& from, const URI& to, const RenameOptions& options,
							  CancellationToken token ) override {
			if ( options.overwrite )
				return LocalProvider::rename( from, to, options, std::move( token ) );
			if ( !replaced && from.getLastPathSegment().starts_with( ".eepp-" ) ) {
				if ( ::rename( replacement.getFSPath().c_str(), source.getFSPath().c_str() ) != 0 )
					return readyError<void>( VFSErrorCode::IO, source, "Cannot replace source" );
				replaced = true;
			}
			return readyError<void>( VFSErrorCode::Unsupported, from, "No native no-replace" );
		}
	};
	TempDir tmp;
	auto pool = ThreadPool::createShared( 1 );
	auto scheduler = std::make_shared<LocalIOScheduler>( pool, Seconds( 5 ) );
	auto provider = std::make_shared<ReplacingSourceProvider>( scheduler );
	VirtualFileSystem::Config config;
	config.registerDefaultProviders = false;
	VirtualFileSystem vfs( config );
	vfs.registerProvider( provider );
	provider->source = tmp.uri().withAppendedSegment( "source" );
	provider->replacement = tmp.uri().withAppendedSegment( "replacement" );
	const URI destination = tmp.uri().withAppendedSegment( "destination" );
	ASSERT_TRUE( FileSystem::fileWrite( provider->source.getFSPath(), std::string_view( "old" ) ) );
	ASSERT_TRUE(
		FileSystem::fileWrite( provider->replacement.getFSPath(), std::string_view( "new" ) ) );
	auto result = waitFor( vfs.move( provider->source, destination ).completion() );
	EXPECT_EQ( VFSErrorCode::ChangedExternally, codeOf( result ) );
	EXPECT_TRUE( provider->replaced );
	EXPECT_STDSTREQ( "new", readString( vfs, provider->source ) );
	EXPECT_STDSTREQ( "old", readString( vfs, destination ) );
	auto listed = waitFor( vfs.listAll( tmp.uri() ) );
	ASSERT_TRUE( listed );
	EXPECT_TRUE( sortedNames( listed.value() ) ==
				 std::vector<std::string>( { "destination", "source" } ) );
}
#endif

UTEST( VFSSafety, failedExclusiveTemporaryOpenNeverRemovesAnotherCreatorsFile ) {
	class CollidingProvider : public MemoryProvider {
	  public:
		VFSTask<FileHandle> open( const URI& uri, const OpenOptions& options,
								  CancellationToken token ) override {
			if ( hasFlag( options.flags, OpenFlags::Exclusive ) )
				putFile( uri, "other creator" );
			return MemoryProvider::open( uri, options, std::move( token ) );
		}
	};
	VirtualFileSystem vfs;
	auto provider = std::make_shared<CollidingProvider>();
	vfs.registerProvider( provider );
	const URI file( "mem://collision/file" );
	EXPECT_EQ( VFSErrorCode::AlreadyExists, codeOf( waitFor( vfs.writeAll( file, "new" ) ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( vfs.stat( file ) ) ) );
	auto listed = waitFor( vfs.listAll( file.getParent() ) );
	ASSERT_TRUE( listed );
	ASSERT_EQ( 1u, listed.value().size() );
	EXPECT_STDSTREQ( "other creator", readString( vfs, file.getParent().withAppendedSegment(
														   listed.value()[0].name ) ) );
}

#if defined( __linux__ ) && defined( SYS_renameat2 )
UTEST( VFSLocal, unavailableNoReplacePrimitiveUsesSafeFilePublication ) {
	auto pool = ThreadPool::createShared( 1 );
	// Restrict just this disposable worker: force the old-kernel ENOSYS path deterministically.
	auto installed = pool->submit( [] {
		sock_filter instructions[] = {
			BPF_STMT( BPF_LD | BPF_W | BPF_ABS, offsetof( seccomp_data, nr ) ),
			BPF_JUMP( BPF_JMP | BPF_JEQ | BPF_K, SYS_renameat2, 0, 1 ),
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS ),
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ALLOW ),
		};
		sock_fprog program{ 4, instructions };
		return ::prctl( PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0 ) == 0 &&
			   ::prctl( PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program ) == 0;
	} );
	auto supported = std::move( installed ).get();
	if ( !supported || !*supported ) {
		printf( "  seccomp unavailable: cannot force renameat2 ENOSYS\n" );
		return;
	}
	auto scheduler = std::make_shared<LocalIOScheduler>(
		pool, Seconds( 1 ),
		[]( const std::string& ) -> std::optional<LocalIOScheduler::NetworkMount> {
			return std::nullopt;
		} );
	checkLocalNoReplacePublication( utest_result, scheduler );
	LocalProvider provider( scheduler );
	TempDir tmp;
	const URI directory = tmp.uri().withAppendedSegment( "directory" );
	const URI destination = tmp.uri().withAppendedSegment( "destination" );
	const URI source = tmp.uri().withAppendedSegment( "source" );
	ASSERT_TRUE( FileSystem::fileWrite( source.getFSPath(), std::string_view( "source" ) ) );
	auto before = waitFor( provider.stat( source, {}, {} ) );
	ASSERT_TRUE( before );
	// No link/unlink window is allowed for a public source. Refuse the operation before
	// publication; only FileWriter's exclusive temporary names may use the fallback.
	EXPECT_EQ( VFSErrorCode::Unsupported,
			   codeOf( waitFor( provider.rename( source, destination, {}, {} ) ) ) );
	auto after = waitFor( provider.stat( source, {}, {} ) );
	ASSERT_TRUE( after );
	EXPECT_TRUE( before.value().revision.matches( after.value().revision ) );
	EXPECT_FALSE( FileSystem::fileExists( destination.getFSPath() ) );
	ASSERT_TRUE( FileSystem::makeDir( directory.getFSPath() ) );
	EXPECT_EQ( VFSErrorCode::Unsupported,
			   codeOf( waitFor( provider.rename( directory, destination, {}, {} ) ) ) );
	EXPECT_TRUE( FileSystem::isDirectory( directory.getFSPath() ) );
	EXPECT_FALSE( FileSystem::fileExists( destination.getFSPath() ) );
	const URI symlink = tmp.uri().withAppendedSegment( "symlink" );
	ASSERT_EQ( 0, ::symlink( "directory", symlink.getFSPath().c_str() ) );
	EXPECT_EQ( VFSErrorCode::Unsupported,
			   codeOf( waitFor( provider.rename( symlink, destination, {}, {} ) ) ) );

	VirtualFileSystem::Config config;
	config.registerDefaultProviders = false;
	VirtualFileSystem vfs( config );
	vfs.registerProvider( std::make_shared<LocalProvider>( scheduler ) );
	ASSERT_TRUE( waitFor( vfs.renameWithFallback( source, destination ) ) );
	EXPECT_FALSE( FileSystem::fileExists( source.getFSPath() ) );
	EXPECT_STDSTREQ( "source", readString( vfs, destination ) );
	auto renamed = waitFor( vfs.stat( destination ) );
	ASSERT_TRUE( renamed );
	EXPECT_TRUE( before.value().revision.matches( renamed.value().revision ) );
	EXPECT_EQ( VFSErrorCode::AlreadyExists,
			   codeOf( waitFor( vfs.renameWithFallback( directory, destination ) ) ) );
	EXPECT_STDSTREQ( "source", readString( vfs, destination ) );
	ASSERT_TRUE( waitFor( vfs.renameWithFallback( symlink, source ) ) );
	EXPECT_TRUE( FileSystem::isDirectory( source.getFSPath() ) );
	ASSERT_TRUE( waitFor( vfs.renameWithFallback( directory, symlink ) ) );
	EXPECT_TRUE( FileSystem::isDirectory( symlink.getFSPath() ) );
	EXPECT_FALSE( FileSystem::isDirectory( directory.getFSPath() ) );

	// Force private temporary cleanup to fail after publication. Neither a copy nor a
	// copy/remove move may roll back the destination or delete the public source afterward.
	auto denyUnlink = pool->submit( [] {
		sock_filter instructions[] = {
			BPF_STMT( BPF_LD | BPF_W | BPF_ABS, offsetof( seccomp_data, nr ) ),
			BPF_JUMP( BPF_JMP | BPF_JEQ | BPF_K, SYS_unlinkat, 0, 1 ),
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM ),
#ifdef SYS_unlink
			BPF_JUMP( BPF_JMP | BPF_JEQ | BPF_K, SYS_unlink, 0, 1 ),
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM ),
#endif
			BPF_STMT( BPF_RET | BPF_K, SECCOMP_RET_ALLOW ),
		};
		sock_fprog program{
			static_cast<unsigned short>( sizeof( instructions ) / sizeof( instructions[0] ) ),
			instructions };
		return ::prctl( PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program ) == 0;
	} );
	auto denied = std::move( denyUnlink ).get();
	ASSERT_TRUE( denied && *denied );
	for ( bool move : { false, true } ) {
		TempDir cleanup;
		const URI source = cleanup.uri().withAppendedSegment( "source" );
		const URI target = cleanup.uri().withAppendedSegment( "target" );
		ASSERT_TRUE( FileSystem::fileWrite( source.getFSPath(), std::string_view( "source" ) ) );
		auto transfer = move ? vfs.move( source, target ) : vfs.copy( source, target );
		auto result = waitFor( transfer.completion() );
		ASSERT_FALSE( result );
		EXPECT_EQ( VFSErrorCode::IO, result.error().code );
		EXPECT_EQ( EPERM, result.error().nativeCode );
		EXPECT_TRUE( result.error().message.find( "Destination published" ) != std::string::npos );
		EXPECT_STDSTREQ( "source", readString( vfs, target ) );
		EXPECT_STDSTREQ( "source", readString( vfs, source ) );
		auto listed = waitFor( vfs.listAll( cleanup.uri() ) );
		ASSERT_TRUE( listed );
		// Copy's unremovable temporary is reported as a cleanup error, never silent success.
		EXPECT_EQ( 3u, listed.value().size() );
	}
}
#endif
