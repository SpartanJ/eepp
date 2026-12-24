#include <eepp/system/filesystem.hpp>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <eepp/system/iostreamfile.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/uuid.hpp>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>

#if EE_PLATFORM == EE_PLATFORM_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <aclapi.h>
#include <io.h>
#include <sddl.h>
#else
#include <unistd.h>
#endif

#ifndef EE_COMPILER_MSVC
#include <dirent.h>
#else
#include <direct.h>
#ifndef S_ISDIR
#define S_ISDIR( mode ) ( ( ( mode ) & S_IFMT ) == S_IFDIR )
#endif
#endif

#if defined( EE_PLATFORM_POSIX )
#if EE_PLATFORM != EE_PLATFORM_ANDROID
#include <sys/statvfs.h>
#else
#include <sys/vfs.h>
#define statvfs statfs
#define fstatvfs fstatfs
#endif
#endif

namespace EE { namespace System {

std::string FileSystem::getOSSlash() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return std::string( "\\" );
#else
	return std::string( "/" );
#endif
}

bool FileSystem::fileGet( const std::string& path, ScopedBuffer& data ) {
	if ( fileExists( path ) ) {
		IOStreamFile fs( path );

		data.reset( fs.getSize() );

		fs.read( reinterpret_cast<char*>( data.get() ), data.length() );

		return true;
	}

	return false;
}

bool FileSystem::fileGet( const std::string& path, std::vector<Uint8>& data ) {
	if ( fileExists( path ) ) {
		IOStreamFile fs( path );
		ios_size fsize = fs.getSize();

		data.clear();
		data.resize( fsize );

		fs.read( reinterpret_cast<char*>( &data[0] ), fsize );

		return true;
	}

	return false;
}

bool FileSystem::fileGet( const std::string& path, std::string& data ) {
	if ( fileExists( path ) ) {
		IOStreamFile fs( path );
		ios_size fsize = fs.getSize();

		if ( fsize < 0 )
			return false;

		data.clear();
		data.resize( static_cast<size_t>( fsize ) );

		if ( fsize > 0 )
			fs.read( data.data(), fsize );

		return true;
	}

	return false;
}

namespace {

#if EE_PLATFORM == EE_PLATFORM_WIN
bool privateWindowsHandle( HANDLE file, bool directory ) {
	BY_HANDLE_FILE_INFORMATION info{};
	if ( !GetFileInformationByHandle( file, &info ) ||
		 ( info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT ) ||
		 ( ( info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) != 0 ) != directory ||
		 ( !directory && info.nNumberOfLinks != 1 ) )
		return false;

	PSID owner = nullptr;
	PACL dacl = nullptr;
	PSECURITY_DESCRIPTOR descriptor = nullptr;
	if ( GetSecurityInfo( file, SE_FILE_OBJECT,
						  OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr,
						  &dacl, nullptr, &descriptor ) != ERROR_SUCCESS )
		return false;
	const ScopedOp freeSecurity( nullptr, [descriptor] { LocalFree( descriptor ); } );
	PSID current = nullptr;
	if ( !ConvertStringSidToSidW( String( Sys::Windows::identity().sid ).toWideString().c_str(),
								  &current ) )
		return false;
	const ScopedOp freeUser( nullptr, [current] { LocalFree( current ); } );
	if ( !owner || !dacl ||
		 ( !EqualSid( current, owner ) &&
		   !( Sys::Windows::identity().elevated &&
			  IsWellKnownSid( owner, WinBuiltinAdministratorsSid ) ) ) )
		return false;
	constexpr DWORD WriteAccess = FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_WRITE_EA |
								  FILE_DELETE_CHILD | FILE_WRITE_ATTRIBUTES | DELETE | WRITE_DAC |
								  WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;
	for ( DWORD i = 0; i < dacl->AceCount; ++i ) {
		void* ace = nullptr;
		if ( !GetAce( dacl, i, &ace ) )
			return false;
		const auto& header = *static_cast<ACE_HEADER*>( ace );
		if ( ( header.AceFlags & INHERIT_ONLY_ACE ) || header.AceType == ACCESS_DENIED_ACE_TYPE )
			continue;
		if ( header.AceType != ACCESS_ALLOWED_ACE_TYPE )
			return false;
		auto& allow = *static_cast<ACCESS_ALLOWED_ACE*>( ace );
		auto* sid = &allow.SidStart;
		if ( EqualSid( current, sid ) || IsWellKnownSid( sid, WinCreatorOwnerRightsSid ) ||
			 IsWellKnownSid( sid, WinLocalSystemSid ) ||
			 ( directory && IsWellKnownSid( sid, WinBuiltinAdministratorsSid ) ) )
			continue;
		if ( !directory || ( allow.Mask & WriteAccess ) )
			return false;
	}
	return true;
}

#endif

bool accessPrivateFile( const std::string& path, bool allowMissing, std::string* data,
						size_t maxSize ) {
	if ( path.empty() || path.back() == '/' || path.find( '\0' ) != std::string::npos )
		return false;
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( path.back() == '\\' || path.find( ':', 2 ) != std::string::npos ||
		 ( path.size() >= 2 && path[1] == ':' && !FileSystem::isAbsoluteLocalPath( path ) ) )
		return false;
	auto directory = FileSystem::fileRemoveFileName( path );
#else
	const auto separator = path.rfind( '/' );
	auto directory = path.substr( 0, separator == std::string::npos ? 0 : separator + 1 );
#endif
	if ( directory.empty() )
		directory = ".";
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( Sys::Windows::identity().sid.empty() )
		return false;
	while ( directory.size() > 3 && ( directory.back() == '\\' || directory.back() == '/' ) )
		directory.pop_back();
	const auto parent = CreateFileW(
		String( directory ).toWideString().c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr );
	if ( parent == INVALID_HANDLE_VALUE )
		return false;
	const ScopedOp closeParent( nullptr, [parent] { CloseHandle( parent ); } );
	if ( !privateWindowsHandle( parent, true ) )
		return false;
	const auto file = CreateFileW( String( path ).toWideString().c_str(),
								   READ_CONTROL | FILE_READ_ATTRIBUTES | FILE_READ_DATA,
								   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
								   OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr );
	if ( file == INVALID_HANDLE_VALUE )
		return allowMissing && GetLastError() == ERROR_FILE_NOT_FOUND;
	const bool valid = privateWindowsHandle( file, false );
	if ( !valid || !data ) {
		CloseHandle( file );
		return valid;
	}
	const int descriptor =
		_open_osfhandle( reinterpret_cast<intptr_t>( file ), _O_RDONLY | _O_BINARY | _O_NOINHERIT );
	if ( descriptor < 0 ) {
		CloseHandle( file );
		return false;
	}
	FILE* stream = _fdopen( descriptor, "rb" );
	if ( !stream )
		_close( descriptor );
#elif defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	if ( getuid() != geteuid() || getgid() != getegid() )
		return false;
	while ( directory.size() > 1 && directory.back() == '/' )
		directory.pop_back();
	const int parent = ::open( directory.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC );
	if ( parent < 0 )
		return false;
	struct stat info{};
	if ( fstat( parent, &info ) != 0 || info.st_uid != getuid() || ( info.st_mode & 0022 ) ) {
		::close( parent );
		return false;
	}
	const auto name = path.substr( separator == std::string::npos ? 0 : separator + 1 );
	const int descriptor =
		openat( parent, name.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC );
	const bool missing = descriptor < 0 && errno == ENOENT;
	::close( parent );
	if ( descriptor < 0 )
		return allowMissing && missing;
	const bool valid = fstat( descriptor, &info ) == 0 && S_ISREG( info.st_mode ) &&
					   info.st_uid == getuid() && info.st_nlink == 1 && !( info.st_mode & 0077 );
	if ( !valid || !data ) {
		::close( descriptor );
		return valid;
	}
	FILE* stream = fdopen( descriptor, "rb" );
	if ( !stream )
		::close( descriptor );
#else
	(void)allowMissing;
	(void)data;
	(void)maxSize;
	FILE* stream = nullptr;
#endif
	if ( !stream )
		return false;
	const ScopedOp closeStream( nullptr, [stream] { std::fclose( stream ); } );
	std::string result;
	char buffer[4096];
	while ( result.size() < maxSize ) {
		const size_t count =
			std::fread( buffer, 1, std::min( sizeof( buffer ), maxSize - result.size() ), stream );
		if ( !count )
			break;
		result.append( buffer, count );
	}
	if ( std::fgetc( stream ) != EOF || std::ferror( stream ) )
		return false;
	*data = std::move( result );
	return true;
}

} // namespace

bool FileSystem::fileGetPrivate( const std::string& path, std::string& data, size_t maxSize ) {
	return accessPrivateFile( path, false, &data, maxSize );
}

bool FileSystem::isPrivateFile( const std::string& path, bool allowMissing ) {
	return accessPrivateFile( path, allowMissing, nullptr, 0 );
}

bool FileSystem::fileCopy( const std::string& src, const std::string& dst ) {
	try {
#if EE_PLATFORM == EE_PLATFORM_WIN
		std::filesystem::path source = String( src ).toWideString();
		std::filesystem::path destination = String( dst ).toWideString();
#else
		std::filesystem::path source = src;
		std::filesystem::path destination = dst;
#endif

		if ( !std::filesystem::exists( source ) )
			return false;

		if ( std::filesystem::is_directory( source ) ) {
			std::filesystem::copy( source, destination,
								   std::filesystem::copy_options::recursive |
									   std::filesystem::copy_options::overwrite_existing );
		} else {
			std::filesystem::copy( source, destination,
								   std::filesystem::copy_options::overwrite_existing );
		}
		return true;
	} catch ( const std::filesystem::filesystem_error& ) {
		return false;
	} catch ( const std::exception& ) {
		return false;
	}
}

std::string FileSystem::fileExtension( const std::string& filepath, const bool& lowerExt ) {
	std::string filename( fileNameFromPath( filepath ) );

	size_t dotPos = filename.find_last_of( "." );
	std::string tstr( dotPos != std::string::npos ? filename.substr( dotPos + 1 ) : "" );

	if ( lowerExt )
		String::toLowerInPlace( tstr );

	return tstr;
}

std::pair<std::string, std::string> FileSystem::fileNameSplitExtension( const std::string& name ) {
	size_t dot = name.find_last_of( '.' );
	if ( dot == std::string::npos || dot == 0 )
		return { name, std::string() };
	return { name.substr( 0, dot ), name.substr( dot ) };
}

std::string FileSystem::fileRemoveExtension( const std::string& filepath ) {
	return filepath.substr( 0, filepath.find_last_of( "." ) );
}

std::string FileSystem::fileNameFromPath( const std::string& filepath ) {
	if ( !filepath.empty() ) {
		if ( filepath[filepath.size() - 1] == '/' || filepath[filepath.size() - 1] == '\\' ) {
			auto fp = filepath.substr( 0, filepath.size() - 1 );
			return fp.substr( fp.find_last_of( "/\\" ) + 1 );
		}
		return filepath.substr( filepath.find_last_of( "/\\" ) + 1 );
	}
	return "";
}

std::string FileSystem::fileRemoveFileName( const std::string& filepath ) {
	return filepath.substr( 0, filepath.find_last_of( "/\\" ) + 1 );
}

void FileSystem::filePathRemoveBasePath( const std::string& basePath, std::string& path ) {
	if ( String::startsWith( path, basePath ) && basePath.length() < path.size() ) {
		path = path.substr( basePath.length() );
	}
}

void FileSystem::filePathRemoveProcessPath( std::string& path ) {
	return filePathRemoveBasePath( Sys::getProcessPath(), path );
}

void FileSystem::filePathRemoveCurrentWorkingDirectory( std::string& path ) {
	return filePathRemoveBasePath( getCurrentWorkingDirectory(), path );
}

bool FileSystem::fileWrite( const std::string& filepath, const Uint8* data,
							const Uint32& dataSize ) {
	IOStreamFile fs( filepath, "wb" );

	if ( fs.isOpen() ) {
		if ( dataSize ) {
			fs.write( reinterpret_cast<const char*>( data ), dataSize );
		}

		return true;
	}

	return false;
}

bool FileSystem::fileWrite( const std::string& filepath, const std::vector<Uint8>& data ) {
	return fileWrite( filepath, reinterpret_cast<const Uint8*>( &data[0] ), (Uint32)data.size() );
}

bool FileSystem::fileWrite( const std::string& filepath, std::string_view data ) {
	return fileWrite( filepath, (const Uint8*)data.data(), (Uint32)data.size() );
}

static bool writeAtomic( const std::string& filepath, std::string_view data, bool sync,
						 bool ownerOnly ) {
	if ( filepath.empty() || filepath.find( '\0' ) != std::string::npos )
		return false;
	const auto temporary = filepath + "." + UUID().toString() + ".tmp";
#if EE_PLATFORM == EE_PLATFORM_WIN
	const auto path = String( temporary ).toWideString();
	int descriptor;
	if ( ownerOnly ) {
		const auto& sid = Sys::Windows::identity().sid;
		if ( sid.empty() )
			return false;
		const auto dacl = L"D:P(A;;FA;;;" + String( sid ).toWideString() + L')';
		PSECURITY_DESCRIPTOR security = nullptr;
		if ( !ConvertStringSecurityDescriptorToSecurityDescriptorW( dacl.c_str(), SDDL_REVISION_1,
																	&security, nullptr ) )
			return false;
		SECURITY_ATTRIBUTES attributes{ sizeof( SECURITY_ATTRIBUTES ), security, FALSE };
		const HANDLE file = CreateFileW( path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW,
										 FILE_ATTRIBUTE_NORMAL, nullptr );
		LocalFree( security );
		if ( file == INVALID_HANDLE_VALUE )
			return false;
		descriptor =
			_open_osfhandle( reinterpret_cast<intptr_t>( file ), _O_BINARY | _O_NOINHERIT );
		if ( descriptor < 0 ) {
			CloseHandle( file );
			FileSystem::fileRemove( temporary );
		}
	} else {
		descriptor =
			_wopen( path.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT,
					_S_IREAD | _S_IWRITE );
	}
#else
	int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_CLOEXEC
	flags |= O_CLOEXEC;
#endif
	const int descriptor = ::open( temporary.c_str(), flags, 0600 );
#endif
	if ( descriptor < 0 )
		return false;
#if EE_PLATFORM == EE_PLATFORM_WIN
	FILE* file = _fdopen( descriptor, "wb" );
#else
	FILE* file = fdopen( descriptor, "wb" );
#endif
	if ( !file ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		_close( descriptor );
#else
		::close( descriptor );
#endif
		FileSystem::fileRemove( temporary );
		return false;
	}
	bool written = data.empty() || std::fwrite( data.data(), 1, data.size(), file ) == data.size();
#if defined( EE_PLATFORM_POSIX )
	struct stat existing{};
	if ( !ownerOnly && ::stat( filepath.c_str(), &existing ) == 0 )
		written = fchmod( fileno( file ), existing.st_mode & 0777 ) == 0 && written;
#endif
	if ( sync ) {
		written = std::fflush( file ) == 0 && written;
#if EE_PLATFORM == EE_PLATFORM_WIN
		written = FlushFileBuffers(
					  reinterpret_cast<HANDLE>( _get_osfhandle( _fileno( file ) ) ) ) != 0 &&
				  written;
#elif defined( EE_PLATFORM_POSIX )
		written = fsync( fileno( file ) ) == 0 && written;
#endif
	}
	const bool closed = std::fclose( file ) == 0;
	if ( written && closed ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( MoveFileExW( String( temporary ).toWideString().c_str(),
						  String( filepath ).toWideString().c_str(), MOVEFILE_REPLACE_EXISTING ) )
			return true;
#else
		if ( FileSystem::fileMove( temporary, filepath ) )
			return true;
#endif
	}
	FileSystem::fileRemove( temporary );
	return false;
}

bool FileSystem::fileWriteAtomic( const std::string& filepath, std::string_view data, bool sync ) {
	return writeAtomic( filepath, data, sync, false );
}

bool FileSystem::fileWriteAtomicPrivate( const std::string& filepath, std::string_view data ) {
	return writeAtomic( filepath, data, true, true );
}

std::string FileSystem::createTempDirectory( std::string_view prefix ) {
	if ( prefix.find_first_of( "/\\" ) != std::string_view::npos ||
		 prefix.find( '\0' ) != std::string_view::npos )
		return {};
	auto base = Sys::getTempPath();
	if ( base.empty() )
		return {};
	dirAddSlashAtEnd( base );
	for ( unsigned attempt = 0; attempt < 8; ++attempt ) {
		const auto path = base + std::string( prefix ) + UUID().toString();
#if EE_PLATFORM == EE_PLATFORM_WIN
		PSECURITY_DESCRIPTOR descriptor = nullptr;
		if ( !ConvertStringSecurityDescriptorToSecurityDescriptorW(
				 L"D:P(A;OICI;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr ) )
			return {};
		SECURITY_ATTRIBUTES attributes{ sizeof( SECURITY_ATTRIBUTES ), descriptor, FALSE };
		const bool created =
			CreateDirectoryW( String( path ).toWideString().c_str(), &attributes ) != 0;
		LocalFree( descriptor );
		if ( created )
			return path;
#else
		if ( makeDir( path, false, 0700 ) )
			return path;
#endif
	}
	return {};
}

bool FileSystem::fileRemove( const std::string& filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return DeleteFileW( String( filepath ).toWideString().c_str() );
#else
	return 0 == remove( filepath.c_str() );
#endif
}

bool FileSystem::dirRemoveAll( const std::string& path ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::filesystem::path normalizedPath( String( path ).toWideString() );
#else
	std::filesystem::path normalizedPath( path );
#endif
	if ( normalizedPath.has_relative_path() && !normalizedPath.has_filename() )
		normalizedPath = normalizedPath.parent_path();
	std::error_code error;
	std::filesystem::remove_all( normalizedPath, error );
	return !error;
}

bool FileSystem::fileHide( const std::string& filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return SetFileAttributesW( (LPCWSTR)String( filepath ).toWideString().c_str(),
							   FILE_ATTRIBUTE_HIDDEN );
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	return 0 == chflags( filepath.c_str(), UF_HIDDEN );
#else
	return false;
#endif
}

Uint32 FileSystem::fileGetModificationDate( const std::string& filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string_view fp( filepath );
	if ( fp.size() > 3 && ( fp.back() == '/' || fp.back() == '\\' ) )
		fp.remove_suffix( 1 );
	struct __stat64 st;
	int res = _wstat64( String( fp ).toWideString().c_str(), &st );
#else
	struct stat st;
	int res = stat( filepath.c_str(), &st );
#endif

	if ( 0 == res )
		return (Uint32)st.st_mtime;

	return 0;
}

size_t FileSystem::fileCountLines( const std::string& path, bool* isBinary ) {
	if ( !fileExists( path ) )
		return 0;
	IOStreamFile fs( path );
	if ( !fs.isOpen() || fs.getSize() == 0 )
		return 0;
	size_t count = 1;
	char buffer[65536];
	ios_size read;
	if ( isBinary )
		*isBinary = false;
	while ( ( read = fs.read( buffer, sizeof( buffer ) ) ) > 0 ) {
		for ( ios_size i = 0; i < read; ++i ) {
			if ( buffer[i] == '\0' ) {
				if ( isBinary )
					*isBinary = true;
				return 0;
			}
			if ( buffer[i] == '\n' )
				count++;
		}
	}
	return count;
}

bool FileSystem::fileCanWrite( const std::string& filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	auto attrs = GetFileAttributesW( String::fromUtf8( filepath ).toWideString().c_str() );
	return attrs != INVALID_FILE_ATTRIBUTES && 0 == ( attrs & FILE_ATTRIBUTE_READONLY );
#else
	struct stat st;
	if ( stat( filepath.c_str(), &st ) == 0 ) {
		if ( 0 == geteuid() )
			return true;
		else if ( st.st_uid == geteuid() )
			return ( st.st_mode & S_IWUSR ) != 0;
		else if ( st.st_gid == getegid() )
			return ( st.st_mode & S_IWGRP ) != 0;
		else
			return ( st.st_mode & S_IWOTH ) != 0 || geteuid() == 0;
	}
	return false;
#endif
}

bool FileSystem::fileIsHidden( const std::string& filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	auto attrs = GetFileAttributesW( String::fromUtf8( filepath ).toWideString().c_str() );
	return attrs != INVALID_FILE_ATTRIBUTES && 0 != ( attrs & FILE_ATTRIBUTE_HIDDEN );
#else
	std::string filename( fileNameFromPath( filepath ) );
	return filename.empty() ? false : filename[0] == '.';
#endif
}

void FileSystem::dirAddSlashAtEnd( std::string& path ) {
	if ( path.size() && path[path.size() - 1] != '/' && path[path.size() - 1] != '\\' )
		path += getOSSlash();
}

void FileSystem::dirRemoveSlashAtEnd( std::string& dir ) {
	if ( dir.size() > 1 && ( dir[dir.size() - 1] == '/' || dir[dir.size() - 1] == '\\' ) ) {
		dir.erase( dir.size() - 1 );
	}
}

std::string FileSystem::removeLastFolderFromPath( std::string path ) {
	if ( path.size() > 1 && ( path[path.size() - 1] == '/' || path[path.size() - 1] == '\\' ) ) {
		path.resize( path.size() - 1 );
	}

	std::size_t pos = path.find_last_of( getOSSlash() );

	if ( std::string::npos != pos ) {
		std::string sstr;
		std::size_t pos2 = path.find_first_of( getOSSlash() );

		if ( pos2 != pos ) {
			sstr = path.substr( 0, pos ) + getOSSlash();
		} else {
			sstr = path.substr( 0, pos2 + 1 );
		}

		if ( sstr.size() ) {
			dirAddSlashAtEnd( sstr );

			return sstr;
		}
	}

	dirAddSlashAtEnd( path );

	return path;
}

bool FileSystem::isDirectory( const String& path ) {
	return isDirectory( path.toUtf8() );
}

bool FileSystem::isDirectory( const std::string& path ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	auto attrs = GetFileAttributesW( String::fromUtf8( path ).toWideString().c_str() );
	return attrs != INVALID_FILE_ATTRIBUTES && 0 != ( attrs & FILE_ATTRIBUTE_DIRECTORY );
#else
	struct stat st;
	return ( stat( path.c_str(), &st ) == 0 ) && S_ISDIR( st.st_mode );
#endif
}

static inline bool eepp_mkdir( const std::string& path, const Uint16& mode ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return 0 != CreateDirectoryW( String( path ).toWideString().c_str(), NULL );
#else
	int v;
	v = mkdir( path.c_str(), mode );
	return v == 0;
#endif
}

bool FileSystem::makeDir( const std::string& path, bool recursive, const Uint16& mode ) {
	if ( recursive && path.size() > 1 ) {
		size_t i = path.size() - 1;
		for ( ; i >= 0; --i ) {
			if ( path[i] == '/' || path[i] == '\\' ) {
				if ( FileSystem::isDirectory( path.substr( 0, i ) ) ) {
					break;
				}
			}
		}

		if ( i == 0 )
			return false;

		i++;
		for ( ; i < path.size(); ++i ) {
			if ( path[i] == '/' || path[i] == '\\' ) {
				if ( !eepp_mkdir( path.substr( 0, i ), mode ) )
					return false;
			}
		}

		if ( path[path.size() - 1] == '/' || path[path.size() - 1] == '\\' )
			return true;
	}

	return eepp_mkdir( path, mode );
}

#if EE_PLATFORM == EE_PLATFORM_WIN
// Resolves symbolic links and junctions of an existing path. Returns empty on failure.
static std::string resolveFinalPath( const std::string& path ) {
	if ( path.empty() || path.find( '\0' ) != std::string::npos )
		return {};
	const auto file = CreateFileW( String( path ).toWideString().c_str(), FILE_READ_ATTRIBUTES,
								   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
								   OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr );
	if ( file == INVALID_HANDLE_VALUE )
		return {};
	const ScopedOp closeFile( nullptr, [file] { CloseHandle( file ); } );
	wchar_t buffer[MAX_PATH + 4];
	const auto length =
		GetFinalPathNameByHandleW( file, buffer, std::size( buffer ), FILE_NAME_NORMALIZED );
	if ( !length )
		return {};
	std::wstring wide;
	const wchar_t* resolved = buffer;
	if ( length >= std::size( buffer ) ) {
		wide.resize( length );
		const auto actual =
			GetFinalPathNameByHandleW( file, wide.data(), length, FILE_NAME_NORMALIZED );
		if ( !actual || actual >= length )
			return {};
		resolved = wide.c_str();
	}
	const auto full = String( resolved ).toUtf8();
	if ( String::startsWith( full, "\\\\?\\UNC\\" ) )
		return "\\\\" + full.substr( 8 );
	return String::startsWith( full, "\\\\?\\" ) ? full.substr( 4 ) : full;
}
#endif

std::string FileSystem::getCanonicalPath( const std::string& path ) {
	if ( path.empty() || path.find( '\0' ) != std::string::npos )
		return {};
#if EE_PLATFORM == EE_PLATFORM_WIN
	return resolveFinalPath( path );
#elif defined( EE_PLATFORM_POSIX )
	char dir[PATH_MAX];
	if ( realpath( path.c_str(), dir ) )
		return dir;
#endif
	return {};
}

std::string FileSystem::getRealPath( const std::string& path, bool resolveSymlinks ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( resolveSymlinks ) {
		auto canonical = getCanonicalPath( path );
		if ( !canonical.empty() )
			return canonical;
	}
	wchar_t dir[_MAX_PATH + 1];
	if ( GetFullPathNameW( String::fromUtf8( path ).toWideString().c_str(), _MAX_PATH, &dir[0],
						   nullptr ) )
		return String( dir ).toUtf8();
	return path;
#elif defined( EE_PLATFORM_POSIX )
	// realpath always resolves symbolic links.
	(void)resolveSymlinks;
	auto canonical = getCanonicalPath( path );
	return canonical.empty() ? path : std::move( canonical );
#else
#warning FileSystem::getRealPath() not implemented on this platform.
	return {};
#endif
}

std::vector<String> FileSystem::filesGetInPath( const String& path, const bool& sortByName,
												const bool& foldersFirst, const bool& ignoreHidden,
												const std::function<bool()> shouldAbort ) {
	std::vector<String> files;

#if EE_PLATFORM == EE_PLATFORM_WIN
	String widePath( path );

	if ( widePath[widePath.size() - 1] == '/' || widePath[widePath.size() - 1] == '\\' ) {
		widePath += "*";
	} else {
		widePath += "\\*";
	}

	WIN32_FIND_DATAW findFileData;
	HANDLE hFind = FindFirstFileW( widePath.toWideString().c_str(), &findFileData );

	if ( hFind != INVALID_HANDLE_VALUE ) {
		String tmpstr( findFileData.cFileName );

		if ( tmpstr != "." && tmpstr != ".." )
			files.push_back( tmpstr );

		while ( FindNextFileW( hFind, &findFileData ) && ( !shouldAbort || !shouldAbort() ) ) {
			tmpstr = String( findFileData.cFileName );

			if ( tmpstr != "." && tmpstr != ".." )
				files.push_back( tmpstr );
		}

		FindClose( hFind );
	}
#else
	DIR* dp;
	struct dirent* dirp;

	if ( ( dp = opendir( path.toUtf8().c_str() ) ) == NULL )
		return files;

	while ( ( dirp = readdir( dp ) ) != NULL && ( !shouldAbort || !shouldAbort() ) ) {
#if EE_PLATFORM != EE_PLATFORM_HAIKU
		if ( strncmp( dirp->d_name, "..", sizeof( dirp->d_name ) ) != 0 &&
			 strncmp( dirp->d_name, ".", sizeof( dirp->d_name ) ) != 0 ) {
#else
		if ( strcmp( dirp->d_name, ".." ) != 0 && strcmp( dirp->d_name, "." ) != 0 ) {
#endif
			files.push_back(
				String::fromUtf8( std::string_view{ dirp->d_name, strlen( dirp->d_name ) } ) );
		}
	}

	closedir( dp );
#endif

	if ( sortByName ) {
		std::sort( files.begin(), files.end() );
	}

	if ( foldersFirst ) {
		String fpath( path );
		if ( fpath[fpath.size() - 1] != '/' && fpath[fpath.size() - 1] != '\\' )
			fpath += getOSSlash();
		std::stable_partition( files.begin(), files.end(), [&fpath]( const String& file ) {
			return FileSystem::isDirectory( fpath + file );
		} );
	}

	if ( ignoreHidden ) {
		String fpath( path );
		if ( fpath[fpath.size() - 1] != '/' && fpath[fpath.size() - 1] != '\\' )
			fpath += getOSSlash();
		files.erase( std::remove_if( files.begin(), files.end(),
									 [&fpath]( const String& file ) {
										 return FileSystem::fileIsHidden( fpath + file );
									 } ),
					 files.end() );
	}

	return files;
}

std::vector<FileInfo> FileSystem::filesInfoGetInPath( std::string path, bool linkInfo,
													  const bool& sortByName,
													  const bool& foldersFirst,
													  const bool& ignoreHidden,
													  const std::function<bool()> shouldAbort ) {
	dirAddSlashAtEnd( path );
	std::vector<FileInfo> fileInfo;
	auto files = filesGetInPath( path, sortByName, foldersFirst, ignoreHidden, shouldAbort );
	fileInfo.reserve( files.size() );
	for ( const auto& file : files )
		fileInfo.emplace_back( FileInfo( path + file, linkInfo ) );
	return fileInfo;
}

std::vector<std::string> FileSystem::filesGetInPath( const std::string& path,
													 const bool& sortByName,
													 const bool& foldersFirst,
													 const bool& ignoreHidden,
													 const std::function<bool()> shouldAbort ) {
	std::vector<std::string> files;

#if EE_PLATFORM == EE_PLATFORM_WIN
	String widePath( path );

	if ( widePath[widePath.size() - 1] == '/' || widePath[widePath.size() - 1] == '\\' ) {
		widePath += "*";
	} else {
		widePath += "\\*";
	}

	WIN32_FIND_DATAW findFileData;
	HANDLE hFind = FindFirstFileW( widePath.toWideString().c_str(), &findFileData );

	if ( hFind != INVALID_HANDLE_VALUE ) {
		String tmpstr( findFileData.cFileName );

		if ( tmpstr != "." && tmpstr != ".." )
			files.push_back( tmpstr.toUtf8() );

		while ( FindNextFileW( hFind, &findFileData ) && ( !shouldAbort || !shouldAbort() ) ) {
			tmpstr = String( findFileData.cFileName );

			if ( tmpstr != "." && tmpstr != ".." )
				files.push_back( String( findFileData.cFileName ).toUtf8() );
		}

		FindClose( hFind );
	}
#else
	DIR* dp;
	struct dirent* dirp;

	if ( ( dp = opendir( path.c_str() ) ) == NULL )
		return files;

	while ( ( dirp = readdir( dp ) ) != NULL && ( !shouldAbort || !shouldAbort() ) ) {
#if EE_PLATFORM != EE_PLATFORM_HAIKU
		if ( strncmp( dirp->d_name, "..", sizeof( dirp->d_name ) ) != 0 &&
			 strncmp( dirp->d_name, ".", sizeof( dirp->d_name ) ) != 0 )
#else
		if ( strcmp( dirp->d_name, ".." ) != 0 && strcmp( dirp->d_name, "." ) != 0 )
#endif
			files.push_back( std::string( dirp->d_name ) );
	}

	closedir( dp );
#endif

	if ( sortByName ) {
		std::sort( files.begin(), files.end() );
	}

	if ( foldersFirst ) {
		std::string fpath( path );
		dirAddSlashAtEnd( fpath );
		std::stable_partition( files.begin(), files.end(), [&fpath]( const std::string& file ) {
			return FileSystem::isDirectory( fpath + file );
		} );
	}

	if ( ignoreHidden ) {
		std::string fpath( path );
		dirAddSlashAtEnd( fpath );
		files.erase( std::remove_if( files.begin(), files.end(),
									 [&fpath]( const std::string& file ) {
										 return FileSystem::fileIsHidden( fpath + file );
									 } ),
					 files.end() );
	}

	return files;
}

Uint64 FileSystem::fileSize( const std::string& Filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string_view fp( Filepath );
	if ( fp.size() > 3 && ( fp.back() == '/' || fp.back() == '\\' ) )
		fp.remove_suffix( 1 );
	struct __stat64 st;
	int res = _wstat64( String( fp ).toWideString().c_str(), &st );
#else
	struct stat st;
	int res = stat( Filepath.c_str(), &st );
#endif

	if ( 0 == res )
		return st.st_size;

	return 0;
}

bool FileSystem::fileExists( const std::string& Filepath ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string_view fp( Filepath );
	if ( fp.size() > 3 && ( fp.back() == '/' || fp.back() == '\\' ) )
		fp.remove_suffix( 1 );
	struct __stat64 st;
	return ( _wstat64( String( fp ).toWideString().c_str(), &st ) == 0 );
#else
	struct stat st;
	return ( stat( Filepath.c_str(), &st ) == 0 );
#endif
}

std::string FileSystem::sizeToString( const Int64& Size, bool fixedDecimals ) {
	double mem = static_cast<double>( Size );
	std::string size;
	Uint8 c = 0;

	while ( mem > 1024 ) {
		c++;
		mem = mem / 1024;
	}

	switch ( c ) {
		case 0:
			size = "B";
			break;
		case 1:
			size = "KiB";
			break;
		case 2:
			size = "MiB";
			break;
		case 3:
			size = "GiB";
			break;
		case 4:
			size = "TiB";
			break;
		default:
			size = "WTF";
	}

	if ( mem == (Int64)mem && ( c == 0 || !fixedDecimals ) )
		return String::format( "%lld %s", (Int64)mem, size.c_str() );
	return String::format( "%4.2f %s", mem, size.c_str() );
}

bool FileSystem::changeWorkingDirectory( const std::string& path ) {
	int res;
#if EE_PLATFORM == EE_PLATFORM_WIN
	res = SetCurrentDirectoryW( String::fromUtf8( path ).toWideString().c_str() ) ? 0 : -1;
#else
	res = chdir( path.c_str() );
#endif
	return -1 != res;
}

std::string FileSystem::getCurrentWorkingDirectory() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	DWORD size = GetCurrentDirectoryW( 0, nullptr );
	if ( size == 0 )
		return {};
	std::wstring dir( size, 0 );
	DWORD length = GetCurrentDirectoryW( size, &dir[0] );
	if ( length == 0 || length >= size )
		return {};
	dir.resize( length );
	return String( dir ).toUtf8();
#else
	char dir[PATH_MAX + 1];
	return getcwd( dir, PATH_MAX + 1 ) != nullptr ? std::string( dir ) : std::string();
#endif
}

Int64 FileSystem::getDiskFreeSpace( const std::string& path ) {
#if defined( EE_PLATFORM_POSIX )
	struct statvfs data;
	statvfs( path.c_str(), &data );
#if EE_PLATFORM != EE_PLATFORM_MACOS
	return (Int64)data.f_bsize * (Int64)data.f_bfree;
#else
	return (Int64)data.f_frsize * (Int64)data.f_bfree;
#endif
#elif EE_PLATFORM == EE_PLATFORM_WIN
	Int64 AvailableBytes;
	Int64 TotalBytes;
	Int64 FreeBytes;
#ifdef UNICODE
	GetDiskFreeSpaceEx( String::fromUtf8( path ).toWideString().c_str(),
						(PULARGE_INTEGER)&AvailableBytes,
#else
	GetDiskFreeSpaceEx( path.c_str(), (PULARGE_INTEGER)&AvailableBytes,
#endif
						(PULARGE_INTEGER)&TotalBytes, (PULARGE_INTEGER)&FreeBytes );

	return FreeBytes;
#else
	return -1;
#endif
}

std::string FileSystem::fileGetNumberedFileNameFromPath( std::string directoryPath,
														 const std::string& fileName,
														 const std::string& separator,
														 const std::string& fileExtension ) {
	Uint32 fileNum = 1;
	std::string fileNumName;

	if ( FileSystem::isDirectory( directoryPath ) ) {
		dirAddSlashAtEnd( directoryPath );

		while ( fileNum < 10000 ) {
			fileNumName = String::format(
				std::string( "%s" + separator + "%d%s" ).c_str(), fileName.c_str(), fileNum,
				fileExtension.empty() ? "" : std::string( "." + fileExtension ).c_str() );

			if ( !FileSystem::fileExists( directoryPath + fileNumName ) )
				return fileNumName;

			fileNum++;
		}
	}

	return "";
}

bool FileSystem::isAbsoluteLocalPath( std::string_view path ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return path.size() >= 3 &&
		   ( ( path[0] >= 'A' && path[0] <= 'Z' ) || ( path[0] >= 'a' && path[0] <= 'z' ) ) &&
		   path[1] == ':' && ( path[2] == '/' || path[2] == '\\' );
#else
	return !path.empty() && path.front() == '/';
#endif
}

bool FileSystem::isRelativePath( const std::string& path ) {
	if ( !path.empty() ) {
		if ( path[0] == '/' )
			return false;
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( path.size() >= 2 && path[0] == '\\' && path[1] == '\\' )
			return false;
		if ( path.size() >= 2 && String::isLetter( path[0] ) && path[1] == ':' )
			return false;
#endif
	}
	return true;
}

FILE* FileSystem::fopenUtf8( const char* path, const char* mode ) {
#if defined( _WIN32 )
	return _wfopen( String( path ).toWideString().c_str(), String( mode ).toWideString().c_str() );
#else
	return std::fopen( path, mode );
#endif
}

FILE* FileSystem::fopenUtf8( const std::string& path, const std::string& mode ) {
	return fopenUtf8( path.c_str(), mode.c_str() );
}

bool FileSystem::fileMove( const std::string& fpath, const std::string& newFilePath ) {
	try {
#if EE_PLATFORM == EE_PLATFORM_WIN
		std::filesystem::rename( String( fpath ).toWideString(),
								 String( newFilePath ).toWideString() );
#else
		std::filesystem::rename( fpath, newFilePath );
#endif
	} catch ( const std::filesystem::filesystem_error& ) {
		return false;
	}

	return true;
}

std::string FileSystem::expandTilde( const std::string& path ) {
	if ( path.empty() || path.front() != '~' )
		return path;

	static const std::string home = []() -> std::string {
		const char* h = std::getenv( "HOME" );
		if ( h && h[0] != '\0' ) {
			return h;
		}

#if EE_PLATFORM == EE_PLATFORM_WIN
		h = std::getenv( "USERPROFILE" );
		if ( h && h[0] != '\0' ) {
			return h;
		}
#endif
		return {};
	}();

	if ( home.empty() )
		return path;

	// "~" alone
	if ( path.size() == 1 )
		return home;

	// "~/..." or "~\..." (both separators accepted everywhere)
	const char next = path[1];
	if ( next == '/' || next == '\\' )
		return home + path.substr( 1 );

	return path;
}

}} // namespace EE::System
