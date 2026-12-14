#include <eepp/ui/doc/languages/hyperscript.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

std::vector<SyntaxPattern> HyperscriptSyntax::patterns() {
	constexpr auto RegEx = SyntaxPatternMatchType::RegEx;
	return {
		{ { R"hs(--(?=[ \t\r\n])[^\r\n]*)hs" }, "comment", "", RegEx },
		{ { R"hs("(?:\\[^\r\n]|[^"\\\r\n])*")hs" }, "string", "", RegEx },
		{ { R"hs('(?:\\[^\r\n]|[^'\\\r\n])*')hs" }, "string", "", RegEx },
		{ { R"hs(\x60(?:\\[^\r\n]|[^\x60\\\r\n])*\x60)hs" }, "string", "", RegEx },
		{ { R"hs(<[A-Za-z][^<>\r\n]*/>)hs" }, "type", "", RegEx },
		{ { R"hs(#[A-Za-z_][A-Za-z0-9_-]*|(?<![\w)\]])\.[A-Za-z_][A-Za-z0-9_-]*)hs" },
		  "type",
		  "",
		  RegEx },
		{ { R"hs(@[A-Za-z_][A-Za-z0-9_:-]*|(?<![\w)\]])\*[A-Za-z_][A-Za-z0-9_-]*)hs" },
		  "parameter",
		  "",
		  RegEx },
		{ { R"hs(\b[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?(?:ms|s)?\b)hs" }, "number", "", RegEx },
		{ { R"hs(\b(?:behavior|bind|def|init|install|js|live|on|when|worker|end|then|else|otherwise|if|unless|elseif|repeat|while|until|for|tell|try|catch|finally|throw|continue|break|exit|return)\b)hs" },
		  "keyword",
		  "",
		  RegEx },
		{ { R"hs(\b(?:add|append|async|call|decrement|default|fetch|focus|get|go|halt|hide|increment|log|make|measure|put|remove|render|replace|send|set|settle|show|take|toggle|transition|trigger|wait)\b)hs" },
		  "function",
		  "",
		  RegEx },
		{ { R"hs(\b(?:all|and|as|at|closest|contains|equals|exists|first|from|in|into|is|last|matches|next|not|of|or|previous|the|to|with|within)\b)hs" },
		  "operator",
		  "",
		  RegEx },
		{ { R"hs(\b(?:body|event|false|it|me|null|result|target|true|undefined|you)\b)hs" },
		  "literal",
		  "",
		  RegEx },
		{ { R"hs((?<=\w)'s\b|===?|!==?|<=|>=|[+\-*/%<>=!&|^?:])hs" }, "operator", "", RegEx },
		{ { "[%a_$][%w_$]*" }, "normal" },
	};
}

void HyperscriptSyntax::registerLanguage( SyntaxDefinitionManager& manager ) {
	manager.addPreDefinition( {
		"_hyperscript",
		[]() -> SyntaxDefinition& {
			return SyntaxDefinitionManager::instance()->add(
				{ "_hyperscript", { "%._hs$" }, patterns(), {}, "--", {}, "hyperscript" } );
		},
		{ "%._hs$" },
		{},
		"hyperscript",
		{ "_hs" },
	} );
}

}}}} // namespace EE::UI::Doc::Language
