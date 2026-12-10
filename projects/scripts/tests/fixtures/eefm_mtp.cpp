// Private runtime fixture for vfs_mtp_tests.cpp. It exports the libudev and libmtp
// symbols used by MTPProvider and keeps every object in memory.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <eepp/vfs/mtp/mtpapi.hpp>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

using namespace EE;
using namespace EE::VFS::MTP;

namespace {

struct Object {
	Uint32 parent;
	std::string name;
	std::vector<Uint8> bytes;
	MTPFileType type;
};

std::unordered_map<Uint32, Object> objects;
std::atomic<bool> pauseUpload{ false };
std::atomic<bool> uploadPaused{ false };
std::atomic<bool> failRead{ false };
std::atomic<bool> failPublish{ false };
std::atomic<bool> repeatHandles{ false };
std::atomic<bool> incompleteUpload{ false };
std::atomic<bool> errorAfterPublish{ false };
std::atomic<bool> errorAfterDelete{ false };
std::atomic<bool> disconnectAfterBackup{ false };
std::atomic<bool> addUploadConflict{ false };
std::atomic<bool> addFolderConflict{ false };
std::atomic<bool> rejectNameQueries{ false };
std::atomic<bool> duplicatePublishedName{ false };
std::atomic<bool> connected{ true };
// Simulates an Android device: libmtp resets it on release, and it enumerates again at a new
// address after a short absence.
std::atomic<bool> resetOnClose{ false };
std::atomic<unsigned> address{ 1 };
std::atomic<std::chrono::steady_clock::rep> absentUntil{ 0 };
// Objects created on the device by something else. Like Android's MTP server cache, a session
// only reports them once it is opened after they were created.
std::vector<Object> external;
std::mutex externalMutex;
std::atomic<int> releases{ 0 };
std::atomic<int> subdirectoryListings{ 0 };
std::atomic<int> handleListings{ 0 };
std::atomic<int> fileMetadataReads{ 0 };
int sessionsOpened = 0;
Uint32 nextObject = 1;
bool hasError = false;
MTPError lostSession{ NoDevice, nullptr, nullptr };
char storageName[] = "Internal shared storage";
MTPStorage storage{ 1, 0,			0,		 0,		  1024 * 1024, 1024 * 1024,
					0, storageName, nullptr, nullptr, nullptr };
int udevObject;

MTPFile* metadata( Uint32 id, const Object& object ) {
	return new MTPFile{
		id, object.parent, storage.id, strdup( object.name.c_str() ), object.bytes.size(),
		1,	object.type,   nullptr };
}

void deleteObject( Uint32 id ) {
	for ( auto it = objects.begin(); it != objects.end(); ) {
		if ( it->second.parent != id ) {
			++it;
			continue;
		}
		deleteObject( it->first );
		it = objects.begin();
	}
	objects.erase( id );
}

} // namespace

extern "C" {

void eepp_mtp_test_reset() {
	objects.clear();
	pauseUpload = false;
	uploadPaused = false;
	failRead = false;
	failPublish = false;
	repeatHandles = false;
	incompleteUpload = false;
	errorAfterPublish = false;
	errorAfterDelete = false;
	disconnectAfterBackup = false;
	addUploadConflict = false;
	addFolderConflict = false;
	rejectNameQueries = false;
	duplicatePublishedName = false;
	connected = true;
	resetOnClose = false;
	address = 1;
	absentUntil = 0;
	{
		std::lock_guard lock( externalMutex );
		external.clear();
	}
	releases = 0;
	subdirectoryListings = 0;
	handleListings = 0;
	fileMetadataReads = 0;
	sessionsOpened = 0;
	nextObject = 1;
	hasError = false;
}
void eepp_mtp_test_pause_upload( bool pause ) {
	pauseUpload = pause;
}
bool eepp_mtp_test_upload_paused() {
	return uploadPaused;
}
void eepp_mtp_test_fail_read() {
	failRead = true;
}
void eepp_mtp_test_fail_publish() {
	failPublish = true;
}
void eepp_mtp_test_repeat_handles() {
	repeatHandles = true;
}
void eepp_mtp_test_incomplete_upload() {
	incompleteUpload = true;
}
void eepp_mtp_test_error_after_publish() {
	errorAfterPublish = true;
}
void eepp_mtp_test_error_after_delete() {
	errorAfterDelete = true;
}
void eepp_mtp_test_disconnect_after_backup() {
	disconnectAfterBackup = true;
}
void eepp_mtp_test_reset_on_close() {
	resetOnClose = true;
}
void eepp_mtp_test_add_external_file( const char* name ) {
	std::lock_guard lock( externalMutex );
	external.push_back( Object{ StorageRoot, name, { 'x' }, Unknown } );
}
void eepp_mtp_test_reconnect() {
	connected = true;
}
void eepp_mtp_test_add_upload_conflict() {
	addUploadConflict = true;
}
void eepp_mtp_test_add_folder_conflict() {
	addFolderConflict = true;
}
void eepp_mtp_test_reject_name_queries() {
	rejectNameQueries = true;
}
void eepp_mtp_test_duplicate_published_name() {
	duplicatePublishedName = true;
}
int eepp_mtp_test_releases() {
	return releases;
}
int eepp_mtp_test_subdirectory_listings() {
	return subdirectoryListings;
}
int eepp_mtp_test_handle_listings() {
	return handleListings;
}
int eepp_mtp_test_file_metadata_reads() {
	return fileMetadataReads;
}

void* udev_new() {
	return &udevObject;
}
void* udev_unref( void* ) {
	return nullptr;
}
void* udev_monitor_new_from_netlink( void*, const char* ) {
	return nullptr;
}
void* udev_monitor_unref( void* ) {
	return nullptr;
}
int udev_monitor_filter_add_match_subsystem_devtype( void*, const char*, const char* ) {
	return 0;
}
int udev_monitor_enable_receiving( void* ) {
	return 0;
}
int udev_monitor_get_fd( void* ) {
	return -1;
}
void* udev_monitor_receive_device( void* ) {
	return nullptr;
}
void* udev_enumerate_new( void* ) {
	return &udevObject;
}
void* udev_enumerate_unref( void* ) {
	return nullptr;
}
int udev_enumerate_add_match_subsystem( void*, const char* ) {
	return 0;
}
int udev_enumerate_scan_devices( void* ) {
	return 0;
}
bool present() {
	return connected && std::chrono::steady_clock::now().time_since_epoch().count() >= absentUntil;
}
void* udev_enumerate_get_list_entry( void* ) {
	return present() ? &udevObject : nullptr;
}
void* udev_list_entry_get_next( void* ) {
	return nullptr;
}
const char* udev_list_entry_get_name( void* ) {
	return "/sys/eepp-mtp-fixture";
}
void* udev_device_new_from_syspath( void*, const char* ) {
	return present() ? &udevObject : nullptr;
}
void* udev_device_unref( void* ) {
	return nullptr;
}
const char* udev_device_get_action( void* ) {
	return nullptr;
}
const char* udev_device_get_syspath( void* ) {
	return "/sys/eepp-mtp-fixture";
}
const char* udev_device_get_devnode( void* ) {
	return "/dev/null";
}
const char* udev_device_get_property_value( void*, const char* property ) {
	if ( !std::strcmp( property, "ID_MTP_DEVICE" ) )
		return "1";
	if ( !std::strcmp( property, "BUSNUM" ) )
		return "001";
	static thread_local std::string value;
	if ( !std::strcmp( property, "DEVNUM" ) || !std::strcmp( property, "USEC_INITIALIZED" ) ) {
		value = std::to_string( address );
		return value.c_str();
	}
	return nullptr;
}
const char* udev_device_get_sysattr_value( void*, const char* attribute ) {
	return std::strcmp( attribute, "serial" ) ? "Fixture Android" : "FIXTURE01";
}

void LIBMTP_Init() {}
MTPErrorCode LIBMTP_Detect_Raw_Devices( MTPRawDevice** result, int* count ) {
	*result = static_cast<MTPRawDevice*>( std::calloc( 1, sizeof( MTPRawDevice ) ) );
	( *result )->entry.flags = resetOnClose ? ForceResetOnClose : 0;
	( *result )->bus = 1;
	( *result )->address = address;
	*count = 1;
	return Success;
}
MTPDevice* LIBMTP_Open_Raw_Device_Uncached( MTPRawDevice* ) {
	if ( ++sessionsOpened > 1 ) {
		for ( auto& [id, object] : objects ) {
			if ( object.name == "old.bin" ) {
				object.name = "new.bin";
				std::fill( object.bytes.begin(), object.bytes.end(), 'b' );
			}
		}
	}
	{
		std::lock_guard lock( externalMutex );
		for ( auto& object : external )
			objects.emplace( nextObject++, std::move( object ) );
		external.clear();
	}
	return new MTPDevice{ 32, nullptr, nullptr, &storage };
}
void LIBMTP_Release_Device( MTPDevice* device ) {
	++releases;
	delete device;
	if ( resetOnClose ) {
		++address;
		absentUntil = ( std::chrono::steady_clock::now() + std::chrono::milliseconds( 200 ) )
						  .time_since_epoch()
						  .count();
	}
}
int LIBMTP_Get_Storage( MTPDevice*, int ) {
	return 0;
}
MTPFile* LIBMTP_Get_Files_And_Folders( MTPDevice*, Uint32 id, Uint32 parent ) {
	if ( id != storage.id )
		return nullptr;
	if ( parent != StorageRoot )
		++subdirectoryListings;
	MTPFile* list = nullptr;
	auto** tail = &list;
	for ( const auto& [id, object] : objects ) {
		if ( object.parent == parent ) {
			*tail = metadata( id, object );
			tail = &( *tail )->next;
			if ( repeatHandles ) {
				*tail = metadata( id, object );
				tail = &( *tail )->next;
			}
		}
	}
	return list;
}
MTPFile* LIBMTP_Get_Filemetadata( MTPDevice*, Uint32 id ) {
	++fileMetadataReads;
	auto found = objects.find( id );
	return found != objects.end() ? metadata( id, found->second ) : nullptr;
}
int LIBMTP_Get_Children( MTPDevice*, Uint32 id, Uint32 parent, Uint32** out ) {
	if ( id != storage.id )
		return -1;
	if ( parent != StorageRoot )
		++handleListings;
	std::vector<Uint32> handles;
	for ( const auto& [id, object] : objects ) {
		if ( object.parent != parent )
			continue;
		handles.push_back( id );
		if ( repeatHandles )
			handles.push_back( id );
	}
	if ( handles.empty() )
		return 0;
	const auto bytes = handles.size() * sizeof( Uint32 );
	*out = static_cast<Uint32*>( std::malloc( bytes ) );
	if ( !*out )
		return -1;
	std::memcpy( *out, handles.data(), bytes );
	return static_cast<int>( handles.size() );
}
char* LIBMTP_Get_String_From_Object( MTPDevice*, Uint32 id, MTPProperty property ) {
	if ( rejectNameQueries || property != ObjectFileName )
		return nullptr;
	auto found = objects.find( id );
	return found != objects.end() ? strdup( found->second.name.c_str() ) : nullptr;
}
void LIBMTP_destroy_file_t( MTPFile* file ) {
	std::free( file->name );
	delete file;
}
int LIBMTP_Get_File_To_File_Descriptor( MTPDevice*, Uint32 id, int fd, Progress, const void* ) {
	const auto& bytes = objects.at( id ).bytes;
	return write( fd, bytes.data(), bytes.size() ) == static_cast<ssize_t>( bytes.size() ) ? 0 : -1;
}
int LIBMTP_Send_File_From_Handler( MTPDevice*, ReadSource read, void* source, MTPFile* file,
								   Progress progress, const void* context ) {
	file->id = nextObject++;
	auto& object = objects.emplace( file->id, Object{ file->parent, file->name, {}, file->type } )
					   .first->second;
	Uint8 buffer[1024];
	while ( object.bytes.size() < file->size ) {
		Uint32 count = 0;
		auto want = std::min<std::uint64_t>( sizeof( buffer ), file->size - object.bytes.size() );
		if ( read( nullptr, source, want, buffer, &count ) != 0 || count == 0 )
			return -1;
		object.bytes.insert( object.bytes.end(), buffer, buffer + count );
		if ( pauseUpload ) {
			uploadPaused = true;
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 5 );
			while ( pauseUpload && std::chrono::steady_clock::now() < deadline )
				std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
			uploadPaused = false;
			if ( pauseUpload )
				return -1;
		}
		if ( progress( object.bytes.size(), file->size, context ) )
			return -1;
	}
	if ( incompleteUpload.exchange( false ) )
		object.bytes.clear();
	if ( addUploadConflict.exchange( false ) )
		objects.emplace( nextObject++,
						 Object{ file->parent, "destination.bin", { 'x' }, Unknown } );
	if ( addFolderConflict.exchange( false ) ) {
		const auto final = nextObject++;
		objects.emplace( final,
						 Object{ objects.at( file->parent ).parent, "destination", {}, Folder } );
		objects.emplace( nextObject++, Object{ final, "existing.bin", { 'x' }, Unknown } );
	}
	return 0;
}
int LIBMTP_Set_File_Name( MTPDevice*, MTPFile* file, const char* name ) {
	if ( !connected )
		return -1;
	auto& current = objects.at( file->id ).name;
	const bool publishing = current.starts_with( "eefm-upload-" );
	if ( publishing && failPublish.exchange( false ) )
		return -1;
	current = name;
	std::free( file->name );
	file->name = strdup( name );
	if ( publishing && duplicatePublishedName.exchange( false ) )
		objects.emplace( nextObject++, Object{ file->parent, name, { 'x' }, Unknown } );
	if ( current.starts_with( "eefm-backup-" ) && disconnectAfterBackup.exchange( false ) )
		connected = false;
	return publishing && errorAfterPublish.exchange( false ) ? -1 : 0;
}
int LIBMTP_Delete_Object( MTPDevice*, Uint32 id ) {
	if ( !connected )
		return -1;
	deleteObject( id );
	return errorAfterDelete.exchange( false ) ? -1 : 0;
}
Uint32 LIBMTP_Create_Folder( MTPDevice*, char* name, Uint32 parent, Uint32 ) {
	const auto id = nextObject++;
	objects.emplace( id, Object{ parent, name, {}, Folder } );
	return id;
}
MTPError* LIBMTP_Get_Errorstack( MTPDevice* ) {
	return hasError ? &lostSession : nullptr;
}
void LIBMTP_Clear_Errorstack( MTPDevice* ) {
	hasError = false;
}
int LIBMTP_Check_Capability( MTPDevice*, unsigned ) {
	return 1;
}
int LIBMTP_GetPartialObject( MTPDevice*, Uint32 id, std::uint64_t offset, Uint32 count,
							 unsigned char** out, unsigned* received ) {
	if ( failRead.exchange( false ) ) {
		hasError = true;
		return -1;
	}
	const auto& bytes = objects.at( id ).bytes;
	*received =
		offset >= bytes.size() ? 0 : std::min<std::uint64_t>( count, bytes.size() - offset );
	*out = static_cast<unsigned char*>( std::malloc( *received ) );
	if ( *received )
		std::memcpy( *out, bytes.data() + offset, *received );
	return 0;
}

} // extern "C"
