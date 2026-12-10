#ifndef EE_VFS_MTPAPI_HPP
#define EE_VFS_MTPAPI_HPP

#include <cstdint>
#include <ctime>
#include <eepp/config.hpp>
#include <eepp/core/noncopyable.hpp>

namespace EE { namespace VFS { namespace MTP {

/** Subset of the public libmtp.so.9 ABI. Only the prefix of MTPDevice is used. Keep the field
 * layouts and enum values in sync with libmtp's src/libmtp.h.in. */
struct MTPStorage {
	Uint32 id;
	Uint16 storageType;
	Uint16 filesystemType;
	Uint16 access;
	std::uint64_t capacity;
	std::uint64_t freeBytes;
	std::uint64_t freeObjects;
	char* description;
	char* volume;
	MTPStorage* next;
	MTPStorage* previous;
};

struct MTPDevice {
	Uint8 objectBits;
	void* params;
	void* usb;
	MTPStorage* storage;
};

struct MTPDeviceEntry {
	char* vendor;
	Uint16 vendorId;
	char* product;
	Uint16 productId;
	Uint32 flags;
};

struct MTPRawDevice {
	MTPDeviceEntry entry;
	Uint32 bus;
	Uint8 address;
};

enum MTPFileType : unsigned { Folder = 0, Unknown = 44 };
enum MTPErrorCode : unsigned { Success = 0, NoDevice = 5, StorageFull = 6, Cancelled = 8 };
enum MTPProperty : unsigned { ObjectFileName = 6 };

struct MTPFile {
	Uint32 id;
	Uint32 parent;
	Uint32 storage;
	char* name;
	std::uint64_t size;
	std::time_t modified;
	MTPFileType type;
	MTPFile* next;
};

struct MTPError {
	MTPErrorCode code;
	char* text;
	MTPError* next;
};

constexpr Uint32 StorageRoot = 0xffffffff;
/** DEVICE_FLAG_FORCE_RESET_ON_CLOSE in MTPDeviceEntry::flags. libmtp resets these devices (all
 * Android devices) when releasing them, and the device then enumerates again. */
constexpr Uint32 ForceResetOnClose = 0x10000000;
constexpr unsigned PartialObject = 0;
using Progress = int ( * )( std::uint64_t sent, std::uint64_t total, const void* data );
using ReadSource = Uint16 ( * )( void*, void*, Uint32, unsigned char*, Uint32* );

class MTPAPI : NonCopyable {
  public:
	static const MTPAPI& get();

	bool available() const { return mLibrary != nullptr; }

	MTPErrorCode ( *detect )( MTPRawDevice**, int* ){};
	MTPDevice* ( *open )(MTPRawDevice*){};
	void ( *release )( MTPDevice* ){};
	int ( *getStorage )( MTPDevice*, int ){};
	MTPFile* ( *getFiles )(MTPDevice*, Uint32, Uint32){};
	MTPFile* ( *getFile )(MTPDevice*, Uint32){};
	void ( *destroyFile )( MTPFile* ){};
	int ( *download )( MTPDevice*, Uint32, int, Progress, const void* ){};
	int ( *upload )( MTPDevice*, ReadSource, void*, MTPFile*, Progress, const void* ){};
	int ( *setFilename )( MTPDevice*, MTPFile*, const char* ){};
	int ( *deleteObject )( MTPDevice*, Uint32 ){};
	Uint32 ( *createFolder )( MTPDevice*, char*, Uint32, Uint32 ){};
	MTPError* ( *errors )(MTPDevice*){};
	void ( *clearErrors )( MTPDevice* ){};
	int ( *hasCapability )( MTPDevice*, unsigned ){};
	int ( *getPartial )( MTPDevice*, Uint32, std::uint64_t, Uint32, unsigned char**, unsigned* ){};
	int ( *getChildren )( MTPDevice*, Uint32, Uint32, Uint32** ){};
	char* ( *getString )(MTPDevice*, Uint32, MTPProperty){};

  private:
	MTPAPI();
	void* mLibrary{};
};

}}} // namespace EE::VFS::MTP

#endif
