#ifndef EE_UI_CSS_STYLESHEETPARSER
#define EE_UI_CSS_STYLESHEETPARSER

#include <eepp/core/containers.hpp>
#include <eepp/core/string.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/system/iostream.hpp>
#include <eepp/ui/css/mediaquery.hpp>
#include <eepp/ui/css/stylesheet.hpp>
#include <eepp/ui/css/stylesheetpropertiesparser.hpp>
#include <string>
#include <vector>
using namespace EE;
using namespace EE::System;

namespace EE { namespace System {
class Pack;
}} // namespace EE::System

namespace EE { namespace UI { namespace CSS {

class EE_API StyleSheetParser {
  public:
	/** The text of imported style sheets by their URI. */
	using Imports = UnorderedMap<std::string, std::string>;

	StyleSheetParser();

	bool loadFromStream( IOStream& stream );

	bool loadFromFile( const std::string& file );

	bool loadFromMemory( const Uint8* RAWData, const Uint32& size );

	bool loadFromPack( Pack* pack, std::string filePackPath );

	bool loadFromString( const std::string& str );

	bool loadFromString( const std::string_view& str );

	void print();

	StyleSheet& getStyleSheet();

	const bool& isLoaded() const;

	void setBaseURI( const Network::URI& uri );

	void setBaseURI( const std::string& uri );

	/** The parser loads by itself the "@import" rules of files, packages and http(s). The style
	 * sheets of other schemes, or the deferred ones, have to be given here before parsing. An empty
	 * text ignores the rule. */
	void setImports( Imports imports );

	/** By default the parser downloads the imported http(s) style sheets while it parses. When
	 * they are deferred it doesn't, and they are missing imports, as the ones of other schemes. */
	void setDeferRemoteImports( bool defer );

	/** Whether the "@import" rules can read local files and packages. True by default. */
	void setAllowLocalImports( bool allow );

	const Imports& getImports() const;

	/** @return The URIs of the "@import" rules skipped because they weren't in setImports(). */
	const std::vector<std::string>& getMissingImports() const;

  protected:
	enum ReadState { ReadingSelector, ReadingProperty, ReadingComment };

	std::string mCSS;
	StyleSheet mStyleSheet;
	std::vector<std::string> mComments;
	MediaQueryList::ptr mMediaQueryList;
	bool mLoaded;
	Network::URI mBaseURI;
	Imports mImports;
	std::vector<std::string> mMissingImports;
	bool mDeferRemoteImports{ false };
	bool mAllowLocalImports{ true };
	bool mHasBaseURI{ false };
	Uint32 mImportDepth{ 0 };

	bool parse( std::string& css, std::vector<std::string>& importedList );

	int readSelector( const std::string& css, ReadState& rs, std::size_t pos, std::string& buffer );

	int readComment( const std::string& css, ReadState& rs, std::size_t pos, std::string& buffer );

	int readProperty( const std::string& css, ReadState& rs, std::size_t pos, std::string& buffer );

	/** Returns the text of an imported style sheet, and sets the URI that its own relative URLs are
	 * relative to. */
	std::string importCSS( const std::string& path, Network::URI& location );

	void mediaParse( std::string& css, ReadState& rs, std::size_t& pos, std::string& buffer,
					 std::vector<std::string>& importedList );

	void importParse( const std::string& css, std::size_t& pos, std::string& buffer,
					  std::vector<std::string>& importedList );

	void keyframesParse( std::string& css, ReadState& rs, std::size_t& pos, std::string& buffer );
};

}}} // namespace EE::UI::CSS

#endif
