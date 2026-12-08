#include <eepp/core/string.hpp>
#include <eepp/system/appprofile.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <filesystem>

namespace EE::System {

std::string AppProfile::customPath( std::string_view portableDirectory,
									const std::string& environment, const std::string& profile,
									bool portable ) {
	if ( !profile.empty() )
		return profile;
	auto environmentPath = Sys::getEnv( environment );
	if ( !environmentPath.empty() )
		return environmentPath;
	auto appPath = Sys::getProcessPath();
	if ( portable || FileSystem::fileExists( appPath + "portable_mode.txt" ) )
		return appPath.append( portableDirectory );
	return {};
}

bool AppProfile::ensureDirectory( std::string& path ) {
	if ( path.empty() )
		return false;
	if ( !FileSystem::isDirectory( path ) ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		const std::filesystem::path nativePath( String::fromUtf8( path ).toWideString() );
#else
		const std::filesystem::path nativePath( path );
#endif
		std::error_code error;
		std::filesystem::create_directories( nativePath, error );
		if ( error )
			return false;
	}
	// UIApplication can change the working directory after the configuration is loaded.
	auto absolutePath = FileSystem::getRealPath( path );
	if ( !absolutePath.empty() )
		path = std::move( absolutePath );
	FileSystem::dirAddSlashAtEnd( path );
	return true;
}

} // namespace EE::System
