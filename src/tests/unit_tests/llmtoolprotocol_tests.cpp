#include "../../tools/ecode/plugins/aiassistant/llmtoolprotocol.hpp"
#include "utest.h"

#include <nlohmann/json.hpp>

using namespace ecode;
using json = nlohmann::json;

UTEST( LLMToolProtocol, reconstructsInterleavedFragmentedCalls ) {
	json message;
	for (
		const char* delta : {
			R"({"role":"assistant","content":null,"reasoning_content":"Let me "})",
			R"({"reasoning_content":"look"})",
			R"({"tool_calls":[{"index":0,"id":"a","type":"function","function":{"name":"read_file","arguments":""}}]})",
			R"({"tool_calls":[{"index":0,"function":{"arguments":"{\"path\":"}}]})",
			R"({"tool_calls":[{"index":1,"id":"b","function":{"name":"shell","arguments":"{\"command\""},"extra_content":{"google":{"thought_signature":"sig"}}}]})",
			R"({"tool_calls":[{"index":0,"function":{"arguments":"\"x\"}"}}]})",
			R"({"tool_calls":[{"index":1,"function":{"arguments":":\"ls\"}"}}]})",
		} )
		LLMToolProtocol::mergeDelta( message, json::parse( delta ) );
	const auto calls = LLMToolProtocol::finalize( message );
	ASSERT_EQ( calls.size(), size_t( 2 ) );
	EXPECT_STREQ( calls[0].id.c_str(), "a" );
	EXPECT_STREQ( calls[0].arguments.c_str(), R"({"path":"x"})" );
	EXPECT_STREQ( calls[1].name.c_str(), "shell" );
	EXPECT_STREQ( calls[1].arguments.c_str(), R"({"command":"ls"})" );
	EXPECT_TRUE( message["reasoning_content"] == "Let me look" );
	EXPECT_TRUE( message["tool_calls"][1]["extra_content"]["google"]["thought_signature"] ==
				 "sig" );
	EXPECT_FALSE( message["tool_calls"][0].contains( "index" ) );
}

UTEST( LLMToolProtocol, separatesCallsThatShareAnIndex ) {
	json message;
	for ( const char* delta :
		  { R"({"tool_calls":[{"index":0,"id":"a","function":{"name":"x","arguments":"{}"}}]})",
			R"({"tool_calls":[{"index":0,"id":"b","function":{"name":"y","arguments":"{"}}]})",
			R"({"tool_calls":[{"index":0,"function":{"arguments":"}"}}]})" } )
		LLMToolProtocol::mergeDelta( message, json::parse( delta ) );
	const auto calls = LLMToolProtocol::finalize( message );
	ASSERT_EQ( calls.size(), size_t( 2 ) );
	EXPECT_STREQ( calls[0].arguments.c_str(), "{}" );
	EXPECT_STREQ( calls[1].arguments.c_str(), "{}" );
}

UTEST( LLMToolProtocol, truncatedArgumentsStayReplayable ) {
	json message;
	LLMToolProtocol::mergeDelta(
		message,
		json::parse(
			R"({"tool_calls":[{"index":0,"id":"a","function":{"name":"x","arguments":"{\"pa"}}]})" ) );
	const auto calls = LLMToolProtocol::finalize( message );
	ASSERT_EQ( calls.size(), size_t( 1 ) );
	EXPECT_STREQ( calls[0].arguments.c_str(), "{\"pa" );
	EXPECT_TRUE( message["tool_calls"][0]["function"]["arguments"] == "{}" );
}

UTEST( LLMToolProtocol, editsNeedAnUnambiguousMatch ) {
	const auto match = LLMToolProtocol::findUnique( "one two three", "two" );
	ASSERT_TRUE( match.hasValue() );
	EXPECT_EQ( match.value().start, size_t( 4 ) );
	EXPECT_EQ( match.value().end, size_t( 7 ) );
	EXPECT_TRUE( LLMToolProtocol::findUnique( "one one", "one" ).hasError() );
	EXPECT_TRUE( LLMToolProtocol::findUnique( "aaa", "aa" ).hasError() );
	EXPECT_TRUE( LLMToolProtocol::findUnique( "one", "two" ).hasError() );
	EXPECT_TRUE( LLMToolProtocol::findUnique( "one", "" ).hasError() );
	EXPECT_TRUE( LLMToolProtocol::findUnique( "", "" ).hasValue() );
}

UTEST( LLMToolProtocol, commandsCannotEscapeTheirCodeBlock ) {
	const auto block = LLMToolProtocol::codeBlock( "echo ```\nrm x", "sh" );
	EXPECT_STREQ( block.c_str(), "\n````sh\necho ```\nrm x\n````\n" );
}

UTEST( LLMToolProtocol, removesTheDisplayedReasoning ) {
	const auto strip = []( std::string_view text ) {
		return std::string( LLMToolProtocol::withoutReasoning( text ) );
	};
	EXPECT_TRUE( strip( "```reasoning\nhm\n```\n\nanswer" ) == "answer" );
	EXPECT_TRUE( strip( "```reasoning\nhm" ) == "" );
	EXPECT_TRUE( strip( "answer" ) == "answer" );
}

UTEST( LLMToolOutput, keepsBothEndsOfALongOutput ) {
	LLMToolOutput whole( 4, 4 );
	whole.append( "abcdefgh" );
	EXPECT_TRUE( whole.toString() == "abcdefgh" );
	LLMToolOutput output( 4, 4 );
	for ( char c = 'a'; c <= 'z'; ++c )
		output.append( std::string_view( &c, 1 ) );
	EXPECT_TRUE( output.toString() == "abcd\n[... 18 bytes omitted ...]\nwxyz" );
}
