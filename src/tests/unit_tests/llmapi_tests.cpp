#include "../../tools/ecode/plugins/aiassistant/llmapi.hpp"
#include "../../tools/ecode/plugins/aiassistant/llmtoolprotocol.hpp"
#include "utest.h"

#include <algorithm>

using namespace ecode;
using json = nlohmann::json;

namespace {

constexpr auto CHAT = "https://host/v1/chat/completions";
constexpr auto RESPONSES = "https://host/v1/responses";
constexpr auto MESSAGES = "https://host/v1/messages";
constexpr auto INTERACTIONS = "https://host/v1beta/interactions";

struct Answer {
	json message;
	std::string text;
	std::string reasoning;
	std::string error;
};

LLMPrompt promptWith( json messages, const std::string& model = "m" ) {
	LLMPrompt prompt;
	prompt.model.name = model;
	prompt.messages = std::move( messages );
	prompt.system = "sys";
	prompt.conversation = "chat-id";
	prompt.tools = true;
	return prompt;
}

Answer answer( const char* url, const LLMPrompt& prompt, const std::vector<const char*>& events ) {
	Answer result;
	const auto api = LLMApi::create( url );
	api->write( prompt );
	for ( const auto* event : events ) {
		api->read( json::parse( event ), [&result]( const std::string& text, bool reasoning ) {
			( reasoning ? result.reasoning : result.text ) += text;
		} );
	}
	api->finish();
	result.message = api->getMessage();
	result.error = api->getError();
	return result;
}

json write( const char* url, const LLMPrompt& prompt ) {
	return LLMApi::create( url )->write( prompt );
}

json user( const char* text ) {
	return { { "role", "user" }, { "content", text } };
}

json toolResult( const char* id, const char* text ) {
	return { { "role", "tool" }, { "tool_call_id", id }, { "content", text } };
}

const std::vector<const char*> CLAUDE_CALLS{
	R"({"type":"message_start","message":{"content":[]}})",
	R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":"","signature":""}})",
	R"({"type":"content_block_delta","index":0,"delta":{"type":"thinking_delta","thinking":"hm"}})",
	R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"SIG"}})",
	R"({"type":"content_block_stop","index":0})",
	R"({"type":"ping"})",
	R"({"type":"content_block_start","index":1,"content_block":{"type":"text","text":""}})",
	R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"Let me "}})",
	R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"look"}})",
	R"({"type":"content_block_stop","index":1})",
	R"({"type":"content_block_start","index":2,"content_block":{"type":"tool_use","id":"toolu_1","name":"shell","input":{}}})",
	R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":""}})",
	R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"{\"comm"}})",
	R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"and\":\"ls\"}"}})",
	R"({"type":"content_block_stop","index":2})",
	R"({"type":"content_block_start","index":3,"content_block":{"type":"tool_use","id":"toolu_2","name":"list_files","input":{}}})",
	R"({"type":"content_block_stop","index":3})",
	R"({"type":"message_delta","delta":{"stop_reason":"tool_use"}})",
	R"({"type":"message_stop"})" };

const std::vector<const char*> GPT_CALL{
	R"({"type":"response.created","response":{"error":null}})",
	R"({"type":"response.output_item.added","item":{"type":"reasoning"}})",
	R"({"type":"response.reasoning_summary_part.added"})",
	R"({"type":"response.reasoning_summary_text.delta","delta":"one"})",
	R"({"type":"response.reasoning_summary_part.added"})",
	R"({"type":"response.reasoning_summary_text.delta","delta":"two"})",
	R"({"type":"response.output_item.done","item":{"id":"rs_1","type":"reasoning","summary":[],"encrypted_content":"ENC"}})",
	R"({"type":"response.output_item.added","item":{"type":"message"}})",
	R"({"type":"response.output_text.delta","delta":"Looking"})",
	R"({"type":"response.output_item.done","item":{"id":"msg_1","type":"message","status":"completed","role":"assistant","phase":"commentary","content":[{"type":"output_text","text":"Looking","annotations":[],"logprobs":[]}]}})",
	R"({"type":"response.function_call_arguments.delta","delta":"{\"command\""})",
	R"({"type":"response.output_item.done","item":{"id":"fc_1","type":"function_call","status":"completed","call_id":"call_x","name":"shell","arguments":"{\"command\":\"ls\"}"}})",
	R"({"type":"response.completed","response":{"error":null}})" };

const std::vector<const char*> GEMINI_CALL{
	R"({"interaction":{"id":"v1","status":"in_progress"},"event_type":"interaction.created"})",
	R"({"index":0,"step":{"signature":"","summary":[{"text":"think","type":"text"}],"type":"thought"},"event_type":"step.start"})",
	R"({"index":0,"delta":{"content":{"text":"ing","type":"text"},"type":"thought_summary"},"event_type":"step.delta"})",
	R"({"index":0,"delta":{"signature":"SIG","type":"thought_signature"},"event_type":"step.delta"})",
	R"({"index":0,"event_type":"step.stop"})",
	R"({"index":1,"step":{"content":[{"text":"Let me ","type":"text"}],"type":"model_output"},"event_type":"step.start"})",
	R"({"index":1,"delta":{"text":"look","type":"text"},"event_type":"step.delta"})",
	R"({"index":1,"event_type":"step.stop"})",
	R"({"index":2,"step":{"id":"fc_1","signature":"S2","type":"function_call","name":"shell","arguments":{}},"event_type":"step.start"})",
	R"({"index":2,"delta":{"arguments":"{\"comm","type":"arguments_delta"},"event_type":"step.delta"})",
	R"({"index":2,"delta":{"arguments":"and\":\"ls\"}","type":"arguments_delta"},"event_type":"step.delta"})",
	R"({"index":2,"event_type":"step.stop"})",
	R"({"interaction":{"id":"v1","status":"requires_action"},"event_type":"interaction.completed"})" };

} // namespace

UTEST( LLMApi, isChosenByTheUrl ) {
	EXPECT_TRUE( write( CHAT, promptWith( json::array( { user( "a" ) } ) ) )["messages"].size() ==
				 2 );
	EXPECT_TRUE(
		write( RESPONSES, promptWith( json::array( { user( "a" ) } ) ) ).contains( "input" ) );
	EXPECT_TRUE(
		write( MESSAGES, promptWith( json::array( { user( "a" ) } ) ) ).contains( "system" ) );
	EXPECT_TRUE(
		write( "https://host/v1/messages/?a=b", promptWith( json::array( { user( "a" ) } ) ) )
			.contains( "system" ) );
	EXPECT_TRUE( LLMApi::create( CHAT )->supportsTools() );
	EXPECT_FALSE( LLMApi::create( "http://localhost:11434/api/chat" )->supportsTools() );
}

UTEST( LLMApi, messagesSendsBackWhatItGot ) {
	auto messages = json::array( { user( "q" ) } );
	const auto prompt = promptWith( messages );
	auto got = answer( MESSAGES, prompt, CLAUDE_CALLS );
	ASSERT_TRUE( got.error.empty() );
	EXPECT_TRUE( got.text == "Let me look" );
	EXPECT_TRUE( got.reasoning == "hm" );
	const auto calls = LLMToolProtocol::finalize( got.message );
	ASSERT_TRUE( calls.size() == 2 );
	EXPECT_TRUE( calls[0].id == "toolu_1" && calls[0].name == "shell" );
	EXPECT_TRUE( calls[0].arguments == R"({"command":"ls"})" );
	EXPECT_TRUE( calls[1].arguments == "{}" );

	messages.push_back( got.message );
	messages.push_back( toolResult( "toolu_1", "a.txt" ) );
	messages.push_back( toolResult( "toolu_2", "b.txt" ) );
	messages.push_back( user( "and now?" ) );
	const auto body = write( MESSAGES, promptWith( messages ) );
	EXPECT_TRUE( body["max_tokens"].get<int>() > 0 );
	EXPECT_TRUE( body["tools"][0].contains( "input_schema" ) );
	const auto& sent = body["messages"];
	ASSERT_TRUE( sent.size() == 3 );
	ASSERT_TRUE( sent[1]["content"].size() == 4 );
	EXPECT_TRUE( sent[1]["content"][0] ==
				 json::parse( R"({"type":"thinking","thinking":"hm","signature":"SIG"})" ) );
	EXPECT_TRUE( sent[1]["content"][2]["input"]["command"] == "ls" );
	EXPECT_TRUE( sent[1]["content"][3]["input"].is_object() );
	// Both results, and then the text, in the same message.
	ASSERT_TRUE( sent[2]["content"].size() == 3 );
	EXPECT_TRUE( sent[2]["content"][0]["tool_use_id"] == "toolu_1" );
	EXPECT_TRUE( sent[2]["content"][2]["text"] == "and now?" );
	EXPECT_TRUE( sent[2]["content"][2].contains( "cache_control" ) );
	EXPECT_TRUE( body["system"][0].contains( "cache_control" ) );
	EXPECT_FALSE( sent[0]["content"][0].contains( "cache_control" ) );
}

UTEST( LLMApi, messagesOnlySendsThinkingAfterTheSameConversation ) {
	const auto got =
		answer( MESSAGES, promptWith( json::array( { user( "q" ) } ) ), CLAUDE_CALLS ).message;
	const auto thinks = []( const LLMPrompt& prompt ) {
		return write( MESSAGES, prompt )["messages"][1]["content"][0]["type"] == "thinking";
	};
	const json rest = toolResult( "toolu_1", "a" );
	auto prompt = promptWith( { user( "q" ), got, rest } );
	EXPECT_TRUE( thinks( prompt ) );
	prompt.system = "changed";
	EXPECT_FALSE( thinks( prompt ) );
	EXPECT_FALSE( thinks( promptWith( { user( "changed" ), got, rest } ) ) );
	EXPECT_FALSE( thinks( promptWith( { user( "q" ), got, rest }, "other" ) ) );

	// An edited answer is sent as the user left it, with its calls.
	auto edited = got;
	edited["content"] = "Edited";
	const auto body = write( MESSAGES, promptWith( { user( "q" ), edited, rest } ) );
	const auto& content = body["messages"][1]["content"];
	EXPECT_TRUE( content[0]["text"] == "Edited" );
	EXPECT_TRUE( content[1]["type"] == "tool_use" );
	EXPECT_TRUE( content[1]["id"] == body["messages"][2]["content"][0]["tool_use_id"] );
}

UTEST( LLMApi, messagesThinkingOptions ) {
	auto prompt = promptWith( json::array( { user( "q" ) } ) );
	prompt.reasoning = true;
	prompt.showReasoning = true;
	prompt.reasoningEffort = "high";
	prompt.model.reasoningConfiguration = LLMReasoningConfiguration{};
	prompt.model.reasoningConfiguration->type = LLMReasoningType::Effort;
	auto body = write( MESSAGES, prompt );
	EXPECT_TRUE( body["thinking"] ==
				 json::parse( R"({"type":"adaptive","display":"summarized"})" ) );
	EXPECT_TRUE( body["output_config"]["effort"] == "high" );

	prompt.model.reasoningConfiguration->type = LLMReasoningType::TokenBudget;
	prompt.reasoningBudget = 50000;
	body = write( MESSAGES, prompt );
	EXPECT_TRUE( body["max_tokens"].get<int>() > 50000 );
	EXPECT_TRUE( body["thinking"]["budget_tokens"] == 50000 );

	// Tools that were used and then disabled still have to be declared.
	const auto got = answer( MESSAGES, prompt, CLAUDE_CALLS ).message;
	prompt = promptWith( { user( "q" ), got, toolResult( "toolu_1", "a" ) } );
	prompt.tools = false;
	body = write( MESSAGES, prompt );
	EXPECT_TRUE( body["tool_choice"]["type"] == "none" );
	EXPECT_FALSE( body["tools"].empty() );
}

UTEST( LLMApi, responsesSendsBackWhatItGot ) {
	auto messages = json::array( { user( "q" ) } );
	auto prompt = promptWith( messages );
	prompt.model.reasoning = true;
	auto got = answer( RESPONSES, prompt, GPT_CALL );
	ASSERT_TRUE( got.error.empty() );
	EXPECT_TRUE( got.text == "Looking" );
	EXPECT_TRUE( got.reasoning == "one\n\ntwo" );
	const auto calls = LLMToolProtocol::finalize( got.message );
	ASSERT_TRUE( calls.size() == 1 );
	EXPECT_TRUE( calls[0].id == "call_x" && calls[0].arguments == R"({"command":"ls"})" );

	prompt.messages.push_back( got.message );
	prompt.messages.push_back( toolResult( "call_x", "a.txt" ) );
	prompt.reasoning = true;
	prompt.reasoningEffort = "low";
	auto body = write( RESPONSES, prompt );
	EXPECT_TRUE( body["store"] == false );
	EXPECT_FALSE( body.contains( "instructions" ) );
	EXPECT_TRUE( body["input"][0] == json::parse( R"({"role":"system","content":"sys"})" ) );
	EXPECT_TRUE( body["prompt_cache_key"] == "chat-id" );
	EXPECT_TRUE( body["include"] == json::array( { "reasoning.encrypted_content" } ) );
	EXPECT_TRUE( body["reasoning"] == json::parse( R"({"effort":"low"})" ) );
	EXPECT_TRUE( body["tools"][0]["type"] == "function" );
	EXPECT_TRUE( body["tools"][0].contains( "name" ) );
	const auto& input = body["input"];
	ASSERT_TRUE( input.size() == 6 );
	EXPECT_TRUE( input[2] ==
				 json::parse( R"({"type":"reasoning","summary":[],"encrypted_content":"ENC"})" ) );
	EXPECT_TRUE( input[3]["phase"] == "commentary" );
	EXPECT_FALSE( input[3].contains( "id" ) );
	EXPECT_TRUE( input[4]["type"] == "function_call" );
	EXPECT_TRUE(
		input[5] ==
		json::parse( R"({"type":"function_call_output","call_id":"call_x","output":"a.txt"})" ) );

	prompt.reasoning = false;
	EXPECT_FALSE( write( RESPONSES, prompt ).contains( "reasoning" ) );
	prompt.model.reasoningConfiguration = LLMReasoningConfiguration{ { "none", "low" } };
	EXPECT_TRUE( write( RESPONSES, prompt )["reasoning"]["effort"] == "none" );
	prompt.model.reasoningConfiguration.reset();

	// Only the same model can read the encrypted reasoning.
	prompt.model.name = "other";
	EXPECT_TRUE( write( RESPONSES, prompt )["input"].size() == 5 );
	// Models that do not reason reject its options.
	prompt.model.reasoning = false;
	EXPECT_FALSE( write( RESPONSES, prompt ).contains( "include" ) );
}

UTEST( LLMApi, conversationsMoveBetweenProviders ) {
	auto claude =
		answer( MESSAGES, promptWith( json::array( { user( "q" ) } ) ), CLAUDE_CALLS ).message;
	auto gpt = answer( RESPONSES, promptWith( json::array( { user( "q" ) } ) ), GPT_CALL ).message;
	LLMToolProtocol::finalize( claude );
	LLMToolProtocol::finalize( gpt );
	const json local = json::parse(
		R"({"role":"assistant","content":"","tool_calls":[{"id":"functions.shell:0","type":"function","function":{"name":"shell","arguments":"{\"command\":\"ls\"}"}}]})" );
	const auto messages = json::array(
		{ user( "q" ), claude, toolResult( "toolu_1", "1" ), toolResult( "toolu_2", "2" ), gpt,
		  toolResult( "call_x", "3" ), local, toolResult( "functions.shell:0", "4" ), local,
		  toolResult( "functions.shell:0", "5" ) } );

	auto body = write( CHAT, promptWith( messages ) );
	for ( const auto& message : body["messages"] )
		EXPECT_FALSE( message.contains( "native" ) );
	EXPECT_TRUE( body["messages"][2]["tool_calls"].size() == 2 );

	std::vector<std::string> calls;
	std::vector<std::string> results;
	const auto check = [&] {
		EXPECT_TRUE( calls.size() == 5 );
		EXPECT_TRUE( calls == results );
		std::sort( calls.begin(), calls.end() );
		EXPECT_TRUE( std::unique( calls.begin(), calls.end() ) == calls.end() );
		for ( const auto& id : calls )
			EXPECT_TRUE( id.find_first_of( ".:" ) == std::string::npos );
		calls.clear();
		results.clear();
	};
	body = write( MESSAGES, promptWith( messages ) );
	std::string lastRole;
	for ( const auto& message : body["messages"] ) {
		EXPECT_TRUE( message["role"] != lastRole );
		lastRole = message["role"];
		for ( const auto& block : message["content"] ) {
			if ( block["type"] == "tool_use" )
				calls.push_back( block["id"] );
			else if ( block["type"] == "tool_result" )
				results.push_back( block["tool_use_id"] );
		}
	}
	check();
	body = write( INTERACTIONS, promptWith( messages ) );
	for ( const auto& step : body["input"] ) {
		if ( step["type"] == "function_call" ) {
			calls.push_back( step["id"] );
		} else if ( step["type"] == "function_result" ) {
			results.push_back( step["call_id"] );
			EXPECT_FALSE( step["name"] == "" );
		}
	}
	check();
	body = write( RESPONSES, promptWith( messages ) );
	for ( const auto& item : body["input"] ) {
		const auto type = item.value( "type", "" );
		if ( type == "function_call" )
			calls.push_back( item["call_id"] );
		else if ( type == "function_call_output" )
			results.push_back( item["call_id"] );
	}
	check();
}

UTEST( LLMApi, reportsErrors ) {
	const auto prompt = promptWith( json::array( { user( "q" ) } ) );
	const auto errorOf = [&prompt]( const char* url, const std::vector<const char*>& events ) {
		return answer( url, prompt, events ).error;
	};
	EXPECT_TRUE( errorOf( MESSAGES, { R"({"type":"error","error":{"message":"Overloaded"}})" } ) ==
				 "Overloaded" );
	EXPECT_TRUE( errorOf( RESPONSES, { R"({"type":"error","message":"Bad"})" } ) == "Bad" );
	EXPECT_TRUE(
		errorOf( RESPONSES,
				 { R"({"type":"response.failed","response":{"error":{"message":"Failed"}}})" } ) ==
		"Failed" );
	// Cut in the middle, or a call that did not fit.
	EXPECT_FALSE( errorOf( MESSAGES, { CLAUDE_CALLS[0] } ).empty() );
	EXPECT_FALSE( errorOf( RESPONSES, { GPT_CALL[0] } ).empty() );
	auto events = CLAUDE_CALLS;
	events[events.size() - 2] = R"({"type":"message_delta","delta":{"stop_reason":"max_tokens"}})";
	EXPECT_FALSE( errorOf( MESSAGES, events ).empty() );
	events = GPT_CALL;
	events.back() = R"({"type":"response.incomplete","response":{"error":null}})";
	EXPECT_FALSE( errorOf( RESPONSES, events ).empty() );
	EXPECT_TRUE( errorOf( INTERACTIONS,
						  { R"({"error":{"message":"Late","code":"x"},"event_type":"error"})" } ) ==
				 "Late" );
	EXPECT_FALSE( errorOf( INTERACTIONS, { GEMINI_CALL[0] } ).empty() );
	EXPECT_FALSE( errorOf( INTERACTIONS, { R"({"event_type":"step.start"})" } ).empty() );
	for ( const char* status : { "incomplete", "failed" } ) {
		events = GEMINI_CALL;
		const auto last = json{ { "event_type", "interaction.completed" },
								{ "interaction", { { "status", status } } } }
							  .dump();
		events.back() = last.c_str();
		EXPECT_FALSE( errorOf( INTERACTIONS, events ).empty() );
	}
	// Unknown events are ignored, and malformed ones do not throw.
	EXPECT_FALSE( errorOf( MESSAGES, { R"({"type":"content_block_delta"})" } ).empty() );
	EXPECT_FALSE( errorOf( RESPONSES, { R"({"type":"response.output_item.done"})" } ).empty() );
}

UTEST( LLMApi, readsChatCompletionsAndOllama ) {
	const auto prompt = promptWith( json::array( { user( "q" ) } ) );
	auto got = answer( CHAT, prompt,
					   { R"({"choices":[{"delta":{"role":"assistant","reasoning_content":"hm"}}]})",
						 R"({"choices":[{"delta":{"content":"a"}}]})",
						 R"({"choices":[{"delta":{"content":"b","reasoning_content":null}}]})",
						 R"({"choices":[],"usage":{}})" } );
	EXPECT_TRUE( got.error.empty() );
	EXPECT_TRUE( got.text == "ab" && got.reasoning == "hm" );
	EXPECT_TRUE( got.message["content"] == "ab" );
	got = answer( "http://localhost:11434/api/chat", prompt,
				  { R"({"message":{"role":"assistant","content":"<think>"}})",
					R"({"message":{"content":"hm"}})", R"({"message":{"content":"</think>"}})",
					R"({"message":{"content":"hi"},"done":false})",
					R"({"message":{"content":""},"done":true})" } );
	EXPECT_TRUE( got.error.empty() );
	EXPECT_TRUE( got.text == "hi" );
	EXPECT_TRUE( got.reasoning == "<think>hm</think>" );
}

UTEST( LLMApi, interactionsSendsBackWhatItGot ) {
	auto prompt =
		promptWith( { json{ { "role", "system" }, { "content", "mine" } }, user( "q" ) } );
	prompt.reasoning = true;
	prompt.showReasoning = true;
	prompt.reasoningEffort = "low";
	prompt.model.reasoning = true;
	auto got = answer( INTERACTIONS, prompt, GEMINI_CALL );
	ASSERT_TRUE( got.error.empty() );
	EXPECT_TRUE( got.text == "Let me look" );
	EXPECT_TRUE( got.reasoning == "thinking" );
	const auto calls = LLMToolProtocol::finalize( got.message );
	ASSERT_TRUE( calls.size() == 1 );
	EXPECT_TRUE( calls[0].id == "fc_1" && calls[0].name == "shell" );
	EXPECT_TRUE( calls[0].arguments == R"({"command":"ls"})" );

	prompt.messages.push_back( got.message );
	prompt.messages.push_back( toolResult( "fc_1", "a.txt" ) );
	auto body = write( INTERACTIONS, prompt );
	EXPECT_TRUE( body["store"] == false );
	EXPECT_TRUE( body["system_instruction"] == "sys\n\nmine" );
	EXPECT_TRUE( body["prompt_cache_key"] == "chat-id" );
	EXPECT_TRUE( body["generation_config"] ==
				 json::parse( R"({"thinking_level":"low","thinking_summaries":"auto"})" ) );
	EXPECT_TRUE( body["tools"][0]["type"] == "function" );
	EXPECT_TRUE( body["tools"][0].contains( "parameters" ) );
	EXPECT_TRUE( body["input"] == json::parse( R"([
		{"type":"user_input","content":[{"type":"text","text":"q"}]},
		{"type":"thought","signature":"SIG","summary":[{"type":"text","text":"thinking"}]},
		{"type":"model_output","content":[{"type":"text","text":"Let me look"}]},
		{"type":"function_call","id":"fc_1","signature":"S2","name":"shell","arguments":{"command":"ls"}},
		{"type":"function_result","call_id":"fc_1","name":"shell","result":[{"type":"text","text":"a.txt"}]}
	])" ) );

	// An edited answer is sent as the user left it, with its calls.
	prompt.messages[2]["content"] = "Edited";
	body = write( INTERACTIONS, prompt );
	ASSERT_TRUE( body["input"].size() == 4 );
	EXPECT_TRUE( body["input"][1]["content"][0]["text"] == "Edited" );
	EXPECT_TRUE( body["input"][2]["id"] == body["input"][3]["call_id"] );
}

UTEST( LLMApi, onlyConversationsUseTheCache ) {
	const auto chat = []( const char* provider, const char* model, const char* conversation ) {
		auto prompt = promptWith( json::array( { user( "q" ) } ), model );
		prompt.model.provider = provider;
		prompt.conversation = conversation;
		return write( CHAT, prompt );
	};
	for ( const char* provider : { "openai", "mistral", "moonshotai", "togetherai" } )
		EXPECT_TRUE( chat( provider, "m", "id" )["prompt_cache_key"] == "id" );
	auto body = chat( "openrouter", "anthropic/claude", "id" );
	EXPECT_TRUE( body["session_id"] == "id" );
	EXPECT_TRUE( body["cache_control"]["type"] == "ephemeral" );
	EXPECT_FALSE( chat( "openrouter", "openai/gpt", "id" ).contains( "cache_control" ) );
	// Unknown servers can reject fields that are not part of the API.
	EXPECT_TRUE( chat( "custom", "m", "id" ).size() == chat( "custom", "m", "" ).size() );

	auto prompt = promptWith( json::array( { user( "q" ) } ) );
	prompt.tools = false;
	EXPECT_TRUE( write( MESSAGES, prompt ).dump().find( "cache_control" ) != std::string::npos );
	prompt.conversation.clear();
	for ( const char* url : { CHAT, RESPONSES, MESSAGES, INTERACTIONS } )
		EXPECT_TRUE( write( url, prompt ).dump().find( "cache" ) == std::string::npos );
}

UTEST( LLMApi, readsTheTokensOfTheRequest ) {
	const auto tokens = []( const char* url, const char* event ) {
		const auto api = LLMApi::create( url );
		api->read( json::parse( event ), []( const std::string&, bool ) {} );
		return api->getInputTokens();
	};
	EXPECT_EQ( 12u, tokens( CHAT, R"({"choices":[],"usage":{"prompt_tokens":12}})" ) );
	EXPECT_EQ( 0u, tokens( CHAT, R"({"choices":[],"usage":null})" ) );
	EXPECT_EQ( 9u, tokens( "http://localhost/api/chat",
						   R"({"message":{"content":""},"done":true,"prompt_eval_count":9})" ) );
	EXPECT_EQ(
		30u,
		tokens( RESPONSES,
				R"({"type":"response.completed","response":{"usage":{"input_tokens":30}}})" ) );
	EXPECT_EQ( 0u, tokens( RESPONSES, R"({"type":"response.completed","response":{}})" ) );
	// The cached tokens are not part of input_tokens.
	EXPECT_EQ(
		111u,
		tokens(
			MESSAGES,
			R"({"type":"message_start","message":{"usage":{"input_tokens":1,"cache_creation_input_tokens":10,"cache_read_input_tokens":100}}})" ) );
	EXPECT_EQ(
		7u,
		tokens(
			INTERACTIONS,
			R"({"event_type":"interaction.completed","interaction":{"status":"completed","usage":{"total_input_tokens":7}}})" ) );
}

UTEST( LLMApi, knowsIfTheAnswerWasCut ) {
	const auto isCut = []( const char* url, const char* event ) {
		const auto api = LLMApi::create( url );
		api->read( json::parse( event ), []( const std::string&, bool ) {} );
		return api->isCut();
	};
	EXPECT_TRUE( isCut( CHAT, R"({"choices":[{"delta":{},"finish_reason":"length"}]})" ) );
	EXPECT_FALSE( isCut( CHAT, R"({"choices":[{"delta":{},"finish_reason":"stop"}]})" ) );
	EXPECT_FALSE( isCut( CHAT, R"({"choices":[{"delta":{},"finish_reason":null}]})" ) );
	EXPECT_TRUE( isCut( "http://localhost/api/chat",
						R"({"message":{"content":""},"done":true,"done_reason":"length"})" ) );
	EXPECT_TRUE( isCut( RESPONSES, R"({"type":"response.incomplete","response":{}})" ) );
	EXPECT_FALSE( isCut( RESPONSES, R"({"type":"response.completed","response":{}})" ) );
	EXPECT_TRUE(
		isCut( MESSAGES, R"({"type":"message_delta","delta":{"stop_reason":"max_tokens"}})" ) );
	EXPECT_FALSE(
		isCut( MESSAGES, R"({"type":"message_delta","delta":{"stop_reason":"end_turn"}})" ) );
	EXPECT_TRUE( isCut(
		INTERACTIONS,
		R"({"event_type":"interaction.completed","interaction":{"status":"incomplete"}})" ) );
}

UTEST( LLMApi, declaresToolsThatCannotBeCalled ) {
	auto prompt = promptWith( json::array( { user( "hi" ) } ) );
	EXPECT_FALSE( write( CHAT, prompt ).contains( "tool_choice" ) );
	prompt.callTools = false;
	for ( const auto* url : { CHAT, RESPONSES } ) {
		const auto body = write( url, prompt );
		EXPECT_TRUE( body.contains( "tools" ) );
		EXPECT_TRUE( body["tool_choice"] == "none" );
	}
	// Changing it discards the cache of the messages.
	EXPECT_FALSE( write( MESSAGES, prompt ).contains( "tool_choice" ) );
}

UTEST( LLMApi, mistralNeedsAnAnswerAfterATool ) {
	auto prompt =
		promptWith( json::array( { user( "hi" ), toolResult( "a", "x" ), user( "no" ) } ) );
	EXPECT_EQ( 4u, write( CHAT, prompt )["messages"].size() );
	prompt.model.provider = "mistral";
	const auto messages = write( CHAT, prompt )["messages"];
	ASSERT_EQ( 5u, messages.size() );
	EXPECT_TRUE( messages[3]["role"] == "assistant" );
}
