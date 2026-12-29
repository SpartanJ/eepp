#include "../../../tools/eeclip/historymodel.hpp"
#include "../../../tools/eeclip/historystore.hpp"
#include "../utest.hpp"

#include <eepp/system/filesystem.hpp>
#include <eepp/system/scopedop.hpp>
#include <future>
#include <map>
#include <set>

using namespace EE;
using namespace EE::System;
using namespace EEClip;

namespace {

std::vector<std::string> texts( const History& history ) {
	std::vector<std::string> result;
	for ( const auto& entry : history.entries() )
		result.push_back( entry.content->text );
	return result;
}

/** Returns whether the text was added. */
bool add( History& history, std::string text, Int64 time ) {
	auto content = HistoryContent::fromText( std::move( text ) );
	if ( content )
		history.add( std::move( *content ), time );
	return content.has_value();
}

ClipboardData bytes( std::string_view data ) {
	return { data.begin(), data.end() };
}

/** An image of 30 by 20 pixels of one gray. */
ContentFormat image( Uint8 gray ) {
	constexpr Uint32 RowBytes = 92;
	ClipboardData data( 54 + RowBytes * 20, gray );
	std::fill_n( data.begin(), 54, 0 );
	const auto set = [&data]( size_t offset, Uint8 value ) { data[offset] = value; };
	set( 0, 'B' );
	set( 1, 'M' );
	set( 2, data.size() & 0xFF );
	set( 3, data.size() >> 8 );
	set( 10, 54 ); // Start of the pixels.
	set( 14, 40 ); // Header size.
	set( 18, 30 );
	set( 22, 20 );
	set( 26, 1 );  // Planes.
	set( 28, 24 ); // Bits per pixel.
	return { "image/bmp", std::move( data ) };
}

/** Keeps the data of the formats in memory. */
struct Files {
	std::map<std::string, ClipboardData> data;

	History::KeyOf write = [this]( const HistoryContentPtr& content, size_t i ) {
		auto key = std::to_string( data.size() );
		data[key] = content->formats[i].data;
		return key;
	};

	History::Read read = [this]( const std::string& key ) -> std::optional<ClipboardData> {
		const auto file = data.find( key );
		return file == data.end() ? std::nullopt : std::optional( file->second );
	};
};

using Texts = std::vector<std::string>;

} // namespace

UTEST( EEClipHistory, movesDuplicatesToTheTop ) {
	History history( 10 );
	EXPECT_TRUE( add( history, "one", 1 ) );
	EXPECT_TRUE( add( history, "two", 2 ) );
	const auto id = history.entries().back().id;
	EXPECT_TRUE( add( history, "one", 3 ) );
	EXPECT_TRUE( texts( history ) == Texts( { "one", "two" } ) );
	EXPECT_EQ( history.entries().front().id, id );
	EXPECT_EQ( history.entries().front().time, 3 );
}

UTEST( EEClipHistory, ignoresBlankText ) {
	History history( 10 );
	EXPECT_FALSE( add( history, "", 1 ) );
	EXPECT_FALSE( add( history, " \n\t", 1 ) );
	EXPECT_FALSE( add( history, std::string( 3, '\0' ), 1 ) );
	EXPECT_TRUE( history.entries().empty() );
}

UTEST( EEClipHistory, pinnedEntriesStayFirstAndDoNotExpire ) {
	History history( History::MinEntries );
	add( history, "pinned", 0 );
	EXPECT_TRUE( history.setPinned( history.entries().front().id, true ) );
	for ( int i = 0; i < 20; ++i )
		add( history, std::to_string( i ), i );
	EXPECT_TRUE( texts( history ) == Texts( { "pinned", "19", "18", "17", "16", "15" } ) );
	history.clear();
	EXPECT_TRUE( texts( history ) == Texts( { "pinned" } ) );
	EXPECT_FALSE( history.setPinned( 12345, true ) );
}

UTEST( EEClipHistory, limitsTheTotalSize ) {
	constexpr size_t EntrySize = 4 * 1024 * 1024;
	History history( History::MaxEntries );
	for ( char c = 'a'; c <= 'z'; ++c )
		add( history, std::string( EntrySize, c ), c );
	EXPECT_EQ( history.entries().size(), History::MaxBytes / EntrySize );
	EXPECT_TRUE( history.entries().front().content->text.front() == 'z' );
	size_t pinned = 0;
	while ( !history.entries().back().pinned ) {
		ASSERT_TRUE( history.setPinned( history.entries().back().id, true ) );
		++pinned;
	}
	add( history, std::string( EntrySize, '1' ), 1 );
	add( history, std::string( EntrySize, '2' ), 2 );
	EXPECT_EQ( pinned, History::MaxBytes / EntrySize );
	EXPECT_FALSE( history.setPinned( history.entries().back().id, true ) );
	// The most recent copy is kept even without room.
	EXPECT_EQ( history.entries().size(), pinned + 1 );
	EXPECT_TRUE( history.entries().back().content->text.front() == '2' );
}

UTEST( EEClipHistory, serializationKeepsTheText ) {
	Files files;
	History history( 10 );
	add( history, std::string( "nul\0 and \r\n \"quotes\" \x01", 23 ), 5 );
	add( history, "ñandú 漢字 🙂", 6 );
	history.setPinned( history.entries().back().id, true );
	auto entries =
		History::parse( History::serialize( history.entries(), files.write ), files.read );
	ASSERT_TRUE( entries.has_value() );
	History loaded( 10 );
	loaded.merge( std::move( *entries ) );
	EXPECT_TRUE( texts( loaded ) == texts( history ) );
	EXPECT_TRUE( loaded.entries().front().pinned );
	EXPECT_EQ( loaded.entries().front().time, 5 );
	EXPECT_NE( loaded.entries().front().id, loaded.entries().back().id );
}

UTEST( EEClipHistory, parseRejectsInvalidData ) {
	Files files;
	EXPECT_FALSE( History::parse( "", files.read ).has_value() );
	EXPECT_FALSE( History::parse( "[]", files.read ).has_value() );
	EXPECT_FALSE( History::parse( R"({"version":3,"entries":[]})", files.read ).has_value() );
	EXPECT_FALSE( History::parse( R"({"version":1,"entries":{}})", files.read ).has_value() );
	const auto entries = History::parse(
		R"({"version":1,"entries":[1,{},{"text":2},{"text":"a","time":"x","pinned":3},{"text":" "},{"kind":"image","text":"no data"},{"kind":"other"}]})",
		files.read );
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
	add( history, "saved", 1 );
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
		EXPECT_TRUE( entries.front().content->text == "saved" );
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
	add( history, "Alpha", 1 );
	add( history, "beta", 2 );
	HistoryModel model( history );
	model.refresh( "" );
	EXPECT_EQ( model.rowCount(), size_t( 2 ) );
	model.refresh( "ALP" );
	ASSERT_EQ( model.rowCount(), size_t( 1 ) );
	EXPECT_EQ( model.entryId( model.index( 0 ) ), history.entries().back().id );
	EXPECT_EQ( model.entryId( model.index( 1 ) ), Uint64( 0 ) );
	EXPECT_EQ( model.entryId( {} ), Uint64( 0 ) );
}

UTEST( EEClipHistory, keepsTheStyleOfTheLastCopy ) {
	History history( 10 );
	history.add( *HistoryContent::fromText( "text", { { "text/html", bytes( "<b>text</b>" ) } } ),
				 1 );
	add( history, "other", 2 );
	add( history, "text", 3 );
	ASSERT_EQ( history.entries().size(), size_t( 2 ) );
	EXPECT_TRUE( history.entries().front().content->formats.empty() );
	EXPECT_EQ( history.entries().front().content->bytes(), size_t( 4 ) );
}

UTEST( EEClipHistory, recognizesImages ) {
	const auto dark = HistoryContent::fromImage( image( 10 ) );
	ASSERT_TRUE( dark.has_value() );
	EXPECT_EQ( dark->size.x, 30 );
	EXPECT_EQ( dark->size.y, 20 );
	EXPECT_FALSE( HistoryContent::fromImage( { "image/png", bytes( "damaged" ) } ).has_value() );
	EXPECT_FALSE( HistoryContent::fromImage( { "image/png", {} } ).has_value() );
	History history( 10 );
	history.add( *dark, 1 );
	history.add( *HistoryContent::fromImage( image( 200 ) ), 2 );
	history.add( *dark, 3 );
	EXPECT_EQ( history.entries().size(), size_t( 2 ) );
}

UTEST( EEClipHistory, recognizesFiles ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	const std::string first( "C:\\a b.txt" ), second( "C:\\\u00f1" );
	const std::string list( "file:///C:/a%20b.txt\r\n# comment\r\nfile:///C:/%C3%B1" );
#else
	const std::string first( "/a b.txt" ), second( "/ñ" );
	const std::string list( "file:///a%20b.txt\r\n# comment\r\nfile:///%C3%B1" );
#endif
	const auto files = HistoryContent::fromUriList( list );
	ASSERT_TRUE( files.has_value() );
	EXPECT_TRUE( files->kind == EntryKind::Files );
	EXPECT_TRUE( files->text == first + "\n" + second );
	const auto& uris = files->formats.front().data;
	EXPECT_TRUE(
		HistoryContent::fromUriList( { reinterpret_cast<const char*>( uris.data() ), uris.size() } )
			->text == files->text );
	for ( const char* other :
		  { "", "# comment", "https://example.com/", "/a", "file:///a\nhttp://b", "file:///%ff" } )
		EXPECT_FALSE( HistoryContent::fromUriList( other ).has_value() );
	// The same words as a text are another entry.
	History history( 10 );
	history.add( *files, 1 );
	add( history, files->text, 2 );
	EXPECT_EQ( history.entries().size(), size_t( 2 ) );
}

UTEST( EEClipHistory, storeKeepsTheDataOfEntries ) {
	const auto directory = FileSystem::createTempDirectory( "eeclip-" );
	ASSERT_FALSE( directory.empty() );
	const ScopedOp cleanup( nullptr, [&directory] { FileSystem::dirRemoveAll( directory ); } );
	const auto data = directory + "/history/";
	History history( 10 );
	history.add( *HistoryContent::fromText( "text", { { "text/html", bytes( "<b>text</b>" ) } } ),
				 1 );
	history.add( *HistoryContent::fromImage( image( 10 ) ), 2 );
#if EE_PLATFORM == EE_PLATFORM_WIN
	history.add( *HistoryContent::fromUriList( "file:///C:/a" ), 3 );
#else
	history.add( *HistoryContent::fromUriList( "file:///a" ), 3 );
#endif
	{
		HistoryStore store( directory );
		store.save( history.entries() );
		store.save( history.entries() );
	}
	const auto saved = FileSystem::filesGetInPath( data );
	EXPECT_EQ( saved.size(), size_t( 3 ) );
	for ( const auto& name : saved )
		EXPECT_TRUE( FileSystem::isPrivateFile( data + name ) );
	{
		HistoryStore store( directory );
		const auto entries = store.load();
		ASSERT_EQ( entries.size(), size_t( 3 ) );
		for ( size_t i = 0; i < entries.size(); ++i ) {
			const auto& loaded = *entries[i].content;
			const auto& original = *history.entries()[i].content;
			EXPECT_TRUE( loaded.isSame( original ) );
			ASSERT_EQ( loaded.formats.size(), original.formats.size() );
			EXPECT_TRUE( loaded.formats.front().name == original.formats.front().name &&
						 loaded.formats.front().data == original.formats.front().data );
		}
		// The data goes with its entry.
		history.remove( history.entries()[1].id );
		store.save( history.entries() );
	}
	EXPECT_EQ( FileSystem::filesGetInPath( data ).size(), size_t( 2 ) );
	{
		HistoryStore store( directory );
		// An entry without its data is skipped, and a text only loses its style.
		for ( const auto& name : FileSystem::filesGetInPath( data ) )
			FileSystem::fileRemove( data + name );
		const auto entries = store.load();
		ASSERT_EQ( entries.size(), size_t( 1 ) );
		EXPECT_TRUE( entries.front().content->text == "text" );
		store.save( history.entries() );
		store.erase();
	}
	EXPECT_TRUE( FileSystem::filesGetInPath( data ).empty() );
}

UTEST( EEClipHistory, mergeAddsOlderEntries ) {
	History history( 10 );
	add( history, "pinned later", 1 );
	add( history, "only saved", 2 );
	add( history, "saved pin", 3 );
	history.setPinned( history.entries()[0].id, true );
	history.setPinned( history.entries()[2].id, true );
	const auto saved = history.entries();
	History session( 10 );
	add( session, "pinned later", 10 );
	add( session, "new", 11 );
	const auto id = session.entries().back().id;
	session.merge( saved );
	EXPECT_TRUE( texts( session ) ==
				 ( std::vector<std::string>{ "pinned later", "saved pin", "new", "only saved" } ) );
	EXPECT_EQ( session.entries().front().id, id );
	EXPECT_EQ( session.entries().front().time, 10 );
	EXPECT_TRUE( session.entries()[1].pinned );
	std::set<Uint64> ids;
	for ( const auto& entry : session.entries() )
		ids.insert( entry.id );
	EXPECT_EQ( ids.size(), size_t( 4 ) );
}

UTEST( EEClipHistory, storeEncryptsWithAPassword ) {
	const auto directory = FileSystem::createTempDirectory( "eeclip-" );
	ASSERT_FALSE( directory.empty() );
	const ScopedOp cleanup( nullptr, [&directory] { FileSystem::dirRemoveAll( directory ); } );
	const auto plain = directory + "/history.json";
	const auto list = directory + "/history.encrypted";
	const auto data = directory + "/history/";
	using Unlock = HistoryStore::Unlock;
	const auto protect = []( HistoryStore& store, std::optional<std::string> password,
							 const History& history ) {
		std::promise<bool> result;
		store.protect( std::move( password ), history.entries(),
					   [&result]( bool done ) { result.set_value( done ); } );
		return result.get_future().get();
	};
	const auto unlock = []( HistoryStore& store, const std::string& password ) {
		std::promise<std::pair<Unlock, std::vector<HistoryEntry>>> result;
		store.unlock( password, [&result]( auto status, auto entries ) {
			result.set_value( { status, std::move( entries ) } );
		} );
		return result.get_future().get();
	};
	// None of the files has the text, or the hash of the data in its name.
	const auto hides = [&]( std::string_view text ) {
		auto files = FileSystem::filesGetInPath( data );
		for ( auto& file : files )
			file = data + file;
		files.push_back( list );
		for ( const auto& file : files ) {
			std::string bytes;
			if ( !FileSystem::isPrivateFile( file ) || !FileSystem::fileGet( file, bytes ) ||
				 bytes.find( text ) != std::string::npos )
				return false;
		}
		return true;
	};

	History history( 10 );
	history.add(
		*HistoryContent::fromText( "synthetic", { { "text/html", bytes( "<b>synthetic</b>" ) } } ),
		1 );
	history.add( *HistoryContent::fromImage( image( 10 ) ), 2 );
	std::vector<std::string> plainNames;
	{
		HistoryStore store( directory );
		store.save( history.entries() );
		store.finish();
		plainNames = FileSystem::filesGetInPath( data );
		EXPECT_EQ( plainNames.size(), size_t( 2 ) );
		FileSystem::fileWriteAtomicPrivate( plain + ".invalid", "synthetic" );
		ASSERT_TRUE( protect( store, "one", history ) );
		// The files without encryption are gone.
		EXPECT_FALSE( store.hasPlain() || FileSystem::fileExists( plain + ".invalid" ) );
		EXPECT_TRUE( store.hasEncrypted() );
		const auto names = FileSystem::filesGetInPath( data );
		EXPECT_EQ( names.size(), size_t( 2 ) );
		for ( const auto& name : plainNames )
			EXPECT_TRUE( std::ranges::find( names, name ) == names.end() );
		add( history, "synthetic too", 3 );
		store.save( history.entries() );
	}
	EXPECT_TRUE( hides( "synthetic" ) );
	{
		HistoryStore store( directory );
		EXPECT_TRUE( unlock( store, "two" ).first == Unlock::WrongPassword );
		// Nothing replaces what is locked.
		std::string before, after;
		FileSystem::fileGet( list, before );
		store.save( {} );
		EXPECT_FALSE( protect( store, "two", history ) );
		EXPECT_FALSE( protect( store, {}, history ) );
		FileSystem::fileGet( list, after );
		EXPECT_TRUE( before == after );
		EXPECT_FALSE( store.hasPlain() );

		const auto [status, entries] = unlock( store, "one" );
		EXPECT_TRUE( status == Unlock::Done );
		ASSERT_EQ( entries.size(), size_t( 3 ) );
		EXPECT_TRUE( entries[0].content->text == "synthetic too" );
		EXPECT_TRUE( entries[1].content->isSame( *history.entries()[1].content ) );
		EXPECT_TRUE( entries[2].content->formats.front().data == bytes( "<b>synthetic</b>" ) );
		// The data that is already there is not written again.
		const auto names = FileSystem::filesGetInPath( data );
		store.save( entries );
		store.finish();
		EXPECT_TRUE( FileSystem::filesGetInPath( data ) == names );
		ASSERT_TRUE( protect( store, "two", history ) );
		EXPECT_TRUE( hides( "synthetic" ) );
	}
	{
		HistoryStore store( directory );
		EXPECT_TRUE( unlock( store, "one" ).first == Unlock::WrongPassword );
		EXPECT_TRUE( unlock( store, "two" ).first == Unlock::Done );
		ASSERT_TRUE( protect( store, {}, history ) );
		EXPECT_FALSE( store.hasEncrypted() );
		EXPECT_EQ( store.load().size(), size_t( 3 ) );
		ASSERT_TRUE( protect( store, "three", history ) );
	}
	{
		std::string damaged;
		FileSystem::fileGet( list, damaged );
		FileSystem::fileWriteAtomicPrivate( list, damaged.substr( 0, 10 ) );
		HistoryStore store( directory );
		EXPECT_TRUE( unlock( store, "three" ).first == Unlock::Unreadable );
		EXPECT_TRUE( store.hasEncrypted() );
		store.erase();
		store.finish();
		EXPECT_FALSE( store.hasEncrypted() );
		EXPECT_TRUE( FileSystem::filesGetInPath( data ).empty() );
		EXPECT_TRUE( unlock( store, "three" ).first == Unlock::Unreadable );
	}
}

UTEST( EEClipHistory, modelDescribesImagesAndFiles ) {
	History history( 10 );
	history.add( *HistoryContent::fromImage( image( 10 ) ), 1 );
#if EE_PLATFORM == EE_PLATFORM_WIN
	history.add( *HistoryContent::fromUriList( "file:///C:/dir/a.txt\nfile:///C:/dir/b.txt" ), 2 );
#else
	history.add( *HistoryContent::fromUriList( "file:///dir/a.txt\nfile:///dir/b.txt" ), 2 );
#endif
	HistoryModel model( history );
	EXPECT_TRUE( model.describe( *history.entries()[0].content ) == "2 files: a.txt, b.txt" );
	EXPECT_TRUE( model.describe( *history.entries()[1].content ).starts_with( "Image 30 × 20, " ) );
	model.refresh( "image" );
	ASSERT_EQ( model.rowCount(), size_t( 1 ) );
	EXPECT_TRUE( model.content( model.index( 0 ) ) == history.entries()[1].content );
	model.refresh( "b.TXT" );
	ASSERT_EQ( model.rowCount(), size_t( 1 ) );
	EXPECT_TRUE( model.content( model.index( 0 ) ) == history.entries()[0].content );
	EXPECT_TRUE( model.content( {} ) == nullptr );
}
