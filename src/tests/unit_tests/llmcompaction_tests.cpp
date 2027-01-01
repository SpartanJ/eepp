#include "../../tools/ecode/plugins/aiassistant/llmapi.hpp"
#include "../../tools/ecode/plugins/aiassistant/llmcompaction.hpp"
#include "utest.h"

using namespace ecode;
using json = nlohmann::json;

namespace {

json text( const char* role, const std::string& content ) {
	return { { "role", role }, { "content", content } };
}

json call( const char* id ) {
	auto message = text( "assistant", "" );
	message["tool_calls"] =
		json::array( { { { "id", id },
						 { "type", "function" },
						 { "function", { { "name", "shell" }, { "arguments", "{}" } } } } } );
	return message;
}

json result( const char* id, const std::string& content ) {
	auto message = text( "tool", content );
	message["tool_call_id"] = id;
	return message;
}

json summary( const char* content, const char* request = "" ) {
	return LLMCompaction{ content, request }.toMessage();
}

bool contains( const json& message, const std::string& needle ) {
	return message["content"].get<std::string>().find( needle ) != std::string::npos;
}

} // namespace

UTEST( LLMCompaction, keepsTheLastMessages ) {
	const json messages{ text( "user", "one" ), text( "assistant", "two" ), text( "user", "three" ),
						 text( "assistant", "four" ) };
	EXPECT_EQ( 4u, LLMCompaction::findSplit( messages, 0 ) );
	EXPECT_EQ( 3u, LLMCompaction::findSplit( messages, 4 ) );
	EXPECT_EQ( 2u, LLMCompaction::findSplit( messages, 9 ) );
	// Everything fits.
	EXPECT_EQ( 0u, LLMCompaction::findSplit( messages, 1000 ) );
	EXPECT_EQ( 0u, LLMCompaction::findSplit( json::array(), 0 ) );
}

UTEST( LLMCompaction, neverSeparatesACallFromItsResult ) {
	const json messages{ text( "user", "go" ), call( "a" ),
						 result( "a", "x" ),   result( "b", "y" ),
						 call( "c" ),		   result( "c", std::string( 500, 'z' ) ) };
	for ( std::size_t keep = 0; keep < 1200; ++keep ) {
		const auto split = LLMCompaction::findSplit( messages, keep );
		if ( split < messages.size() )
			ASSERT_STRNE( "tool", messages[split]["role"].get<std::string>().c_str() );
	}
}

UTEST( LLMCompaction, keepsAnUnansweredMessage ) {
	json messages{ text( "user", "one" ), text( "assistant", "two" ),
				   text( "user", std::string( 5000, 'x' ) ) };
	EXPECT_EQ( 2u, LLMCompaction::findSplit( messages, 0 ) );
	EXPECT_STREQ( "", LLMCompaction::findRequest( messages, 2 ).c_str() );
	EXPECT_EQ( 0u, LLMCompaction::findSplit( json::array( { text( "user", "one" ) } ), 0 ) );
}

UTEST( LLMCompaction, doesNotSummarizeOnlyASummary ) {
	EXPECT_EQ( 0u, LLMCompaction::findSplit( json::array( { summary( "s" ) } ), 0 ) );
	EXPECT_EQ( 0u,
			   LLMCompaction::findSplit(
				   json{ text( "system", "rules" ), summary( "s" ), text( "user", "hi" ) }, 0 ) );
	EXPECT_EQ( 3u, LLMCompaction::findSplit(
					   json{ summary( "s" ), text( "user", "a" ), text( "assistant", "b" ) }, 0 ) );
}

UTEST( LLMCompaction, remembersWhatTheUserAskedFor ) {
	const json messages{ text( "user", "fix it" ), call( "a" ), result( "a", "x" ), call( "b" ),
						 result( "b", "y" ) };
	EXPECT_STREQ( "fix it", LLMCompaction::findRequest( messages, 3 ).c_str() );
	EXPECT_STREQ( "", LLMCompaction::findRequest( messages, 0 ).c_str() );
	// Also when the conversation is compacted again during the same work.
	const json again{ summary( "s", "fix it" ), call( "c" ), result( "c", "z" ) };
	EXPECT_STREQ( "fix it", LLMCompaction::findRequest( again, 3 ).c_str() );
}

UTEST( LLMCompaction, mergesTheSummaryWithTheNextMessage ) {
	json messages{ text( "system", "rules" ), summary( "SUM" ), text( "user", "next" ),
				   text( "assistant", "ok" ) };
	LLMCompaction::mergeSummary( messages );
	ASSERT_EQ( 3u, messages.size() );
	EXPECT_STREQ( "user", messages[1]["role"].get<std::string>().c_str() );
	EXPECT_TRUE( contains( messages[1], "SUM" ) );
	EXPECT_TRUE( contains( messages[1], "next" ) );
	EXPECT_EQ( 2u, messages[1].size() );

	json working{ summary( "SUM", "fix it" ), call( "a" ), result( "a", "x" ) };
	LLMCompaction::mergeSummary( working );
	ASSERT_EQ( 3u, working.size() );
	EXPECT_TRUE( contains( working[0], "fix it" ) );
	EXPECT_TRUE( contains( working[0], "Continue the work" ) );

	// The user stopped the work to ask for something else.
	json stopped{ summary( "SUM", "fix it" ), text( "user", "no, explain it" ) };
	LLMCompaction::mergeSummary( stopped );
	ASSERT_EQ( 1u, stopped.size() );
	EXPECT_TRUE( contains( stopped[0], "fix it" ) );
	EXPECT_TRUE( contains( stopped[0], "no, explain it" ) );
	EXPECT_FALSE( contains( stopped[0], "Continue the work" ) );
}

UTEST( LLMCompaction, asksForAnAnswerThatFits ) {
	LLMPrompt prompt;
	prompt.reasoningBudget = 32000;
	LLMCompaction::limitAnswer( prompt, 1000 );
	EXPECT_FALSE( prompt.model.maxOutputTokens );
	prompt.model.maxTokens = 200000;
	prompt.model.maxOutputTokens = 64000;
	LLMCompaction::limitAnswer( prompt, 100000 );
	EXPECT_EQ( 64000u, *prompt.model.maxOutputTokens );
	EXPECT_EQ( 32000u, prompt.reasoningBudget );
	LLMCompaction::limitAnswer( prompt, 170000 );
	EXPECT_EQ( 20000u, *prompt.model.maxOutputTokens );
	EXPECT_EQ( 10000u, prompt.reasoningBudget );
	LLMCompaction::limitAnswer( prompt, 300000 );
	EXPECT_EQ( 2048u, *prompt.model.maxOutputTokens );
}

UTEST( LLMCompaction, asksForTheSummaryAfterTheCachedMessages ) {
	LLMPrompt prompt;
	prompt.tools = true;
	prompt.messages = json{ text( "user", "one" ), call( "a" ), result( "a", "x" ),
							text( "assistant", "end" ), text( "user", "later" ) };
	const auto original = prompt.messages;
	LLMCompaction::askForSummary( prompt, 4 );
	ASSERT_EQ( 5u, prompt.messages.size() );
	for ( std::size_t i = 0; i < 4; ++i )
		EXPECT_TRUE( original[i] == prompt.messages[i] );
	EXPECT_FALSE( contains( prompt.messages[4], "later" ) );
	EXPECT_TRUE( prompt.tools );
	EXPECT_FALSE( prompt.callTools );
}

UTEST( LLMCompaction, shortensTheRequestToFit ) {
	LLMPrompt prompt;
	const std::string question( 3000, 'q' );
	prompt.messages =
		json{ text( "user", question ), call( "a" ), result( "a", std::string( 50000, 'x' ) ),
			  call( "b" ), result( "b", std::string( 5000, 'y' ) ) };
	auto shorter = prompt;
	LLMCompaction::askForSummary( shorter, 5, 12000 );
	// The oldest results go first, and only while it is needed.
	EXPECT_LT( LLMCompaction::sizeOf( shorter ), 14000u );
	EXPECT_LT( shorter.messages[2]["content"].get<std::string>().size(), 2000u );
	EXPECT_EQ( 5000u, shorter.messages[4]["content"].get<std::string>().size() );
	EXPECT_TRUE( contains( shorter.messages[0], question ) );
	LLMCompaction::askForSummary( prompt, 5, 100 );
	EXPECT_FALSE( contains( prompt.messages[0], question ) );
}

UTEST( LLMCompaction, leavesRoomForTheAnswer ) {
	LLMModel model;
	EXPECT_EQ( 0u, LLMCompaction::threshold( model ) );
	model.maxTokens = 1000000;
	model.maxOutputTokens = 128000;
	EXPECT_EQ( 850000u, LLMCompaction::threshold( model ) );
	model.maxTokens = 100000;
	EXPECT_EQ( 80000u, LLMCompaction::threshold( model ) );
	model.maxTokens = model.maxOutputTokens = 8000;
	EXPECT_EQ( 6000u, LLMCompaction::threshold( model ) );
}
