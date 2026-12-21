#include "utest.hpp"

#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/doc/syntaxtokenizer.hpp>

using namespace EE::UI::Doc;

namespace {

struct TokenizerLines {
	const SyntaxDefinition& parent;
	SyntaxState state{};

	auto line( const std::string& text, bool skipSeparators = false ) {
		auto [tokens, next] =
			SyntaxTokenizer::tokenizeComplete( parent, text, state, 0, skipSeparators );
		state = next;
		return tokens;
	}

	const SyntaxDefinition& language() const {
		return *SyntaxTokenizer::retrieveSyntaxState( parent, state ).currentSyntax;
	}

	static const SyntaxDefinition& syntax( std::string_view name ) {
		return SyntaxDefinitionManager::createSingleton()->getByLanguageName( name );
	}

	static const SyntaxDefinition& lineFenceSyntax() {
		static const auto& definition = []() -> const SyntaxDefinition& {
			using Mode = SyntaxPatternMatchType;
			SyntaxPattern fenced( { R"(^:html(?=\r?\n|\z))", R"(^(={4,})[ \t]*(?=\r?\n|\z))" },
								  "keyword", "HTML", Mode::RegEx );
			fenced.flags |= SyntaxPattern::IsLineFence | SyntaxPattern::IsNextLineFence;
			SyntaxPattern plain(
				{ R"(^~{4,}(?=[ \t]*(?:\r?\n|\z)))", R"(^(~{4,})[ \t]*(?=\r?\n|\z))" }, "string",
				"Plain Text", Mode::RegEx );
			plain.flags |= SyntaxPattern::IsLineFence;
			plain.contentType = SyntaxStyleTypes::String;
			return SyntaxDefinitionManager::createSingleton()->add(
				{ "Tokenizer line fence fixture",
				  {},
				  { std::move( fenced ), std::move( plain ), { { "^heading" }, "keyword" } } } );
		}();
		return definition;
	}

	static const SyntaxDefinition& indentedSyntax() {
		static const auto& definition = []() -> const SyntaxDefinition& {
			SyntaxPattern embed( { R"(^[ \t]*:embed(?=\r?\n|\z))" }, "keyword", "HTML",
								 SyntaxPatternMatchType::RegEx );
			embed.flags |= SyntaxPattern::IsIndentedScope;
			return SyntaxDefinitionManager::createSingleton()->add(
				{ "Tokenizer indent fixture",
				  {},
				  { std::move( embed ),
					{ { R"(^[ \t]*heading)" }, "keyword", "", SyntaxPatternMatchType::RegEx } } } );
		}();
		return definition;
	}

	static bool has( const EE::SmallVector<SyntaxTokenComplete, 4>& tokens, std::string_view text,
					 SyntaxStyleType style ) {
		for ( const auto& token : tokens )
			if ( token.type == style && token.text.find( text ) != std::string::npos )
				return true;
		return false;
	}
};

} // namespace

UTEST( SyntaxTokenizer, lineFenceRequiresExactWidthAndClosesOverNestedSyntax ) {
	TokenizerLines doc{ TokenizerLines::lineFenceSyntax() };
	doc.line( ":html\n" );
	auto tokens = doc.line( "======\r\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "======", SyntaxStyleTypes::Keyword ) );
	EXPECT_TRUE( doc.language().getLanguageName() == "HTML" );

	doc.line( "<script>\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "JavaScript" );
	doc.line( "/* still inside the JavaScript comment\n" );
	for ( const char* other : { "====\n", "=======\n", " ======\n", "====== nope\n" } ) {
		auto mismatched = doc.line( other );
		EXPECT_TRUE( doc.language().getLanguageName() == "JavaScript" );
		EXPECT_TRUE( TokenizerLines::has( mismatched, "====", SyntaxStyleTypes::Comment ) );
	}
	tokens = doc.line( "====== \r\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "======", SyntaxStyleTypes::Keyword ) );
	EXPECT_TRUE( doc.state == SyntaxState{} );
	EXPECT_TRUE( &doc.language() == &doc.parent );
	tokens = doc.line( "heading again\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "heading", SyntaxStyleTypes::Keyword ) );
}

UTEST( SyntaxTokenizer, missingNextLineFenceTokenizesInParent ) {
	TokenizerLines doc{ TokenizerLines::lineFenceSyntax() };
	doc.line( ":html\n" );
	auto tokens = doc.line( "heading without an opener\n" );
	EXPECT_TRUE( &doc.language() == &doc.parent );
	EXPECT_TRUE( TokenizerLines::has( tokens, "heading", SyntaxStyleTypes::Keyword ) );

	doc.line( ":html\n" );
	doc.line( "\n" );
	EXPECT_TRUE( doc.state == SyntaxState{} );
	doc.line( "====\n" );
	EXPECT_TRUE( &doc.language() == &doc.parent );
}

UTEST( SyntaxTokenizer, immediatePlainFenceKeepsStateAndHonorsSkipSeparator ) {
	TokenizerLines doc{ TokenizerLines::lineFenceSyntax() };
	doc.line( "~~~~~\t\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "Plain Text" );
	doc.line( "~~~~\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "Plain Text" );
	auto body = doc.line( "heading \xc3\xa9\n" );
	ASSERT_EQ( body.size(), 1u );
	EXPECT_EQ( body.front().type, SyntaxStyleTypes::String );
	EXPECT_EQ( body.front().len, 10u );
	const auto [positions, positionalState] =
		SyntaxTokenizer::tokenizePosition( doc.parent, "~~~~~", doc.state, 0, true );
	EXPECT_TRUE( positions.empty() );
	EXPECT_TRUE( positionalState == SyntaxState{} );
	EXPECT_TRUE( doc.line( "~~~~~", true ).empty() );
	EXPECT_TRUE( doc.state == positionalState );
}

UTEST( SyntaxTokenizer, existingHtmlAndMarkdownKeepTheirNestedLanguageBoundaries ) {
	TokenizerLines html{ TokenizerLines::syntax( "HTML" ) };
	html.line( "<script>\n" );
	ASSERT_TRUE( html.language().getLanguageName() == "JavaScript" );
	auto tokens = html.line( "const answer = 42;\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "const", SyntaxStyleTypes::Keyword ) );
	html.line( "</script>\n" );
	EXPECT_TRUE( &html.language() == &html.parent );

	TokenizerLines markdown{ TokenizerLines::syntax( "Markdown" ) };
	markdown.line( "\x60\x60\x60"
				   "cpp\n" );
	ASSERT_TRUE( markdown.language().getLanguageName() == "C++" );
	tokens = markdown.line( "return 42;\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "return", SyntaxStyleTypes::Keyword ) );
	markdown.line( "\x60\x60\x60\n" );
	EXPECT_TRUE( &markdown.language() == &markdown.parent );
}

UTEST( SyntaxTokenizer, indentedScopeDedentsEvenInsideNestedSyntax ) {
	TokenizerLines doc{ TokenizerLines::indentedSyntax() };
	doc.line( "  :embed\r\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "HTML" );
	doc.line( "\n" );
	doc.line( "     \t\r\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "HTML" );
	auto tokens = doc.line( "    <script>\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "<script>", SyntaxStyleTypes::Function ) );
	ASSERT_TRUE( doc.language().getLanguageName() == "JavaScript" );
	doc.line( "    /* unfinished comment\n" );

	const std::string dedented = "  heading in parent\n";
	const auto [positions, state] =
		SyntaxTokenizer::tokenizePosition( doc.parent, dedented, doc.state );
	tokens = doc.line( dedented );
	EXPECT_TRUE( TokenizerLines::has( tokens, "heading", SyntaxStyleTypes::Keyword ) );
	EXPECT_TRUE( &doc.language() == &doc.parent );
	EXPECT_TRUE( doc.state == state );
	ASSERT_EQ( tokens.size(), positions.size() );
	for ( std::size_t i = 0; i < tokens.size(); ++i ) {
		EXPECT_EQ( tokens[i].type, positions[i].type );
		EXPECT_EQ( tokens[i].len, positions[i].len );
	}
}

UTEST( SyntaxTokenizer, indentedScopeUsesTabStopsAndRestartsOnDedent ) {
	TokenizerLines doc{ TokenizerLines::indentedSyntax() };
	doc.line( "\t:embed\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "HTML" );
	doc.line( "         <span>nine columns</span>\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "HTML" );
	auto tokens = doc.line( "        heading at eight columns\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "heading", SyntaxStyleTypes::Keyword ) );
	EXPECT_TRUE( &doc.language() == &doc.parent );

	doc.line( "   :embed\n" );
	ASSERT_TRUE( doc.language().getLanguageName() == "HTML" );
	doc.line( "    <td>\n" );
	doc.line( " :embed\n" ); // A dedented opener should start its own block.
	ASSERT_TRUE( doc.language().getLanguageName() == "HTML" );
	tokens = doc.line( "  <th>\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "th", SyntaxStyleTypes::Function ) );
	tokens = doc.line( "heading at column zero\n" );
	EXPECT_TRUE( TokenizerLines::has( tokens, "heading", SyntaxStyleTypes::Keyword ) );
	EXPECT_TRUE( doc.state == SyntaxState{} );
}

UTEST( SyntaxTokenizer, longUtf8ScriptKeepsNestedStateAndCodepointPositions ) {
	TokenizerLines html{ TokenizerLines::syntax( "HTML" ) };
	html.line( "<script>\n" );
	ASSERT_TRUE( html.language().getLanguageName() == "JavaScript" );

	const std::string fragment = "const label = \"caf\xC3\xA9\"; ";
	std::string text;
	for ( int i = 0; i < 250; ++i )
		text += fragment;
	text += '\n';
	const auto [tokens, nextState] =
		SyntaxTokenizer::tokenizePosition( html.parent, text, html.state );
	ASSERT_FALSE( tokens.empty() );
	EXPECT_TRUE( SyntaxTokenizer::retrieveSyntaxState( html.parent, nextState )
					 .currentSyntax->getLanguageName() == "JavaScript" );
	EXPECT_EQ( tokens.front().type, SyntaxStyleTypes::Keyword );
	size_t covered = 0;
	for ( const auto& token : tokens ) {
		EXPECT_EQ( token.pos, covered );
		covered += token.len;
	}
	EXPECT_EQ( covered, EE::String::utf8Length( text ) );

	html.state = nextState;
	html.line( "</script><p>done</p>\n" );
	EXPECT_TRUE( &html.language() == &html.parent );
}
