#include "llmshellpolicy.hpp"

#include <eepp/core/string.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <initializer_list>

using namespace EE;

namespace fs = std::filesystem;

namespace ecode {

static bool isOneOf( std::string_view text, std::initializer_list<std::string_view> list ) {
	return std::find( list.begin(), list.end(), text ) != list.end();
}

static bool startsWithAny( std::string_view text, std::initializer_list<std::string_view> list ) {
	return std::any_of( list.begin(), list.end(), [text]( std::string_view prefix ) {
		return String::startsWith( text, prefix );
	} );
}

static bool isOption( std::string_view word ) {
	return word.size() > 1 && word[0] == '-';
}

// Whether a group of short options, such as -rn, contains one of the letters. Values joined to
// their option are searched too, which can only cause an unneeded approval.
static bool hasShortOption( std::string_view word, std::string_view letters ) {
	return isOption( word ) && word[1] != '-' &&
		   word.find_first_of( letters ) != std::string_view::npos;
}

// NAME=value before a command.
static bool isAssignment( std::string_view word ) {
	const auto equal = word.find( '=' );
	return equal != std::string_view::npos && equal > 0 &&
		   std::all_of( word.begin(), word.begin() + equal, []( unsigned char c ) {
			   return std::isalnum( c ) || c == '_' || c == '+';
		   } );
}

class ShellParser {
  public:
	explicit ShellParser( std::string_view text ) : mText( text ) {}

	std::optional<std::vector<LLMShellPolicy::Command>> parse() {
		while ( mPos < mText.size() ) {
			if ( !step() )
				return {};
		}
		if ( !endCommand() || mCommands.empty() )
			return {};
		return std::move( mCommands );
	}

  private:
	std::string_view mText;
	size_t mPos{ 0 };
	std::vector<LLMShellPolicy::Command> mCommands;
	LLMShellPolicy::Command mCommand;
	LLMShellPolicy::Word mWord;
	bool mInWord{ false };
	bool mQuoted{ false };

	char peek( size_t offset = 0 ) const {
		return mPos + offset < mText.size() ? mText[mPos + offset] : '\0';
	}

	void put( char c ) {
		mWord.text += c;
		mInWord = true;
	}

	void endWord() {
		if ( mInWord )
			mCommand.emplace_back( std::move( mWord ) );
		mWord = {};
		mInWord = false;
		mQuoted = false;
	}

	bool endCommand() {
		endWord();
		if ( mCommand.empty() )
			return true;
		// "time" and "timeout 60" run the command that follows.
		if ( mCommand[0].text == "time" && mCommand.size() > 1 && !isOption( mCommand[1].text ) ) {
			mCommand.erase( mCommand.begin() );
		} else if ( mCommand[0].text == "timeout" && mCommand.size() > 2 &&
					std::isdigit( static_cast<unsigned char>( mCommand[1].text[0] ) ) ) {
			mCommand.erase( mCommand.begin(), mCommand.begin() + 2 );
		}
		if ( mCommand[0].text.empty() || mCommand[0].glob ||
			 isOneOf( mCommand[0].text,
					  { "!",   "[[",	 "if",		 "then",	"elif",		"else",	   "fi",
						"for", "while",	 "until",	 "do",		"done",		"case",	   "esac",
						"in",  "select", "function", "coproc",	"alias",	"unalias", "export",
						"set", "unset",	 "trap",	 "declare", "readonly", "local",   "shopt" } ) )
			return false;
		mCommands.emplace_back( std::move( mCommand ) );
		mCommand = {};
		return true;
	}

	// Only discarding and joining outputs is accepted, since other targets are files.
	bool redirect() {
		if ( mInWord ) {
			const bool descriptor =
				!mQuoted && std::all_of( mWord.text.begin(), mWord.text.end(),
										 []( unsigned char c ) { return std::isdigit( c ); } );
			// Shells disagree about descriptors with more than one digit.
			if ( descriptor && mWord.text.size() > 1 )
				return false;
			if ( descriptor ) {
				mWord = {};
				mInWord = false;
			} else {
				endWord();
			}
		}
		const char kind = mText[mPos++];
		if ( kind == '>' && peek() == '&' ) {
			++mPos;
			if ( !isOneOf( mText.substr( mPos, 1 ), { "1", "2", "-" } ) )
				return false;
			++mPos;
			return atWordEnd();
		}
		if ( kind == '>' && peek() == '>' )
			++mPos;
		while ( peek() == ' ' || peek() == '\t' )
			++mPos;
		static constexpr std::string_view Null = "/dev/null";
		if ( mText.substr( mPos, Null.size() ) != Null )
			return false;
		mPos += Null.size();
		return atWordEnd();
	}

	bool atWordEnd() const {
		return mPos >= mText.size() ||
			   std::string_view( " \t\n;|&" ).find( mText[mPos] ) != std::string_view::npos;
	}

	bool atCommandEnd() const {
		const auto next = mText.find_first_not_of( " \t", mPos );
		return next == std::string_view::npos ||
			   std::string_view( "\n;|&" ).find( mText[next] ) != std::string_view::npos;
	}

	bool singleQuotes() {
		const auto end = mText.find( '\'', ++mPos );
		if ( end == std::string_view::npos )
			return false;
		mWord.text += mText.substr( mPos, end - mPos );
		mPos = end + 1;
		mInWord = true;
		mQuoted = true;
		return true;
	}

	bool doubleQuotes() {
		++mPos;
		mInWord = true;
		mQuoted = true;
		while ( mPos < mText.size() ) {
			const char c = mText[mPos++];
			if ( c == '"' )
				return true;
			if ( c == '`' )
				return false;
			// "text$" ends in a literal $, as regular expressions often do.
			if ( c == '$' &&
				 std::string_view( "\"\\ |)/" ).find( peek() ) == std::string_view::npos )
				return false;
			if ( c != '\\' ) {
				put( c );
				continue;
			}
			const char next = peek();
			if ( next == '\n' ) {
				++mPos;
			} else if ( next &&
						std::string_view( "$`\"\\" ).find( next ) != std::string_view::npos ) {
				put( next );
				++mPos;
			} else {
				put( c );
			}
		}
		return false;
	}

	bool step() {
		const char c = mText[mPos];
		switch ( c ) {
			case ' ':
			case '\t':
				endWord();
				++mPos;
				return true;
			case '\'':
				return singleQuotes();
			case '"':
				return doubleQuotes();
			case '\\':
				++mPos;
				if ( mPos >= mText.size() )
					return false;
				if ( peek() != '\n' ) {
					put( peek() );
					mQuoted = true;
				}
				++mPos;
				return true;
			case '#':
				if ( mInWord )
					break;
				mPos = std::min( mText.find( '\n', mPos ), mText.size() );
				return true;
			case '>':
			case '<':
				return redirect();
			case '&':
				if ( peek( 1 ) == '>' ) {
					endWord();
					++mPos;
					// Shells without &> run the words that follow it as another command.
					return peek( 1 ) != '&' && redirect() && atCommandEnd();
				}
				[[fallthrough]];
			case ';':
			case '|':
			case '\n':
				++mPos;
				if ( ( c == '&' || c == '|' ) && peek() == c )
					++mPos;
				else if ( c == '|' && peek() == '&' )
					return false;
				return endCommand();
			case '~':
				// Some shells also expand it after = and :.
				if ( !mInWord || mWord.text.empty() || mWord.text.back() == '=' ||
					 mWord.text.back() == ':' )
					return false;
				break;
			case '*':
			case '?':
			case '[':
				// A lone [ is the test command.
				if ( c == '[' && !mInWord && ( peek( 1 ) == ' ' || peek( 1 ) == '\t' ) )
					break;
				mWord.glob = true;
				break;
			case '$':
			case '`':
			case '(':
			case ')':
			case '{':
			case '}':
				return false;
			default:
				if ( static_cast<unsigned char>( c ) < 32 || c == 127 )
					return false;
				break;
		}
		put( c );
		++mPos;
		return true;
	}
};

static fs::path toPath( std::string_view text ) {
	return fs::path( std::u8string( text.begin(), text.end() ) );
}

// Knows the project and the directories where a command could run: a cd may fail or not be
// reached, so paths have to be inside of the project from all of them.
class ProjectPaths {
  public:
	explicit ProjectPaths( const std::string& root ) {
		std::error_code error;
		mRoot = fs::canonical( toPath( root ), error );
		mValid = !error && !root.empty();
		mDirectories.push_back( mRoot );
	}

	// Other directories can have their own repository, whose configuration runs programs.
	bool usesProjectRepository() const {
		return mValid && std::all_of( mDirectories.begin(), mDirectories.end(),
									  [this]( const fs::path& directory ) {
										  return !hasOwnRepository( directory );
									  } );
	}

	bool contains( const LLMShellPolicy::Word& word ) const {
		if ( word.text == "/dev/null" )
			return true;
		return mValid && std::all_of( mDirectories.begin(), mDirectories.end(),
									  [this, &word]( const fs::path& directory ) {
										  return containsFrom( directory, word );
									  } );
	}

	bool enter( const LLMShellPolicy::Word& word ) {
		// Shells resolve ".." in the path that was typed, and not in the real one.
		if ( word.glob || word.text.empty() || word.text[0] == '-' ||
			 word.text.find( ".." ) != std::string::npos || mDirectories.size() > 8 ||
			 !contains( word ) )
			return false;
		const auto count = mDirectories.size();
		for ( size_t i = 0; i < count; ++i )
			mDirectories.push_back( mDirectories[i] / toPath( word.text ) );
		return true;
	}

  private:
	fs::path mRoot;
	std::vector<fs::path> mDirectories;
	bool mValid{ false };

	bool hasOwnRepository( const fs::path& directory ) const {
		std::error_code error;
		auto path = fs::weakly_canonical( directory, error );
		if ( error || !isInside( path ) )
			return true;
		// Git looks for a repository in each parent. HEAD: the directory can be a bare one.
		for ( ; path != mRoot; path = path.parent_path() ) {
			if ( !path.has_relative_path() )
				return true;
			for ( const char* name : { ".git", "HEAD" } ) {
				if ( fs::symlink_status( path / name, error ).type() != fs::file_type::not_found )
					return true;
			}
		}
		return false;
	}

	bool isInside( const fs::path& path ) const {
		std::error_code error;
		const auto real = fs::weakly_canonical( path, error );
		if ( error )
			return false;
		const auto relative = real.lexically_relative( mRoot );
		return !relative.empty() && *relative.begin() != "..";
	}

	bool containsFrom( const fs::path& directory, const LLMShellPolicy::Word& word ) const {
		if ( !word.glob )
			return isInside( directory / toPath( word.text ) );
		// The matching entries can be links that lead out of the project.
		const auto slash = word.text.rfind( '/' );
		const auto parentText = slash == std::string::npos
									? std::string_view{}
									: std::string_view{ word.text }.substr( 0, slash + 1 );
		if ( parentText.find_first_of( "*?[" ) != std::string_view::npos ||
			 word.text.back() == '/' )
			return false;
		// "[.]." and ".*" can match "..".
		if ( word.text[parentText.size()] == '.' || word.text[parentText.size()] == '[' )
			return false;
		const auto pattern = std::string_view{ word.text }.substr( parentText.size() );
		const auto parent = directory / toPath( parentText );
		if ( !isInside( parent ) )
			return false;
		std::error_code error;
		fs::directory_iterator it( parent, error );
		for ( ; !error && it != fs::directory_iterator(); it.increment( error ) ) {
			std::error_code linkError;
			if ( !it->is_symlink( linkError ) || isInside( it->path() ) )
				continue;
			const auto name = it->path().filename().u8string();
			// globMatch reads these differently than shells: any name may match them.
			if ( pattern.find_first_of( "[\\" ) != std::string_view::npos ||
				 pattern.find( "**" ) != std::string_view::npos ||
				 String::globMatch(
					 std::string_view( reinterpret_cast<const char*>( name.data() ), name.size() ),
					 pattern, true ) )
				return false;
		}
		return true;
	}
};

static bool areOptionsReadOnly( std::string_view program, const LLMShellPolicy::Command& command ) {
	const auto none = [&command]( auto&& isUnsafe ) {
		return std::none_of( command.begin() + 1, command.end(),
							 [&isUnsafe]( const auto& word ) { return isUnsafe( word.text ); } );
	};
	// Its file lists can name files from anywhere.
	if ( !none( []( std::string_view word ) { return startsWithAny( word, { "--files0" } ); } ) )
		return false;
	if ( isOneOf( program, { "grep", "egrep", "fgrep" } ) ) {
		return none( []( std::string_view word ) {
			return hasShortOption( word, "R" ) || startsWithAny( word, { "--deref" } );
		} );
	}
	if ( program == "rg" ) {
		return none( []( std::string_view word ) {
			return hasShortOption( word, "Lz" ) ||
				   startsWithAny( word, { "--pre", "--follow", "--search-zip", "--hostname-bin" } );
		} );
	}
	if ( program == "find" ) {
		return none( []( std::string_view word ) {
			return startsWithAny( word, { "-exec", "-ok", "-delete", "-rm", "-fprint", "-fls",
										  "-files0", "-follow", "-L", "-H" } );
		} );
	}
	if ( program == "sort" ) {
		return none( []( std::string_view word ) {
			return hasShortOption( word, "oT" ) || startsWithAny( word, { "--o", "--co", "--te" } );
		} );
	}
	// Comparing directories follows the links inside of them.
	if ( program == "diff" ) {
		return none( []( std::string_view word ) {
			return hasShortOption( word, "r" ) || startsWithAny( word, { "--r" } );
		} );
	}
	// Bash evaluates the name of the variable, which can run commands.
	if ( isOneOf( program, { "test", "[" } ) )
		return none( []( std::string_view word ) { return isOneOf( word, { "-v", "-R" } ); } );
	if ( program == "tree" )
		return none( []( std::string_view word ) { return hasShortOption( word, "olR" ); } );
	if ( program == "file" ) {
		return none( []( std::string_view word ) {
			return hasShortOption( word, "Cmf" ) || startsWithAny( word, { "--c", "--m", "--f" } );
		} );
	}
	// uniq writes to its second file.
	if ( program == "uniq" ) {
		return std::count_if( command.begin() + 1, command.end(),
							  []( const auto& word ) { return !isOption( word.text ); } ) <= 1;
	}
	return true;
}

// Enters the directories of -C in paths.
static bool isReadOnlyGit( const LLMShellPolicy::Command& command, size_t& subcommand,
						   ProjectPaths& paths ) {
	for ( subcommand = 1; subcommand < command.size(); ++subcommand ) {
		if ( command[subcommand].text == "--no-pager" )
			continue;
		if ( command[subcommand].text != "-C" )
			break;
		if ( ++subcommand >= command.size() || !paths.enter( command[subcommand] ) )
			return false;
	}
	if ( subcommand >= command.size() || !paths.usesProjectRepository() )
		return false;
	const auto& name = command[subcommand].text;
	const auto arguments = command.begin() + subcommand + 1;
	if ( name == "branch" || name == "remote" ) {
		return std::all_of( arguments, command.end(), []( const auto& word ) {
			return isOneOf( word.text, { "-a", "-r", "-v", "-vv", "--all", "--list", "--verbose",
										 "--show-current" } );
		} );
	}
	if ( !isOneOf( name, { "status", "log", "diff", "show", "blame", "ls-files", "ls-tree",
						   "rev-parse", "describe", "shortlog" } ) )
		return false;
	return std::none_of( arguments, command.end(), []( const auto& word ) {
		return startsWithAny( word.text, { "--ou", "--ext", "--textc", "--op", "-O" } );
	} );
}

// Reads sed scripts that only select lines, such as "10,20p;20q" or "/foo/,+5p". Other commands,
// and the flags of s, can write files and run programs.
class SedScript {
  public:
	explicit SedScript( std::string_view script ) : mScript( script ) {}

	bool isReadOnly() {
		bool hasCommands = false;
		while ( true ) {
			skip( "; " );
			if ( mPos == mScript.size() )
				return hasCommands;
			if ( !address() )
				return false;
			skip( " " );
			if ( take( '!' ) )
				skip( " " );
			if ( !take( 'p' ) && !take( 'q' ) && !take( 'd' ) && !take( '=' ) )
				return false;
			skip( " " );
			if ( mPos < mScript.size() && peek() != ';' )
				return false;
			hasCommands = true;
		}
	}

  private:
	std::string_view mScript;
	size_t mPos{ 0 };

	char peek() const { return mPos < mScript.size() ? mScript[mPos] : '\0'; }

	bool take( char c ) {
		if ( mPos >= mScript.size() || mScript[mPos] != c )
			return false;
		++mPos;
		return true;
	}

	void skip( std::string_view chars ) {
		mPos = std::min( mScript.find_first_not_of( chars, mPos ), mScript.size() );
	}

	bool number() {
		const auto start = mPos;
		skip( "0123456789" );
		return mPos > start;
	}

	bool address() {
		if ( peek() == '/' || peek() == '$' ||
			 std::isdigit( static_cast<unsigned char>( peek() ) ) ) {
			if ( !line() )
				return false;
			skip( " " );
			if ( take( ',' ) ) {
				skip( " " );
				return take( '+' ) || take( '~' ) ? number() : line();
			}
		}
		return true;
	}

	bool line() {
		if ( take( '$' ) )
			return true;
		if ( take( '/' ) )
			return regex();
		return number() && ( !take( '~' ) || number() );
	}

	bool regex() {
		while ( mPos < mScript.size() ) {
			const char c = mScript[mPos++];
			if ( c == '\n' )
				return false;
			if ( c == '/' ) {
				take( 'I' );
				return true;
			}
			if ( c == '\\' ) {
				if ( mPos >= mScript.size() || mScript[mPos++] == '\n' )
					return false;
			} else if ( c == '[' && !brackets() ) {
				return false;
			}
		}
		return false;
	}

	// Versions of sed disagree about where a regex with a / inside of brackets ends.
	bool brackets() {
		take( '^' );
		take( ']' );
		while ( mPos < mScript.size() ) {
			const char c = mScript[mPos++];
			if ( c == ']' )
				return true;
			if ( c == '/' || c == '\n' )
				return false;
			if ( c == '\\' ) {
				if ( peek() == ']' || peek() == '\n' || peek() == '\0' )
					return false;
				++mPos;
			} else if ( c == '[' && ( peek() == ':' || peek() == '.' || peek() == '=' ) ) {
				const char close[] = { peek(), ']' };
				const auto end = mScript.find( std::string_view( close, 2 ), mPos + 1 );
				if ( end == std::string_view::npos ||
					 mScript.substr( mPos, end - mPos ).find_first_of( "/\\\n" ) !=
						 std::string_view::npos )
					return false;
				mPos = end + 2;
			}
		}
		return false;
	}
};

static bool isReadOnlySed( const LLMShellPolicy::Command& command, size_t& script ) {
	script = 1;
	while ( script < command.size() &&
			isOneOf( command[script].text, { "-n", "-E", "-r", "-nE", "-En", "-nr", "-rn" } ) )
		++script;
	return script < command.size() && !command[script].glob &&
		   SedScript( command[script].text ).isReadOnly() &&
		   std::none_of(
			   command.begin() + script + 1, command.end(),
			   []( const auto& word ) { return isOption( word.text ); } );
}

static bool isReadOnly( const LLMShellPolicy::Command& command, ProjectPaths& shellPaths ) {
	const std::string_view program( command[0].text );
	if ( program == "cd" )
		return command.size() == 2 && shellPaths.enter( command[1] );
	if ( isOneOf( program, { "pwd", "true", "false", "whoami", "uname" } ) )
		return true;
	if ( isOneOf( program, { "echo", "printf", "basename", "dirname", "tr", "which", "type" } ) ) {
		// Bash evaluates the variable of printf -v, which can run commands.
		return std::none_of( command.begin() + 1, command.end(), [program]( const auto& word ) {
			return word.glob || ( program == "printf" && String::startsWith( word.text, "-v" ) );
		} );
	}
	if ( program == "command" )
		return command.size() == 3 && command[1].text == "-v" && !command[2].glob;

	// The directory of "git -C" is only for that command.
	ProjectPaths paths( shellPaths );
	size_t firstArgument = 1;
	if ( program == "git" ) {
		if ( !isReadOnlyGit( command, firstArgument, paths ) )
			return false;
		++firstArgument;
	} else if ( program == "sed" ) {
		if ( !isReadOnlySed( command, firstArgument ) )
			return false;
		++firstArgument;
	} else if ( !isOneOf( program,
						  { "cat",	"head", "tail",		"nl",		"tac",	"rev",	"wc",
							"ls",	"grep", "egrep",	"fgrep",	"rg",	"find", "sort",
							"uniq", "cut",	"diff",		"cmp",		"comm", "stat", "du",
							"file", "tree", "realpath", "readlink", "od",	"test", "[" } ) ||
				!areOptionsReadOnly( program, command ) ) {
		return false;
	}

	// The first argument of grep is the pattern, unless an option already has it.
	bool skipPattern = isOneOf( program, { "grep", "egrep", "fgrep", "rg" } ) &&
					   std::none_of( command.begin() + 1, command.end(), []( const auto& word ) {
						   return hasShortOption( word.text, "ef" ) ||
								  startsWithAny( word.text, { "--reg", "--file" } );
					   } );
	bool acceptsOptions = true;
	for ( size_t i = firstArgument; i < command.size(); ++i ) {
		const auto& word = command[i];
		if ( acceptsOptions && word.text == "--" ) {
			acceptsOptions = false;
			continue;
		}
		// A glob can expand to a file named like an option.
		if ( word.glob &&
			 ( isOption( word.text ) ||
			   std::string_view( "*?[" ).find( word.text[0] ) != std::string_view::npos ) ) {
			// --include=*.cpp is not a path of an existing file.
			const auto equal = word.text.find( '=' );
			if ( isOption( word.text ) ? equal == std::string::npos
									   : isOneOf( program, { "rg", "find", "sort", "git", "tree",
															 "file", "uniq", "sed" } ) )
				return false;
		}
		if ( acceptsOptions && isOption( word.text ) ) {
			const auto equal = word.text.find( '=' );
			if ( String::startsWith( word.text, "--" ) ) {
				if ( equal != std::string::npos &&
					 !paths.contains( { word.text.substr( equal + 1 ), false } ) )
					return false;
			} else if ( program != "cut" && ( word.text.find( '/' ) != std::string::npos ||
											  word.text.find( ".." ) != std::string::npos ) ) {
				// The value of a short option can be joined to it, as in -f../file.
				return false;
			}
			continue;
		}
		if ( skipPattern ) {
			skipPattern = false;
			if ( word.glob )
				return false;
			continue;
		}
		if ( !paths.contains( word ) )
			return false;
	}
	return true;
}

std::optional<std::vector<LLMShellPolicy::Command>>
LLMShellPolicy::parse( std::string_view commandLine ) {
	return ShellParser( commandLine ).parse();
}

std::string LLMShellPolicy::prefix( const Command& command ) {
	static constexpr size_t MaxLength = 60;
	const auto isPlain = []( const Word& word ) {
		return !word.glob && !word.text.empty() &&
			   std::all_of( word.text.begin(), word.text.end(), []( unsigned char c ) {
				   return std::isalnum( c ) ||
						  std::string_view( "._-+/:@" ).find( c ) != std::string_view::npos;
			   } );
	};
	// Programs that run whatever their arguments say, or that can destroy or rewrite any file.
	const auto isOpen = []( std::string_view path ) {
		const auto name = path.substr( path.rfind( '/' ) + 1 );
		return isOneOf( name,
						{ "sh",			"bash",	   "dash",	  "zsh",	 "fish",	"ksh",
						  "csh",		"tcsh",	   "busybox", "env",	 "sudo",	"doas",
						  "su",			"xargs",   "eval",	  "exec",	 "source",	".",
						  "command",	"builtin", "nohup",	  "nice",	 "ionice",	"stdbuf",
						  "setsid",		"flock",   "watch",	  "time",	 "timeout", "parallel",
						  "script",		"ssh",	   "chroot",  "unshare", "strace",	"gdb",
						  "lldb",		"node",	   "nodejs",  "deno",	 "Rscript", "osascript",
						  "julia",		"awk",	   "gawk",	  "mawk",	 "nawk",	"sed",
						  "find",		"rm",	   "dd",	  "tee",	 "cmd",		"cmd.exe",
						  "powershell", "pwsh" } ) ||
			   startsWithAny( name, { "python", "pypy", "perl", "ruby", "php", "lua", "tclsh" } );
	};
	if ( command.empty() || !isPlain( command[0] ) || isAssignment( command[0].text ) ||
		 isOpen( command[0].text ) )
		return {};

	const std::string_view program( command[0].text );
	size_t length = 1;
	if ( isOneOf( program,
				  { "git",	 "npm",	   "pnpm",	 "yarn",	  "bun",	 "npx", "bunx", "uvx",
					"cargo", "go",	   "docker", "podman",	  "kubectl", "gh",	"pip",	"pip3",
					"uv",	 "poetry", "dotnet", "systemctl", "apt",	 "brew" } ) ) {
		// The options before a subcommand can change everything, as in "git -c".
		length = 2;
		if ( command.size() > 1 &&
			 isOneOf( command[1].text, { "run", "exec", "x", "compose", "tool" } ) ) {
			if ( isOneOf( program, { "docker", "podman", "kubectl" } ) &&
				 ( command[1].text != "compose" ||
				   ( command.size() > 2 && isOneOf( command[2].text, { "run", "exec" } ) ) ) )
				return {};
			length = isOneOf( program, { "cargo", "go", "dotnet", "gh" } ) ? 2 : 3;
		}
		if ( program == "git" && command.size() > 1 && command[1].text == "config" )
			return {};
	} else if ( program == "make" && command.size() > 1 && !isOption( command[1].text ) &&
				command[1].text.find( '=' ) == std::string::npos ) {
		length = 2;
	}

	if ( command.size() < length )
		return {};
	std::string result( program );
	for ( size_t i = 1; i < length; ++i ) {
		if ( !isPlain( command[i] ) || isOption( command[i].text ) || isOpen( command[i].text ) )
			return {};
		result += " " + command[i].text;
	}
	return result.size() <= MaxLength ? result : std::string{};
}

LLMShellPolicy::Review LLMShellPolicy::review( std::string_view commandLine,
											   const std::string& root,
											   const UnorderedSet<std::string>& allowedPrefixes ) {
	static constexpr size_t MaxPrefixes = 3;
	const auto commands = parse( commandLine );
	if ( !commands )
		return {};
	ProjectPaths paths( root );
	Review review;
	review.allowed = true;
	bool hasPrefixes = true;
	for ( const auto& command : *commands ) {
		if ( isReadOnly( command, paths ) )
			continue;
		// The same function that offers a prefix recognizes it, so both always agree.
		auto name = prefix( command );
		if ( !name.empty() && allowedPrefixes.count( name ) )
			continue;
		review.allowed = false;
		if ( name.empty() )
			hasPrefixes = false;
		else if ( std::find( review.prefixes.begin(), review.prefixes.end(), name ) ==
				  review.prefixes.end() )
			review.prefixes.emplace_back( std::move( name ) );
	}
	if ( !hasPrefixes || review.prefixes.size() > MaxPrefixes )
		review.prefixes.clear();
	return review;
}

} // namespace ecode
