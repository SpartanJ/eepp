#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <ctype.h>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/system/sys.hpp>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>

#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
#define EE_USE_POSIX_SPAWN
#elif defined( __GLIBC__ ) && ( __GLIBC__ > 2 || ( __GLIBC__ == 2 && __GLIBC_MINOR__ >= 29 ) )
#define EE_USE_POSIX_SPAWN
#endif

// This taints the System module!
#if EE_PLATFORM == EE_PLATFORM_ANDROID
#include <android/configuration.h>
#include <eepp/window/engine.hpp>
#include <jni.h>
#endif

#ifdef EE_PLATFORM_POSIX
#include <dirent.h>
#include <dlfcn.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_MACOS
#include <CoreFoundation/CoreFoundation.h>
#include <libproc.h>
#include <unistd.h>
#elif EE_PLATFORM == EE_PLATFORM_IOS
#include <CoreFoundation/CoreFoundation.h>
#elif EE_PLATFORM == EE_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <stdlib.h>
#include <windows.h>
#include <winreg.h>
#undef GetDiskFreeSpace
#undef GetTempPath

// clang-format off
#include <winternl.h>
// ntsecapi.h (RtlGenRandom) redeclares winternl.h's UNICODE_STRING under MSVC: use bcrypt.
#include <bcrypt.h>
#include <psapi.h>
#include <sddl.h>
#include <tlhelp32.h>
// clang-format on

// Dynamically load PSAPI functions for Windows
typedef BOOL( WINAPI* EnumProcesses_t )( DWORD*, DWORD, DWORD* );
typedef BOOL( WINAPI* EnumProcessModules_t )( HANDLE, HMODULE*, DWORD, LPDWORD );
typedef DWORD( WINAPI* GetModuleBaseName_t )( HANDLE, HMODULE, LPSTR, DWORD );

#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID
#include <libgen.h>
#include <mntent.h>
#include <sys/syscall.h>
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
#include <Directory.h>
#include <OS.h>
#include <Path.h>
#include <Volume.h>
#include <VolumeRoster.h>
#include <fs_info.h>
#include <kernel/OS.h>
#include <kernel/image.h>
#include <sys/statvfs.h>
#elif EE_PLATFORM == EE_PLATFORM_SOLARIS
#include <stdlib.h>
#elif EE_PLATFORM == EE_PLATFORM_BSD
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_MACOS
#include <libproc.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
#include <mach-o/dyld.h>
#endif

#ifdef EE_USE_POSIX_SPAWN
#include <spawn.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_IOS
#include <sys/mount.h>
#include <sys/sysctl.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN
#include <direct.h>
#include <sys/utime.h>
#include <tchar.h>
#else
#include <sys/time.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
#include <eepp/network/uri.hpp>
#include <emscripten.h>
using namespace EE::Network;
#endif

#if EE_PLATFORM == EE_PLATFORM_IOS
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#if EE_PLATFORM != EE_PLATFORM_WIN
char** _getEnviron() {
	char** env;
#if defined( WIN ) && ( _MSC_VER >= 1900 )
	env = *__p__environ();
#else
	extern char** environ;
	env = environ;
#endif
	return env;
}

std::unordered_map<std::string, std::string> _getEnvironmentVariables() {
	std::unordered_map<std::string, std::string> ret;
	char** env = _getEnviron();

	for ( ; *env; ++env ) {
		std::string env_var_str( *env );
		size_t pos = env_var_str.find( '=' );
		if ( pos != std::string::npos ) {
			std::string key = env_var_str.substr( 0, pos );
			std::string value = env_var_str.substr( pos + 1 );
			ret.emplace( key, value );
		}
	}

	return ret;
}
#endif

namespace EE { namespace System {

#if EE_PLATFORM == EE_PLATFORM_WIN

typedef void( WINAPI* PGNSI )( LPSYSTEM_INFO );
typedef void( WINAPI* RtlGetVersion_FUNC )( OSVERSIONINFOEXW* );

BOOL GetWindowsVersion( OSVERSIONINFOEX* os ) {
	HMODULE hMod;
	RtlGetVersion_FUNC func;
#ifdef UNICODE
	OSVERSIONINFOEXW* osw = os;
#else
	OSVERSIONINFOEXW o;
	OSVERSIONINFOEXW* osw = &o;
#endif

	hMod = LoadLibrary( TEXT( "ntdll.dll" ) );
	if ( hMod ) {
		func = (RtlGetVersion_FUNC)GetProcAddress( hMod, "RtlGetVersion" );

		if ( func == NULL ) {
			FreeLibrary( hMod );
			return FALSE;
		}

		ZeroMemory( osw, sizeof( *osw ) );
		osw->dwOSVersionInfoSize = sizeof( *osw );
		func( osw );

#ifndef UNICODE
		os->dwBuildNumber = osw->dwBuildNumber;
		os->dwMajorVersion = osw->dwMajorVersion;
		os->dwMinorVersion = osw->dwMinorVersion;
		os->dwOSVersionInfoSize = sizeof( *os );
		os->dwPlatformId = osw->dwPlatformId;
		WCHAR* src = osw->szCSDVersion;
		unsigned char* dtc = (unsigned char*)os->szCSDVersion;
		while ( *src )
			*dtc++ = (unsigned char)*src++;
		*dtc = '\0';
		os->wProductType = osw->wProductType;
		os->wReserved = osw->wReserved;
		os->wServicePackMajor = osw->wServicePackMajor;
		os->wServicePackMinor = osw->wServicePackMinor;
		os->wSuiteMask = osw->wSuiteMask;
#endif

	} else {
		return FALSE;
	}

	FreeLibrary( hMod );

	return TRUE;
}

static std::string GetWindowsArch() {
	std::string arch = "Unknown";
	OSVERSIONINFOEX osvi;
	SYSTEM_INFO si;
	PGNSI pGNSI;
	BOOL bOsVersionInfoEx = TRUE;

	ZeroMemory( &si, sizeof( SYSTEM_INFO ) );
	ZeroMemory( &osvi, sizeof( OSVERSIONINFOEX ) );

	osvi.dwOSVersionInfoSize = sizeof( OSVERSIONINFOEX );

	if ( !GetWindowsVersion( &osvi ) ) {
		bOsVersionInfoEx = GetVersionEx( (OSVERSIONINFO*)&osvi );
	}

	if ( bOsVersionInfoEx == FALSE )
		return arch;

	// Call GetNativeSystemInfo if supported or GetSystemInfo otherwise.
	pGNSI =
		(PGNSI)GetProcAddress( GetModuleHandle( TEXT( "kernel32.dll" ) ), "GetNativeSystemInfo" );

	if ( NULL != pGNSI ) {
		pGNSI( &si );
	} else {
		GetSystemInfo( &si );
	}

	if ( si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ||
		 si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_IA64 ) {
		arch = "x86_64";
	} else if ( si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_INTEL ) {
		arch = "x86";
	} else if ( si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ) {
		arch = "arm64";
	} else if ( si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM ) {
		arch = "arm";
	}

	return arch;
}

static std::string GetWindowsVersion() {
	std::string os;
	OSVERSIONINFOEX osvi;
	PGNSI pGNSI;
	BOOL bOsVersionInfoEx;

	ZeroMemory( &osvi, sizeof( OSVERSIONINFOEX ) );

	osvi.dwOSVersionInfoSize = sizeof( OSVERSIONINFOEX );

	bOsVersionInfoEx = GetWindowsVersion( &osvi );
	if ( !bOsVersionInfoEx ) {
		bOsVersionInfoEx = GetVersionEx( (OSVERSIONINFO*)&osvi );
	}

	if ( bOsVersionInfoEx == FALSE )
		return os;

	os = "Microsoft ";

	if ( VER_PLATFORM_WIN32_NT == osvi.dwPlatformId && osvi.dwMajorVersion > 4 ) {
		if ( osvi.dwMajorVersion == 10 ) {
			if ( osvi.dwMinorVersion == 0 ) {
				if ( osvi.wProductType == VER_NT_WORKSTATION ) {
					if ( osvi.dwBuildNumber >= 22000 ) {
						os += "Windows 11";
					} else {
						os += "Windows 10";
					}
				} else {
					os += "Windows Server 2016";
				}
			}
		}

		if ( osvi.dwMajorVersion == 6 ) {
			if ( osvi.dwMinorVersion == 0 ) {
				if ( osvi.wProductType == VER_NT_WORKSTATION ) {
					os += "Windows Vista";
				} else {
					os += "Windows Server 2008";
				}
			}

			if ( osvi.dwMinorVersion == 1 ) {
				if ( osvi.wProductType == VER_NT_WORKSTATION ) {
					os += "Windows 7";
				} else {
					os += "Windows Server 2008 R2";
				}
			}

			if ( osvi.dwMinorVersion == 2 ) {
				if ( osvi.wProductType == VER_NT_WORKSTATION ) {
					os += "Windows 8";
				} else {
					os += "Windows Server 2012";
				}
			}

			if ( osvi.dwMinorVersion == 3 ) {
				if ( osvi.wProductType == VER_NT_WORKSTATION ) {
					os += "Windows 8.1";
				} else {
					os += "Windows Server 2012 R2";
				}
			}
		}

		if ( osvi.dwMajorVersion == 5 && osvi.dwMinorVersion == 2 ) {
			// Call GetNativeSystemInfo if supported or GetSystemInfo otherwise.
			pGNSI = (PGNSI)GetProcAddress( GetModuleHandle( TEXT( "kernel32.dll" ) ),
										   "GetNativeSystemInfo" );

			SYSTEM_INFO si;
			ZeroMemory( &si, sizeof( SYSTEM_INFO ) );

			if ( NULL != pGNSI ) {
				pGNSI( &si );
			} else {
				GetSystemInfo( &si );
			}

			if ( GetSystemMetrics( SM_SERVERR2 ) ) {
				os += "Windows Server 2003 R2, ";
			} else if ( osvi.wSuiteMask & VER_SUITE_STORAGE_SERVER ) {
				os += "Windows Storage Server 2003";
			} else if ( osvi.wSuiteMask & 0x00008000 ) { // VER_SUITE_WH_SERVER
				os += "Windows Home Server";
			} else if ( osvi.wProductType == VER_NT_WORKSTATION &&
						si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ) {
				os += "Windows XP Professional x64 Edition";
			} else {
				os += "Windows Server 2003, ";
			}
		}

		if ( osvi.dwMajorVersion == 5 && osvi.dwMinorVersion == 1 ) {
			os += "Windows XP";
		}

		if ( osvi.dwMajorVersion == 5 && osvi.dwMinorVersion == 0 ) {
			os += "Windows 2000";
		}

// Include service pack (if any) and build number.
#if defined( EE_COMPILER_MSVC ) && defined( UNICODE )
		std::string CSDVer( EE::String( osvi.szCSDVersion ).toUtf8() );
#else
		std::string CSDVer( osvi.szCSDVersion );
#endif

		if ( CSDVer.size() ) {
			os += " " + CSDVer;
		}
	} else if ( VER_PLATFORM_WIN32_WINDOWS == osvi.dwPlatformId ) {
		if ( osvi.dwMajorVersion == 4 && osvi.dwMinorVersion == 0 ) {
			if ( osvi.szCSDVersion[1] == 'C' || osvi.szCSDVersion[1] == 'B' ) {
				os += "Windows 95 OSR2";
			} else {
				os += "Windows 95";
			}
		} else if ( osvi.dwMajorVersion == 4 && osvi.dwMinorVersion == 10 ) {
			if ( osvi.szCSDVersion[1] == 'A' ) {
				os += "Windows 98 SE";
			} else {
				os += "Windows 98";
			}
		} else if ( osvi.dwMajorVersion == 4 && osvi.dwMinorVersion == 90 ) {
			os += "Windows ME";
		} else if ( osvi.dwMajorVersion == 4 ) {
			os += "Windows unknown 95 family";
		} else {
			os += "Windows";
		}
	} else {
		os += "Windows";
	}

	return os;
}

#define TIME_WRAP_VALUE ( ~(DWORD)0 )
/* The first high-resolution ticks value of the application */
static LARGE_INTEGER hires_start_ticks;
/* The number of ticks per second of the high-resolution performance counter */
static LARGE_INTEGER hires_ticks_per_second;

#endif

#ifdef EE_PLATFORM_POSIX

#ifdef EE_HAVE_CLOCK_GETTIME
static struct timespec start;
#else
static struct timeval start;
#endif

#endif

std::string Sys::getOSName( bool showReleaseName ) {
#if defined( EE_PLATFORM_POSIX )
	struct utsname os;

	if ( -1 != uname( &os ) ) {
		return std::string( os.sysname ) +
			   ( showReleaseName ? " " + std::string( os.release ) : "" );
	}

	return "Unknown";
#elif EE_PLATFORM == EE_PLATFORM_WIN
	return showReleaseName ? GetWindowsVersion() : "Windows";
#else
	return "Unknown";
#endif
}

std::string Sys::getOSArchitecture() {
#if defined( EE_PLATFORM_POSIX )
	struct utsname os;

	if ( -1 != uname( &os ) ) {
		return std::string( os.machine );
	}

	return "Unknown";
#elif EE_PLATFORM == EE_PLATFORM_WIN
	return GetWindowsArch();
#else
	return "Unknown";
#endif
}

Sys::PlatformType Sys::getPlatformType() {
#if EE_PLATFORM == EE_PLATFORM_LINUX
	return Sys::PlatformType::Linux;
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	return Sys::PlatformType::Android;
#elif EE_PLATFORM == EE_PLATFORM_BSD
#if defined( __FreeBSD__ )
	return Sys::PlatformType::FreeBSD;
#elif defined( __OpenBSD__ )
	return Sys::PlatformType::OpenBSD;
#elif defined( __NetBSD__ )
	return Sys::PlatformType::NetBSD;
#elif defined( __DragonFly__ )
	return Sys::PlatformType::DragonFlyBSD;
#else
	return Sys::PlatformType::BSD;
#endif
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	return Sys::PlatformType::Emscripten;
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	return Sys::PlatformType::Haiku;
#elif EE_PLATFORM == EE_PLATFORM_IOS
	return Sys::PlatformType::iOS;
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	return Sys::PlatformType::macOS;
#elif EE_PLATFORM == EE_PLATFORM_SOLARIS
	return Sys::PlatformType::Solaris;
#elif EE_PLATFORM_WIN
	return Sys::PlatformType::Windows;
#else
	return Sys::PlatformType::Unknown;
#endif
}

std::string Sys::getPlatform() {
#if EE_PLATFORM == EE_PLATFORM_LINUX
	return "Linux";
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	return "Android";
#elif EE_PLATFORM == EE_PLATFORM_BSD
#if defined( __FreeBSD__ )
	return "FreeBSD";
#elif defined( __OpenBSD__ )
	return "OpenBSD";
#elif defined( __NetBSD__ )
	return "NetBSD";
#elif defined( __DragonFly__ )
	return "DragonFlyBSD";
#else
	return "BSD";
#endif
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	return "Emscripten";
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	return "Haiku";
#elif EE_PLATFORM == EE_PLATFORM_IOS
	return "iOS";
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	return "macOS";
#elif EE_PLATFORM == EE_PLATFORM_SOLARIS
	return "Solaris";
#elif EE_PLATFORM_WIN
	return "Windows";
#else
	return "Unknown";
#endif
}

static void eeStartTicks() {
	static bool TickStarted = false;

	if ( !TickStarted ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		QueryPerformanceFrequency( &hires_ticks_per_second );
		QueryPerformanceCounter( &hires_start_ticks );
#else
#ifdef EE_HAVE_CLOCK_GETTIME
		clock_gettime( CLOCK_MONOTONIC, &start );
#else
		gettimeofday( &start, NULL );
#endif
#endif

		TickStarted = true;
	}
}

Uint64 Sys::getTicks() {
	eeStartTicks();

#if EE_PLATFORM == EE_PLATFORM_WIN
	LARGE_INTEGER hires_now;

	QueryPerformanceCounter( &hires_now );

	hires_now.QuadPart -= hires_start_ticks.QuadPart;
	hires_now.QuadPart *= 1000;
	hires_now.QuadPart /= hires_ticks_per_second.QuadPart;

	return (Uint64)hires_now.QuadPart;
#elif defined( EE_PLATFORM_POSIX )
#ifdef EE_HAVE_CLOCK_GETTIME
	Uint64 ticks;
	struct timespec now;
	clock_gettime( CLOCK_MONOTONIC, &now );
	ticks = ( now.tv_sec - start.tv_sec ) * 1000 + ( now.tv_nsec - start.tv_nsec ) / 1000000;
	return ( ticks );
#else
	Uint64 ticks;
	struct timeval now;
	gettimeofday( &now, NULL );
	ticks = ( now.tv_sec - start.tv_sec ) * 1000 + ( now.tv_usec - start.tv_usec ) / 1000;
	return ( ticks );
#endif
#else
#warning Sys::getTicks() not implemented in this platform.
#endif
}

void Sys::sleep( const Time& time ) {
	if ( time <= Time::Zero )
		return;
#if EE_PLATFORM == EE_PLATFORM_WIN
	HANDLE timer;
	LARGE_INTEGER ft;

	ft.QuadPart = -( 10 * time.asMicroseconds() ); // Convert to 100 nanosecond interval, negative
												   // value indicates relative time

	timer = CreateWaitableTimer( NULL, TRUE, NULL );
	SetWaitableTimer( timer, &ft, 0, NULL, NULL, 0 );
	WaitForSingleObject( timer, INFINITE );
	CloseHandle( timer );
#elif defined( EE_PLATFORM_POSIX )
	Uint64 usecs = time.asMicroseconds();

	// Construct the time to wait
	timespec ti;
	ti.tv_nsec = ( usecs % 1000000 ) * 1000;
	ti.tv_sec = usecs / 1000000;

	// Wait...
	// If nanosleep returns -1, we check errno. If it is EINTR
	// nanosleep was interrupted and has set ti to the remaining
	// duration. We continue sleeping until the complete duration
	// has passed. We stop sleeping if it was due to an error.
	while ( ( nanosleep( &ti, &ti ) == -1 ) && ( errno == EINTR ) ) {
	}
#else
#warning Sys::sleep() not implemented in this platform.
#endif
}

#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
/** @return The main bundle's directory with a trailing slash, or "./" if it is unknown. */
static std::string sGetBundlePath() {
	char exe_file[PATH_MAX + 1];
	CFBundleRef mainBundle = CFBundleGetMainBundle();
	if ( mainBundle ) {
		CFURLRef mainURL = CFBundleCopyBundleURL( mainBundle );

		if ( mainURL ) {
			int ok = CFURLGetFileSystemRepresentation( mainURL, ( Boolean ) true, (UInt8*)exe_file,
													   PATH_MAX );
			CFRelease( mainURL );

			if ( ok ) {
				return std::string( exe_file ) + "/";
			}
		}
	}

	return "./";
}
#endif

static std::string sGetProcessPath() {
#if EE_PLATFORM == EE_PLATFORM_MACOS
	char pathbuf[PROC_PIDPATHINFO_MAXSIZE];
	pid_t pid = getpid();
	int ret = proc_pidpath( pid, pathbuf, sizeof( pathbuf ) );
	if ( ret >= 0 )
		return FileSystem::fileRemoveFileName( std::string( pathbuf ) );

	return sGetBundlePath();
#elif EE_PLATFORM == EE_PLATFORM_IOS
	// libproc is not public on iOS. The app bundle holds the executable and its resources.
	return sGetBundlePath();
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	// The virtual file system has no executable. Preloaded assets live under its working
	// directory.
	return "./";
#elif EE_PLATFORM == EE_PLATFORM_LINUX
	char exe_file[PATH_MAX + 1];
	int size;
	size = readlink( "/proc/self/exe", exe_file, PATH_MAX );
	if ( size < 0 ) {
		return "./";
	} else {
		exe_file[size] = '\0';
		return std::string( dirname( exe_file ) ) + "/";
	}
#elif EE_PLATFORM == EE_PLATFORM_WIN
	return FileSystem::fileRemoveFileName( Sys::getProcessFilePath() );
#elif EE_PLATFORM == EE_PLATFORM_BSD
	int mib[4];
	mib[0] = CTL_KERN;
	mib[1] = KERN_PROC;
	mib[2] = KERN_PROC_PATHNAME;
	mib[3] = -1;
	char buf[1024];
	size_t cb = sizeof( buf );
	sysctl( mib, 4, buf, &cb, NULL, 0 );

	return FileSystem::fileRemoveFileName( std::string( buf ) );
#elif EE_PLATFORM == EE_PLATFORM_SOLARIS
	return fileRemoveFileName( std::string( getexecname() ) );
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	image_info info;
	int32 cookie = 0;

	while ( B_OK == get_next_image_info( 0, &cookie, &info ) ) {
		if ( info.type == B_APP_IMAGE )
			break;
	}

	return FileSystem::fileRemoveFileName( std::string( info.name ) );
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	return Window::Engine::instance()->getPlatformHelper()->getExternalStoragePath() + "/";
#else
#warning Sys::getProcessPath() not implemented on this platform. ( will return "./" )
	return "./";
#endif
}

std::string Sys::getProcessPath() {
	static std::string path = sGetProcessPath();
	return path;
}

std::string Sys::getResourcePath( [[maybe_unused]] std::string_view appName ) {
	std::string path = getProcessPath();
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	// UIApplication can change cwd to this base; previously resolved paths must stay valid.
	path = FileSystem::getRealPath( path );
	FileSystem::dirAddSlashAtEnd( path );
	if ( !appName.empty() ) {
		std::string appPath = path;
		appPath.append( appName );
		FileSystem::dirAddSlashAtEnd( appPath );
		if ( FileSystem::isDirectory( appPath + "assets" ) )
			return appPath;
	}
#endif
	bool packaged = false;
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const auto bundle = path.rfind( ".app/" );
	if ( bundle != std::string::npos ) {
		packaged = true;
		std::string resources = path.substr( 0, bundle + 5 ) + "Contents/Resources/";
		if ( FileSystem::isDirectory( resources + "assets" ) )
			return resources;
	}
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	packaged = String::contains( path, ".mount_" );
#endif
	// Prefer assets beside the executable over an unrelated assets folder in the caller's cwd.
	if ( !packaged || FileSystem::isDirectory( path + "assets" ) )
		return path;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	// AppImages can place executables below the root exposed by their launcher.
	const char* appDir = std::getenv( "APPDIR" );
	if ( appDir && *appDir ) {
		std::string root( appDir );
		FileSystem::dirAddSlashAtEnd( root );
		if ( FileSystem::isDirectory( root + "assets" ) )
			return root;
	}
#endif
	std::string workingDirectory = FileSystem::getCurrentWorkingDirectory();
	FileSystem::dirAddSlashAtEnd( workingDirectory );
	if ( FileSystem::isDirectory( workingDirectory + "assets" ) )
		return workingDirectory;
	return path;
}

Int64 Sys::getSystemTime() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	using GetSystemTimePreciseAsFileTimeType = VOID( WINAPI* )( LPFILETIME );
	static const auto getSystemTimePreciseAsFileTime =
		reinterpret_cast<GetSystemTimePreciseAsFileTimeType>( GetProcAddress(
			GetModuleHandleA( "kernel32.dll" ), "GetSystemTimePreciseAsFileTime" ) );

	FILETIME fileTime;
	if ( getSystemTimePreciseAsFileTime )
		getSystemTimePreciseAsFileTime( &fileTime );
	else
		GetSystemTimeAsFileTime( &fileTime );

	ULARGE_INTEGER ticks;
	ticks.LowPart = fileTime.dwLowDateTime;
	ticks.HighPart = fileTime.dwHighDateTime;
	constexpr Int64 WINDOWS_TO_UNIX_EPOCH = 116444736000000000LL;
	return ( static_cast<Int64>( ticks.QuadPart ) - WINDOWS_TO_UNIX_EPOCH ) / 10000;
#else
	timeval Time = { 0, 0 };
	gettimeofday( &Time, NULL );

	return static_cast<Int64>( Time.tv_sec ) * 1000 + Time.tv_usec / 1000;
#endif
}

Int64 Sys::getUnixTimestamp() {
	return getSystemTime() / 1000;
}

ProcessID Sys::getProcessID() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return GetCurrentProcessId();
#elif EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	return getpid();
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	return 0; // just return 0
#else
#warning Sys::getProcessID() not implemented in this platform
#endif
}

std::string Sys::getDateTimeStr() {
	time_t rawtime;
	time( &rawtime );

	char buf[64];

	struct tm* timeinfo;
	timeinfo = localtime( &rawtime );

	strftime( buf, sizeof( buf ), "%Y-%m-%d %X", timeinfo );

	return std::string( buf );
}

std::string Sys::epochToString( const Uint64& epochTimestamp, const std::string& format ) {
	const std::time_t timestamp = static_cast<std::time_t>( epochTimestamp );
	std::tm localTime{};

#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( localtime_s( &localTime, &timestamp ) != 0 )
		return {};
#else
	if ( localtime_r( &timestamp, &localTime ) == nullptr )
		return {};
#endif

	std::ostringstream oss;
	oss << std::put_time( &localTime, format.c_str() );
	return oss.str();
}

#define EE_MAX_CFG_PATH_LEN 1024
std::string Sys::getConfigPath( const std::string& appname ) {
	char path[EE_MAX_CFG_PATH_LEN];

#if EE_PLATFORM == EE_PLATFORM_WIN
#ifdef EE_COMPILER_MSVC

	char* ppath;
	size_t ssize = EE_MAX_CFG_PATH_LEN;

	_dupenv_s( &ppath, &ssize, "APPDATA" );

	_snprintf( path, EE_MAX_CFG_PATH_LEN, "%s\\%s", ppath, appname.c_str() );

	free( ppath );

	if ( !ssize )
		return std::string();

#else
	char* home = getenv( "APPDATA" );

	if ( !home )
		return std::string();

	_snprintf( path, EE_MAX_CFG_PATH_LEN, "%s\\%s", home, appname.c_str() );

#endif
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	char* home = getenv( "HOME" );

	if ( NULL == home ) {
		return std::string();
	}

	snprintf( path, EE_MAX_CFG_PATH_LEN, "%s/Library/Application Support/%s", home,
			  appname.c_str() );
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	char* home = getenv( "HOME" );

	if ( NULL == home ) {
		return std::string();
	}

	snprintf( path, EE_MAX_CFG_PATH_LEN, "%s/config/settings/%s", home, appname.c_str() );
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_SOLARIS
	char* config = getenv( "XDG_CONFIG_HOME" );

	if ( NULL != config ) {
		snprintf( path, EE_MAX_CFG_PATH_LEN, "%s/%s", config, appname.c_str() );
	} else {
		char* home = getenv( "HOME" );

		if ( NULL == home ) {
			return std::string();
		}

		snprintf( path, EE_MAX_CFG_PATH_LEN, "%s/.config/%s", home, appname.c_str() );
	}
#elif EE_PLATFORM == EE_PLATFORM_IOS
	return getProcessPath() + "config";
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	return Window::Engine::instance()->getPlatformHelper()->getInternalStoragePath() + "/";
#else
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
#warning Sys::getConfigPath not implemented for this platform ( it will use HOME directory + /.appname )
#endif
	// Emscripten's virtual file system sets HOME (/home/web_user).

	char* home = getenv( "HOME" );

	if ( NULL == home ) {
		return std::string();
	}

	snprintf( path, EE_MAX_CFG_PATH_LEN, "%s/.%s", home, appname.c_str() );
#endif

	return std::string( path );
}

std::string Sys::getCachePath( const std::string& appname ) {
	// Unused on platforms without a branch below, which fall back to the temporary path.
	[[maybe_unused]] auto under = []( std::string base, const char* subdirectory,
									  const std::string& appname ) {
		FileSystem::dirAddSlashAtEnd( base );
		return base + subdirectory + appname;
	};
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string local = getEnv( "LOCALAPPDATA" );
	if ( !local.empty() )
		return under( std::move( local ), "", appname );
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
	// On iOS HOME is the application's container.
	std::string home = getEnv( "HOME" );
	if ( !home.empty() )
		return under( std::move( home ), "Library/Caches/", appname );
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	std::string home = getEnv( "HOME" );
	if ( !home.empty() )
		return under( std::move( home ), "config/cache/", appname );
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_SOLARIS
	// The XDG Base Directory specification ignores empty and relative values.
	std::string cache = getEnv( "XDG_CACHE_HOME" );
	if ( !cache.empty() && cache[0] == '/' )
		return under( std::move( cache ), "", appname );
	std::string home = getEnv( "HOME" );
	if ( !home.empty() )
		return under( std::move( home ), ".cache/", appname );
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	return under( Window::Engine::instance()->getPlatformHelper()->getInternalStoragePath(),
				  "cache/", appname );
#endif
	return getTempPath() + appname;
}

std::string Sys::getDataPath( const std::string& appname ) {
	// Unused on platforms without a branch below, which fall back to the temporary path.
	[[maybe_unused]] auto under = []( std::string base, const char* subdirectory,
									  const std::string& appname ) {
		FileSystem::dirAddSlashAtEnd( base );
		base += subdirectory;
		base += appname;
		FileSystem::dirRemoveSlashAtEnd( base );
		return base;
	};
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string roaming = getEnv( "APPDATA" );
	if ( !roaming.empty() )
		return under( std::move( roaming ), "", appname );
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
	std::string home = getEnv( "HOME" );
	if ( !home.empty() )
		return under( std::move( home ), "Library/Application Support/", appname );
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_SOLARIS || EE_PLATFORM == EE_PLATFORM_HAIKU
	// The XDG Base Directory specification ignores empty and relative values.
	std::string data = getEnv( "XDG_DATA_HOME" );
	if ( !data.empty() && data[0] == '/' )
		return under( std::move( data ), "", appname );
	std::string home = getEnv( "HOME" );
	if ( !home.empty() )
		return under( std::move( home ), ".local/share/", appname );
#endif
	std::string config = getConfigPath( appname );
	FileSystem::dirRemoveSlashAtEnd( config );
	return config;
}

std::vector<std::string> Sys::getDataSearchPaths() {
	std::vector<std::string> paths{ getDataPath() };
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_SOLARIS || EE_PLATFORM == EE_PLATFORM_HAIKU
	std::string dirs = getEnv( "XDG_DATA_DIRS" );
	if ( dirs.empty() )
		dirs = "/usr/local/share:/usr/share";
	for ( auto& dir : String::split( dirs, ':' ) ) {
		if ( dir.empty() || dir[0] != '/' )
			continue;
		FileSystem::dirRemoveSlashAtEnd( dir );
		paths.push_back( std::move( dir ) );
	}
#endif
	return paths;
}

std::string Sys::getTempPath() {
	char path[EE_MAX_CFG_PATH_LEN + 1];

#if EE_PLATFORM == EE_PLATFORM_WIN
	DWORD dwRetVal = GetTempPathA( EE_MAX_CFG_PATH_LEN, path );

	if ( dwRetVal == 0 || dwRetVal > EE_MAX_CFG_PATH_LEN ) {
		return std::string( "C:\\WINDOWS\\TEMP\\" );
	}
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	String::strCopy(
		path,
		std::string( Window::Engine::instance()->getPlatformHelper()->getInternalStoragePath() +
					 "/tmp/" )
			.c_str(),
		EE_MAX_CFG_PATH_LEN );
#else
	char* tmpdir = getenv( "TMPDIR" );

	if ( NULL != tmpdir ) {
		String::strCopy( path, tmpdir, EE_MAX_CFG_PATH_LEN );
	} else {
		String::strCopy( path, "/tmp", EE_MAX_CFG_PATH_LEN );
	}
#endif

	std::string rpath( path );

	FileSystem::dirAddSlashAtEnd( rpath );

	return rpath;
}

int Sys::getCPUCount() {
	int nprocs = -1;

#if EE_PLATFORM == EE_PLATFORM_WIN
	SYSTEM_INFO info;
	GetSystemInfo( &info );

	nprocs = (int)info.dwNumberOfProcessors;
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_SOLARIS || \
	EE_PLATFORM == EE_PLATFORM_ANDROID
	nprocs = sysconf( _SC_NPROCESSORS_ONLN );
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	return EM_ASM_INT( { return navigator.hardwareConcurrency; } );
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_IOS
	int mib[2];
	int maxproc = 1;
	size_t len = sizeof( int );

	mib[0] = CTL_HW;
	mib[1] = HW_NCPU;

	len = sizeof( maxproc );

	sysctl( mib, 2, &maxproc, &len, NULL, 0 );

	nprocs = maxproc;
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	system_info info;

	if ( B_OK == get_system_info( &info ) ) {
		nprocs = info.cpu_count;
	}
#else
#warning Sys::getCPUCount not implemented on this platform ( it will return 1 ).
#endif

	if ( nprocs < 1 )
		nprocs = 1;

	return nprocs;
}

#if EE_PLATFORM == EE_PLATFORM_WIN
int WIN_SetError( std::string prefix = "" ) {
	TCHAR buffer[1024];
	FormatMessage( FORMAT_MESSAGE_FROM_SYSTEM, NULL, GetLastError(), 0, buffer,
				   eeARRAY_SIZE( buffer ), NULL );
	Log::warning( "%s%s%s", prefix.c_str(), !prefix.empty() ? ": " : "", buffer );
	return -1;
}
#endif

void* Sys::loadObject( const std::string& sofile ) {
	return loadObject( sofile, true );
}

void* Sys::loadObject( const std::string& sofile, bool logErrors ) {
#if defined( EE_PLATFORM_POSIX )
	void* handle = dlopen( sofile.c_str(), RTLD_NOW | RTLD_LOCAL );

	const char* loaderror = (char*)dlerror();

	if ( handle == NULL && logErrors ) {
		Log::warning( "Failed loading %s: %s", sofile.c_str(), loaderror );
	}

	return ( handle );
#elif EE_PLATFORM == EE_PLATFORM_WIN
#ifdef UNICODE
	void* handle = (void*)LoadLibrary( String::fromUtf8( sofile ).toWideString().c_str() );
#else
	LPTSTR tstr = const_cast<char*>( sofile.c_str() );
	void* handle = (void*)LoadLibrary( tstr );
#endif
	/* Generate an error message if all loads failed */
	if ( handle == NULL && logErrors ) {
		WIN_SetError( "Failed loading " + sofile );
	}
	return handle;
#else
#warning Sys::loadObject not implemented in this platform
	return nullptr;
#endif
}

void Sys::unloadObject( void* handle ) {
#if defined( EE_PLATFORM_POSIX )
	if ( handle != NULL ) {
		dlclose( handle );
	}
#elif EE_PLATFORM == EE_PLATFORM_WIN
	if ( handle != NULL ) {
		FreeLibrary( (HMODULE)handle );
	}
#else
#warning Sys::unloadObject not implemented in this platform
#endif
}

void* Sys::loadFunction( void* handle, const std::string& name ) {
	return loadFunction( handle, name, true );
}

void* Sys::loadFunction( void* handle, const std::string& name, bool logErrors ) {
#if defined( EE_PLATFORM_POSIX )
	void* symbol = dlsym( handle, name.c_str() );

	if ( symbol == NULL ) {
		/* append an underscore for platforms that need that. */
		std::string _name( "_" + name );

		symbol = dlsym( handle, _name.c_str() );

		if ( symbol == NULL && logErrors ) {
			Log::warning( "Failed loading %s: %s", name.c_str(), (const char*)dlerror() );
		}
	}

	return ( symbol );
#elif EE_PLATFORM == EE_PLATFORM_WIN
	void* symbol = (void*)GetProcAddress( (HMODULE)handle, name.c_str() );

	if ( symbol == NULL && logErrors ) {
		WIN_SetError( "Failed loading function " + name );
	}

	return symbol;
#else
#warning Sys::loadFunction not implemented in this platform
	return nullptr;
#endif
}

std::vector<std::string> Sys::parseArguments( int argc, char* argv[] ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	int rargc = 0;
	struct NativeArguments {
		LPWSTR* values;

		~NativeArguments() { LocalFree( values ); }
	} native{ CommandLineToArgvW( GetCommandLineW(), &rargc ) };
	std::vector<std::string> args;
	if ( !native.values || rargc <= 1 )
		return {};
	args.reserve( rargc - 1 );
	for ( int i = 1; i < rargc; i++ ) {
		args.emplace_back( String( native.values[i] ).toUtf8() );
	}
	return args;
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	if ( argc < 1 )
		return {};
	std::vector<std::string> args;
	for ( int i = 1; i < argc; i++ ) {
		auto split = String::split( std::string( argv[i] ), '=' );
		if ( split.size() == 2 ) {
			std::string arg( split[0] + "=" + URI::decode( split[1] ) );
			args.emplace_back( !String::startsWith( arg, "--" ) ? ( std::string( "--" ) + arg )
																: arg );
		}
	}
	return args;
#else
	std::vector<std::string> args;
	if ( argc > 1 ) {
		args.reserve( argc - 1 );
		for ( int i = 1; i < argc; i++ )
			args.emplace_back( argv[i] );
	}
	return args;
#endif
}

#if EE_PLATFORM == EE_PLATFORM_WIN
static inline bool isDriveReady( const wchar_t* path ) {
	DWORD fileSystemFlags;
	const UINT driveType = GetDriveTypeW( path );
	return ( driveType != DRIVE_REMOVABLE && driveType != DRIVE_CDROM ) ||
		   GetVolumeInformationW( path, nullptr, 0, nullptr, nullptr, &fileSystemFlags, nullptr,
								  0 ) == TRUE;
}
#endif

std::vector<std::string> Sys::getLogicalDrives() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::vector<std::string> ret;
	const UINT oldErrorMode = ::SetErrorMode( SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX );
	Uint32 driveBits = (Uint32)GetLogicalDrives() & 0x3ffffff;
	wchar_t driveName[] = L"A:\\";

	while ( driveBits ) {
		if ( ( driveBits & 1 ) && isDriveReady( driveName ) )
			ret.emplace_back( String::fromWide( driveName ).toUtf8() );
		driveName[0]++;
		driveBits = driveBits >> 1;
	}
	::SetErrorMode( oldErrorMode );
	return ret;
#elif EE_PLATFORM == EE_PLATFORM_LINUX
	std::vector<std::string> ret;
	struct mntent* ent;
	FILE* file = setmntent( "/etc/mtab", "r" );
	if ( file == NULL ) {
		file = setmntent( "/proc/mounts", "r" );
		if ( file == NULL )
			return ret;
	}
	while ( NULL != ( ent = getmntent( file ) ) ) {
		std::string mntType( ent->mnt_type );
		if ( mntType == "rootfs" || mntType == "devtmpfs" || mntType == "tmpfs" ||
			 mntType == "devpts" || mntType == "hugetlbfs" || mntType == "mqueue" ||
			 mntType == "ramfs" || mntType == "rpc_pipefs" || mntType == "fuse.gvfsd-fuse" ||
			 mntType == "fuse.portal" || mntType == "overlay" || mntType == "nsfs" )
			continue;

		std::string mntDir( ent->mnt_dir );
		if ( String::startsWith( mntDir, "/proc" ) || String::startsWith( mntDir, "/var/run" ) ||
			 String::startsWith( mntDir, "/sys" ) || String::startsWith( mntDir, "/var/lock" ) )
			continue;

		ret.emplace_back( std::move( mntDir ) );
	}
	endmntent( file );
	return ret;
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_IOS
	std::vector<std::string> ret;
	struct statfs* mounts;
	int numMounts = getmntinfo( &mounts, MNT_NOWAIT );
	if ( numMounts <= 0 )
		return ret;
	for ( int i = 0; i < numMounts; ++i ) {
		auto mnt = mounts[i];
		std::string mntType( mnt.f_mntfromname );

		if ( mntType == "devfs" || mntType == "autofs" )
			continue;

		ret.emplace_back( mnt.f_mntonname );
	}
	return ret;
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	std::vector<std::string> ret;
	BVolumeRoster mounts;
	BVolume vol;
	mounts.Rewind();
	while ( mounts.GetNextVolume( &vol ) == B_NO_ERROR ) {
		fs_info fsinfo;
		fs_stat_dev( vol.Device(), &fsinfo );
		BDirectory directory;
		BEntry entry;
		BPath path;
		status_t rc;
		rc = vol.GetRootDirectory( &directory );
		if ( rc < B_OK )
			continue;
		rc = directory.GetEntry( &entry );
		if ( rc < B_OK )
			continue;
		rc = entry.GetPath( &path );
		if ( rc < B_OK )
			continue;
		const char* str = path.Path();
		ret.emplace_back( str );
	}
	return ret;
#else
	return {};
#endif
}

#if EE_PLATFORM == EE_PLATFORM_WIN
#define PATH_SEP_CHAR ';'
#else
#define PATH_SEP_CHAR ':'
#endif
namespace {

std::string whichStrict( const std::string& name,
						 const std::vector<std::string>& customSearchPaths ) {
	if ( name.empty() || name.find( '\0' ) != std::string::npos )
		return {};
#if EE_PLATFORM == EE_PLATFORM_WIN
	const auto extensions = Sys::getEnvSplit( "PATHEXT" );
	const auto extension = String::toLower( FileSystem::fileExtension( name, false ) );
	const bool hasExtension =
		!extension.empty() &&
		std::any_of( extensions.begin(), extensions.end(), [&extension]( const auto& ext ) {
			return ext.size() > 1 && String::toLower( ext.substr( 1 ) ) == extension;
		} );
	const auto executable = []( const std::string& path ) {
		return FileInfo( path ).isRegularFile();
	};
#elif defined( EE_PLATFORM_POSIX )
	const auto executable = []( const std::string& path ) {
		return FileInfo( path ).isRegularFile() && access( path.c_str(), X_OK ) == 0;
	};
#else
	const auto executable = []( const std::string& ) { return false; };
#endif
	if ( FileSystem::isAbsoluteLocalPath( name ) ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( !hasExtension || name.find( ':', 2 ) != std::string::npos )
			return {};
#endif
		return executable( name ) ? name : std::string{};
	}
	if ( name.find_first_of( EE_PLATFORM == EE_PLATFORM_WIN ? "/\\:" : "/\\" ) !=
		 std::string::npos )
		return {};
	std::string result;
	std::string candidate;
	const auto search = [&]( std::string_view directory ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( directory.size() >= 2 && directory.front() == '"' && directory.back() == '"' )
			directory = directory.substr( 1, directory.size() - 2 );
#endif
		if ( !FileSystem::isAbsoluteLocalPath( directory ) )
			return true;
		candidate.assign( directory );
		FileSystem::dirAddSlashAtEnd( candidate );
		candidate += name;
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( !hasExtension ) {
			const auto baseSize = candidate.size();
			for ( const auto& suffix : extensions ) {
				candidate.resize( baseSize );
				candidate += suffix;
				if ( executable( candidate ) ) {
					result = std::move( candidate );
					return false;
				}
			}
			return true;
		}
#endif
		if ( !executable( candidate ) )
			return true;
		result = std::move( candidate );
		return false;
	};
	String::splitCb( search, Sys::getEnv( "PATH" ), std::string( 1, PATH_SEP_CHAR ), "", "" );
	for ( const auto& path : customSearchPaths ) {
		if ( !result.empty() || !search( path ) )
			break;
	}
	return result;
}

} // namespace

std::string Sys::which( const std::string& exeName,
						const std::vector<std::string>& customSearchPaths, bool strict ) {
	if ( strict )
		return whichStrict( exeName, customSearchPaths );
	if ( exeName.find_first_of( FileSystem::getOSSlash() ) != std::string::npos &&
		 FileSystem::fileExists( exeName ) )
		return exeName;

#if EE_PLATFORM == EE_PLATFORM_WIN
	static std::vector<std::string> PATHEXTS = getEnvSplit( "PATHEXT" );
	bool hasExtension = false;
	for ( const auto& pathExt : PATHEXTS ) {
		if ( String::endsWith( exeName, pathExt ) ) {
			hasExtension = true;
			break;
		}
	}
#endif

	std::string foundPath;
	std::string candidate;
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string candidateWithExtension;
#endif
	struct SearchContext {
		const std::string* exeName;
		std::string* foundPath;
		std::string* candidate;
#if EE_PLATFORM == EE_PLATFORM_WIN
		const std::vector<std::string>* pathExts;
		std::string* candidateWithExtension;
		bool hasExtension;
#endif
	};
	SearchContext context{ &exeName, &foundPath, &candidate };
#if EE_PLATFORM == EE_PLATFORM_WIN
	context.pathExts = &PATHEXTS;
	context.candidateWithExtension = &candidateWithExtension;
	context.hasExtension = hasExtension;
#endif
	auto searchPath = [context = &context]( std::string_view path ) {
		context->candidate->assign( path );
		FileSystem::dirAddSlashAtEnd( *context->candidate );
		context->candidate->append( *context->exeName );
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( !context->hasExtension ) {
			for ( const auto& pathExt : *context->pathExts ) {
				context->candidateWithExtension->assign( *context->candidate );
				context->candidateWithExtension->append( pathExt );
				if ( FileSystem::fileExists( *context->candidateWithExtension ) ) {
					*context->foundPath = std::move( *context->candidateWithExtension );
					return false;
				}
			}
			return true;
		}
#endif
		if ( FileSystem::fileExists( *context->candidate ) ) {
			*context->foundPath = std::move( *context->candidate );
			return false;
		}
		return true;
	};

	const std::string paths = getEnv( "PATH" );
	String::splitCb( searchPath, paths, std::string( 1, PATH_SEP_CHAR ), "", "" );
	if ( !foundPath.empty() )
		return foundPath;

	for ( const auto& path : customSearchPaths ) {
		if ( !searchPath( path ) )
			return foundPath;
	}
	return "";
}

std::string Sys::getEnv( const std::string& name ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	const auto key = String( name ).toWideString();
	const DWORD size = GetEnvironmentVariableW( key.c_str(), nullptr, 0 );
	if ( !size )
		return {};
	std::wstring value( size, L'\0' );
	const DWORD length = GetEnvironmentVariableW( key.c_str(), value.data(), size );
	if ( length >= size )
		return {};
	value.resize( length );
	return String( value ).toUtf8();
#else
	char* env = ::getenv( name.c_str() );
	return NULL == env ? std::string() : std::string( env );
#endif
}

bool Sys::setEnv( const char* name, const char* value ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return 0 == _wputenv_s( String( name ).toWideString().c_str(),
							String( value ).toWideString().c_str() );
#else
	return 0 == setenv( name, value, 1 );
#endif
}

bool Sys::unsetEnv( const char* name ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return setEnv( name, "" );
#else
	return unsetenv( name ) == 0;
#endif
}

#if EE_PLATFORM == EE_PLATFORM_WIN
namespace {

template <typename Callback> void readWindowsEnvironment( Callback callback ) {
	auto* inherited = GetEnvironmentStringsW();
	if ( !inherited )
		return;
	const ScopedOp freeEnvironment( nullptr,
									[inherited] { FreeEnvironmentStringsW( inherited ); } );
	for ( const wchar_t* entry = inherited; *entry; ) {
		const std::wstring_view pair( entry );
		entry += pair.size() + 1;
		const auto separator = pair.find( L'=', 1 ); // Keep drive-directory entries (=C:).
		if ( separator != std::wstring_view::npos )
			callback( pair.substr( 0, separator ), pair.substr( separator + 1 ) );
	}
}

} // namespace

std::wstring
Sys::Windows::environment( const std::unordered_map<std::string, std::string>& overrides,
						   bool inherit, std::span<const std::string_view> removed ) {
	const auto compare = []( const std::wstring& left, const std::wstring& right ) {
		return CompareStringOrdinal( left.c_str(), -1, right.c_str(), -1, TRUE ) == CSTR_LESS_THAN;
	};
	std::map<std::wstring, std::wstring, decltype( compare )> environment( compare );
	if ( inherit )
		readWindowsEnvironment(
			[&]( auto key, auto value ) { environment.emplace( key, value ); } );
	for ( const auto key : removed )
		environment.erase( String( key ).toWideString() );
	for ( const auto& [key, value] : overrides )
		environment[String( key ).toWideString()] = String( value ).toWideString();
	std::wstring block;
	for ( const auto& [key, value] : environment ) {
		block.append( key );
		block.push_back( L'=' );
		block.append( value );
		block.push_back( L'\0' );
	}
	if ( block.empty() )
		block.push_back( L'\0' );
	block.push_back( L'\0' );
	return block;
}

const Sys::Windows::Identity& Sys::Windows::identity() {
	static const auto identity = [] {
		Identity result;
		HANDLE token;
		if ( !OpenProcessToken( GetCurrentProcess(), TOKEN_QUERY, &token ) )
			return result;
		alignas( TOKEN_USER ) std::array<BYTE, sizeof( TOKEN_USER ) + SECURITY_MAX_SID_SIZE> data;
		TOKEN_ELEVATION elevation{};
		DWORD size = 0;
		const bool queried =
			GetTokenInformation( token, TokenUser, data.data(), data.size(), &size ) &&
			GetTokenInformation( token, TokenElevation, &elevation, sizeof( elevation ), &size );
		CloseHandle( token );
		LPWSTR sid = nullptr;
		if ( queried && ConvertSidToStringSidW(
							reinterpret_cast<TOKEN_USER*>( data.data() )->User.Sid, &sid ) ) {
			const ScopedOp freeSid( nullptr, [sid] { LocalFree( sid ); } );
			result.sid = String( sid ).toUtf8();
			result.elevated = elevation.TokenIsElevated != 0;
		}
		return result;
	}();
	return identity;
}
#endif

std::vector<std::string> Sys::getEnvSplit( const std::string& name ) {
	return String::split( getEnv( name.c_str() ), PATH_SEP_CHAR );
}

#if EE_PLATFORM == EE_PLATFORM_WIN
static ULONG_PTR GetParentProcessId() {
	ULONG_PTR pbi[6];
	ULONG ulSize = 0;
	LONG( WINAPI * NtQueryInformationProcess )(
		HANDLE ProcessHandle, ULONG ProcessInformationClass, PVOID ProcessInformation,
		ULONG ProcessInformationLength, PULONG ReturnLength );
	*(FARPROC*)&NtQueryInformationProcess =
		GetProcAddress( LoadLibraryA( "NTDLL.DLL" ), "NtQueryInformationProcess" );
	if ( NtQueryInformationProcess ) {
		if ( NtQueryInformationProcess( GetCurrentProcess(), 0, &pbi, sizeof( pbi ), &ulSize ) >=
				 0 &&
			 ulSize == sizeof( pbi ) )
			return pbi[5];
	}
	return (ULONG_PTR)-1;
}
#endif

bool Sys::isRunningOnWine() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	HMODULE hntdll = GetModuleHandle( TEXT( "ntdll.dll" ) );
	if ( !hntdll )
		return false;
	void* pwine_get_version = (void*)GetProcAddress( hntdll, "wine_get_version" );
	return pwine_get_version != NULL;
#else
	return false;
#endif
}

bool Sys::windowAttachConsole() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	// WINE doesn't need to attach any console
	if ( isRunningOnWine() )
		return true;
	ULONG_PTR ppid = GetParentProcessId();
	if ( ppid == (ULONG_PTR)-1 ) {
		return false;
	} else {
		AttachConsole( ppid );
	}

	freopen( "CONIN$", "r", stdin );
	freopen( "CONOUT$", "w", stdout );
	freopen( "CONOUT$", "w", stderr );

	std::cout.clear();
	std::cerr.clear();
	std::cin.clear();

	std::wcout.clear();
	std::wcerr.clear();
	std::wcin.clear();
#endif
	return true;
}

#if EE_PLATFORM == EE_PLATFORM_WIN
static int windowsSystem( const std::string& programPath, const std::string& workingDirectory ) {
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	ZeroMemory( &si, sizeof( si ) );
	si.cb = sizeof( si );
	ZeroMemory( &pi, sizeof( pi ) );

	std::wstring workingDir = String( workingDirectory ).toWideString();

	if ( CreateProcessW( NULL, (LPWSTR)String( programPath ).toWideString().c_str(), NULL, NULL,
						 FALSE, 0, NULL, workingDir.empty() ? NULL : workingDir.c_str(), &si,
						 &pi ) ) {
		int pid = static_cast<int>( pi.dwProcessId );
		CloseHandle( pi.hProcess );
		CloseHandle( pi.hThread );
		return pid;
	}

	return 0;
}
#endif

int Sys::execute( const std::string& cmd, const std::string& workingDir ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return windowsSystem( cmd, workingDir );
#elif defined( EE_USE_POSIX_SPAWN )
	pid_t pid;
	std::vector<std::string> cmdArr = String::split( cmd, " ", "", "\"", true );
	std::vector<char*> strings;
	for ( size_t i = 0; i < cmdArr.size(); ++i )
		strings.push_back( const_cast<char*>( cmdArr[i].c_str() ) );
	strings.push_back( NULL );

	posix_spawn_file_actions_t actions;
#if EE_PLATFORM != EE_PLATFORM_IOS
	if ( !workingDir.empty() ) {
		if ( posix_spawn_file_actions_init( &actions ) != 0 )
			return -1; // Failed to initialize

#if defined( __APPLE__ ) && defined( __MAC_OS_X_VERSION_MIN_REQUIRED__ ) && \
	__MAC_OS_X_VERSION_MIN_REQUIRED__ >= 110000
		if ( posix_spawn_file_actions_addchdir( &actions, workingDir.c_str() ) != 0 ) {
#else
		if ( posix_spawn_file_actions_addchdir_np( &actions, workingDir.c_str() ) != 0 ) {
#endif
			posix_spawn_file_actions_destroy( &actions );
			return -1; // Failed to add chdir action
		}
	}
#endif
	int status = posix_spawnp( &pid, strings[0], workingDir.empty() ? NULL : &actions, NULL,
							   strings.data(), _getEnviron() );

	if ( !workingDir.empty() )
		posix_spawn_file_actions_destroy( &actions );

	if ( status == 0 )
		return pid;
	return -1;
#elif EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	pid_t pid = fork();
	if ( pid == 0 ) {
		std::vector<std::string> cmdArr = String::split( cmd, " ", "", "\"", true );
		std::vector<const char*> strings;
		for ( size_t i = 0; i < cmdArr.size(); ++i )
			strings.push_back( cmdArr[i].c_str() );
		strings.push_back( NULL );

		if ( !workingDir.empty() )
			FileSystem::changeWorkingDirectory( workingDir );

		execvp( strings[0], (char* const*)strings.data() );
		exit( 127 );
	}
	return pid;
#else
	return -1;
#endif
}

bool Sys::isMobile() {
#if EE_PLATFORM == EE_PLATFORM_ANDROID || EE_PLATFORM == EE_PLATFORM_IOS
	return true;
#else
	return false;
#endif
}

std::unordered_map<std::string, std::string> Sys::getEnvironmentVariables() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::unordered_map<std::string, std::string> environment;
	readWindowsEnvironment( [&]( std::wstring_view key, std::wstring_view value ) {
		environment.emplace( String( std::wstring( key ) ).toUtf8(),
							 String( std::wstring( value ) ).toUtf8() );
	} );
	return environment;
#else
	return _getEnvironmentVariables();
#endif
}

std::string Sys::getProcessFilePath() {
#if EE_PLATFORM != EE_PLATFORM_WIN
	char exename[PATH_MAX];
#endif

#if EE_PLATFORM == EE_PLATFORM_WIN
	// Windows paths are UTF-16. Using GetModuleFileNameA here makes executable paths containing
	// characters outside the active ANSI code page unusable (for example, CJK install paths).
	DWORD capacity = _MAX_PATH;
	while ( capacity <= 32768 ) {
		std::wstring exename( capacity, 0 );
		DWORD size = GetModuleFileNameW( nullptr, &exename[0], capacity );
		if ( size == 0 )
			return {};
		if ( size < capacity ) {
			exename.resize( size );
			return String( exename ).toUtf8();
		}
		if ( capacity == 32768 )
			break;
		capacity = eemin<DWORD>( capacity * 2, 32768 );
	}
	return {};
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID
	char path[] = "/proc/self/exe";
	ssize_t len = readlink( path, exename, PATH_MAX - 1 );
	if ( len <= 0 )
		return {};
	exename[len] = '\0';
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
	/* use realpath to resolve a symlink if the process was launched from one.
	** This happens when Homebrew installs a cack and creates a symlink in
	** /usr/loca/bin for launching the executable from the command line. */
	char exepath[PATH_MAX];
	unsigned size = PATH_MAX;
	int rv = _NSGetExecutablePath( exepath, &size );
	if ( rv != 0 )
		return "";
	if ( realpath( exepath, exename ) == nullptr )
		return "";
#elif EE_PLATFORM == EE_PLATFORM_BSD
	size_t len = PATH_MAX;
	const int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1 };
	sysctl( mib, 4, exename, &len, NULL, 0 );
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	image_info info;
	int32 cookie = 0;

	while ( B_OK == get_next_image_info( 0, &cookie, &info ) ) {
		if ( info.type == B_APP_IMAGE )
			break;
	}

	return std::string{ info.name };
#else
	*exename = 0;
#endif

#if EE_PLATFORM != EE_PLATFORM_WIN
	return std::string( exename );
#endif
}

bool Sys::getRandomBytes( void* data, size_t size ) {
	if ( size == 0 )
		return true;
	if ( !data )
		return false;
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( size > ULONG_MAX )
		return false;
	return BCRYPT_SUCCESS( BCryptGenRandom( nullptr, static_cast<PUCHAR>( data ),
											static_cast<ULONG>( size ),
											BCRYPT_USE_SYSTEM_PREFERRED_RNG ) );
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	arc4random_buf( data, size );
	return true;
#elif defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
#if ( EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID ) && \
	defined( SYS_getrandom )
	size_t received = 0;
	while ( received < size ) {
		const auto count =
			syscall( SYS_getrandom, static_cast<char*>( data ) + received, size - received, 0 );
		if ( count > 0 ) {
			received += static_cast<size_t>( count );
			continue;
		}
		if ( count < 0 && errno == EINTR )
			continue;
		if ( count < 0 && errno == ENOSYS )
			break;
		return false;
	}
	if ( received == size )
		return true;
#endif

	FILE* source = FileSystem::fopenUtf8( "/dev/urandom", "rb" );
	if ( !source )
		return false;
	size_t offset = 0;
	while ( offset < size ) {
		const auto count = fread( static_cast<char*>( data ) + offset, 1, size - offset, source );
		if ( count == 0 )
			break;
		offset += count;
	}
	fclose( source );
	return offset == size;
#else
	return false;
#endif
}

namespace {

#if EE_PLATFORM == EE_PLATFORM_WIN
std::vector<std::string> windowsArguments( HANDLE process ) {
	// Read only the SDK-defined PEB/process-parameters fields. A process we cannot inspect is
	// skipped, including incompatible bitness, rather than guessing its invocation mode.
	using Query = LONG( NTAPI* )( HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG );
	const auto query = reinterpret_cast<Query>(
		GetProcAddress( GetModuleHandleW( L"ntdll.dll" ), "NtQueryInformationProcess" ) );
	PROCESS_BASIC_INFORMATION info{};
	PEB peb{};
	RTL_USER_PROCESS_PARAMETERS parameters{};
	SIZE_T read = 0;
	if ( !query || query( process, ProcessBasicInformation, &info, sizeof( info ), nullptr ) < 0 ||
		 !ReadProcessMemory( process, info.PebBaseAddress, &peb, sizeof( peb ), &read ) ||
		 !ReadProcessMemory( process, peb.ProcessParameters, &parameters, sizeof( parameters ),
							 &read ) ||
		 parameters.CommandLine.Length > 65534 ||
		 parameters.CommandLine.Length % sizeof( wchar_t ) )
		return {};
	std::wstring command( parameters.CommandLine.Length / sizeof( wchar_t ), L'\0' );
	if ( !ReadProcessMemory( process, parameters.CommandLine.Buffer, command.data(),
							 parameters.CommandLine.Length, &read ) )
		return {};
	int count = 0;
	wchar_t** argv = CommandLineToArgvW( command.c_str(), &count );
	std::vector<std::string> result;
	if ( argv ) {
		result.reserve( count );
		for ( int i = 0; i < count; ++i )
			result.emplace_back( String( argv[i] ).toUtf8() );
		LocalFree( argv );
	}
	return result;
}
#endif

} // namespace

Sys::ProcessInfo Sys::getProcessInfo( ProcessID pid, bool arguments ) {
	ProcessInfo info;
	if ( pid == 0 || pid > INT_MAX )
		return info;
#if EE_PLATFORM == EE_PLATFORM_WIN
	HANDLE snapshot = CreateToolhelp32Snapshot( TH32CS_SNAPPROCESS, 0 );
	if ( snapshot == INVALID_HANDLE_VALUE )
		return info;
	PROCESSENTRY32W entry{};
	entry.dwSize = sizeof( entry );
	if ( Process32FirstW( snapshot, &entry ) ) {
		do {
			if ( entry.th32ProcessID == static_cast<DWORD>( pid ) ) {
				info.parentID = static_cast<int>( entry.th32ParentProcessID );
				info.name = String( entry.szExeFile ).toUtf8();
				break;
			}
		} while ( Process32NextW( snapshot, &entry ) );
	}
	CloseHandle( snapshot );
	if ( arguments ) {
		HANDLE process = OpenProcess( PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid );
		if ( process ) {
			info.arguments = windowsArguments( process );
			CloseHandle( process );
		}
	}
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	proc_bsdinfo process{};
	if ( proc_pidinfo( pid, PROC_PIDTBSDINFO, 0, &process, sizeof( process ) ) !=
		 sizeof( process ) )
		return info;
	info.parentID = process.pbi_ppid;
	info.name = process.pbi_comm;
	if ( arguments ) {
		std::vector<char> data( 65536 );
		size_t size = data.size();
		int mib[]{ CTL_KERN, KERN_PROCARGS2, static_cast<int>( pid ) };
		if ( sysctl( mib, 3, data.data(), &size, nullptr, 0 ) == 0 && size > sizeof( int ) ) {
			int count = 0;
			memcpy( &count, data.data(), sizeof( count ) );
			size_t offset = sizeof( count );
			while ( offset < size && data[offset] )
				++offset;
			while ( offset < size && !data[offset] )
				++offset;
			for ( int i = 0; i < count && offset < size; ++i ) {
				const auto end = strnlen( data.data() + offset, size - offset );
				info.arguments.emplace_back( data.data() + offset, end );
				offset += end + 1;
			}
		}
	}
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID
	std::ifstream stat( "/proc/" + std::to_string( pid ) + "/stat" );
	std::string line;
	std::getline( stat, line );
	const auto first = line.find( '(' );
	const auto last = line.rfind( ')' );
	if ( first == std::string::npos || last == std::string::npos || last + 2 >= line.size() )
		return info;
	info.name = line.substr( first + 1, last - first - 1 );
	char state = 0;
	std::istringstream( line.substr( last + 2 ) ) >> state >> info.parentID;
	if ( arguments ) {
		std::ifstream command( "/proc/" + std::to_string( pid ) + "/cmdline", std::ios::binary );
		std::vector<char> data( 65537 );
		command.read( data.data(), data.size() );
		const auto size = static_cast<size_t>( command.gcount() );
		if ( size <= 65536 ) {
			for ( size_t offset = 0; offset < size; ) {
				const auto length = strnlen( data.data() + offset, size - offset );
				if ( length == size - offset ) {
					info.arguments.clear();
					break;
				}
				info.arguments.emplace_back( data.data() + offset, length );
				offset += length + 1;
			}
		}
	}
#elif EE_PLATFORM == EE_PLATFORM_IOS
	// Mobile sandboxes can deny inspection of other processes. The kernel query returns what
	// is permitted; do not use a subprocess or a private framework to bypass that boundary.
	int mib[]{ CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>( pid ) };
	kinfo_proc process{};
	size_t size = sizeof( process );
	if ( sysctl( mib, 4, &process, &size, nullptr, 0 ) == 0 && size == sizeof( process ) ) {
		info.parentID = process.kp_eproc.e_ppid;
		info.name = process.kp_proc.p_comm;
	}
	if ( info.name.empty() && pid == getProcessID() ) {
		info.name = FileSystem::fileNameFromPath( getProcessFilePath() );
		info.parentID = getppid();
	}
	(void)arguments; // Exact argv of another team is not a public iOS capability.
#elif EE_PLATFORM == EE_PLATFORM_BSD
	int mib[]{ CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>( pid ) };
	kinfo_proc process{};
	size_t size = sizeof( process );
	if ( sysctl( mib, 4, &process, &size, nullptr, 0 ) != 0 || size != sizeof( process ) )
		return info;
	info.parentID = process.ki_ppid;
	info.name = process.ki_comm;
	if ( arguments ) {
		mib[2] = KERN_PROC_ARGS;
		std::vector<char> data( 65536 );
		size = data.size();
		if ( sysctl( mib, 4, data.data(), &size, nullptr, 0 ) == 0 ) {
			for ( size_t offset = 0; offset < size; ) {
				const auto length = strnlen( data.data() + offset, size - offset );
				if ( length == size - offset ) {
					info.arguments.clear();
					break;
				}
				info.arguments.emplace_back( data.data() + offset, length );
				offset += length + 1;
			}
		}
	}
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	team_info team{};
	if ( get_team_info( static_cast<team_id>( pid ), &team ) != B_OK )
		return info;
	info.parentID = team.parent;
	info.name = team.name;
	int32 cookie = 0;
	image_info image{};
	while ( get_next_image_info( static_cast<team_id>( pid ), &cookie, &image ) == B_OK ) {
		if ( image.type == B_APP_IMAGE ) {
			info.name = FileSystem::fileNameFromPath( image.name );
			break;
		}
	}
	// team_info.args is a lossy 64-byte display summary, not argv. Returning it as tokens
	// would misclassify quoted or truncated commands. Leave optional exact arguments empty.
	(void)arguments;
#else
	(void)arguments;
#endif
	return info;
}

std::string Sys::getProcessWorkingDirectory( ProcessID pid ) {
	if ( pid == 0 || pid > INT_MAX )
		return {};
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID
	char path[PATH_MAX];
	const auto link = "/proc/" + std::to_string( pid ) + "/cwd";
	const auto size = readlink( link.c_str(), path, sizeof( path ) );
	if ( size > 0 && static_cast<size_t>( size ) < sizeof( path ) )
		return { path, static_cast<size_t>( size ) };
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	struct proc_vnodepathinfo info{};
	if ( proc_pidinfo( static_cast<int>( pid ), PROC_PIDVNODEPATHINFO, 0, &info, sizeof( info ) ) ==
		 sizeof( info ) )
		return info.pvi_cdir.vip_path;
#else
	if ( pid == getProcessID() )
		return FileSystem::getCurrentWorkingDirectory();
#endif
	return {};
}

Int64 Sys::getProcessCreationTime( ProcessID pid ) {
	Int64 creationTime = -1;

#if EE_PLATFORM == EE_PLATFORM_WIN
	int rpid = static_cast<int>( pid );
	HANDLE hProcess = OpenProcess( PROCESS_QUERY_INFORMATION, FALSE, rpid );
	if ( hProcess == NULL ) {
		return -1;
	}

	FILETIME creationFileTime, exitFileTime, kernelFileTime, userFileTime;
	if ( GetProcessTimes( hProcess, &creationFileTime, &exitFileTime, &kernelFileTime,
						  &userFileTime ) ) {
		ULARGE_INTEGER ull;
		ull.LowPart = creationFileTime.dwLowDateTime;
		ull.HighPart = creationFileTime.dwHighDateTime;

		// Convert from Windows file time to Unix timestamp
		creationTime =
			static_cast<time_t>( ( ull.QuadPart - 116444736000000000ULL ) / 10000000ULL );
	} else {
		creationTime = -1;
	}

	CloseHandle( hProcess );

#elif EE_PLATFORM == EE_PLATFORM_LINUX
	// Boot time plus the start offset is stable for a process. Deriving it from the current time
	// minus a rounded uptime made repeated reads of the same process differ by a second.
	// /proc files report a zero size, so read them as streams.
	std::ifstream statFile( "/proc/" + std::to_string( pid ) + "/stat" );
	std::string stat;
	if ( !std::getline( statFile, stat ) )
		return -1;
	// The command name (field 2) may contain spaces and parentheses: fields resume after the
	// last ')'. The start time in clock ticks since boot is field 22.
	const auto nameEnd = stat.rfind( ')' );
	if ( nameEnd == std::string::npos )
		return -1;
	std::istringstream fields( stat.substr( nameEnd + 1 ) );
	std::string token;
	for ( int field = 3; field <= 22; ++field ) {
		if ( !( fields >> token ) )
			return -1;
	}
	Uint64 startTimeTicks = 0;
	if ( !String::fromString( startTimeTicks, token ) )
		return -1;

	std::ifstream systemStat( "/proc/stat" );
	std::string line;
	Int64 bootTime = -1;
	while ( std::getline( systemStat, line ) ) {
		if ( String::startsWith( line, "btime " ) ) {
			String::fromString( bootTime, line.substr( 6 ) );
			break;
		}
	}
	const long clockTicksPerSecond = sysconf( _SC_CLK_TCK );
	if ( bootTime < 0 || clockTicksPerSecond <= 0 )
		return -1;
	creationTime = bootTime + static_cast<Int64>( startTimeTicks / clockTicksPerSecond );

#elif EE_PLATFORM == EE_PLATFORM_MACOS
	struct proc_bsdinfo procInfo;
	int rpid = static_cast<int>( pid );
	int status = proc_pidinfo( rpid, PROC_PIDTBSDINFO, 0, &procInfo, sizeof( procInfo ) );
	if ( status <= 0 ) {
		return -1;
	}

	creationTime = procInfo.pbi_start_tvsec;

#elif EE_PLATFORM == EE_PLATFORM_BSD
	struct kinfo_proc proc;
	int rpid = static_cast<int>( pid );
	size_t procLen = sizeof( proc );
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, rpid };

	if ( sysctl( mib, 4, &proc, &procLen, NULL, 0 ) < 0 ) {
		return -1;
	}

	creationTime = proc.ki_start.tv_sec;

#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	int rpid = static_cast<int>( pid );
	int32 cookie = 0;
	team_info teamInfo;
	while ( get_next_team_info( &cookie, &teamInfo ) == B_OK ) {
		if ( teamInfo.team != rpid )
			continue;
		return teamInfo.start_time;
	}
#endif

	return creationTime;
}

std::vector<ProcessID> Sys::pidof( const std::string& processName ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::vector<ProcessID> pids;
	std::vector<std::string> extensions = getEnvSplit( "PATHEXT" );

	HMODULE hPsapi = LoadLibrary( TEXT( "psapi.dll" ) );
	if ( !hPsapi )
		return pids;

	EnumProcesses_t EnumProcesses = (EnumProcesses_t)GetProcAddress( hPsapi, "EnumProcesses" );
	EnumProcessModules_t EnumProcessModules =
		(EnumProcessModules_t)GetProcAddress( hPsapi, "EnumProcessModules" );
	GetModuleBaseName_t GetModuleBaseName =
		(GetModuleBaseName_t)GetProcAddress( hPsapi, "GetModuleBaseNameA" );

	if ( !EnumProcesses || !EnumProcessModules || !GetModuleBaseName ) {
		FreeLibrary( hPsapi );
		eePRINTL( "EnumProcesses or EnumProcessModules or GetModuleBaseName failed" );
		return pids;
	}

	DWORD processIds[1024], cbNeeded;
	if ( !EnumProcesses( processIds, sizeof( processIds ), &cbNeeded ) ) {
		FreeLibrary( hPsapi );
		eePRINTL( "EnumProcesses failed" );
		return pids;
	}

	DWORD numProcesses = cbNeeded / sizeof( DWORD );

	for ( DWORD i = 0; i < numProcesses; ++i ) {
		if ( processIds[i] == 0 )
			continue;

		HANDLE hProcess =
			OpenProcess( PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processIds[i] );
		if ( hProcess ) {
			HMODULE hMod;
			DWORD cbNeededMod;
			if ( EnumProcessModules( hProcess, &hMod, sizeof( hMod ), &cbNeededMod ) ) {
				char szProcessName[MAX_PATH];
				if ( GetModuleBaseName( hProcess, hMod, szProcessName,
										sizeof( szProcessName ) / sizeof( char ) ) ) {
					std::string actualName( szProcessName, std::strlen( szProcessName ) );

					// Check if the process name matches the input name with or without extensions
					if ( actualName == processName ) {
						pids.push_back( processIds[i] );
					} else {
						for ( const auto& ext : extensions ) {
							std::string extName = processName + ext;
							if ( actualName == extName ) {
								pids.push_back( processIds[i] );
								break;
							}
						}
					}
				}
			}
			CloseHandle( hProcess );
		}
	}

	FreeLibrary( hPsapi );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID

	std::vector<ProcessID> pids;
	DIR* dir = opendir( "/proc" );
	if ( !dir ) {
		return pids;
	}

	struct dirent* entry;
	while ( ( entry = readdir( dir ) ) != NULL ) {
		if ( entry->d_type == DT_DIR && isdigit( entry->d_name[0] ) ) {
			std::string pidDir = "/proc/" + std::string( entry->d_name );
			std::string cmdPath = pidDir + "/comm";
			FILE* cmdFile = fopen( cmdPath.c_str(), "r" );
			if ( cmdFile ) {
				char cmdline[256];
				if ( fgets( cmdline, sizeof( cmdline ), cmdFile ) != NULL ) {
					cmdline[strcspn( cmdline, "\n" )] = 0; // Remove newline
					if ( processName == cmdline ) {
						pids.push_back( atoi( entry->d_name ) );
					}
				}
				fclose( cmdFile );
			}
		}
	}

	closedir( dir );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	std::vector<ProcessID> pids;

	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0 };
	size_t len;

	if ( sysctl( mib, 4, NULL, &len, NULL, 0 ) == -1 ) {
		return pids;
	}

	struct kinfo_proc* procs = (struct kinfo_proc*)malloc( len );
	if ( !procs ) {
		return pids;
	}

	if ( sysctl( mib, 4, procs, &len, NULL, 0 ) == -1 ) {
		free( procs );
		return pids;
	}

	int proc_count = len / sizeof( struct kinfo_proc );

	for ( int i = 0; i < proc_count; i++ ) {
		std::string name( procs[i].kp_proc.p_comm );
		if ( name == processName ) {
			pids.push_back( procs[i].kp_proc.p_pid );
		}
	}

	free( procs );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_BSD
	std::vector<ProcessID> pids;

	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
	size_t len;

	if ( sysctl( mib, 4, NULL, &len, NULL, 0 ) == -1 ) {
		return pids;
	}

	struct kinfo_proc* procs = (struct kinfo_proc*)malloc( len );
	if ( !procs ) {
		return pids;
	}

	if ( sysctl( mib, 4, procs, &len, NULL, 0 ) == -1 ) {
		free( procs );
		return pids;
	}

	int proc_count = len / sizeof( struct kinfo_proc );

	for ( int i = 0; i < proc_count; i++ ) {
		std::string name( procs[i].ki_comm );
		if ( name == processName ) {
			pids.push_back( procs[i].ki_pid );
		}
	}

	free( procs );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	std::vector<ProcessID> pids;
	int32 cookie = 0;
	team_info teamInfo;
	while ( get_next_team_info( &cookie, &teamInfo ) == B_OK ) {
		if ( std::string_view{ teamInfo.name } == std::string_view{ processName } )
			pids.push_back( teamInfo.team );
	}
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_IOS || EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	// Sandboxed: other processes are not visible.
	return {};
#else
#warning Platform not supported
	return {};
#endif
}

std::vector<std::pair<ProcessID, std::string>> Sys::listProcesses() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::vector<std::pair<ProcessID, std::string>> pids;
	std::vector<std::string> extensions = getEnvSplit( "PATHEXT" );

	HMODULE hPsapi = LoadLibrary( TEXT( "psapi.dll" ) );
	if ( !hPsapi )
		return pids;

	EnumProcesses_t EnumProcesses = (EnumProcesses_t)GetProcAddress( hPsapi, "EnumProcesses" );
	EnumProcessModules_t EnumProcessModules =
		(EnumProcessModules_t)GetProcAddress( hPsapi, "EnumProcessModules" );
	GetModuleBaseName_t GetModuleBaseName =
		(GetModuleBaseName_t)GetProcAddress( hPsapi, "GetModuleBaseNameA" );

	if ( !EnumProcesses || !EnumProcessModules || !GetModuleBaseName ) {
		FreeLibrary( hPsapi );
		eePRINTL( "EnumProcesses or EnumProcessModules or GetModuleBaseName failed" );
		return pids;
	}

	DWORD processIds[1024], cbNeeded;
	if ( !EnumProcesses( processIds, sizeof( processIds ), &cbNeeded ) ) {
		FreeLibrary( hPsapi );
		eePRINTL( "EnumProcesses failed" );
		return pids;
	}

	DWORD numProcesses = cbNeeded / sizeof( DWORD );
	pids.reserve( numProcesses );

	for ( DWORD i = 0; i < numProcesses; ++i ) {
		if ( processIds[i] == 0 )
			continue;

		HANDLE hProcess =
			OpenProcess( PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processIds[i] );
		if ( hProcess ) {
			HMODULE hMod;
			DWORD cbNeededMod;
			if ( EnumProcessModules( hProcess, &hMod, sizeof( hMod ), &cbNeededMod ) ) {
				char szProcessName[MAX_PATH];
				if ( GetModuleBaseName( hProcess, hMod, szProcessName,
										sizeof( szProcessName ) / sizeof( char ) ) ) {
					std::string actualName( szProcessName, std::strlen( szProcessName ) );
					pids.emplace_back( processIds[i], std::move( actualName ) );
				}
			}
			CloseHandle( hProcess );
		}
	}

	FreeLibrary( hPsapi );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID
	std::vector<std::pair<ProcessID, std::string>> pids;
	DIR* dir = opendir( "/proc" );
	if ( !dir ) {
		return pids;
	}

	struct dirent* entry;
	while ( ( entry = readdir( dir ) ) != NULL ) {
		if ( entry->d_type == DT_DIR && isdigit( entry->d_name[0] ) ) {
			std::string pidDir = "/proc/" + std::string( entry->d_name );
			std::string cmdPath = pidDir + "/comm";
			FILE* cmdFile = fopen( cmdPath.c_str(), "r" );
			if ( cmdFile ) {
				char cmdline[256];
				if ( fgets( cmdline, sizeof( cmdline ), cmdFile ) != NULL ) {
					cmdline[strcspn( cmdline, "\n" )] = 0; // Remove newline
					pids.emplace_back( atoi( entry->d_name ), std::string{ cmdline } );
				}
				fclose( cmdFile );
			}
		}
	}

	closedir( dir );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	std::vector<std::pair<ProcessID, std::string>> pids;

	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0 };
	size_t len;

	if ( sysctl( mib, 4, NULL, &len, NULL, 0 ) == -1 ) {
		return pids;
	}

	struct kinfo_proc* procs = (struct kinfo_proc*)malloc( len );
	if ( !procs ) {
		return pids;
	}

	if ( sysctl( mib, 4, procs, &len, NULL, 0 ) == -1 ) {
		free( procs );
		return pids;
	}

	int proc_count = len / sizeof( struct kinfo_proc );
	pids.reserve( proc_count );

	for ( int i = 0; i < proc_count; i++ ) {
		std::string name( procs[i].kp_proc.p_comm );
		pids.emplace_back( procs[i].kp_proc.p_pid, name );
	}

	free( procs );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_BSD
	std::vector<std::pair<ProcessID, std::string>> pids;

	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
	size_t len;

	if ( sysctl( mib, 4, NULL, &len, NULL, 0 ) == -1 ) {
		return pids;
	}

	struct kinfo_proc* procs = (struct kinfo_proc*)malloc( len );
	if ( !procs ) {
		return pids;
	}

	if ( sysctl( mib, 4, procs, &len, NULL, 0 ) == -1 ) {
		free( procs );
		return pids;
	}

	int proc_count = len / sizeof( struct kinfo_proc );
	pids.reserve( proc_count );

	for ( int i = 0; i < proc_count; i++ ) {
		std::string name( procs[i].ki_comm );
		pids.emplace_back( procs[i].ki_pid, name );
	}

	free( procs );
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	std::vector<std::pair<ProcessID, std::string>> pids;
	int32 cookie = 0;
	team_info teamInfo;
	while ( get_next_team_info( &cookie, &teamInfo ) == B_OK ) {
		pids.emplace_back( teamInfo.team, std::string{ teamInfo.name } );
	}
	return pids;
#elif EE_PLATFORM == EE_PLATFORM_IOS || EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	// Sandboxed: other processes are not visible.
	return {};
#else
#warning Platform not supported
	return {};
#endif
}

#pragma pack( push, 1 )

// Basic structure of the Shell Link Header (size = 76 bytes)
struct ShellLinkHeader {
	uint32_t headerSize;
	uint8_t guid[16];
	uint32_t linkFlags;
	uint32_t fileAttributes;
	uint64_t creationTime;
	uint64_t accessTime;
	uint64_t writeTime;
	uint32_t fileSize;
	uint32_t iconIndex;
	uint32_t showCommand;
	uint16_t hotKey;
	uint16_t reserved1;
	uint32_t reserved2;
	uint32_t reserved3;
};

#pragma pack( pop )

std::string Sys::getShortcutTarget( const std::string& lnkFilePath ) {
	if ( FileSystem::fileExtension( lnkFilePath ) != "lnk" )
		return "";

	std::vector<Uint8> data;
	FileSystem::fileGet( lnkFilePath, data );

	ShellLinkHeader* header = reinterpret_cast<ShellLinkHeader*>( data.data() );

	if ( header->headerSize != 76 )
		return "";

	size_t offset = sizeof( ShellLinkHeader );

	if ( header->linkFlags & 0x01 ) {
		uint16_t idListSize = *reinterpret_cast<uint16_t*>( &data[offset] );
		offset += 2 + idListSize; // Skip the IDList section
	}

	if ( header->linkFlags & 0x02 ) {
		uint32_t linkInfoSize = *reinterpret_cast<uint32_t*>( &data[offset] );

		if ( linkInfoSize > 0 ) {
			uint32_t localBasePathOffset = *reinterpret_cast<uint32_t*>( &data[offset + 16] );

			if ( localBasePathOffset != 0 && ( offset + localBasePathOffset ) < data.size() ) {
				std::string targetPath(
					reinterpret_cast<char*>( &data[offset + localBasePathOffset] ) );
				return targetPath;
			}
		}
	}

	return "";
}

std::string Sys::getUserDirectory() {
#ifdef _WIN32
	// On Windows, use USERPROFILE or HOMEDRIVE + HOMEPATH
	const char* userProfile = std::getenv( "USERPROFILE" );
	if ( userProfile ) {
		return std::string( userProfile );
	} else {
		// Fallback to HOMEDRIVE + HOMEPATH
		const char* homeDrive = std::getenv( "HOMEDRIVE" );
		const char* homePath = std::getenv( "HOMEPATH" );
		if ( homeDrive && homePath )
			return std::string( homeDrive ) + homePath;
	}
	return "";
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	return Window::Engine::instance()->getPlatformHelper()->getInternalStoragePath();
#else
	const char* home = std::getenv( "HOME" );
	return home ? home : "";
#endif
}

bool Sys::processHasChildren( ProcessID pid ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	HANDLE hSnapshot = CreateToolhelp32Snapshot( TH32CS_SNAPPROCESS, 0 );
	if ( hSnapshot == INVALID_HANDLE_VALUE ) {
		return false;
	}

	PROCESSENTRY32 pe32;
	pe32.dwSize = sizeof( PROCESSENTRY32 );

	if ( !Process32First( hSnapshot, &pe32 ) ) {
		CloseHandle( hSnapshot );
		return false;
	}

	do {
		if ( pe32.th32ParentProcessID == static_cast<DWORD>( pid ) ) {
			CloseHandle( hSnapshot );
			return true; // Found a child
		}
	} while ( Process32Next( hSnapshot, &pe32 ) );

	CloseHandle( hSnapshot );
	return false;
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_ANDROID
	DIR* dir = opendir( "/proc" );
	if ( !dir ) {
		return false;
	}

	struct dirent* entry;
	while ( ( entry = readdir( dir ) ) != nullptr ) {
		char* endptr;
		long tpid = strtol( entry->d_name, &endptr, 10 );
		if ( *endptr != '\0' || tpid <= 0 ) { // Skip if not a valid PID directory
			continue;
		}
		std::string status_path = std::string( "/proc/" ) + entry->d_name + "/status";
		std::ifstream status_file( status_path );
		if ( status_file.is_open() ) {
			std::string line;
			while ( std::getline( status_file, line ) ) {
				if ( line.rfind( "PPid:", 0 ) == 0 ) {
					try {
						long ppid = std::stol( line.substr( 5 ) );
						if ( ppid == (Int64)pid ) {
							closedir( dir );
							return true;
						}
					} catch ( const std::invalid_argument& ) {
					}
					break;
				}
			}
		}
	}

	closedir( dir );
	return false;
#elif EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	struct kinfo_proc* proc_list = nullptr;
	size_t proc_count = 0;
	int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
	int err;
	bool done = false;

	do {
		// First, call sysctl to get the size of the buffer needed
		if ( sysctl( mib, 3, nullptr, &proc_count, nullptr, 0 ) < 0 ) {
			return false;
		}

		// If a buffer was previously allocated, free it
		if ( proc_list ) {
			free( proc_list );
			proc_list = nullptr;
		}

		// Allocate the buffer
		proc_list = (struct kinfo_proc*)malloc( proc_count );
		if ( !proc_list ) {
			return false;
		}

		// Now, call sysctl again to populate the buffer
		err = sysctl( mib, 3, proc_list, &proc_count, nullptr, 0 );

		if ( err == 0 ) {
			done = true; // Success
		} else if ( errno == ENOMEM ) {
			// The process list grew; loop again to get the new size and re-allocate.
			err = 0;
		}
	} while ( err == 0 && !done );

	if ( err != 0 || !proc_list ) {
		if ( proc_list ) {
			free( proc_list );
		}
		return false;
	}

	size_t num_procs = proc_count / sizeof( struct kinfo_proc );
	for ( size_t i = 0; i < num_procs; i++ ) {
		pid_t ppid;
#if defined( __APPLE__ )
		ppid = proc_list[i].kp_eproc.e_ppid;
#else // FreeBSD
		ppid = proc_list[i].ki_ppid;
#endif
		if ( static_cast<ProcessID>( ppid ) == pid ) {
			free( proc_list );
			return true; // Found a child
		}
	}

	free( proc_list );
	return false;

#elif EE_PLATFORM == EE_PLATFORM_HAIKU
	int32 cookie = 0;
	team_info ti;
	while ( get_next_team_info( &cookie, &ti ) == B_OK ) {
		if ( static_cast<ProcessID>( ti.parent ) == pid ) {
			return true; // Found a child
		}
	}
	return false;
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	return false;
#else
#warning "Unsupported operating system: processHasChildren not implemented."
	return false; // To satisfy compiler, though #error should halt compilation.
#endif

	return false;
}

static bool _isOSUsingDarkColorScheme() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	// Checks the registry for the "AppsUseLightTheme" key.
	// 0 = Dark, 1 = Light. If key is missing (Win 7/8), default to Light (false).

	HKEY hKey;
	const wchar_t* subKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
	const wchar_t* valueName = L"AppsUseLightTheme";

	if ( RegOpenKeyExW( HKEY_CURRENT_USER, subKey, 0, KEY_READ, &hKey ) != ERROR_SUCCESS ) {
		return false;
	}

	DWORD value = 1; // Default to Light
	DWORD size = sizeof( DWORD );
	LSTATUS status = RegQueryValueExW( hKey, valueName, nullptr, nullptr,
									   reinterpret_cast<LPBYTE>( &value ), &size );

	RegCloseKey( hKey );

	if ( status == ERROR_SUCCESS ) {
		return ( value == 0 );
	}
	return false;

#elif EE_PLATFORM == EE_PLATFORM_IOS
	// Logic: [UIScreen.mainScreen.traitCollection userInterfaceStyle] == 2 (Dark)

	// 1. Get UIScreen Class
	Class uiScreenClass = objc_getClass( "UIScreen" );
	if ( !uiScreenClass )
		return false; // Should not happen on iOS

	// 2. Call [UIScreen mainScreen]
	// We must cast objc_msgSend to the correct function signature
	typedef id ( *MainScreenMethod )( Class, SEL );
	SEL mainScreenSel = sel_registerName( "mainScreen" );
	MainScreenMethod getMainScreen = (MainScreenMethod)objc_msgSend;
	id mainScreen = getMainScreen( uiScreenClass, mainScreenSel );
	if ( !mainScreen )
		return false;

	// 3. Call [screen traitCollection]
	typedef id ( *TraitCollectionMethod )( id, SEL );
	SEL traitCollectionSel = sel_registerName( "traitCollection" );
	TraitCollectionMethod getTraitCollection = (TraitCollectionMethod)objc_msgSend;
	id traits = getTraitCollection( mainScreen, traitCollectionSel );
	if ( !traits )
		return false;

	// 4. Call [traits userInterfaceStyle]
	// Return type is NSInteger (long)
	typedef long ( *UserInterfaceStyleMethod )( id, SEL );
	SEL styleSel = sel_registerName( "userInterfaceStyle" );
	UserInterfaceStyleMethod getStyle = (UserInterfaceStyleMethod)objc_msgSend;
	long style = getStyle( traits, styleSel );

	// 5. Check constants: UIUserInterfaceStyleLight = 1, UIUserInterfaceStyleDark = 2
	return ( style == 2 );

#elif EE_PLATFORM == EE_PLATFORM_MACOS
	// Checks global user preferences via CoreFoundation (C-API).
	// This avoids complex Obj-C Runtime casting and works in CLI apps / before UI init.
	// Key: "AppleInterfaceStyle". Value: "Dark" (exists) or null (Light).

	bool isDark = false;
	CFStringRef key = CFSTR( "AppleInterfaceStyle" );
	CFPropertyListRef propertyValue =
		CFPreferencesCopyAppValue( key, kCFPreferencesAnyApplication );

	if ( propertyValue ) {
		if ( CFGetTypeID( propertyValue ) == CFStringGetTypeID() ) {
			CFStringRef style = static_cast<CFStringRef>( propertyValue );
			// Check if string contains "Dark"
			if ( CFStringCompare( style, CFSTR( "Dark" ), 0 ) == kCFCompareEqualTo ) {
				isDark = true;
			}
		}
		CFRelease( propertyValue );
	}
	return isDark;
#elif EE_PLATFORM == EE_PLATFORM_ANDROID
	// Logic: ActivityThread.currentApplication().getResources().getConfiguration().uiMode

	// 1. Retrieve the environment from your engine
	void* rawEnv = Window::Engine::instance()->getPlatformHelper()->getJNIEnv();
	if ( !rawEnv )
		return false;

	// Cast void* to JNIEnv*
	JNIEnv* env = static_cast<JNIEnv*>( rawEnv );

	bool isDark = false;

	// 2. Reflection to get the Application Context without passing it as an argument
	// Note: We use the hidden class "android.app.ActivityThread" to get the current app.
	jclass activityThreadCls = env->FindClass( "android/app/ActivityThread" );

	if ( activityThreadCls ) {
		jmethodID currentAppMethod = env->GetStaticMethodID(
			activityThreadCls, "currentApplication", "()Landroid/app/Application;" );

		if ( currentAppMethod ) {
			jobject context = env->CallStaticObjectMethod( activityThreadCls, currentAppMethod );

			if ( context ) {
				// 3. context.getResources()
				jclass contextCls = env->GetObjectClass( context );
				jmethodID getResMethod = env->GetMethodID( contextCls, "getResources",
														   "()Landroid/content/res/Resources;" );
				jobject resources = env->CallObjectMethod( context, getResMethod );

				if ( resources ) {
					// 4. resources.getConfiguration()
					jclass resCls = env->GetObjectClass( resources );
					jmethodID getConfigMethod = env->GetMethodID(
						resCls, "getConfiguration", "()Landroid/content/res/Configuration;" );
					jobject config = env->CallObjectMethod( resources, getConfigMethod );

					if ( config ) {
						// 5. config.uiMode & UI_MODE_NIGHT_MASK
						jclass configCls = env->GetObjectClass( config );
						jfieldID uiModeField = env->GetFieldID( configCls, "uiMode", "I" );
						int uiMode = env->GetIntField( config, uiModeField );

						// UI_MODE_NIGHT_MASK (0x30) check against UI_MODE_NIGHT_YES (0x20)
						if ( ( uiMode & 0x30 ) == 0x20 ) {
							isDark = true;
						}

						// Cleanup local references to avoid JNI table overflow
						env->DeleteLocalRef( config );
						env->DeleteLocalRef( configCls );
					}
					env->DeleteLocalRef( resources );
					env->DeleteLocalRef( resCls );
				}
				env->DeleteLocalRef( context );
				env->DeleteLocalRef( contextCls );
			}
		}
		env->DeleteLocalRef( activityThreadCls );
	}

	// Safety: Clear any exceptions if something wasn't found (e.g. old Android versions)
	if ( env->ExceptionCheck() ) {
		env->ExceptionClear();
	}

	return isDark;

#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	// Helper to parse INI-style files robustly
	auto checkFileForDarkTheme = [&]( const std::string& path, const std::string& key ) -> bool {
		if ( access( path.c_str(), R_OK ) != 0 )
			return false;

		std::ifstream file( path );
		std::string line;
		while ( std::getline( file, line ) ) {
			// 1. Trim leading whitespace (handle indented keys)
			size_t keyStart = line.find_first_not_of( " \t" );
			if ( keyStart == std::string::npos )
				continue; // Empty line

			// 2. Skip comments
			if ( line[keyStart] == '#' || line[keyStart] == ';' )
				continue;

			// 3. Check if the line starts specifically with our key
			if ( line.compare( keyStart, key.length(), key ) == 0 ) {
				// 4. Look for '=' after the key
				size_t afterKeyIndex = keyStart + key.length();
				size_t eqPos = line.find( '=', afterKeyIndex );

				if ( eqPos != std::string::npos ) {
					// 5. strict check: ensure only whitespace exists between key and '='
					// This prevents "Color" matching "ColorScheme" or "gtk-theme" matching
					// "gtk-theme-backup"
					bool isValidKey = true;
					for ( size_t i = afterKeyIndex; i < eqPos; ++i ) {
						if ( line[i] != ' ' && line[i] != '\t' ) {
							isValidKey = false;
							break;
						}
					}

					if ( isValidKey ) {
						std::string value = line.substr( eqPos + 1 );
						value = String::toLower( value );
						if ( value.find( "dark" ) != std::string::npos ) {
							return true;
						}
					}
				}
			}
		}
		return false;
	};

	// 1. Check Environment Variables (GTK_THEME overrides config files)
	const char* gtkTheme = std::getenv( "GTK_THEME" );
	if ( gtkTheme ) {
		std::string theme( gtkTheme );
		theme = String::toLower( theme );
		if ( theme.find( "dark" ) != std::string::npos )
			return true;
	}

	const char* home = std::getenv( "HOME" );
	if ( !home )
		return false;
	std::string homeStr( home );

	// 2. KDE Plasma
	if ( checkFileForDarkTheme( homeStr + "/.config/kdeglobals", "ColorScheme" ) ) {
		return true;
	}

	// 3. GTK 3/4 (Gnome, XFCE, Mate, Cinnamon)
	if ( checkFileForDarkTheme( homeStr + "/.config/gtk-3.0/settings.ini", "gtk-theme-name" ) ) {
		return true;
	}
	if ( checkFileForDarkTheme( homeStr + "/.config/gtk-4.0/settings.ini", "gtk-theme-name" ) ) {
		return true;
	}

	return false; // Default to light
#elif EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	// Executes JavaScript: window.matchMedia('(prefers-color-scheme: dark)').matches
	return EM_ASM_INT( {
			   // EM_ASM stringifies C/C++ preprocessing tokens. JavaScript's !== is split into
			   // "!= =" and becomes invalid, so use != for this typeof string comparison.
			   if ( typeof window != 'undefined' && window.matchMedia ) {
				   return window.matchMedia( '(prefers-color-scheme: dark)' ).matches ? 1 : 0;
			   }
			   return 0;
		   } ) != 0;
#else
	return true; // Any other OS default to dark
#endif
}

bool Sys::isOSUsingDarkColorScheme( bool allowUsingCached ) {
	static bool isUsingDarkColorScheme = _isOSUsingDarkColorScheme();
	if ( allowUsingCached )
		return isUsingDarkColorScheme;
	isUsingDarkColorScheme = _isOSUsingDarkColorScheme();
	return isUsingDarkColorScheme;
}

}} // namespace EE::System
