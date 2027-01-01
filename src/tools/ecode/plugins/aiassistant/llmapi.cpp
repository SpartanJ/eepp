#include "llmapi.hpp"
#include "llmtoolprotocol.hpp"

#include <eepp/core/string.hpp>
#include <eepp/system/md5.hpp>

#include <algorithm>
#include <cctype>
#include <map>
#include <vector>

using namespace EE;
using namespace EE::Network;
using namespace EE::System;
using json = nlohmann::json;

namespace ecode {

static constexpr auto CONNECTION_CLOSED = "The connection was closed before the answer ended.";
static constexpr auto TOO_LONG =
	"The answer reached the maximum number of output tokens while it was writing a tool call.";

static std::string dump( const json& value ) {
	return value.dump( -1, ' ', false, json::error_handler_t::replace );
}

static std::string stringOf( const json& object, const char* key ) {
	const auto it = object.find( key );
	return it != object.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

static std::size_t numberOf( const json& object, const char* key ) {
	const auto it = object.find( key );
	return it != object.end() && it->is_number_unsigned() ? it->get<std::size_t>() : 0;
}

static bool isBlank( const std::string& text ) {
	return text.find_first_not_of( " \t\r\n" ) == std::string::npos;
}

static std::string withoutSpaces( std::string text ) {
	text.erase( std::remove_if( text.begin(), text.end(),
								[]( unsigned char c ) { return std::isspace( c ); } ),
				text.end() );
	return text;
}

static json toolCall( std::string id, std::string name, std::string arguments ) {
	return { { "id", std::move( id ) },
			 { "type", "function" },
			 { "function",
			   { { "name", std::move( name ) }, { "arguments", std::move( arguments ) } } } };
}

static json toInput( const std::string& arguments ) {
	auto input = json::parse( arguments, nullptr, false );
	return input.is_object() ? input : json::object();
}

// What an API sent, to send it back as it was: some of it can not be written in other formats. It
// is only valid while the user does not edit the text that the chat shows.
static json nativeItems( const json& message, const char* api, const std::string& text ) {
	const auto native = message.find( "native" );
	if ( native == message.end() || !native->is_object() || stringOf( *native, "api" ) != api ||
		 !native->contains( "items" ) || !( *native )["items"].is_array() ||
		 withoutSpaces( text ) != withoutSpaces( stringOf( message, "content" ) ) )
		return {};
	return ( *native )["items"];
}

// Other providers can use ids that an API rejects, or repeat them: they are replaced.
class ToolCallIds {
  public:
	std::string add( const std::string& id ) {
		return mIds[id] = "call_" + std::to_string( ++mCount );
	}

	void keep( const std::string& id ) { mIds[id] = id; }

	std::string of( const std::string& id ) const {
		const auto it = mIds.find( id );
		return it != mIds.end() ? it->second : id;
	}

  private:
	std::map<std::string, std::string> mIds;
	std::size_t mCount{ 0 };
};

template <typename Callback> static void forEachToolCall( const json& message, Callback callback ) {
	const auto calls = message.find( "tool_calls" );
	if ( calls == message.end() || !calls->is_array() )
		return;
	for ( const auto& call : *calls ) {
		const auto& function = call.at( "function" );
		callback( stringOf( call, "id" ), stringOf( function, "name" ),
				  stringOf( function, "arguments" ) );
	}
}

// Chat Completions, and the stream of Ollama.
class ChatCompletionsApi : public LLMApi {
  public:
	explicit ChatCompletionsApi( bool supportsTools ) : mSupportsTools( supportsTools ) {}

	bool supportsTools() const override { return mSupportsTools; }

	json write( const LLMPrompt& prompt ) override {
		const auto& model = prompt.model;
		json body{ { "model", model.name }, { "stream", true }, { "messages", prompt.messages } };
		auto& messages = body["messages"];
		for ( auto& message : messages )
			message.erase( "native" );
		if ( !prompt.system.empty() ) {
			// Many chat templates only accept one system message, and only as the first message.
			if ( !messages.empty() && messages.front()["role"] == "system" ) {
				messages.front()["content"] =
					prompt.system + "\n\n" + stringOf( messages.front(), "content" );
			} else {
				const json system{ { "role", "system" }, { "content", prompt.system } };
				messages.insert( messages.begin(), system );
			}
		}
		if ( prompt.tools ) {
			body["tools"] = LLMToolProtocol::definitions();
			if ( !prompt.callTools )
				body["tool_choice"] = "none";
		}
		if ( model.provider == "mistral" )
			answerTools( messages );
		// The others send it anyway, or could reject the field.
		if ( model.provider == "openai" || model.provider == "deepseek" ||
			 model.provider == "llama.cpp" || model.provider == "lmstudio" )
			body["stream_options"] = { { "include_usage", true } };
		if ( model.maxOutputTokens )
			body["max_tokens"] = *model.maxOutputTokens;
		if ( !prompt.conversation.empty() )
			addCache( body, prompt );
		if ( !prompt.reasoning || !model.reasoningConfiguration )
			return body;
		switch ( model.reasoningConfiguration->type ) {
			case LLMReasoningType::Effort:
				if ( prompt.reasoningEffort.empty() )
					break;
				if ( model.provider == "openrouter" )
					body["reasoning"] = { { "effort", prompt.reasoningEffort } };
				else
					body["reasoning_effort"] = prompt.reasoningEffort;
				break;
			case LLMReasoningType::Toggle:
				body["reasoning"] = { { "enabled", true } };
				break;
			case LLMReasoningType::TokenBudget:
				body["reasoning"] = { { "max_tokens", prompt.reasoningBudget } };
				break;
			case LLMReasoningType::None:
				break;
		}
		return body;
	}

  protected:
	bool mSupportsTools;
	bool mFirstMessage{ true };
	bool mReasoning{ false };

	// Mistral rejects a message of the user after the result of a tool, which happens when the user
	// stops the model and writes something else.
	static void answerTools( json& messages ) {
		for ( std::size_t i = 1; i < messages.size(); ++i ) {
			if ( messages[i]["role"] == "user" && messages[i - 1]["role"] == "tool" ) {
				const json answer{ { "role", "assistant" }, { "content", "OK." } };
				messages.insert( messages.begin() + i, answer );
			}
		}
	}

	// The cache is automatic in most providers. These fields make it more likely to be found, but
	// they are not part of the common API: other providers could reject them.
	static void addCache( json& body, const LLMPrompt& prompt ) {
		const auto& provider = prompt.model.provider;
		if ( provider == "openrouter" ) {
			body["session_id"] = prompt.conversation;
			if ( prompt.model.name.find( "anthropic/" ) != std::string::npos )
				body["cache_control"] = { { "type", "ephemeral" } };
		} else if ( provider == "openai" || provider == "mistral" || provider == "moonshotai" ||
					provider == "togetherai" ) {
			body["prompt_cache_key"] = prompt.conversation;
		}
	}

	void onEvent( const json& event, const Output& output ) override {
		if ( event.contains( "usage" ) && event["usage"].is_object() )
			mInputTokens = numberOf( event["usage"], "prompt_tokens" );
		else if ( event.contains( "prompt_eval_count" ) )
			mInputTokens = numberOf( event, "prompt_eval_count" );
		const auto choices = event.find( "choices" );
		if ( choices != event.end() && choices->is_array() ) {
			for ( const auto& choice : *choices ) {
				if ( !choice.is_object() )
					continue;
				if ( stringOf( choice, "finish_reason" ) == "length" )
					mCut = true;
				if ( choice.contains( "delta" ) && choice["delta"].is_object() )
					onDelta( choice["delta"], output );
			}
		} else if ( event.contains( "message" ) && event["message"].is_object() ) {
			mCut = stringOf( event, "done_reason" ) == "length";
			onOllamaMessage( stringOf( event["message"], "content" ), output );
		}
	}

	void onDelta( const json& delta, const Output& output ) {
		LLMToolProtocol::mergeDelta( mMessage, delta );
		for ( const char* key : { "reasoning_content", "reasoning", "content" } ) {
			const auto value = delta.find( key );
			if ( value == delta.end() || value->is_null() )
				continue;
			if ( value->is_string() && *value != "" )
				output( value->get<std::string>(), key != std::string_view( "content" ) );
			break;
		}
	}

	void onOllamaMessage( const std::string& text, const Output& output ) {
		if ( text.empty() )
			return;
		if ( mFirstMessage )
			mReasoning = String::startsWith( text, "<think>" );
		mFirstMessage = false;
		output( text, mReasoning );
		if ( mReasoning && String::endsWith( text, "</think>" ) )
			mReasoning = false;
	}
};

// OpenAI Responses.
class ResponsesApi : public LLMApi {
  public:
	json write( const LLMPrompt& prompt ) override {
		const auto& model = prompt.model;
		mModel = model.name;
		// Without "store" OpenAI does not keep the conversation: the reasoning comes encrypted, and
		// goes back with the next request.
		json body{ { "model", model.name }, { "stream", true }, { "store", false } };
		if ( !prompt.conversation.empty() )
			body["prompt_cache_key"] = prompt.conversation;
		auto& items = body["input"] = json::array();
		// Not in "instructions": the newest models of OpenAI never cache them.
		if ( !prompt.system.empty() )
			items.push_back( { { "role", "system" }, { "content", prompt.system } } );
		addInput( items, prompt.messages );
		if ( prompt.tools ) {
			auto& tools = body["tools"] = json::array();
			for ( const auto& definition : LLMToolProtocol::definitions() ) {
				json tool = definition["function"];
				tool["type"] = "function";
				// Strict functions can not have optional parameters.
				tool["strict"] = false;
				tools.push_back( std::move( tool ) );
			}
			if ( !prompt.callTools )
				body["tool_choice"] = "none";
		}
		if ( model.maxOutputTokens )
			body["max_output_tokens"] = *model.maxOutputTokens;
		// Other models reject these fields.
		if ( model.reasoning || model.reasoningConfiguration ) {
			body["include"] = json::array( { "reasoning.encrypted_content" } );
			json reasoning = json::object();
			if ( prompt.reasoning && !prompt.reasoningEffort.empty() )
				reasoning["effort"] = prompt.reasoningEffort;
			else if ( !prompt.reasoning && canDisableReasoning( model ) )
				reasoning["effort"] = "none";
			if ( prompt.showReasoning )
				reasoning["summary"] = "auto";
			if ( !reasoning.empty() )
				body["reasoning"] = std::move( reasoning );
		}
		return body;
	}

  protected:
	std::string mModel;
	json mItems = json::array();
	bool mHasText{ false };
	bool mHasReasoning{ false };
	bool mNewText{ false };
	bool mNewReasoning{ false };
	bool mEnded{ false };
	bool mIncomplete{ false };

	static bool canDisableReasoning( const LLMModel& model ) {
		if ( !model.reasoningConfiguration )
			return false;
		const auto& efforts = model.reasoningConfiguration->efforts;
		return std::find( efforts.begin(), efforts.end(), "none" ) != efforts.end();
	}

	static std::string textOf( const json& items ) {
		std::string text;
		for ( const auto& item : items ) {
			if ( item["type"] != "message" )
				continue;
			for ( const auto& part : item["content"] )
				text += stringOf( part, part["type"] == "refusal" ? "refusal" : "text" );
		}
		return text;
	}

	void addInput( json& result, const json& messages ) const {
		ToolCallIds ids;
		for ( const auto& message : messages ) {
			const auto role = stringOf( message, "role" );
			const auto content = stringOf( message, "content" );
			if ( role == "tool" ) {
				result.push_back( { { "type", "function_call_output" },
									{ "call_id", ids.of( stringOf( message, "tool_call_id" ) ) },
									{ "output", content } } );
				continue;
			}
			if ( role == "assistant" && message.contains( "native" ) ) {
				const auto& native = message["native"];
				const auto text = native.is_object() && native.contains( "items" )
									  ? textOf( native["items"] )
									  : std::string{};
				const auto items = nativeItems( message, "responses", text );
				if ( !items.is_null() ) {
					const bool sameModel = stringOf( native, "model" ) == mModel;
					for ( const auto& item : items ) {
						if ( item["type"] == "function_call" )
							ids.keep( stringOf( item, "call_id" ) );
						if ( item["type"] != "reasoning" || sameModel )
							result.push_back( item );
					}
					continue;
				}
			}
			if ( !isBlank( content ) )
				result.push_back( { { "role", role }, { "content", content } } );
			forEachToolCall( message, [&]( const auto& id, const auto& name, const auto& args ) {
				result.push_back( { { "type", "function_call" },
									{ "call_id", ids.add( id ) },
									{ "name", name },
									{ "arguments", args } } );
			} );
		}
	}

	void write( const std::string& text, bool fromReasoning, const Output& output ) {
		// The chat shows the reasoning before the answer.
		if ( text.empty() || ( fromReasoning && mHasText ) )
			return;
		auto& isNew = fromReasoning ? mNewReasoning : mNewText;
		auto& hasAny = fromReasoning ? mHasReasoning : mHasText;
		output( isNew && hasAny ? "\n\n" + text : text, fromReasoning );
		isNew = false;
		hasAny = true;
	}

	void onEvent( const json& event, const Output& output ) override {
		const auto type = stringOf( event, "type" );
		if ( type == "response.output_text.delta" || type == "response.refusal.delta" ) {
			write( stringOf( event, "delta" ), false, output );
		} else if ( type == "response.reasoning_summary_text.delta" ||
					type == "response.reasoning_text.delta" ) {
			write( stringOf( event, "delta" ), true, output );
		} else if ( type == "response.reasoning_summary_part.added" ) {
			mNewReasoning = true;
		} else if ( type == "response.output_item.added" ) {
			mNewText = true;
			mNewReasoning = true;
		} else if ( type == "response.output_item.done" ) {
			addItem( event.at( "item" ) );
		} else if ( type == "response.completed" || type == "response.incomplete" ) {
			mEnded = true;
			mIncomplete = type == "response.incomplete";
			mCut = mIncomplete;
			const auto& response = event.at( "response" );
			if ( response.contains( "usage" ) && response["usage"].is_object() )
				mInputTokens = numberOf( response["usage"], "input_tokens" );
		} else if ( type == "response.failed" ) {
			const auto& response = event.at( "response" );
			mError = response.contains( "error" ) && response["error"].is_object()
						 ? stringOf( response["error"], "message" )
						 : std::string{};
			if ( mError.empty() )
				mError = "The provider could not complete the answer.";
		} else if ( type == "error" ) {
			mError = stringOf( event, "message" );
			if ( mError.empty() )
				mError = dump( event );
		}
	}

	void addItem( json item ) {
		const auto type = stringOf( item, "type" );
		// The ids refer to stored items.
		item.erase( "id" );
		item.erase( "status" );
		if ( type == "message" ) {
			auto content = json::array();
			for ( const auto& part : item.at( "content" ) ) {
				const char* key = part.at( "type" ) == "refusal" ? "refusal" : "text";
				content.push_back( { { "type", part["type"] }, { key, stringOf( part, key ) } } );
			}
			item["content"] = std::move( content );
		} else if ( type == "reasoning" ) {
			if ( stringOf( item, "encrypted_content" ).empty() )
				return;
			item.erase( "content" );
		} else if ( type != "function_call" ) {
			return;
		}
		mItems.push_back( std::move( item ) );
	}

	void onFinish() override {
		if ( !mEnded ) {
			mError = CONNECTION_CLOSED;
			return;
		}
		mMessage = { { "content", textOf( mItems ) } };
		for ( const auto& item : mItems ) {
			if ( item["type"] != "function_call" )
				continue;
			if ( mIncomplete ) {
				mError = TOO_LONG;
				return;
			}
			mMessage["tool_calls"].push_back( toolCall( stringOf( item, "call_id" ),
														stringOf( item, "name" ),
														stringOf( item, "arguments" ) ) );
		}
		mMessage["native"] = {
			{ "api", "responses" }, { "model", mModel }, { "items", std::move( mItems ) } };
	}
};

// Anthropic Messages.
class MessagesApi : public LLMApi {
  public:
	void authorize( Http::Request& request, const std::string& apiKey ) const override {
		request.setHeader( "x-api-key", apiKey );
		request.setHeader( "anthropic-version", "2023-06-01" );
	}

	json write( const LLMPrompt& prompt ) override {
		// It is mandatory. All the models since Claude 4 accept this one.
		static constexpr std::size_t DefaultMaxTokens = 32000;
		const auto& model = prompt.model;
		mModel = model.name;
		json body{ { "model", model.name },
				   { "stream", true },
				   { "max_tokens", model.maxOutputTokens.value_or( DefaultMaxTokens ) } };

		auto system = json::array();
		const auto addSystem = [&system]( const std::string& text ) {
			if ( !isBlank( text ) )
				system.push_back( textBlock( text ) );
		};
		addSystem( prompt.system );
		bool hasToolCalls = false;
		for ( const auto& message : prompt.messages ) {
			if ( stringOf( message, "role" ) == "system" )
				addSystem( stringOf( message, "content" ) );
			hasToolCalls = hasToolCalls || message.contains( "tool_calls" );
		}
		if ( !system.empty() )
			body["system"] = system;

		// A conversation that used tools has to declare them, even if they are disabled now.
		if ( prompt.tools || hasToolCalls ) {
			auto& tools = body["tools"] = json::array();
			for ( const auto& definition : LLMToolProtocol::definitions() ) {
				const auto& function = definition["function"];
				tools.push_back( { { "name", function["name"] },
								   { "description", function["description"] },
								   { "input_schema", function["parameters"] } } );
			}
			if ( !prompt.tools )
				body["tool_choice"] = { { "type", "none" } };
		}

		mPrefix = MD5::fromString( mModel + dump( system ) + dump( body.value( "tools", json{} ) ) )
					  .toHexString();
		body["messages"] = messages( prompt.messages );
		addThinking( body, prompt );
		// Each message, and each round of tools, sends the whole conversation again.
		if ( !prompt.conversation.empty() ) {
			const json ephemeral{ { "type", "ephemeral" } };
			if ( !system.empty() )
				body["system"].back()["cache_control"] = ephemeral;
			if ( !body["messages"].empty() ) {
				auto& last = body["messages"].back();
				if ( last["role"] == "user" )
					last["content"].back()["cache_control"] = ephemeral;
			}
		}
		return body;
	}

  protected:
	struct Block {
		json content;
		std::string input;
	};

	std::string mModel;
	std::string mPrefix;
	std::string mStopReason;
	std::map<int, Block> mBlocks;
	bool mHasText{ false };
	bool mNewText{ false };
	bool mEnded{ false };

	static json textBlock( const std::string& text ) {
		return { { "type", "text" }, { "text", text } };
	}

	static bool isThinking( const json& block ) {
		return block["type"] == "thinking" || block["type"] == "redacted_thinking";
	}

	static std::string textOf( const json& items ) {
		std::string text;
		for ( const auto& item : items )
			if ( item["type"] == "text" )
				text += stringOf( item, "text" );
		return text;
	}

	// Also leaves in mPrefix what identifies everything that this request sends.
	json messages( const json& source ) {
		json result = json::array();
		ToolCallIds ids;
		std::size_t hashed = 0;
		const auto updatePrefix = [this, &result, &hashed] {
			for ( ; hashed < result.size(); ++hashed )
				mPrefix = MD5::fromString( mPrefix + dump( result[hashed] ) ).toHexString();
		};
		const auto add = [&result, &hashed]( const char* role, json content ) {
			if ( content.empty() )
				return;
			// All the results of a round of tools have to be in the same message.
			if ( result.size() > hashed && result.back()["role"] == role ) {
				for ( auto& block : content )
					result.back()["content"].push_back( std::move( block ) );
			} else {
				result.push_back( { { "role", role }, { "content", std::move( content ) } } );
			}
		};
		for ( const auto& message : source ) {
			const auto role = stringOf( message, "role" );
			const auto text = stringOf( message, "content" );
			if ( role == "tool" ) {
				json content = json::array();
				content.push_back(
					{ { "type", "tool_result" },
					  { "tool_use_id", ids.of( stringOf( message, "tool_call_id" ) ) },
					  { "content", text } } );
				add( "user", std::move( content ) );
			} else if ( role == "assistant" ) {
				updatePrefix();
				add( "assistant", answer( message, text, ids ) );
			} else if ( role != "system" && !isBlank( text ) ) {
				json content = json::array();
				content.push_back( textBlock( text ) );
				add( "user", std::move( content ) );
			}
		}
		updatePrefix();
		return result;
	}

	json answer( const json& message, const std::string& text, ToolCallIds& ids ) const {
		json content = json::array();
		if ( message.contains( "native" ) ) {
			const auto& native = message["native"];
			const auto items = nativeItems( message, "messages",
											native.is_object() && native.contains( "items" )
												? textOf( native["items"] )
												: std::string{} );
			if ( !items.is_null() ) {
				// The thinking is signed: models can reject it when anything before it changed,
				// such as the instructions, a linked file, or a message that the user edited.
				const bool samePrefix = stringOf( native, "prefix" ) == mPrefix;
				for ( const auto& item : items ) {
					if ( item["type"] == "tool_use" )
						ids.keep( stringOf( item, "id" ) );
					if ( samePrefix || !isThinking( item ) )
						content.push_back( item );
				}
				return content;
			}
		}
		if ( !isBlank( text ) )
			content.push_back( textBlock( text ) );
		forEachToolCall( message, [&]( const auto& id, const auto& name, const auto& args ) {
			content.push_back( { { "type", "tool_use" },
								 { "id", ids.add( id ) },
								 { "name", name },
								 { "input", toInput( args ) } } );
		} );
		return content;
	}

	static void addThinking( json& body, const LLMPrompt& prompt ) {
		if ( !prompt.reasoning || !prompt.model.reasoningConfiguration )
			return;
		json thinking{ { "type", "adaptive" } };
		switch ( prompt.model.reasoningConfiguration->type ) {
			case LLMReasoningType::Effort:
				if ( prompt.reasoningEffort.empty() )
					return;
				body["output_config"] = { { "effort", prompt.reasoningEffort } };
				break;
			case LLMReasoningType::TokenBudget: {
				// These models can not start to think in the middle of a round of tools.
				const auto& messages = body["messages"];
				if ( messages.size() > 1 &&
					 messages.back()["content"].front()["type"] == "tool_result" &&
					 !isThinking( messages[messages.size() - 2]["content"].front() ) )
					return;
				thinking = { { "type", "enabled" }, { "budget_tokens", prompt.reasoningBudget } };
				// The budget is part of the output.
				if ( body["max_tokens"].get<std::size_t>() <= prompt.reasoningBudget )
					body["max_tokens"] = prompt.reasoningBudget + 4096;
				break;
			}
			case LLMReasoningType::Toggle:
				break;
			case LLMReasoningType::None:
				return;
		}
		if ( prompt.showReasoning )
			thinking["display"] = "summarized";
		body["thinking"] = std::move( thinking );
	}

	void onEvent( const json& event, const Output& output ) override {
		const auto type = stringOf( event, "type" );
		if ( type == "message_start" ) {
			const auto& message = event.at( "message" );
			if ( message.contains( "usage" ) && message["usage"].is_object() ) {
				for ( const char* key :
					  { "input_tokens", "cache_creation_input_tokens", "cache_read_input_tokens" } )
					mInputTokens += numberOf( message["usage"], key );
			}
		} else if ( type == "content_block_start" ) {
			auto& block = mBlocks[event.at( "index" ).get<int>()];
			block = { event.at( "content_block" ), {} };
			mNewText = true;
			if ( block.content.at( "type" ) == "text" )
				write( stringOf( block.content, "text" ), false, output );
		} else if ( type == "content_block_delta" ) {
			auto& block = mBlocks[event.at( "index" ).get<int>()];
			const auto& delta = event.at( "delta" );
			const auto deltaType = stringOf( delta, "type" );
			if ( deltaType == "text_delta" ) {
				append( block.content, "text", delta );
				write( stringOf( delta, "text" ), false, output );
			} else if ( deltaType == "thinking_delta" ) {
				append( block.content, "thinking", delta );
				write( stringOf( delta, "thinking" ), true, output );
			} else if ( deltaType == "signature_delta" ) {
				append( block.content, "signature", delta );
			} else if ( deltaType == "input_json_delta" ) {
				block.input += stringOf( delta, "partial_json" );
			}
		} else if ( type == "message_delta" ) {
			const auto reason = stringOf( event.at( "delta" ), "stop_reason" );
			if ( !reason.empty() )
				mStopReason = reason;
			mCut = mStopReason == "max_tokens" || mStopReason == "model_context_window_exceeded";
		} else if ( type == "message_stop" ) {
			mEnded = true;
		}
	}

	static void append( json& block, const char* key, const json& delta ) {
		block[key] = stringOf( block, key ) + stringOf( delta, key );
	}

	void write( const std::string& text, bool fromReasoning, const Output& output ) {
		// The chat shows the reasoning before the answer.
		if ( text.empty() || ( fromReasoning && mHasText ) )
			return;
		output( !fromReasoning && mNewText && mHasText ? "\n\n" + text : text, fromReasoning );
		if ( !fromReasoning ) {
			mHasText = true;
			mNewText = false;
		}
	}

	void onFinish() override {
		if ( !mEnded ) {
			mError = CONNECTION_CLOSED;
			return;
		}
		if ( mStopReason == "refusal" ) {
			mError = "The model refused to answer.";
			return;
		}
		json items = json::array();
		json calls = json::array();
		for ( auto& [_, block] : mBlocks ) {
			auto& content = block.content;
			const auto type = stringOf( content, "type" );
			// They are not accepted back.
			if ( type.empty() || ( type == "text" && isBlank( stringOf( content, "text" ) ) ) )
				continue;
			if ( type == "tool_use" ) {
				// Only then all the calls are complete.
				if ( mStopReason != "tool_use" ) {
					mError = TOO_LONG;
					return;
				}
				if ( block.input.empty() && content.contains( "input" ) )
					block.input = dump( content["input"] );
				content["input"] = toInput( block.input );
				calls.push_back( toolCall( stringOf( content, "id" ), stringOf( content, "name" ),
										   std::move( block.input ) ) );
			}
			items.push_back( std::move( content ) );
		}
		mMessage = { { "content", textOf( items ) } };
		if ( !calls.empty() )
			mMessage["tool_calls"] = std::move( calls );
		mMessage["native"] = { { "api", "messages" },
							   { "model", mModel },
							   { "prefix", mPrefix },
							   { "items", std::move( items ) } };
	}
};

// Interactions of Gemini.
class InteractionsApi : public LLMApi {
  public:
	void authorize( Http::Request& request, const std::string& apiKey ) const override {
		request.setHeader( "x-goog-api-key", apiKey );
	}

	json write( const LLMPrompt& prompt ) override {
		const auto& model = prompt.model;
		mModel = model.name;
		// Without "store" Google does not keep the conversation. The cache works anyway.
		json body{ { "model", model.name }, { "stream", true }, { "store", false } };
		if ( !prompt.conversation.empty() )
			body["prompt_cache_key"] = prompt.conversation;
		std::string system( prompt.system );
		for ( const auto& message : prompt.messages ) {
			const auto content = stringOf( message, "content" );
			if ( stringOf( message, "role" ) == "system" && !isBlank( content ) )
				system += ( system.empty() ? "" : "\n\n" ) + content;
		}
		if ( !system.empty() )
			body["system_instruction"] = std::move( system );
		body["input"] = input( prompt.messages );
		if ( prompt.tools ) {
			auto& tools = body["tools"] = json::array();
			for ( const auto& definition : LLMToolProtocol::definitions() ) {
				json tool = definition["function"];
				tool["type"] = "function";
				tools.push_back( std::move( tool ) );
			}
		}
		json config = json::object();
		if ( model.maxOutputTokens )
			config["max_output_tokens"] = *model.maxOutputTokens;
		if ( prompt.reasoning && !prompt.reasoningEffort.empty() )
			config["thinking_level"] = prompt.reasoningEffort;
		if ( prompt.showReasoning && ( model.reasoning || model.reasoningConfiguration ) )
			config["thinking_summaries"] = "auto";
		if ( !config.empty() )
			body["generation_config"] = std::move( config );
		return body;
	}

  protected:
	struct Step {
		json content;
		std::string arguments;
	};

	std::string mModel;
	std::string mStatus;
	std::map<int, Step> mSteps;
	bool mHasText{ false };
	bool mNewText{ false };

	static json textContent( const std::string& text ) {
		return json::array( { json{ { "type", "text" }, { "text", text } } } );
	}

	static std::string textOf( const json& content ) {
		std::string text;
		if ( content.is_array() )
			for ( const auto& part : content )
				if ( stringOf( part, "type" ) == "text" )
					text += stringOf( part, "text" );
		return text;
	}

	static std::string answerOf( const json& steps ) {
		std::string text;
		for ( const auto& step : steps )
			if ( step["type"] == "model_output" )
				text += textOf( step.value( "content", json::array() ) );
		return text;
	}

	static json input( const json& messages ) {
		json result = json::array();
		ToolCallIds ids;
		std::map<std::string, std::string> names;
		for ( const auto& message : messages ) {
			const auto role = stringOf( message, "role" );
			const auto text = stringOf( message, "content" );
			if ( role == "tool" ) {
				const auto id = ids.of( stringOf( message, "tool_call_id" ) );
				result.push_back( { { "type", "function_result" },
									{ "call_id", id },
									{ "name", names[id] },
									{ "result", textContent( text ) } } );
			} else if ( role == "assistant" ) {
				if ( message.contains( "native" ) ) {
					const auto& native = message["native"];
					const auto steps = nativeItems( message, "interactions",
													native.is_object() && native.contains( "items" )
														? answerOf( native["items"] )
														: std::string{} );
					if ( !steps.is_null() ) {
						for ( const auto& step : steps ) {
							if ( step["type"] == "function_call" ) {
								const auto id = stringOf( step, "id" );
								ids.keep( id );
								names[id] = stringOf( step, "name" );
							}
							// The signatures are also valid for other models of Gemini.
							result.push_back( step );
						}
						continue;
					}
				}
				if ( !isBlank( text ) )
					result.push_back(
						{ { "type", "model_output" }, { "content", textContent( text ) } } );
				forEachToolCall( message,
								 [&]( const auto& id, const auto& name, const auto& args ) {
									 const auto newId = ids.add( id );
									 names[newId] = name;
									 result.push_back( { { "type", "function_call" },
														 { "id", newId },
														 { "name", name },
														 { "arguments", toInput( args ) } } );
								 } );
			} else if ( role != "system" && !isBlank( text ) ) {
				result.push_back(
					{ { "type", "user_input" }, { "content", textContent( text ) } } );
			}
		}
		return result;
	}

	void write( const std::string& text, bool fromReasoning, const Output& output ) {
		// The chat shows the reasoning before the answer.
		if ( text.empty() || ( fromReasoning && mHasText ) )
			return;
		output( !fromReasoning && mNewText && mHasText ? "\n\n" + text : text, fromReasoning );
		if ( !fromReasoning ) {
			mHasText = true;
			mNewText = false;
		}
	}

	static void appendText( json& step, const char* key, const std::string& text ) {
		auto& content = step[key];
		if ( content.is_array() && !content.empty() &&
			 stringOf( content.back(), "type" ) == "text" ) {
			content.back()["text"] = stringOf( content.back(), "text" ) + text;
			return;
		}
		if ( !content.is_array() )
			content = json::array();
		content.push_back( { { "type", "text" }, { "text", text } } );
	}

	void onEvent( const json& event, const Output& output ) override {
		const auto type = stringOf( event, "event_type" );
		if ( type == "step.start" ) {
			auto& step = mSteps[event.at( "index" ).get<int>()];
			step = { event.at( "step" ), {} };
			mNewText = true;
			// The first piece can come here.
			const auto stepType = stringOf( step.content, "type" );
			if ( stepType == "model_output" )
				write( textOf( step.content.value( "content", json::array() ) ), false, output );
			else if ( stepType == "thought" )
				write( textOf( step.content.value( "summary", json::array() ) ), true, output );
		} else if ( type == "step.delta" ) {
			auto& step = mSteps[event.at( "index" ).get<int>()];
			const auto& delta = event.at( "delta" );
			const auto deltaType = stringOf( delta, "type" );
			if ( deltaType == "text" ) {
				const auto text = stringOf( delta, "text" );
				appendText( step.content, "content", text );
				write( text, false, output );
			} else if ( deltaType == "thought_summary" ) {
				const auto text = stringOf( delta.at( "content" ), "text" );
				appendText( step.content, "summary", text );
				write( text, true, output );
			} else if ( deltaType == "thought_signature" ) {
				step.content["signature"] =
					stringOf( step.content, "signature" ) + stringOf( delta, "signature" );
			} else if ( deltaType == "arguments_delta" ) {
				step.arguments += stringOf( delta, "arguments" );
			}
		} else if ( type == "interaction.completed" ) {
			const auto& interaction = event.at( "interaction" );
			mStatus = stringOf( interaction, "status" );
			mCut = mStatus == "incomplete";
			if ( interaction.contains( "usage" ) && interaction["usage"].is_object() )
				mInputTokens = numberOf( interaction["usage"], "total_input_tokens" );
		}
	}

	void onFinish() override {
		if ( mStatus.empty() ) {
			mError = CONNECTION_CLOSED;
			return;
		}
		if ( mStatus == "failed" || mStatus == "cancelled" ) {
			mError = "The provider could not complete the answer.";
			return;
		}
		json items = json::array();
		json calls = json::array();
		for ( auto& [_, step] : mSteps ) {
			auto& content = step.content;
			const auto type = stringOf( content, "type" );
			if ( type == "function_call" ) {
				// Only then all the calls are complete.
				if ( mStatus == "incomplete" ) {
					mError = TOO_LONG;
					return;
				}
				if ( step.arguments.empty() && content.contains( "arguments" ) )
					step.arguments = dump( content["arguments"] );
				content["arguments"] = toInput( step.arguments );
				calls.push_back( toolCall( stringOf( content, "id" ), stringOf( content, "name" ),
										   std::move( step.arguments ) ) );
			} else if ( type.empty() ||
						( type == "model_output" &&
						  textOf( content.value( "content", json::array() ) ).empty() ) ) {
				continue;
			}
			items.push_back( std::move( content ) );
		}
		mMessage = { { "content", answerOf( items ) } };
		if ( !calls.empty() )
			mMessage["tool_calls"] = std::move( calls );
		mMessage["native"] = {
			{ "api", "interactions" }, { "model", mModel }, { "items", std::move( items ) } };
	}
};

std::unique_ptr<LLMApi> LLMApi::create( std::string_view url ) {
	url = url.substr( 0, url.find_first_of( "?#" ) );
	while ( !url.empty() && url.back() == '/' )
		url.remove_suffix( 1 );
	if ( url.ends_with( "/responses" ) )
		return std::make_unique<ResponsesApi>();
	if ( url.ends_with( "/messages" ) )
		return std::make_unique<MessagesApi>();
	if ( url.ends_with( "/interactions" ) )
		return std::make_unique<InteractionsApi>();
	return std::make_unique<ChatCompletionsApi>( url.ends_with( "/chat/completions" ) );
}

void LLMApi::authorize( Http::Request& request, const std::string& apiKey ) const {
	if ( !apiKey.empty() )
		request.setHeader( "Authorization", "Bearer " + apiKey );
}

void LLMApi::read( const json& event, const Output& output ) {
	if ( !event.is_object() || !mError.empty() )
		return;
	const auto error = event.find( "error" );
	if ( error != event.end() && !error->is_null() ) {
		mError = error->is_string() ? error->get<std::string>() : std::string{};
		if ( error->is_object() )
			mError = stringOf( *error, "message" );
		if ( mError.empty() )
			mError = dump( *error );
		return;
	}
	try {
		onEvent( event, output );
	} catch ( const json::exception& e ) {
		mError = std::string( "The provider sent an unexpected answer: " ) + e.what();
	}
}

void LLMApi::finish() {
	if ( !mError.empty() )
		return;
	try {
		onFinish();
		if ( mError.empty() )
			mMessage["role"] = "assistant";
	} catch ( const json::exception& e ) {
		mError = std::string( "The provider sent an unexpected answer: " ) + e.what();
	}
}

} // namespace ecode
