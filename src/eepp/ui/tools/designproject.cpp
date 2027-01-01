#include <algorithm>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/ui/tools/designproject.hpp>
#define PUGIXML_HEADER_ONLY
#include <pugixml/pugixml.hpp>

using namespace EE::System;

namespace EE { namespace UI { namespace Tools {

template <typename T> static bool sameList( const T& a, const T& b ) {
	return a.size() == b.size() && std::equal( a.begin(), a.end(), b.begin() );
}

bool DesignProject::Resources::operator==( const Resources& other ) const {
	return sameList( fonts, other.fonts ) && sameList( images, other.images ) &&
		   sameList( themes, other.themes ) && replacements == other.replacements;
}

void DesignProject::Resources::append( const Resources& other ) {
	fonts.insert( fonts.end(), other.fonts.begin(), other.fonts.end() );
	images.insert( images.end(), other.images.begin(), other.images.end() );
	themes.insert( themes.end(), other.themes.begin(), other.themes.end() );
	for ( const auto& replacement : other.replacements )
		replacements[replacement.first] = replacement.second;
}

bool DesignProject::parse( const URI& uri, const std::string& xml, DesignProject& project,
						   std::string& error ) {
	project = {};
	pugi::xml_document document;
	auto result = document.load_buffer( xml.data(), xml.size() );
	if ( !result || !document.child( "uiproject" ) ) {
		error = String::format( "Couldn't read UI project %s: %s", uri.toString().c_str(),
								result ? "Expected <uiproject>" : result.description() );
		return false;
	}
	auto root = document.child( "uiproject" );
	URI base = uri;
	if ( auto node = root.child( "basepath" ); node && node.text().as_string()[0] != '\0' ) {
		auto path = std::string( node.text().as_string() );
		FileSystem::dirAddSlashAtEnd( path );
		if ( !FileSystem::isRelativePath( path ) )
			base = URI::fromFSPath( std::move( path ) );
		else
			base.resolve( path );
	}
	auto resolve = [&base]( const std::string& path ) {
		if ( !FileSystem::isRelativePath( path ) )
			return URI::fromFSPath( path );
		URI resolved = base;
		resolved.resolve( path );
		return resolved;
	};
	auto paths = [&]( const char* tag, auto& output ) {
		for ( auto parent = root.child( tag ); parent; parent = parent.next_sibling( tag ) ) {
			for ( auto path = parent.child( "path" ); path; path = path.next_sibling( "path" ) ) {
				if ( path.text().as_string()[0] != '\0' )
					output.emplace_back( resolve( path.text().as_string() ).getFSPath() );
			}
		}
	};
	paths( "font", project.resources.fonts );
	paths( "drawable", project.resources.images );
	for ( auto node = root.child( "uitheme" ); node; node = node.next_sibling( "uitheme" ) ) {
		if ( node.text().as_string()[0] != '\0' )
			project.resources.themes.emplace_back( resolve( node.text().as_string() ).getFSPath() );
	}
	for ( auto parent = root.child( "widget" ); parent; parent = parent.next_sibling( "widget" ) ) {
		for ( auto node = parent.child( "customWidget" ); node;
			  node = node.next_sibling( "customWidget" ) ) {
			project.resources.replacements[String::toLower(
				std::string( node.attribute( "name" ).as_string() ) )] =
				String::toLower( std::string( node.attribute( "replacement" ).as_string() ) );
		}
	}
	for ( auto node = root.child( "stylesheet" ); node; node = node.next_sibling( "stylesheet" ) ) {
		const std::string path = node.attribute( "path" ).as_string();
		if ( !path.empty() )
			project.styles.emplace_back( resolve( path ) );
	}
	if ( auto node = root.child( "layout" ) ) {
		project.viewport = { node.attribute( "width" ).as_float(),
							 node.attribute( "height" ).as_float() };
		for ( auto path = node.child( "path" ); path; path = path.next_sibling( "path" ) ) {
			auto layout = resolve( path.text().as_string() );
			if ( FileSystem::isDirectory( layout.getFSPath() ) ) {
				auto folder = layout.getFSPath();
				FileSystem::dirAddSlashAtEnd( folder );
				project.layoutFolders.push_back( folder );
				auto files = FileSystem::filesGetInPath( folder );
				std::sort( files.begin(), files.end() );
				for ( const auto& file : files ) {
					if ( FileSystem::fileExtension( file ) == "xml" ) {
						project.layouts.emplace_back( URI::fromFSPath( folder + file ) );
					}
				}
			} else if ( path.text().as_string()[0] != '\0' ) {
				project.layouts.push_back( layout );
			}
		}
	}
	return true;
}

}}} // namespace EE::UI::Tools
