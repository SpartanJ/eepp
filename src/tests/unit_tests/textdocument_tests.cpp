#include "utest.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostreamstring.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/textdocument.hpp>
#include <functional>
#include <future>
#include <memory>
#include <thread>
#include <vector>

using namespace EE::UI::Doc;
using namespace EE::System;

UTEST( TextDocument, SelectionBufferPreservesRangesAndReusesCapacity ) {
	TextDocument doc( false );
	doc.textInput( EE::String( U"alpha\nbéta\ngamma" ) );
	doc.resetSelection( TextRanges{
		TextRange{ { 1, 2 }, { 0, 3 } },
		TextRange{ { 1, 3 }, { 1, 3 } },
		TextRange{ { 2, 1 }, { 2, 4 } },
	} );
	EE::String buffer;
	buffer.reserve( 128 );
	const auto capacity = buffer.capacity();

	doc.getAllSelectedTextToBuffer( buffer );
	EXPECT_STDSTREQ( "ha\nbé\namm", buffer.toUtf8() );
	EXPECT_EQ( capacity, buffer.capacity() );

	doc.resetSelection( TextRange{ { 0, 0 }, { 0, 1 } } );
	doc.getAllSelectedTextToBuffer( buffer );
	EXPECT_STDSTREQ( "a", buffer.toUtf8() );
	EXPECT_EQ( capacity, buffer.capacity() );

	doc.resetSelection( TextRange{ { 0, 0 }, { 0, 0 } } );
	doc.getAllSelectedTextToBuffer( buffer );
	EXPECT_TRUE( buffer.empty() );
	EXPECT_EQ( capacity, buffer.capacity() );
}

UTEST( TextDocument, DetectedLineEndingsOverrideTheDefaultForNewDocuments ) {
	for ( const auto initial : { TextFormat::LineEnding::CR, TextFormat::LineEnding::CRLF,
								 TextFormat::LineEnding::LF } ) {
		for ( const std::string ending : { "\n", "\r\n", "\r" } ) {
			const std::string input = "first" + ending + "second" + ending;
			TextDocument document( false );
			document.setLineEnding( initial );
			ASSERT_TRUE(
				document.loadFromMemory( reinterpret_cast<const EE::Uint8*>( input.data() ),
										 input.size() ) == TextDocument::LoadStatus::Loaded );
			const auto expected = ending == "\n"	 ? TextFormat::LineEnding::LF
								  : ending == "\r\n" ? TextFormat::LineEnding::CRLF
													 : TextFormat::LineEnding::CR;
			EXPECT_TRUE( document.getLineEnding() == expected );
			IOStreamString output;
			ASSERT_TRUE( document.save( output ) );
			EXPECT_TRUE( output.getStream() == input );
		}
	}
}

UTEST( TextDocument, ShortMemoryBuffersAreNotCompleteByteOrderMarks ) {
	for ( const auto& bytes :
		  { std::vector<EE::Uint8>{ 0xef }, std::vector<EE::Uint8>{ 0xef, 0xbb },
			std::vector<EE::Uint8>{ 0xff }, std::vector<EE::Uint8>{ 0xfe } } ) {
		TextDocument document( false );
		EXPECT_EQ( document.loadFromMemory( bytes.data(), bytes.size() ),
				   TextDocument::LoadStatus::Loaded );
		EXPECT_FALSE( document.isBOM() );
	}
}

UTEST( TextDocument, BinaryStreamProbePreservesThePositionAndHandlesTextBOMs ) {
	IOStreamString stream;
	stream.write( "hello world\n" );
	EXPECT_EQ( 12, stream.tell() );
	stream.seek( 3 );
	EXPECT_FALSE( TextDocument::fileMightBeBinary( stream, "file.txt" ) );
	EXPECT_EQ( 3, stream.tell() );
	stream.seek( 0 );
	TextDocument document( false );
	EXPECT_TRUE( document.loadFromStream( stream ) == TextDocument::LoadStatus::Loaded );
	EXPECT_TRUE( document.getText().toUtf8() == "hello world\n" );

	stream.clear();
	const char utf16[] = { (char)0xff, (char)0xfe, 'h', 0, 'i', 0 };
	stream.write( utf16, sizeof( utf16 ) );
	stream.seek( 1 );
	EXPECT_FALSE( TextDocument::fileMightBeBinary( stream ) );
	EXPECT_EQ( 1, stream.tell() );
	stream.clear();
	const char binary[] = { 0, 0, 0, 0, 1 };
	stream.write( binary, sizeof( binary ) );
	stream.seek( 2 );
	EXPECT_TRUE( TextDocument::fileMightBeBinary( stream ) );
	EXPECT_EQ( 2, stream.tell() );
}

UTEST( TextDocument, StreamReadFailuresDoNotLoadOrOverrunTheBinaryProbe ) {
	class FailingStream : public IOStreamString {
	  public:
		EE::ios_size result = -1;

		EE::ios_size read( char*, EE::ios_size ) { return result; }
	} stream;
	stream.write( "contents" );
	stream.seek( 3 );
	EXPECT_FALSE( TextDocument::fileMightBeBinary( stream ) );
	EXPECT_EQ( 3, stream.tell() );
	stream.seek( 0 );
	TextDocument document( false );
	EXPECT_TRUE( document.loadFromStream( stream ) == TextDocument::LoadStatus::Failed );
	stream.result = 0; // An early EOF is still a failure when the advertised size is nonzero.
	EXPECT_TRUE( document.loadFromStream( stream ) == TextDocument::LoadStatus::Failed );
}

UTEST( TextDocument, BuiltinCommandsRemainAvailableWithoutPerDocumentClosures ) {
	TextDocument doc;
	doc.textInput( "content" );
	EXPECT_TRUE( doc.hasCommand( "select-all" ) );
	EXPECT_TRUE( doc.hasCommand( "delete-selection" ) );

	doc.execute( "select-all" );
	doc.execute( "delete-selection" );
	EXPECT_TRUE( doc.isEmpty() );

	auto commands = doc.getCommandList();
	EXPECT_TRUE( std::find( commands.begin(), commands.end(), "undo" ) != commands.end() );
}

UTEST( TextDocument, RemovingBuiltinCommandIsLocalToDocument ) {
	TextDocument first;
	TextDocument second;
	EXPECT_TRUE( first.removeCommand( "undo" ) );
	EXPECT_FALSE( first.hasCommand( "undo" ) );
	EXPECT_TRUE( second.hasCommand( "undo" ) );
}

UTEST( TextRanges, keepsCommonSelectionsInline ) {
	TextRanges ranges;
	EXPECT_TRUE( ranges.is_small() );

	ranges.emplace_back( TextPosition{ 0, 0 }, TextPosition{ 0, 1 } );
	ranges.emplace_back( TextPosition{ 1, 0 }, TextPosition{ 1, 1 } );
	EXPECT_EQ( 2u, ranges.size() );
	EXPECT_TRUE( ranges.is_small() );

	TextRanges copy = ranges;
	EXPECT_TRUE( ranges == copy );
	EXPECT_TRUE( copy.is_small() );

	ranges.emplace_back( TextPosition{ 2, 0 }, TextPosition{ 2, 1 } );
	EXPECT_EQ( 3u, ranges.size() );
	EXPECT_FALSE( ranges.is_small() );
}

UTEST( TextDocument, insertSingleLineAtDifferentPositions ) {
	TextDocument doc;

	TextPosition cursor = doc.insert( 0, { 0, 0 }, "abcd" );
	EXPECT_EQ( 0, cursor.line() );
	EXPECT_EQ( 4, cursor.column() );
	EXPECT_STRINGEQ( "abcd", doc.getText() );
	EXPECT_STRINGEQ( "abcd\n", doc.line( 0 ).getText() );
	EXPECT_EQ( 1u, doc.linesCount() );

	cursor = doc.insert( 0, { 0, 0 }, "start-" );
	EXPECT_EQ( 0, cursor.line() );
	EXPECT_EQ( 6, cursor.column() );
	EXPECT_STRINGEQ( "start-abcd", doc.getText() );

	cursor = doc.insert( 0, { 0, 8 }, "middle-" );
	EXPECT_EQ( 0, cursor.line() );
	EXPECT_EQ( 15, cursor.column() );
	EXPECT_STRINGEQ( "start-abmiddle-cd", doc.getText() );

	cursor = doc.insert( 0, { 0, 17 }, "-end" );
	EXPECT_EQ( 0, cursor.line() );
	EXPECT_EQ( 21, cursor.column() );
	EXPECT_STRINGEQ( "start-abmiddle-cd-end", doc.getText() );
	EXPECT_STRINGEQ( "start-abmiddle-cd-end\n", doc.line( 0 ).getText() );
	EXPECT_EQ( 1u, doc.linesCount() );
}

UTEST( TextDocument, toUtf8StringReusesOutputStorage ) {
	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "alpha\nbeta" );

	std::string output( 4096, 'x' );
	output.reserve( 8192 );
	const size_t capacity = output.capacity();
	doc.toUtf8String( output );

	EXPECT_TRUE( output == doc.toUtf8String() );
	EXPECT_EQ( capacity, output.capacity() );
}

UTEST( TextDocument, LineLengthsReuseOutputStorageAndReportRevision ) {
	TextDocument doc;
	std::vector<Int64> lengths( 8, -1 );
	lengths.reserve( 16 );
	const auto* storage = lengths.data();
	const size_t capacity = lengths.capacity();
	EXPECT_EQ( doc.getLineLengths( lengths ), doc.getModificationId() );
	ASSERT_EQ( lengths.size(), 1u );
	EXPECT_EQ( lengths[0], 1 ); // The empty document still has its sentinel newline.

	doc.insert( 0, { 0, 0 },
				String::fromUtf8( std::string_view{ "A😀é\n日本語\n🧑‍💻" } ) );
	{
		// Bulk queries are safe in a callback that already holds the document locks.
		TextDocument::ScopedReadLock lock( doc );
		EXPECT_EQ( doc.getLineLengths( lengths ), doc.getModificationId() );
	}
	ASSERT_EQ( lengths.size(), 3u );
	EXPECT_EQ( lengths[0], 5 );
	EXPECT_EQ( lengths[1], 4 );
	EXPECT_EQ( lengths[2], 4 );
	for ( size_t line = 0; line < lengths.size(); ++line )
		EXPECT_EQ( lengths[line], static_cast<Int64>( doc.getLineLength( line ) ) );
	EXPECT_TRUE( lengths.data() == storage );
	EXPECT_EQ( lengths.capacity(), capacity );

	doc.reset();
	EXPECT_EQ( doc.getLineLengths( lengths ), doc.getModificationId() );
	ASSERT_EQ( lengths.size(), 1u );
	EXPECT_EQ( lengths[0], 1 );
	EXPECT_TRUE( lengths.data() == storage );
	EXPECT_EQ( lengths.capacity(), capacity );
}

UTEST( TextDocument, insertNewLinesIntoEmptyDocument ) {
	{
		TextDocument doc;
		TextPosition cursor = doc.insert( 0, { 0, 0 }, "alpha\nbeta" );
		EXPECT_EQ( 1, cursor.line() );
		EXPECT_EQ( 4, cursor.column() );
		EXPECT_EQ( 2u, doc.linesCount() );
		EXPECT_STRINGEQ( "alpha\nbeta", doc.getText() );
		EXPECT_STRINGEQ( "alpha\n", doc.line( 0 ).getText() );
		EXPECT_STRINGEQ( "beta\n", doc.line( 1 ).getText() );
	}

	{
		TextDocument doc;
		TextPosition cursor = doc.insert( 0, { 0, 0 }, "\nleading" );
		EXPECT_EQ( 1, cursor.line() );
		EXPECT_EQ( 7, cursor.column() );
		EXPECT_EQ( 2u, doc.linesCount() );
		EXPECT_STRINGEQ( "\nleading", doc.getText() );
		EXPECT_STRINGEQ( "\n", doc.line( 0 ).getText() );
		EXPECT_STRINGEQ( "leading\n", doc.line( 1 ).getText() );
	}

	{
		TextDocument doc;
		TextPosition cursor = doc.insert( 0, { 0, 0 }, "trailing\n" );
		EXPECT_EQ( 1, cursor.line() );
		EXPECT_EQ( 0, cursor.column() );
		EXPECT_EQ( 2u, doc.linesCount() );
		EXPECT_STRINGEQ( "trailing\n", doc.getText() );
		EXPECT_STRINGEQ( "trailing\n", doc.line( 0 ).getText() );
		EXPECT_STRINGEQ( "\n", doc.line( 1 ).getText() );
	}

	{
		TextDocument doc;
		TextPosition cursor = doc.insert( 0, { 0, 0 }, "a\n\nb" );
		EXPECT_EQ( 2, cursor.line() );
		EXPECT_EQ( 1, cursor.column() );
		EXPECT_EQ( 3u, doc.linesCount() );
		EXPECT_STRINGEQ( "a\n\nb", doc.getText() );
		EXPECT_STRINGEQ( "a\n", doc.line( 0 ).getText() );
		EXPECT_STRINGEQ( "\n", doc.line( 1 ).getText() );
		EXPECT_STRINGEQ( "b\n", doc.line( 2 ).getText() );
	}
}

UTEST( TextDocument, insertIntoExistingLines ) {
	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "first\nsecond\nthird" );

	TextPosition cursor = doc.insert( 0, { 1, 3 }, "!" );
	EXPECT_EQ( 1, cursor.line() );
	EXPECT_EQ( 4, cursor.column() );
	EXPECT_EQ( 3u, doc.linesCount() );
	EXPECT_STRINGEQ( "first\nsec!ond\nthird", doc.getText() );
	EXPECT_STRINGEQ( "sec!ond\n", doc.line( 1 ).getText() );

	cursor = doc.insert( 0, { 1, 4 }, "X\nY" );
	EXPECT_EQ( 2, cursor.line() );
	EXPECT_EQ( 1, cursor.column() );
	EXPECT_EQ( 4u, doc.linesCount() );
	EXPECT_STRINGEQ( "first\nsec!X\nYond\nthird", doc.getText() );
	EXPECT_STRINGEQ( "sec!X\n", doc.line( 1 ).getText() );
	EXPECT_STRINGEQ( "Yond\n", doc.line( 2 ).getText() );

	cursor = doc.insert( 0, { 2, 0 }, "\n" );
	EXPECT_EQ( 3, cursor.line() );
	EXPECT_EQ( 0, cursor.column() );
	EXPECT_EQ( 5u, doc.linesCount() );
	EXPECT_STRINGEQ( "first\nsec!X\n\nYond\nthird", doc.getText() );
	EXPECT_STRINGEQ( "\n", doc.line( 2 ).getText() );
	EXPECT_STRINGEQ( "Yond\n", doc.line( 3 ).getText() );
}

UTEST( TextDocument, insertLargeMultilineBlock ) {
	constexpr size_t insertedLineCount = 8192;
	String text;
	text.reserve( insertedLineCount * 4 + 4 );
	for ( size_t i = 0; i < insertedLineCount; ++i )
		text.append( "row\n" );
	text.append( "last" );

	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "head\nmiddle\ntail" );
	TextPosition cursor = doc.insert( 0, { 1, 3 }, text );

	EXPECT_EQ( insertedLineCount + 1, static_cast<size_t>( cursor.line() ) );
	EXPECT_EQ( 4, cursor.column() );
	EXPECT_EQ( insertedLineCount + 3, doc.linesCount() );
	EXPECT_STRINGEQ( "midrow\n", doc.line( 1 ).getText() );
	EXPECT_STRINGEQ( "row\n", doc.line( insertedLineCount ).getText() );
	EXPECT_STRINGEQ( "lastdle\n", doc.line( insertedLineCount + 1 ).getText() );
	EXPECT_STRINGEQ( "tail\n", doc.line( insertedLineCount + 2 ).getText() );
}

UTEST( TextDocument, findAllCanBeCancelledConcurrently ) {
	constexpr size_t lineCount = 65536;
	String text;
	text.reserve( lineCount * 48 );
	for ( size_t i = 0; i < lineCount; ++i )
		text.append( "needle xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n" );

	TextDocument doc;
	doc.textInput( text );
	TextDocument::SearchResults results;
	std::atomic_bool started{ false };
	std::atomic_bool finished{ false };
	std::thread worker( [&] {
		started.store( true, std::memory_order_release );
		results = doc.findAll( "needle" );
		finished.store( true, std::memory_order_release );
	} );

	while ( !started.load( std::memory_order_acquire ) )
		Sys::sleep( Milliseconds( 0.1 ) );
	while ( !finished.load( std::memory_order_acquire ) ) {
		doc.stopActiveFindAll();
		Sys::sleep( Milliseconds( 0.1 ) );
	}
	worker.join();

	EXPECT_TRUE( results.size() <= lineCount );
	EXPECT_TRUE( results.empty() || results.isSorted() );
	for ( const auto& result : results )
		EXPECT_TRUE( result.isValid() );
}

namespace {

// Checks from every notification that another thread can read the document.
struct ReadableDocumentClient : public TextDocument::Client {
	TextDocument& doc;
	int notifications{ 0 };
	int blocked{ 0 };

	explicit ReadableDocumentClient( TextDocument& doc ) : doc( doc ) {
		doc.registerClient( this );
	}

	~ReadableDocumentClient() { doc.unregisterClient( this ); }

	void check() {
		++notifications;
		// Don't wait for it forever, and not at all once it is known to fail.
		if ( blocked )
			return;
		auto read = std::make_shared<std::promise<void>>();
		auto done = read->get_future();
		readers.emplace_back( [this, read] {
			doc.linesCount();
			read->set_value();
		} );
		if ( done.wait_for( std::chrono::seconds( 2 ) ) != std::future_status::ready )
			++blocked;
	}

	void join() {
		for ( auto& reader : readers )
			reader.join();
		readers.clear();
	}

	void onDocumentTextChanged( const DocumentContentChange& ) { check(); }
	void onDocumentUndoRedo( const TextDocument::UndoRedo& ) { check(); }
	void onDocumentCursorChange( const TextPosition& ) { check(); }
	void onDocumentSelectionChange( const TextRange& ) { check(); }
	void onDocumentLineCountChange( const size_t&, const size_t& ) { check(); }
	void onDocumentLineChanged( const Int64& ) { check(); }
	void onDocumentSaved( TextDocument* ) { check(); }
	void onDocumentClosed( TextDocument* ) {}
	void onDocumentDirtyOnFileSystem( TextDocument* ) { check(); }
	void onDocumentMoved( TextDocument* ) { check(); }
	void onDocumentReset( TextDocument* ) { check(); }
	void onDocumentLineMove( const Int64&, const Int64&, const Int64& ) { check(); }
	Type getTextDocumentClientType() { return Type::Auxiliary; }

  private:
	std::vector<std::thread> readers;
};

} // namespace

UTEST( TextDocument, NotificationsDontBlockOtherReaders ) {
	TextDocument doc( false );
	ReadableDocumentClient client( doc );
	const auto check = [&]( const char* name, const std::function<void()>& edit ) {
		client.notifications = client.blocked = 0;
		edit();
		client.join();
		EXPECT_GT_MSG( client.notifications, 0, name );
		EXPECT_EQ_MSG( client.blocked, 0, name );
	};
	check( "insert", [&] { doc.insert( 0, { 0, 0 }, "text" ); } );
	check( "insert lines", [&] { doc.insert( 0, { 0, 2 }, "a\nb\nc" ); } );
	check( "remove", [&] { doc.remove( 0, { { 0, 0 }, { 0, 1 } } ); } );
	check( "remove lines", [&] { doc.remove( 0, { { 0, 1 }, { 2, 1 } } ); } );
	check( "undo", [&] { doc.undo(); } );
	check( "redo", [&] { doc.redo(); } );
	check( "text input", [&] { doc.textInput( "input\n" ); } );
	check( "reset", [&] { doc.reset(); } );
}

UTEST( TextDocument, multilineInsertCursorEndsBeforeExistingSuffix ) {
	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "prefix-suffix" );

	TextPosition cursor =
		doc.insert( 0, { 0, 7 }, String::fromUtf8( std::string_view{ "alpha\nβeta\n" } ) );

	EXPECT_EQ( 2, cursor.line() );
	EXPECT_EQ( 0, cursor.column() );
	EXPECT_STRINGEQ( "prefix-alpha\nβeta\nsuffix", doc.getText() );

	cursor = doc.insert( 0, cursor, String::fromUtf8( std::string_view{ "γ\nδ" } ) );
	EXPECT_EQ( 3, cursor.line() );
	EXPECT_EQ( 1, cursor.column() );
	EXPECT_STRINGEQ( "prefix-alpha\nβeta\nγ\nδsuffix", doc.getText() );

	TextDocument graphemeDoc;
	graphemeDoc.insert( 0, { 0, 0 },
						String::fromUtf8( std::string_view{ "prefix-\u0301suffix" } ) );
	cursor = graphemeDoc.insert( 0, { 0, 7 }, "line\nA" );
	EXPECT_EQ( 1, cursor.line() );
	EXPECT_EQ( 2, cursor.column() );
	EXPECT_STRINGEQ( "prefix-line\nA\u0301suffix", graphemeDoc.getText() );
}

UTEST( TextDocument, lineHashRemainsStableAndTracksMutations ) {
	TextDocumentLine emptyLine( "", nullptr );
	EXPECT_EQ( String( "" ).getHash(), emptyLine.getHash() );

	TextDocument doc;
	doc.insert( 0, { 0, 0 }, String::fromUtf8( std::string_view{ "alpha\nβeta" } ) );

	String firstLine( "alpha\n" );
	String secondLine( String::fromUtf8( std::string_view{ "βeta\n" } ) );
	EXPECT_EQ( firstLine.getHash(), doc.getLineHash( 0 ) );
	EXPECT_EQ( secondLine.getHash(), doc.getLineHash( 1 ) );
	EXPECT_EQ( secondLine.getHash(), doc.getLineHash( 1 ) );

	doc.insert( 0, { 1, 1 }, "!" );
	secondLine.insert( 1, "!" );
	EXPECT_EQ( secondLine.getHash(), doc.getLineHash( 1 ) );

	auto lines = doc.getLines();
	ASSERT_EQ( size_t{ 2 }, lines.size() );
	EXPECT_EQ( doc.getLineHash( 0 ), lines[0].getHash() );
	EXPECT_EQ( doc.getLineHash( 1 ), lines[1].getHash() );
	TextDocumentLine assigned( "", nullptr );
	assigned = lines[0];
	EXPECT_EQ( firstLine.getHash(), assigned.getHash() );

	TextDocumentLine moved( std::move( lines[1] ) );
	EXPECT_EQ( secondLine.getHash(), moved.getHash() );
}

UTEST( TextDocument, insertEmptyTextDoesNothing ) {
	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "content" );

	TextPosition cursor = doc.insert( 0, { 0, 3 }, "" );
	EXPECT_EQ( 0, cursor.line() );
	EXPECT_EQ( 3, cursor.column() );
	EXPECT_EQ( 1u, doc.linesCount() );
	EXPECT_STRINGEQ( "content", doc.getText() );
	EXPECT_STRINGEQ( "content\n", doc.line( 0 ).getText() );
}

UTEST( TextDocument, getTextToBuffer ) {
	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "first line\nsecond line\nthird line" );
	String buffer( "previous contents that should be replaced" );

	doc.getTextToBuffer( { { 0, 6 }, { 0, 10 } }, buffer );
	EXPECT_STRINGEQ( "line", buffer );

	doc.getTextToBuffer( { { 2, 5 }, { 0, 6 } }, buffer );
	EXPECT_STRINGEQ( "line\nsecond line\nthird", buffer );
	EXPECT_STRINGEQ( doc.getText( { { 0, 6 }, { 2, 5 } } ), buffer );

	doc.getTextToBuffer( { { 1, 3 }, { 1, 3 } }, buffer );
	EXPECT_TRUE( buffer.empty() );
}

UTEST( TextDocument, multicursor ) {
	FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
	TextDocument doc;
	doc.loadFromFile( "assets/textformat/english.utf8.lf.nobom.txt" );
	EXPECT_EQ( doc.linesCount() > 0, true );

	// Same line delete
	for ( int op = 0; op < 2; op++ ) {
		doc.setSelection( { { 0, 4 }, { 0, 5 } } );

		EXPECT_STRINGEQ( "a", doc.getSelectedText() );

		// Select all "a" from first line
		doc.selectWord();
		doc.selectWord();
		doc.selectWord();

		switch ( op ) {
			case 0:
				doc.deleteToPreviousChar();
				break;
			case 1:
				doc.deleteToNextChar();
				break;
		}

		EXPECT_STRINGEQ( "It ws  bright cold dy in April, nd the clocks were striking thirteen.\n",
						 doc.line( 0 ).getText() );

		doc.resetSelection( TextRange{ { 0, 0 }, { 0, 0 } } );
		doc.undo();
	}

	// Multi-line delete
	for ( int op = 0; op < 4; op++ ) {
		TextRanges ranges(
			{ TextRange( { 3, 65 }, { 4, 11 } ), TextRange( { 17, 66 }, { 18, 67 } ) } );

		if ( op >= 2 )
			for ( auto& range : ranges )
				range.reverse();

		doc.resetSelection( ranges );

		switch ( op % 2 ) {
			case 0:
				doc.deleteToPreviousChar();
				break;
			case 1:
				doc.deleteToNextChar();
				break;
		}

		EXPECT_STRINGEQ( "though not quickly enough to prevent a swirl of gritty dust from him.\n",
						 doc.line( 3 ).getText() );
		EXPECT_STRINGEQ( "one of those pictures which are so contrived that the eyes follow ran.\n",
						 doc.line( 16 ).getText() );
		EXPECT_STDSTREQ( TextRange( { 3, 65 }, { 3, 65 } ).toString(),
						 doc.getSelectionIndex( 0 ).toString() );
		EXPECT_STDSTREQ( TextRange( { 16, 66 }, { 16, 66 } ).toString(),
						 doc.getSelectionIndex( 1 ).toString() );

		doc.undo();
	}

	doc.resetUndoRedo();
	doc.resetSelection( TextRange{ { 0, 0 }, { 0, 0 } } );
}

UTEST( TextDocument, fileMightBeBinary ) {
	FileSystem::changeWorkingDirectory( Sys::getProcessPath() );
	auto files = FileSystem::filesInfoGetInPath( "assets/textfiles" );
	for ( const auto& file : files ) {
		EXPECT_FALSE_MSG(
			TextDocument::fileMightBeBinary( file.getFilepath() ),
			String::format( "File %s should be detected as text file", file.getFilepath() )
				.c_str() );
	}
}

UTEST( TextDocument, newLineAutoIndent ) {
	TextDocument doc;
	doc.setAutoCloseBrackets( true );
	doc.setIndentType( TextDocument::IndentType::IndentTabs );
	doc.insert( 0, { 0, 0 }, "if ( true ) {" );
	doc.insert( 0, { 0, 13 }, "}" );
	doc.setSelection( { 0, 13 } ); // Between { and }
	doc.newLine();

	EXPECT_EQ( doc.linesCount(), 3UL );
	EXPECT_STRINGEQ( "if ( true ) {\n", doc.line( 0 ).getText() );
	EXPECT_STRINGEQ( "\t\n", doc.line( 1 ).getText() );
	EXPECT_STRINGEQ( "}\n", doc.line( 2 ).getText() );
	EXPECT_STDSTREQ( TextPosition( 1, 1 ).toString(), doc.getSelection().start().toString() );
}

UTEST( TextDocument, newLineMultiCursorAutoIndent ) {
	TextDocument doc;
	doc.setAutoCloseBrackets( true );
	doc.setIndentType( TextDocument::IndentType::IndentTabs );
	doc.insert( 0, { 0, 0 }, "{\n\t{\n\t\t(\n" );
	// Add closing brackets
	doc.insert( 0, { 0, 1 }, "}" );
	doc.insert( 0, { 1, 2 }, "}" );
	doc.insert( 0, { 2, 3 }, ")" );

	// Cursors between all pairs
	doc.resetSelection( TextRanges( std::vector<TextRange>{ TextRange( { 0, 1 }, { 0, 1 } ),
															TextRange( { 1, 2 }, { 1, 2 } ),
															TextRange( { 2, 3 }, { 2, 3 } ) } ) );

	doc.newLine();

	EXPECT_EQ( doc.linesCount(), 10UL );
	EXPECT_STRINGEQ( "{\n", doc.line( 0 ).getText() );
	EXPECT_STRINGEQ( "\t\n", doc.line( 1 ).getText() );
	EXPECT_STRINGEQ( "}\n", doc.line( 2 ).getText() );
	EXPECT_STRINGEQ( "\t{\n", doc.line( 3 ).getText() );
	EXPECT_STRINGEQ( "\t\t\n", doc.line( 4 ).getText() );
	EXPECT_STRINGEQ( "\t}\n", doc.line( 5 ).getText() );
	EXPECT_STRINGEQ( "\t\t(\n", doc.line( 6 ).getText() );
	EXPECT_STRINGEQ( "\t\t\t\n", doc.line( 7 ).getText() );
	EXPECT_STRINGEQ( "\t\t)\n", doc.line( 8 ).getText() );
	EXPECT_STRINGEQ( "\n", doc.line( 9 ).getText() );
}

UTEST( TextDocument, newLineNormal ) {
	TextDocument doc;
	doc.setIndentType( TextDocument::IndentType::IndentTabs );
	doc.insert( 0, { 0, 0 }, "\t\tif ( true )" );
	doc.setSelection( { 0, 13 } );
	doc.newLine();

	EXPECT_EQ( doc.linesCount(), 2UL );
	EXPECT_STRINGEQ( "\t\tif ( true )\n", doc.line( 0 ).getText() );
	EXPECT_STRINGEQ( "\t\t\n", doc.line( 1 ).getText() );
	EXPECT_STDSTREQ( TextPosition( 1, 2 ).toString(), doc.getSelection().start().toString() );
}

UTEST( TextDocument, indentTabsOutOfTrailingCharactersWithSingleCursor ) {
	static constexpr char trailingCharacters[] = ")]}'\":;>,";

	for ( const char trailingCharacter : trailingCharacters ) {
		if ( trailingCharacter == '\0' )
			break;

		TextDocument doc;
		doc.setIndentType( TextDocument::IndentType::IndentTabs );
		doc.setTabOutEnabled( true );
		doc.insert( 0, { 0, 0 }, String( trailingCharacter ) );
		doc.setSelection( { 0, 0 } );
		doc.indent();

		EXPECT_STRINGEQ( String( trailingCharacter ) + "\n", doc.line( 0 ).getText() );
		EXPECT_STDSTREQ( TextPosition( 0, 1 ).toString(), doc.getSelection().start().toString() );
	}
}

UTEST( TextDocument, indentFallsBackToExistingBehavior ) {
	TextDocument doc;
	doc.setIndentType( TextDocument::IndentType::IndentTabs );
	doc.setTabOutEnabled( true );
	doc.insert( 0, { 0, 0 }, ") ordinary" );

	// A non-trailing character still inserts indentation.
	doc.setSelection( { 0, 2 } );
	doc.indent();
	EXPECT_STRINGEQ( ") \tordinary\n", doc.line( 0 ).getText() );

	// A selection still indents the selected line, even before a trailing character.
	doc.setSelection( { { 0, 0 }, { 0, 1 } } );
	doc.indent();
	EXPECT_STRINGEQ( "\t) \tordinary\n", doc.line( 0 ).getText() );
}

UTEST( TextDocument, indentDoesNotTabOutWithMultipleCursors ) {
	TextDocument doc;
	doc.setIndentType( TextDocument::IndentType::IndentTabs );
	doc.setTabOutEnabled( true );
	doc.insert( 0, { 0, 0 }, ")\n}" );
	doc.resetSelection( TextRanges( std::vector<TextRange>{ TextRange( { 0, 0 }, { 0, 0 } ),
															TextRange( { 1, 0 }, { 1, 0 } ) } ) );
	doc.indent();

	EXPECT_STRINGEQ( "\t)\n", doc.line( 0 ).getText() );
	EXPECT_STRINGEQ( "\t}\n", doc.line( 1 ).getText() );
}

UTEST( TextDocument, indentTabOutIsOptionalAndConfigurable ) {
	TextDocument doc;
	doc.setIndentType( TextDocument::IndentType::IndentTabs );
	doc.insert( 0, { 0, 0 }, ")x" );
	doc.setSelection( { 0, 0 } );

	// Disabled by default.
	doc.indent();
	EXPECT_STRINGEQ( "\t)x\n", doc.line( 0 ).getText() );

	// A custom set replaces the defaults.
	doc.setTabOutEnabled( true );
	doc.setTabOutChars( "x" );
	doc.setSelection( { 0, 2 } );
	doc.indent();
	EXPECT_STDSTREQ( TextPosition( 0, 3 ).toString(), doc.getSelection().start().toString() );
}

UTEST( TextDocument, moveToStartOfContent ) {
	TextDocument doc;
	doc.insert( 0, { 0, 0 }, "    content" );

	doc.setSelection( { 0, 8 } );
	doc.moveToStartOfContent();
	EXPECT_STDSTREQ( TextPosition( 0, 4 ).toString(), doc.getSelection().start().toString() );

	doc.moveToStartOfContent();
	EXPECT_STDSTREQ( TextPosition( 0, 0 ).toString(), doc.getSelection().start().toString() );

	doc.moveToStartOfContent();
	EXPECT_STDSTREQ( TextPosition( 0, 4 ).toString(), doc.getSelection().start().toString() );

	doc.setSelection( { 0, 2 } );
	doc.moveToStartOfContent();
	EXPECT_STDSTREQ( TextPosition( 0, 4 ).toString(), doc.getSelection().start().toString() );
}

UTEST( TextDocument, autoCloseBrackets ) {
	TextDocument doc;
	doc.setAutoCloseBrackets( true );

	// Test word boundary
	doc.insert( 0, { 0, 0 }, "word" );
	doc.setSelection( { 0, 0 } ); // Before 'word'
	doc.textInput( "(" );		  // Next char 'w' is a word char, shouldn't auto close
	EXPECT_STRINGEQ( "(word\n", doc.line( 0 ).getText() );

	doc.reset();
	doc.setAutoCloseBrackets( true );
	doc.insert( 0, { 0, 0 }, " word" );
	doc.setSelection( { 0, 0 } ); // Before ' word'
	doc.textInput( "(" );		  // Next char ' ' is not a word char, should auto close
	EXPECT_STRINGEQ( "() word\n", doc.line( 0 ).getText() );

	doc.reset();
	doc.setAutoCloseBrackets( true );
	doc.insert( 0, { 0, 0 }, "() )" );
	doc.setSelection( { 0, 1 } ); // Inside first parens
	doc.textInput( "(" );		  // Unmatched right paren ahead, shouldn't auto close
	EXPECT_STRINGEQ( "(() )\n", doc.line( 0 ).getText() );

	doc.reset();
	doc.setAutoCloseBrackets( true );
	doc.insert( 0, { 0, 0 }, "()" );
	doc.setSelection( { 0, 1 } ); // Inside first parens
	doc.textInput( "(" );		  // Balanced right paren ahead, should auto close
	EXPECT_STRINGEQ( "(())\n", doc.line( 0 ).getText() );

	doc.reset();
	doc.setAutoCloseBrackets( true );
	doc.insert( 0, { 0, 0 }, "(\"\")" );
	doc.setSelection( { 0, 2 } ); // Inside quotes
	doc.textInput( "\"" );		  // Overwrites existing quote (stepping over)
	EXPECT_STRINGEQ( "(\"\")\n", doc.line( 0 ).getText() );

	doc.reset();
	doc.setAutoCloseBrackets( true );
	doc.insert( 0, { 0, 0 }, "()" );
	doc.setSelection( { 0, 1 } ); // Inside parens
	doc.textInput( "\"" );		  // Balanced quotes (0), should auto close
	EXPECT_STRINGEQ( "(\"\")\n", doc.line( 0 ).getText() );
}
