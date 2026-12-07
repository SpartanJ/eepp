#include <eepp/ui/doc/languages/wgsl.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

SyntaxDefinition& addWgsl() {

	return SyntaxDefinitionManager::instance()
		->add(

			{ "WGSL",
			  { "%.wgsl$" },
			  {
				  { { "include", "#line_comments" },
					"normal",
					"",
					SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#block_comments" },
					"normal",
					"",
					SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#keywords" }, "normal", "", SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#attributes" },
					"normal",
					"",
					SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#functions" }, "normal", "", SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#function_calls" },
					"normal",
					"",
					SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#constants" }, "normal", "", SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#types" }, "normal", "", SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#variables" }, "normal", "", SyntaxPatternMatchType::LuaPattern },
				  { { "include", "#punctuation" },
					"normal",
					"",
					SyntaxPatternMatchType::LuaPattern },

			  },
			  {

			  },
			  "",
			  {}

			} )
		.addRepositories( {

			{ "attributes",
			  {
				  { { "(@)([A-Za-z_]+)" },
					{ "normal", "operator", "normal" },
					{},
					"",
					SyntaxPatternMatchType::RegEx },

			  } },
			{ "function_calls",
			  {
				  { { "([A-Za-z0-9_]+)(\\()", "\\)" },
					{ "function", "function", "operator" },
					{ "operator" },
					"",
					SyntaxPatternMatchType::RegEx,
					{
						{ { "include", "#line_comments" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#block_comments" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#keywords" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#attributes" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#function_calls" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#constants" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#types" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#variables" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#punctuation" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },

					} },

			  } },
			{ "functions",
			  {
				  { { "\\b(fn)\\s+([A-Za-z0-9_]+)((\\()|(<))", "\\{" },
					{ "function", "keyword", "function", "function", "operator" },
					{ "operator" },
					"",
					SyntaxPatternMatchType::RegEx,
					{
						{ { "include", "#line_comments" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#block_comments" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#keywords" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#attributes" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#function_calls" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#constants" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#types" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#variables" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },
						{ { "include", "#punctuation" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },

					} },

			  } },
			{ "block_comments",
			  {
				  { { "/\\*\\*/" }, "comment", "", SyntaxPatternMatchType::RegEx },
				  { { "/\\*\\*", "\\*/" },
					{ "comment" },
					{},
					"",
					SyntaxPatternMatchType::RegEx,
					{
						{ { "include", "#block_comments" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },

					} },
				  { { "/\\*(?!\\*)", "\\*/" },
					{ "comment" },
					{},
					"",
					SyntaxPatternMatchType::RegEx,
					{
						{ { "include", "#block_comments" },
						  "normal",
						  "",
						  SyntaxPatternMatchType::LuaPattern },

					} },

			  } },
			{ "constants",
			  {
				  { { "(-?\\b[0-9][0-9]*\\.[0-9][0-9]*)([eE][+-]?[0-9]+)?\\b" },
					"number",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "-?\\b0x[0-9a-fA-F]+\\b|\\b0\\b|-?\\b[1-9][0-9]*\\b" },
					"number",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b0x[0-9a-fA-F]+u\\b|\\b0u\\b|\\b[1-9][0-9]*u\\b" },
					"number",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b(true|false)\\b" }, "literal", "", SyntaxPatternMatchType::RegEx },

			  } },
			{ "keywords",
			  {
				  { { "\\b(bitcast|block|break|case|continue|continuing|default|discard|else|"
					  "elseif|enable|fallthrough|for|function|if|loop|private|read|read_write|"
					  "return|storage|switch|uniform|while|workgroup|write)\\b" },
					"keyword",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b(asm|const|do|enum|handle|mat|premerge|regardless|typedef|unless|using|"
					  "vec|void)\\b" },
					"keyword",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b(let|var)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b(type)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b(enum)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b(struct)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\bfn\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "(\\^|\\||\\|\\||&&|<<|>>|!)(?!=)" },
					"operator",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "&(?![&=])" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "(\\+=|-=|\\*=|/=|%=|\\^=|&=|\\|=|<<=|>>=)" },
					"operator",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "(?<![<>])=(?!=|>)" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "(=(=)?(?!>)|!=|<=|(?<!=)>=)" },
					"operator",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "(([+%]|(\\*(?!\\w)))(?!=))|(-(?!>))|(/(?!/))" },
					"operator",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\.(?!\\.)" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "->" }, "operator", "", SyntaxPatternMatchType::RegEx },

			  } },
			{ "line_comments",
			  {
				  { { "\\s*//.*" }, "comment", "", SyntaxPatternMatchType::RegEx },

			  } },
			{ "punctuation",
			  {
				  { { "," }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "[{}]" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "[()]" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { ";" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "[\\[\\]]" }, "operator", "", SyntaxPatternMatchType::RegEx },
				  { { "(?<![=-])[<>]" }, "operator", "", SyntaxPatternMatchType::RegEx },

			  } },
			{ "variables",
			  {
				  { { "\\b(?<!(?<!\\.)\\.)(?:r#(?!(crate|[Ss]elf|super)))?[a-z0-9_]+\\b" },
					"normal",
					"",
					SyntaxPatternMatchType::RegEx },

			  } },
			{ "types",
			  {
				  { { "\\b(bool|i32|u32|f32)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b(i64|u64|f64)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b(vec2i|vec3i|vec4i|vec2u|vec3u|vec4u|vec2f|vec3f|vec4f|vec2h|vec3h|vec4h)"
					  "\\b" },
					"keyword",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b(mat2x2f|mat2x3f|mat2x4f|mat3x2f|mat3x3f|mat3x4f|mat4x2f|mat4x3f|mat4x4f|"
					  "mat2x2h|mat2x3h|mat2x4h|mat3x2h|mat3x3h|mat3x4h|mat4x2h|mat4x3h|mat4x4h)"
					  "\\b" },
					"keyword",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b(vec[2-4]|mat[2-4]x[2-4])\\b" },
					"keyword",
					"",
					SyntaxPatternMatchType::RegEx },
				  { { "\\b(atomic)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b(array)\\b" }, "keyword", "", SyntaxPatternMatchType::RegEx },
				  { { "\\b([A-Z][A-Za-z0-9]*)\\b" }, "type", "", SyntaxPatternMatchType::RegEx },

			  } },
		} )
		.setFoldRangeType( FoldRangeType::Braces )
		.setFoldBraces( { { '{', '}' } } )
		.setBlockComment( { "/*", "*/" } );
}

}}}} // namespace EE::UI::Doc::Language
