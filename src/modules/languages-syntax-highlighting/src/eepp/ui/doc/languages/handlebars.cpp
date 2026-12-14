#include <eepp/ui/doc/languages/handlebars.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

namespace {

struct HandlebarsSyntax {
	static constexpr auto RegEx = SyntaxPatternMatchType::RegEx;

	static SyntaxPattern scope( std::vector<std::string> delimiters,
								std::vector<std::string> styles, const char* endStyle,
								String::HashType repository ) {
		SyntaxPattern pattern{
			std::move( delimiters ), std::move( styles ), { endStyle }, "", RegEx };
		pattern.contentScopeRepoHash = repository;
		return pattern;
	}

	static std::vector<SyntaxPattern> templates() {
		return {
			{ { R"hb(\\\{\{(?!\{))hb" }, "normal", "", RegEx },
			{ { R"hb(\{\{~?!--)hb", R"hb(--~?\}\})hb" }, "comment", "", RegEx },
			{ { R"hb(\{\{~?!)hb", R"hb(~?\}\})hb" }, "comment", "", RegEx },
			scope( { R"hb(\{\{\{~?)hb", R"hb(~?\}\}\})hb" }, { "keyword" }, "keyword",
				   String::hash( "expression" ) ),
			scope( { R"hb(\{\{~?[#^/>&*]?>?)hb", R"hb(~?\}\})hb" }, { "keyword" }, "keyword",
				   String::hash( "expression" ) ),
		};
	}
};

} // namespace

SyntaxDefinition& addHandlebars() {
	using H = HandlebarsSyntax;
	auto* manager = SyntaxDefinitionManager::instance();
	std::vector<SyntaxPattern> patterns;
	patterns.emplace_back( std::vector<std::string>{ "include", "#template" }, "normal" );
	// Keep the HTML grammar's existing script, stylesheet and PHP embeddings.
	const auto& html = manager->getByLanguageName( "HTML" );
	for ( const auto& pattern : html.getPatterns() ) {
		if ( pattern.hasSyntax() )
			patterns.push_back( pattern );
	}
	patterns.emplace_back( std::vector<std::string>{ "<!--", "-->" }, "comment" );
	patterns.push_back( H::scope( { R"hb((</?)([A-Za-z][\w:.-]*))hb", R"hb(/?>)hb" },
								  { "normal", "operator", "function" }, "operator",
								  String::hash( "tag" ) ) );
	patterns.emplace_back( std::vector<std::string>{ R"hb(<![^>]*>)hb" }, "type", "", H::RegEx );

	return manager
		->add(
			{ "Handlebars",
			  { "%.hbs$", "%.handlebars$" },
			  std::move( patterns ),
			  {},
			  "",
			  {},
			  "handlebars",
			  {
				  { "template", H::templates() },
				  { "tag",
					{
						{ { "include", "#template" }, "normal" },
						H::scope( { "\"", "\"" }, { "string" }, "string",
								  String::hash( "template" ) ),
						H::scope( { "'", "'" }, { "string" }, "string",
								  String::hash( "template" ) ),
						{ { R"hb([A-Za-z_:][\w:.-]*(?=[ \t]*=))hb" }, "keyword", "", H::RegEx },
						{ { "=" }, "operator" },
					} },
				  { "expression",
					{
						{ { R"hb("(?:\\.|[^"\\\r\n])*"|'(?:\\.|[^'\\\r\n])*')hb" },
						  "string",
						  "",
						  H::RegEx },
						{ { R"hb([+-]?\d+(?:\.\d+)?(?![\w-]))hb" }, "number", "", H::RegEx },
						{ { R"hb(\b(?:true|false|null|undefined)\b)hb" }, "literal", "", H::RegEx },
						{ { R"hb((?:@[\w-]+|\.\./)+)hb" }, "parameter", "", H::RegEx },
						{ { R"hb([\w-]+(?=[ \t]*=))hb" }, "parameter", "", H::RegEx },
						{ { R"hb(\b(?:if|unless|each|with|lookup|log|else)\b)hb" },
						  "function",
						  "",
						  H::RegEx },
						{ { R"hb([./()[\]=|])hb" }, "operator", "", H::RegEx },
						{ { R"hb([A-Za-z_$][A-Za-z0-9_$-]*)hb" }, "normal", "", H::RegEx },
					} },
			  } } )
		.setAutoCloseXMLTags( true )
		.setBlockComment( { "{{!--", "--}}" } )
		.setFoldRangeType( FoldRangeType::Tag )
		.setExtensionPriority( true );
}

}}}} // namespace EE::UI::Doc::Language
