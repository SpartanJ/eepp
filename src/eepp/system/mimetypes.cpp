#include <eepp/system/mimetypes.hpp>

#include <algorithm>
#include <eepp/core/containers.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <utility>

namespace EE::System {

namespace {

// Used where shared-mime-info is not installed (Windows, macOS).
constexpr std::pair<const char*, const char*> BuiltinTypes[] = {
	{ "txt", "text/plain" },
	{ "md", "text/markdown" },
	{ "pdf", "application/pdf" },
	{ "png", "image/png" },
	{ "jpg", "image/jpeg" },
	{ "jpeg", "image/jpeg" },
	{ "gif", "image/gif" },
	{ "pgm", "image/x-portable-graymap" },
	{ "ppm", "image/x-portable-pixmap" },
	{ "webp", "image/webp" },
	{ "svg", "image/svg+xml" },
	{ "bmp", "image/bmp" },
	{ "mp3", "audio/mpeg" },
	{ "ogg", "audio/ogg" },
	{ "oga", "audio/ogg" },
	{ "flac", "audio/flac" },
	{ "wav", "audio/x-wav" },
	{ "mp4", "video/mp4" },
	{ "mkv", "video/x-matroska" },
	{ "webm", "video/webm" },
	{ "zip", "application/zip" },
	{ "zipx", "application/zip" },
	{ "whl", "application/zip" },
	{ "vsix", "application/zip" },
	{ "xpi", "application/x-xpinstall" },
	{ "cbz", "application/vnd.comicbook+zip" },
	{ "kmz", "application/vnd.google-earth.kmz" },
	{ "gz", "application/gzip" },
	{ "br", "application/x-brotli" },
	{ "tar", "application/x-tar" },
	{ "tar.gz", "application/x-compressed-tar" },
	{ "tar.bz2", "application/x-bzip-compressed-tar" },
	{ "tar.xz", "application/x-xz-compressed-tar" },
	{ "tar.zst", "application/x-zstd-compressed-tar" },
	{ "7z", "application/x-7z-compressed" },
	{ "rar", "application/vnd.rar" },
	{ "rpm", "application/x-rpm" },
	{ "udeb", "application/vnd.debian.binary-package" },
	{ "xz", "application/x-xz" },
	{ "doc", "application/msword" },
	{ "docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document" },
	{ "xls", "application/vnd.ms-excel" },
	{ "xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet" },
	{ "ppt", "application/vnd.ms-powerpoint" },
	{ "pptx", "application/vnd.openxmlformats-officedocument.presentationml.presentation" },
	{ "odt", "application/vnd.oasis.opendocument.text" },
	{ "ods", "application/vnd.oasis.opendocument.spreadsheet" },
	{ "kra", "application/x-krita" },
	{ "csv", "text/csv" },
	{ "html", "text/html" },
	{ "htm", "text/html" },
	{ "xml", "application/xml" },
	{ "json", "application/json" },
	{ "c", "text/x-csrc" },
	{ "h", "text/x-chdr" },
	{ "cpp", "text/x-c++src" },
	{ "hpp", "text/x-c++hdr" },
	{ "py", "text/x-python" },
	{ "js", "application/javascript" },
	{ "ts", "application/x-typescript" },
	{ "lua", "text/x-lua" },
	{ "sh", "application/x-shellscript" },
	{ "exe", "application/x-msdownload" },
	{ "iso", "application/x-cd-image" },
};

} // namespace

const std::string MimeTypes::Unknown( "application/octet-stream" );

struct MimeTypes::Database {
	struct Glob {
		int weight{ 0 };
		bool caseSensitive{ false };
		std::string mime;
	};

	/** Extension (without the dot, may contain dots: "tar.gz") -> type. Lowercase unless case
	 * sensitive: "C" is C++ and "c" is C. */
	UnorderedMap<std::string, Glob> extensions;
	/** Whole file names, lowercase unless case sensitive ("makefile"). */
	UnorderedMap<std::string, Glob> names;
	/** Other glob patterns, checked last. */
	std::vector<std::pair<std::string, Glob>> patterns;
	UnorderedMap<std::string, std::vector<std::string>> parents;

	Database();

	UnorderedMap<std::string, Glob>::const_iterator findSuffix( const std::string& name ) const;
};

MimeTypes::Database::Database() {
	for ( const auto& [extension, mime] : BuiltinTypes )
		extensions[extension] = Glob{ 0, false, mime };
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_HAIKU
	const auto dataDirs = Sys::getDataSearchPaths();
	// Lower priority directories first, so user definitions override system ones.
	for ( auto it = dataDirs.rbegin(); it != dataDirs.rend(); ++it ) {
		std::string base = *it;
		FileSystem::dirAddSlashAtEnd( base );
		std::string globs;
		if ( FileSystem::fileGet( base + "mime/globs2", globs ) ) {
			std::string caseSensitiveGlob;
			for ( const auto& line : String::split( globs, '\n' ) ) {
				if ( line.empty() || line[0] == '#' )
					continue;
				auto fields = String::split( line, ':', true );
				if ( fields.size() < 3 )
					continue;
				int weight = 50;
				String::fromString( weight, fields[0] );
				const std::string& mime = fields[1];
				const std::string& glob = fields[2];
				// Names match in any case unless flagged otherwise.
				const bool caseSensitive =
					fields.size() > 3 &&
					( "," + fields[3] + "," ).find( ",cs," ) != std::string::npos;
				// A copy without the flag follows each flagged glob, for parsers that ignore flags.
				if ( caseSensitive )
					caseSensitiveGlob = mime + ':' + glob;
				else if ( mime + ':' + glob == caseSensitiveGlob )
					continue;
				auto keep = [&]( UnorderedMap<std::string, Glob>& map, const std::string& key ) {
					auto found = map.find( key );
					if ( found == map.end() || found->second.weight <= weight )
						map[key] = Glob{ weight, caseSensitive, mime };
				};
				if ( glob.size() > 2 && glob[0] == '*' && glob[1] == '.' &&
					 glob.find_first_of( "*?[", 2 ) == std::string::npos ) {
					const auto extension = glob.substr( 2 );
					keep( extensions, caseSensitive ? extension : String::toLower( extension ) );
				} else if ( glob.find_first_of( "*?[" ) == std::string::npos ) {
					keep( names, caseSensitive ? glob : String::toLower( glob ) );
				} else {
					patterns.emplace_back( glob, Glob{ weight, caseSensitive, mime } );
				}
			}
		}
		std::string subclasses;
		if ( FileSystem::fileGet( base + "mime/subclasses", subclasses ) ) {
			for ( const auto& line : String::split( subclasses, '\n' ) ) {
				auto fields = String::split( line, ' ' );
				if ( fields.size() == 2 )
					parents[fields[0]].push_back( fields[1] );
			}
		}
	}
#endif
}

UnorderedMap<std::string, MimeTypes::Database::Glob>::const_iterator
MimeTypes::Database::findSuffix( const std::string& name ) const {
	// Longest extension first ("tar.gz" before "gz").
	for ( size_t dot = name.find( '.', 1 ); dot != std::string::npos;
		  dot = name.find( '.', dot + 1 ) ) {
		const auto extension = name.substr( dot + 1 );
		auto found = extensions.find( extension );
		if ( found == extensions.end() )
			found = extensions.find( String::toLower( extension ) );
		if ( found != extensions.end() )
			return found;
	}
	return extensions.end();
}

const MimeTypes::Database& MimeTypes::database() {
	static const Database database;
	return database;
}

const std::string& MimeTypes::forName( const std::string& name ) {
	const auto& data = database();
	auto exact = data.names.find( name );
	if ( exact != data.names.end() )
		return exact->second.mime;
	exact = data.names.find( String::toLower( name ) );
	if ( exact != data.names.end() && !exact->second.caseSensitive )
		return exact->second.mime;
	auto suffix = data.findSuffix( name );
	if ( suffix != data.extensions.end() )
		return suffix->second.mime;
	for ( const auto& pattern : data.patterns ) {
		if ( String::globMatch( name, pattern.first, true ) )
			return pattern.second.mime;
	}
	return Unknown;
}

std::string MimeTypes::suffixForName( const std::string& name ) {
	const auto& data = database();
	auto found = data.findSuffix( name );
	return found == data.extensions.end() ? std::string()
										  : name.substr( name.size() - found->first.size() );
}

std::vector<std::string> MimeTypes::withParents( const std::string& mime ) {
	const auto& data = database();
	std::vector<std::string> out{ mime };
	for ( size_t i = 0; i < out.size() && out.size() < 16; ++i ) {
		auto found = data.parents.find( out[i] );
		if ( found == data.parents.end() )
			continue;
		for ( const auto& parent : found->second ) {
			if ( std::find( out.begin(), out.end(), parent ) == out.end() )
				out.push_back( parent );
		}
	}
	if ( String::startsWith( mime, "text/" ) &&
		 std::find( out.begin(), out.end(), "text/plain" ) == out.end() )
		out.push_back( "text/plain" );
	return out;
}

} // namespace EE::System
