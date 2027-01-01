#pragma once

#include "llmapi.hpp"

#include <functional>
#include <string>

#include <eepp/core/string.hpp>
#include <eepp/network/http.hpp>
#include <eepp/system/iostreamstring.hpp>

#include <nlohmann/json.hpp>

using namespace EE;
using namespace EE::Network;

namespace ecode {

// Sends a prompt and streams its answer, with the API that corresponds to the URL.
class LLMChatCompletionRequest {
  public:
	using StreamedResponseCb = std::function<void( const std::string& chunk, bool fromReasoning )>;

	using StreamedResponseDoneCb =
		std::function<void( const LLMChatCompletionRequest& request, Http::Response& )>;

	using StreamedResponseCancelCb = std::function<void( const LLMChatCompletionRequest& request )>;

	StreamedResponseCb streamedResponseCb;

	StreamedResponseDoneCb doneCb;

	StreamedResponseCancelCb cancelCb;

	LLMChatCompletionRequest( const std::string& uri, const std::string& auth,
							  const LLMPrompt& prompt );

	~LLMChatCompletionRequest();

	void request();

	void requestAsync();

	void cancel( bool resetCancelCallback = false );

	bool isCancelled() const;

	const std::string& getStream() const;

	const std::string& getResponse() const { return mResponse; }

	const std::string& getReasoningResponse() const { return mReasoningResponse; }

	// The assistant message, with every field that the provider needs to get back.
	const nlohmann::json& getMessage() const { return mApi->getMessage(); }

	// An error that arrived inside of a successful response.
	const std::string& getStreamError() const { return mApi->getError(); }

	std::size_t getInputTokens() const { return mApi->getInputTokens(); }

	// Whether the answer ended because there was no more space for it.
	bool isCut() const { return mApi->isCut(); }

	// Whether cancel() was called, even if the response completed first.
	bool isCancelRequested() const { return mCancel; }

  protected:
	URI mUrl;
	std::shared_ptr<Http> mHttp;
	std::unique_ptr<LLMApi> mApi;
	Http::Request mRequest;
	IOStreamString mStream;
	std::string mReasoningResponse;
	std::string mResponse;
	size_t mReadBytes{ 0 };
	bool mCancel{ false };
	bool mCancelled{ false };
	bool mHadProgress{ false };
	Uint64 mRequestId{ 0 };
	std::string mBuffer;

	void onCancel();

	void readStream();

	void readLine( std::string_view line );

	void onDone( Http::Response& response );
};

} // namespace ecode
