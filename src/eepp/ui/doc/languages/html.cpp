#include <eepp/ui/doc/languages/html.hpp>
#include <eepp/ui/doc/languages/hyperscript.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

namespace {

struct HTMLHyperscript {
	// Bound the shared token rules by the HTML quote or closing script tag.
	static SyntaxPattern scope( std::vector<std::string> delimiters,
								std::vector<std::string> startTypes, const char* endType ) {
		SyntaxPattern pattern{ std::move( delimiters ),
							   std::move( startTypes ),
							   { endType },
							   "",
							   SyntaxPatternMatchType::RegEx };
		pattern.contentScopeRepoHash = String::hash( "hyperscript" );
		return pattern;
	}
};

} // namespace

void addHTML() {
	auto* manager = SyntaxDefinitionManager::instance();
	HyperscriptSyntax::registerLanguage( *manager );
	manager
		->add(

			{ "HTML",
			  { "%.[mpx]?html?$", "%.handlebars$" },
			  {
				  HTMLHyperscript::scope(
					  { R"hs((?i)<\s*script(?=[\s/>]))hs"
						R"hs((?=(?:[^>"']|"[^"]*"|'[^']*')*?\s+type\s*=\s*)hs"
						R"hs((?:"text/hyperscript"|'text/hyperscript'|text/hyperscript(?=[\s>]))))hs"
						R"hs((?:[^>"']|"[^"]*"|'[^']*')*>)hs",
						R"hs((?i)</\s*script\s*>)hs" },
					  { "function" }, "function" ),
				  { { "<%s*[sS][cC][rR][iI][pP][tT]%s+[tT][yY][pP][eE]%s*=%s*['\"]%a+/"
					  "[jJ][aA][vV][aA][sS][cC][rR][iI][pP][tT]['\"]%s*>",
					  "<%s*/[sS][cC][rR][iI][pP][tT]>" },
					"function",
					"JavaScript" },
				  { { "<%s*[sS][cC][rR][iI][pP][tT]%s+[tT][yY][pP][eE]%s*=%s*['\"]%a+/"
					  "[pP][yY][tT][hH][oO][nN]['\"]%s*>",
					  "<%s*/[sS][cC][rR][iI][pP][tT]>" },
					"function",
					"Python" },
				  { { "<%s*[sS][cC][rR][iI][pP][tT]%s*>", "<%s*/%s*[sS][cC][rR][iI][pP][tT]>" },
					"function",
					"JavaScript" },
				  { { "<%s*[sS][tT][yY][lL][eE][^>]*>", "<%s*/%s*[sS][tT][yY][lL][eE]%s*>" },
					"function",
					"CSS" },
				  { { "<%?p?h?p?", "%?>" }, "function", "PHPCore" },
				  { { "<!%-%-", "%-%->" }, "comment" },
				  { { "%f[^>][^<]", "%f[<]" }, "normal" },
				  HTMLHyperscript::scope(
					  { R"hs((?i)(?<=\s)(_|script|data-script)(\s*=\s*)("))hs", "\"" },
					  { "normal", "keyword", "operator", "string" }, "string" ),
				  HTMLHyperscript::scope(
					  { R"hs((?i)(?<=\s)(_|script|data-script)(\s*=\s*)('))hs", "'" },
					  { "normal", "keyword", "operator", "string" }, "string" ),
				  { { "\"", "\"", "\\" }, "string" },
				  { { "'", "'", "\\" }, "string" },
				  { { "0x[%da-fA-F]+" }, "number" },
				  { { "-?%d+[%d%.]*f?" }, "number" },
				  { { "-?%.?%d+f?" }, "number" },
				  { { "%f[^<]![%a_][%w%_%-]*" }, "type" },
				  { { "%f[^<][%a_][%w%_%-]*" }, "function" },
				  { { "%f[^<]/[%a_][%w%_%-]*" }, "function" },
				  { { "[%a_][%w_-]*" }, "keyword" },
				  { { "[/<>=]" }, "operator" },

			  },
			  {

			  },
			  "",
			  { "^<html", "^<![Dd][Oo][Cc][Tt][Yy][Pp][Ee]%s[Hh][Tt][Mm][Ll]>" },
			  "",
			  { { "hyperscript", HyperscriptSyntax::patterns() } }

			} )
		.setAutoCloseXMLTags( true )
		.setBlockComment( { "<!--", "-->" } )
		.setFoldRangeType( FoldRangeType::Tag );
}

}}}} // namespace EE::UI::Doc::Language
