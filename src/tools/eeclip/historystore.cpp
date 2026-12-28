#include "historystore.hpp"

#include <algorithm>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sha256.hpp>
#include <set>
#include <utility>

namespace EEClip {

using namespace EE::System;

namespace {

// JSON escapes can take six bytes for each control character.
constexpr size_t MaxFileSize = 2 * 6 * History::MaxBytes;

/** Starts the encrypted file. The parameters of the key and the encrypted list follow. */
constexpr std::string_view Signature{ "EECLIPH1" };

constexpr size_t KeyLength = std::tuple_size_v<SHA256::Digest> * 2;

bool isKey( std::string_view name ) {
	return name.size() == KeyLength &&
		   name.find_first_not_of( "0123456789abcdefABCDEF" ) == std::string_view::npos;
}

void removeFile( const std::string& file ) {
	if ( FileSystem::fileExists( file ) && !FileSystem::fileRemove( file ) )
		Log::warning( "eeclip could not delete a file of its saved history" );
}

/** A file that could not be read, kept aside. */
std::string invalidFile( const std::string& file ) {
	return file + ".invalid";
}

} // namespace

HistoryStore::HistoryStore( std::string directory ) : mDirectory( std::move( directory ) ) {
	if ( mDirectory.empty() )
		return;
	FileSystem::dirAddSlashAtEnd( mDirectory );
	mFile = mDirectory + "history.json";
	mEncryptedFile = mDirectory + "history.encrypted";
	mDataDirectory = mDirectory + "history/";
}

bool HistoryStore::hasPlain() const {
	return available() && FileSystem::fileExists( mFile );
}

bool HistoryStore::hasEncrypted() const {
	return available() && FileSystem::fileExists( mEncryptedFile );
}

std::optional<std::vector<HistoryEntry>> HistoryStore::parse( std::string_view list,
															  const EncryptionKey* key ) const {
	size_t remaining = 2 * History::MaxBytes;
	return History::parse(
		list, [this, key, &remaining]( const std::string& name ) -> std::optional<ClipboardData> {
			std::string bytes;
			if ( !isKey( name ) ||
				 !FileSystem::fileGetPrivate( mDataDirectory + name, bytes,
											  remaining + EncryptionKey::Overhead ) )
				return {};
			if ( key ) {
				auto decrypted = key->decrypt( bytes, name );
				if ( !decrypted )
					return {};
				bytes = std::move( *decrypted );
			}
			if ( bytes.size() > remaining )
				return {};
			remaining -= bytes.size();
			return ClipboardData( bytes.begin(), bytes.end() );
		} );
}

std::vector<HistoryEntry> HistoryStore::load() {
	if ( !hasPlain() )
		return {};
	std::string data;
	if ( FileSystem::fileGetPrivate( mFile, data, MaxFileSize ) ) {
		if ( auto entries = parse( data, nullptr ) )
			return std::move( *entries );
	}
	const auto kept = invalidFile( mFile );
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

void HistoryStore::unlock( std::string password,
						   std::function<void( Unlock, std::vector<HistoryEntry> )> done ) {
	run( [this, password = std::move( password ), done = std::move( done )] {
		std::string data;
		std::optional<EncryptionKey> key;
		constexpr auto HeaderSize = Signature.size() + EncryptionKey::ParametersSize;
		if ( hasEncrypted() && FileSystem::fileGetPrivate( mEncryptedFile, data, MaxFileSize ) &&
			 data.size() >= HeaderSize && data.starts_with( Signature ) ) {
			key = EncryptionKey::fromPassword(
				password, std::string_view( data ).substr( Signature.size(),
														   EncryptionKey::ParametersSize ) );
		}
		if ( !key ) {
			done( Unlock::Unreadable, {} );
			return;
		}
		const std::string_view file( data );
		const auto list = key->decrypt( file.substr( HeaderSize ), file.substr( 0, HeaderSize ) );
		if ( !list ) {
			done( Unlock::WrongPassword, {} );
			return;
		}
		auto entries = parse( *list, &*key );
		if ( !entries ) {
			done( Unlock::Unreadable, {} );
			return;
		}
		mKey = std::move( key );
		mSaved.clear();
		done( Unlock::Done, std::move( *entries ) );
	} );
}

void HistoryStore::protect( std::optional<std::string> password, std::vector<HistoryEntry> entries,
							std::function<void( bool )> done ) {
	run( [this, password = std::move( password ), entries = std::move( entries ),
		  done = std::move( done )] {
		auto key = password ? EncryptionKey::fromPassword( *password ) : std::nullopt;
		if ( !available() || locked() || ( password && !key ) ) {
			done( false );
			return;
		}
		std::swap( mKey, key );
		auto saved = std::exchange( mSaved, {} );
		const bool written = write( entries );
		if ( !written ) {
			mKey = std::move( key );
			mSaved = std::move( saved );
		}
		done( written );
	} );
}

void HistoryStore::save( std::vector<HistoryEntry> entries ) {
	if ( !available() )
		return;
	run( [this, entries = std::move( entries )] {
		if ( !locked() )
			write( entries );
	} );
}

bool HistoryStore::write( const std::vector<HistoryEntry>& entries ) {
	for ( const auto& directory : { mDirectory, mDataDirectory } ) {
		if ( !FileSystem::isDirectory( directory ) )
			FileSystem::makeDir( directory, true, 0700 );
	}
	const auto writeFile = [this]( const std::string& file, std::string_view data,
								   std::string_view context, std::string_view header = {} ) {
		if ( !mKey )
			return FileSystem::fileWriteAtomicPrivate( file, data );
		const auto encrypted = mKey->encrypt( data, context );
		return encrypted &&
			   FileSystem::fileWriteAtomicPrivate( file, std::string( header ) + *encrypted );
	};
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
			// The hash of a content would let anybody check a guess of what was copied.
			const auto name = mKey ? SHA256::hexDigest( mKey->hash( bytes ) )
								   : SHA256::fromString( bytes ).toHexString();
			const std::string key( name.data() );
			const auto file = mDataDirectory + key;
			if ( !FileSystem::fileExists( file ) && !writeFile( file, bytes, key ) )
				complete = false;
			keys.push_back( key );
		}
	}
	const auto header =
		mKey ? std::string( Signature ).append( mKey->parameters() ) : std::string();
	complete =
		complete && writeFile( mKey ? mEncryptedFile : mFile,
							   History::serialize( entries,
												   [&saved]( const auto& content, size_t i ) {
													   return saved.at( content )[i];
												   } ),
							   header, header );
	if ( !complete ) {
		// The previous list still needs its files.
		Log::warning( "eeclip could not save its history" );
		return false;
	}
	if ( mKey ) {
		removeFile( mFile );
		removeFile( invalidFile( mFile ) );
	} else {
		removeFile( mEncryptedFile );
	}
	mSaved = std::move( saved );
	removeUnused();
	return true;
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
		for ( const auto& file : { mFile, invalidFile( mFile ), mEncryptedFile } )
			removeFile( file );
		mKey.reset();
		mSaved.clear();
		removeUnused();
	} );
}

} // namespace EEClip
