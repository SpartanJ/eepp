#include "utest.hpp"

#include "../../tools/ecode/plugins/git/git.hpp"
#include <chrono>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>
#include <filesystem>

using namespace EE;
using namespace EE::System;
using namespace ecode;

namespace {

std::filesystem::path nativePath( std::string_view utf8 ) {
	// Git and eepp use UTF-8; a narrow filesystem path uses the Windows ANSI code page.
	return std::filesystem::path( std::u8string( utf8.begin(), utf8.end() ) );
}

struct GitTempDirectory {
	GitTempDirectory() {
		path = std::filesystem::temp_directory_path() /
			   ( "eepp-git-conflict-" +
				 std::to_string( std::chrono::steady_clock::now().time_since_epoch().count() ) );
		std::filesystem::create_directories( path );
	}
	~GitTempDirectory() { FileSystem::dirRemoveAll( path.string() ); }
	std::filesystem::path path;
};

} // namespace

UTEST( Git, InputWithMoreOutputThanThePipeHolds ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	const std::string repoPath = temp.path.string();
	Git git( repoPath, gitPath );
	std::string output;
	ASSERT_EQ( EXIT_SUCCESS, git.git( "init", repoPath, output ) );
	std::string input;
	size_t expected = 0;
	for ( int i = 0; i < 20000; ++i ) {
		const std::string name = "missing-" + std::to_string( i );
		input += name + "\n";
		expected += name.size() + std::string_view( " missing\n" ).size();
	}
	ASSERT_EQ( EXIT_SUCCESS, git.git( std::vector<std::string>{ "cat-file", "--batch-check" },
									  repoPath, output, input ) );
	EXPECT_EQ( expected, output.size() );
	EXPECT_TRUE( String::endsWith( output, "missing-19999 missing\n" ) );
}

UTEST( GitBranch, RemoteCheckoutPreservesNamesAndTracking ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	const std::string repoPath = ( temp.path / "repo with spaces" ).string();
	ASSERT_TRUE( FileSystem::makeDir( repoPath, true ) );
	Git git( repoPath, gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) { return git.git( args, repoPath, output ); };
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "Branch Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "branch@example.invalid" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "branch.autoSetupMerge", "false" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "base" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "remote", "add", "origin", repoPath } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "remote", "add", "upstream", repoPath } ) );

	const struct {
		const char* remote;
		const char* newName;
		const char* expectedName;
	} cases[] = {
		{ "origin/fix/cross-watch-moves", "", "fix/cross-watch-moves" },
		{ "upstream/feature/nested/branch", "", "feature/nested/branch" },
		{ "origin/simple", "", "simple" },
		{ "origin/fix/cross-watch-moves", "custom/local-name", "custom/local-name" },
	};
	for ( const auto& test : cases ) {
		ASSERT_EQ( EXIT_SUCCESS,
				   run( { "update-ref", std::string( "refs/remotes/" ) + test.remote, "HEAD" } ) );
		const auto result = git.checkoutAndCreateLocalBranch( test.remote, test.newName, repoPath );
		ASSERT_TRUE( result.success() );
		EXPECT_STREQ( test.expectedName, result.branch.c_str() );
		ASSERT_EQ( EXIT_SUCCESS, run( { "symbolic-ref", "--short", "HEAD" } ) );
		EXPECT_STDSTREQ( std::string( test.expectedName ) + "\n", output );
		ASSERT_EQ( EXIT_SUCCESS, run( { "rev-parse", "--symbolic-full-name", "@{upstream}" } ) );
		EXPECT_STDSTREQ( std::string( "refs/remotes/" ) + test.remote + "\n", output );

		const auto branches = git.getAllBranchesAndTags( Git::RefType::All, {}, repoPath );
		bool found = false;
		for ( const auto& branch : branches ) {
			if ( branch.type == Git::RefType::Head && branch.name == test.expectedName ) {
				found = true;
				EXPECT_STREQ( test.remote, branch.remote.c_str() );
				EXPECT_FALSE( branch.localOnly );
				EXPECT_FALSE( branch.gone );
			}
		}
		EXPECT_TRUE( found );
	}

	ASSERT_EQ( EXIT_SUCCESS, run( { "branch", "--no-track", "only-local" } ) );
	const auto branches = git.getAllBranchesAndTags( Git::RefType::All, {}, repoPath );
	bool foundLocalOnly = false;
	for ( const auto& branch : branches ) {
		if ( branch.type == Git::RefType::Head && branch.name == "only-local" ) {
			foundLocalOnly = true;
			EXPECT_TRUE( branch.localOnly );
		}
	}
	EXPECT_TRUE( foundLocalOnly );

	EXPECT_TRUE(
		git.checkoutAndCreateLocalBranch( "origin/fix/cross-watch-moves", "", repoPath ).fail() );
	EXPECT_TRUE( git.checkoutAndCreateLocalBranch( "origin/missing/branch", "", repoPath ).fail() );
	ASSERT_EQ( EXIT_SUCCESS, run( { "symbolic-ref", "--short", "HEAD" } ) );
	EXPECT_STDSTREQ( std::string( "custom/local-name\n" ), output );
	EXPECT_NE( EXIT_SUCCESS, run( { "show-ref", "--verify", "refs/heads/missing/branch" } ) );
}

UTEST( GitBranch, ReportsWorktreesAndReleasesDetachedBranches ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	const std::string repoPath = ( temp.path / "main repo" ).string();
	std::string worktreeName = "linked with spaces-ñ";
#if EE_PLATFORM != EE_PLATFORM_WIN
	worktreeName += "\t\n'";
#endif
	const auto worktreeDirectory = temp.path / nativePath( worktreeName );
	const auto worktreeUtf8 = worktreeDirectory.u8string();
	const std::string worktreePath( worktreeUtf8.begin(), worktreeUtf8.end() );
	ASSERT_TRUE( FileSystem::makeDir( repoPath, true ) );
	Git git( repoPath, gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) { return git.git( args, repoPath, output ); };
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "Branch Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "branch@example.invalid" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "base" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "branch", "--no-track", "unused" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "worktree", "add", "-b", "hotfix/local", worktreePath } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "update-ref", "refs/remotes/origin/main", "HEAD" } ) );
	ASSERT_EQ( EXIT_SUCCESS,
			   run( { "symbolic-ref", "refs/remotes/origin/HEAD", "refs/remotes/origin/main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "tag", "v1" } ) );

	const auto branches = git.getAllBranchesAndTags( Git::RefType::All, {}, repoPath );
	ASSERT_EQ( 5u, branches.size() );
	for ( const auto& branch : branches ) {
		if ( branch.type == Git::RefType::Head && branch.name == "main" ) {
			ASSERT_FALSE( branch.worktreePath.empty() );
			std::error_code error;
			EXPECT_TRUE_MSG( std::filesystem::equivalent(
								 nativePath( repoPath ), nativePath( branch.worktreePath ), error ),
							 error.message().c_str() );
			EXPECT_FALSE( branch.localOnly );
		} else if ( branch.type == Git::RefType::Head && branch.name == "hotfix/local" ) {
			ASSERT_FALSE( branch.worktreePath.empty() );
			std::error_code error;
			EXPECT_TRUE_MSG( std::filesystem::equivalent(
								 worktreeDirectory, nativePath( branch.worktreePath ), error ),
							 error.message().c_str() );
			EXPECT_TRUE( branch.localOnly );
		} else {
			EXPECT_TRUE( branch.worktreePath.empty() );
		}
	}
	EXPECT_TRUE( git.deleteBranch( "hotfix/local", repoPath ).fail() );
	EXPECT_TRUE( git.deleteBranch( "unused", repoPath ).success() );

	ASSERT_EQ( EXIT_SUCCESS, git.git( std::vector<std::string>{ "checkout", "--detach" },
									  worktreePath, output ) );
	const auto released =
		git.getAllBranchesAndTags( Git::RefType::Head, "refs/heads/hotfix/local", repoPath );
	ASSERT_EQ( 1u, released.size() );
	EXPECT_TRUE( released.front().worktreePath.empty() );
	EXPECT_TRUE( git.deleteBranch( "hotfix/local", repoPath ).success() );
}

UTEST( GitStatus, DecodesQuotedUntrackedPaths ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	ASSERT_EQ( EXIT_SUCCESS,
			   git.git( std::vector<std::string>{ "init" }, temp.path.string(), output ) );
	const std::string relativePath = "Untitled 1--conversation doc.yjs";
	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / relativePath ).string(), "test" ) );

	auto status = git.status( false, temp.path.string() );
	ASSERT_EQ( 1u, status.files.size() );
	ASSERT_EQ( 1u, status.files.begin()->second.size() );
	EXPECT_STDSTREQ( relativePath, status.files.begin()->second.front().file );
	EXPECT_EQ( Git::GitStatusType::Untracked, status.files.begin()->second.front().report.type );
}

UTEST( GitConflict, ParsesNulDelimitedStageRecordsAndUnusualPaths ) {
	if ( Sys::which( "git" ).empty() )
		UTEST_SKIP( "Git is not installed" );

	const std::string oid( 40, 'a' );
	const std::string path = "space tab\tquote\" unicode-ñ newline\n.txt";
	std::string records = "100644 " + oid + " 1\t" + path;
	records += '\0';
	records += "100644 " + oid + " 2\t" + path;
	records += '\0';

	auto state = Git::parseUnmergedIndex( records );
	EXPECT_TRUE( state.error.empty() );
	ASSERT_EQ( 1u, state.files.size() );
	EXPECT_STREQ( path.c_str(), state.files.front().path.c_str() );
	EXPECT_TRUE( state.files.front().base.has_value() );
	EXPECT_TRUE( state.files.front().stage2.has_value() );
	EXPECT_FALSE( state.files.front().stage3.has_value() );
}

UTEST( GitConflict, RejectsMalformedUnmergedIndexRecords ) {
	if ( Sys::which( "git" ).empty() )
		UTEST_SKIP( "Git is not installed" );

	auto state = Git::parseUnmergedIndex( "not an index record\0" );
	EXPECT_FALSE( state.error.empty() );
	EXPECT_TRUE( state.files.empty() );
}

UTEST( GitConflict, DetectsRebaseDirectory ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	ASSERT_EQ( EXIT_SUCCESS,
			   git.git( std::vector<std::string>{ "init" }, temp.path.string(), output ) );
	ASSERT_TRUE( FileSystem::makeDir( ( temp.path / ".git/rebase-merge" ).string(), true ) );
	EXPECT_EQ( Git::GitOperation::Rebase, git.operation( temp.path.string() ) );
}

UTEST( GitConflict, KeepsMergeOperationAfterAllConflictsAreStaged ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "eepp tests" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "eepp-tests@example.invalid" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "rerere.enabled", "false" } ) );
	const std::string file = ( temp.path / "conflict.txt" ).string();
	ASSERT_TRUE( FileSystem::fileWrite( file, "base\n" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "conflict.txt" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-m", "base" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "-c", "incoming" } ) );
	ASSERT_TRUE( FileSystem::fileWrite( file, "incoming\n" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-am", "incoming" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "main" } ) );
	ASSERT_TRUE( FileSystem::fileWrite( file, "current\n" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-am", "current" } ) );
	EXPECT_NE( EXIT_SUCCESS, run( { "merge", "incoming" } ) );
	ASSERT_TRUE( FileSystem::fileWrite( file, "resolved\n" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "conflict.txt" } ) );

	auto state = git.conflictState( temp.path.string(), false );
	EXPECT_TRUE( state.error.empty() );
	EXPECT_FALSE( state.hasConflicts() );
	EXPECT_EQ( Git::GitOperation::Merge, state.operation );

	ASSERT_EQ( EXIT_SUCCESS, run( { "merge", "--abort" } ) );
	EXPECT_NE( EXIT_SUCCESS, run( { "merge", "incoming" } ) );
	state = git.conflictState( temp.path.string(), false );
	EXPECT_TRUE( state.hasConflicts() );
	ASSERT_EQ( EXIT_SUCCESS, git.restoreHead( { "conflict.txt" }, temp.path.string() ).returnCode );
	state = git.conflictState( temp.path.string(), false );
	EXPECT_FALSE( state.hasConflicts() );
	std::string restored;
	ASSERT_TRUE( FileSystem::fileGet( file, restored ) );
	EXPECT_TRUE( restored == "current\n" );
}

UTEST( GitHistory, PaginatesFirstParentWithoutDuplicates ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "History Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "history@example.invalid" } ) );
	for ( int i = 0; i < 5; ++i )
		ASSERT_EQ( EXIT_SUCCESS,
				   run( { "commit", "--allow-empty", "-m", "commit " + std::to_string( i ) } ) );
	Git::HistoryQuery query;
	query.limit = 2;
	auto first = git.history( query, temp.path.string() );
	ASSERT_TRUE( first.success() );
	ASSERT_EQ( 2u, first.commits.size() );
	ASSERT_TRUE( first.hasMore );
	query.continuation = first.commits.back().parents.front();
	auto second = git.history( query, temp.path.string() );
	ASSERT_TRUE( second.success() );
	ASSERT_EQ( 2u, second.commits.size() );
	EXPECT_FALSE( first.commits.back().hash == second.commits.front().hash );
	query.continuation = second.commits.back().parents.front();
	auto third = git.history( query, temp.path.string() );
	ASSERT_TRUE( third.success() );
	ASSERT_EQ( 1u, third.commits.size() );
	EXPECT_FALSE( third.hasMore );

	ASSERT_EQ( EXIT_SUCCESS, run( { "branch", "older", "HEAD~2" } ) );
	Git::HistoryQuery refQuery;
	refQuery.revision = "refs/heads/older";
	auto selectedRef = git.history( refQuery, temp.path.string() );
	ASSERT_TRUE( selectedRef.success() );
	ASSERT_EQ( 3u, selectedRef.commits.size() );
	EXPECT_STREQ( "commit 2", selectedRef.commits.front().subject.c_str() );
}

UTEST( GitHistory, PropagatedExclusionsHideAlreadyRepresentedMainline ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "History Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "history@example.invalid" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "base" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "-c", "feature" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "feature one" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "main one" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "feature" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "merge", "--no-ff", "main", "-m", "merge main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "feature two" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "merge", "--no-ff", "feature", "-m", "merge feature" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "branch", "-D", "feature" } ) );

	Git::HistoryQuery rootQuery;
	auto root = git.history( rootQuery, temp.path.string() );
	ASSERT_TRUE( root.success() );
	ASSERT_TRUE( root.commits.front().isMerge() );
	Git::HistoryQuery featureQuery;
	featureQuery.revision = root.commits.front().parents[1];
	featureQuery.exclusions.emplace_back( root.commits.front().parents[0] );
	auto feature = git.history( featureQuery, temp.path.string() );
	ASSERT_TRUE( feature.success() );
	ASSERT_EQ( 3u, feature.commits.size() );
	ASSERT_TRUE( feature.commits[1].isMerge() );
	Git::HistoryQuery nestedQuery;
	nestedQuery.revision = feature.commits[1].parents[1];
	nestedQuery.exclusions = featureQuery.exclusions;
	nestedQuery.exclusions.emplace_back( feature.commits[1].parents[0] );
	auto nested = git.history( nestedQuery, temp.path.string() );
	ASSERT_TRUE( nested.success() );
	EXPECT_TRUE( nested.commits.empty() );
}

UTEST( GitHistory, HandlesEmptyRepositoryUnicodeAndHardLimit ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	Git::HistoryQuery query;
	auto empty = git.history( query, temp.path.string() );
	ASSERT_TRUE( empty.success() );
	EXPECT_TRUE( empty.commits.empty() );
	query.limit = 1001;
	EXPECT_TRUE( git.history( query, temp.path.string() ).fail() );

	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "Tést 🚀" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "unicode@example.invalid" } ) );
	const std::string subject = "unicode 🚀 | quote \" and tab\tend";
	const std::string message = subject + "\ncontinuation on a physical second line";
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", message } ) );
	query.limit = 200;
	auto page = git.history( query, temp.path.string() );
	ASSERT_TRUE( page.success() );
	ASSERT_EQ( 1u, page.commits.size() );
	EXPECT_STREQ( subject.c_str(), page.commits.front().subject.c_str() );
	EXPECT_STREQ( message.c_str(), page.commits.front().message.c_str() );
	EXPECT_STREQ( "Tést 🚀", page.commits.front().authorName.c_str() );
}

UTEST( GitHistory, PaginatesMergedFirstParentLevelIndependently ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "History Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "history@example.invalid" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "--allow-empty", "-m", "base" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "-c", "feature" } ) );
	for ( int i = 0; i < 5; ++i )
		ASSERT_EQ( EXIT_SUCCESS,
				   run( { "commit", "--allow-empty", "-m", "feature " + std::to_string( i ) } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "switch", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "merge", "--no-ff", "feature", "-m", "merge feature" } ) );

	Git::HistoryQuery rootQuery;
	auto root = git.history( rootQuery, temp.path.string() );
	ASSERT_TRUE( root.success() );
	ASSERT_TRUE( root.commits.front().isMerge() );
	Git::HistoryQuery childQuery;
	childQuery.revision = root.commits.front().parents[1];
	childQuery.exclusions.emplace_back( root.commits.front().parents[0] );
	childQuery.limit = 2;
	auto first = git.history( childQuery, temp.path.string() );
	ASSERT_TRUE( first.success() );
	ASSERT_EQ( 2u, first.commits.size() );
	ASSERT_TRUE( first.hasMore );
	childQuery.continuation = first.commits.back().parents.front();
	auto second = git.history( childQuery, temp.path.string() );
	ASSERT_TRUE( second.success() );
	ASSERT_EQ( 2u, second.commits.size() );
	ASSERT_TRUE( second.hasMore );
	childQuery.continuation = second.commits.back().parents.front();
	auto third = git.history( childQuery, temp.path.string() );
	ASSERT_TRUE( third.success() );
	ASSERT_EQ( 1u, third.commits.size() );
	EXPECT_FALSE( third.hasMore );
}

UTEST( GitHistory, ListsChangedFilesAndLoadsFirstParentDiff ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "History Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "history@example.invalid" } ) );
	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "old name.txt" ).string(),
										"same line one\nbefore\nsame line three\n" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "old name.txt" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-m", "base" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "mv", "old name.txt", "new name.txt" } ) );
	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "new name.txt" ).string(),
										"same line one\nafter\nsame line three\n" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "new name.txt" } ) );
	ASSERT_EQ( EXIT_SUCCESS,
			   run( { "commit", "-m", "rename and modify", "-m", "Detailed body line." } ) );
	ASSERT_EQ( EXIT_SUCCESS,
			   run( { "remote", "add", "origin", "git@github.com:SpartanJ/eepp.git" } ) );

	auto history = git.history( {}, temp.path.string() );
	ASSERT_TRUE( history.success() );
	ASSERT_FALSE( history.commits.empty() );
	auto files = git.commitFiles( history.commits.front(), temp.path.string() );
	ASSERT_TRUE( files.success() );
	ASSERT_EQ( 1u, files.files.size() );
	EXPECT_STREQ( "new name.txt", files.files.front().path.c_str() );
	EXPECT_STREQ( "old name.txt", files.files.front().oldPath.c_str() );
	EXPECT_EQ( 1, files.files.front().inserts );
	EXPECT_EQ( 1, files.files.front().deletes );
	EXPECT_FALSE( files.files.front().isBinary );
	EXPECT_NE( std::string::npos, files.message.find( "Detailed body line." ) );
	const std::string expectedCommitURL =
		"https://github.com/SpartanJ/eepp/commit/" + history.commits.front().hash;
	EXPECT_STREQ( expectedCommitURL.c_str(), files.commitURL.c_str() );
	auto diff = git.commitDiff( history.commits.front(), files.files.front(), temp.path.string() );
	ASSERT_TRUE( diff.success() );
	EXPECT_NE( std::string::npos, diff.result.find( "-before" ) );
	EXPECT_NE( std::string::npos, diff.result.find( "+after" ) );
}

UTEST( GitStatus, PreservesSuffixOfRenamedDirectoryNumstatPaths ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );
	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};
	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "Status Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "status@example.invalid" } ) );
	ASSERT_TRUE( FileSystem::makeDir( ( temp.path / "bin/assets/fontrendering" ).string(), true ) );
	ASSERT_TRUE( FileSystem::fileWrite(
		( temp.path / "bin/assets/fontrendering/image.webp" ).string(), "image contents" ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "bin/assets/fontrendering/image.webp" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-m", "base" } ) );
	ASSERT_TRUE( FileSystem::makeDir( ( temp.path / "bin/unit_tests" ).string(), true ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "mv", "bin/assets", "bin/unit_tests/assets" } ) );

	auto status = git.status( false, temp.path.string() );
	size_t staged = 0;
	size_t untracked = 0;
	for ( const auto& [_, files] : status.files ) {
		for ( const auto& file : files ) {
			if ( file.report.type == Git::GitStatusType::Staged ) {
				++staged;
				EXPECT_STREQ( "bin/unit_tests/assets/fontrendering/image.webp", file.file.c_str() );
			} else if ( file.report.type == Git::GitStatusType::Untracked ) {
				++untracked;
			}
		}
	}
	EXPECT_EQ( 1u, staged );
	EXPECT_EQ( 0u, untracked );
}

UTEST( GitStatus, BinaryRenamesDoNotAppearUntracked ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};

	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "Status Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "status@example.invalid" } ) );

	ASSERT_TRUE( FileSystem::makeDir( ( temp.path / "assets/img" ).string(), true ) );
	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "icon.bin" ).string(),
										std::string( "binary\0icon", 11 ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "assets/img/logo.bin" ).string(),
										std::string( "binary\0logo", 11 ) ) );
	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "source-name.bin" ).string(),
										std::string( "binary\0source", 13 ) ) );

	ASSERT_EQ( EXIT_SUCCESS,
			   run( { "add", "icon.bin", "assets/img/logo.bin", "source-name.bin" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-m", "base" } ) );

	ASSERT_TRUE( FileSystem::makeDir( ( temp.path / "old-site" ).string(), true ) );
	ASSERT_TRUE( FileSystem::makeDir( ( temp.path / "assets/old" ).string(), true ) );

	ASSERT_EQ( EXIT_SUCCESS, run( { "mv", "icon.bin", "old-site/icon.bin" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "mv", "assets/img/logo.bin", "assets/old/logo.bin" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "mv", "source-name.bin", "moved.bin" } ) );

	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "new-binary.bin" ).string(),
										std::string( "binary\0literal", 14 ) ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "new-binary.bin" } ) );

	auto status = git.status( false, temp.path.string() );
	size_t staged = 0;
	size_t untracked = 0;

	for ( const auto& [_, files] : status.files ) {
		for ( const auto& file : files ) {
			if ( file.report.type == Git::GitStatusType::Staged ) {
				++staged;
				EXPECT_TRUE( file.isBinary );
			} else if ( file.report.type == Git::GitStatusType::Untracked ) {
				++untracked;
			}
		}
	}

	EXPECT_EQ( 4u, staged );
	EXPECT_EQ( 0u, untracked );
}

#if EE_PLATFORM != EE_PLATFORM_WIN

UTEST( GitStatus, LiteralRenameSeparatorInBinaryFilenameIsNotMisparsed ) {
	const std::string gitPath = Sys::which( "git" );
	if ( gitPath.empty() )
		UTEST_SKIP( "Git is not installed" );

	GitTempDirectory temp;
	Git git( temp.path.string(), gitPath );
	std::string output;
	auto run = [&]( std::vector<std::string> args ) {
		output.clear();
		return git.git( args, temp.path.string(), output );
	};

	ASSERT_EQ( EXIT_SUCCESS, run( { "init", "-b", "main" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.name", "Status Tester" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "config", "user.email", "status@example.invalid" } ) );

	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "source => name.bin" ).string(),
										std::string( "binary\0source", 13 ) ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "source => name.bin" } ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "commit", "-m", "base" } ) );

	ASSERT_EQ( EXIT_SUCCESS, run( { "mv", "source => name.bin", "moved.bin" } ) );

	ASSERT_TRUE( FileSystem::fileWrite( ( temp.path / "literal => name.bin" ).string(),
										std::string( "binary\0literal", 14 ) ) );
	ASSERT_EQ( EXIT_SUCCESS, run( { "add", "literal => name.bin" } ) );

	auto status = git.status( false, temp.path.string() );
	size_t staged = 0;
	size_t untracked = 0;
	bool foundRename = false;
	bool foundLiteral = false;

	for ( const auto& [_, files] : status.files ) {
		for ( const auto& file : files ) {
			if ( file.report.type == Git::GitStatusType::Staged ) {
				++staged;
				EXPECT_TRUE( file.isBinary );

				if ( file.file == "moved.bin" )
					foundRename = true;
				else if ( file.file == "literal => name.bin" )
					foundLiteral = true;
			} else if ( file.report.type == Git::GitStatusType::Untracked ) {
				++untracked;
			}
		}
	}

	EXPECT_EQ( 2u, staged );
	EXPECT_EQ( 0u, untracked );
	EXPECT_TRUE( foundRename );
	EXPECT_TRUE( foundLiteral );
}

#endif
