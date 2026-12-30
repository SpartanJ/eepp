#include "scopedenvironmentvariable.hpp"
#include "utest.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <eepp/core/string.hpp>
#include <eepp/core/utf.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostreamstring.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/sha256.hpp>
#include <eepp/system/sys.hpp>
#include <filesystem>
#include <limits>
#include <string_view>
#include <vector>

using namespace std::literals;

using namespace EE;
using namespace EE::System;

namespace {

class ScopedTestDirectory {
  public:
	explicit ScopedTestDirectory( std::filesystem::path path ) : mPath( std::move( path ) ) {}

	~ScopedTestDirectory() { FileSystem::dirRemoveAll( mPath.string() ); }

  private:
	std::filesystem::path mPath;
};

} // namespace

UTEST( String, icompare ) {
	EXPECT_EQ( 0, String::icompare( "Readme.MD", "readme.md" ) );
	EXPECT_TRUE( String::icompare( "alpha", "Beta" ) < 0 );
	EXPECT_TRUE( String::icompare( "Beta", "alpha" ) > 0 );
	EXPECT_TRUE( String::icompare( "abc", "ABCD" ) < 0 );
	EXPECT_TRUE( String::icompare( "", "a" ) < 0 );
	// Bytes above ASCII compare unsigned, as std::string::compare does.
	EXPECT_TRUE( String::icompare( "z", "\xC3\xA1" ) < 0 );
}

UTEST( String, naturalCompare ) {
	const struct {
		std::string_view first;
		std::string_view second;
		int order;
	} cases[] = {
		{ "", "", 0 },
		{ "", "0", -1 },
		{ "file2", "file10", -1 },
		{ "file10", "file2", 1 },
		{ "file002", "file2", 0 },
		{ "file000", "file0", 0 },
		{ "file0", "file", 1 },
		{ "file02a", "file2b", -1 },
		{ "v1.2.12", "v1.10.1", -1 },
		{ "x999999999999999999999999999999", "x1000000000000000000000000000000", -1 },
		{ "x999999999999999999999999999998", "x999999999999999999999999999999", -1 },
		{ "A2", "a2", -1 },
		{ "z", "\xC3\xA1", -1 },
		{ "a\0b2"sv, "a\0b10"sv, -1 },
	};
	for ( const auto& item : cases ) {
		int actual = String::naturalCompare( item.first, item.second );
		EXPECT_EQ( item.order, ( actual > 0 ) - ( actual < 0 ) );
	}
	EXPECT_EQ( 0, String::naturalCompare( "FILE002", "file2", false ) );
	EXPECT_TRUE( String::naturalCompare( "File2", "file10", false ) < 0 );
	// Equivalent padding and case must not break the ordering contract of std::sort.
	const std::string_view values[] = { "",	   "0",	   "000", "a",	 "A0",	"a00",	"a01",	"A1",
										"a1a", "a01b", "a2",  "a10", "a2a", "a2.1", "a2.10" };
	for ( auto a : values ) {
		for ( auto b : values ) {
			int ab = String::naturalCompare( a, b, false );
			int ba = String::naturalCompare( b, a, false );
			EXPECT_EQ( ( ab > 0 ) - ( ab < 0 ), ( ba < 0 ) - ( ba > 0 ) );
			for ( auto c : values ) {
				int bc = String::naturalCompare( b, c, false );
				if ( ab <= 0 && bc <= 0 )
					EXPECT_TRUE( String::naturalCompare( a, c, false ) <= 0 );
			}
		}
	}
}

UTEST( String, countLines ) {
	EXPECT_EQ( static_cast<size_t>( 0 ), String::countLines( "" ) );
	EXPECT_EQ( static_cast<size_t>( 1 ), String::countLines( "A" ) );
	EXPECT_EQ( static_cast<size_t>( 2 ), String::countLines( "A\n" ) );
	EXPECT_EQ( static_cast<size_t>( 2 ), String::countLines( "A\nB" ) );
	EXPECT_EQ( static_cast<size_t>( 3 ), String::countLines( "A\nB\n" ) );
	EXPECT_EQ( static_cast<size_t>( 2 ), String::countLines( "\n" ) );
	EXPECT_EQ( static_cast<size_t>( 3 ), String::countLines( "\n\n" ) );
}

UTEST( String, fromStringView ) {
	const std::string values = "1234.5px";
	Float floatValue = 0;
	EXPECT_TRUE( String::fromString( floatValue, std::string_view( values ).substr( 0, 6 ) ) );
	EXPECT_NEAR( 1234.5f, floatValue, 0.0001f );
	EXPECT_FALSE( String::fromString( floatValue, std::string_view( values ) ) );

	Int32 intValue = 0;
	EXPECT_TRUE( String::fromString( intValue, std::string_view( values ).substr( 0, 4 ) ) );
	EXPECT_EQ( 1234, intValue );
}

UTEST( String, isNumberStringView ) {
	const std::string label = "DP-1 2560";
	EXPECT_TRUE( String::isNumber( std::string_view( label ).substr( 5 ) ) );
	EXPECT_FALSE( String::isNumber( std::string_view( label ) ) );
	EXPECT_TRUE( String::isNumber( std::string_view( "1.5" ), true ) );
	EXPECT_FALSE( String::isNumber( std::string_view( "1.5" ) ) );
	EXPECT_TRUE( String::isNumber( std::string_view( "1e3" ), false, true ) );
	// Literals stay unambiguous between the std::string and std::string_view overloads.
	EXPECT_TRUE( String::isNumber( "123" ) );
	EXPECT_FALSE( String::isNumber( "12a" ) );
}

UTEST( String, md5StringViewHashesBytes ) {
	// A view must hash its UTF-8 bytes like std::string, not convert to a UTF-32 String.
	const std::string text = "Dell U2720Q \xC3\xA9";
	EXPECT_STDSTREQ( MD5::fromString( text ).toHexString(),
					 MD5::fromString( std::string_view( text ) ).toHexString() );
	EXPECT_STDSTREQ( MD5::fromString( std::string( "Dell" ) ).toHexString(),
					 MD5::fromString( std::string_view( text ).substr( 0, 4 ) ).toHexString() );
	// A default-constructed view has a null pointer and hashes as empty input.
	EXPECT_STDSTREQ( MD5::fromString( std::string_view{} ).toHexString(),
					 "d41d8cd98f00b204e9800998ecf8427e" );
}

UTEST( MD5, distinguishesFailedReadsFromEmptyInput ) {
	const auto temp = FileSystem::createTempDirectory( "md5-test-" );
	ASSERT_FALSE( temp.empty() );
	ScopedTestDirectory cleanup( temp );
	const auto path = ( std::filesystem::path( temp ) / "data" ).string();
	const auto missing = MD5::fromFile( path );
	EXPECT_FALSE( missing.valid );
	EXPECT_TRUE( missing.toHexString().empty() );
	EXPECT_FALSE( MD5::fromMemory( nullptr, 1 ).valid );

	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view{} ) );
	const auto empty = MD5::fromFile( path );
	EXPECT_TRUE( empty.valid );
	EXPECT_TRUE( empty != missing );
	EXPECT_STDSTREQ( empty.toHexString(), "d41d8cd98f00b204e9800998ecf8427e" );

	class ShortReadStream : public IOStreamString {
	  public:
		ios_size read( char* data, ios_size size ) override {
			const auto available = IOStreamString::getSize() - tell();
			return IOStreamString::read( data, std::min<ios_size>( { size, available, 2 } ) );
		}

		ios_size getSize() override { return promisedSize; }

		ios_size promisedSize{ 3 };
	} stream;
	stream.write( std::string( "abc" ) );
	const auto digest = MD5::fromStream( stream );
	EXPECT_TRUE( digest.valid );
	EXPECT_STDSTREQ( digest.toHexString(), "900150983cd24fb0d6963f7d28e17f72" );
	stream.promisedSize = 4;
	EXPECT_FALSE( MD5::fromStream( stream ).valid );
}

UTEST( SHA256, stringResultsAndIncrementalHash ) {
	constexpr auto expected = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
	const auto hash = SHA256::fromString( "abc" );
	EXPECT_TRUE( hash.valid );
	EXPECT_STDSTREQ( hash.toHexString().data(), expected );
	EXPECT_STDSTREQ( SHA256::fromString( std::string_view{} ).toHexString().data(),
					 "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" );
	EXPECT_STDSTREQ( SHA256::fromString( "a\0\xc3\xa9"sv ).toHexString().data(),
					 "e7308e4f6aa65075aa49a043ed17c0d14b719ea2a57c53b590cdb602808f2e03" );
	EXPECT_TRUE( SHA256::fromString( String::fromUtf8( "\xc3\xa9"sv ) ) ==
				 SHA256::fromString( "\xc3\xa9"sv ) );

	SHA256::Context ctx;
	SHA256::init( ctx );
	SHA256::update( ctx, "a", 1 );
	SHA256::update( ctx, nullptr, 0 );
	SHA256::update( ctx, "bc", 2 );
	EXPECT_TRUE( SHA256::result( ctx ) == hash );
	EXPECT_FALSE( SHA256::result( ctx ).valid );

	SHA256::init( ctx );
	SHA256::update( ctx, "abc", 3 );
	SHA256::Digest digest;
	EXPECT_TRUE( SHA256::final( digest, ctx ) );
	EXPECT_STDSTREQ( SHA256::hexDigest( digest ).data(), expected );
}

UTEST( SHA256, streamAndFileHashAllBytes ) {
	std::string data( 10000, 'a' );
	constexpr auto expected = "27dd1f61b867b6a0f6e9d8a41c43231de52107e53ae424de8f847b821db4b711";
	IOStreamString stream;
	stream.write( data );
	EXPECT_STDSTREQ( SHA256::fromStream( stream ).toHexString().data(), expected );

	const auto temp = FileSystem::createTempDirectory( "sha256-test-" );
	ASSERT_FALSE( temp.empty() );
	ScopedTestDirectory cleanup( temp );
	const auto path = ( std::filesystem::path( temp ) / "data" ).string();
	EXPECT_FALSE( SHA256::fromFile( path ).valid );
	ASSERT_TRUE( FileSystem::fileWrite( path, std::string_view( data ) ) );
	EXPECT_STDSTREQ( SHA256::fromFile( path ).toHexString().data(), expected );
}

UTEST( String, numberClean ) {
	const struct {
		std::string_view input;
		std::string_view expected;
	} cases[] = {
		{ "", "" },
		{ "0", "0" },
		{ "000", "000" },
		{ "140", "140" },
		{ "1000", "1000" },
		{ "-140", "-140" },
		{ "0.000", "0" },
		{ "-0.000", "-0" },
		{ "140.000", "140" },
		{ "140.", "140" },
		{ "140.0500", "140.05" },
		{ "0.00100", "0.001" },
		{ "1.25", "1.25" },
		{ "1e+20", "1e+20" },
		{ "1e-10", "1e-10" },
		{ "1.25e+20", "1.25e+20" },
		{ "1.2500E-10", "1.2500E-10" },
	};
	for ( const auto& testCase : cases ) {
		EXPECT_TRUE( String::numberClean( testCase.input ) == testCase.expected );
		const std::string input( testCase.input );
		EXPECT_STDSTREQ( String::numberClean( input ), std::string( testCase.expected ) );
		std::string inPlace( input );
		String::numberCleanInPlace( inPlace );
		EXPECT_STDSTREQ( inPlace, std::string( testCase.expected ) );
	}

	EXPECT_STDSTREQ( String::fromDouble( 140.0, "", "", 0 ), "140" );
	EXPECT_STDSTREQ( String::fromFloat( 140.f, "", "", 0 ), "140" );
	EXPECT_STDSTREQ( String::fromFloat( 0.f, "px" ), "0px" );
	EXPECT_STDSTREQ( String::fromFloat( -0.f, "px" ), "-0px" );
	EXPECT_STDSTREQ( String::fromFloat( -999999.f, "dp", "<" ), "<-999999dp" );
	EXPECT_STDSTREQ( String::fromFloat( 1000000.f, "dp" ), "1000000dp" );
	EXPECT_STDSTREQ( String::fromFloat( 7.5f, "dp" ), "7.5dp" );
	EXPECT_STDSTREQ( String::fromFloat( 7.5f, "dp", "", 0 ), "8dp" );
}

UTEST( String, trim ) {
	// Separators are removed from both ends and interior ones are kept.
	EXPECT_TRUE( String::trim( std::string( "abc" ) ) == std::string( "abc" ) );
	EXPECT_TRUE( String::trim( std::string( "  a  " ) ) == std::string( "a" ) );
	// The char overload trims only that character, so tab and newline survive it; the
	// string_view overload takes a whole separator set.
	EXPECT_TRUE( String::trim( std::string( "\t a b \n" ) ) == std::string( "\t a b \n" ) );
	EXPECT_TRUE( String::trim( std::string( "  a  " ), ' ' ) == std::string( "a" ) );
	EXPECT_TRUE( String::trim( std::string( "xxbxx" ), 'x' ) == std::string( "b" ) );
	EXPECT_TRUE( String::trim( std::string( "\t\r\n a \t\r\n" ), std::string_view( " \t\r\n" ) ) ==
				 std::string( "a" ) );

	// A string made only of separators has nothing left once trimmed. It used to come back as a
	// shorter string of separators instead of as an empty one.
	EXPECT_TRUE( String::trim( std::string() ).empty() );
	EXPECT_TRUE( String::trim( std::string( " " ) ).empty() );
	EXPECT_TRUE( String::trim( std::string( "  " ) ).empty() );
	EXPECT_TRUE( String::trim( std::string( "        " ) ).empty() );
	EXPECT_TRUE( String::trim( std::string( "xxxx" ), 'x' ).empty() );
	EXPECT_TRUE( String::trim( std::string( "\t\r\n " ), std::string_view( " \t\r\n" ) ).empty() );

	std::string inPlace = "   ";
	String::trimInPlace( inPlace, ' ' );
	EXPECT_TRUE( inPlace.empty() );
	inPlace = "  a  ";
	String::trimInPlace( inPlace, ' ' );
	EXPECT_TRUE( inPlace == std::string( "a" ) );

	// The view overloads must report the trimmed range, not a truncated one.
	EXPECT_TRUE( String::trim( std::string_view() ).empty() );
	EXPECT_TRUE( String::trim( std::string_view( "     " ) ).empty() );
	EXPECT_TRUE( String::trim( std::string_view( "  a  " ) ) == std::string_view( "a" ) );
	EXPECT_TRUE( String::trim( std::string_view( "xx" ), std::string_view( "x" ) ).empty() );
	EXPECT_TRUE( String::trim( std::string_view( "xxa xx" ), std::string_view( "x " ) ) ==
				 std::string_view( "a" ) );

	// The UTF-32 overloads are separate implementations and had the same defect.
	EXPECT_TRUE( String::trim( String() ).empty() );
	EXPECT_TRUE( String::trim( String( "   " ) ).empty() );
	EXPECT_TRUE( String::trim( String( "  a  " ) ) == String( "a" ) );
	EXPECT_TRUE( String::trim( String( "xxx" ), std::string_view( "x" ) ).empty() );
	EXPECT_TRUE( String::trim( String( "  a  " ), std::string_view( " " ) ) == String( "a" ) );
	EXPECT_TRUE( String::trim( String::View( U"   " ) ).empty() );
	EXPECT_TRUE( String::trim( String::View( U"  a  " ) ) == String::View( U"a" ) );
	EXPECT_TRUE( String::trim( String::View( U"  " ), String::View( U" " ) ).empty() );
	EXPECT_TRUE( String::trim( String::View( U"  a  " ), String::View( U" " ) ) ==
				 String::View( U"a" ) );
}

UTEST( String, lTrimAndRTrim ) {
	// Only the requested side is removed and interior separators are kept.
	EXPECT_TRUE( String::lTrim( std::string( "  a  " ) ) == std::string( "a  " ) );
	EXPECT_TRUE( String::rTrim( std::string( "  a  " ) ) == std::string( "  a" ) );
	EXPECT_TRUE( String::lTrim( std::string( "abc" ) ) == std::string( "abc" ) );
	EXPECT_TRUE( String::rTrim( std::string( "abc" ) ) == std::string( "abc" ) );
	EXPECT_TRUE( String::lTrim( std::string( "xxa" ), 'x' ) == std::string( "a" ) );
	EXPECT_TRUE( String::rTrim( std::string( "axx" ), 'x' ) == std::string( "a" ) );
	EXPECT_TRUE( String::lTrim( std::string( "\t a " ), std::string_view( " \t" ) ) ==
				 std::string( "a " ) );

	// A string made only of separators has nothing left, as in trim().
	EXPECT_TRUE( String::lTrim( std::string() ).empty() );
	EXPECT_TRUE( String::rTrim( std::string() ).empty() );
	EXPECT_TRUE( String::lTrim( std::string( "   " ) ).empty() );
	EXPECT_TRUE( String::rTrim( std::string( "   " ) ).empty() );
	EXPECT_TRUE( String::lTrim( std::string( "xxxx" ), 'x' ).empty() );
	EXPECT_TRUE( String::rTrim( std::string( "xxxx" ), 'x' ).empty() );
	EXPECT_TRUE( String::lTrim( std::string( " \t\n " ), std::string_view( " \t\n" ) ).empty() );
	EXPECT_TRUE( String::rTrim( std::string( " \t\n " ), std::string_view( " \t\n" ) ).empty() );
	EXPECT_TRUE( String::lTrim( std::string_view( "   " ) ).empty() );
	EXPECT_TRUE( String::rTrim( std::string_view( "   " ) ).empty() );

	// The UTF-32 overloads are separate implementations.
	EXPECT_TRUE( String::lTrim( String( "   " ) ).empty() );
	EXPECT_TRUE( String::rTrim( String( "   " ) ).empty() );
	EXPECT_TRUE( String::lTrim( String( "  a  " ) ) == String( "a  " ) );
	EXPECT_TRUE( String::rTrim( String( "  a  " ) ) == String( "  a" ) );
	EXPECT_TRUE( String::lTrim( String::View( U"   " ) ).empty() );
	EXPECT_TRUE( String::rTrim( String::View( U"   " ) ).empty() );
	EXPECT_TRUE( String::lTrim( String::View( U"  a  " ) ) == String::View( U"a  " ) );
	EXPECT_TRUE( String::rTrim( String::View( U"  a  " ) ) == String::View( U"  a" ) );

	// Trimming one side and then the other is what trim() does in one step.
	EXPECT_TRUE( String::rTrim( String::lTrim( std::string( "  a b  " ) ) ) ==
				 String::trim( std::string( "  a b  " ) ) );
}

UTEST( String, readBySeparator ) {
	auto collect = []( const std::string& input, char sep ) {
		std::vector<std::string> chunks;
		String::readBySeparator(
			input, [&]( std::string_view chunk ) { chunks.emplace_back( chunk ); }, sep );
		return chunks;
	};

	// An empty buffer holds no chunks, so the callback is not handed a spurious empty one.
	EXPECT_TRUE( collect( std::string(), '\n' ).empty() );

	// A buffer without a separator is a single chunk.
	{
		auto chunks = collect( "abc", '\n' );
		EXPECT_EQ( chunks.size(), 1ul );
		EXPECT_TRUE( chunks[0] == std::string( "abc" ) );
	}

	// A trailing separator does not add an empty chunk.
	{
		auto chunks = collect( "a\n", '\n' );
		EXPECT_EQ( chunks.size(), 1ul );
		EXPECT_TRUE( chunks[0] == std::string( "a" ) );
	}

	// Empty lines between separators are preserved, and a lone separator is one empty chunk.
	{
		auto chunks = collect( "a\n\nb", '\n' );
		EXPECT_EQ( chunks.size(), 3ul );
		EXPECT_TRUE( chunks[0] == std::string( "a" ) );
		EXPECT_TRUE( chunks[1].empty() );
		EXPECT_TRUE( chunks[2] == std::string( "b" ) );
	}
	EXPECT_EQ( collect( "\n", '\n' ).size(), 1ul );

	// The separator is configurable.
	{
		auto chunks = collect( "a;b;", ';' );
		EXPECT_EQ( chunks.size(), 2ul );
		EXPECT_TRUE( chunks[0] == std::string( "a" ) );
		EXPECT_TRUE( chunks[1] == std::string( "b" ) );
	}

	// The stoppable variant stops at the first chunk that asks it to, and skips empty buffers.
	{
		int seen = 0;
		String::readBySeparatorStoppable( std::string( "a\nb\nc" ), [&]( std::string_view ) {
			++seen;
			return true;
		} );
		EXPECT_EQ( seen, 1 );

		seen = 0;
		String::readBySeparatorStoppable( std::string(), [&]( std::string_view ) {
			++seen;
			return false;
		} );
		EXPECT_EQ( seen, 0 );
	}
}

UTEST( String, splitCb ) {
	auto split = []( const std::string& input, const std::string& delims,
					 const std::string& preserve = "", const std::string& quote = "\"",
					 bool removeQuotes = false ) {
		std::vector<std::string> tokens;
		String::splitCb(
			[&]( std::string_view token ) {
				tokens.emplace_back( token );
				return true;
			},
			input, delims, preserve, quote, removeQuotes );
		return tokens;
	};

	// Tokens are split on any of the delimiter characters, and empty ones are dropped.
	{
		auto tokens = split( "a,b,c", "," );
		EXPECT_EQ( tokens.size(), 3ul );
		EXPECT_TRUE( tokens[0] == std::string( "a" ) );
		EXPECT_TRUE( tokens[2] == std::string( "c" ) );
	}
	EXPECT_EQ( split( "a,,c", "," ).size(), 2ul );

	// A buffer with no delimiter is one token, an empty buffer yields none.
	EXPECT_EQ( split( "abc", "," ).size(), 1ul );
	EXPECT_TRUE( split( "", "," ).empty() );

	// A quoted token keeps its quotes unless removeQuotes is requested.
	{
		auto kept = split( "\"a\",\"b\"", "," );
		EXPECT_EQ( kept.size(), 2ul );
		EXPECT_TRUE( kept[0] == std::string( "\"a\"" ) );

		auto stripped = split( "\"a\",\"b\"", ",", "", "\"", true );
		EXPECT_EQ( stripped.size(), 2ul );
		EXPECT_TRUE( stripped[0] == std::string( "a" ) );
		EXPECT_TRUE( stripped[1] == std::string( "b" ) );
	}

	// delimsPreserve hands the preserved separator over as a token of its own.
	{
		auto tokens = split( "a;b", "", ";" );
		EXPECT_EQ( tokens.size(), 3ul );
		EXPECT_TRUE( tokens[0] == std::string( "a" ) );
		EXPECT_TRUE( tokens[1] == std::string( ";" ) );
		EXPECT_TRUE( tokens[2] == std::string( "b" ) );
	}

	// Brackets group only when they are part of the quote set, which is what code splitting needs.
	EXPECT_EQ( split( "f(a,b),c", "," ).size(), 3ul );
	{
		auto tokens = split( "f(a,b),c", ",", "", "(" );
		EXPECT_EQ( tokens.size(), 2ul );
		EXPECT_TRUE( tokens[0] == std::string( "f(a,b)" ) );
		EXPECT_TRUE( tokens[1] == std::string( "c" ) );
	}
}

UTEST( String, reusableFormattingAndUtf8Assignment ) {
	std::string formatted;
	formatted.reserve( 128 );
	const char* formattedStorage = formatted.data();
	String::formatTo( formatted, "%s: %d", std::string_view{ "line" }, 42 );
	EXPECT_STREQ( "line: 42", formatted.c_str() );
	EXPECT_EQ( formattedStorage, formatted.data() );

	String text;
	text.reserve( 128 );
	const auto* textStorage = text.getString().data();
	text.assignUtf8( "áβ中" );
	const std::string utf8Text = text.toUtf8();
	EXPECT_STREQ( "áβ中", utf8Text.c_str() );
	EXPECT_EQ( textStorage, text.getString().data() );

	std::string reusableUtf8;
	reusableUtf8.reserve( 128 );
	const char* utf8Storage = reusableUtf8.data();
	text.toUtf8( reusableUtf8 );
	EXPECT_STREQ( "áβ中", reusableUtf8.c_str() );
	EXPECT_EQ( utf8Storage, reusableUtf8.data() );
}

UTEST( String, acceleratedUtf8Conversion ) {
	const std::string ascii( 256, 'a' );
	const String asciiText( ascii );
	EXPECT_STDSTREQ( ascii, asciiText.toUtf8() );
	EXPECT_EQ( ascii.size(),
			   String::utf8EncodedLength( asciiText.getString(), TextHints::AllAscii ) );
	std::string asciiOutput;
	String::appendUtf8( asciiText.getString(), asciiOutput, TextHints::AllAscii );
	EXPECT_STDSTREQ( ascii, asciiOutput );

	const std::string unicode = std::string( 64, 'a' ) + "áβ中🙂" + std::string( 64, 'z' );
	const String unicodeText = String::fromUtf8( unicode );
	EXPECT_STDSTREQ( unicode, unicodeText.toUtf8() );
	EXPECT_EQ( unicode.size(), String::utf8EncodedLength( unicodeText.getString() ) );

	std::string appended = "prefix:";
	String::appendUtf8( unicodeText.getString(), appended );
	EXPECT_STDSTREQ( "prefix:" + unicode, appended );

	String::StringType malformed( 64, U'a' );
	malformed.push_back( static_cast<char32_t>( 0x110000 ) );
	malformed.append( 64, U'z' );
	const String malformedText( malformed );
	EXPECT_STDSTREQ( std::string( 64, 'a' ) + std::string( 64, 'z' ), malformedText.toUtf8() );
}

UTEST( String, acceleratedUtf8Decoding ) {
	const std::string ascii( 256, 'a' );
	const String asciiText( ascii );
	EXPECT_EQ( ascii.size(), asciiText.size() );
	EXPECT_STDSTREQ( ascii, asciiText.toUtf8() );

	const std::string unicode = std::string( 64, 'a' ) + "áβ中🙂" + std::string( 64, 'z' );
	String reused;
	reused.assignUtf8( unicode );
	EXPECT_STDSTREQ( unicode, reused.toUtf8() );
	EXPECT_EQ( reused.size(), String::utf8Length( unicode ) );

	const std::string withBom = "\xEF\xBB\xBF" + ascii;
	EXPECT_STDSTREQ( ascii, String( withBom ).toUtf8() );
	reused.assignUtf8( withBom );
	ASSERT_TRUE( !reused.empty() );
	EXPECT_EQ( static_cast<Uint32>( 0xFEFF ), static_cast<Uint32>( reused.front() ) );

	std::string malformed( 64, 'a' );
	malformed.append( "\xF0\x28\x8C\x28", 4 );
	malformed.append( 64, 'z' );
	String::StringType expected;
	Utf8::toUtf32( malformed.begin(), malformed.end(), std::back_inserter( expected ) );
	EXPECT_TRUE( String( malformed ).getString() == expected );
}

UTEST( String, validatedUtf32BufferConversion ) {
	std::array<char32_t, 16> output{};
	const std::string_view input = "A\xC3\xA9\xE7\x95\x8C\xF0\x9F\x9A\x80"sv;
	const auto written = String::tryToUtf32( input, output.data(), output.size() );
	ASSERT_EQ( static_cast<size_t>( 4 ), written );
	EXPECT_TRUE( String::View( output.data(), written ) == U"A\u00E9\u754C\U0001F680" );

	// A tight buffer still fits the decoded codepoints even though it is shorter than the bytes.
	std::array<char32_t, 6> guarded;
	guarded.fill( U'?' );
	EXPECT_EQ( static_cast<size_t>( 4 ), String::tryToUtf32( input, guarded.data() + 1, 4 ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( guarded.front() ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( guarded.back() ) );
	guarded.fill( U'?' );
	EXPECT_EQ( static_cast<size_t>( 0 ), String::tryToUtf32( input, guarded.data() + 1, 3 ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( guarded[0] ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( guarded[4] ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( guarded[5] ) );

	EXPECT_EQ( static_cast<size_t>( 0 ), String::tryToUtf32( {}, nullptr, 0 ) );
	for ( std::string_view malformed : { "\xC0\x80"sv, "\xED\xA0\x80"sv, "\xF4\x90\x80\x80"sv,
										 "\xE7\x95"sv, "\x80"sv, "\xE0\x80\x80"sv } ) {
		EXPECT_EQ( static_cast<size_t>( 0 ),
				   String::tryToUtf32( malformed, output.data(), output.size() ) );
	}
	EXPECT_EQ( static_cast<size_t>( 4 ), String::tryToUtf32( "\xEF\xBB\xBF"
															 "A\0B"sv,
															 output.data(), output.size() ) );
	EXPECT_EQ( static_cast<Uint32>( U'\uFEFF' ), static_cast<Uint32>( output[0] ) );
	EXPECT_EQ( static_cast<Uint32>( U'A' ), static_cast<Uint32>( output[1] ) );
	EXPECT_EQ( static_cast<Uint32>( U'\0' ), static_cast<Uint32>( output[2] ) );
	EXPECT_EQ( static_cast<Uint32>( U'B' ), static_cast<Uint32>( output[3] ) );

	std::array<char, 256> ascii;
	ascii.fill( 'x' );
	std::array<char32_t, 258> largeOutput;
	largeOutput.fill( U'?' );
	EXPECT_EQ( ascii.size(), String::tryToUtf32( { ascii.data(), ascii.size() },
												 largeOutput.data() + 1, ascii.size() ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( largeOutput.front() ) );
	EXPECT_EQ( static_cast<Uint32>( U'?' ), static_cast<Uint32>( largeOutput.back() ) );
	for ( size_t i = 1; i <= ascii.size(); ++i )
		EXPECT_EQ( static_cast<Uint32>( U'x' ), static_cast<Uint32>( largeOutput[i] ) );
}

UTEST( String, byteStringEscapeAndUnescape ) {
	const std::string raw = "line one\r\nline two\t\a\b\f\v";
	const std::string escaped = String::escape( raw );
	EXPECT_STDSTREQ( "line one\\r\\nline two\\t\\a\\b\\f\\v", escaped );
	const std::string unescaped = String::unescape( escaped );
	EXPECT_STDSTREQ( raw, unescaped );
	const std::string quoted = String::unescape( R"(quoted\" slash\\ unknown\q)" );
	EXPECT_STDSTREQ( "quoted\" slash\\ unknown\\q", quoted );

	const std::string utf8Bytes = String::unescape( std::string_view{ R"(\303\261)" } );
	EXPECT_STDSTREQ( "ñ", utf8Bytes );
}

UTEST( FileSystem, fileCountLines ) {
	std::string path = Sys::getTempPath() + "eepp_test_count_lines.txt";
	FileSystem::fileWrite( path, "A\nB\nC" );
	bool isBinary = false;
	EXPECT_EQ( static_cast<size_t>( 3 ), FileSystem::fileCountLines( path, &isBinary ) );
	EXPECT_FALSE( isBinary );

	FileSystem::fileWrite( path, "A\nB\nC\n" );
	EXPECT_EQ( static_cast<size_t>( 4 ), FileSystem::fileCountLines( path, &isBinary ) );
	EXPECT_FALSE( isBinary );

	// Empty file
	FileSystem::fileWrite( path, "" );
	EXPECT_EQ( static_cast<size_t>( 0 ), FileSystem::fileCountLines( path, &isBinary ) );
	EXPECT_FALSE( isBinary );

	// Binary test
	std::string binaryData = "A\n";
	binaryData += '\0';
	binaryData += "B\n";
	FileSystem::fileWrite( path, (const Uint8*)binaryData.data(), (Uint32)binaryData.size() );
	EXPECT_EQ( static_cast<size_t>( 0 ), FileSystem::fileCountLines( path, &isBinary ) );
	EXPECT_TRUE( isBinary );

	FileSystem::fileRemove( path );
}

UTEST( Sys, whichUsesPathAndCustomSearchPaths ) {
	const std::filesystem::path root = std::filesystem::path( Sys::getTempPath() ) /
									   ( "eepp-sys-which-" + std::to_string( Sys::getProcessID() ) +
										 "-" + std::to_string( Sys::getTicks() ) );
	ScopedTestDirectory cleanup( root );
	const std::filesystem::path firstDir = root / "first";
	const std::filesystem::path secondDir = root / "second";
	ASSERT_TRUE( std::filesystem::create_directories( firstDir ) );
	ASSERT_TRUE( std::filesystem::create_directories( secondDir ) );

#if EE_PLATFORM == EE_PLATFORM_WIN
	static constexpr auto EXECUTABLE_NAME = "eepp-which-probe.EXE";
	static constexpr auto LOOKUP_NAME = "eepp-which-probe";
	static constexpr auto PATH_SEPARATOR = ';';
	ScopedEnvironmentVariable pathExt( "PATHEXT", ".COM;.EXE;.BAT;.CMD" );
#else
	static constexpr auto EXECUTABLE_NAME = "eepp-which-probe";
	static constexpr auto LOOKUP_NAME = EXECUTABLE_NAME;
	static constexpr auto PATH_SEPARATOR = ':';
#endif

	const std::filesystem::path firstExecutable = firstDir / EXECUTABLE_NAME;
	const std::filesystem::path secondExecutable = secondDir / EXECUTABLE_NAME;
	ASSERT_TRUE( FileSystem::fileWrite( firstExecutable.string(), "first" ) );
	ASSERT_TRUE( FileSystem::fileWrite( secondExecutable.string(), "second" ) );
#if EE_PLATFORM != EE_PLATFORM_WIN
	std::error_code permissionError;
	const auto executablePermissions = std::filesystem::perms::owner_exec |
									   std::filesystem::perms::group_exec |
									   std::filesystem::perms::others_exec;
	std::filesystem::permissions( firstExecutable, executablePermissions,
								  std::filesystem::perm_options::add, permissionError );
	ASSERT_FALSE( permissionError );
	std::filesystem::permissions( secondExecutable, executablePermissions,
								  std::filesystem::perm_options::add, permissionError );
	ASSERT_FALSE( permissionError );
#endif

	const std::string path = firstDir.string() + PATH_SEPARATOR + secondDir.string();
	ScopedEnvironmentVariable scopedPath( "PATH", path );

	EXPECT_TRUE( Sys::which( LOOKUP_NAME ) == firstExecutable.string() );
	EXPECT_TRUE( Sys::which( firstExecutable.string() ) == firstExecutable.string() );
	EXPECT_TRUE( Sys::which( "eepp-which-missing" ).empty() );

	FileSystem::fileRemove( firstExecutable.string() );
	EXPECT_TRUE( Sys::which( LOOKUP_NAME ) == secondExecutable.string() );

	ScopedEnvironmentVariable emptyPath( "PATH", "" );
	EXPECT_TRUE( Sys::which( LOOKUP_NAME ).empty() );
	EXPECT_TRUE( Sys::which( LOOKUP_NAME, { firstDir.string(), secondDir.string() } ) ==
				 secondExecutable.string() );
}

UTEST( String, isAscii ) {
	// Empty string
	EXPECT_TRUE( String::isAscii( String::View( U"" ) ) );

	// Simple short ASCII string
	String strAscii( "Hello World" );
	EXPECT_TRUE( strAscii.isAscii() );

	// String with non-ASCII at the end
	String strNonAsciiEnd( "Hello world\u0080" );
	EXPECT_FALSE( strNonAsciiEnd.isAscii() );

	// String with non-ASCII at the beginning
	String strNonAsciiBegin( "\u0080Hello world" );
	EXPECT_FALSE( strNonAsciiBegin.isAscii() );

	// String with non-ASCII in the middle
	String strNonAsciiMid( "Hello \u0080 world" );
	EXPECT_FALSE( strNonAsciiMid.isAscii() );

	// Test boundary around 127
	String str127;
	str127 += (String::StringBaseType)127;
	EXPECT_TRUE( str127.isAscii() );

	String str128;
	str128 += (String::StringBaseType)128;
	EXPECT_FALSE( str128.isAscii() );

	// Test SIMD chunk boundaries (assumed 8 elements for AVX2, 4 for NEON)
	// We'll test lengths around 4, 8, 16, 32 to cover various chunk alignments

	// 1. Exact chunks + 0 remainder
	{
		// 32 chars (4x8 AVX2, 8x4 NEON)
		String longAscii( "01234567890123456789012345678901" );
		EXPECT_TRUE( longAscii.isAscii() );

		// 32 chars with invalid at last position 31
		String longNonAscii = longAscii;
		longNonAscii[31] = 129;
		EXPECT_FALSE( longNonAscii.isAscii() );

		// 32 chars with invalid at first position 0
		longNonAscii = longAscii;
		longNonAscii[0] = 129;
		EXPECT_FALSE( longNonAscii.isAscii() );
	}

	// 2. Exact chunks + remainder
	{
		// 33 chars (one element remainder)
		String longAscii( "01234567890123456789012345678901A" );
		EXPECT_TRUE( longAscii.isAscii() );

		// invalid at remainder
		String longNonAscii = longAscii;
		longNonAscii[32] = 130;
		EXPECT_FALSE( longNonAscii.isAscii() );
	}

	// 3. Just below chunk size (7 chars)
	{
		String shortAscii( "0123456" );
		EXPECT_TRUE( shortAscii.isAscii() );

		String shortNonAscii = shortAscii;
		shortNonAscii[6] = 131;
		EXPECT_FALSE( shortNonAscii.isAscii() );
	}

	// Large string verification
	{
		String largeAscii;
		for ( int i = 0; i < 1024; ++i )
			largeAscii += "A";
		EXPECT_TRUE( largeAscii.isAscii() );

		String largeNonAscii = largeAscii;
		largeNonAscii[512] = 200; // fail in the middle
		EXPECT_FALSE( largeNonAscii.isAscii() );
	}
}

UTEST( String, isLatin1 ) {
	// Empty string
	EXPECT_TRUE( String::isLatin1( String::View( U"" ) ) );

	// ASCII is also Latin1
	String strAscii( "Hello World" );
	EXPECT_TRUE( strAscii.isLatin1() );

	// Latin1 characters (128-255)
	String strLatin1;
	strLatin1 += (String::StringBaseType)0xFF; // 255
	EXPECT_TRUE( strLatin1.isLatin1() );

	// Non-Latin1 (>255)
	String strNonLatin1;
	strNonLatin1 += (String::StringBaseType)0x100; // 256
	EXPECT_FALSE( strNonLatin1.isLatin1() );

	// Boundary Check
	String str255;
	str255 += (String::StringBaseType)255;
	EXPECT_TRUE( str255.isLatin1() );

	// Complex string with Latin1 chars
	String complexLatin1 =
		String::fromUtf8( "Héllø Wørld"sv ); // Assuming these are in Latin1 range
	// Note: 'ø' is 0xF8 (248), 'é' is 0xE9 (233). Both in Latin1.
	EXPECT_TRUE( complexLatin1.isLatin1() );

	// Verify SIMD paths for isLatin1 (uses same template logic but limit=255)
	{
		// 32 chars of 255
		String longLatin1( 32, (String::StringBaseType)255 );
		EXPECT_TRUE( longLatin1.isLatin1() );
	}
}

UTEST( String, isAsciiHighBit ) {
	// Test comparison safety (unsigned vs signed issue)
	// 0x80000000 is a very large number, definitely not ASCII.
	// If signed comparison was used, it might be interpreted as negative and thus < 127.
	String strHigh;
	strHigh += (String::StringBaseType)0x80000000;
	EXPECT_FALSE( strHigh.isAscii() );

	String strHigh2;
	strHigh2 += (String::StringBaseType)0xFFFFFFFF;
	EXPECT_FALSE( strHigh2.isAscii() );

	// Mixed with ASCII
	String strMixed = "Hello";
	strMixed += (String::StringBaseType)0x80000000;
	EXPECT_FALSE( strMixed.isAscii() );
}

UTEST( String, isAsciiPatterns ) {
	// Alternating
	String alt;
	for ( int i = 0; i < 100; i++ ) {
		alt += ( i % 2 == 0 ) ? 'a' : (char)128;
	}
	EXPECT_FALSE( alt.isAscii() );

	// Block of invalid in middle of valid
	String block( 100, 'a' );
	for ( int i = 40; i < 60; i++ )
		block[i] = 200;
	EXPECT_FALSE( block.isAscii() );
}

UTEST( String, isLatin1HighBit ) {
	String strHigh;
	strHigh += (String::StringBaseType)0x80000000;
	EXPECT_FALSE( strHigh.isLatin1() );
}

UTEST( String, stripAnsiCodes ) {
	// 1. Basic color codes
	std::string redBold = "\x1B[1;31mHello\x1B[0m";
	String::stripAnsiCodes( redBold );
	EXPECT_STREQ( "Hello", redBold.c_str() );

	// 2. Cursor movement (CSI)
	std::string clearScreen = "\x1B[2JMove";
	String::stripAnsiCodes( clearScreen );
	EXPECT_STREQ( "Move", clearScreen.c_str() );

	// 3. No codes
	std::string plain = "Just text";
	String::stripAnsiCodes( plain );
	EXPECT_STREQ( "Just text", plain.c_str() );

	// 4. Multiple mixed codes
	std::string complex = "A\x1B[32mB\x1B[33mC\x1B[0m";
	String::stripAnsiCodes( complex );
	EXPECT_STREQ( "ABC", complex.c_str() );

	// 5. Code at end
	std::string endCode = "End\x1B[K";
	String::stripAnsiCodes( endCode );
	EXPECT_STREQ( "End", endCode.c_str() );

	// 6. Code at start
	std::string startCode = "\x1B[HStart";
	String::stripAnsiCodes( startCode );
	EXPECT_STREQ( "Start", startCode.c_str() );

	// 7. Long string (trigger SIMD paths)
	std::string longStr;
	std::string expected;
	for ( int i = 0; i < 1000; i++ ) {
		longStr += "a\x1B[31mb";
		expected += "ab";
	}
	String::stripAnsiCodes( longStr );
	EXPECT_STREQ( expected.c_str(), longStr.c_str() );

	// 8. Adjacent codes
	std::string adjacent = "Double\x1B[1m\x1B[31mColor";
	String::stripAnsiCodes( adjacent );
	EXPECT_STREQ( "DoubleColor", adjacent.c_str() );
}

UTEST( String, graphemePropertiesForTerminalClustering ) {
	using Break = String::GraphemeBreakProperty;
	EXPECT_TRUE( String::graphemeBreakProperty( U'a' ) == Break::Other );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x4E16 ) == Break::Other );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x0301 ) == Break::Extend );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x200D ) == Break::ZWJ );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x1F1E6 ) == Break::RegionalIndicator );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x093F ) == Break::SpacingMark );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x0600 ) == Break::Prepend );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x1100 ) == Break::L );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x1161 ) == Break::V );
	EXPECT_TRUE( String::graphemeBreakProperty( 0x11A8 ) == Break::T );
	EXPECT_TRUE( String::graphemeBreakProperty( 0xAC00 ) == Break::LV );
	EXPECT_TRUE( String::graphemeBreakProperty( 0xAC01 ) == Break::LVT );
	EXPECT_TRUE( String::graphemeBreakProperty( U'\n' ) == Break::LF );

	// Emoji that are also Extended_Pictographic report it, and so do text-default pictographs.
	EXPECT_TRUE( String::isExtendedPictographic( 0x1F600 ) );
	EXPECT_TRUE( String::isExtendedPictographic( 0x2764 ) );
	EXPECT_TRUE( String::isExtendedPictographic( 0x00A9 ) );
	EXPECT_FALSE( String::isExtendedPictographic( U'#' ) );
	EXPECT_FALSE( String::isExtendedPictographic( U'a' ) );

	// Keycap and flag bases carry other emoji properties.
	EXPECT_TRUE( String::hasEmojiProperty( U'#' ) );
	EXPECT_TRUE( String::hasEmojiProperty( U'7' ) );
	EXPECT_TRUE( String::hasEmojiProperty( 0x1F1E6 ) );
	EXPECT_TRUE( String::hasEmojiProperty( 0x2764 ) );
	EXPECT_FALSE( String::hasEmojiProperty( U'a' ) );
}

UTEST( String, constantTimeEqualsBytes ) {
	EXPECT_TRUE( String::constantTimeEquals( "", "" ) );
	EXPECT_TRUE( String::constantTimeEquals( "token", "token" ) );
	EXPECT_FALSE( String::constantTimeEquals( "Token", "token" ) );
	EXPECT_FALSE( String::constantTimeEquals( "token", "tokem" ) );
	EXPECT_FALSE( String::constantTimeEquals( "token", "token-long" ) );
	EXPECT_TRUE( String::constantTimeEquals( "a\0b"sv, "a\0b"sv ) );
	EXPECT_FALSE( String::constantTimeEquals( "a\0b"sv, "a\0c"sv ) );
}

UTEST( String, fromDoubleFormatsValuesWiderThanTheStackBuffer ) {
	EXPECT_TRUE( String::fromDouble( 1234.5678 ) == "1234.57" );
	EXPECT_TRUE( String::fromDouble( 1e21, "", "", 17 ) == "1000000000000000000000" );
	EXPECT_TRUE( String::fromDouble( 1e30 ) == "1000000000000000019884624838656" );
	EXPECT_TRUE( String::fromDouble( -1e30 ) == "-1000000000000000019884624838656" );
	const auto largest = String::fromDouble( std::numeric_limits<double>::max(), "", "", 40 );
	EXPECT_EQ( 309u, largest.size() );
	EXPECT_TRUE( largest.starts_with( "179769313486231570814527423731704356798" ) );
	EXPECT_TRUE( String::toShortestString( std::numeric_limits<float>::max() ) ==
				 "3.4028234663852886e+38" );
	EXPECT_EQ( 39u, String::fromFloat( std::numeric_limits<float>::max() ).size() );
}

UTEST( String, fixedFloatingOutputMatchesOnEveryPlatform ) {
	EXPECT_TRUE( String::fromDouble( 1.23456789 ) == "1.23" );
	EXPECT_TRUE( String::fromDouble( 1.23456789, "", "", 4 ) == "1.2346" );
	EXPECT_TRUE( String::fromDouble( 2.5, "", "", 0 ) == "2" );
	EXPECT_TRUE( String::fromDouble( 0.125, "", "", 2 ) == "0.12" );
	EXPECT_TRUE( String::fromDouble( -0.5, "px", "", 3 ) == "-0.5px" );
	EXPECT_TRUE( String::fromFloat( 1.5f ) == "1.5" );
	EXPECT_TRUE( String::toString( 2.5 ) == "2.50" );
	EXPECT_TRUE( String::toString( 1.0f / 3.0f ) == "0.33" );
}

UTEST( String, fixedFloatingPrecisionIsBoundedBeforeConversion ) {
	// 2^32 used to wrap to precision 0 in to_chars while sizing a 4 GiB fallback buffer. Where
	// size_t cannot hold 2^32 (32-bit targets such as WebAssembly), its maximum is oversized too.
	constexpr Uint64 twoTo32 = Uint64( 1 ) << 32;
	constexpr size_t wrapping = twoTo32 <= std::numeric_limits<size_t>::max()
									? static_cast<size_t>( twoTo32 )
									: std::numeric_limits<size_t>::max();
	EXPECT_TRUE( String::fromDouble( 0.1, "", "", wrapping ) ==
				 "0.1000000000000000055511151231257827021181583404541015625" );
	EXPECT_TRUE( String::fromDouble( 1e30, "", "", wrapping ) ==
				 "1000000000000000019884624838656" );
	const auto smallest = String::fromDouble( std::numeric_limits<double>::denorm_min(), "", "",
											  std::numeric_limits<size_t>::max() );
	EXPECT_EQ( 2u + 1074u, smallest.size() );
	EXPECT_TRUE( smallest.starts_with( "0.000" ) );
	EXPECT_TRUE( smallest.ends_with( "625" ) );
	EXPECT_EQ(
		2u + 149u,
		String::fromFloat( std::numeric_limits<float>::denorm_min(), "", "", wrapping ).size() );
}

UTEST( String, equalsUtf8MatchesTheDecodedString ) {
	const std::string bom( "\xEF\xBB\xBF" );
	const std::string longText = std::string( 200, 'a' ) + "\xC3\xB1";
	const std::string samples[] = { "",
									"name",
									"\xC3\xB1"
									"and\xC3\xBA \xE2\x80\xA6 \xF0\x9F\x98\x80",
									bom + "after a bom",
									"bad \xFF"
									" byte",
									"truncated \xE2\x80",
									"\xC0\xAF overlong",
									longText,
									longText + "\xFF" };
	for ( const auto& utf8 : samples ) {
		const String decoded( utf8 );
		EXPECT_TRUE( decoded.equalsUtf8( utf8 ) );
		for ( const auto& other : samples )
			EXPECT_EQ( decoded.equalsUtf8( other ), decoded == String( other ) );
	}
	EXPECT_FALSE( String( "name" ).equalsUtf8( "nam" ) );
	EXPECT_FALSE( String( "nam" ).equalsUtf8( "name" ) );
}

// Comparing with UTF-8 means what comparing with the String of that UTF-8 meant, in both orders.
UTEST( String, comparesWithUtf8AsTheConstructorOfItsTypeDecodesIt ) {
	const std::string samples[] = { "",
									"name",
									"\xC3\xB1"
									"and \xF0\x9F\x98\x80",
									"\xEF\xBB\xBF"
									"bom",
									"bom",
									"bad \xFF"
									" byte" };
	for ( const auto& a : samples ) {
		const String text( a );
		for ( const auto& b : samples ) {
			const std::string_view view( b );
			const bool fromString = text == String( b );
			EXPECT_EQ( text == b, fromString );
			EXPECT_EQ( b == text, fromString );
			EXPECT_EQ( text != b, !fromString );
			EXPECT_EQ( b != text, !fromString );
			EXPECT_EQ( text == view, text == String( view ) );
			EXPECT_EQ( view != text, text != String( view ) );
			EXPECT_EQ( text == b.c_str(), text == String( b.c_str() ) );
			EXPECT_EQ( b.c_str() != text, text != String( b.c_str() ) );
		}
	}
	// Only a C string keeps the byte order mark.
	const String bom( "\xEF\xBB\xBF"
					  "bom" );
	EXPECT_TRUE( String( std::string( "\xEF\xBB\xBF"
									  "bom" ) ) == "bom" );
	EXPECT_FALSE( String( "bom" ) == bom.toUtf8().c_str() );
	EXPECT_TRUE( String( "bom" ) == std::string( "\xEF\xBB\xBF"
												 "bom" ) );
	const char* null = nullptr;
	EXPECT_TRUE( String() == null );
	EXPECT_FALSE( String( "a" ) == null );
}
