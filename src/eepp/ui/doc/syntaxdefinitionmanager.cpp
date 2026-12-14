#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostreamfile.hpp>
#include <eepp/system/iostreammemory.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/luapattern.hpp>
#include <eepp/system/packregistry.hpp>
#include <eepp/system/singleton.hpp>
#include <eepp/ui/doc/hextlanguagetype.hpp>
#include <eepp/ui/doc/languages/c.hpp>
#include <eepp/ui/doc/languages/configfile.hpp>
#include <eepp/ui/doc/languages/cpp.hpp>
#include <eepp/ui/doc/languages/css.hpp>
#include <eepp/ui/doc/languages/html.hpp>
#include <eepp/ui/doc/languages/javascript.hpp>
#include <eepp/ui/doc/languages/json.hpp>
#include <eepp/ui/doc/languages/lua.hpp>
#include <eepp/ui/doc/languages/markdown.hpp>
#include <eepp/ui/doc/languages/python.hpp>
#include <eepp/ui/doc/languages/xml.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

#include <cctype>
#include <nlohmann/json.hpp>
#include <unordered_set>

using namespace EE::System;
using namespace EE::UI::Doc::Language;

using json = nlohmann::json;

namespace EE { namespace UI { namespace Doc {

class TextMateScopeMapper {
  private:
	// Define the mapping from TM scope prefixes to ecode types.
	// Use string_view for efficiency.
	// **IMPORTANT**: This vector MUST be sorted by the length of the TM prefix
	//                in DESCENDING order to ensure more specific matches are
	//                checked first (e.g., "keyword.control" before "keyword").
	//                We initialize it sorted here.
	inline static const std::vector<std::pair<std::string_view, std::string_view>> scope_map_ = {
		// -- Most Specific --
		{ "markup.underline.link", "link" },	   // Specific markup
		{ "constant.character.escape", "string" }, // Escapes within strings
		{ "variable.parameter", "parameter" },	   // Function parameters
		{ "variable.language", "literal" }, // Language constants like 'this', 'self', 'null'?
		{ "variable.identifier", "normal" },
		{ "variable.function", "function" },
		{ "storage.type", "keyword" },			// Class, struct, int, bool etc. (declaration)
		{ "entity.name.function", "function" }, // Function definition name
		{ "entity.name.type", "type" },			// Type name (class, struct, etc.) in definition
		{ "entity.name.class", "type" },		// Class name in definition
		{ "entity.name.struct", "type" },		// Struct name in definition
		{ "entity.name.interface", "type" },	// Interface name in definition
		{ "entity.name.tag", "type" },			// HTML/XML tag name
		{ "keyword.control", "keyword" },		// if, else, for, while, return etc.
		{ "keyword.operator", "operator" },		// +, -, =, and, or, etc.
		{ "punctuation.definition.comment", "comment" },
		{ "punctuation.definition.string", "string" }, // <, >, </ in HTML/XML
		{ "punctuation.definition.tag", "operator" },  // <, >, </ in HTML/XML
		{ "support.function", "function" },			   // Built-in functions (print, len)
		{ "support.type", "type" },					   // Built-in types (string, list)
		{ "support.class", "type" },				   // Built-in classes
		{ "storage.modifier", "keyword" },			   // public, private, static, const etc.
		{ "constant.numeric", "number" },			   // Numbers
		{ "constant.language", "literal" },			   // true, false, null etc.
		{ "constant.character", "string" },
		{ "constant.character.escape", "string" },
		{ "constant.other", "literal" },
		{ "constant.regexp", "string" },

		{ "meta.import", "keyword" },
		{ "meta.package", "keyword" },

		{ "comment.unused", "normal" }, // unused comments pattern
		{ "declaration.package", "literal" },
		{ "declaration.import", "literal" },
		{ "markup.heading", "keyword" },
		{ "markup.bold", "operator" },
		{ "markup.italic", "operator" },
		{ "markup.underline.link", "link" },
		{ "markup.quote", "string" },

		// -- General Categories --
		{ "declaration", "literal" },
		{ "identifier", "literal" },
		{ "literal", "literal" },
		{ "function", "function" },
		{ "number", "number" },
		{ "type", "type" },
		{ "scope", "operator" },
		{ "parameter", "parameter" },
		{ "invalid", "normal" },
		{ "external", "keyword" },
		{ "tag", "operator" },
		{ "comment", "comment" },	   // Comments
		{ "string", "string" },		   // Strings
		{ "keyword", "keyword" },	   // Any other keyword
		{ "storage", "keyword" },	   // Fallback for storage (like storage.type)
		{ "operator", "operator" },	   // Fallback for operators (less common)
		{ "punctuation", "operator" }, // General punctuation -> operator is often suitable
		{ "constant", "literal" },	   // Any other constant (fallback)
		{ "entity", "normal" },		   // General entities (fallback, often unstyled)
		{ "variable", "normal" },	   // General variables (fallback, often unstyled)
		{ "support", "normal" },	   // General support scopes (fallback)
		{ "markup", "normal" }		   // General markup (fallback)
		// "meta" scopes are intentionally left out. They define structure,
		// not usually the token type itself. If no inner scope matches,
		// it will eventually fall back to "normal".
	};

  public:
	/**
	 * @brief Maps a TextMate scope string to an ecode syntax highlighting type.
	 *
	 * This function takes a full TextMate scope string (e.g., "keyword.control.if.python")
	 * and finds the most specific matching prefix in its internal mapping table
	 * to determine the appropriate ecode type (e.g., "keyword").
	 *
	 * The matching prioritizes longer prefixes (more specific rules) over shorter ones.
	 * For example, "keyword.control.if" will match "keyword.control" -> "keyword"
	 * before it could match "keyword" -> "keyword".
	 *
	 * Scopes starting with "meta." generally describe code structure and do not
	 * directly map to a type themselves, unless a more specific inner rule matches.
	 * If no specific rule matches, the default type "normal" is returned.
	 *
	 * @param scopeName The TextMate scope string to map.
	 * @return The corresponding ecode type string (e.g., "keyword", "string", "comment", "normal").
	 */
	static std::string scopeToType( const std::string_view scopeName ) {
		if ( scopeName.empty() ) {
			return "normal"; // Default for empty scope
		}

		// Iterate through the pre-sorted map (longest prefix first)
		for ( const auto& mapping : scope_map_ ) {
			const std::string_view tmPrefix = mapping.first;
			// Check if scopeName starts with tmPrefix
			if ( scopeName.starts_with( tmPrefix ) ) {
				// Make sure it's either the full scope or followed by a '.'
				// (prevents "stringBuffer" matching "string")
				if ( scopeName.size() == tmPrefix.size() || scopeName[tmPrefix.size()] == '.' ) {
					return std::string( mapping.second ); // Return the corresponding ecode type
				}
			}
		}

		if ( scopeName.starts_with( "meta." ) )
			return scopeToType( scopeName.substr( 5 ) );

		for ( const auto& mapping : scope_map_ ) {
			const std::string_view tmPrefix = mapping.first;
			if ( String::contains( scopeName, tmPrefix ) ) {
				return std::string( mapping.second );
			}
		}

		// If no prefix matched, return the default type
		return "normal";
	}
};

SINGLETON_DECLARE_IMPLEMENTATION( SyntaxDefinitionManager )

SyntaxDefinitionManager*
SyntaxDefinitionManager::createSingleton( std::size_t reserveSpaceForLanguages ) {
	SyntaxDefinitionManager* singleton = ms_singleton.load( std::memory_order_acquire );
	if ( NULL == singleton ) {
		Lock l( ms_mutex );
		singleton = ms_singleton.load( std::memory_order_acquire );
		if ( NULL == singleton ) {
			singleton = eeNew( SyntaxDefinitionManager, ( reserveSpaceForLanguages ) );
			ms_singleton.store( singleton, std::memory_order_release );
		}
	}

	return singleton;
}

static void addPlainText() {
	SyntaxDefinitionManager::instance()->add(
		{ "Plain Text", { "%.txt$" }, {}, {}, "", {}, "plaintext" } );
}

// Syntax definitions can be directly converted from the lite (https://github.com/rxi/lite) and
// lite-plugins (https://github.com/rxi/lite-plugins) supported languages.

SyntaxDefinitionManager::SyntaxDefinitionManager( std::size_t reserveSpaceForLanguages ) {
	if ( ms_singleton.load( std::memory_order_acquire ) == nullptr )
		ms_singleton.store( this, std::memory_order_release );

	{
		Lock l( mMutex );
		mDefinitions.reserve( reserveSpaceForLanguages );
	}

	// Register some languages support.
	addPlainText();
	addC();
	addConfigFile();
	addCPP();
	addCSS();
	addHTML();
	addJavaScript();
	addJSON();
	addLua();
	addMarkdown();
	addPython();
	addXML();
}

static std::optional<nlohmann::json> serializePattern( const SyntaxPattern& ptrn,
													   const SyntaxDefinition& def ) {
	json pattern;
	auto ptrnType =
		ptrn.matchType == SyntaxPatternMatchType::RegEx
			? "regex"
			: ( ptrn.matchType == SyntaxPatternMatchType::Parser ? "parser" : "pattern" );

	// Do not export injected patterns
	if ( ptrn.matchType == SyntaxPatternMatchType::LuaPattern && ptrn.patterns.size() == 1 &&
		 ( ptrn.patterns[0] == "%s+" || ptrn.patterns[0] == "%w+%f[%s]" ) )
		return {};

	bool hasInclude = false;
	if ( ptrn.patterns.size() == 2 && ptrn.patterns[0] == "include" ) {
		hasInclude = true;
		pattern["include"] = ptrn.patterns[1];
	} else if ( ptrn.patterns.size() == 1 ) {
		pattern[ptrnType] = ptrn.patterns[0];
	} else if ( ptrn.patterns.size() ) {
		pattern[ptrnType] = ptrn.patterns;
	}

	if ( !hasInclude ) {
		if ( ptrn.typesNames.size() == 1 ) {
			pattern["type"] = ptrn.typesNames[0];
		} else if ( ptrn.typesNames.size() ) {
			pattern["type"] = ptrn.typesNames;
		}
		if ( ptrn.endTypesNames.size() == 1 ) {
			pattern["end_type"] = ptrn.endTypesNames[0];
		} else if ( ptrn.endTypesNames.size() ) {
			pattern["end_type"] = ptrn.endTypesNames;
		}
		if ( !ptrn.syntax.empty() )
			pattern["syntax"] = ptrn.syntax == def.getLanguageName() ? "$self" : ptrn.syntax;
	}

	if ( ptrn.hasContentScope() ) {
		const auto& contentPatterns = def.getRepository( ptrn.contentScopeRepoHash );
		nlohmann::json ptrns = nlohmann::json::array();
		for ( const auto& pattern : contentPatterns.patterns ) {
			auto ojptrn = serializePattern( pattern, def );
			if ( ojptrn )
				ptrns.emplace_back( std::move( *ojptrn ) );
		}
		if ( !ptrns.empty() )
			pattern["patterns"] = std::move( ptrns );
	}

	if ( !ptrn.contentTypeName.empty() )
		pattern["contentName"] = ptrn.contentTypeName;

	if ( ptrn.isApplyEndPatternLast() )
		pattern["applyEndPatternLast"] = 1;

	return pattern;
}

static json toJson( const SyntaxDefinition& def ) {

	json j;
	j["name"] = def.getLanguageName();
	if ( def.getLSPName() != String::toLower( def.getLanguageName() ) )
		j["lsp_name"] = def.getLSPName();
	j["files"] = def.getFiles();
	if ( !def.getComment().empty() )
		j["comment"] = def.getComment();
	if ( !def.getPatterns().empty() ) {
		j["patterns"] = json::array();
		for ( const auto& ptrn : def.getPatterns() ) {
			auto pattern = serializePattern( ptrn, def );
			if ( pattern )
				j["patterns"].emplace_back( std::move( *pattern ) );
		}
	}
	if ( !def.getSymbols().empty() ) {
		j["symbols"] = json::array();
		for ( const auto& sym : def.getSymbolNames() )
			j["symbols"].emplace_back( json{ json{ sym.first, sym.second } } );
	}

	if ( !def.getHeaders().empty() )
		j["headers"] = def.getHeaders();

	if ( def.getAutoCloseXMLTags() )
		j["auto_close_xml_tags"] = true;

	if ( !def.isVisible() )
		j["visible"] = false;

	if ( def.getFoldRangeType() != FoldRangeType::Undefined )
		j["fold_range_type"] = FoldRangeTypeUtil::toString( def.getFoldRangeType() );

	if ( !def.getFoldBraces().empty() ) {
		j["fold_braces"] = json::array();

		for ( const auto& fb : def.getFoldBraces() ) {
			json braces;
			braces["start"] = String( static_cast<String::StringBaseType>( fb.first ) ).toUtf8();
			braces["end"] = String( static_cast<String::StringBaseType>( fb.second ) ).toUtf8();
			j["fold_braces"].push_back( braces );
		}
	}

	if ( !def.getRepositories().empty() ) {
		j["repository"] = json::object();
		auto& repository = j["repository"];

		for ( const auto& [hash, patterns] : def.getRepositories() ) {
			std::string name = def.getRepositoryName( hash );
			if ( name.starts_with( "$CONTENT_" ) || name.starts_with( "source." ) )
				continue;

			nlohmann::json repo;
			for ( const auto& pattern : patterns.patterns ) {
				auto ojptrn = serializePattern( pattern, def );
				if ( ojptrn )
					repo.emplace_back( std::move( *ojptrn ) );
			}
			repository.emplace( name, std::move( repo ) );
		}
	}

	return j;
}

bool SyntaxDefinitionManager::save( const std::string& path,
									const std::vector<SyntaxDefinition>& def ) {
	if ( def.size() == 1 ) {
		return FileSystem::fileWrite( path, toJson( def[0] ).dump( 2 ) );
	} else if ( !def.empty() ) {
		json j = json::array();
		for ( const auto& d : def )
			j.emplace_back( toJson( d ) );
		return FileSystem::fileWrite( path, j.dump( 2 ) );
	} else {
		json j = json::array();
		Lock l( mMutex );
		for ( const auto& d : mDefinitions )
			j.emplace_back( toJson( *d.get() ) );
		return FileSystem::fileWrite( path, j.dump( 2 ) );
	}
	return false;
}

void SyntaxDefinitionManager::setLanguageExtensionsPriority(
	const std::map<std::string, std::string>& priorities ) {
	mPriorities = priorities;
}

std::optional<size_t> SyntaxDefinitionManager::getLanguageIndex( const std::string& langName ) {
	Lock l( mMutex );
	size_t pos = 0;
	for ( const auto& def : mDefinitions ) {
		if ( def->getLanguageName() == langName ) {
			return pos;
		}
		++pos;
	}
	return {};
}

static std::string str( std::string s, const std::string& prepend = "",
						const std::string& append = "", bool allowEmptyString = true ) {
	if ( s.empty() && !allowEmptyString )
		return "";
	String::replaceAll( s, "\\", "\\\\" );
	String::replaceAll( s, "\"", "\\\"" );
	return prepend + "\"" + String::escape( s ) + "\"" + append;
}

static std::string join( const std::vector<std::string>& vec, bool createCont = true,
						 bool allowReduce = false, bool setType = false, bool allowSkip = false,
						 bool addSep = false, const std::string& delim = ", " ) {
	std::string sep = addSep ? ", " : "";
	if ( vec.empty() )
		return allowSkip ? "" : ( sep + "{}" );
	if ( vec.size() == 1 && allowReduce )
		return sep + str( vec[0] );
	std::string accum = std::accumulate(
		vec.begin() + 1, vec.end(), str( vec[0] ),
		[&delim]( const std::string& a, const std::string& b ) { return a + delim + str( b ); } );
	return sep + ( createCont ? ( std::string( setType ? "std::vector<std::string>" : "" ) + "{ " +
								  accum + " }" )
							  : accum );
}

static std::string funcName( std::string name ) {
	if ( name.empty() )
		return "";
	String::replaceAll( name, " ", "" );
	String::replaceAll( name, "+", "p" );
	String::replaceAll( name, "#", "sharp" );
	name[0] = std::toupper( name[0] );
	return name;
}

static void patternToCPP( std::string& buf, const SyntaxPattern& pattern,
						  const SyntaxDefinition& def ) {
	bool allowReduce = ( ( pattern.patterns.size() == 1 && pattern.typesNames.size() <= 1 &&
						   pattern.endTypesNames.empty() ) ||
						 ( pattern.patterns.size() <= 3 && pattern.typesNames.size() <= 1 &&
						   pattern.endTypesNames.empty() &&
						   pattern.matchType == SyntaxPatternMatchType::LuaPattern ) ) &&
					   !pattern.isApplyEndPatternLast();
	bool setType = allowReduce && pattern.matchType != SyntaxPatternMatchType::LuaPattern;
	bool addPatternType = pattern.matchType != SyntaxPatternMatchType::LuaPattern ||
						  ( pattern.patterns.size() == 2 && pattern.patterns[0] == "include" );
	bool allowSkip = allowReduce;
	buf += "{ " + join( pattern.patterns ) + ", " +
		   join( pattern.typesNames, true, allowReduce, setType ) +
		   join( pattern.endTypesNames, true, false, setType, allowSkip, true ) +
		   str( pattern.syntax, ", ", "", false );
	if ( addPatternType && pattern.syntax.empty() ) {
		if ( pattern.matchType == SyntaxPatternMatchType::RegEx )
			buf += ", \"\", SyntaxPatternMatchType::RegEx";
		else if ( pattern.matchType == SyntaxPatternMatchType::Parser )
			buf += ", \"\", SyntaxPatternMatchType::Parser";
		else if ( pattern.matchType == SyntaxPatternMatchType::LuaPattern )
			buf += ", \"\", SyntaxPatternMatchType::LuaPattern";
	} else if ( addPatternType ) {
		if ( pattern.matchType == SyntaxPatternMatchType::RegEx )
			buf += ", SyntaxPatternMatchType::RegEx";
		else if ( pattern.matchType == SyntaxPatternMatchType::Parser )
			buf += ", SyntaxPatternMatchType::Parser";
		else if ( pattern.matchType == SyntaxPatternMatchType::LuaPattern )
			buf += ", SyntaxPatternMatchType::LuaPattern";
	}
	if ( pattern.hasContentScope() ) {
		const auto& patterns = def.getRepository( pattern.contentScopeRepoHash );
		buf += ", {\n";
		for ( const auto& ptrn : patterns.patterns )
			patternToCPP( buf, ptrn, def );
		buf += "\n}";
	}

	if ( pattern.isApplyEndPatternLast() ) {
		if ( !pattern.hasContentScope() )
			buf = ", {}";
		buf += ", SyntaxPattern::IsApplyEndPatternLast";
	}

	buf += " },\n";
}

std::pair<std::string, std::string> SyntaxDefinitionManager::toCPP( const SyntaxDefinition& def ) {
	const auto patternsToCPP = [&]( std::string& buf, const std::vector<SyntaxPattern>& patterns ) {
		buf += "{\n";
		for ( const auto& pattern : patterns )
			patternToCPP( buf, pattern, def );
		buf += "\n}";
	};

	std::string lang( def.getLanguageNameForFileSystem() );
	std::string func( funcName( lang ) );
	std::string header =
		"#ifndef EE_UI_DOC_" + func + "\n#define EE_UI_DOC_" + func +
		"\n#include <eepp/ui/doc/syntaxdefinition.hpp>\n\nnamespace EE { namespace UI { namespace "
		"Doc { namespace Language {\n\nextern SyntaxDefinition& add" +
		func + "();\n\n}}}}\n\n#endif\n";
	std::string buf = String::format( R"cpp(#include <eepp/ui/doc/languages/%s.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {
)cpp",
									  lang.c_str() );
	buf += "\nSyntaxDefinition& add" + func + "() {\n";
	buf += "\nreturn SyntaxDefinitionManager::instance()->add(\n\n{";
	// lang name
	buf += str( def.getLanguageName() ) + ",\n";
	// file types
	buf += join( def.getFiles() ) + ",\n";
	// patterns
	patternsToCPP( buf, def.getPatterns() );
	buf += ",\n";
	// symbols
	buf += "{\n";
	for ( const auto& symbol : def.getSymbolNames() )
		buf += "{ " + str( symbol.first ) + " , " + str( symbol.second ) + " },\n";
	buf += "\n},\n";
	buf += str( def.getComment(), "", "", true ) + ",\n";
	std::string lspName =
		def.getLSPName().empty() || def.getLSPName() == String::toLower( def.getLanguageName() )
			? ""
			: def.getLSPName();
	// headers
	buf += join( def.getHeaders() ) + ( lspName.empty() ? "" : "," ) + "\n";
	// lsp
	buf += lspName.empty() ? "" : str( def.getLSPName() );

	buf += "\n}";
	buf += ")";
	if ( !def.isVisible() )
		buf += ".setVisible( false )\n";
	if ( def.getAutoCloseXMLTags() )
		buf += ".setAutoCloseXMLTags( true )\n";

	if ( def.getFoldRangeType() != FoldRangeType::Undefined ) {
		std::string fdtn;
		switch ( def.getFoldRangeType() ) {
			case FoldRangeType::Braces:
				fdtn = "FoldRangeType::Braces";
			case FoldRangeType::Indentation:
				fdtn = "FoldRangeType::Indentation";
			case FoldRangeType::Tag:
				fdtn = "FoldRangeType::Tag";
			case FoldRangeType::Markdown:
				fdtn = "FoldRangeType::Markdown";
			case FoldRangeType::Undefined:
				break;
		}
		if ( !fdtn.empty() )
			buf += String::format( ".setFoldRangeType( %s )\n", fdtn );
	}

	if ( !def.getFoldBraces().empty() ) {
		buf += ".setFoldBraces( { ";
		for ( const auto& brace : def.getFoldBraces() ) {
			buf += String::format(
				"{ '%s', '%s' },",
				String( static_cast<String::StringBaseType>( brace.first ) ).toUtf8(),
				String( static_cast<String::StringBaseType>( brace.second ) ).toUtf8() );
		}
		buf += " } )";
	}

	if ( !def.getRepositories().empty() ) {
		buf += ".addRepositories( {\n";
		for ( const auto& repo : def.getRepositories() ) {
			std::string name = def.getRepositoryName( repo.first );
			if ( name.starts_with( "$CONTENT_" ) || name.starts_with( "source." ) )
				continue;
			buf += "\n{ \"" + name + "\", ";
			patternsToCPP( buf, repo.second.patterns );
			buf += "\n}, ";
		}
		buf += "\n} )";
	}

	buf += ";\n}\n";
	buf += "\n}}}} // namespace EE::UI::Doc::Language\n";
	return std::make_pair( std::move( header ), std::move( buf ) );
}

SyntaxDefinition& SyntaxDefinitionManager::add( SyntaxDefinition&& syntaxStyle ) {
	Lock l( mMutex );
	auto existsIt =
		std::find_if( mDefinitions.begin(), mDefinitions.end(),
					  [&syntaxStyle]( const std::shared_ptr<SyntaxDefinition>& def ) {
						  return def->getLanguageName() == syntaxStyle.getLanguageName();
					  } );
	if ( existsIt != mDefinitions.end() )
		return **existsIt;
	syntaxStyle.mLanguageIndex = mDefinitions.size();
	syntaxStyle.compile();
	mDefinitions.emplace_back( std::make_shared<SyntaxDefinition>( std::move( syntaxStyle ) ) );
	mExtensionManyLanguagesCache.clear();
	return *mDefinitions.back().get();
}

void SyntaxDefinitionManager::addPreDefinition( SyntaxPreDefinition&& preDefinition ) {
	Lock l( mMutex );
	mPreDefinitions.emplace_back( std::move( preDefinition ) );
	mExtensionManyLanguagesCache.clear();
}

const SyntaxDefinition& SyntaxDefinitionManager::getPlainDefinition() const {
	Lock l( mMutex );
	return *mDefinitions[0].get();
}

std::shared_ptr<SyntaxDefinition> SyntaxDefinitionManager::getPlainDefinitionPtr() const {
	Lock l( mMutex );
	return mDefinitions[0];
}

SyntaxDefinition& SyntaxDefinitionManager::getByExtensionRef( const std::string& filePath ) {
	return const_cast<SyntaxDefinition&>( getByExtension( filePath ) );
}

const SyntaxDefinition&
SyntaxDefinitionManager::getByLanguageName( const std::string_view& name ) const {
	Lock l( mMutex );
	for ( const auto& definition : mDefinitions ) {
		if ( definition->getLanguageName() == name ||
			 std::find_if( definition->getAlternativeNames().begin(),
						   definition->getAlternativeNames().end(),
						   [name]( const std::string& altName ) { return altName == name; } ) !=
				 definition->getAlternativeNames().end() )
			return *definition.get();
	}

	for ( const auto& preDefinition : mPreDefinitions ) {
		if ( preDefinition.name == name ||
			 std::find_if( preDefinition.alternativeNames.begin(),
						   preDefinition.alternativeNames.end(),
						   [name]( const std::string& altName ) { return altName == name; } ) !=
				 preDefinition.alternativeNames.end() ) {
			return preDefinition.load();
		}
	}

	return *mDefinitions[0].get();
}

std::shared_ptr<SyntaxDefinition>
SyntaxDefinitionManager::getLanguageDefinition( const Uint32& index ) const {
	Lock l( mMutex );
	eeASSERT( index < mDefinitions.size() );
	return mDefinitions[index];
}

const SyntaxDefinition& SyntaxDefinitionManager::getByLanguageIndex( const Uint32& index ) const {
	Lock l( mMutex );
	eeASSERT( index < mDefinitions.size() );
	return *mDefinitions[index].get();
}

const SyntaxDefinition&
SyntaxDefinitionManager::getByLanguageNameInsensitive( const std::string_view& name ) const {
	Lock l( mMutex );
	for ( const auto& definition : mDefinitions ) {
		if ( String::iequals( definition->getLanguageName(), name ) ||
			 std::find_if( definition->getAlternativeNames().begin(),
						   definition->getAlternativeNames().end(),
						   [name]( const std::string& altName ) {
							   return String::iequals( altName, name );
						   } ) != definition->getAlternativeNames().end() )
			return *definition.get();
	}

	for ( const auto& preDefinition : mPreDefinitions ) {
		if ( String::iequals( preDefinition.getLanguageName(), name ) ||
			 std::find_if( preDefinition.getAlternativeNames().begin(),
						   preDefinition.getAlternativeNames().end(),
						   [name]( const std::string& altName ) {
							   return String::iequals( altName, name );
						   } ) != preDefinition.getAlternativeNames().end() )
			return preDefinition.load();
	}

	return *mDefinitions[0].get();
}

const SyntaxDefinition&
SyntaxDefinitionManager::getByLSPName( const std::string_view& name ) const {
	Lock l( mMutex );
	for ( const auto& definition : mDefinitions ) {
		if ( definition->getLSPName() == name )
			return *definition.get();
	}
	for ( const auto& preDefinition : mPreDefinitions ) {
		if ( preDefinition.getLSPName() == name )
			return preDefinition.load();
	}
	return *mDefinitions[0].get();
}

std::vector<std::string> SyntaxDefinitionManager::getLanguageNames() const {
	Lock l( mMutex );
	std::unordered_set<std::string> names;
	for ( auto& definition : mDefinitions ) {
		if ( definition->isVisible() )
			names.insert( definition->getLanguageName() );
	}
	for ( auto& preDefinition : mPreDefinitions )
		names.insert( preDefinition.getLanguageName() );
	std::vector<std::string> vnames;
	vnames.reserve( names.size() );
	for ( auto& name : names )
		vnames.emplace_back( std::move( name ) );
	std::sort( vnames.begin(), vnames.end() );
	return vnames;
}

std::vector<std::string> SyntaxDefinitionManager::getExtensionsPatternsSupported() const {
	Lock l( mMutex );
	std::unordered_set<std::string> exts;
	exts.reserve( mDefinitions.size() );
	for ( auto& definition : mDefinitions )
		for ( auto& pattern : definition->getFiles() )
			exts.insert( pattern );

	for ( auto& preDefinition : mPreDefinitions )
		for ( auto& pattern : preDefinition.getFiles() )
			exts.insert( pattern );

	std::vector<std::string> vexts;
	vexts.reserve( exts.size() );
	for ( auto& ext : exts )
		vexts.emplace_back( std::move( ext ) );
	std::sort( vexts.begin(), vexts.end() );
	return vexts;
}

static std::vector<std::string> fileExtensionsFromPattern( std::string_view pattern ) {
	if ( pattern.size() < 4 || !pattern.starts_with( "%." ) || pattern.back() != '$' )
		return {};
	pattern.remove_prefix( 2 );
	pattern.remove_suffix( 1 );
	std::vector<std::string> extensions( 1 );
	for ( size_t i = 0; i < pattern.size(); ++i ) {
		char character = pattern[i];
		if ( character == '%' ) {
			if ( ++i >= pattern.size() || std::isalnum( static_cast<unsigned char>( pattern[i] ) ) )
				return {};
			character = pattern[i];
		} else if ( !std::isalnum( static_cast<unsigned char>( character ) ) && character != '_' ) {
			return {};
		}
		for ( auto& extension : extensions )
			extension += character;
		if ( i + 1 < pattern.size() && pattern[i + 1] == '?' ) {
			const auto variants = extensions.size();
			for ( size_t variant = 0; variant < variants; ++variant ) {
				auto withoutOptional = extensions[variant];
				withoutOptional.pop_back();
				extensions.emplace_back( std::move( withoutOptional ) );
			}
			++i;
		}
	}
	return extensions;
}

std::vector<std::string> SyntaxDefinitionManager::getFileExtensions() const {
	Lock l( mMutex );
	std::unordered_set<std::string> extensions;
	auto addPatterns = [&extensions]( const auto& definition ) {
		for ( const auto& pattern : definition.getFiles() ) {
			for ( auto& extension : fileExtensionsFromPattern( pattern ) ) {
				String::toLowerInPlace( extension );
				extensions.emplace( std::move( extension ) );
			}
		}
	};
	for ( const auto& definition : mDefinitions )
		addPatterns( *definition );
	for ( const auto& definition : mPreDefinitions )
		addPatterns( definition );

	std::vector<std::string> sortedExtensions;
	sortedExtensions.reserve( extensions.size() );
	for ( auto& extension : extensions )
		sortedExtensions.emplace_back( std::move( extension ) );
	std::sort( sortedExtensions.begin(), sortedExtensions.end() );
	return sortedExtensions;
}

const SyntaxDefinition* SyntaxDefinitionManager::getPtrByLSPName( const std::string& name ) const {
	Lock l( mMutex );
	for ( const auto& definition : mDefinitions ) {
		if ( definition->getLSPName() == name )
			return definition.get();
	}
	for ( const auto& preDefinition : mPreDefinitions ) {
		if ( preDefinition.getLSPName() == name )
			return &preDefinition.load();
	}
	return nullptr;
}

static SyntaxPattern parsePattern( const nlohmann::json& pattern ) {
	std::vector<std::string> type;
	std::vector<std::string> endType;
	std::vector<std::string> ptrns;
	std::vector<SyntaxPattern> subPatterns;
	auto ctype = SyntaxPatternMatchType::LuaPattern;
	std::string contentTypeName;
	SyntaxStyleType contentType{ SyntaxStyleEmpty() };
	std::string syntax;
	bool applyEndPatternLast{ false };

	const auto fillTypes = []( const nlohmann::json& captures, std::vector<std::string>& type,
							   const nlohmann::json& parent ) {
		Uint64 totalCaptures = 0;
		for ( const auto& [capNumStr, _] : captures.items() ) {
			Uint64 num;
			if ( String::fromString( num, capNumStr ) )
				totalCaptures = eemax( totalCaptures, num + 1 );
		}

		for ( Uint64 i = 0; i < totalCaptures; i++ ) {
			auto capNumStr = String::toString( i );
			if ( captures.contains( capNumStr ) && captures[capNumStr].contains( "name" ) ) {
				auto ctype =
					TextMateScopeMapper::scopeToType( captures[capNumStr].value( "name", "" ) );
				if ( i < type.size() )
					type[i] = ctype;
				else
					type.emplace_back( ctype );
			} else if ( parent.contains( "name" ) ) {
				auto ctype = TextMateScopeMapper::scopeToType( parent.value( "name", "" ) );
				if ( i < type.size() )
					type[i] = ctype;
				else
					type.emplace_back( ctype );
			} else {
				type.emplace_back( "normal" );
			}
		}
	};

	// Assume TextMate pattern
	if ( pattern.contains( "name" ) || pattern.contains( "contentName" ) ||
		 pattern.contains( "begin" ) || pattern.contains( "match" ) ) {
		ctype = SyntaxPatternMatchType::RegEx;

		if ( type.empty() && pattern.contains( "name" ) ) {
			type.emplace_back( TextMateScopeMapper::scopeToType( pattern.value( "name", "" ) ) );
		}

		if ( pattern.contains( "contentName" ) ) {
			contentTypeName = pattern.value( "contentName", "" );
			contentType = toSyntaxStyleType( TextMateScopeMapper::scopeToType( contentTypeName ) );
		}

		if ( pattern.contains( "beginCaptures" ) )
			fillTypes( pattern["beginCaptures"], type, pattern );

		if ( pattern.contains( "endCaptures" ) )
			fillTypes( pattern["endCaptures"], endType, pattern );

		if ( pattern.contains( "captures" ) )
			fillTypes( pattern["captures"], type, pattern );

		if ( pattern.contains( "match" ) && pattern["match"].is_string() ) {
			ptrns.emplace_back( pattern.value( "match", "" ) );
		} else if ( pattern.contains( "include" ) ) {
			ptrns.emplace_back( "include" );
			ptrns.emplace_back( pattern.value( "include", "" ) );
		}

		if ( pattern.contains( "begin" ) )
			ptrns.emplace_back( pattern.value( "begin", "" ) );

		if ( pattern.contains( "end" ) ) {
			ptrns.emplace_back( pattern.value( "end", "" ) );

			if ( pattern.contains( "applyEndPatternLast" ) )
				applyEndPatternLast = true;
		}
		// Sub-languages / Sub patterns?
		if ( pattern.contains( "patterns" ) && !pattern["patterns"].empty() &&
			 pattern["patterns"].is_array() ) {
			const auto& patterns = pattern["patterns"];
			if ( patterns.size() == 1 && patterns[0].is_object() ) {
				if ( patterns[0].contains( "name" ) && patterns[0].contains( "match" ) &&
					 patterns[0].value( "name", "" ).starts_with( "constant.character.escape" ) ) {
					ptrns.emplace_back( patterns[0].value( "match", "" ) );
				} else {
					subPatterns.push_back( parsePattern( patterns[0] ) );
				}
			} else {
				subPatterns.reserve( patterns.size() );
				for ( const auto& subPattern : patterns )
					subPatterns.push_back( parsePattern( subPattern ) );
			}
		}

		if ( type.empty() && ( pattern.contains( "name" ) || pattern.contains( "begin" ) ) ) {
			type.emplace_back( "normal" );
		}

	} else {
		if ( pattern.contains( "syntax" ) && pattern["syntax"].is_string() )
			syntax = pattern.value( "syntax", "" );

		if ( pattern.contains( "type" ) ) {
			if ( pattern["type"].is_array() ) {
				for ( const auto& t : pattern["type"] ) {
					if ( t.is_string() )
						type.emplace_back( t.get<std::string>() );
				}
			} else if ( pattern["type"].is_string() ) {
				type.emplace_back( pattern["type"] );
			}
		} else {
			type.emplace_back( "normal" );
		}

		if ( pattern.contains( "end_type" ) ) {
			if ( pattern["end_type"].is_array() ) {
				for ( const auto& t : pattern["end_type"] ) {
					if ( t.is_string() )
						endType.emplace_back( t.get<std::string>() );
				}
			} else if ( pattern["end_type"].is_string() ) {
				endType.emplace_back( pattern["end_type"] );
			}
		}

		if ( pattern.contains( "include" ) ) {
			ptrns.emplace_back( "include" );
			ptrns.emplace_back( pattern.value( "include", "" ) );
		} else if ( pattern.contains( "pattern" ) ) {
			if ( pattern["pattern"].is_array() ) {
				const auto& ptrnIt = pattern["pattern"];
				for ( const auto& ptrn : ptrnIt )
					ptrns.emplace_back( ptrn );
			} else if ( pattern["pattern"].is_string() ) {
				ptrns.emplace_back( pattern["pattern"] );
			}
		} else if ( pattern.contains( "regex" ) ) {
			ctype = SyntaxPatternMatchType::RegEx;
			if ( pattern["regex"].is_array() ) {
				const auto& ptrnIt = pattern["regex"];
				for ( const auto& ptrn : ptrnIt )
					ptrns.emplace_back( ptrn );
			} else if ( pattern["regex"].is_string() ) {
				ptrns.emplace_back( pattern["regex"] );
			}
		} else if ( pattern.contains( "parser" ) ) {
			ctype = SyntaxPatternMatchType::Parser;
			if ( pattern["parser"].is_array() ) {
				const auto& ptrnIt = pattern["parser"];
				for ( const auto& ptrn : ptrnIt )
					ptrns.emplace_back( ptrn );
			} else if ( pattern["parser"].is_string() ) {
				ptrns.emplace_back( pattern["parser"] );
			}
		}

		// Sub-languages / Sub patterns?
		if ( pattern.contains( "patterns" ) && !pattern["patterns"].empty() &&
			 pattern["patterns"].is_array() ) {
			const auto& patterns = pattern["patterns"];
			subPatterns.reserve( patterns.size() );
			for ( const auto& subPattern : patterns )
				subPatterns.push_back( parsePattern( subPattern ) );
		}

		if ( type.empty() && ( pattern.contains( "name" ) || pattern.contains( "begin" ) ) ) {
			type.emplace_back( "normal" );
		}
	}

	eeASSERT( !ptrns.empty() );

	SyntaxPattern ptrn( std::move( ptrns ), std::move( type ), std::move( endType ), syntax, ctype,
						std::move( subPatterns ) );

	if ( applyEndPatternLast )
		ptrn.flags |= SyntaxPattern::Flags::IsApplyEndPatternLast;

	if ( contentType != SyntaxStyleEmpty() ) {
		ptrn.contentTypeName = std::move( contentTypeName );
		ptrn.contentType = contentType;
		if ( SyntaxStyleTypes::needsToBeCached( contentType ) ) {
			SyntaxPattern::SyntaxStyleTypeCache[contentType] = ptrn.contentTypeName;
		}
	}
	return ptrn;
}

static SyntaxDefinition loadTextMateLanguage( const nlohmann::json& json, SyntaxDefinition& def ) {
	if ( json.contains( "fileTypes" ) && json["fileTypes"].is_array() ) {
		const auto& files = json["fileTypes"];
		for ( const auto& file : files )
			if ( file.is_string() ) {
				auto ext( file.get<std::string>() );
				def.addFileType( ( !String::contains( ext, "." ) ? "%." : "" ) + ext + "$" );
			}
	} else if ( json.contains( "filetypes" ) && json["filetypes"].is_array() ) {
		const auto& files = json["filetypes"];
		for ( const auto& file : files )
			if ( file.is_string() ) {
				auto ext( file.get<std::string>() );
				def.addFileType( ( !String::contains( ext, "." ) ? "%." : "" ) + ext + "$" );
			}
	} else if ( json.contains( "scopeName" ) && json["scopeName"].is_string() ) {
		const auto& scopeName = json.value( "scopeName", "" );
		def.addFileType( "%." + FileSystem::fileExtension( scopeName ) + "$" );
	}
	def.compile();
	return def;
}

static void parseRepositoryItem( SyntaxDefinition& def, const std::string& name,
								 const nlohmann::json& item ) {
	std::vector<SyntaxPattern> ptrns;
	if ( item.contains( "match" ) || item.contains( "begin" ) ) {
		ptrns.emplace_back( parsePattern( item ) );
	} else if ( item.contains( "patterns" ) && item["patterns"].is_array() ) {
		const auto& patterns = item["patterns"];
		for ( const auto& pattern : patterns ) {
			if ( pattern.size() == 1 && pattern.contains( "comment" ) )
				continue;
			if ( !( pattern.contains( "match" ) || pattern.contains( "begin" ) ) &&
				 pattern.contains( "patterns" ) && pattern["patterns"].is_array() ) {
				// Maybe do this recursive later, not a very common pattern
				const auto& subPatterns = pattern["patterns"];
				for ( const auto& subPattern : subPatterns ) {
					if ( subPattern.size() == 1 && subPattern.contains( "comment" ) )
						continue;
					ptrns.emplace_back( parsePattern( subPattern ) );
				}
			} else
				ptrns.emplace_back( parsePattern( pattern ) );
		}
	} else if ( item.is_array() ) {
		for ( const auto& pattern : item )
			ptrns.emplace_back( parsePattern( pattern ) );
	}

	if ( item.contains( "repository" ) && item["repository"].is_object() ) {
		for ( const auto& [iname, iitem] : item["repository"].items() ) {
			parseRepositoryItem( def, iname, iitem );
		}
	}

	auto rname( name );
	def.addRepository( std::move( rname ), std::move( ptrns ) );
};

static SyntaxDefinition loadLanguage( const nlohmann::json& json ) {
	SyntaxDefinition def;

	try {
		def.setLanguageName( json.value( "name", "" ) );

		if ( json.contains( "patterns" ) && json["patterns"].is_array() ) {
			const auto& patterns = json["patterns"];
			for ( const auto& pattern : patterns )
				def.addPattern( parsePattern( pattern ) );
		}

		if ( json.contains( "repository" ) && json["repository"].is_object() ) {
			const auto& repository = json["repository"];
			for ( const auto& [name, item] : repository.items() )
				parseRepositoryItem( def, name, item );
		}

		if ( ( json.contains( "$schema" ) && json["$schema"].is_string() &&
			   String::contains( json.value( "$schema", "" ), "tmlanguage.json" ) ) ||
			 json.contains( "scopeName" ) /* assume tmlanguage */ ) {
			return loadTextMateLanguage( json, def );
		}

		if ( json.contains( "lsp_name" ) && json["lsp_name"].is_string() )
			def.setLSPName( json["lsp_name"].get<std::string>() );

		if ( json.contains( "files" ) ) {
			if ( json["files"].is_array() ) {
				const auto& files = json["files"];
				for ( const auto& file : files ) {
					def.addFileType( file );
				}
			} else if ( json["files"].is_string() ) {
				def.addFileType( json["files"].get<std::string>() );
			}
		}

		def.setComment( json.value( "comment", "" ) );

		if ( json.contains( "symbols" ) ) {
			if ( json["symbols"].is_array() ) {
				const auto& symbols = json["symbols"];
				for ( const auto& symbol : symbols ) {
					for ( auto& el : symbol.items() ) {
						def.addSymbol( el.key(), el.value() );
					}
				}
			} else if ( json["symbols"].is_object() ) {
				for ( const auto& [key, value] : json["symbols"].items() ) {
					def.addSymbol( key, value );
				}
			}
		}

		if ( json.contains( "headers" ) && json["headers"].is_array() ) {
			const auto& headers = json["headers"];
			std::vector<std::string> hds;
			if ( headers.is_array() ) {
				for ( const auto& header : headers ) {
					if ( header.is_string() )
						hds.emplace_back( header.get<std::string>() );
				}
			} else if ( headers.is_string() ) {
				hds.emplace_back( headers.get<std::string>() );
			}
			if ( !hds.empty() )
				def.setHeaders( hds );
		}

		if ( json.contains( "visible" ) && json["visible"].is_boolean() )
			def.setVisible( json["visible"].get<bool>() );

		if ( json.contains( "auto_close_xml_tags" ) && json["auto_close_xml_tags"].is_boolean() )
			def.setAutoCloseXMLTags( json["auto_close_xml_tags"].get<bool>() );

		if ( json.contains( "extension_priority" ) && json["extension_priority"].is_boolean() )
			def.setExtensionPriority( json["extension_priority"].get<bool>() );

		if ( json.contains( "case_insensitive" ) && json["case_insensitive"].is_boolean() )
			def.setCaseInsensitive( json["case_insensitive"].get<bool>() );

		if ( json.contains( "fold_range_type" ) && json["fold_range_type"].is_string() ) {
			def.setFoldRangeType(
				FoldRangeTypeUtil::fromString( json["fold_range_type"].get<std::string>() ) );
		}

		if ( json.contains( "fold_braces" ) && json["fold_braces"].is_array() ) {
			const auto& foldBraces = json["fold_braces"];
			std::vector<std::pair<Int64, Int64>> folds;

			for ( const auto& fold : foldBraces ) {
				if ( fold.is_object() && fold.contains( "start" ) && fold.contains( "end" ) ) {
					auto start = String::fromUtf8( fold.value( "start", "" ) );
					auto end = String::fromUtf8( fold.value( "end", "" ) );
					if ( !start.empty() && !end.empty() )
						folds.emplace_back( start[0], end[0] );
				}
			}

			def.setFoldBraces( folds );
		}

		def.compile();
	} catch ( const json::exception& e ) {
		Log::error( "SyntaxDefinition loadLanguage failed:\n%s", e.what() );
	}

	return def;
}

bool SyntaxDefinitionManager::loadFromStream( IOStream& stream,
											  std::vector<std::string>* addedLangs ) {
	if ( stream.getSize() == 0 )
		return false;
	std::string buffer;
	buffer.resize( stream.getSize() );
	stream.read( buffer.data(), buffer.size() );

	try {
		auto j = nlohmann::json::parse( buffer, nullptr, true, true );

		if ( j.is_array() ) {
			for ( const auto& lang : j ) {
				auto res = loadLanguage( lang );
				if ( !res.getLanguageName().empty() ) {
					auto pos = getLanguageIndex( res.getLanguageName() );
					if ( pos.has_value() ) {
						if ( addedLangs )
							addedLangs->push_back( res.getLanguageName() );
						res.mLanguageIndex = *pos;
						Lock l( mMutex );
						mDefinitions[pos.value()] =
							std::make_shared<SyntaxDefinition>( std::move( res ) );
						mExtensionManyLanguagesCache.clear();
					} else {
						if ( addedLangs )
							addedLangs->push_back( res.getLanguageName() );
						Lock l( mMutex );
						res.mLanguageIndex = mDefinitions.size();
						mDefinitions.emplace_back(
							std::make_shared<SyntaxDefinition>( std::move( res ) ) );
						mExtensionManyLanguagesCache.clear();
					}
				}
			}
		} else {
			auto res = loadLanguage( j );
			if ( !res.getLanguageName().empty() ) {
				auto pos = getLanguageIndex( res.getLanguageName() );
				if ( pos.has_value() ) {
					if ( addedLangs )
						addedLangs->push_back( res.getLanguageName() );
					res.mLanguageIndex = *pos;
					Lock l( mMutex );
					mDefinitions[pos.value()] =
						std::make_shared<SyntaxDefinition>( std::move( res ) );
					mExtensionManyLanguagesCache.clear();
				} else {
					if ( addedLangs )
						addedLangs->push_back( res.getLanguageName() );
					Lock l( mMutex );
					res.mLanguageIndex = mDefinitions.size();
					mDefinitions.emplace_back(
						std::make_shared<SyntaxDefinition>( std::move( res ) ) );
					mExtensionManyLanguagesCache.clear();
				}
			}
		}
	} catch ( const nlohmann::json::exception& e ) {
		Log::error( "SyntaxDefinition load failed:\n%s", e.what() );
		return false;
	}

	return true;
}

bool SyntaxDefinitionManager::loadFromStream( IOStream& stream ) {
	return loadFromStream( stream, nullptr );
}

bool SyntaxDefinitionManager::loadFromFile( const std::string& fpath ) {
	if ( FileSystem::fileExists( fpath ) ) {
		IOStreamFile IOS( fpath );

		return loadFromStream( IOS );
	} else if ( PackRegistry::instance()->isFallbackToPacksActive() ) {
		std::string tgPath( fpath );

		Pack* tPack = PackRegistry::instance()->exists( tgPath );

		if ( NULL != tPack ) {
			return loadFromPack( tPack, tgPath );
		}
	}
	return false;
}

bool SyntaxDefinitionManager::loadFromMemory( const Uint8* data, const Uint32& dataSize ) {
	IOStreamMemory IOS( (const char*)data, dataSize );
	return loadFromStream( IOS );
}

bool SyntaxDefinitionManager::loadFromPack( Pack* Pack, const std::string& filePackPath ) {
	if ( NULL != Pack && Pack->isOpen() && -1 != Pack->exists( filePackPath ) ) {
		ScopedBuffer buffer;
		Pack->extractFileToMemory( filePackPath, buffer );
		return loadFromMemory( buffer.get(), buffer.length() );
	}
	return false;
}

void SyntaxDefinitionManager::loadFromFolder( const std::string& folderPath ) {
	if ( !FileSystem::isDirectory( folderPath ) )
		return;
	auto files = FileSystem::filesInfoGetInPath( folderPath );
	if ( files.empty() )
		return;
	for ( const auto& file : files ) {
		if ( file.isRegularFile() && file.isReadable() && file.getExtension() == "json" )
			loadFromFile( file.getFilepath() );
	}
}

std::vector<const SyntaxDefinition*>
SyntaxDefinitionManager::languagesThatSupportExtension( std::string extension ) const {
	std::unordered_set<const SyntaxDefinition*> langs;
	if ( extension.empty() )
		return {};

	if ( extension[0] != '.' )
		extension = '.' + extension;

	{
		Lock l( mMutex );
		for ( const auto& definition : mDefinitions ) {
			for ( const auto& ext : definition->getFiles() ) {
				if ( String::startsWith( ext, "%." ) || String::startsWith( ext, "^" ) ||
					 String::endsWith( ext, "$" ) ) {
					LuaPattern words( ext );
					int start, end;
					if ( words.find( extension, start, end ) ) {
						langs.insert( definition.get() );
						break;
					}
				} else if ( extension == ext ) {
					langs.insert( definition.get() );
					break;
				}
			}
		}
	}

	{
		Lock l( mMutex );
		for ( const auto& preDefinition : mPreDefinitions ) {
			for ( const auto& ext : preDefinition.getFiles() ) {
				if ( std::find_if( langs.begin(), langs.end(),
								   [&preDefinition]( const SyntaxDefinition* sdf ) {
									   return preDefinition.getLanguageName() ==
											  sdf->getLanguageName();
								   } ) != langs.end() )
					continue;

				if ( String::startsWith( ext, "%." ) || String::startsWith( ext, "^" ) ||
					 String::endsWith( ext, "$" ) ) {
					LuaPattern words( ext );
					int start, end;
					if ( words.find( extension, start, end ) ) {
						langs.insert( &preDefinition.load() );
						break;
					}
				} else if ( extension == ext ) {
					langs.insert( &preDefinition.load() );
					break;
				}
			}
		}
	}

	std::vector<const SyntaxDefinition*> vlangs;
	vlangs.reserve( langs.size() );
	for ( const auto& l : langs )
		vlangs.push_back( l );
	return vlangs;
}

bool SyntaxDefinitionManager::extensionCanRepresentManyLanguages( std::string extension ) const {
	if ( extension.empty() )
		return false;
	if ( extension[0] != '.' )
		extension = '.' + extension;

	Lock l( mMutex );
	if ( auto it = mExtensionManyLanguagesCache.find( extension );
		 it != mExtensionManyLanguagesCache.end() )
		return it->second;

	auto supportsExtension = [&extension]( const std::vector<std::string>& files ) {
		for ( const auto& ext : files ) {
			if ( String::startsWith( ext, "%." ) || String::startsWith( ext, "^" ) ||
				 String::endsWith( ext, "$" ) ) {
				LuaPattern pattern( ext );
				int start, end;
				if ( pattern.find( extension, start, end ) )
					return true;
			} else if ( extension == ext ) {
				return true;
			}
		}
		return false;
	};

	const std::string* matchedLanguage = nullptr;
	auto foundDifferentLanguage = [&matchedLanguage]( const std::string& language ) {
		if ( !matchedLanguage ) {
			matchedLanguage = &language;
			return false;
		}
		return *matchedLanguage != language;
	};

	for ( const auto& definition : mDefinitions ) {
		if ( supportsExtension( definition->getFiles() ) &&
			 foundDifferentLanguage( definition->getLanguageName() ) ) {
			mExtensionManyLanguagesCache.emplace( extension, true );
			return true;
		}
	}

	for ( const auto& preDefinition : mPreDefinitions ) {
		if ( supportsExtension( preDefinition.getFiles() ) &&
			 foundDifferentLanguage( preDefinition.getLanguageName() ) ) {
			mExtensionManyLanguagesCache.emplace( extension, true );
			return true;
		}
	}

	mExtensionManyLanguagesCache.emplace( std::move( extension ), false );
	return false;
}

const SyntaxDefinition* SyntaxDefinitionManager::needsHFallback( HExtLanguageType langType,
																 const std::string& lspName,
																 const std::string& ext,
																 std::string_view buffer ) const {
	if ( lspName != "c" || !( ext == "h" || ext == ".h" || ext == "%.h$" || ext == "%.h%.in$" ) )
		return nullptr;
	switch ( langType ) {
		case HExtLanguageType::AutoDetect: {
			return &getByLSPName( HExtLanguageTypeHelper::toString(
				HExtLanguageTypeHelper::detectLanguage( buffer ) ) );
		}
		case HExtLanguageType::C:
			return &getByLSPName( "c" );
		case HExtLanguageType::CPP:
			return &getByLSPName( "cpp" );
		case HExtLanguageType::ObjectiveC:
			return &getByLSPName( "objective-c" );
		case HExtLanguageType::ObjectiveCPP:
			return &getByLSPName( "objective-cpp" );
	}
	return nullptr;
}

const SyntaxDefinition&
SyntaxDefinitionManager::getByExtension( const std::string& filePath ) const {
	std::string extension( FileSystem::fileExtension( filePath ) );
	std::string fileName( FileSystem::fileNameFromPath( filePath ) );

	bool extHasMultipleLangs = extensionCanRepresentManyLanguages( extension );
	auto priorityLanguage = mPriorities.end();
	if ( extHasMultipleLangs ) {
		priorityLanguage = mPriorities.find( extension );
		const SyntaxDefinition* def = nullptr;
		if ( priorityLanguage != mPriorities.end() &&
			 ( def = getPtrByLSPName( priorityLanguage->second ) ) ) {
			return *def;
		}
	}

	// Use the filename instead
	if ( extension.empty() )
		extension = FileSystem::fileNameFromPath( filePath );

	const SyntaxDefinition* def = nullptr;

	Lock l( mMutex );
	if ( !extension.empty() ) {
		for ( const auto& definition : mDefinitions ) {
			if ( &definition == &mDefinitions[0] ) // Ignore Plain text
				continue;

			for ( const auto& ext : definition->getFiles() ) {
				if ( String::startsWith( ext, "%." ) || String::startsWith( ext, "^" ) ||
					 String::endsWith( ext, "$" ) ) {
					LuaPattern words( ext );
					int start, end;
					if ( words.find( fileName, start, end ) ) {
						if ( extHasMultipleLangs && !definition->hasExtensionPriority() ) {
							def = definition.get();
							continue;
						}

						return *definition.get();
					}
				} else if ( extension == ext ) {
					if ( extHasMultipleLangs && !definition->hasExtensionPriority() ) {
						def = definition.get();
						continue;
					}

					return *definition.get();
				}
			}
		}

		for ( const auto& preDefinition : mPreDefinitions ) {
			for ( const auto& ext : preDefinition.getFiles() ) {
				if ( String::startsWith( ext, "%." ) || String::startsWith( ext, "^" ) ||
					 String::endsWith( ext, "$" ) ) {
					LuaPattern words( ext );
					int start, end;
					if ( words.find( fileName, start, end ) ) {
						if ( extHasMultipleLangs && !preDefinition.hasExtensionPriority() ) {
							def = &preDefinition.load();
							continue;
						}

						return preDefinition.load();
					}
				} else if ( extension == ext ) {
					if ( extHasMultipleLangs && !preDefinition.hasExtensionPriority() ) {
						def = &preDefinition.load();
						continue;
					}

					return preDefinition.load();
				}
			}
		}
	}

	return def != nullptr ? *def : *mDefinitions[0].get();
}

const SyntaxDefinition& SyntaxDefinitionManager::getByHeader( std::string_view header,
															  const std::string& filePath,
															  HExtLanguageType langType ) const {
	Lock l( mMutex );
	if ( !header.empty() ) {
		for ( auto definition = mDefinitions.rbegin(); definition != mDefinitions.rend();
			  ++definition ) {
			auto needsHDef = needsHFallback( langType, definition->get()->getLSPName(),
											 FileSystem::fileExtension( filePath ), header );
			if ( needsHDef )
				return *needsHDef;

			for ( const auto& hdr : definition->get()->getHeaders() ) {
				LuaPattern words( hdr );
				int start, end;
				if ( words.find( header.data(), start, end, 0, header.size(), 0 ) ) {
					return *definition->get();
				}
			}
		}

		for ( auto preDefinition = mPreDefinitions.rbegin();
			  preDefinition != mPreDefinitions.rend(); ++preDefinition ) {
			auto needsHDef = needsHFallback( langType, preDefinition->getLSPName(),
											 FileSystem::fileExtension( filePath ), header );
			if ( needsHDef )
				return *needsHDef;

			for ( const auto& hdr : preDefinition->getHeaders() ) {
				LuaPattern words( hdr );
				int start, end;
				if ( words.find( header.data(), start, end, 0, header.size() ) ) {
					return preDefinition->load();
				}
			}
		}
	}

	return *mDefinitions[0].get();
}

const SyntaxDefinition& SyntaxDefinitionManager::getByPath( const std::string& filePath ) const {
	static const auto KNOWN_CPP_PATHS = {
		"**/include/c++/**",
	};

	for ( auto path : KNOWN_CPP_PATHS )
		if ( String::globMatch( filePath, path, true ) )
			return findFromString( "cpp" );

	Lock l( mMutex );
	return *mDefinitions[0].get();
}

const SyntaxDefinition&
SyntaxDefinitionManager::getByFileAssociations( const std::string& filePath ) const {
	const SyntaxDefinition* def = &getPlainDefinition();
	Lock l( mFileAssociationsMutex );
	if ( !mFileAssociations.empty() ) {
		for ( const auto& [glob, lang] : mFileAssociations ) {
			if ( String::globMatch( filePath, glob ) ) {
				def = &findFromString( lang );
				if ( def != &getPlainDefinition() )
					return *def;
			}
		}
	}
	return *def;
}

const SyntaxDefinition& SyntaxDefinitionManager::find( const std::string& filePath,
													   std::string_view header,
													   HExtLanguageType langType ) {
	const SyntaxDefinition* def = &getByFileAssociations( filePath );
	if ( def != &getPlainDefinition() )
		return *def;

	def = &getByHeader( header, filePath, langType );
	if ( def != &getPlainDefinition() ) {
		// An explicit extension priority can disambiguate formats that share an HTML header.
		const auto& extension = getByExtension( filePath );
		return extension.hasExtensionPriority() ? extension : *def;
	}

	def = &getByExtension( filePath );
	if ( def != &getPlainDefinition() )
		return *def;

	def = &getByPath( filePath );
	if ( def != &getPlainDefinition() )
		return *def;

	return *def;
}

std::shared_ptr<SyntaxDefinition> SyntaxDefinitionManager::findPtr( const std::string& filePath,
																	std::string_view header,
																	HExtLanguageType hLangType ) {
	auto def = find( filePath, header, hLangType );
	return mDefinitions[def.getLanguageIndex()];
}

const SyntaxDefinition&
SyntaxDefinitionManager::findFromString( const std::string_view& lang ) const {
	const SyntaxDefinition* syn = &getByLSPName( lang );
	if ( syn != &getPlainDefinition() )
		return *syn;

	syn = &getByLanguageName( lang );
	if ( syn != &getPlainDefinition() )
		return *syn;

	syn = &getByLanguageNameInsensitive( lang );
	if ( syn != &getPlainDefinition() )
		return *syn;
	return getPlainDefinition();
}

const std::map<std::string, std::string>& SyntaxDefinitionManager::getLanguageExtensionsPriority() {
	return mPriorities;
}

std::size_t SyntaxDefinitionManager::count() const {
	Lock l( mMutex );
	return mDefinitions.size();
}

bool SyntaxDefinitionManager::isFileFormatSupported( const std::string& filePath,
													 std::string_view header ) {
	SyntaxDefinition* plainTextPtr = nullptr;
	{
		Lock l( mMutex );
		plainTextPtr = mDefinitions[0].get();
	}
	return &find( filePath, header ) != plainTextPtr ||
		   FileSystem::fileExtension( filePath ) == "txt";
}

void SyntaxDefinitionManager::resetFileAssociations() {
	Lock l( mFileAssociationsMutex );
	mFileAssociations.clear();
}

void SyntaxDefinitionManager::setFileAssociations(
	SyntaxDefinitionManager::FileAssociations&& fa ) {
	Lock l( mFileAssociationsMutex );
	mFileAssociations = std::move( fa );
}

SyntaxDefinitionManager::FileAssociations SyntaxDefinitionManager::getFileAssociations() const {
	Lock l( mFileAssociationsMutex );
	return mFileAssociations;
}

}}} // namespace EE::UI::Doc
