#include "../../tools/ecode/plugins/aiassistant/llmshellpolicy.hpp"
#include "utest.h"
#include "vfs_test_utils.hpp"

#include <eepp/system/filesystem.hpp>

#include <filesystem>

using namespace EE;
using namespace EE::System;
using namespace ecode;
using namespace vfstest;

#if EE_PLATFORM != EE_PLATFORM_WIN

namespace {

struct Project {
	TempDir dir;
	std::string root;

	Project() : root( dir.path + "project" ) {
		FileSystem::makeDir( root + "/src", true );
		FileSystem::makeDir( root + "/links", true );
		FileSystem::makeDir( root + "/.git", true );
		FileSystem::makeDir( root + "/nested/.git", true );
		FileSystem::makeDir( root + "/nested/deep", true );
		FileSystem::makeDir( root + "/bare", true );
		FileSystem::fileWrite( root + "/bare/HEAD", "ref: refs/heads/main" );
		FileSystem::fileWrite( dir.path + "secret", "x" );
		FileSystem::fileWrite( root + "/src/a.cpp", "x" );
		std::error_code error;
		std::filesystem::create_symlink( dir.path + "secret", root + "/links/out", error );
		std::filesystem::create_symlink( dir.path, root + "/links/up", error );
	}

	LLMShellPolicy::Review review( const std::string& command,
								   const UnorderedSet<std::string>& allowed = {} ) const {
		return LLMShellPolicy::review( command, root, allowed );
	}
};

std::string prefixes( const LLMShellPolicy::Review& review ) {
	std::string result;
	for ( const auto& prefix : review.prefixes )
		result += ( result.empty() ? "" : "|" ) + prefix;
	return result;
}

} // namespace

UTEST( LLMShellPolicy, readsTheRepositoryFromItsAbsolutePath ) {
	const Project project;
	EXPECT_TRUE( project.review( "cd " + project.root + " && git status" ).allowed );
	EXPECT_TRUE( project.review( "cd " + project.root + "/ && git diff --stat" ).allowed );
	EXPECT_TRUE( project.review( "git -C " + project.root + " diff" ).allowed );
	EXPECT_FALSE( project.review( "cd " + project.dir.path + " && git status" ).allowed );
	EXPECT_FALSE( project.review( "git -C " + project.dir.path + " diff" ).allowed );
}

UTEST( LLMShellPolicy, runsReadOnlyCommands ) {
	const Project project;
	for ( const std::string command : {
			  "ls",
			  "ls -la src",
			  "cat src/a.cpp",
			  "cat src/*.cpp",
			  "ls links/*.txt",
			  "sed -n '10,20p' src/a.cpp",
			  "sed -n 10,20p src/a.cpp | head -5",
			  "sed -n '10,20p;20q' src/a.cpp",
			  "sed '/^#/d' src/a.cpp",
			  "sed -nE '/^(a|b)[^]x]/I,/\\/end/p; $p' src/a.cpp",
			  "git diff HEAD -- src/a.cpp | grep -n \"Event::TextInput\" | head; git diff HEAD -- "
			  "src/a.cpp | sed -n '/mChatInput->on( Event::TextInput/,+12p'",
			  "grep -rn 'foo(' src --include=*.cpp | cut -d: -f1 | sort -u | wc -l",
			  "grep -rn \"/usr/include\" src",
			  "grep -E \"foo|bar$\" src/a.cpp",
			  "grep -A 3 foo src/a.cpp",
			  "rg -n 'a b' src 2>/dev/null || echo none",
			  "find . -name '*.cpp' -not -path './build/*' 2>/dev/null",
			  "git status && git diff HEAD~1 -- src/a.cpp",
			  "git --no-pager log --oneline -5",
			  "git log main..HEAD",
			  "git diff",
			  "git status",
			  "cd . && git diff",
			  "cd src && git status --short",
			  "git -C src diff a.cpp",
			  "git --no-pager -C . diff | head -50",
			  "cd src && cat a.cpp",
			  "test -f src/a.cpp && [ -d src ] && echo yes",
			  "# look at it\ncat src/a.cpp",
			  "ls \\\n  -la",
			  "timeout 5 grep foo src/a.cpp",
			  "cat src/a.cpp 2>&1; ls &>/dev/null",
			  "wc -l < /dev/null",
		  } ) {
		EXPECT_TRUE_MSG( project.review( command ).allowed, command.c_str() );
	}
	const std::string absolute =
		"cd " + project.root + " && grep foo " + project.root + "/src/a.cpp";
	EXPECT_TRUE( project.review( absolute ).allowed );
}

UTEST( LLMShellPolicy, asksForEverythingElse ) {
	const Project project;
	for ( const std::string command : {
			  "",
			  "rm src/a.cpp",
			  "ls; rm src/a.cpp",
			  "ls & rm src/a.cpp",
			  "ls | xargs rm",
			  "ls\nrm src/a.cpp",
			  "ls &>/dev/null rm src/a.cpp",
			  "ls # x\nrm src/a.cpp",
			  "echo $(rm x)",
			  "echo \"$(rm x)\"",
			  "echo `rm x`",
			  "echo \"`rm x`\"",
			  "echo $HOME",
			  "echo \"$HOME\"",
			  "echo x > src/a.cpp",
			  "echo x >> src/a.cpp",
			  "echo x >/dev/null2",
			  "echo x >&src/a.cpp",
			  "echo x 2>err",
			  "echo x 22>/dev/null",
			  "cat <(rm x)",
			  "cat <<EOF\nx\nEOF",
			  "cat ~/.ssh/id_rsa",
			  "(rm x)",
			  "{ rm x; }",
			  "! rm x",
			  "if true; then rm x; fi",
			  "echo 'unterminated",
			  "echo \"unterminated",
			  "PATH=. ls",
			  "PAGER=./x git log",
			  "./ls",
			  "l* x",
			  // Paths out of the project
			  "cat /etc/passwd",
			  "cat ../secret",
			  "cat src/../../secret",
			  "cat links/out",
			  "cat links/up/secret",
			  "cat links/*",
			  "cat links/o*",
			  "cat links/?ut",
			  "cat links/o**t",
			  "cat a=~/x",
			  "cat l*/out",
			  "cat .*/secret",
			  "cat links/o[u]t",
			  "cd .. && cat secret",
			  "cd src; cat ../../secret",
			  "cd src | cat ../secret",
			  "cd missing || cat ../secret",
			  "cd links/up && cat secret",
			  "cd -",
			  "cd",
			  "grep x /etc/passwd",
			  "grep -- -x /etc/passwd",
			  "grep -e x /etc/passwd",
			  "grep --regexp=x /etc/passwd",
			  "grep -f/etc/passwd x",
			  "grep --file=/etc/passwd x",
			  "rg --files /etc",
			  "wc --files0-from=src/a.cpp",
			  "diff -r links src",
			  "diff --from-file=/etc/passwd src/a.cpp",
			  // Options that write or execute
			  "grep -R x .",
			  "rg --pre ./x foo",
			  "rg foo *",
			  "find . -delete",
			  "find . -exec rm {} ';'",
			  "find . '-exec' rm x ';'",
			  "find . -fprint x",
			  "find -L . -name x",
			  "sort -o src/a.cpp src/a.cpp",
			  "sort -uo src/a.cpp src/a.cpp",
			  "sort --output=x src/a.cpp",
			  "sort --compress-program=./x src/a.cpp",
			  "uniq src/a.cpp src/b.cpp",
			  "sed -i s/a/b/ src/a.cpp",
			  "sed -n 's/a/b/w x' src/a.cpp",
			  "sed -n 1e src/a.cpp",
			  "sed -n 1p src/a.cpp -i",
			  "tree -o x",
			  "test -v 'a[$(id)]'",
			  "printf -v 'a[$(id)]' x",
			  "awk '{ system(\"id\") }' src/a.cpp",
			  "git diff --output=x",
			  "sed -n '/x/w out' src/a.cpp",
			  "sed -n '/x/e' src/a.cpp",
			  "sed '1e id' src/a.cpp",
			  "sed 's/x/y/' src/a.cpp",
			  "sed -n '/a/p;w out' src/a.cpp",
			  "sed -n '/[/]w out/p' src/a.cpp",
			  "sed -n '/[\\]/]w out/p' src/a.cpp",
			  "sed -n '/x/p\nw out' src/a.cpp",
			  "sed -n '/x/r /etc/passwd' src/a.cpp",
			  "sed -n '/x/p' /etc/passwd",
			  "sed -n -i '/x/p' src/a.cpp",
			  "sed '/x/d' -i src/a.cpp",
			  "sed -n -f script src/a.cpp",
			  "git diff --ext-diff",
			  "git -c core.pager=./x log",
			  "git -C .. log",
			  "git push",
			  "git branch -D main",
			  "git branch new",
			  "cd nested && git status",
			  "cd nested/deep && git status",
			  "cd bare && git status",
			  "git -C nested diff",
			  "git -C bare diff",
			  "git -C links/up diff",
			  "git -C /tmp status",
			  "git -C src push",
			  "git -C src -c core.pager=./x log",
			  "git -C src diff ../../secret",
			  "git -C",
			  "cd nested; cd ..; git status",
		  } ) {
		EXPECT_FALSE_MSG( project.review( command ).allowed, command.c_str() );
	}
}

UTEST( LLMShellPolicy, offersThePrefixesThatNeedApproval ) {
	const Project project;
	const std::vector<std::pair<std::string, std::string>> cases{
		{ "make test 2>&1 | tail -20", "make test" },
		{ "make -j8", "make" },
		{ "timeout 60 make test", "make test" },
		{ "git add src && git commit -m 'a b'", "git add|git commit" },
		{ "npm run build:prod -- --x", "npm run build:prod" },
		{ "npx tsc --noEmit", "npx tsc" },
		{ "cargo test foo", "cargo test" },
		{ "./build.sh all", "./build.sh" },
		{ "cat /etc/hosts", "cat" },
		// Only the exact command line
		{ "make test > log", "" },
		{ "CC=x make test", "" },
		{ "bash -c 'make test'", "" },
		{ "/usr/bin/python3 -c x", "" },
		{ "make test && rm -rf x", "" },
		{ "git -c a=b status", "" },
		{ "git config a b", "" },
		{ "uv run python x.py", "" },
		{ "docker exec a rm x", "" },
		{ "docker compose exec a rm x", "" },
		{ "sudo make test", "" },
		{ "find . -delete", "" },
		{ "'make test'", "" },
		{ "a1; a2; a3; a4", "" },
	};
	for ( const auto& [command, expected] : cases ) {
		const auto result = prefixes( project.review( command ) );
		EXPECT_TRUE_MSG( result == expected, ( command + " -> " + result ).c_str() );
	}
}

UTEST( LLMShellPolicy, allowedPrefixesOnlyCoverTheirCommands ) {
	const Project project;
	const UnorderedSet<std::string> allowed{ "make test", "git commit", "cat" };
	const auto review = [&]( const char* command ) { return project.review( command, allowed ); };
	EXPECT_TRUE( review( "make test" ).allowed );
	EXPECT_TRUE( review( "make test V=1 2>&1 | tail -5" ).allowed );
	EXPECT_TRUE( review( "git status && git commit -m x" ).allowed );
	EXPECT_TRUE( review( "cat /etc/hosts" ).allowed );
	EXPECT_FALSE( review( "make install" ).allowed );
	EXPECT_FALSE( review( "make tests" ).allowed );
	EXPECT_FALSE( review( "make test; make install" ).allowed );
	EXPECT_FALSE( review( "make test $(rm x)" ).allowed );
	EXPECT_FALSE( review( "make test > x" ).allowed );
	EXPECT_FALSE( review( "git push" ).allowed );
	EXPECT_TRUE( prefixes( review( "make test && git push" ) ) == "git push" );
}

#endif
