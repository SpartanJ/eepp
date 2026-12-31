#include "llmtoolprotocol.hpp"

#include <eepp/core/string.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>

using namespace EE;
using json = nlohmann::json;

namespace ecode {

static json tool( const char* name, const char* description, json properties, json required ) {
	return { { "type", "function" },
			 { "function",
			   { { "name", name },
				 { "description", description },
				 { "parameters",
				   { { "type", "object" },
					 { "properties", std::move( properties ) },
					 { "required", std::move( required ) } } } } } };
}

static json property( const char* type, const char* description ) {
	return { { "type", type }, { "description", description } };
}

const json& LLMToolProtocol::definitions() {
	static const json tools = json::array(
		{ tool( "read_file",
				"Read a text file of the project. Unsaved editor changes are included.",
				json::object(
					{ { "path", property( "string", "Path relative to the project root" ) },
					  { "offset", property( "integer", "First line to read, starting at 1" ) },
					  { "limit", property( "integer", "Maximum number of lines to read" ) } } ),
				json::array( { "path" } ) ),
		  tool(
			  "search",
			  "Search the contents of the project files. Returns path:line: text for each match.",
			  json::object(
				  { { "query", property( "string", "Text to find" ) },
					{ "regex",
					  property( "boolean", "Treat query as a PCRE regular expression, which "
										   "is case sensitive unless it starts with (?i)" ) },
					{ "case_sensitive",
					  property( "boolean", "For plain text. Defaults to false" ) },
					{ "glob", property( "string", "Only search in the paths that match this glob, "
												  "for example src/*.cpp" ) } } ),
			  json::array( { "query" } ) ),
		  tool( "list_files", "List the project files that are not ignored by git.",
				json::object(
					{ { "glob", property( "string", "Only list the paths that match this glob, for "
													"example src/*.cpp" ) } } ),
				json::array() ),
		  tool(
			  "edit_file",
			  "Replace a text that occurs exactly once in a file, and save the file. Copy "
			  "old_text exactly from read_file, with enough surrounding lines to be unique. To "
			  "create a file, use an empty old_text.",
			  json::object( { { "path", property( "string", "Path relative to the project root" ) },
							  { "old_text", property( "string", "Text to replace" ) },
							  { "new_text", property( "string", "Replacement text" ) } } ),
			  json::array( { "path", "old_text", "new_text" } ) ),
		  tool( "shell",
				"Run a shell command in the project root and return its exit code and output. It "
				"has no input and is stopped, with everything it started, when it times out.",
				json::object(
					{ { "command", property( "string", "Command line" ) },
					  { "timeout",
						property( "integer", "Seconds before it is stopped. Defaults to 120, up to "
											 "1800" ) } } ),
				json::array( { "command" } ) ) } );
	return tools;
}

static json& toolCallFor( json& calls, const json& delta ) {
	const auto id = delta.find( "id" );
	const bool hasId =
		id != delta.end() && id->is_string() && !id->get_ref<const std::string&>().empty();
	const auto index = delta.find( "index" );
	const bool hasIndex = index != delta.end() && index->is_number_integer();
	for ( auto it = calls.rbegin(); it != calls.rend(); ++it ) {
		const auto callId = it->find( "id" );
		// Some providers send every call with the same index, or with none: the id decides then.
		const bool otherId = hasId && callId != it->end() && *callId != *id;
		if ( otherId )
			continue;
		if ( hasIndex ? it->value( "index", -1 ) == index->get<int>()
					  : !hasId || ( callId != it->end() && *callId == *id ) )
			return *it;
	}
	calls.push_back( json::object() );
	return calls.back();
}

static void appendString( json& object, const std::string& key, const json& value ) {
	auto& current = object[key];
	if ( !current.is_string() )
		current = "";
	current.get_ref<std::string&>() += value.get_ref<const std::string&>();
}

static void mergeToolCall( json& call, const json& delta ) {
	for ( const auto& [key, value] : delta.items() ) {
		if ( value.is_null() )
			continue;
		if ( key == "function" && value.is_object() ) {
			auto& function = call["function"];
			for ( const auto& [name, field] : value.items() ) {
				if ( name == "arguments" && field.is_string() )
					appendString( function, name, field );
				else if ( name == "arguments" && field.is_object() )
					function[name] = field.dump( -1, ' ', false, json::error_handler_t::replace );
				else if ( !field.is_null() && field != "" )
					function[name] = field;
			}
		} else if ( value.is_object() && call.contains( key ) && call[key].is_object() ) {
			call[key].merge_patch( value );
		} else if ( value != "" ) {
			call[key] = value;
		}
	}
}

void LLMToolProtocol::mergeDelta( json& message, const json& delta ) {
	if ( !delta.is_object() )
		return;
	if ( !message.is_object() )
		message = json::object();
	for ( const auto& [key, value] : delta.items() ) {
		if ( value.is_null() || key == "role" )
			continue;
		if ( key == "tool_calls" ) {
			if ( !value.is_array() )
				continue;
			auto& calls = message[key];
			if ( !calls.is_array() )
				calls = json::array();
			for ( const auto& call : value )
				if ( call.is_object() )
					mergeToolCall( toolCallFor( calls, call ), call );
		} else if ( value.is_string() ) {
			appendString( message, key, value );
		} else if ( value.is_array() && message.contains( key ) && message[key].is_array() ) {
			for ( const auto& item : value )
				message[key].push_back( item );
		} else {
			message[key] = value;
		}
	}
}

std::vector<LLMToolCall> LLMToolProtocol::finalize( json& message ) {
	std::vector<LLMToolCall> result;
	if ( !message.is_object() )
		message = json::object();
	message["role"] = "assistant";
	if ( !message.contains( "content" ) )
		message["content"] = "";
	auto calls = message.find( "tool_calls" );
	if ( calls == message.end() )
		return result;
	if ( !calls->is_array() || calls->empty() ) {
		message.erase( calls );
		return result;
	}
	for ( auto& call : *calls ) {
		call.erase( "index" );
		call["type"] = "function";
		if ( !call.contains( "id" ) || !call["id"].is_string() )
			call["id"] = "call_" + std::to_string( result.size() );
		auto& function = call["function"];
		if ( !function.contains( "name" ) || !function["name"].is_string() )
			function["name"] = "unknown";
		if ( !function.contains( "arguments" ) || !function["arguments"].is_string() ||
			 function["arguments"] == "" )
			function["arguments"] = "{}";
		LLMToolCall parsed{ call["id"].get<std::string>(), function["name"].get<std::string>(),
							function["arguments"].get<std::string>() };
		// Servers that parse the arguments again (llama.cpp) would reject the whole request. The
		// call keeps the original text, and its result tells the model what was wrong.
		if ( !json::parse( parsed.arguments, nullptr, false ).is_object() )
			function["arguments"] = "{}";
		result.emplace_back( std::move( parsed ) );
	}
	return result;
}

Result<LLMToolProtocol::Match, std::string>
LLMToolProtocol::findUnique( std::string_view content, std::string_view oldText ) {
	if ( oldText.empty() ) {
		if ( content.empty() )
			return Ok( Match{} );
		return Err( std::string(
			"The file already exists and is not empty: old_text must contain the text to "
			"replace." ) );
	}
	const auto start = content.find( oldText );
	if ( start == std::string_view::npos ) {
		return Err( std::string(
			"old_text was not found. It must match the file exactly, including whitespace: read "
			"the file again and copy it." ) );
	}
	if ( content.find( oldText, start + 1 ) != std::string_view::npos ) {
		return Err( std::string(
			"old_text occurs more than once. Include more surrounding lines to make it unique." ) );
	}
	return Ok( Match{ start, start + oldText.size() } );
}

std::string_view LLMToolProtocol::withoutReasoning( std::string_view text ) {
	static constexpr std::string_view Open = "```reasoning\n";
	static constexpr std::string_view Close = "\n```\n";
	if ( !String::startsWith( text, Open ) )
		return text;
	const auto close = text.find( Close, Open.size() - 1 );
	if ( close == std::string_view::npos )
		return {};
	const auto content = text.find_first_not_of( '\n', close + Close.size() );
	return content == std::string_view::npos ? std::string_view{} : text.substr( content );
}

std::string LLMToolProtocol::codeBlock( std::string_view text, std::string_view language ) {
	std::size_t longest = 0;
	std::size_t current = 0;
	for ( const char c : text ) {
		current = c == '`' ? current + 1 : 0;
		longest = std::max( longest, current );
	}
	const std::string fence( std::max<std::size_t>( 3, longest + 1 ), '`' );
	std::string result( "\n" + fence );
	result += language;
	result += '\n';
	result += text;
	if ( text.empty() || text.back() != '\n' )
		result += '\n';
	result += fence + "\n";
	return result;
}

static void appendPrefixed( std::string& result, std::string_view text, char prefix,
							std::size_t maxLines ) {
	std::size_t lines = 0;
	while ( !text.empty() ) {
		if ( maxLines && lines++ == maxLines ) {
			result += prefix;
			result += " [...]\n";
			return;
		}
		const auto end = std::min( text.find( '\n' ), text.size() );
		result += prefix;
		result += text.substr( 0, end );
		result += '\n';
		text.remove_prefix( std::min( end + 1, text.size() ) );
	}
}

std::string LLMToolProtocol::editBlock( std::string_view oldText, std::string_view newText,
										std::size_t maxLines ) {
	std::string diff;
	appendPrefixed( diff, oldText, '-', maxLines );
	appendPrefixed( diff, newText, '+', maxLines );
	return codeBlock( diff, "diff" );
}

void LLMToolOutput::append( std::string_view text ) {
	const auto toHead = std::min( text.size(), mHeadSize - mHead.size() );
	mHead += text.substr( 0, toHead );
	text.remove_prefix( toHead );
	mTailTotal += text.size();
	if ( text.size() > mTailSize )
		text.remove_prefix( text.size() - mTailSize );
	mTail += text;
	// Trimmed at twice its size, so that small writes do not move the whole tail every time.
	if ( mTail.size() > mTailSize * 2 )
		mTail.erase( 0, mTail.size() - mTailSize );
}

std::string LLMToolOutput::toString() const {
	const auto tail =
		std::string_view{ mTail }.substr( mTail.size() - std::min( mTail.size(), mTailSize ) );
	const auto omitted = mTailTotal - tail.size();
	std::string result( mHead );
	if ( omitted )
		result += "\n[... " + std::to_string( omitted ) + " bytes omitted ...]\n";
	result += tail;
	return result;
}

} // namespace ecode
