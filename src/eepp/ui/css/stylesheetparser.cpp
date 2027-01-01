#include <algorithm>
#include <eepp/network/http.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/iostreamfile.hpp>
#include <eepp/system/iostreammemory.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/pack.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/system/packfileindex.hpp>
#include <eepp/ui/css/keyframesdefinition.hpp>
#include <eepp/ui/css/stylesheetparser.hpp>
#include <eepp/ui/css/stylesheetpropertiesparser.hpp>
#include <eepp/ui/css/stylesheetselectorparser.hpp>
#include <iostream>

using namespace EE::Network;
using namespace EE::System;

namespace EE { namespace UI { namespace CSS {

StyleSheetParser::StyleSheetParser() : mLoaded( false ) {}

void StyleSheetParser::setBaseURI( const URI& uri ) {
	mBaseURI = uri;
	mHasBaseURI = !mBaseURI.empty();
}

void StyleSheetParser::setBaseURI( const std::string& uri ) {
	mBaseURI = URI( uri );
	mHasBaseURI = !mBaseURI.empty();
}

void StyleSheetParser::setImports( Imports imports ) {
	mImports = std::move( imports );
}

void StyleSheetParser::setDeferRemoteImports( bool defer ) {
	mDeferRemoteImports = defer;
}

void StyleSheetParser::setAllowLocalImports( bool allow ) {
	mAllowLocalImports = allow;
}

const StyleSheetParser::Imports& StyleSheetParser::getImports() const {
	return mImports;
}

const std::vector<std::string>& StyleSheetParser::getMissingImports() const {
	return mMissingImports;
}

bool StyleSheetParser::loadFromStream( IOStream& stream ) {
	Clock elapsed;
	mMissingImports.clear();
	std::vector<std::string> importedList;
	mCSS.resize( stream.getSize() );
	stream.read( &mCSS[0], stream.getSize() );
	bool ok = parse( mCSS, importedList );
	Log::info( "StyleSheet loaded in: %4.3f ms.", elapsed.getElapsedTime().asMilliseconds() );
	mLoaded = ok;
	return ok;
}

bool StyleSheetParser::loadFromFile( const std::string& filename ) {
	if ( !FileSystem::fileExists( filename ) &&
		 PackRegistry::instance()->isFallbackToPacksActive() ) {
		std::string path( filename );
		Pack* pack = PackRegistry::instance()->exists( path );

		if ( NULL != pack ) {
			return loadFromPack( pack, path );
		}

		return false;
	}

	IOStreamFile stream( filename );
	return loadFromStream( stream );
}

bool StyleSheetParser::loadFromPack( Pack* pack, std::string filePackPath ) {
	if ( NULL == pack )
		return false;

	bool Ret = false;

	ScopedBuffer buffer;

	if ( pack->isOpen() && pack->extractFileToMemory( filePackPath, buffer ) ) {
		Ret = loadFromMemory( buffer.get(), buffer.length() );
	}

	return Ret;
}

bool StyleSheetParser::loadFromMemory( const Uint8* RAWData, const Uint32& size ) {
	IOStreamMemory stream( (const char*)RAWData, size );
	return loadFromStream( stream );
}

void StyleSheetParser::print() {
	mStyleSheet.print();

	std::cout << "Comments: " << std::endl;

	for ( std::size_t i = 0; i < mComments.size(); i++ ) {
		std::cout << mComments[i] << std::endl;
	}
}

bool StyleSheetParser::loadFromString( const std::string& str ) {
	if ( str.empty() )
		return false;

	return loadFromMemory( (const Uint8*)&str[0], str.size() );
}

bool StyleSheetParser::loadFromString( const std::string_view& str ) {
	if ( str.empty() )
		return false;

	return loadFromMemory( (const Uint8*)str.data(), str.size() );
}

StyleSheet& StyleSheetParser::getStyleSheet() {
	return mStyleSheet;
}

const bool& StyleSheetParser::isLoaded() const {
	return mLoaded;
}

bool StyleSheetParser::parse( std::string& css, std::vector<std::string>& importedList ) {
	ReadState rs = ReadingSelector;
	std::size_t pos = 0;
	std::string buffer;
	std::size_t size = css.size();

	// Check UTF-8 BOM header
	if ( size >= 3 && (char)0xef == css[0] && (char)0xbb == css[1] && (char)0xbf == css[2] )
		pos = 3; // skip BOM header

	while ( pos < size ) {
		switch ( rs ) {
			case ReadingSelector: {
				pos = readSelector( css, rs, pos, buffer );
				std::string_view trimBuf = String::trim( std::string_view{ buffer } );
				if ( !trimBuf.empty() && trimBuf[0] == '@' ) {
					if ( String::startsWith( trimBuf, "@media" ) ) {
						mediaParse( css, rs, pos, buffer, importedList );
					} else if ( String::startsWith( trimBuf, "@import" ) ) {
						importParse( css, pos, buffer, importedList );
					} else if ( String::startsWith( trimBuf, "@keyframes" ) ||
								String::startsWith( trimBuf, "@-webkit-keyframes" ) ) {
						keyframesParse( css, rs, pos, buffer );
					} else if ( !String::startsWith( trimBuf, "@font-face" ) &&
								!String::startsWith( trimBuf, "@glyph-icon" ) ) {
						// Unsupported block at-rules must not leak their nested contents into the
						// top-level rule stream. We cannot preserve their conditional or cascade
						// semantics, so skip the complete balanced block.
						std::size_t closePos = String::findCloseBracket( css, pos - 1, '{', '}' );
						if ( closePos != std::string::npos ) {
							rs = ReadingSelector;
							pos = closePos + 1;
							buffer.clear();
						}
					}
				}

				break;
			}
			case ReadingComment: {
				pos = readComment( css, rs, pos, buffer );
				break;
			}
			case ReadingProperty: {
				pos = readProperty( css, rs, pos, buffer );
				break;
			}
			default:
				break;
		}
	}

	return true;
}

int StyleSheetParser::readSelector( const std::string& css, ReadState& rs, std::size_t pos,
									std::string& buffer ) {
	std::size_t initialPos = pos;
	buffer.clear();

	while ( pos < css.size() ) {
		if ( css[pos] == '/' && css.size() > pos + 1 && css[pos + 1] == '*' ) {
			// The ones inside of an "@import" are part of it: importParse() skips them.
			if ( String::startsWith( String::trim( std::string_view{ buffer } ), "@import" ) ) {
				const std::size_t end = css.find( "*/", pos + 2 );
				pos = end == std::string::npos ? css.size() : end + 2;
				continue;
			}
			rs = ReadingComment;
			return pos;
		}

		if ( css[pos] == '{' ) {
			rs = ReadingProperty;
			return pos + 1;
		}

		if ( css[pos] != '\n' && css[pos] != '\r' && css[pos] != '\t' )
			buffer += css[pos];

		if ( css[pos] == ';' ) {
			std::string_view statement = String::trim( std::string_view{ buffer } );
			if ( String::startsWith( statement, "@import" ) )
				return initialPos;
			if ( !statement.empty() && statement.front() == '@' ) {
				// Statement at-rules (for example @charset) end here. Do not let them become
				// part of the selector preceding the next block.
				buffer.clear();
				initialPos = pos + 1;
			}
		}

		pos++;
	}

	return pos;
}

int StyleSheetParser::readComment( const std::string& css, ReadState& rs, std::size_t pos,
								   std::string& buffer ) {
	buffer.clear();

	while ( pos < css.size() ) {
		if ( css[pos] == '*' && css.size() > pos + 1 && css[pos + 1] == '/' ) {
			rs = ReadingSelector;

			buffer += css[pos];
			buffer += css[pos + 1];

			mComments.push_back( buffer );

			return pos + 2;
		}

		buffer += css[pos];

		pos++;
	}

	return pos;
}

int StyleSheetParser::readProperty( const std::string& css, ReadState& rs, std::size_t pos,
									std::string& buffer ) {
	std::string selectorName( buffer );

	buffer.clear();

	while ( pos < css.size() ) {
		if ( css[pos] == '{' ) {
			pos++;
			continue;
		} else if ( css[pos] == '}' ) {
			selectorName = String::trim( selectorName );

			StyleSheetSelectorParser selectorParse( selectorName );
			StyleSheetPropertiesParser propertiesParser( buffer );

			if ( !selectorParse.selectors.empty() ) {
				for ( auto it = selectorParse.selectors.begin();
					  it != selectorParse.selectors.end(); ++it ) {
					std::shared_ptr<StyleSheetStyle> node = std::make_shared<StyleSheetStyle>(
						it->getName(), propertiesParser.getProperties(),
						propertiesParser.getVariables(), mMediaQueryList );

					mStyleSheet.addStyle( node );
				}
			}

			rs = ReadingSelector;
			return pos + 1;
		}

		if ( css[pos] != '\n' && css[pos] != '\r' && css[pos] != '\t' )
			buffer += css[pos];

		pos++;
	}

	return pos;
}

// True for any URI with a scheme. A single letter is a Windows drive.
static bool isOtherScheme( const std::string& path ) {
	const auto colon = path.find( ':' );
	return colon != std::string::npos && colon > 1 && path.compare( colon, 2, ":/" ) == 0;
}

// "file://css/a.css" is also used for a path relative to the working directory.
static std::string localPath( const std::string& path ) {
	if ( !String::startsWith( path, "file://" ) )
		return path;
	URI uri( path );
	return uri.getHost().empty() || uri.getHost() == "localhost" ? uri.getFSPath()
																 : path.substr( 7 );
}

static URI localFileURI( const std::string& path ) {
	if ( !FileSystem::isRelativePath( path ) )
		return URI::fromFSPath( path );
	std::string absolute( FileSystem::getCurrentWorkingDirectory() );
	FileSystem::dirAddSlashAtEnd( absolute );
	return URI::fromFSPath( absolute + path );
}

std::string StyleSheetParser::importCSS( const std::string& path, URI& location ) {
	const bool isLocal = String::startsWith( path, "file:" ) || !isOtherScheme( path );
	if ( !isLocal ) {
		location = URI( path );
		if ( auto import = mImports.find( path ); import != mImports.end() )
			return import->second;
		if ( !mDeferRemoteImports &&
			 ( String::startsWith( path, "http://" ) || String::startsWith( path, "https://" ) ) ) {
			Http::Response response = Http::get( location, Seconds( 5 ) );
			return response.getStatus() == Http::Response::Status::Ok ? response.getBody()
																	  : std::string();
		}
		mMissingImports.push_back( path );
		return {};
	}

	if ( !mAllowLocalImports )
		return {};

	const std::string file( localPath( path ) );
	ScopedBuffer buffer;
	if ( FileSystem::fileExists( file ) ) {
		location = localFileURI( file );
		FileSystem::fileGet( file, buffer );
	} else if ( PackFileIndex::instance()->fileExists( file ) ) {
		location = URI( file );
		IOStream* stream = PackFileIndex::instance()->getFileFromPath( file );
		buffer.reset( stream->getSize() );
		stream->read( reinterpret_cast<char*>( buffer.get() ), buffer.size() );
	} else if ( PackRegistry::instance()->isFallbackToPacksActive() ) {
		location = URI( file );
		std::string packPath( file );
		Pack* pack = PackRegistry::instance()->exists( packPath );
		if ( pack && pack->isOpen() ) {
			Log::debug( "Loading css from pack: %s", packPath.c_str() );
			pack->extractFileToMemory( packPath, buffer );
		}
	}
	return std::string( reinterpret_cast<const char*>( buffer.get() ), buffer.size() );
}

void StyleSheetParser::mediaParse( std::string& css, ReadState& rs, std::size_t& pos,
								   std::string& buffer, std::vector<std::string>& importedList ) {
	std::size_t mediaClosePos = String::findCloseBracket( css, pos - 1, '{', '}' );

	if ( mediaClosePos != std::string::npos ) {
		std::string mediaStr = css.substr( pos, mediaClosePos - pos );
		MediaQueryList::ptr oldQueryList = mMediaQueryList;
		mMediaQueryList = MediaQueryList::parse( buffer, oldQueryList );
		rs = ReadingSelector;
		parse( mediaStr, importedList );
		mMediaQueryList = oldQueryList;
		pos = mediaClosePos + 1;
	}
}

// The end of an "@import" rule: a URL can have semicolons in it, inside of quotes or parentheses.
static std::size_t findImportEnd( const std::string& css, std::size_t pos ) {
	char closing = 0;
	for ( std::size_t i = pos; i < css.size(); ++i ) {
		const char c = css[i];
		if ( closing ) {
			// Neither can span lines: don't lose the rest of the style sheet for an unclosed one.
			if ( c == closing || c == '\n' )
				closing = 0;
		} else if ( c == '"' || c == '\'' ) {
			closing = c;
		} else if ( c == '(' ) {
			closing = ')';
		} else if ( c == '/' && i + 1 < css.size() && css[i + 1] == '*' ) {
			i = css.find( "*/", i + 2 );
			if ( i == std::string::npos )
				break;
			++i;
		} else if ( c == ';' ) {
			return i;
		}
	}
	return std::string::npos;
}

// Splits an "@import" rule in its URL and its media queries. The spaces between them are optional
// when the URL is quoted.
static bool splitImport( std::string& rule, std::string& url, std::string& media ) {
	static constexpr const char* SPACES = " \t\r\n\f";
	for ( std::size_t start = rule.find( "/*" ); start != std::string::npos;
		  start = rule.find( "/*", start ) ) {
		const std::size_t end = rule.find( "*/", start + 2 );
		rule.replace( start, end == std::string::npos ? end : end + 2 - start, " " );
	}
	std::string_view rest( rule );
	rest.remove_prefix( std::string_view( "@import" ).size() );
	rest = String::trim( rest, SPACES );
	const bool isFunction = String::istartsWith( rest, "url(" );
	if ( isFunction ) {
		rest.remove_prefix( 4 );
		rest = String::trim( rest, SPACES );
	}
	if ( rest.empty() )
		return false;
	const bool isQuoted = rest.front() == '"' || rest.front() == '\'';
	std::size_t end;
	if ( isQuoted ) {
		end = rest.find( rest.front(), 1 );
		if ( end == std::string_view::npos )
			return false;
		url = rest.substr( 1, end - 1 );
		++end;
	} else {
		end = std::min( isFunction ? rest.find( ')' ) : rest.find_first_of( SPACES ), rest.size() );
		url = String::trim( rest.substr( 0, end ), SPACES );
	}
	rest.remove_prefix( end );
	if ( isFunction ) {
		end = rest.find( ')' );
		rest = end == std::string_view::npos ? std::string_view{} : rest.substr( end + 1 );
	}
	media = String::trim( rest, SPACES );
	return !url.empty();
}

// A style sheet can import others without an end when a server makes them up.
static constexpr Uint32 MAX_IMPORT_DEPTH = 32;
static constexpr std::size_t MAX_IMPORTS = 256;

void StyleSheetParser::importParse( const std::string& css, std::size_t& pos, std::string& buffer,
									std::vector<std::string>& importedList ) {
	std::string::size_type endImport = findImportEnd( css, pos );

	if ( endImport == std::string::npos ) {
		endImport = css.find_first_of( "\n", pos );
		if ( endImport == std::string::npos ) {
			endImport = css.size() - 1;
		}
	}

	std::string rule( String::trim( css.substr( pos, endImport - pos ), " \t\r\n\f" ) );
	pos = endImport + 1;
	buffer.clear();

	std::string path;
	std::string mediaStr;
	if ( !splitImport( rule, path, mediaStr ) )
		return;

	// Resolve relative @import paths against the style sheet that has the rule. A single letter
	// is not a scheme but a Windows drive.
	if ( !mBaseURI.empty() && !String::startsWith( path, "http://" ) &&
		 !String::startsWith( path, "https://" ) && URI( path ).getScheme().size() != 1 ) {
		URI resolved = mBaseURI;
		resolved.resolve( URI( path ) );
		path = resolved.toString();
	}

	if ( std::find( importedList.begin(), importedList.end(), path ) != importedList.end() )
		return;

	// The ones already requested are always used, so the limit is also the one of the requests.
	if ( mImportDepth >= MAX_IMPORT_DEPTH || importedList.size() >= MAX_IMPORTS ||
		 ( mImports.size() + mMissingImports.size() >= MAX_IMPORTS &&
		   mImports.find( path ) == mImports.end() ) ) {
		Log::warning( "StyleSheetParser: too many imported style sheets, ignoring %s", path );
		return;
	}

	URI location;
	std::string importedCSS( importCSS( path, location ) );
	if ( importedCSS.empty() )
		return;
	// Before parsing it: style sheets can import each other.
	importedList.push_back( path );

	const URI baseURI = mBaseURI;
	const MediaQueryList::ptr mediaQueryList = mMediaQueryList;
	const size_t firstStyle = mStyleSheet.getStyles().size();
	mBaseURI = location;
	if ( !mediaStr.empty() )
		mMediaQueryList = MediaQueryList::parse( "@media " + mediaStr, mediaQueryList );
	++mImportDepth;
	parse( importedCSS, importedList );
	--mImportDepth;
	// Without a base URI a "url()" can be the name of a drawable of the application. The files of a
	// package don't have a URL.
	if ( mHasBaseURI && !location.getScheme().empty() )
		mStyleSheet.resolveRelativeURLs( location, firstStyle );
	mMediaQueryList = mediaQueryList;
	mBaseURI = baseURI;
}

void StyleSheetParser::keyframesParse( std::string& css, ReadState& rs, std::size_t& pos,
									   std::string& buffer ) {
	std::size_t keyframesClosePos = String::findCloseBracket( css, pos - 1, '{', '}' );

	if ( keyframesClosePos != std::string::npos ) {
		StyleSheetParser keyframeParser;
		keyframeParser.loadFromMemory( reinterpret_cast<const Uint8*>( &css[pos] ),
									   keyframesClosePos - pos );
		const std::vector<std::shared_ptr<StyleSheetStyle>>& styles =
			keyframeParser.getStyleSheet().getStyles();

		std::string name( String::trim(
			String::trim( buffer.substr( String::trim( buffer ).find_first_of( " " ) ) ), '"' ) );

		mStyleSheet.addKeyframes( KeyframesDefinition::parseKeyframes( name, styles ) );
	}

	rs = ReadingSelector;
	pos = keyframesClosePos + 1;
}

}}} // namespace EE::UI::CSS
