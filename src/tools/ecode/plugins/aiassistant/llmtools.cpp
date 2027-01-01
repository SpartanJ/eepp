#include "llmtools.hpp"
#include "../../projectdirectorytree.hpp"
#include "../../projectsearch.hpp"
#include "../plugincontextprovider.hpp"

#include <eepp/core/containers.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/process.hpp>
#include <eepp/system/regex.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <eepp/ui/tools/uicodeeditorsplitter.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <mutex>

using namespace EE;
using namespace EE::System;
using namespace EE::UI::Doc;
using json = nlohmann::json;

namespace ecode {

static constexpr Uint64 MAX_FILE_SIZE = 16 * 1024 * 1024;
static constexpr size_t MAX_READ_SIZE = 64 * 1024;
static constexpr Int64 MAX_READ_LINES = 2000;
static constexpr size_t MAX_LISTED_FILES = 500;
static constexpr size_t MAX_SEARCH_RESULTS = 200;
static constexpr size_t MAX_SEARCH_LINE = 300;
static constexpr size_t MAX_INSTRUCTIONS_SIZE = 32 * 1024;
static constexpr Int64 DEFAULT_SHELL_TIMEOUT = 120;
static constexpr Int64 MAX_SHELL_TIMEOUT = 1800;

// The contents that the model knows of each file, to detect the changes made behind its back.
class LLMTools::Revisions {
  public:
	void set( const std::string& path, std::string_view content ) {
		std::lock_guard<std::mutex> lock( mMutex );
		mHashes[path] = std::hash<std::string_view>()( content );
	}

	bool isStale( const std::string& path, std::string_view content ) const {
		std::lock_guard<std::mutex> lock( mMutex );
		const auto it = mHashes.find( path );
		return it != mHashes.end() && it->second != std::hash<std::string_view>()( content );
	}

  private:
	mutable std::mutex mMutex;
	UnorderedMap<std::string, size_t> mHashes;
};

static LLMToolResult error( std::string message ) {
	return Err( std::move( message ) );
}

static LLMTools::ResultTask ready( LLMToolResult result ) {
	return makeReadyTask<LLMToolResult>( std::move( result ) );
}

static std::string stringArg( const json& args, const char* name ) {
	const auto it = args.find( name );
	return it != args.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

static Int64 integerArg( const json& args, const char* name, Int64 defaultValue ) {
	const auto it = args.find( name );
	return it != args.end() && it->is_number() ? it->get<Int64>() : defaultValue;
}

static bool boolArg( const json& args, const char* name ) {
	const auto it = args.find( name );
	return it != args.end() && it->is_boolean() && it->get<bool>();
}

// The document ends its last line with a line break that is not part of the file.
static std::string documentText( TextDocument& doc ) {
	auto text = doc.toUtf8String();
	if ( !text.empty() && text.back() == '\n' )
		text.pop_back();
	return text;
}

static Result<std::string, std::string> loadText( TextDocument& doc, const std::string& path ) {
	if ( FileSystem::isDirectory( path ) )
		return Err( std::string( "This is a directory. Use list_files to see its files." ) );
	if ( !FileSystem::fileExists( path ) )
		return Err( std::string( "The file does not exist." ) );
	if ( FileSystem::fileSize( path ) > MAX_FILE_SIZE )
		return Err( std::string( "The file is too large." ) );
	if ( doc.loadFromFile( path ) != TextDocument::LoadStatus::Loaded )
		return Err( std::string( "The file could not be read." ) );
	auto text = documentText( doc );
	if ( doc.mightBeBinary() || text.find( '\0' ) != std::string::npos ||
		 ( text.empty() && FileSystem::fileSize( path ) > 0 ) )
		return Err( std::string( "This is a binary file." ) );
	return Ok( std::move( text ) );
}

static LLMToolResult selectLines( std::string_view text, Int64 offset, Int64 limit ) {
	if ( text.empty() )
		return Ok( std::string( "[The file is empty]" ) );
	const Int64 total = std::count( text.begin(), text.end(), '\n' ) + ( text.back() != '\n' );
	const Int64 first = std::max<Int64>( 1, offset );
	if ( first > total )
		return error( String::format( "The file only has %lld lines.", (long long)total ) );
	const Int64 maxLines = std::clamp<Int64>( limit, 1, MAX_READ_LINES );
	size_t start = 0;
	for ( Int64 line = 1; line < first; ++line )
		start = text.find( '\n', start ) + 1;
	size_t end = start;
	Int64 last = first - 1;
	while ( last < total && last - first + 1 < maxLines ) {
		const auto lineEnd = std::min( text.find( '\n', end ), text.size() - 1 ) + 1;
		if ( lineEnd - start > MAX_READ_SIZE && last >= first )
			break;
		end = lineEnd;
		++last;
	}
	std::string result( text.substr( start, std::min( end - start, MAX_READ_SIZE ) ) );
	if ( end - start > MAX_READ_SIZE )
		result += "\n[Line cut: it is too long]";
	if ( first > 1 || last < total ) {
		result += String::format( "\n[Lines %lld-%lld of %lld]", (long long)first, (long long)last,
								  (long long)total );
	}
	return Ok( std::move( result ) );
}

static TextPosition positionAt( std::string_view text, size_t offset ) {
	const auto before = text.substr( 0, offset );
	const auto lineBreak = before.rfind( '\n' );
	const auto column =
		lineBreak == std::string_view::npos ? before : before.substr( lineBreak + 1 );
	return { static_cast<Int64>( std::count( before.begin(), before.end(), '\n' ) ),
			 static_cast<Int64>( String::utf8Length( column ) ) };
}

static void applyEdit( TextDocument& doc, std::string_view text,
					   const LLMToolProtocol::Match& match, const std::string& newText ) {
	const TextRanges selections = doc.getSelections();
	const auto start = positionAt( text, match.start );
	doc.resetSelection();
	doc.setRunningTransaction( true );
	doc.remove( 0, { start, positionAt( text, match.end ) } );
	doc.insert( 0, start, String::fromUtf8( newText ) );
	doc.setSelection( selections );
	doc.setRunningTransaction( false );
}

static std::string relativeTo( const std::string& root, const std::string& path ) {
	return String::startsWith( path, root ) ? path.substr( root.size() ) : path;
}

static std::string projectRoot( PluginContextProvider* context ) {
	std::string root( context->getCurrentProject() );
	if ( !root.empty() )
		FileSystem::dirAddSlashAtEnd( root );
	return root;
}

static std::optional<json> parseArguments( const LLMToolCall& call ) {
	auto args = json::parse( call.arguments, nullptr, false );
	if ( !args.is_object() )
		return {};
	return args;
}

LLMTools::LLMTools( PluginContextProvider* context, std::shared_ptr<ThreadPool> pool ) :
	mContext( context ), mPool( std::move( pool ) ), mRevisions( std::make_shared<Revisions>() ) {}

LLMTools::~LLMTools() = default;

LLMTools::Permission LLMTools::permissionFor( const LLMToolCall& call ) {
	if ( call.name == "edit_file" )
		return Permission::Edit;
	if ( call.name == "shell" )
		return Permission::Shell;
	return Permission::None;
}

LLMTools::ResultTask LLMTools::check( const LLMToolCall& call ) {
	const auto args = parseArguments( call );
	if ( !args )
		return ready( error( "The arguments are not a valid JSON object." ) );
	if ( call.name == "edit_file" )
		return editFile( *args, true );
	if ( call.name == "shell" && stringArg( *args, "command" ).empty() )
		return ready( error( "command is missing." ) );
	return ready( Ok( std::string{} ) );
}

LLMTools::ResultTask LLMTools::execute( const LLMToolCall& call, CancellationToken token ) {
	const auto args = parseArguments( call );
	if ( !args )
		return ready( error( "The arguments are not a valid JSON object." ) );
	if ( token.isCancellationRequested() )
		return ready( error( "Cancelled by the user." ) );
	if ( projectRoot( mContext ).empty() )
		return ready( error( "No project folder is open in the editor." ) );
	if ( call.name == "read_file" )
		return readFile( *args );
	if ( call.name == "search" )
		return search( *args, std::move( token ) );
	if ( call.name == "list_files" )
		return listFiles( *args );
	if ( call.name == "edit_file" )
		return editFile( *args, false );
	if ( call.name == "shell" )
		return shell( *args, std::move( token ) );
	return ready( error( "There is no tool named " + call.name + "." ) );
}

std::string LLMTools::commandOf( const LLMToolCall& call ) {
	const auto args = parseArguments( call );
	return args ? stringArg( *args, "command" ) : std::string{};
}

LLMShellPolicy::Review LLMTools::reviewCommand( const LLMToolCall& call,
												const UnorderedSet<std::string>& prefixes ) const {
#if EE_PLATFORM == EE_PLATFORM_WIN
	// The policy only knows the syntax of POSIX shells.
	(void)call;
	(void)prefixes;
	return {};
#else
	return LLMShellPolicy::review( commandOf( call ), projectRoot( mContext ), prefixes );
#endif
}

bool LLMTools::editsRepositoryData( const LLMToolCall& call ) const {
	const auto args = parseArguments( call );
	if ( !args )
		return false;
	const auto file = resolveFile( stringArg( *args, "path" ) );
	if ( !file )
		return false;
	auto path = String::toLower( file->path );
	String::replaceAll( path, "\\", "/" );
	return String::contains( path, "/.git/" ) || String::endsWith( path, "/.git" );
}

bool LLMTools::savesUserChanges( const LLMToolCall& call ) const {
	const auto args = parseArguments( call );
	if ( !args )
		return false;
	const auto file = resolveFile( stringArg( *args, "path" ) );
	return file && file->openDocument && file->openDocument->isDirty();
}

std::string LLMTools::systemPrompt() const {
	const auto root = projectRoot( mContext );
	std::string prompt =
		"You are a coding assistant inside the ecode editor, working on the project at " + root +
		" (" + Sys::getOSName() +
		"). Use the tools to look at the project, change it and check your work instead of "
		"guessing.\n"
		"- Paths are relative to the project root.\n"
		"- Read the relevant part of a file before you edit it, and keep the edits focused on "
		"what was asked.\n"
		"- Commands made of simple read-only programs (grep, sed -n, head, ls, git diff and "
		"similar, also in pipes) run right away inside the project. Variables, command "
		"substitution, loops and redirections to files need the approval of the user.\n"
		"- The user approves edits and other commands. If one is denied, do not try it again or "
		"work "
		"around it: ask the user.\n"
		"- When you finish, briefly say what you changed and what you verified.";
	std::string instructions;
	if ( FileSystem::fileExists( root + "AGENTS.md" ) &&
		 FileSystem::fileSize( root + "AGENTS.md" ) <= MAX_INSTRUCTIONS_SIZE &&
		 FileSystem::fileGet( root + "AGENTS.md", instructions ) && !instructions.empty() )
		prompt += "\n\nInstructions of the project (AGENTS.md):\n\n" + instructions;
	return prompt;
}

Result<LLMTools::File, std::string> LLMTools::resolveFile( const std::string& path ) const {
	namespace fs = std::filesystem;
	const auto root = projectRoot( mContext );
	if ( root.empty() )
		return Err( std::string( "No project folder is open in the editor." ) );
	if ( path.empty() || path.find( '\0' ) != std::string::npos )
		return Err( std::string( "path is missing." ) );
	const std::string absolute = FileSystem::isRelativePath( path ) ? root + path : path;
	// Resolves symbolic links and "..", also when the end of the path does not exist yet.
	std::error_code rootError;
	std::error_code pathError;
	const auto toPath = []( const std::string& text ) {
		return fs::path( std::u8string( text.begin(), text.end() ) );
	};
	const auto realRoot = fs::weakly_canonical( toPath( root ), rootError );
	const auto realPath = fs::weakly_canonical( toPath( absolute ), pathError );
	if ( rootError || pathError )
		return Err( std::string( "The path is not valid." ) );
	const auto relative = realPath.lexically_relative( realRoot );
	if ( relative.empty() || *relative.begin() == ".." )
		return Err( std::string( "The path is outside of the project." ) );
	const auto real = realPath.u8string();
	File file{ std::string( real.begin(), real.end() ), nullptr };
	auto* splitter = mContext->getSplitter();
	file.openDocument = splitter->findDocFromPath( absolute );
	if ( !file.openDocument )
		file.openDocument = splitter->findDocFromPath( file.path );
	return Ok( std::move( file ) );
}

LLMTools::ResultTask LLMTools::readFile( const json& args ) {
	auto file = resolveFile( stringArg( args, "path" ) );
	if ( !file )
		return ready( error( std::move( file.error() ) ) );
	const auto offset = integerArg( args, "offset", 1 );
	const auto limit = integerArg( args, "limit", MAX_READ_LINES );
	if ( file->openDocument ) {
		if ( file->openDocument->isLoading() )
			return ready( error( "The editor is still loading the file. Try again." ) );
		const auto text = documentText( *file->openDocument );
		mRevisions->set( file->path, text );
		return ready( selectLines( text, offset, limit ) );
	}
	return mPool->submit(
		[path = std::move( file->path ), revisions = mRevisions, offset, limit]() -> LLMToolResult {
			TextDocument doc( false );
			const auto text = loadText( doc, path );
			if ( !text )
				return error( text.error() );
			revisions->set( path, text.value() );
			return selectLines( text.value(), offset, limit );
		} );
}

LLMTools::ResultTask LLMTools::search( const json& args, CancellationToken token ) {
	const auto query = stringArg( args, "query" );
	if ( query.empty() )
		return ready( error( "query is missing." ) );
	const bool regex = boolArg( args, "regex" );
	if ( regex && !RegEx( query, RegEx::Options::Utf ).isValid() )
		return ready( error( "query is not a valid regular expression." ) );
	auto tree = mContext->getDirTree();
	if ( !tree || !tree->isReady() )
		return ready( error( "The project is still being indexed. Try again in a moment." ) );
	std::vector<GlobMatch> filters;
	if ( auto glob = stringArg( args, "glob" ); !glob.empty() )
		filters.emplace_back( std::move( glob ), false );
	std::vector<std::shared_ptr<TextDocument>> openDocs;
	mContext->getSplitter()->forEachDocSharedPtr(
		[&openDocs]( auto doc ) { openDocs.emplace_back( std::move( doc ) ); } );

	TaskResolver<LLMToolResult> resolve;
	auto task = ResultTask::create( resolve );
	const auto root = projectRoot( mContext );
	ProjectSearch::find(
		tree->getFiles(), query, mPool,
		[resolve, root, token]( const ProjectSearch::ConsolidatedResult& found ) {
			if ( token.isCancellationRequested() ) {
				resolve( error( "Cancelled by the user." ) );
				return;
			}
			// Files are searched in parallel and arrive in any order.
			std::vector<const ProjectSearch::ResultData*> files;
			files.reserve( found.second.size() );
			for ( const auto& file : found.second )
				files.push_back( &file );
			std::sort( files.begin(), files.end(),
					   []( const auto* a, const auto* b ) { return a->file < b->file; } );
			std::string result;
			size_t count = 0;
			for ( const auto* file : files ) {
				const auto path = relativeTo( root, file->file );
				Int64 lastLine = -1;
				for ( const auto& match : file->results ) {
					const auto line = match.position.start().line();
					if ( line == lastLine || match.line.find( U'\0' ) != String::InvalidPos )
						continue;
					lastLine = line;
					if ( count++ >= MAX_SEARCH_RESULTS )
						continue;
					result += path + ":" + String::toString( line + 1 ) + ": " +
							  match.line.substr( 0, MAX_SEARCH_LINE ).toUtf8();
					if ( result.back() != '\n' )
						result += '\n';
				}
			}
			if ( count == 0 )
				result = "No matches.";
			else if ( count > MAX_SEARCH_RESULTS )
				result += String::format( "[Showing %zu of %zu matches. Narrow the search.]",
										  MAX_SEARCH_RESULTS, count );
			resolve( LLMToolResult( Ok( std::move( result ) ) ) );
		},
		// ProjectSearch lowers the case of the whole expression otherwise, which changes \S to \s.
		regex || boolArg( args, "case_sensitive" ), false,
		regex ? TextDocument::FindReplaceType::RegEx : TextDocument::FindReplaceType::Normal,
		filters, root, std::move( openDocs ) );
	return task;
}

LLMTools::ResultTask LLMTools::listFiles( const json& args ) {
	auto tree = mContext->getDirTree();
	if ( !tree || !tree->isReady() )
		return ready( error( "The project is still being indexed. Try again in a moment." ) );
	return mPool->submit( [files = tree->getFiles(), root = projectRoot( mContext ),
						   glob = stringArg( args, "glob" )]() -> LLMToolResult {
		std::vector<std::string> paths;
		for ( const auto& file : files ) {
			auto path = relativeTo( root, file );
			if ( glob.empty() || String::globMatch( path, glob ) )
				paths.emplace_back( std::move( path ) );
		}
		if ( paths.empty() )
			return Ok( std::string( "No files." ) );
		std::sort( paths.begin(), paths.end() );
		std::string result;
		for ( size_t i = 0; i < std::min( paths.size(), MAX_LISTED_FILES ); ++i )
			result += paths[i] + "\n";
		if ( paths.size() > MAX_LISTED_FILES ) {
			result += String::format( "[Showing %zu of %zu files. Use a more specific glob.]",
									  MAX_LISTED_FILES, paths.size() );
		}
		return Ok( std::move( result ) );
	} );
}

LLMTools::ResultTask LLMTools::editFile( const json& args, bool onlyCheck ) {
	if ( !args.contains( "old_text" ) || !args.contains( "new_text" ) )
		return ready( error( "old_text and new_text are required." ) );
	auto file = resolveFile( stringArg( args, "path" ) );
	if ( !file )
		return ready( error( std::move( file.error() ) ) );
	auto oldText = stringArg( args, "old_text" );
	auto newText = stringArg( args, "new_text" );
	// Documents use \n in memory and restore the line endings of the file when they are saved.
	String::replaceAll( oldText, "\r\n", "\n" );
	String::replaceAll( newText, "\r\n", "\n" );

	auto edit = [path = file->path, revisions = mRevisions, oldText = std::move( oldText ),
				 newText = std::move( newText ),
				 onlyCheck]( TextDocument& doc, const std::string& text ) -> LLMToolResult {
		if ( revisions->isStale( path, text ) )
			return error( "The file changed since you read it. Read it again before editing it." );
		auto match = LLMToolProtocol::findUnique( text, oldText );
		if ( !match )
			return error( std::move( match.error() ) );
		if ( onlyCheck )
			return Ok( std::string{} );
		applyEdit( doc, text, match.value(), newText );
		if ( !doc.save( path ) )
			return error( "The file could not be saved." );
		revisions->set( path, documentText( doc ) );
		return Ok( std::string( "The file was edited and saved." ) );
	};

	if ( file->openDocument ) {
		auto& doc = *file->openDocument;
		if ( doc.isLoading() )
			return ready( error( "The editor is still loading the file. Try again." ) );
		return ready( edit( doc, documentText( doc ) ) );
	}

	return mPool->submit(
		[path = std::move( file->path ), edit = std::move( edit ), onlyCheck]() -> LLMToolResult {
			TextDocument doc( false );
			if ( FileSystem::fileExists( path ) || FileSystem::isDirectory( path ) ) {
				const auto text = loadText( doc, path );
				return text ? edit( doc, text.value() ) : error( text.error() );
			}
			if ( !onlyCheck )
				FileSystem::makeDir( FileSystem::fileRemoveFileName( path ), true );
			return edit( doc, {} );
		} );
}

LLMTools::ResultTask LLMTools::shell( const json& args, CancellationToken token ) {
	const auto timeout = Seconds( static_cast<double>( std::clamp<Int64>(
		integerArg( args, "timeout", DEFAULT_SHELL_TIMEOUT ), 1, MAX_SHELL_TIMEOUT ) ) );
	return mPool->submit( [command = stringArg( args, "command" ), root = projectRoot( mContext ),
						   token = std::move( token ), timeout]() -> LLMToolResult {
		// Outlives the process, whose readers write to them.
		std::mutex mutex;
		LLMToolOutput output;
		Process process;
#if EE_PLATFORM == EE_PLATFORM_WIN
		const std::string executable( "cmd.exe" );
		const std::vector<std::string> arguments{ "/D", "/C", command };
#else
		const std::string executable( "/bin/sh" );
		const std::vector<std::string> arguments{ "-c", "exec </dev/null\n" + command };
#endif
		// Nothing can answer a prompt or scroll a pager.
		if ( !process.create( executable, arguments,
							  Process::getDefaultOptions() | Process::EnableAsync |
								  Process::CombinedStdoutStderr | Process::KillTree,
							  { { "TERM", "dumb" },
								{ "NO_COLOR", "1" },
								{ "PAGER", "cat" },
								{ "GIT_PAGER", "cat" },
								{ "GIT_TERMINAL_PROMPT", "0" },
								// Would let cd enter other directories.
								{ "CDPATH", "" } },
							  root ) )
			return error( "The command could not be started." );
		process.startAsyncRead( [&mutex, &output]( const char* bytes, size_t size ) {
			std::lock_guard<std::mutex> lock( mutex );
			output.append( { bytes, size } );
		} );
		Clock clock;
		std::string status;
		while ( process.isAlive() ) {
			if ( token.isCancellationRequested() )
				status = "Cancelled by the user.";
			else if ( clock.getElapsedTime() >= timeout )
				status = String::format( "Stopped after %.0f seconds.", timeout.asSeconds() );
			if ( !status.empty() ) {
				process.kill();
				break;
			}
			Sys::sleep( Milliseconds( 10 ) );
		}
		const bool finished = status.empty();
		if ( finished ) {
			int exitCode = 1;
			process.join( &exitCode );
			// Waits for the output that was not read yet.
			process.destroy();
			status = String::format( "Exit code: %d", exitCode );
		}
		std::string text;
		{
			std::lock_guard<std::mutex> lock( mutex );
			text = output.toString();
		}
		String::stripAnsiCodes( text );
		status += "\n" + text;
		return finished ? LLMToolResult( Ok( std::move( status ) ) ) : error( std::move( status ) );
	} );
}

} // namespace ecode
