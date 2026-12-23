#include "utest.h"
#include <eepp/system/luapattern.hpp>
#include <eepp/system/regex.hpp>
#include <eepp/ui/doc/textdocument.hpp>

#include <atomic>
#include <string>
#include <thread>

using namespace EE::System;
using namespace EE::UI::Doc;

UTEST( RegEx, basicTest ) {
	RegEx regex( "\\d+" );
	std::string testStr = "The number is 42.";
	PatternMatcher::Range matches[10];
	regex.matches( testStr, matches );
	EXPECT_EQ( regex.isValid(), true );
	EXPECT_EQ( regex.getNumMatches(), 1ul );
	for ( size_t i = 0; i < regex.getNumMatches(); ++i ) {
		int start = matches[i].start;
		int end = matches[i].end;
		EXPECT_EQ( start, 14 );
		EXPECT_EQ( end, 16 );
	}
	RegExCache::destroySingleton();
}

UTEST( RegEx, cacheHit ) {
	for ( auto i = 0; i < 100; i++ ) {
		RegEx regex( "\\d+" );
		std::string testStr = "The number is 42.";
		PatternMatcher::Range matches[10];
		regex.matches( testStr, matches );
		EXPECT_EQ( regex.isValid(), true );
		EXPECT_EQ( regex.getNumMatches(), 1ul );
		for ( size_t i = 0; i < regex.getNumMatches(); ++i ) {
			int start = matches[i].start;
			int end = matches[i].end;
			EXPECT_EQ( start, 14 );
			EXPECT_EQ( end, 16 );
		}
	}
	RegExCache::destroySingleton();
}

UTEST( RegEx, cacheIsBounded ) {
	// The cache is bounded and evicts the least recently used pattern. A pattern it drops has to
	// stay valid for the RegEx still using it: patterns are shared with the cache, never borrowed.
	RegExCache::destroySingleton();
	const Uint32 options = RegEx::Options::Utf | RegEx::Options::AllowFallback;
	const std::string subject( "evictme" );
	RegEx evicted( subject, options );
	EXPECT_TRUE( evicted.matches( subject ) );
	EXPECT_TRUE( RegExCache::instance()->find( subject, options ) != nullptr );

	// Filling the bound with placeholders is far cheaper than compiling that many patterns. The
	// no-op deleter is safe because these are not engine patterns.
	auto placeholder = std::shared_ptr<void>( reinterpret_cast<void*>( 1 ), []( void* ) {} );
	auto insert = [&]( const std::string& key ) {
		RegExCache::instance()->insert( key, options, placeholder );
	};
	for ( size_t i = 0; i < RegExCache::MaxCachedPatterns; ++i )
		insert( "placeholder" + std::to_string( i ) );

	EXPECT_TRUE( RegExCache::instance()->size() <= RegExCache::MaxCachedPatterns );
	EXPECT_TRUE( RegExCache::instance()->find( subject, options ) == nullptr );
	EXPECT_TRUE( evicted.matches( subject ) );
	EXPECT_EQ( evicted.getNumMatches(), 1ul );

	// `touched` goes in first, so it is the least recently used entry once the cache fills again.
	// The lookup promotes it, which means the insert that follows has to drop `filler0` instead.
	const std::string touched = "touched";
	insert( touched );
	for ( size_t i = 0; i < RegExCache::MaxCachedPatterns - 1; ++i )
		insert( "filler" + std::to_string( i ) );
	EXPECT_TRUE( RegExCache::instance()->find( touched, options ) != nullptr );
	insert( "extra" );
	EXPECT_TRUE( RegExCache::instance()->find( touched, options ) != nullptr );
	EXPECT_TRUE( RegExCache::instance()->find( "filler0", options ) == nullptr );

	RegExCache::destroySingleton();
}

UTEST( RegEx, captures ) {
	RegEx regex( "(\\d+) and (\\d+)" );
	EXPECT_EQ( regex.getCaptureCount(), 2 );
	std::string testStr = "The number is 42 and 23.";
	PatternMatcher::Range matches[10];
	regex.matches( testStr, matches );
	ASSERT_EQ( regex.isValid(), true );
	ASSERT_EQ( regex.getNumMatches(), 3ul );
	EXPECT_EQ( matches[0].start, 14 );
	EXPECT_EQ( matches[0].end, 23 );
	EXPECT_EQ( matches[1].start, 14 );
	EXPECT_EQ( matches[1].end, 16 );
	EXPECT_EQ( matches[2].start, 21 );
	EXPECT_EQ( matches[2].end, 23 );
	RegExCache::destroySingleton();
}

UTEST( PatternMatcher, matchIterationAndGroups ) {
	RegEx regex( "(\\d+)" );
	std::string text = "12, 345";
	auto match = regex.gmatch( text );

	ASSERT_TRUE( match.matches() );
	EXPECT_TRUE( match.group( 0 ) == "12" );
	EXPECT_TRUE( match.group( 1 ) == "12" );

	match.next();
	ASSERT_TRUE( match.matches() );
	EXPECT_TRUE( match.group( 0 ) == "345" );
	EXPECT_TRUE( match.group( 1 ) == "345" );

	match.next();
	EXPECT_FALSE( match.matches() );
	RegExCache::destroySingleton();
}

UTEST( PatternMatcher, matchCopyAndAssignment ) {
	RegEx regex( "(\\d+)" );
	std::string text = "value 42";
	auto match = regex.gmatch( text );
	ASSERT_TRUE( match.matches() );

	auto copy = match;
	EXPECT_TRUE( copy.group( 0 ) == "42" );
	EXPECT_TRUE( copy.group( 1 ) == "42" );

	std::string otherText = "no match";
	auto assigned = regex.gmatch( otherText );
	assigned = match;
	EXPECT_TRUE( assigned.group( 0 ) == "42" );
	EXPECT_TRUE( assigned.group( 1 ) == "42" );
	RegExCache::destroySingleton();
}

UTEST( PatternMatcher, matchOwnsTemporaryPattern ) {
	std::string text = "value 42";
	auto match = RegEx( "(\\d+)" ).gmatch( text );

	ASSERT_TRUE( match.matches() );
	EXPECT_TRUE( match.group( 0 ) == "42" );
	EXPECT_TRUE( match.group( 1 ) == "42" );
	RegExCache::destroySingleton();
}

UTEST( RegEx, TextDocument ) {
	TextDocument doc;
	doc.textInput( "This number is 42.\nThe number is 23.\n" );
	auto res = doc.findAll( "\\d+", true, false, TextDocument::FindReplaceType::RegEx );
	ASSERT_EQ( res.size(), 2ul );
	if ( res.size() == 2ul ) {
		EXPECT_EQ( res[0].isValid(), true );
		EXPECT_TRUE( res[0].result == TextRange( { 0, 15 }, { 0, 17 } ) );
		EXPECT_EQ( res[1].isValid(), true );
		EXPECT_TRUE( res[1].result == TextRange( { 1, 14 }, { 1, 16 } ) );
	}
	RegExCache::destroySingleton();
}

UTEST( LuaPattern, basicTest ) {
	LuaPattern regex( "%d+" );
	std::string testStr = "The number is 42.";
	PatternMatcher::Range matches[10];
	regex.matches( testStr, matches );
	EXPECT_EQ( regex.getNumMatches(), 1ul );
	for ( size_t i = 0; i < regex.getNumMatches(); ++i ) {
		int start = matches[i].start;
		int end = matches[i].end;
		EXPECT_EQ( start, 14 );
		EXPECT_EQ( end, 16 );
	}
	RegExCache::destroySingleton();
}

UTEST( RegExEngines, basicTest ) {
	std::string testStr = "                ,(render-posts a-blog)))))\n";
	RegEx regexPCRE2( "(?<=\\))", RegEx::Options::Utf );
	RegEx regexOniguruma( "(?<=\\))", RegEx::Options::Utf | RegEx::Options::UseOniguruma );
	PatternMatcher::Range matchesPCRE2[10];
	PatternMatcher::Range matchesOniguruma[10];
	regexPCRE2.matches( testStr, matchesPCRE2, 38 );
	regexOniguruma.matches( testStr, matchesOniguruma, 38 );
	EXPECT_EQ( 38, matchesPCRE2[0].start );
	EXPECT_EQ( 38, matchesPCRE2[0].end );
	EXPECT_EQ( 38, matchesOniguruma[0].start );
	EXPECT_EQ( 38, matchesOniguruma[0].end );
	RegExCache::destroySingleton();
}

UTEST( RegExEngines, uncachedPatternIsFreedByItsOwnEngine ) {
	// A pattern compiled by Oniguruma has to be released with onig_free(). Releasing it with
	// pcre2_code_free() corrupted the heap and crashed this test binary, so every compiled pattern
	// carries the deallocator of the engine that produced it, cached or not.
	{
		RegEx oniguruma( "a+", RegEx::Options::Utf | RegEx::Options::UseOniguruma, false );
		EXPECT_EQ( oniguruma.isValid(), true );
		EXPECT_EQ( oniguruma.matches( std::string( "aaa" ) ), true );
	}

	{
		RegEx pcre2( "a+", RegEx::Options::Utf | RegEx::Options::AllowFallback, false );
		EXPECT_EQ( pcre2.isValid(), true );
		EXPECT_EQ( pcre2.matches( std::string( "aaa" ) ), true );
	}

	RegExCache::destroySingleton();
}

UTEST( RegEx, reusableSubjectPreservesByteOffsetsAndCaptures ) {
	std::string text( 5000, 'x' );
	text += "\xC3\xA9!";
	const RegEx::MatchSubject subject( text );
	RegEx regex( R"((?<=x)(\x{e9}))", RegEx::Options::Utf | RegEx::Options::Anchored );
	PatternMatcher::Range matches[4];
	ASSERT_TRUE( regex.matches( subject, matches, 5000 ) );
	EXPECT_EQ( regex.getNumMatches(), 2ul );
	EXPECT_EQ( matches[0].start, 5000 );
	EXPECT_EQ( matches[1].end, 5002 );

	EXPECT_FALSE( regex.matches( subject, matches, 5001 ) );
	EXPECT_EQ( regex.getNumMatches(), 0ul );
	EXPECT_FALSE( regex.matches( subject, matches, -1 ) );
	EXPECT_FALSE( regex.matches( subject, matches, 5004 ) );
	EXPECT_TRUE( regex.matches( subject, matches, 5000 ) );

	RegEx atEnd( R"(\z)", RegEx::Options::Utf );
	EXPECT_TRUE( atEnd.matches( subject, matches, 5003 ) );
	EXPECT_EQ( matches[0].start, 5003 );
}

UTEST( RegEx, reusableSubjectPreservesInvalidUtf8AndOnigurumaBehavior ) {
	std::string text( 5000, 'x' );
	text += "\xED\xA0\x80"; // Invalid UTF-8 encoding of a surrogate.
	text += "end";
	const RegEx::MatchSubject subject( text );
	RegEx regex( "end", RegEx::Options::Utf | RegEx::Options::Anchored );
	PatternMatcher::Range checked[4], reused[4];
	EXPECT_FALSE( regex.matches( subject, reused, 5000 ) );
	const bool expected = regex.matches( text, checked, 5003 );
	EXPECT_EQ( regex.matches( subject, reused, 5003 ), expected );
	if ( expected ) {
		EXPECT_EQ( checked[0].start, reused[0].start );
		EXPECT_EQ( checked[0].end, reused[0].end );
	}

	const std::string valid( 5000, 'a' );
	const RegEx::MatchSubject validSubject( valid );
	RegEx onig( "a+", RegEx::Options::Utf | RegEx::Options::UseOniguruma );
	ASSERT_TRUE( onig.matches( validSubject, reused, 4998 ) );
	EXPECT_EQ( reused[0].start, 4998 );
	EXPECT_EQ( reused[0].end, 5000 );
}

UTEST( RegEx, threadMatchDataServesPatternsOfAnyCaptureCount ) {
	// Match data belongs to the thread: a pattern with more captures than it holds grows it, and
	// a smaller pattern matched after it, or between two matches of it, still reports its own.
	constexpr int Captures = 40;
	std::string many;
	for ( int i = 0; i < Captures; ++i )
		many += "(a)";
	const std::string subject( Captures, 'a' );
	for ( Uint32 engine : { 0u, static_cast<Uint32>( RegEx::Options::UseOniguruma ) } ) {
		RegEx big( many, RegEx::Options::Utf | engine );
		RegEx small( "(a)(a)", RegEx::Options::Utf | engine );
		PatternMatcher::Range matches[Captures + 1];
		for ( int round = 0; round < 2; ++round ) {
			ASSERT_TRUE( small.matches( subject, matches ) );
			EXPECT_EQ( small.getNumMatches(), 3ul );
			EXPECT_EQ( matches[2].start, 1 );
			EXPECT_EQ( matches[2].end, 2 );
			ASSERT_TRUE( big.matches( subject, matches ) );
			ASSERT_EQ( big.getNumMatches(), static_cast<size_t>( Captures + 1 ) );
			for ( int i = 1; i <= Captures; ++i ) {
				EXPECT_EQ( matches[i].start, i - 1 );
				EXPECT_EQ( matches[i].end, i );
			}
		}
	}
	RegExCache::destroySingleton();
}

UTEST( RegEx, threadsMatchConcurrentlyWithTheirOwnMatchData ) {
	std::atomic<int> failures{ 0 };
	const auto work = [&]( const char* pattern, const std::string& subject, int start, int end ) {
		for ( int i = 0; i < 500; ++i ) {
			RegEx regex( pattern );
			PatternMatcher::Range matches[4];
			if ( !regex.matches( subject, matches ) || matches[1].start != start ||
				 matches[1].end != end )
				++failures;
		}
	};
	std::thread first( work, "x(\\d+)", std::string( "x12345" ), 1, 6 );
	std::thread second( work, "([a-z]+)!", std::string( "hello!" ), 0, 5 );
	first.join();
	second.join();
	EXPECT_EQ( failures.load(), 0 );
	RegExCache::destroySingleton();
}
