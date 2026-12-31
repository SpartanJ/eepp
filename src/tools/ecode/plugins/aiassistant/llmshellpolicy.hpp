#pragma once

#include <eepp/core/containers.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ecode {

// Decides which POSIX shell commands run without asking the user. It is not a sandbox: it only
// recognizes simple commands, and anything it does not fully understand needs an approval.
class LLMShellPolicy {
  public:
	struct Word {
		std::string text;
		// Contains an unquoted *, ? or [.
		bool glob{ false };
	};

	using Command = std::vector<Word>;

	struct Review {
		bool allowed{ false };
		// What the user can allow from now on to run this command line, such as "make test". Empty
		// if only the exact command line can be allowed.
		std::vector<std::string> prefixes;
	};

	// Splits a command line in its simple commands. Returns nothing if it uses expansions, writes
	// to files, or has any other syntax that hides what it would run.
	static std::optional<std::vector<Command>> parse( std::string_view commandLine );

	// Allows a command line when each of its commands only reads inside of root, or starts with one
	// of the allowed prefixes.
	static Review review( std::string_view commandLine, const std::string& root,
						  const EE::UnorderedSet<std::string>& allowedPrefixes );

	// Program, with its subcommand if it has them. Empty if a prefix would allow anything, as it
	// happens with shells and interpreters.
	static std::string prefix( const Command& command );
};

} // namespace ecode
