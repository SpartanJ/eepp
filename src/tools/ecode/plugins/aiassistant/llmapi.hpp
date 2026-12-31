#pragma once

#include "protocol.hpp"

#include <eepp/network/http.hpp>

#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace ecode {

// What to ask a model, in terms that do not depend on the API of its provider.
struct LLMPrompt {
	LLMModel model;
	// Identifies the conversation, for the providers that use it to find what they cached. It is
	// empty in requests that will not continue: writing them in a cache can cost more.
	std::string conversation;
	// Instructions of the application. The user can have written other system messages.
	std::string system;
	// Messages in the format of Chat Completions, which is the one that chats are stored in. The
	// answers can also have a "native" field, only meaningful for the API that wrote it.
	nlohmann::json messages = nlohmann::json::array();
	bool tools{ false };
	bool reasoning{ false };
	// Ask for a readable version of the reasoning, if the API does not send it by default.
	bool showReasoning{ false };
	std::string reasoningEffort;
	std::uint32_t reasoningBudget{ 0 };
};

// The API of a provider: how to write a request, and how to read the stream that answers it. Each
// instance is used for only one request.
class LLMApi {
  public:
	using Output = std::function<void( const std::string& text, bool fromReasoning )>;

	// The last part of the URL tells which API it is.
	static std::unique_ptr<LLMApi> create( std::string_view url );

	virtual ~LLMApi() = default;

	virtual bool supportsTools() const { return true; }

	virtual void authorize( EE::Network::Http::Request& request, const std::string& apiKey ) const;

	// Body of the request.
	virtual nlohmann::json write( const LLMPrompt& prompt ) = 0;

	// Reads one of the JSON objects of the stream.
	void read( const nlohmann::json& event, const Output& output );

	// Completes the message at the end of the stream.
	void finish();

	// The answer, in the format of the messages of LLMPrompt.
	const nlohmann::json& getMessage() const { return mMessage; }

	// An error that arrived inside of a successful response.
	const std::string& getError() const { return mError; }

  protected:
	nlohmann::json mMessage;
	std::string mError;

	virtual void onEvent( const nlohmann::json& event, const Output& output ) = 0;

	virtual void onFinish() {}
};

} // namespace ecode
