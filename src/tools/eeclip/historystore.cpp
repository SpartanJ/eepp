#include "historystore.hpp"

#include <algorithm>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sha256.hpp>
#include <set>

namespace EEClip {

using namespace EE::System;

namespace {

// JSON escapes can take six bytes for each control character.
constexpr size_t MaxFileSize = 2 * 6 * History::MaxBytes;

constexpr size_t KeyLength = std::tuple_size_v<SHA256::Digest> * 2;

bool isKey( std::string_view name ) {
	return name.size() == KeyLength &&
		   name.find_first_not_of( "0123456789abcdefABCDEF" ) == std::string_view::npos;
}

} // namespace

HistoryStore::HistoryStore( std::string directory ) : mDirectory( std::move( directory ) ) {
	if ( mDirectory.empty() )
		return;
	FileSystem::dirAddSlashAtEnd( mDirectory );
	mFile = mDirectory + "history.json";
	mDataDirectory = mDirectory + "history/";
}

std::vector<HistoryEntry> HistoryStore::load() {
	if ( !available() || !FileSystem::fileExists( mFile ) )
		return {};
	std::string data;
	if ( FileSystem::fileGetPrivate( mFile, data, MaxFileSize ) ) {
		size_t remaining = 2 * History::MaxBytes;
		auto entries = History::parse(
			data, [this, &remaining]( const std::string& key ) -> std::optional<ClipboardData> {
				std::string bytes;
				if ( !isKey( key ) ||
					 !FileSystem::fileGetPrivate( mDataDirectory + key, bytes, remaining ) )
					return {};
				remaining -= bytes.size();
				return ClipboardData( bytes.begin(), bytes.end() );
			} );
		if ( entries )
			return std::move( *entries );
	}
	const auto kept = mFile + ".invalid";
	Log::warning( "eeclip could not read its history. The file was kept as %s", kept );
	if ( !FileSystem::fileMove( mFile, kept ) )
		mFile.clear();
	return {};
}

void HistoryStore::run( Executor::Function function ) {
	if ( !mWorker )
		mWorker = ThreadPool::createUnique( 1 );
	mWorker->run( std::move( function ) );
}

void HistoryStore::save( std::vector<HistoryEntry> entries ) {
	if ( available() )
		run( [this, entries = std::move( entries )] { write( entries ); } );
}

void HistoryStore::write( const std::vector<HistoryEntry>& entries ) {
	for ( const auto& directory : { mDirectory, mDataDirectory } ) {
		if ( !FileSystem::isDirectory( directory ) )
			FileSystem::makeDir( directory, true, 0700 );
	}
	// The list is written once it can name files that exist.
	Keys saved;
	bool complete = true;
	for ( const auto& entry : entries ) {
		if ( const auto existing = mSaved.find( entry.content ); existing != mSaved.end() ) {
			saved.insert( *existing );
			continue;
		}
		auto& keys = saved[entry.content];
		for ( const auto& format : entry.content->formats ) {
			const std::string_view bytes( reinterpret_cast<const char*>( format.data.data() ),
										  format.data.size() );
			const auto key = std::string( SHA256::fromString( bytes ).toHexString().data() );
			const auto file = mDataDirectory + key;
			if ( !FileSystem::fileExists( file ) &&
				 !FileSystem::fileWriteAtomicPrivate( file, bytes ) )
				complete = false;
			keys.push_back( key );
		}
	}
	complete = complete &&
			   FileSystem::fileWriteAtomicPrivate(
				   mFile, History::serialize( entries, [&saved]( const auto& content, size_t i ) {
					   return saved.at( content )[i];
				   } ) );
	if ( !complete ) {
		// The previous list still needs its files.
		Log::warning( "eeclip could not save its history" );
		return;
	}
	mSaved = std::move( saved );
	removeUnused();
}

void HistoryStore::removeUnused() const {
	if ( !FileSystem::isDirectory( mDataDirectory ) )
		return;
	std::set<std::string_view> used;
	for ( const auto& [content, keys] : mSaved )
		used.insert( keys.begin(), keys.end() );
	for ( const auto& name : FileSystem::filesGetInPath( mDataDirectory ) ) {
		if ( isKey( name ) && !used.contains( name ) &&
			 !FileSystem::fileRemove( mDataDirectory + name ) )
			Log::warning( "eeclip could not delete data of its saved history" );
	}
}

void HistoryStore::erase() {
	if ( !available() )
		return;
	run( [this] {
		if ( FileSystem::fileExists( mFile ) && !FileSystem::fileRemove( mFile ) )
			Log::warning( "eeclip could not delete its saved history" );
		mSaved.clear();
		removeUnused();
	} );
}

} // namespace EEClip
