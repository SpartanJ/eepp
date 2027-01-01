#pragma once

#include "protocol.hpp"

#include <eepp/thirdparty/nlohmann/json_fwd.hpp>

#include <limits>
#include <string>

namespace ecode {

struct LLMPrompt;

// Replaces the oldest messages of a conversation with a summary written by the model, so that the
// conversation keeps fitting in its context.
struct LLMCompaction {
	std::string summary;
	// What the user asked for, word for word, when the message that says it was summarized but the
	// model is still working on it.
	std::string request;
	// The model had no space to finish the summary.
	bool incomplete{ false };

	// A message for LLMPrompt. It has to be completed with mergeSummary() before it is sent.
	nlohmann::json toMessage() const;

	// Writes the text of the summary. It joins the next message if it is also from the user: many
	// chat templates need alternating roles.
	static void mergeSummary( nlohmann::json& messages );

	// Bytes of everything that is sent. Only useful to estimate tokens.
	static std::size_t sizeOf( const LLMPrompt& prompt );

	// Tokens that a conversation can use before it has to be compacted. 0 if it is not known.
	static std::size_t threshold( const LLMModel& model );

	// Lowers the longest answer that is asked for, so that it fits in the context with the
	// messages: some providers reject the request otherwise. Tokens are the ones of the messages.
	static void limitAnswer( LLMPrompt& prompt, std::size_t tokens );

	// First message to keep, or 0 if there is nothing to summarize. The last messages are kept
	// while they fit in keepBytes, and an unanswered message of the user is always kept. A tool
	// call is never separated from its result.
	static std::size_t findSplit( const nlohmann::json& messages, std::size_t keepBytes );

	// The last message of the user, if it is going to be summarized.
	static std::string findRequest( const nlohmann::json& messages, std::size_t split );

	// Changes the prompt to ask for a summary of its messages before split. It starts as the
	// request that the provider has cached, unless it needs to be shortened to fit in maxBytes.
	static void askForSummary( LLMPrompt& prompt, std::size_t split,
							   std::size_t maxBytes = std::numeric_limits<std::size_t>::max() );
};

} // namespace ecode
