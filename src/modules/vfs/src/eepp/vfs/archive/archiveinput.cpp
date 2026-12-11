#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#include "archiveinput.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <limits>
#include <memory>
#if EE_PLATFORM == EE_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

namespace EE { namespace VFS { namespace detail {

namespace {
Uint32 archiveHeaderCRC( const Uint8* bytes, size_t size ) {
	Uint32 crc = 0xffffffff;
	for ( size_t i = 0; i < size; ++i ) {
		crc ^= bytes[i];
		for ( int bit = 0; bit < 8; ++bit )
			crc = ( crc >> 1 ) ^ ( ( crc & 1 ) ? 0xedb88320 : 0 );
	}
	return ~crc;
}

template <typename T> T readLittleEndian( const Uint8* bytes ) {
	T result = 0;
	for ( size_t i = 0; i < sizeof( T ); ++i )
		result |= static_cast<T>( bytes[i] ) << ( i * 8 );
	return result;
}
} // namespace

ArchiveInput::ArchiveInput( const std::string& path ) : mPath( path ) {
	if ( !openFile() )
		return;
#if EE_PLATFORM == EE_PLATFORM_WIN
	int result = _fseeki64( mFile, 0, SEEK_END );
#else
	int result = ::fseeko( mFile, 0, SEEK_END );
#endif
	mSize = result == 0 ? tell() : -1;
	if ( mSize < 0 || seek( 0 ) < 0 ) {
		std::fclose( mFile );
		mFile = nullptr;
	}
}

bool ArchiveInput::openFile() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	HANDLE handle =
		CreateFileW( String::fromUtf8( mPath ).toWideString().c_str(), GENERIC_READ,
					 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
					 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr );
	if ( handle == INVALID_HANDLE_VALUE )
		return false;
	int fd = _open_osfhandle( reinterpret_cast<std::intptr_t>( handle ), _O_RDONLY | _O_BINARY );
	if ( fd < 0 ) {
		CloseHandle( handle );
		return false;
	}
	mFile = _fdopen( fd, "rb" );
	if ( !mFile )
		_close( fd );
#else
	mFile = System::FileSystem::fopenUtf8( mPath, "rb" );
#endif
	return mFile != nullptr;
}

bool ArchiveInput::suspend() {
	if ( !mFile )
		return false;
	mPosition = tell();
	int result = std::fclose( mFile );
	mFile = nullptr;
	return result == 0 && mPosition >= 0;
}

bool ArchiveInput::resume() {
	if ( mFile )
		return true;
	if ( !openFile() )
		return false;
	if ( seek( mPosition ) < 0 ) {
		std::fclose( mFile );
		mFile = nullptr;
		return false;
	}
	return true;
}

ArchiveInput::~ArchiveInput() {
	if ( mFile )
		std::fclose( mFile );
}

std::intptr_t ArchiveInput::read( char* data, size_t size ) {
	const size_t got = std::fread( data, 1, size, mFile );
	return got == 0 && std::ferror( mFile ) ? -1 : static_cast<std::intptr_t>( got );
}

Int64 ArchiveInput::seek( Int64 position ) {
	if ( position < 0 || !mFile )
		return -1;
#if EE_PLATFORM == EE_PLATFORM_WIN
	return _fseeki64( mFile, position, SEEK_SET ) == 0 ? position : -1;
#else
	if ( static_cast<Uint64>( position ) >
		 static_cast<Uint64>( std::numeric_limits<off_t>::max() ) )
		return -1;
	return ::fseeko( mFile, static_cast<off_t>( position ), SEEK_SET ) == 0 ? position : -1;
#endif
}

Int64 ArchiveInput::tell() const {
	if ( !mFile )
		return -1;
#if EE_PLATFORM == EE_PLATFORM_WIN
	return _ftelli64( mFile );
#else
	return ::ftello( mFile );
#endif
}

ArchiveInput::Rar ArchiveInput::rarVolume() {
	std::array<Uint8, 32> header;
	if ( !isOpen() || seek( 0 ) < 0 )
		return Rar::None;
	const auto size = read( reinterpret_cast<char*>( header.data() ), header.size() );
	if ( size < 11 || std::memcmp( header.data(), "Rar!\x1a\x07", 6 ) != 0 )
		return Rar::None;
	if ( header[6] == 0 && header[9] == 0x73 && ( header[10] & 1 ) )
		return ( header[10] & 0x10 ) ? Rar::Rar4 : Rar::Rar4OldNaming;
	if ( header[6] != 1 || header[7] != 0 )
		return Rar::None;
	// After the RAR5 signature and CRC, skip the header size, then read the main header's
	// archive flags. Only their low bit is needed to identify a volume.
	std::intptr_t offset = 12;
	auto nextVint = [&] {
		const auto start = offset;
		while ( offset < size && ( header[offset++] & 0x80 ) ) {
		}
		return start < size ? header[start] & 0x7f : 0;
	};
	nextVint();
	if ( nextVint() != 1 )
		return Rar::None;
	if ( nextVint() & 1 )
		nextVint(); // Extra area size, when present.
	return ( nextVint() & 1 ) ? Rar::Rar5 : Rar::None;
}

bool ArchiveInput::rarContinues( Rar format ) {
	// A decoder can report clean EOF on a missing volume while skipping file data to list the
	// archive. Check the last volume's end header and only trust a matching header CRC.
	std::array<Uint8, 20> tail;
	const auto count = readTail( tail );
	for ( size_t i = tail.size() - count; i + 7 <= tail.size(); ++i ) {
		const auto* header = tail.data() + i;
		if ( ( format == Rar::Rar4 || format == Rar::Rar4OldNaming ) && header[2] == 0x7b &&
			 ( header[3] & 1 ) ) {
			const size_t size = readLittleEndian<Uint16>( header + 5 );
			if ( size >= 7 && size <= tail.size() - i &&
				 ( archiveHeaderCRC( header + 2, size - 2 ) & 0xffff ) ==
					 readLittleEndian<Uint16>( header ) )
				return true;
		}
		// RAR5's end header contains three single-byte vints: type, header flags, end flags.
		if ( format == Rar::Rar5 && i + 8 <= tail.size() && header[4] == 3 && header[5] == 5 &&
			 ( header[7] & 1 ) &&
			 archiveHeaderCRC( header + 4, 4 ) == readLittleEndian<Uint32>( header ) )
			return true;
	}
	return false;
}

std::optional<Uint64> ArchiveInput::sevenZipSize() {
	std::array<Uint8, 32> header;
	if ( !isOpen() || seek( 0 ) < 0 ||
		 read( reinterpret_cast<char*>( header.data() ), header.size() ) !=
			 static_cast<std::intptr_t>( header.size() ) ||
		 std::memcmp( header.data(), "7z\xbc\xaf\x27\x1c", 6 ) != 0 ||
		 archiveHeaderCRC( header.data() + 12, 20 ) !=
			 readLittleEndian<Uint32>( header.data() + 8 ) )
		return {};
	const auto offset = readLittleEndian<Uint64>( header.data() + 12 );
	const auto size = readLittleEndian<Uint64>( header.data() + 20 );
	if ( offset > std::numeric_limits<Uint64>::max() - header.size() ||
		 size > std::numeric_limits<Uint64>::max() - header.size() - offset )
		return {};
	return header.size() + offset + size;
}

size_t ArchiveInput::readTail( std::span<Uint8> buffer ) {
	if ( !isOpen() )
		return 0;
	const auto count = static_cast<size_t>( std::min<Int64>( mSize, buffer.size() ) );
	if ( seek( mSize - count ) < 0 || read( reinterpret_cast<char*>( buffer.last( count ).data() ),
											count ) != static_cast<std::intptr_t>( count ) )
		return 0;
	return count;
}

std::optional<Uint32> ArchiveInput::zipLastDisk() {
	std::array<Uint8, 42> fixed;
	const auto count = readTail( fixed );
	auto disk = zipLastDisk( std::span<const Uint8>( fixed ).last( count ) );
	if ( disk || count < fixed.size() )
		return disk;
	// A ZIP comment can put the end record farther back from the end of the file.
	auto tail = std::make_unique_for_overwrite<Uint8[]>( ZipTailSize );
	std::span<Uint8> buffer( tail.get(), ZipTailSize );
	return zipLastDisk( buffer.last( readTail( buffer ) ) );
}

std::optional<Uint32> ArchiveInput::zipLastDisk( std::span<const Uint8> tail ) {
	constexpr size_t EndRecordSize = 22;
	constexpr size_t LocatorSize = 20;
	if ( tail.size() < EndRecordSize )
		return {};
	for ( size_t i = tail.size() - EndRecordSize + 1; i-- > 0; ) {
		const auto* end = tail.data() + i;
		if ( readLittleEndian<Uint32>( end ) != 0x06054b50 ||
			 readLittleEndian<Uint16>( end + 20 ) != tail.size() - i - EndRecordSize )
			continue;
		const auto disk = readLittleEndian<Uint16>( end + 4 );
		if ( disk != 0xffff )
			return disk;
		if ( i >= LocatorSize && readLittleEndian<Uint32>( end - LocatorSize ) == 0x07064b50 ) {
			const auto disks = readLittleEndian<Uint32>( end - 4 );
			if ( disks > 0 )
				return disks - 1;
		}
	}
	return {};
}

}}} // namespace EE::VFS::detail
