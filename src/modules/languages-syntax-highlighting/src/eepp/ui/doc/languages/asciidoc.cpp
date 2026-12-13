#include <eepp/ui/doc/languages/asciidoc.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>

namespace EE { namespace UI { namespace Doc { namespace Language {

namespace {

struct AsciiDocSyntax {
	static constexpr auto RegEx = SyntaxPatternMatchType::RegEx;
	// A Lua ^ can match at the current scan offset; this frontier pins it to column zero.
	static constexpr auto BacktickEnd = "^%f[^%z]```[ \t]*%f[\r\n%z]";
	static constexpr auto ListingEnd = R"adoc(^(-{4,})[ \t]*(?=\r?\n|\z))adoc";

	static std::string sourceLanguage( const SyntaxPattern&, const std::string_view& match ) {
		auto* manager = SyntaxDefinitionManager::instance();
		const auto comma = match.find( ',' );
		if ( comma == std::string_view::npos )
			return manager->getPlainDefinition().getLanguageName();

		const auto args = match.substr( comma + 1 );
		std::string_view lang = String::trim( args.substr( 0, args.find_first_of( ",]" ) ) );
		if ( String::startsWith( lang, "lang=" ) )
			lang = String::trim( lang.substr( 5 ) );
		if ( lang.size() >= 2 && ( lang.front() == '"' || lang.front() == '\'' ) &&
			 lang.back() == lang.front() ) {
			lang.remove_prefix( 1 );
			lang.remove_suffix( 1 );
		}

		return manager->findFromString( lang ).getLanguageName();
	}

	static std::string backtickLanguage( const SyntaxPattern&, const std::string_view& match ) {
		const auto info = match.substr( 3 );
		const auto label = String::trim( info.substr( 0, info.find( ',' ) ) );
		const auto& language = SyntaxDefinitionManager::instance()->findFromString( label );
		return language.getLanguageIndex() != 0 ? language.getLanguageName() : "AsciiDoc text";
	}

	static SyntaxPattern sourceFence() {
		SyntaxPattern pattern(
			{ R"adoc(^\[source(?:%[A-Za-z0-9_-]+)*(?:[ \t]*,[^\r\n]*)?\][ \t]*(?=\r?\n|\z))adoc",
			  ListingEnd },
			"keyword", sourceLanguage, RegEx );
		pattern.flags |= SyntaxPattern::IsLineFence | SyntaxPattern::IsNextLineFence;
		return pattern;
	}

	static SyntaxPattern listingFence() {
		auto pattern = literalFence( R"adoc(^\[listing(?:,[^\r\n]*)?\][ \t]*(?=\r?\n|\z))adoc",
									 ListingEnd, "string" );
		pattern.flags |= SyntaxPattern::IsNextLineFence;
		return pattern;
	}

	static SyntaxPattern literalFence( const char* begin, const char* end, const char* type ) {
		SyntaxPattern pattern( { begin, end }, type, "Plain Text", RegEx );
		pattern.flags |= SyntaxPattern::IsLineFence;
		pattern.contentType = pattern.types.front();
		return pattern;
	}
};

} // namespace

SyntaxDefinition& addAsciiDoc() {
	constexpr auto RegEx = AsciiDocSyntax::RegEx;
	auto* manager = SyntaxDefinitionManager::instance();
	manager->add( { "AsciiDoc text", {}, { { { "[^\r\n]+" }, "string" } } } ).setVisible( false );
	return manager->add(
		{ "AsciiDoc",
		  { "%.adoc$", "%.asciidoc$" },
		  {
			  // Asciidoctor accepts exactly three backticks, with an optional info string.
			  { { "^```[ \t]*[^`%s][^\r\n]*", AsciiDocSyntax::BacktickEnd },
				"keyword",
				AsciiDocSyntax::backtickLanguage },
			  { { AsciiDocSyntax::BacktickEnd, AsciiDocSyntax::BacktickEnd }, "string" },
			  AsciiDocSyntax::sourceFence(),
			  AsciiDocSyntax::listingFence(),
			  AsciiDocSyntax::literalFence( R"adoc(^\.{4,}(?=[ \t]*(?:\r?\n|\z)))adoc",
											R"adoc(^(\.{4,})[ \t]*(?=\r?\n|\z))adoc", "string" ),
			  AsciiDocSyntax::literalFence( R"adoc(^/{4,}(?=[ \t]*(?:\r?\n|\z)))adoc",
											R"adoc(^(/{4,})[ \t]*(?=\r?\n|\z))adoc", "comment" ),
			  { { R"adoc(^//[^\r\n]*)adoc" }, "comment", "", RegEx },
			  { { R"adoc(^={1,6}[ \t]+[^\r\n]+)adoc" }, "keyword", "", RegEx },
			  { { R"adoc(^:[A-Za-z0-9_][A-Za-z0-9_-]*!?:)adoc" }, "parameter", "", RegEx },
			  { { R"adoc(^\.[^\s.][^\r\n]*)adoc" }, "type", "", RegEx },
			  { { R"adoc(^\[[^\r\n]+\][ \t]*(?=\r?\n|\z))adoc" }, "parameter", "", RegEx },
			  { { R"adoc(^(?:={2,}|\*{4,}|_{4,}|\+{2,}|\^{2,}|~{2,}|\|={3,}|-{2,})[ \t]*(?=\r?\n|\z))adoc" },
				"keyword",
				"",
				RegEx },
			  { { R"adoc(^[ \t]*(?:[*.-]+|\d+\.)[ \t]+)adoc" }, "number", "", RegEx },
			  { { R"adoc(^(?:NOTE|TIP|IMPORTANT|CAUTION|WARNING):[ \t]+)adoc" },
				"keyword",
				"",
				RegEx },
			  { { R"adoc(\x60[^\r\n\x60]+\x60)adoc" }, "string", "", RegEx },
			  { { R"adoc(\*\*[^*\r\n]+\*\*)adoc" }, "type,bold", "", RegEx },
			  { { R"adoc((?<![\p{L}\p{N}_*])\*(?![\s*])[^*\r\n]+(?<!\s)\*(?![\p{L}\p{N}_*]))adoc" },
				"type,bold",
				"",
				RegEx },
			  { { R"adoc(__[^_\r\n]+__)adoc" }, "type,italic", "", RegEx },
			  { { R"adoc((?<![\p{L}\p{N}_])_(?![\s_])[^_\r\n]+(?<!\s)_(?![\p{L}\p{N}_]))adoc" },
				"type,italic",
				"",
				RegEx },
			  { { R"adoc(\{[A-Za-z0-9_][A-Za-z0-9_-]*\})adoc" }, "literal", "", RegEx },
			  { { R"adoc(<<[^>\r\n]+>>|(?:https?://|mailto:)[^\s<>\[\]]+)adoc" },
				"link",
				"",
				RegEx },
			  { { R"adoc((?:image::?|include::|xref:|link:)[^\[\r\n]+\[[^\]\r\n]*\])adoc" },
				"link",
				"",
				RegEx },
		  },
		  {},
		  "//",
		  {},
		  "asciidoc" } );
}

}}}} // namespace EE::UI::Doc::Language
