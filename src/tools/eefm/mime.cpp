#include "mime.hpp"
#include <algorithm>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/mimetypes.hpp>
#include <eepp/system/sys.hpp>

using namespace EE;
using namespace EE::System;

namespace eefm {

namespace {

struct BuiltinDescription {
	const char* mime;
	const char* description;
};

// Used where shared-mime-info has no comment for the type, or is not installed (Windows, macOS).
constexpr BuiltinDescription BuiltinDescriptions[] = {
	{ "text/plain", "Plain text document" },
	{ "text/markdown", "Markdown document" },
	{ "application/pdf", "PDF document" },
	{ "image/png", "PNG image" },
	{ "image/jpeg", "JPEG image" },
	{ "image/gif", "GIF image" },
	{ "image/x-portable-graymap", "Portable graymap image" },
	{ "image/x-portable-pixmap", "Portable pixmap image" },
	{ "image/webp", "WebP image" },
	{ "image/svg+xml", "SVG image" },
	{ "image/bmp", "Windows BMP image" },
	{ "audio/mpeg", "MP3 audio" },
	{ "audio/ogg", "Ogg audio" },
	{ "audio/flac", "FLAC audio" },
	{ "audio/x-wav", "WAV audio" },
	{ "video/mp4", "MPEG-4 video" },
	{ "video/x-matroska", "Matroska video" },
	{ "video/webm", "WebM video" },
	{ "application/zip", "Zip archive" },
	{ "application/x-xpinstall", "Firefox extension package" },
	{ "application/vnd.comicbook+zip", "Comic book archive" },
	{ "application/vnd.google-earth.kmz", "Compressed KML archive" },
	{ "application/gzip", "Gzip archive" },
	{ "application/x-brotli", "Brotli-compressed file" },
	{ "application/x-tar", "Tar archive" },
	{ "application/x-compressed-tar", "Gzip-compressed tar archive" },
	{ "application/x-bzip-compressed-tar", "Bzip-compressed tar archive" },
	{ "application/x-xz-compressed-tar", "XZ-compressed tar archive" },
	{ "application/x-zstd-compressed-tar", "Zstd-compressed tar archive" },
	{ "application/x-7z-compressed", "7-zip archive" },
	{ "application/vnd.rar", "RAR archive" },
	{ "application/x-rpm", "RPM package" },
	{ "application/vnd.debian.binary-package", "Debian Installer package" },
	{ "application/x-xz", "XZ archive" },
	{ "application/msword", "Word document" },
	{ "application/vnd.openxmlformats-officedocument.wordprocessingml.document", "Word document" },
	{ "application/vnd.ms-excel", "Excel spreadsheet" },
	{ "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "Excel worksheet" },
	{ "application/vnd.ms-powerpoint", "PowerPoint presentation" },
	{ "application/vnd.openxmlformats-officedocument.presentationml.presentation",
	  "PowerPoint presentation" },
	{ "application/vnd.oasis.opendocument.text", "ODT document" },
	{ "application/vnd.oasis.opendocument.spreadsheet", "ODS spreadsheet" },
	{ "application/x-krita", "Krita document" },
	{ "text/csv", "CSV document" },
	{ "text/html", "HTML document" },
	{ "application/xml", "XML document" },
	{ "application/json", "JSON document" },
	{ "text/x-csrc", "C source code" },
	{ "text/x-chdr", "C header" },
	{ "text/x-c++src", "C++ source code" },
	{ "text/x-c++hdr", "C++ header" },
	{ "text/x-python", "Python script" },
	{ "application/javascript", "JavaScript program" },
	{ "application/x-typescript", "TypeScript program" },
	{ "text/x-lua", "Lua script" },
	{ "application/x-shellscript", "Shell script" },
	{ "application/x-msdownload", "Windows executable" },
	{ "application/x-cd-image", "Disk image" },
};

/** Value of the first <comment> without xml:lang in a shared-mime-info type file. */
std::string readComment( const std::string& path ) {
	std::string xml;
	if ( !FileSystem::fileGet( path, xml ) )
		return {};
	size_t pos = 0;
	while ( ( pos = xml.find( "<comment", pos ) ) != std::string::npos ) {
		size_t close = xml.find( '>', pos );
		if ( close == std::string::npos )
			break;
		std::string_view tag( xml.data() + pos, close - pos );
		size_t end = xml.find( "</comment>", close );
		if ( end == std::string::npos )
			break;
		if ( tag.find( "xml:lang" ) == std::string_view::npos ) {
			std::string text = xml.substr( close + 1, end - close - 1 );
			String::replaceAll( text, "&amp;", "&" );
			String::replaceAll( text, "&lt;", "<" );
			String::replaceAll( text, "&gt;", ">" );
			String::replaceAll( text, "&apos;", "'" );
			String::replaceAll( text, "&quot;", "\"" );
			return text;
		}
		pos = end;
	}
	return {};
}

std::string lowerExtension( const std::string& name ) {
	size_t dot = name.find_last_of( '.' );
	if ( dot == std::string::npos || dot == 0 || dot + 1 == name.size() )
		return {};
	return String::toLower( name.substr( dot + 1 ) );
}

bool startsWith( const std::string& text, std::string_view prefix ) {
	return text.size() >= prefix.size() && text.compare( 0, prefix.size(), prefix ) == 0;
}

bool contains( const std::string& text, std::string_view needle ) {
	return text.find( needle ) != std::string::npos;
}

} // namespace

MimeDatabase& MimeDatabase::instance() {
	static MimeDatabase database;
	return database;
}

MimeDatabase::MimeDatabase() {}

void MimeDatabase::load() {
	if ( mLoaded )
		return;
	mLoaded = true;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD || \
	EE_PLATFORM == EE_PLATFORM_HAIKU
	mDataDirs = Sys::getDataSearchPaths();
	// Lower priority directories first, so user definitions override system ones.
	for ( auto it = mDataDirs.rbegin(); it != mDataDirs.rend(); ++it ) {
		std::string base = *it;
		FileSystem::dirAddSlashAtEnd( base );
		for ( auto [file, map] : { std::make_pair( "mime/icons", &mIcons ),
								   std::make_pair( "mime/generic-icons", &mGenericIcons ) } ) {
			std::string icons;
			if ( !FileSystem::fileGet( base + file, icons ) )
				continue;
			for ( const auto& line : String::split( icons, '\n' ) ) {
				size_t colon = line.find( ':' );
				if ( colon != std::string::npos && colon > 0 && colon + 1 < line.size() )
					( *map )[line.substr( 0, colon )] = line.substr( colon + 1 );
			}
		}
	}
#endif
}

const std::string& MimeDatabase::typeOf( const VFSFileInfo& info ) {
	static const std::string directory( "inode/directory" );
	if ( info.isDirectory() )
		return directory;
	return MimeTypes::forName( info.name );
}

std::string MimeDatabase::description( const std::string& mime, const std::string& name,
									   const Translator* translator ) {
	if ( translator ) {
		auto translated = translator->getString( mime );
		if ( !translated.empty() )
			return translated.toUtf8();
	}
	if ( mime == "inode/directory" && translator ) {
		// Asked for every folder in the list on each redraw: read again only for a new language.
		thread_local std::string language, folder;
		std::string current = translator->getCurrentLanguage();
		if ( folder.empty() || current != language ) {
			folder = translator->getString( "eefm_folder", "Folder" ).toUtf8();
			language = std::move( current );
		}
		return folder;
	}
	{
		std::lock_guard<std::mutex> lock( mMutex );
		load();
		auto found = mDescriptions.find( mime );
		if ( found != mDescriptions.end() && !found->second.empty() )
			return found->second;
		std::string text;
		if ( mime == "inode/directory" )
			text = "Folder";
		// Unknown types are remembered too (empty): not read from disk again.
		bool known = found != mDescriptions.end();
		for ( size_t i = 0; !known && text.empty() && i < mDataDirs.size(); ++i ) {
			std::string base = mDataDirs[i];
			FileSystem::dirAddSlashAtEnd( base );
			text = readComment( base + "mime/" + mime + ".xml" );
		}
		for ( size_t i = 0; !known && text.empty() && i < std::size( BuiltinDescriptions ); ++i ) {
			if ( mime == BuiltinDescriptions[i].mime )
				text = BuiltinDescriptions[i].description;
		}
		if ( !known )
			mDescriptions[mime] = text;
		if ( !text.empty() )
			return text;
	}
	std::string extension = lowerExtension( name );
	if ( !extension.empty() )
		return translator ? String::format(
								translator->getString( "eefm_extension_file", "%s file" ).toUtf8(),
								String::toUpper( extension ) )
						  : String::toUpper( extension ) + " file";
	return translator ? translator->getString( "eefm_file", "File" ).toUtf8() : "File";
}

std::string MimeDatabase::describe( const VFSFileInfo& info, const Translator* translator ) {
	// The type decides (not the extension: "CMakeLists.txt" is not a text file); description()
	// caches the system/built-in fallback by type and checks optional MIME translations first.
	return description( typeOf( info ), info.name, translator );
}

std::vector<std::string> MimeDatabase::iconNames( const std::string& mime ) {
	if ( mime == "inode/directory" )
		return { "folder" };
	std::vector<std::string> types = MimeTypes::withParents( mime );
	std::vector<std::string> names;
	auto add = [&]( std::string name ) {
		if ( !name.empty() && std::find( names.begin(), names.end(), name ) == names.end() )
			names.push_back( std::move( name ) );
	};
	std::lock_guard<std::mutex> lock( mMutex );
	load();
	for ( const auto& type : types ) {
		auto icon = mIcons.find( type );
		if ( icon != mIcons.end() )
			add( icon->second );
		std::string name = type;
		String::replaceAll( name, "/", "-" );
		add( name );
	}
	for ( const auto& type : types ) {
		auto generic = mGenericIcons.find( type );
		if ( generic != mGenericIcons.end() )
			add( generic->second );
	}
	std::string media = mime.substr( 0, mime.find( '/' ) );
	add( media + "-x-generic" );
	add( "unknown" );
	add( "text-x-generic" );
	return names;
}

const std::vector<std::string>& MimeDatabase::iconNames( const VFSFileInfo& info ) {
	const std::string& mime = typeOf( info );
	{
		std::lock_guard<std::mutex> lock( mMutex );
		auto found = mIconNamesByType.find( mime );
		if ( found != mIconNamesByType.end() )
			return found->second;
	}
	std::vector<std::string> names = iconNames( mime );
	std::lock_guard<std::mutex> lock( mMutex );
	return mIconNamesByType.emplace( mime, std::move( names ) ).first->second;
}

std::string MimeDatabase::iconName( const VFSFileInfo& info ) {
	if ( info.isDirectory() )
		return "mime-folder";
	const std::string& mime = typeOf( info );
	if ( mime == "application/pdf" )
		return "mime-pdf";
	if ( mime == "text/markdown" )
		return "mime-markdown";
	if ( contains( mime, "spreadsheet" ) || contains( mime, "excel" ) || mime == "text/csv" )
		return "mime-spreadsheet";
	if ( contains( mime, "presentation" ) || contains( mime, "powerpoint" ) )
		return "mime-presentation";
	if ( contains( mime, "wordprocessing" ) || contains( mime, "msword" ) ||
		 contains( mime, "opendocument.text" ) || mime == "application/rtf" )
		return "mime-document";
	if ( startsWith( mime, "image/" ) )
		return "mime-image";
	if ( startsWith( mime, "audio/" ) )
		return "mime-audio";
	if ( startsWith( mime, "video/" ) )
		return "mime-video";
	if ( contains( mime, "zip" ) || contains( mime, "tar" ) || contains( mime, "rar" ) ||
		 contains( mime, "7z" ) || contains( mime, "compressed" ) || contains( mime, "xz" ) ||
		 contains( mime, "zstd" ) || contains( mime, "bzip" ) || contains( mime, "lzma" ) ||
		 mime == "application/x-brotli" || mime == "application/x-rpm" ||
		 mime == "application/vnd.debian.binary-package" || mime == "application/x-xpinstall" ||
		 mime == "application/vnd.google-earth.kmz" )
		return "mime-archive";
	if ( mime == "application/x-executable" || mime == "application/x-sharedlib" ||
		 mime == "application/x-msdownload" ||
		 mime == "application/vnd.microsoft.portable-executable" )
		return "mime-executable";
	if ( startsWith( mime, "text/x-" ) || contains( mime, "script" ) || contains( mime, "json" ) ||
		 contains( mime, "xml" ) || mime == "text/html" || mime == "text/css" )
		return "mime-code";
	if ( startsWith( mime, "text/" ) )
		return "mime-text";
	return "mime-generic";
}

} // namespace eefm
