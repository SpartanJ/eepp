#include "llmcompaction.hpp"
#include "llmapi.hpp"
#include "llmtoolprotocol.hpp"

#include <algorithm>

using json = nlohmann::json;

namespace ecode {

static constexpr auto SUMMARY_PROMPT =
	"This conversation is about to get too long. Write a summary that will replace all the "
	"messages above, for a model that will continue the work and will not see them. Include:\n"
	"- Every rule, preference and correction of the user that still applies, word for word. This "
	"includes how to answer, such as the language, the length or the style: those rules are for "
	"the answers to the user, do not apply them to this summary, which needs all the details.\n"
	"- What the user wants.\n"
	"- The decisions that were taken, and why.\n"
	"- The files that were read, created or changed, with their paths, and what matters of each.\n"
	"- The commands that matter and their results, including what failed and what was denied.\n"
	"- What is finished, what is in progress, and the next step.\n"
	"Keep exact names, paths, numbers and error messages. Do not invent anything, and say what is "
	"not verified. If the messages above start with a summary, keep what is still useful of it.\n"
	"Do not continue the work and do not call any tool. Answer only with the summary.";

static std::string roleOf( const json& message ) {
	return message.value( "role", "" );
}

static std::string contentOf( const json& message ) {
	const auto content = message.find( "content" );
	return content != message.end() && content->is_string() ? content->get<std::string>()
															: std::string{};
}

static bool isSummary( const json& message ) {
	return message.contains( "summary" );
}

static std::size_t sizeOfMessage( const json& message ) {
	std::size_t size = 0;
	for ( const char* key : { "content", "summary", "request" } ) {
		const auto text = message.find( key );
		if ( text != message.end() && text->is_string() )
			size += text->get_ref<const std::string&>().size();
	}
	const auto calls = message.find( "tool_calls" );
	if ( calls != message.end() )
		size += calls->dump( -1, ' ', false, json::error_handler_t::replace ).size();
	return size;
}

static std::size_t sizeOfMessages( const json& messages, std::size_t end ) {
	std::size_t size = 0;
	for ( std::size_t i = 0; i < end; ++i )
		size += sizeOfMessage( messages[i] );
	return size;
}

static std::size_t sizeOfInstructions( const LLMPrompt& prompt ) {
	return prompt.system.size() +
		   ( prompt.tools ? LLMToolProtocol::definitions().dump().size() : 0 );
}

json LLMCompaction::toMessage() const {
	return {
		{ "role", "user" }, { "content", "" }, { "summary", summary }, { "request", request } };
}

void LLMCompaction::mergeSummary( json& messages ) {
	for ( std::size_t i = 0; i < messages.size(); ++i ) {
		if ( !isSummary( messages[i] ) )
			continue;
		std::string text =
			"The first part of this conversation was replaced by this summary:\n\n<summary>\n" +
			messages[i].value( "summary", "" ) +
			"\n</summary>\n\nThe rules of the user in it still apply. Read a file again before "
			"saying anything about its contents that the summary does not say.";
		const auto request = messages[i].value( "request", "" );
		const bool hasNewMessage = i + 1 < messages.size() && roleOf( messages[i + 1] ) == "user";
		if ( !request.empty() ) {
			text += "\n\nThe last message of the user in that part was:\n\n<message>\n" + request +
					"\n</message>";
			// Otherwise the user stopped that work to say something else.
			if ( !hasNewMessage )
				text += "\n\nContinue the work from the point where the summary ends.";
		}
		if ( hasNewMessage ) {
			text += "\n\n" + contentOf( messages[i + 1] );
			messages.erase( i + 1 );
		}
		messages[i] = { { "role", "user" }, { "content", std::move( text ) } };
	}
}

std::size_t LLMCompaction::sizeOf( const LLMPrompt& prompt ) {
	return sizeOfInstructions( prompt ) + sizeOfMessages( prompt.messages, prompt.messages.size() );
}

std::size_t LLMCompaction::threshold( const LLMModel& model ) {
	// Many models can write much more than what an answer uses.
	static constexpr std::size_t MaxAnswer = 20000;
	if ( !model.maxTokens )
		return 0;
	const auto limit = *model.maxTokens;
	return limit - std::clamp( std::min( model.maxOutputTokens.value_or( 0 ), MaxAnswer ),
							   limit * 15 / 100, limit / 4 );
}

void LLMCompaction::limitAnswer( LLMPrompt& prompt, std::size_t tokens ) {
	static constexpr std::size_t MinAnswer = 2048;
	auto& model = prompt.model;
	if ( !model.maxTokens || !model.maxOutputTokens )
		return;
	// The tokens are an estimation.
	const auto used = tokens + *model.maxTokens / 20;
	const auto available =
		std::max( *model.maxTokens - std::min( used, *model.maxTokens ), MinAnswer );
	if ( *model.maxOutputTokens <= available )
		return;
	model.maxOutputTokens = available;
	// The reasoning is part of the answer.
	prompt.reasoningBudget = static_cast<std::uint32_t>(
		std::min<std::size_t>( prompt.reasoningBudget, available / 2 ) );
}

std::size_t LLMCompaction::findSplit( const json& messages, std::size_t keepBytes ) {
	std::size_t split = messages.size();
	std::size_t kept = 0;
	if ( split > 0 && roleOf( messages[split - 1] ) == "user" && !isSummary( messages[split - 1] ) )
		kept = sizeOfMessage( messages[--split] );
	while ( split > 0 ) {
		auto first = split - 1;
		auto size = sizeOfMessage( messages[first] );
		while ( first > 0 && roleOf( messages[first] ) == "tool" )
			size += sizeOfMessage( messages[--first] );
		if ( isSummary( messages[first] ) || kept + size > keepBytes )
			break;
		kept += size;
		split = first;
	}
	// The instructions of the user are always sent, and an older summary alone is short enough.
	const bool hasNewMessages =
		std::any_of( messages.begin(), messages.begin() + split, []( const json& message ) {
			return roleOf( message ) != "system" && !isSummary( message );
		} );
	return hasNewMessages ? split : 0;
}

std::string LLMCompaction::findRequest( const json& messages, std::size_t split ) {
	for ( auto i = messages.size(); i-- > 0; ) {
		if ( roleOf( messages[i] ) != "user" )
			continue;
		if ( isSummary( messages[i] ) )
			return messages[i].value( "request", "" );
		if ( i >= split )
			return {};
		// It can have the contents of attached files.
		LLMToolOutput text( 4 * 1024, 4 * 1024 );
		text.append( contentOf( messages[i] ) );
		return text.toString();
	}
	return {};
}

static void shorten( json& messages, std::size_t maxBytes ) {
	static constexpr std::size_t ShortSize = 1024;
	auto size = sizeOfMessages( messages, messages.size() );
	// The results of the tools are the longest messages, and the model can get them again.
	for ( const bool onlyTools : { true, false } ) {
		for ( auto& message : messages ) {
			if ( size <= maxBytes )
				return;
			const auto content = contentOf( message );
			if ( ( onlyTools && roleOf( message ) != "tool" ) || content.size() <= ShortSize * 2 )
				continue;
			LLMToolOutput text( ShortSize / 2, ShortSize / 2 );
			text.append( content );
			auto shortened = text.toString();
			size = size - content.size() + shortened.size();
			message["content"] = std::move( shortened );
		}
	}
}

void LLMCompaction::askForSummary( LLMPrompt& prompt, std::size_t split, std::size_t maxBytes ) {
	auto& messages = prompt.messages;
	messages.erase( messages.begin() + split, messages.end() );
	const auto instructions = sizeOfInstructions( prompt );
	shorten( messages, maxBytes > instructions ? maxBytes - instructions : 0 );
	mergeSummary( messages );
	if ( !messages.empty() && roleOf( messages.back() ) == "user" ) {
		messages.back()["content"] = contentOf( messages.back() ) + "\n\n" + SUMMARY_PROMPT;
	} else {
		messages.push_back( { { "role", "user" }, { "content", SUMMARY_PROMPT } } );
	}
	prompt.callTools = false;
}

} // namespace ecode
