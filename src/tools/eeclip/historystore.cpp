#include "historystore.hpp"

#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>

namespace EEClip {

using namespace EE::System;

namespace {

// JSON escapes can take six bytes for each control character.
constexpr size_t MaxFileSize = 2 * 6 * History::MaxBytes;

} // namespace

HistoryStore::HistoryStore( std::string directory ) : mDirectory( std::move( directory ) ) {
	if ( mDirectory.empty() )
		return;
	FileSystem::dirAddSlashAtEnd( mDirectory );
	mFile = mDirectory + "history.json";
}

std::vector<HistoryEntry> HistoryStore::load() {
	if ( !available() || !FileSystem::fileExists( mFile ) )
		return {};
	std::string data;
	if ( FileSystem::fileGetPrivate( mFile, data, MaxFileSize ) ) {
		if ( auto entries = History::parse( data ) )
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
	if ( !available() )
		return;
	run( [entries = std::move( entries ), directory = mDirectory, file = mFile] {
		if ( !FileSystem::isDirectory( directory ) )
			FileSystem::makeDir( directory, true, 0700 );
		if ( !FileSystem::fileWriteAtomicPrivate( file, History::serialize( entries ) ) )
			Log::warning( "eeclip could not save its history" );
	} );
}

void HistoryStore::erase() {
	if ( !available() )
		return;
	run( [file = mFile] {
		if ( FileSystem::fileExists( file ) && !FileSystem::fileRemove( file ) )
			Log::warning( "eeclip could not delete its saved history" );
	} );
}

} // namespace EEClip
