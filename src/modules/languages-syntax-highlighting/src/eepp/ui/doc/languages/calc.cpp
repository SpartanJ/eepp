#include <eepp/ui/doc/languages/calc.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

SyntaxDefinition& addCalc() {
	constexpr auto RegEx = SyntaxPatternMatchType::RegEx;
	auto& syntax = SyntaxDefinitionManager::instance()->add(
		{ "Calc",
		  { "%.cal$", "^%.calcrc$", "^%.calcinit$" },
		  {
			  // In Calc, // is integer division, not a line comment.
			  { { "/%*", "%*/" }, "comment" },
			  { { "#[#!][^\r\n]*" }, "comment" },
			  { { "\"", "\"", "\\" }, "string" },
			  { { "'", "'", "\\" }, "string" },
			  { { R"rx((?:0[xX][0-9A-Fa-f]+|0[bB][01]+|(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)[iI]?(?![A-Za-z0-9_]))rx" },
				"number",
				"",
				RegEx },
			  { { R"rx(\b(?:mat|obj)\b)rx" }, "type", "", RegEx },
			  { { R"rx(\b(?:abort|break|case|cd|continue|default|define|do|else|exit|for|global|goto|help|if|local|man|print|quit|read|return|show|static|switch|undefine|while|write)\b)rx" },
				"keyword",
				"",
				RegEx },
			  { { R"rx([A-Za-z_][A-Za-z0-9_]*(?=[\t ]*\())rx" }, "function", "", RegEx },
			  { { "[%a_][%w_]*" }, "normal" },
			  { { R"rx(//=?|\*\*=?|<<=?|>>=?|->|\+\+|--|&&|\|\||[+\-*/%^<>=!~#\\&|]=?|[.$@\x60?:])rx" },
				"operator",
				"",
				RegEx },
		  },
		  {},
		  "##",
		  {},
		  "calc" } );
	syntax.setFoldRangeType( FoldRangeType::Braces ).setFoldBraces( { { '{', '}' } } );
	syntax.setBlockComment( { "/*", "*/" } );
	return syntax;
}

}}}} // namespace EE::UI::Doc::Language
