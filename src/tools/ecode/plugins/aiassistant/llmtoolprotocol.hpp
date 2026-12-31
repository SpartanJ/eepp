#pragma once

#include "protocol.hpp"

#include <eepp/core/result.hpp>
#include <eepp/thirdparty/nlohmann/json_fwd.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace ecode {

// What a tool answers to the model: its output, or an explanation the model can act on.
using LLMToolResult = EE::Result<std::string, std::string>;

// Chat Completions tool calling and the text handling around it. It touches no UI or file state.
class LLMToolProtocol {
  public:
	struct Match {
		std::size_t start{ 0 };
		std::size_t end{ 0 };
	};

	// Tool definitions, as sent in "tools".
	static const nlohmann::json& definitions();

	// Accumulates a streamed delta into message. Fields we do not know are kept as well: providers
	// such as DeepSeek and Gemini reject the next request when theirs are missing.
	static void mergeDelta( nlohmann::json& message, const nlohmann::json& delta );

	// Completes an accumulated message, so that it can be sent back, and returns its tool calls.
	static std::vector<LLMToolCall> finalize( nlohmann::json& message );

	// Finds the only occurrence of oldText. An empty oldText only matches an empty content.
	static EE::Result<Match, std::string> findUnique( std::string_view content,
													  std::string_view oldText );

	// Removes the reasoning block that the chat shows before an answer.
	static std::string_view withoutReasoning( std::string_view text );

	// Markdown code block whose fence cannot be closed by the text itself.
	static std::string codeBlock( std::string_view text, std::string_view language = {} );

	// Diff-like view of an edit, limited to maxLines per side (0 shows everything).
	static std::string editBlock( std::string_view oldText, std::string_view newText,
								  std::size_t maxLines = 0 );
};

// Keeps the beginning and the end of an output of any length in bounded memory.
class LLMToolOutput {
  public:
	explicit LLMToolOutput( std::size_t headSize = 16 * 1024, std::size_t tailSize = 16 * 1024 ) :
		mHeadSize( headSize ), mTailSize( tailSize ) {}

	void append( std::string_view text );

	std::string toString() const;

  protected:
	std::string mHead;
	std::string mTail;
	std::size_t mHeadSize;
	std::size_t mTailSize;
	std::size_t mTailTotal{ 0 };
};

} // namespace ecode
