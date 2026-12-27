#include "../../../tools/eeclip/historymodel.hpp"
#include "../../../tools/eeclip/historystore.hpp"
#include "../utest.hpp"

#include <eepp/system/filesystem.hpp>
#include <eepp/system/scopedop.hpp>

using namespace EE;
using namespace EE::System;
using namespace EEClip;

namespace {

std::vector<std::string> texts( const History& history ) {
	std::vector<std::string> result;
	for ( const auto& entry : history.entries() )
		result.push_back( *entry.text );
	return result;
}

using Texts = std::vector<std::string>;

} // namespace

UTEST( EEClipHistory, movesDuplicatesToTheTop ) {
	History history( 10 );
	EXPECT_TRUE( history.add( "one", 1 ) );
	EXPECT_TRUE( history.add( "two", 2 ) );
	const auto id = history.entries().back().id;
	EXPECT_TRUE( history.add( "one", 3 ) );
	EXPECT_TRUE( texts( history ) == Texts( { "one", "two" } ) );
	EXPECT_EQ( history.entries().front().id, id );
	EXPECT_EQ( history.entries().front().time, 3 );
}

UTEST( EEClipHistory, ignoresBlankText ) {
	History history( 10 );
	EXPECT_FALSE( history.add( "", 1 ) );
	EXPECT_FALSE( history.add( " \n\t", 1 ) );
	EXPECT_FALSE( history.add( std::string( 3, '\0' ), 1 ) );
	EXPECT_TRUE( history.entries().empty() );
}

UTEST( EEClipHistory, pinnedEntriesStayFirstAndDoNotExpire ) {
	History history( History::MinEntries );
	history.add( "pinned", 0 );
	EXPECT_TRUE( history.setPinned( history.entries().front().id, true ) );
	for ( int i = 0; i < 20; ++i )
		history.add( std::to_string( i ), i );
	EXPECT_TRUE( texts( history ) == Texts( { "pinned", "19", "18", "17", "16", "15" } ) );
	history.clear();
	EXPECT_TRUE( texts( history ) == Texts( { "pinned" } ) );
	EXPECT_FALSE( history.setPinned( 12345, true ) );
}

UTEST( EEClipHistory, limitsTheTotalSize ) {
	constexpr size_t EntrySize = 1024 * 1024;
	History history( History::MaxEntries );
	for ( char c = 'a'; c <= 'z'; ++c )
		history.add( std::string( EntrySize, c ), c );
	EXPECT_EQ( history.entries().size(), History::MaxBytes / EntrySize );
	EXPECT_TRUE( history.entries().front().text->front() == 'z' );
	size_t pinned = 0;
	while ( !history.entries().back().pinned ) {
		ASSERT_TRUE( history.setPinned( history.entries().back().id, true ) );
		++pinned;
	}
	history.add( std::string( EntrySize, '1' ), 1 );
	history.add( std::string( EntrySize, '2' ), 2 );
	EXPECT_EQ( pinned, History::MaxBytes / EntrySize );
	EXPECT_FALSE( history.setPinned( history.entries().back().id, true ) );
	// The most recent copy is kept even without room.
	EXPECT_EQ( history.entries().size(), pinned + 1 );
	EXPECT_TRUE( history.entries().back().text->front() == '2' );
}

UTEST( EEClipHistory, serializationKeepsTheText ) {
	History history( 10 );
	history.add( std::string( "nul\0 and \r\n \"quotes\" \x01", 23 ), 5 );
	history.add( "ñandú 漢字 🙂", 6 );
	history.setPinned( history.entries().back().id, true );
	auto entries = History::parse( History::serialize( history.entries() ) );
	ASSERT_TRUE( entries.has_value() );
	History loaded( 10 );
	loaded.restore( std::move( *entries ) );
	EXPECT_TRUE( texts( loaded ) == texts( history ) );
	EXPECT_TRUE( loaded.entries().front().pinned );
	EXPECT_EQ( loaded.entries().front().time, 5 );
	EXPECT_NE( loaded.entries().front().id, loaded.entries().back().id );
}

UTEST( EEClipHistory, parseRejectsInvalidData ) {
	EXPECT_FALSE( History::parse( "" ).has_value() );
	EXPECT_FALSE( History::parse( "[]" ).has_value() );
	EXPECT_FALSE( History::parse( R"({"version":2,"entries":[]})" ).has_value() );
	EXPECT_FALSE( History::parse( R"({"version":1,"entries":{}})" ).has_value() );
	const auto entries = History::parse(
		R"({"version":1,"entries":[1,{},{"text":2},{"text":"a","time":"x","pinned":3},{"text":" "}]})" );
	ASSERT_TRUE( entries.has_value() );
	ASSERT_EQ( entries->size(), size_t( 1 ) );
	EXPECT_EQ( entries->front().time, 0 );
	EXPECT_FALSE( entries->front().pinned );
}

UTEST( EEClipHistory, storeIsPrivateAndKeepsUnreadableFiles ) {
	const auto directory = FileSystem::createTempDirectory( "eeclip-" );
	ASSERT_FALSE( directory.empty() );
	const ScopedOp cleanup( nullptr, [&directory] { FileSystem::dirRemoveAll( directory ); } );
	const auto data = directory + "/data";
	const auto file = data + "/history.json";
	History history( 10 );
	history.add( "saved", 1 );
	{
		HistoryStore store( data );
		EXPECT_TRUE( store.load().empty() );
		store.save( {} );
		store.save( history.entries() );
	}
	EXPECT_TRUE( FileSystem::isPrivateFile( file ) );
	{
		HistoryStore store( data );
		const auto entries = store.load();
		ASSERT_EQ( entries.size(), size_t( 1 ) );
		EXPECT_TRUE( *entries.front().text == "saved" );
		store.erase();
	}
	EXPECT_FALSE( FileSystem::fileExists( file ) );
	FileSystem::fileWriteAtomicPrivate( file, "damaged" );
	HistoryStore store( data );
	EXPECT_TRUE( store.load().empty() );
	EXPECT_TRUE( store.available() );
	EXPECT_TRUE( FileSystem::fileExists( file + ".invalid" ) );
	EXPECT_FALSE( HistoryStore( "" ).available() );
}

UTEST( EEClipHistory, previewIsOneShortLine ) {
	EXPECT_TRUE( HistoryModel::preview( "\n\t one\r\n  two\x01three " ) == "one two three" );
	const auto preview = HistoryModel::preview( std::string( 255, 'a' ) + "ñññ" );
	EXPECT_TRUE( preview == std::string( 255, 'a' ) + "ñ…" );
}

UTEST( EEClipHistory, modelFiltersEntries ) {
	History history( 10 );
	history.add( "Alpha", 1 );
	history.add( "beta", 2 );
	HistoryModel model( history );
	model.refresh( "" );
	EXPECT_EQ( model.rowCount(), size_t( 2 ) );
	model.refresh( "ALP" );
	ASSERT_EQ( model.rowCount(), size_t( 1 ) );
	EXPECT_EQ( model.entryId( model.index( 0 ) ), history.entries().back().id );
	EXPECT_EQ( model.entryId( model.index( 1 ) ), Uint64( 0 ) );
	EXPECT_EQ( model.entryId( {} ), Uint64( 0 ) );
}
