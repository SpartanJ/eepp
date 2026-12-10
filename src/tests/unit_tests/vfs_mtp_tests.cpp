#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include "utest.hpp"
#include "vfs_test_utils.hpp"
#include <eepp/vfs/providers/mtpprovider.hpp>
#include <memory>

using namespace vfstest;

namespace {

class MTPFixture {
	std::unique_ptr<void, decltype( &Sys::unloadObject )> mLibrary{
		Sys::loadObject( "libmtp.so.9", false ), Sys::unloadObject };

  public:
	MTPFixture() {
		auto reset = control<void ( * )()>( "eepp_mtp_test_reset" );
		if ( !reset )
			return;
		reset();
		vfs.registerProvider( provider );
		auto devices = provider->devices( true );
		if ( devices && devices->size() == 1 )
			storage = devices->front().uri.withAppendedSegment( "Internal shared storage" );
	}

	template <typename T> T control( const char* name ) const {
		return mLibrary ? reinterpret_cast<T>( Sys::loadFunction( mLibrary.get(), name, false ) )
						: nullptr;
	}

	// Listing the catalog queues work on the USB worker without using a device session.
	VFSResult<std::vector<VFSFileInfo>> checkIdle() {
		provider->devices( false );
		return waitFor( vfs.listAll( URI( "mtp:/" ) ) );
	}

	VirtualFileSystem vfs;
	std::shared_ptr<MTPProvider> provider = std::make_shared<MTPProvider>( vfs.ioPool() );
	URI storage;
};

bool hasMTPFixture() {
	return Sys::getEnv( "EEPP_TEST_MTP_RUNTIME" ) == "1";
}

} // namespace

UTEST( VFSMTP, checksUploadNamesWithoutReadingSiblingMetadata ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto fullListings = fixture.control<int ( * )()>( "eepp_mtp_test_subdirectory_listings" );
	auto handleListings = fixture.control<int ( * )()>( "eepp_mtp_test_handle_listings" );
	auto metadataReads = fixture.control<int ( * )()>( "eepp_mtp_test_file_metadata_reads" );
	ASSERT_TRUE( fullListings && handleListings && metadataReads );

	TempDir temp;
	constexpr int fileCount = 1000;
	for ( int i = 0; i < fileCount; ++i ) {
		const auto file = temp.uri().withAppendedSegment( std::to_string( i ) + ".bin" );
		ASSERT_TRUE( FileSystem::fileWrite( file.getFSPath(), "payload" ) );
	}
	const auto destination = fixture.storage.withAppendedSegment( "shader-cache" );
	ASSERT_TRUE( waitFor( fixture.vfs.makeDir( destination ) ).hasValue() );
	CopyOptions options;
	options.recursive = true;
	options.overwrite = OverwritePolicy::MergeDirectories;
	const auto result =
		waitFor( fixture.vfs.copy( temp.uri(), destination, options ).completion() );
	ASSERT_TRUE( result.hasValue() );
	EXPECT_EQ( static_cast<Uint64>( fileCount ), result.value().filesTransferred );
	EXPECT_EQ( 0, fullListings() );
	EXPECT_EQ( fileCount * 3, handleListings() );
	EXPECT_EQ( 1 + fileCount * 3, metadataReads() ); // Include the destination folder itself.
	auto entries = waitFor( fixture.vfs.listAll( destination ) );
	ASSERT_TRUE( entries.hasValue() );
	EXPECT_EQ( static_cast<size_t>( fileCount ), entries.value().size() );
}

UTEST( VFSMTP, stagesFreshFoldersWithOneListingPerDirectory ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto fullListings = fixture.control<int ( * )()>( "eepp_mtp_test_subdirectory_listings" );
	auto handleListings = fixture.control<int ( * )()>( "eepp_mtp_test_handle_listings" );
	ASSERT_TRUE( fullListings && handleListings );

	TempDir temp;
	const auto nested = temp.uri().withAppendedSegment( "nested" );
	const auto empty = nested.withAppendedSegment( "empty" );
	ASSERT_TRUE( waitFor( fixture.vfs.makeDirs( empty ) ).hasValue() );
	constexpr int fileCount = 1000;
	for ( int i = 0; i < fileCount; ++i ) {
		const auto file = nested.withAppendedSegment( std::to_string( i ) + ".bin" );
		ASSERT_TRUE( FileSystem::fileWrite( file.getFSPath(), "payload" ) );
	}
	const auto destination = fixture.storage.withAppendedSegment( "destination" );
	CopyOptions options;
	options.recursive = true;
	const auto result =
		waitFor( fixture.vfs.copy( temp.uri(), destination, options ).completion() );
	ASSERT_TRUE( result.hasValue() );
	EXPECT_EQ( static_cast<Uint64>( fileCount ), result.value().filesTransferred );
	EXPECT_EQ( 3u, result.value().directoriesCreated );
	EXPECT_EQ( 3, fullListings() );
	EXPECT_EQ( 0, handleListings() );
	const auto root = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( root.hasValue() );
	ASSERT_EQ( 1u, root.value().size() );
	EXPECT_STDSTREQ( "destination", root.value().front().name );
	const auto copied = destination.withAppendedSegment( "nested" );
	EXPECT_STDSTREQ( "payload",
					 readString( fixture.vfs, copied.withAppendedSegment( "999.bin" ) ) );
	auto emptyContents = waitFor( fixture.vfs.listAll( copied.withAppendedSegment( "empty" ) ) );
	ASSERT_TRUE( emptyContents.hasValue() );
	EXPECT_TRUE( emptyContents.value().empty() );
}

UTEST( VFSMTP, keepsStagedFolderIfDestinationAppearsDuringCopy ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto conflict = fixture.control<void ( * )()>( "eepp_mtp_test_add_folder_conflict" );
	ASSERT_TRUE( conflict != nullptr );
	conflict();

	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "payload.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "keep me" ) );
	CopyOptions options;
	options.recursive = true;
	const auto result =
		waitFor( fixture.vfs.copy( temp.uri(), destination, options ).completion() );
	ASSERT_EQ( VFSErrorCode::AlreadyExists, codeOf( result ) );
	const auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 2u, entries.value().size() );
	const auto stage =
		std::find_if( entries.value().begin(), entries.value().end(), []( const auto& entry ) {
			return entry.name.starts_with( "eefm-folder-" );
		} );
	ASSERT_TRUE( stage != entries.value().end() );
	EXPECT_TRUE( result.error().message.find( stage->name ) != std::string::npos );
	EXPECT_STDSTREQ( "x",
					 readString( fixture.vfs, destination.withAppendedSegment( "existing.bin" ) ) );
	const auto saved =
		fixture.storage.withAppendedSegment( stage->name ).withAppendedSegment( "payload.bin" );
	EXPECT_STDSTREQ( "keep me", readString( fixture.vfs, saved ) );
}

UTEST( VFSMTP, keepsFilesWhoseNamesDifferOnlyByCase ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	TempDir temp;
	const auto upper = temp.uri().withAppendedSegment( "README.txt" );
	const auto mixed = temp.uri().withAppendedSegment( "Readme.txt" );
	ASSERT_TRUE( writeString( fixture.vfs, upper, "upper data" ) );
	ASSERT_TRUE( writeString( fixture.vfs, mixed, "mixed data is different" ) );
	const auto destination = fixture.storage.withAppendedSegment( "destination" );
	CopyOptions options;
	options.recursive = true;
	std::atomic<int> conflicts{ 0 };
	auto transfer = fixture.vfs.copy( temp.uri(), destination, options,
									  [&]( TransferConflict, CancellationToken ) {
										  ++conflicts;
										  return readyValue<ConflictResolution>(
											  ConflictResolution{ {}, ConflictAction::Rename } );
									  } );
	const auto result = waitFor( transfer.completion() );
	ASSERT_TRUE( result.hasValue() );
	EXPECT_EQ( 1, conflicts.load() );
	EXPECT_EQ( 2u, result.value().filesTransferred );
	auto files = waitFor( fixture.vfs.listAll( destination ) );
	ASSERT_TRUE( files.hasValue() );
	ASSERT_EQ( 2u, files.value().size() );
	for ( const auto& file : files.value() ) {
		const auto contents =
			readString( fixture.vfs, destination.withAppendedSegment( file.name ) );
		if ( file.name.starts_with( "README" ) ) {
			EXPECT_STDSTREQ( "upper data", contents );
		} else {
			EXPECT_TRUE( file.name.starts_with( "Readme" ) );
			EXPECT_STDSTREQ( "mixed data is different", contents );
		}
	}
}

UTEST( VFSMTP, leavesTheStagedFolderUnpublishedWhenCancelled ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto pause = fixture.control<void ( * )( bool )>( "eepp_mtp_test_pause_upload" );
	auto paused = fixture.control<bool ( * )()>( "eepp_mtp_test_upload_paused" );
	ASSERT_TRUE( pause && paused );
	TempDir temp;
	ASSERT_TRUE(
		writeString( fixture.vfs, temp.uri().withAppendedSegment( "payload.bin" ), "payload" ) );
	const auto destination = fixture.storage.withAppendedSegment( "destination" );
	CopyOptions options;
	options.recursive = true;
	pause( true );
	auto transfer = fixture.vfs.copy( temp.uri(), destination, options );
	const bool started = TestLoop().runUntil( paused );
	transfer.cancel();
	pause( false );
	const auto result = waitFor( transfer.completion() );
	ASSERT_TRUE( started );
	EXPECT_EQ( VFSErrorCode::Cancelled, codeOf( result ) );
	const auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_TRUE( entries.value().front().name.starts_with( "eefm-folder-" ) );
}

UTEST( VFSMTP, fallsBackToDirectoryMetadataWhenFilenamePropertiesAreUnavailable ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto rejectNameQueries = fixture.control<void ( * )()>( "eepp_mtp_test_reject_name_queries" );
	auto fullListings = fixture.control<int ( * )()>( "eepp_mtp_test_subdirectory_listings" );
	ASSERT_TRUE( rejectNameQueries && fullListings );
	rejectNameQueries();

	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto folder = fixture.storage.withAppendedSegment( "destination" );
	const auto first = folder.withAppendedSegment( "first.bin" );
	const auto second = folder.withAppendedSegment( "second.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "data" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.makeDir( folder ) ).hasValue() );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, first ).completion() ).hasValue() );
	const auto before = fullListings();
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, second ).completion() ).hasValue() );
	EXPECT_EQ( before + 3, fullListings() );
	EXPECT_EQ( VFSErrorCode::AlreadyExists,
			   codeOf( waitFor( fixture.vfs.copy( source, second ).completion() ) ) );
	EXPECT_STDSTREQ( "data", readString( fixture.vfs, first ) );
	EXPECT_STDSTREQ( "data", readString( fixture.vfs, second ) );
}

UTEST( VFSMTP, rejectsDuplicateFinalNamesAfterPublish ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto duplicateName = fixture.control<void ( * )()>( "eepp_mtp_test_duplicate_published_name" );
	ASSERT_TRUE( duplicateName != nullptr );

	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "payload" ) );
	duplicateName();
	const auto result = waitFor( fixture.vfs.copy( source, destination ).completion() );
	EXPECT_EQ( VFSErrorCode::InvalidOperation, codeOf( result ) );
	auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 2u, entries.value().size() );
	EXPECT_STDSTREQ( "destination.bin", entries.value()[0].name );
	EXPECT_STDSTREQ( "destination.bin", entries.value()[1].name );
}

UTEST( VFSMTP, preservesDestinationCreatedDuringUpload ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto addConflict = fixture.control<void ( * )()>( "eepp_mtp_test_add_upload_conflict" );
	ASSERT_TRUE( addConflict != nullptr );

	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "payload" ) );
	addConflict();
	const auto result = waitFor( fixture.vfs.copy( source, destination ).completion() );
	EXPECT_EQ( VFSErrorCode::AlreadyExists, codeOf( result ) );
	auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_STDSTREQ( "destination.bin", entries.value().front().name );
	EXPECT_STDSTREQ( "x", readString( fixture.vfs, destination ) );
}

UTEST( VFSMTP, rejectsModifiedUploadAndDoesNotPublishTemporaryObject ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto pause = fixture.control<void ( * )( bool )>( "eepp_mtp_test_pause_upload" );
	auto paused = fixture.control<bool ( * )()>( "eepp_mtp_test_upload_paused" );
	ASSERT_TRUE( pause && paused );

	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "original" ) );

	pause( true );
	auto transfer = fixture.vfs.copy( source, destination );
	const bool started = TestLoop().runUntil( paused );
	const bool changed =
		started && FileSystem::fileWrite( source.getFSPath(), "original plus appended data" );
	pause( false );
	const auto result = waitFor( transfer.completion() );
	ASSERT_TRUE( started && changed );
	EXPECT_EQ( VFSErrorCode::ChangedExternally, codeOf( result ) );
	auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	EXPECT_TRUE( entries.value().empty() );
	EXPECT_STDSTREQ( "original plus appended data", readString( fixture.vfs, source ) );
}

UTEST( VFSMTP, overwritesAfterConflictApproval ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto repeatHandles = fixture.control<void ( * )()>( "eepp_mtp_test_repeat_handles" );
	ASSERT_TRUE( repeatHandles != nullptr );
	repeatHandles();
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "previous data" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, destination ).completion() ).hasValue() );
	ASSERT_TRUE( writeString( fixture.vfs, source, "new data" ) );
	EXPECT_EQ( VFSErrorCode::AlreadyExists,
			   codeOf( waitFor( fixture.vfs.copy( source, destination ).completion() ) ) );

	std::atomic<int> conflicts{ 0 };
	auto transfer =
		fixture.vfs.copy( source, destination, {}, [&]( TransferConflict, CancellationToken ) {
			++conflicts;
			return readyValue<ConflictResolution>(
				ConflictResolution{ {}, ConflictAction::Overwrite } );
		} );
	auto result = waitFor( transfer.completion() );
	ASSERT_TRUE( result.hasValue() );
	EXPECT_EQ( 1, conflicts.load() );
	EXPECT_EQ( 1u, result.value().filesTransferred );
	auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_STDSTREQ( "destination.bin", entries.value().front().name );
	EXPECT_STDSTREQ( "new data", readString( fixture.vfs, destination ) );
}

UTEST( VFSMTP, checksCompletedRenameAndDeleteWhenTheDeviceReportsFailure ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto publish = fixture.control<void ( * )()>( "eepp_mtp_test_error_after_publish" );
	auto remove = fixture.control<void ( * )()>( "eepp_mtp_test_error_after_delete" );
	ASSERT_TRUE( publish && remove );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "payload" ) );

	publish();
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, destination ).completion() ).hasValue() );
	EXPECT_STDSTREQ( "payload", readString( fixture.vfs, destination ) );
	remove();
	ASSERT_TRUE( waitFor( fixture.vfs.remove( destination ) ).hasValue() );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( fixture.vfs.stat( destination ) ) ) );
}

UTEST( VFSMTP, leavesThePreviousFileInPlaceWhenDeviceStoresAnIncompleteUpload ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto incompleteUpload = fixture.control<void ( * )()>( "eepp_mtp_test_incomplete_upload" );
	ASSERT_TRUE( incompleteUpload != nullptr );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "previous data" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, destination ).completion() ).hasValue() );
	ASSERT_TRUE( writeString( fixture.vfs, source, "new data" ) );

	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	incompleteUpload();
	auto result = waitFor( fixture.vfs.copy( source, destination, options ).completion() );
	ASSERT_EQ( VFSErrorCode::IO, codeOf( result ) );
	EXPECT_TRUE( result.error().message.find( "did not store the complete upload" ) !=
				 std::string::npos );
	auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_STDSTREQ( "previous data", readString( fixture.vfs, destination ) );
}

UTEST( VFSMTP, restoresPreviousFileWhenPublishingReplacementFails ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto failPublish = fixture.control<void ( * )()>( "eepp_mtp_test_fail_publish" );
	ASSERT_TRUE( failPublish != nullptr );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "previous data" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, destination ).completion() ).hasValue() );
	ASSERT_TRUE( writeString( fixture.vfs, source, "new data" ) );

	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	failPublish();
	EXPECT_EQ( VFSErrorCode::IO,
			   codeOf( waitFor( fixture.vfs.copy( source, destination, options ).completion() ) ) );
	auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
	ASSERT_TRUE( entries.hasValue() );
	ASSERT_EQ( 1u, entries.value().size() );
	EXPECT_STDSTREQ( "destination.bin", entries.value().front().name );
	EXPECT_STDSTREQ( "previous data", readString( fixture.vfs, destination ) );
}

UTEST( VFSMTP, retainsPreviousFileWhenDisconnectedDuringReplacement ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto disconnect = fixture.control<void ( * )()>( "eepp_mtp_test_disconnect_after_backup" );
	auto reconnect = fixture.control<void ( * )()>( "eepp_mtp_test_reconnect" );
	ASSERT_TRUE( disconnect && reconnect );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "previous data" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, destination ).completion() ).hasValue() );
	ASSERT_TRUE( writeString( fixture.vfs, source, "new data" ) );

	CopyOptions options;
	options.overwrite = OverwritePolicy::Overwrite;
	disconnect();
	auto result = waitFor( fixture.vfs.copy( source, destination, options ).completion() );
	ASSERT_EQ( VFSErrorCode::ConnectionLost, codeOf( result ) );
	reconnect();
	auto devices = fixture.provider->devices( true );
	ASSERT_TRUE( devices && devices->size() == 1 );
	auto storage = devices->front().uri.withAppendedSegment( "Internal shared storage" );
	EXPECT_EQ(
		VFSErrorCode::NotFound,
		codeOf( waitFor( fixture.vfs.stat( storage.withAppendedSegment( "destination.bin" ) ) ) ) );
	auto entries = waitFor( fixture.vfs.listAll( storage ) );
	ASSERT_TRUE( entries.hasValue() );
	std::string backup;
	for ( const auto& entry : entries.value() ) {
		if ( entry.name.starts_with( "eefm-backup-" ) && entry.name.ends_with( ".bak" ) )
			backup = entry.name;
	}
	ASSERT_FALSE( backup.empty() );
	EXPECT_TRUE( result.error().message.find( backup ) != std::string::npos );
	EXPECT_STDSTREQ( "previous data",
					 readString( fixture.vfs, storage.withAppendedSegment( backup ) ) );
}

UTEST( VFSMTP, onlyDeletesFoldersWithRecursiveAuthorization ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "local.bin" );
	const auto folder = fixture.storage.withAppendedSegment( "device-folder" );
	const auto target = temp.uri().withAppendedSegment( "moved-folder" );
	ASSERT_TRUE( waitFor( fixture.vfs.makeDir( folder ) ).hasValue() );
	EXPECT_EQ( VFSErrorCode::Unsupported, codeOf( waitFor( fixture.vfs.remove( folder ) ) ) );

	const auto child = folder.withAppendedSegment( "kept.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "payload" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, child ).completion() ).hasValue() );
	EXPECT_EQ( VFSErrorCode::Unsupported,
			   codeOf( waitFor( fixture.vfs.move( folder, target ).completion() ) ) );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( fixture.vfs.stat( target ) ) ) );
	EXPECT_STDSTREQ( "payload", readString( fixture.vfs, child ) );

	const auto renamed = fixture.storage.withAppendedSegment( "renamed-folder" );
	ASSERT_TRUE( waitFor( fixture.vfs.rename( folder, renamed ) ).hasValue() );
	ASSERT_TRUE( waitFor( fixture.vfs.remove( renamed, RemoveOptions{ true } ) ).hasValue() );
	EXPECT_EQ( VFSErrorCode::NotFound, codeOf( waitFor( fixture.vfs.stat( renamed ) ) ) );
}

UTEST( VFSMTP, keepsStaleReadsFromReusingHandlesInANewSession ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto failRead = fixture.control<void ( * )()>( "eepp_mtp_test_fail_read" );
	ASSERT_TRUE( failRead != nullptr );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "local.bin" );
	const auto old = fixture.storage.withAppendedSegment( "old.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "aaa" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, old ).completion() ).hasValue() );

	auto opened = waitFor( fixture.vfs.open( old, OpenFlags::Read ) );
	ASSERT_TRUE( opened.hasValue() );
	Uint8 buffer;
	failRead();
	EXPECT_EQ( VFSErrorCode::ConnectionLost,
			   codeOf( waitFor( opened.value().read( 0, { &buffer, 1 } ) ) ) );
	const auto replacement = fixture.storage.withAppendedSegment( "new.bin" );
	EXPECT_STDSTREQ( "bbb", readString( fixture.vfs, replacement ) );
	EXPECT_EQ( VFSErrorCode::ChangedExternally,
			   codeOf( waitFor( opened.value().read( 0, { &buffer, 1 } ) ) ) );
}

UTEST( VFSMTP, reloadOpensANewSessionAndKeepsTheDeviceLocation ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto resetOnClose = fixture.control<void ( * )()>( "eepp_mtp_test_reset_on_close" );
	auto addExternal =
		fixture.control<void ( * )( const char* )>( "eepp_mtp_test_add_external_file" );
	auto released = fixture.control<int ( * )()>( "eepp_mtp_test_releases" );
	ASSERT_TRUE( resetOnClose && addExternal && released );
	resetOnClose();
	auto names = [&] {
		std::vector<std::string> result;
		auto entries = waitFor( fixture.vfs.listAll( fixture.storage ) );
		if ( entries )
			for ( const auto& entry : entries.value() )
				result.push_back( entry.name );
		return result;
	};
	auto has = []( const std::vector<std::string>& list, std::string_view name ) {
		return std::find( list.begin(), list.end(), name ) != list.end();
	};

	EXPECT_TRUE( names().empty() );
	addExternal( "outside.txt" );
	// The device only reports it to a new session.
	EXPECT_FALSE( has( names(), "outside.txt" ) );

	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "local.bin" );
	const auto file = fixture.storage.withAppendedSegment( "file.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "abc" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, file ).completion() ).hasValue() );
	{
		// An open file keeps its session.
		auto opened = waitFor( fixture.vfs.open( file, OpenFlags::Read ) );
		ASSERT_TRUE( opened.hasValue() );
		EXPECT_TRUE( waitFor( fixture.vfs.invalidate( fixture.storage ) ).hasValue() );
		EXPECT_EQ( 0, released() );
		EXPECT_TRUE( waitFor( opened.value().close() ).hasValue() );
	}

	// The device enumerates again at another address, under the same location.
	EXPECT_TRUE( waitFor( fixture.vfs.invalidate( fixture.storage ) ).hasValue() );
	EXPECT_EQ( 1, released() );
	auto devices = fixture.provider->devices( true );
	ASSERT_TRUE( devices && devices->size() == 1 );
	EXPECT_TRUE( fixture.storage.getParent() == devices->front().uri );
	auto listed = names();
	EXPECT_TRUE( has( listed, "outside.txt" ) );
	EXPECT_TRUE( has( listed, "file.bin" ) );
}

UTEST( VFSMTP, releasesIdleSessionsAfterReadHandlesAndTransfersFinish ) {
	if ( !hasMTPFixture() )
		UTEST_SKIP( "Run with projects/scripts/tests/test_eefm_mtp_linux.py" );
	MTPFixture fixture;
	ASSERT_FALSE( fixture.storage.empty() );
	auto released = fixture.control<int ( * )()>( "eepp_mtp_test_releases" );
	ASSERT_TRUE( released != nullptr );
	TempDir temp;
	const auto source = temp.uri().withAppendedSegment( "source.bin" );
	const auto destination = fixture.storage.withAppendedSegment( "destination.bin" );
	ASSERT_TRUE( writeString( fixture.vfs, source, "payload" ) );
	ASSERT_TRUE( waitFor( fixture.vfs.copy( source, destination ).completion() ).hasValue() );

	auto opened = waitFor( fixture.vfs.open( destination, OpenFlags::Read ) );
	ASSERT_TRUE( opened.hasValue() );
	Sys::sleep( Milliseconds( 5100 ) );
	ASSERT_TRUE( fixture.checkIdle().hasValue() );
	EXPECT_EQ( 0, released() );
	ASSERT_TRUE( waitFor( opened.value().close() ).hasValue() );
	ASSERT_TRUE( fixture.checkIdle().hasValue() );
	EXPECT_EQ( 1, released() );

	TaskResolver<VFSResult<ConflictResolution>> answer;
	std::atomic<bool> waitingForConflict{ false };
	auto transfer =
		fixture.vfs.copy( source, destination, {}, [&]( TransferConflict, CancellationToken ) {
			auto pending = VFSTask<ConflictResolution>::create( answer );
			waitingForConflict = true;
			return pending;
		} );
	const bool waiting = TestLoop().runUntil( [&] { return waitingForConflict.load(); } );
	if ( waiting ) {
		Sys::sleep( Milliseconds( 5100 ) );
		EXPECT_TRUE( fixture.checkIdle().hasValue() );
		EXPECT_EQ( 1, released() );
		answer( Ok( ConflictResolution{ {}, ConflictAction::Rename } ) );
	} else {
		transfer.cancel();
	}
	auto result = waitFor( transfer.completion() );
	ASSERT_TRUE( waiting && result.hasValue() );
	EXPECT_EQ( 1u, result.value().filesTransferred );
}

#endif
