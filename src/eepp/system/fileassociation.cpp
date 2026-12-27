#include <eepp/system/fileassociation.hpp>

#include <algorithm>
#include <cctype>
#include <eepp/core/string.hpp>
#include <eepp/system/applications.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/process.hpp>
#include <eepp/system/sys.hpp>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

#if EE_PLATFORM == EE_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shellapi.h>
#include <shlobj.h>
#elif EE_PLATFORM == EE_PLATFORM_MACOS
#include <CoreServices/CoreServices.h>
#endif

#if EE_PLATFORM == EE_PLATFORM_MACOS
extern "C" CFStringRef eeppFileAssociationTypeIdentifierForExtension( const char* extension );
#endif

namespace EE::System {

namespace {

static std::vector<std::string> normalizeExtensions( const std::vector<std::string>& extensions ) {
	std::vector<std::string> normalized;
	normalized.reserve( extensions.size() );
	for ( const auto& extension : extensions ) {
		auto value = FileAssociation::normalizeExtension( extension );
		if ( !value.empty() )
			normalized.emplace_back( std::move( value ) );
	}
	std::sort( normalized.begin(), normalized.end() );
	normalized.erase( std::unique( normalized.begin(), normalized.end() ), normalized.end() );
	return normalized;
}

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD

static bool isValidMimeType( std::string_view type ) {
	const auto slash = type.find( '/' );
	if ( slash == std::string_view::npos || slash == 0 || slash + 1 == type.size() )
		return false;
	for ( size_t i = 0; i < type.size(); ++i ) {
		const unsigned char c = type[i];
		if ( i != slash &&
			 !( ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ) || ( c >= '0' && c <= '9' ) ||
				std::string_view( "!#$&^_.+-" ).find( c ) != std::string_view::npos ) )
			return false;
	}
	return true;
}

static bool normalizeMimeTypes( const std::vector<std::string>& types,
								std::vector<std::string>& normalized ) {
	normalized.reserve( types.size() );
	for ( const auto& type : types ) {
		if ( !isValidMimeType( type ) )
			return false;
		normalized.emplace_back( String::toLower( type ) );
	}
	std::sort( normalized.begin(), normalized.end() );
	normalized.erase( std::unique( normalized.begin(), normalized.end() ), normalized.end() );
	return true;
}

static std::string applicationSlug( std::string_view id ) {
	std::string slug;
	slug.reserve( id.size() );
	for ( unsigned char character : id ) {
		if ( std::isalnum( character ) )
			slug += static_cast<char>( std::tolower( character ) );
		else if ( slug.empty() || slug.back() != '-' )
			slug += '-';
	}
	while ( !slug.empty() && slug.back() == '-' )
		slug.pop_back();
	return slug.empty() ? "application" : slug;
}

static std::string xdgConfigHome() {
	auto path = Sys::getEnv( "XDG_CONFIG_HOME" );
	if ( path.empty() ) {
		path = Sys::getUserDirectory();
		FileSystem::dirAddSlashAtEnd( path );
		path += ".config";
	}
	FileSystem::dirRemoveSlashAtEnd( path );
	return path;
}

static std::string desktopEntryName( const FileAssociationApplication& application ) {
	return applicationSlug( application.id ) + ".desktop";
}

static std::string desktopEntryPath( const FileAssociationApplication& application ) {
	return Sys::getDataPath() + "/applications/" + desktopEntryName( application );
}

static std::string mimePackagePath( const FileAssociationApplication& application ) {
	return Sys::getDataPath() + "/mime/packages/" + applicationSlug( application.id ) + ".xml";
}

static std::string desktopEscape( std::string_view value ) {
	std::string escaped;
	escaped.reserve( value.size() + 8 );
	for ( char character : value ) {
		switch ( character ) {
			case '\\':
			case '"':
			case '`':
			case '$':
				escaped += '\\';
				[[fallthrough]];
			default:
				escaped += character;
		}
	}
	return escaped;
}

static std::string desktopExecPath( std::string_view path ) {
	if ( path.find_first_of( " \t\n\"'\\><~|&;$*?#()`" ) == std::string_view::npos )
		return std::string( path );
	auto environment = Sys::which( "env" );
	if ( environment.empty() )
		environment = "env";
	return environment + " \"" + desktopEscape( path ) + '"';
}

static std::string xmlEscape( std::string_view value ) {
	std::string escaped;
	escaped.reserve( value.size() );
	for ( char character : value ) {
		switch ( character ) {
			case '&':
				escaped += "&amp;";
				break;
			case '<':
				escaped += "&lt;";
				break;
			case '>':
				escaped += "&gt;";
				break;
			case '"':
				escaped += "&quot;";
				break;
			default:
				escaped += character;
		}
	}
	return escaped;
}

static std::vector<std::string> desktopValues( const FileAssociationApplication& application,
											   std::string_view key ) {
	std::string contents;
	if ( !FileSystem::fileGet( desktopEntryPath( application ), contents ) )
		return {};
	auto position = contents.find( key );
	if ( position == std::string::npos )
		return {};
	position += key.size();
	auto end = contents.find( '\n', position );
	return String::split( contents.substr( position, end - position ), ';' );
}

static std::vector<std::string> desktopExtensions( const FileAssociationApplication& application ) {
	return normalizeExtensions( desktopValues( application, "X-EEPP-File-Extensions=" ) );
}

static std::vector<std::string> desktopMimeTypes( const FileAssociationApplication& application ) {
	std::vector<std::string> types;
	if ( !normalizeMimeTypes( desktopValues( application, "X-EEPP-Mime-Types=" ), types ) )
		types.clear();
	return types;
}

static bool desktopEntryVisible( const FileAssociationApplication& application ) {
	std::string contents;
	if ( !FileSystem::fileGet( desktopEntryPath( application ), contents ) )
		return false;
	return contents.find( "NoDisplay=false" ) != std::string::npos;
}

static void loadMimeGlobs( const std::string& path, const std::unordered_set<std::string>& wanted,
						   std::unordered_map<std::string, std::pair<int, std::string>>& types ) {
	std::string contents;
	if ( !FileSystem::fileGet( path, contents ) )
		return;
	for ( const auto& line : String::split( contents, '\n' ) ) {
		if ( line.empty() || line[0] == '#' )
			continue;
		auto fields = String::split( line, ':' );
		if ( fields.size() < 2 )
			continue;
		int weight = 50;
		std::string mime;
		std::string glob;
		if ( fields.size() >= 3 ) {
			Int32 parsedWeight = weight;
			String::fromString( parsedWeight, fields[0] );
			weight = parsedWeight;
			mime = fields[1];
			glob = fields[2];
		} else {
			mime = fields[0];
			glob = fields[1];
		}
		if ( !String::startsWith( glob, "*." ) )
			continue;
		auto extension = FileAssociation::normalizeExtension( glob.substr( 2 ) );
		if ( extension.empty() || !wanted.contains( extension ) )
			continue;
		auto found = types.find( extension );
		if ( found == types.end() || found->second.first < weight )
			types[extension] = { weight, std::move( mime ) };
	}
}

static std::unordered_map<std::string, std::string>
mimeTypesForExtensions( const std::vector<std::string>& extensions,
						const FileAssociationApplication& application ) {
	if ( extensions.empty() )
		return {};
	std::unordered_set<std::string> wanted( extensions.begin(), extensions.end() );
	std::unordered_map<std::string, std::pair<int, std::string>> weightedTypes;
	for ( const auto& directory : Sys::getDataSearchPaths() ) {
		loadMimeGlobs( directory + "/mime/globs2", wanted, weightedTypes );
		loadMimeGlobs( directory + "/mime/globs", wanted, weightedTypes );
	}

	std::unordered_map<std::string, std::string> types;
	types.reserve( extensions.size() );
	const auto slug = applicationSlug( application.id );
	for ( const auto& extension : extensions ) {
		auto found = weightedTypes.find( extension );
		types[extension] = found != weightedTypes.end()
							   ? std::move( found->second.second )
							   : "application/x-" + slug + '-' + applicationSlug( extension );
	}
	return types;
}

static bool runDatabaseUpdate( const std::string& command, const std::string& directory ) {
	auto executable = Sys::which( command );
	if ( executable.empty() )
		return true;
	Process process;
	if ( !process.create( executable, std::vector<std::string>{ directory },
						  Process::getDefaultOptions() ) )
		return false;
	// Its warnings are discarded, but have to be read: it would never end with a full pipe.
	process.startAsyncRead();
	int exitCode = -1;
	return process.join( &exitCode ) && exitCode == 0;
}

static bool writeFileIfChanged( const std::string& path, const std::string& contents,
								bool& changed ) {
	std::string current;
	if ( FileSystem::fileExists( path ) ) {
		if ( !FileSystem::fileGet( path, current ) )
			return false;
		if ( current == contents )
			return true;
	}
	if ( !FileSystem::fileWrite( path, contents ) )
		return false;
	changed = true;
	return true;
}

static bool removeFileIfExists( const std::string& path, bool& changed ) {
	if ( !FileSystem::fileExists( path ) )
		return true;
	if ( !FileSystem::fileRemove( path ) )
		return false;
	changed = true;
	return true;
}

static void updateMimeAppsSection( std::vector<std::string>& lines, std::string_view sectionName,
								   const std::unordered_set<std::string>& selected,
								   const std::unordered_set<std::string>& removed,
								   std::string_view desktopName, bool addSelected ) {
	const std::string header = '[' + std::string( sectionName ) + ']';
	auto section = std::find( lines.begin(), lines.end(), header );
	if ( section == lines.end() ) {
		if ( !addSelected || selected.empty() )
			return;
		if ( !lines.empty() && !lines.back().empty() )
			lines.emplace_back();
		lines.emplace_back( header );
		section = std::prev( lines.end() );
	}

	auto sectionEnd =
		std::find_if( std::next( section ), lines.end(), []( const std::string& line ) {
			return line.size() >= 2 && line.front() == '[' && line.back() == ']';
		} );
	std::unordered_set<std::string> found;
	for ( auto line = std::next( section ); line != sectionEnd; ) {
		const auto separator = line->find( '=' );
		if ( separator == std::string::npos ) {
			++line;
			continue;
		}
		const auto mime = line->substr( 0, separator );
		const bool isSelected = selected.contains( mime );
		if ( !isSelected && !removed.contains( mime ) ) {
			++line;
			continue;
		}
		found.emplace( mime );
		auto applications = String::split( line->substr( separator + 1 ), ';' );
		applications.erase( std::remove( applications.begin(), applications.end(), desktopName ),
							applications.end() );
		if ( addSelected && isSelected )
			applications.insert( applications.begin(), std::string( desktopName ) );
		if ( applications.empty() ) {
			line = lines.erase( line );
			sectionEnd = std::find_if( line, lines.end(), []( const std::string& value ) {
				return value.size() >= 2 && value.front() == '[' && value.back() == ']';
			} );
			continue;
		}
		*line = mime + '=';
		for ( const auto& application : applications )
			*line += application + ';';
		++line;
	}

	if ( addSelected ) {
		std::vector<std::string> missing;
		for ( const auto& mime : selected ) {
			if ( !found.contains( mime ) )
				missing.emplace_back( mime );
		}
		std::sort( missing.begin(), missing.end() );
		for ( const auto& mime : missing ) {
			sectionEnd = lines.insert( sectionEnd, mime + '=' + std::string( desktopName ) + ';' );
			++sectionEnd;
		}
	}
}

static bool updateMimeAppsFile( const std::string& path,
								const std::unordered_set<std::string>& selected,
								const std::unordered_set<std::string>& removed,
								std::string_view desktopName, std::string& error ) {
	std::string contents;
	if ( FileSystem::fileExists( path ) && !FileSystem::fileGet( path, contents ) ) {
		error = "Could not read the XDG MIME application preferences.";
		return false;
	}
	auto lines = String::split( contents, '\n', true );
	if ( lines.size() == 1 && lines.front().empty() )
		lines.clear();
	updateMimeAppsSection( lines, "Default Applications", selected, removed, desktopName, true );
	updateMimeAppsSection( lines, "Added Associations", selected, removed, desktopName, true );
	updateMimeAppsSection( lines, "Removed Associations", selected, removed, desktopName, false );
	auto updated = String::join( lines, '\n' );
	if ( !updated.empty() && updated.back() != '\n' )
		updated += '\n';
	if ( updated == contents )
		return true;
	if ( !FileSystem::fileWrite( path, updated ) ) {
		error = "Could not write the XDG MIME application preferences.";
		return false;
	}
	return true;
}

static bool updateMimeAppsRegistration( const std::string& desktopName,
										const std::unordered_set<std::string>& selected,
										const std::unordered_set<std::string>& removed,
										std::string& error ) {
	const auto configHome = xdgConfigHome();
	if ( !FileSystem::isDirectory( configHome ) && !FileSystem::makeDir( configHome, true ) ) {
		error = "Could not create the XDG configuration directory.";
		return false;
	}
	std::vector<std::string> paths{ configHome + "/mimeapps.list" };
	for ( auto desktop : String::split( Sys::getEnv( "XDG_CURRENT_DESKTOP" ), ':' ) ) {
		String::toLowerInPlace( desktop );
		if ( !desktop.empty() && desktop.find_first_of( "/\\" ) == std::string::npos )
			paths.emplace_back( configHome + '/' + desktop + "-mimeapps.list" );
	}
	const auto legacyPath = Sys::getDataPath() + "/applications/mimeapps.list";
	if ( FileSystem::fileExists( legacyPath ) )
		paths.emplace_back( legacyPath );
	std::sort( paths.begin(), paths.end() );
	paths.erase( std::unique( paths.begin(), paths.end() ), paths.end() );
	for ( const auto& path : paths ) {
		if ( !updateMimeAppsFile( path, selected, removed, desktopName, error ) ) {
			// Earlier files may already have changed even when a later write fails.
			Applications::invalidateCache();
			return false;
		}
	}
	Applications::invalidateCache();
	return true;
}

static bool writeXdgRegistration( const FileAssociationApplication& application,
								  const std::vector<std::string>& extensions,
								  const std::vector<std::string>& directMimeTypes, bool visible,
								  std::string& error ) {
	const auto previousExtensions = desktopExtensions( application );
	const auto previousDirectMimeTypes = desktopMimeTypes( application );
	const auto dataHome = Sys::getDataPath();
	const auto applicationsDirectory = dataHome + "/applications";
	const auto mimeDirectory = dataHome + "/mime";
	const auto packageDirectory = mimeDirectory + "/packages";
	if ( ( !FileSystem::isDirectory( applicationsDirectory ) &&
		   !FileSystem::makeDir( applicationsDirectory, true ) ) ||
		 ( !FileSystem::isDirectory( packageDirectory ) &&
		   !FileSystem::makeDir( packageDirectory, true ) ) ) {
		error = "Could not create the XDG application directories.";
		return false;
	}

	const auto previousMimeTypes = mimeTypesForExtensions( previousExtensions, application );
	const auto mimeTypes = mimeTypesForExtensions( extensions, application );
	std::unordered_set<std::string> selectedMimeTypes( directMimeTypes.begin(),
													   directMimeTypes.end() );
	std::string package =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		"<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n";
	const auto slug = applicationSlug( application.id );
	bool hasCustomMimeTypes = false;
	for ( const auto& extension : extensions ) {
		const auto& mime = mimeTypes.at( extension );
		selectedMimeTypes.insert( mime );
		if ( !String::startsWith( mime, "application/x-" + slug + '-' ) )
			continue;
		hasCustomMimeTypes = true;
		package += "  <mime-type type=\"" + mime + "\">\n";
		package += "    <comment>" + xmlEscape( application.name ) + " " + extension +
				   " document</comment>\n";
		package += "    <glob pattern=\"*." + extension + "\"/>\n";
		package += "  </mime-type>\n";
	}
	package += "</mime-info>\n";
	const auto packagePath = mimePackagePath( application );
	bool mimeDatabaseChanged = false;
	if ( hasCustomMimeTypes ) {
		if ( !writeFileIfChanged( packagePath, package, mimeDatabaseChanged ) ) {
			error = "Could not write the XDG MIME package.";
			return false;
		}
	} else if ( !removeFileIfExists( packagePath, mimeDatabaseChanged ) ) {
		error = "Could not remove the obsolete XDG MIME package.";
		return false;
	}

	const auto desktopPath = desktopEntryPath( application );
	bool desktopDatabaseChanged = false;
	if ( extensions.empty() && directMimeTypes.empty() && !visible ) {
		if ( !removeFileIfExists( desktopPath, desktopDatabaseChanged ) ) {
			error = "Could not remove the XDG desktop entry.";
			return false;
		}
	} else {
		std::vector<std::string> sortedMimeTypes( selectedMimeTypes.begin(),
												  selectedMimeTypes.end() );
		std::sort( sortedMimeTypes.begin(), sortedMimeTypes.end() );
		std::string desktop = "[Desktop Entry]\nType=Application\nVersion=1.0\n";
		desktop += "Name=" + desktopEscape( application.name ) + "\n";
		desktop += "Comment=Open files with " + desktopEscape( application.name ) + "\n";
		desktop += "Exec=" + desktopExecPath( application.executablePath ) + " %F\n";
		desktop += "TryExec=" + application.executablePath + "\n";
		if ( !application.iconPath.empty() )
			desktop += "Icon=" + application.iconPath + "\n";
		desktop += "Terminal=false\nCategories=Utility;\n";
		desktop += std::string( "NoDisplay=" ) + ( visible ? "false\n" : "true\n" );
		desktop += "MimeType=";
		for ( const auto& mime : sortedMimeTypes )
			desktop += mime + ';';
		desktop += "\nX-EEPP-File-Extensions=";
		for ( const auto& extension : extensions )
			desktop += extension + ';';
		desktop += "\nX-EEPP-Mime-Types=";
		for ( const auto& mime : directMimeTypes )
			desktop += mime + ';';
		desktop += '\n';
		if ( !writeFileIfChanged( desktopPath, desktop, desktopDatabaseChanged ) ) {
			error = "Could not write the XDG desktop entry.";
			return false;
		}
	}

	if ( ( mimeDatabaseChanged && !runDatabaseUpdate( "update-mime-database", mimeDirectory ) ) ||
		 ( desktopDatabaseChanged &&
		   !runDatabaseUpdate( "update-desktop-database", applicationsDirectory ) ) ) {
		error = "The XDG registration was written, but a desktop database update failed.";
		return false;
	}
	std::unordered_set<std::string> removedMimeTypes;
	for ( const auto& [extension, mime] : previousMimeTypes ) {
		if ( !selectedMimeTypes.contains( mime ) )
			removedMimeTypes.emplace( mime );
	}
	for ( const auto& mime : previousDirectMimeTypes ) {
		if ( !selectedMimeTypes.contains( mime ) )
			removedMimeTypes.emplace( mime );
	}
	if ( !updateMimeAppsRegistration( desktopEntryName( application ), selectedMimeTypes,
									  removedMimeTypes, error ) )
		return false;
	return true;
}

#elif EE_PLATFORM == EE_PLATFORM_WIN

static std::wstring toWide( std::string_view value ) {
	return String::fromUtf8( std::string( value ) ).toWideString();
}

static bool setRegistryString( HKEY root, const std::wstring& key, const wchar_t* valueName,
							   const std::wstring& value, std::string& error ) {
	HKEY handle = nullptr;
	auto status = RegCreateKeyExW( root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr,
								   &handle, nullptr );
	if ( status != ERROR_SUCCESS ) {
		error = "Could not create a registry key (error " + std::to_string( status ) + ").";
		return false;
	}
	status = RegSetValueExW( handle, valueName, 0, REG_SZ,
							 reinterpret_cast<const BYTE*>( value.c_str() ),
							 static_cast<DWORD>( ( value.size() + 1 ) * sizeof( wchar_t ) ) );
	RegCloseKey( handle );
	if ( status != ERROR_SUCCESS ) {
		error = "Could not write a registry value (error " + std::to_string( status ) + ").";
		return false;
	}
	return true;
}

static bool registryValueExists( const std::wstring& key, const std::wstring& valueName ) {
	HKEY handle = nullptr;
	if ( RegOpenKeyExW( HKEY_CURRENT_USER, key.c_str(), 0, KEY_QUERY_VALUE, &handle ) !=
		 ERROR_SUCCESS )
		return false;
	const auto status =
		RegQueryValueExW( handle, valueName.c_str(), nullptr, nullptr, nullptr, nullptr );
	RegCloseKey( handle );
	return status == ERROR_SUCCESS;
}

static bool registryCommandEquals( const std::wstring& key, const std::wstring& expected ) {
	// Include space for a missing terminator, which RegGetValueW adds on read.
	std::wstring value( expected.size() + 1, L'\0' );
	DWORD size = static_cast<DWORD>( value.size() * sizeof( wchar_t ) );
	return RegGetValueW( HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr,
						 value.data(), &size ) == ERROR_SUCCESS &&
		   size == value.size() * sizeof( wchar_t ) && value.back() == L'\0' &&
		   value.compare( 0, expected.size(), expected ) == 0;
}

static bool deleteRegistryValue( const std::wstring& key, const std::wstring& valueName,
								 std::string& error ) {
	HKEY handle = nullptr;
	if ( RegOpenKeyExW( HKEY_CURRENT_USER, key.c_str(), 0, KEY_SET_VALUE, &handle ) !=
		 ERROR_SUCCESS )
		return true;
	const auto status = RegDeleteValueW( handle, valueName.c_str() );
	RegCloseKey( handle );
	if ( status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND ) {
		error = "Could not remove a registry value (error " + std::to_string( status ) + ").";
		return false;
	}
	return true;
}

static bool deleteRegistryTree( const std::wstring& key, std::string& error ) {
	const auto status = RegDeleteTreeW( HKEY_CURRENT_USER, key.c_str() );
	if ( status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND ||
		 status == ERROR_PATH_NOT_FOUND )
		return true;
	error = "Could not remove a registry key (error " + std::to_string( status ) + ").";
	return false;
}

struct ShellContextMenuVerb {
	const wchar_t* keyPrefix;
	const wchar_t* argument;
	bool multiSelect;

	static bool validId( const std::string& id ) {
		return !id.empty() && id.find_first_of( "\\/" ) == std::string::npos &&
			   id.find( '\0' ) == std::string::npos;
	}

	std::wstring command( const std::wstring& executable ) const {
		return L"\"" + executable + L"\" " + argument;
	}
};

static constexpr ShellContextMenuVerb shellContextMenuVerbs[] = {
	{ L"Software\\Classes\\*\\shell\\", L"\"%1\"", true },
	{ L"Software\\Classes\\Directory\\shell\\", L"\"%V\"", true },
	{ L"Software\\Classes\\Directory\\Background\\shell\\", L"\"%V\"", false },
};

#elif EE_PLATFORM == EE_PLATFORM_MACOS

class CFRef {
  public:
	explicit CFRef( CFTypeRef value = nullptr ) : mValue( value ) {}
	~CFRef() {
		if ( mValue )
			CFRelease( mValue );
	}
	CFRef( const CFRef& ) = delete;
	CFRef& operator=( const CFRef& ) = delete;
	CFTypeRef get() const { return mValue; }

  private:
	CFTypeRef mValue;
};

static CFStringRef cfString( const std::string& value ) {
	return CFStringCreateWithCString( kCFAllocatorDefault, value.c_str(), kCFStringEncodingUTF8 );
}

static CFStringRef typeForExtension( const std::string& extension ) {
	return eeppFileAssociationTypeIdentifierForExtension( extension.c_str() );
}

static CFStringRef applicationIdentifier( const FileAssociationApplication& application ) {
	/* Launch Services uses the bundle identifier from the registered bundle. The cross-platform
	 * application id is not necessarily that identifier (ecode, for example, uses ensoft.dev in
	 * its macOS Info.plist). Prefer the bundle metadata when this process is running from a bundle,
	 * and retain the supplied id as a fallback for non-bundled callers. */
	if ( auto* bundle = CFBundleGetMainBundle() ) {
		if ( auto identifier = CFBundleGetIdentifier( bundle ) )
			return static_cast<CFStringRef>( CFRetain( identifier ) );
	}
	return cfString( application.id );
}

#endif

} // namespace

FileAssociation::FileAssociation( FileAssociationApplication application ) :
	mApplication( std::move( application ) ) {}

bool FileAssociation::isSupported() {
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	return true;
#else
	return false;
#endif
}

bool FileAssociation::supportsDesktopEntries() {
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	return true;
#else
	return false;
#endif
}

bool FileAssociation::supportsShellContextMenu() {
	return EE_PLATFORM == EE_PLATFORM_WIN;
}

bool FileAssociation::supportsMimeTypes() {
	return supportsDesktopEntries();
}

FileAssociation::DefaultResult
FileAssociation::setDefaultApplication( const Application& application, std::string_view extension,
										const std::string& mimeType, std::string& error ) {
	error.clear();
	if ( application.id.empty() ) {
		error = "No installed application was selected.";
		return DefaultResult::Failed;
	}
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	(void)extension;
	if ( !isValidMimeType( mimeType ) ||
		 std::any_of( application.id.begin(), application.id.end(),
					  []( unsigned char c ) { return c < ' ' || c == 127; } ) ||
		 application.id.find_first_of( "/\\\r\n;=" ) != std::string::npos ||
		 !String::endsWith( application.id, ".desktop" ) ) {
		error = "A valid MIME type and installed desktop application id are required.";
		return DefaultResult::Failed;
	}
	bool installed = false;
	for ( const auto& directory : Sys::getDataSearchPaths() ) {
		if ( FileSystem::fileExists( directory + "/applications/" + application.id ) ) {
			installed = true;
			break;
		}
	}
	if ( !installed ) {
		error = "The selected desktop application is no longer installed.";
		return DefaultResult::Failed;
	}
	// Keep Exec, arguments, terminal handling and icons in the original desktop entry.
	return updateMimeAppsRegistration( application.id, { mimeType }, {}, error )
			   ? DefaultResult::Applied
			   : DefaultResult::Failed;
#elif EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS
	(void)mimeType;
	const auto normalized = normalizeExtension( extension );
	if ( normalized.empty() ) {
		error = "A valid filename extension is required.";
		return DefaultResult::Failed;
	}
#if EE_PLATFORM == EE_PLATFORM_WIN
	// Windows protects UserChoice. Neither registry registration nor SHOpenWithDialog can
	// silently set the default on Windows 10+. Let the user finish in the supported settings UI.
	const auto apartment = CoInitializeEx( nullptr, COINIT_APARTMENTTHREADED );
	if ( FAILED( apartment ) && apartment != RPC_E_CHANGED_MODE ) {
		error = "Could not initialize the Windows Shell.";
		return DefaultResult::Failed;
	}
	SHELLEXECUTEINFOW settings{};
	settings.cbSize = sizeof( settings );
	settings.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
	settings.lpVerb = L"open";
	settings.lpFile = L"ms-settings:defaultapps";
	settings.nShow = SW_SHOWNORMAL;
	const bool opened = ShellExecuteExW( &settings );
	const auto status = opened ? ERROR_SUCCESS : GetLastError();
	if ( SUCCEEDED( apartment ) )
		CoUninitialize();
	if ( !opened ) {
		error = "Could not open Default Apps settings (error " + std::to_string( status ) + ").";
		return DefaultResult::Failed;
	}
	return DefaultResult::UserActionRequired;
#else
	CFRef type( typeForExtension( normalized ) );
	CFRef path( cfString( application.exec ) );
	CFRef url( path.get() ? CFURLCreateWithFileSystemPath( kCFAllocatorDefault,
														   static_cast<CFStringRef>( path.get() ),
														   kCFURLPOSIXPathStyle, true )
						  : nullptr );
	auto bundle = url.get()
					  ? CFBundleCreate( kCFAllocatorDefault, static_cast<CFURLRef>( url.get() ) )
					  : nullptr;
	CFRef ownedBundle( bundle );
	const auto identifier = bundle ? CFBundleGetIdentifier( bundle ) : nullptr;
	if ( !type.get() || !identifier ) {
		error = "The file type or selected application bundle is invalid.";
		return DefaultResult::Failed;
	}
	// Use the selected bundle's metadata, never the file manager's main bundle.
	auto status = LSRegisterURL( static_cast<CFURLRef>( url.get() ), true );
	if ( status == noErr ) {
		status = LSSetDefaultRoleHandlerForContentType( static_cast<CFStringRef>( type.get() ),
														kLSRolesAll, identifier );
	}
	if ( status != noErr ) {
		error = "Launch Services could not set the default application (error " +
				std::to_string( status ) + ").";
		return DefaultResult::Failed;
	}
	return DefaultResult::Applied;
#endif
#else
	(void)extension;
	(void)mimeType;
	error = "Default applications are not supported on this platform.";
	return DefaultResult::Failed;
#endif
}

std::string FileAssociation::normalizeExtension( std::string_view extension ) {
	while ( !extension.empty() && extension.front() == '.' )
		extension.remove_prefix( 1 );
	if ( extension.empty() || extension.size() > 64 )
		return {};
	std::string normalized;
	normalized.reserve( extension.size() );
	for ( unsigned char character : extension ) {
		if ( !std::isalnum( character ) && character != '_' && character != '-' &&
			 character != '+' && character != '.' )
			return {};
		normalized += static_cast<char>( std::tolower( character ) );
	}
	return normalized;
}

std::vector<std::string> FileAssociation::getRegisteredExtensions(
	const std::vector<std::string>& supportedExtensions ) const {
	mLastError.clear();
	const auto supported = normalizeExtensions( supportedExtensions );
	std::vector<std::string> registered;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	const auto current = desktopExtensions( mApplication );
	std::set_intersection( supported.begin(), supported.end(), current.begin(), current.end(),
						   std::back_inserter( registered ) );
#elif EE_PLATFORM == EE_PLATFORM_WIN
	const auto progId = toWide( mApplication.id );
	for ( const auto& extension : supported ) {
		if ( registryValueExists(
				 L"Software\\Classes\\." + toWide( extension ) + L"\\OpenWithProgids", progId ) )
			registered.emplace_back( extension );
	}
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	CFRef applicationId( applicationIdentifier( mApplication ) );
	if ( !applicationId.get() ) {
		mLastError = "The application identifier is not valid UTF-8.";
		return {};
	}
	for ( const auto& extension : supported ) {
		CFRef type( typeForExtension( extension ) );
		if ( !type.get() )
			continue;
		CFRef handler( LSCopyDefaultRoleHandlerForContentType(
			static_cast<CFStringRef>( type.get() ), kLSRolesEditor | kLSRolesViewer ) );
		if ( handler.get() && CFEqual( handler.get(), applicationId.get() ) )
			registered.emplace_back( extension );
	}
#else
	(void)supported;
	mLastError = "File associations are not supported on this platform.";
#endif
	return registered;
}

bool FileAssociation::setRegisteredExtensions(
	const std::vector<std::string>& registeredExtensions,
	const std::vector<std::string>& supportedExtensions ) {
	return setRegisteredExtensions( registeredExtensions, supportedExtensions,
									supportsDesktopEntries() ? isDesktopEntryInstalled() : false );
}

bool FileAssociation::setRegisteredExtensions( const std::vector<std::string>& registeredExtensions,
											   const std::vector<std::string>& supportedExtensions,
											   bool desktopEntryInstalled ) {
	mLastError.clear();
	const auto supported = normalizeExtensions( supportedExtensions );
	const auto requested = normalizeExtensions( registeredExtensions );
	std::vector<std::string> selected;
	selected.reserve( (std::min)( requested.size(), supported.size() ) );
	std::set_intersection( requested.begin(), requested.end(), supported.begin(), supported.end(),
						   std::back_inserter( selected ) );
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	return writeXdgRegistration( mApplication, selected, desktopMimeTypes( mApplication ),
								 desktopEntryInstalled, mLastError );
#elif EE_PLATFORM == EE_PLATFORM_WIN
	(void)desktopEntryInstalled;
	const auto progId = toWide( mApplication.id );
	const auto executable = toWide( mApplication.executablePath );
	const auto executableName =
		toWide( FileSystem::fileNameFromPath( mApplication.executablePath ) );
	const auto classes = std::wstring( L"Software\\Classes\\" );
	const auto applicationKey = classes + L"Applications\\" + executableName;
	const auto command = L"\"" + executable + L"\" \"%1\"";
	if ( !setRegistryString( HKEY_CURRENT_USER, classes + progId, nullptr,
							 toWide( mApplication.name + " document" ), mLastError ) ||
		 !setRegistryString( HKEY_CURRENT_USER, applicationKey, L"FriendlyAppName",
							 toWide( mApplication.name ), mLastError ) ||
		 !setRegistryString( HKEY_CURRENT_USER, classes + progId + L"\\shell\\open\\command",
							 nullptr, command, mLastError ) ||
		 !setRegistryString( HKEY_CURRENT_USER, applicationKey + L"\\shell\\open\\command", nullptr,
							 command, mLastError ) )
		return false;
	if ( !mApplication.iconPath.empty() &&
		 ( !setRegistryString( HKEY_CURRENT_USER, classes + progId + L"\\DefaultIcon", nullptr,
							   toWide( mApplication.iconPath ), mLastError ) ||
		   !setRegistryString( HKEY_CURRENT_USER, applicationKey + L"\\DefaultIcon", nullptr,
							   toWide( mApplication.iconPath ), mLastError ) ) )
		return false;
	for ( const auto& extension : supported ) {
		const bool shouldRegister =
			std::binary_search( selected.begin(), selected.end(), extension );
		const auto dotExtension = toWide( '.' + extension );
		const auto openWithKey = classes + dotExtension + L"\\OpenWithProgids";
		const auto supportedTypesKey = applicationKey + L"\\SupportedTypes";
		if ( shouldRegister ) {
			if ( !setRegistryString( HKEY_CURRENT_USER, openWithKey, progId.c_str(), L"",
									 mLastError ) ||
				 !setRegistryString( HKEY_CURRENT_USER, supportedTypesKey, dotExtension.c_str(),
									 L"", mLastError ) )
				return false;
		} else if ( !deleteRegistryValue( openWithKey, progId, mLastError ) ||
					!deleteRegistryValue( supportedTypesKey, dotExtension, mLastError ) ) {
			return false;
		}
	}
	SHChangeNotify( SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr );
	return true;
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	(void)desktopEntryInstalled;
	CFRef bundleUrl( CFBundleCopyBundleURL( CFBundleGetMainBundle() ) );
	if ( !bundleUrl.get() ||
		 LSRegisterURL( static_cast<CFURLRef>( bundleUrl.get() ), true ) != noErr ) {
		mLastError = "Launch Services could not register the application bundle.";
		return false;
	}
	CFRef applicationId( applicationIdentifier( mApplication ) );
	if ( !applicationId.get() ) {
		mLastError = "The application identifier is not valid UTF-8.";
		return false;
	}
	for ( const auto& extension : supported ) {
		CFRef type( typeForExtension( extension ) );
		if ( !type.get() )
			continue;
		const bool shouldRegister =
			std::binary_search( selected.begin(), selected.end(), extension );
		if ( shouldRegister ) {
			const auto status = LSSetDefaultRoleHandlerForContentType(
				static_cast<CFStringRef>( type.get() ), kLSRolesEditor | kLSRolesViewer,
				static_cast<CFStringRef>( applicationId.get() ) );
			if ( status != noErr ) {
				mLastError = "Launch Services could not set a file association (error " +
							 std::to_string( status ) + ").";
				return false;
			}
			continue;
		}
		CFRef current( LSCopyDefaultRoleHandlerForContentType(
			static_cast<CFStringRef>( type.get() ), kLSRolesEditor | kLSRolesViewer ) );
		if ( !current.get() || !CFEqual( current.get(), applicationId.get() ) )
			continue;
		CFRef handlers( LSCopyAllRoleHandlersForContentType( static_cast<CFStringRef>( type.get() ),
															 kLSRolesEditor | kLSRolesViewer ) );
		if ( !handlers.get() )
			continue;
		auto array = static_cast<CFArrayRef>( handlers.get() );
		bool reassigned = false;
		for ( CFIndex index = 0; index < CFArrayGetCount( array ); ++index ) {
			auto handler = static_cast<CFStringRef>( CFArrayGetValueAtIndex( array, index ) );
			if ( CFEqual( handler, applicationId.get() ) )
				continue;
			if ( LSSetDefaultRoleHandlerForContentType( static_cast<CFStringRef>( type.get() ),
														kLSRolesEditor | kLSRolesViewer,
														handler ) == noErr ) {
				reassigned = true;
				break;
			}
		}
		if ( !reassigned ) {
			mLastError = "Launch Services has no alternative handler for ." + extension + ".";
			return false;
		}
	}
	return true;
#else
	(void)selected;
	(void)desktopEntryInstalled;
	(void)supported;
	mLastError = "File associations are not supported on this platform.";
	return false;
#endif
}

std::vector<std::string> FileAssociation::getRegisteredMimeTypes(
	const std::vector<std::string>& supportedMimeTypes ) const {
	mLastError.clear();
	std::vector<std::string> registered;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	std::vector<std::string> supported;
	if ( !normalizeMimeTypes( supportedMimeTypes, supported ) ) {
		mLastError = "A valid, exact MIME type is required.";
		return {};
	}
	const auto current = desktopMimeTypes( mApplication );
	std::set_intersection( supported.begin(), supported.end(), current.begin(), current.end(),
						   std::back_inserter( registered ) );
#else
	(void)supportedMimeTypes;
	mLastError = "Direct MIME associations are not supported on this platform.";
#endif
	return registered;
}

bool FileAssociation::setRegisteredMimeTypes( const std::vector<std::string>& registeredMimeTypes,
											  const std::vector<std::string>& supportedMimeTypes ) {
	return setRegisteredMimeTypes( registeredMimeTypes, supportedMimeTypes,
								   supportsDesktopEntries() ? isDesktopEntryInstalled() : false );
}

bool FileAssociation::setRegisteredMimeTypes( const std::vector<std::string>& registeredMimeTypes,
											  const std::vector<std::string>& supportedMimeTypes,
											  bool desktopEntryInstalled ) {
	mLastError.clear();
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	std::vector<std::string> supported, requested, selected;
	if ( !normalizeMimeTypes( supportedMimeTypes, supported ) ||
		 !normalizeMimeTypes( registeredMimeTypes, requested ) ) {
		mLastError = "A valid, exact MIME type is required.";
		return false;
	}
	selected.reserve( (std::min)( requested.size(), supported.size() ) );
	std::set_intersection( requested.begin(), requested.end(), supported.begin(), supported.end(),
						   std::back_inserter( selected ) );
	return writeXdgRegistration( mApplication, desktopExtensions( mApplication ), selected,
								 desktopEntryInstalled, mLastError );
#else
	(void)registeredMimeTypes;
	(void)supportedMimeTypes;
	(void)desktopEntryInstalled;
	mLastError = "Direct MIME associations are not supported on this platform.";
	return false;
#endif
}

bool FileAssociation::isDesktopEntryInstalled() const {
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	return desktopEntryVisible( mApplication );
#else
	return false;
#endif
}

bool FileAssociation::setDesktopEntryInstalled( bool installed ) {
	mLastError.clear();
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	return writeXdgRegistration( mApplication, desktopExtensions( mApplication ),
								 desktopMimeTypes( mApplication ), installed, mLastError );
#else
	(void)installed;
	mLastError = "Desktop entry installation is not supported on this platform.";
	return false;
#endif
}

bool FileAssociation::isShellContextMenuInstalled() const {
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( !ShellContextMenuVerb::validId( mApplication.id ) || mApplication.executablePath.empty() )
		return false;
	const auto id = toWide( mApplication.id );
	const auto executable = toWide( mApplication.executablePath );
	for ( const auto& verb : shellContextMenuVerbs ) {
		if ( !registryCommandEquals( verb.keyPrefix + id + L"\\command",
									 verb.command( executable ) ) )
			return false;
	}
	return true;
#else
	return false;
#endif
}

bool FileAssociation::setShellContextMenuInstalled( bool installed ) {
	mLastError.clear();
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( !ShellContextMenuVerb::validId( mApplication.id ) ) {
		mLastError = "A valid application id is required to update the shell context menu.";
		return false;
	}
	if ( installed && mApplication.executablePath.empty() ) {
		mLastError = "An executable path is required to install a shell command.";
		return false;
	}
	const auto id = toWide( mApplication.id );
	bool success = true;
	if ( installed ) {
		const auto executable = toWide( mApplication.executablePath );
		const auto label = toWide( "Open with " + mApplication.name );
		const auto icon = toWide( mApplication.iconPath );
		for ( const auto& verb : shellContextMenuVerbs ) {
			const auto key = verb.keyPrefix + id;
			if ( !setRegistryString( HKEY_CURRENT_USER, key, nullptr, label, mLastError ) ||
				 ( !icon.empty() &&
				   !setRegistryString( HKEY_CURRENT_USER, key, L"Icon", icon, mLastError ) ) ||
				 ( verb.multiSelect &&
				   !setRegistryString( HKEY_CURRENT_USER, key, L"MultiSelectModel", L"Player",
									   mLastError ) ) ||
				 !setRegistryString( HKEY_CURRENT_USER, key + L"\\command", nullptr,
									 verb.command( executable ), mLastError ) ) {
				success = false;
				break;
			}
		}
	} else {
		for ( const auto& verb : shellContextMenuVerbs ) {
			if ( !deleteRegistryTree( verb.keyPrefix + id, mLastError ) )
				success = false;
		}
	}
	SHChangeNotify( SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr );
	return success;
#else
	(void)installed;
	mLastError = "Shell context-menu integration is not supported on this platform.";
	return false;
#endif
}

} // namespace EE::System
