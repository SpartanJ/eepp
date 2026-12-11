#include <eepp/vfs/providers/archiveprovider.hpp>

#include <algorithm>
#include <array>
#include <eepp/core/containers.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/vfs/archive/libarchive.hpp>
#include <eepp/vfs/detail/archiveextraction.hpp>
#include <eepp/vfs/detail/archivelocation.hpp>
#include <eepp/vfs/detail/memoryhandles.hpp>
#include <eepp/vfs/path.hpp>
#include <eepp/vfs/providers/localprovider.hpp>
#include <limits>
#include <mutex>

namespace EE { namespace VFS {

using detail::ArchiveExtraction;
using detail::ArchiveIndexProgressCallback;
using detail::ArchiveInput;
using detail::ArchiveLocation;
using detail::ArchiveVolume;
using detail::LibArchive;
using detail::LibArchiveReader;

namespace {
constexpr ProviderCapabilities ArchiveCapabilities =
	VFSCapability::Read | VFSCapability::List | VFSCapability::Seek | VFSCapability::CaseSensitive;
constexpr size_t MaxEntries = 262144;
constexpr size_t MaxMetadata = 64 * 1024 * 1024;
constexpr Uint64 NoEntry = std::numeric_limits<Uint64>::max();
constexpr size_t MaxVolumes = 65536;

VFSError readOnly( const URI& uri ) {
	return VFSError( VFSErrorCode::ReadOnly, uri, "Archives are read-only" );
}

VFSResult<bool> hasZipEnd( std::span<const ArchiveVolume> volumes, const URI& uri,
						   const CancellationToken& token ) {
	// The final record of a byte-split ZIP can itself cross a part boundary.
	auto tail = std::make_unique_for_overwrite<Uint8[]>( ArchiveInput::ZipTailSize );
	std::span<Uint8> remaining( tail.get(), ArchiveInput::ZipTailSize );
	for ( size_t i = volumes.size(); i > 0 && !remaining.empty(); --i ) {
		if ( token.isCancellationRequested() )
			return Err( cancelledError( uri ) );
		ArchiveInput input( volumes[i - 1].path );
		const auto count = input.readTail( remaining );
		if ( !input.isOpen() || ( input.size() > 0 && count == 0 ) )
			return Err( VFSError( VFSErrorCode::IO, URI::fromFSPath( volumes[i - 1].path ),
								  "Could not read ZIP volume" ) );
		remaining = remaining.first( remaining.size() - count );
	}
	const std::span<const Uint8> bytes( tail.get() + remaining.size(),
										ArchiveInput::ZipTailSize - remaining.size() );
	return Ok( ArchiveInput::zipLastDisk( bytes ) == 0 );
}

VFSResult<std::vector<ArchiveVolume>> findVolumes( const std::string& path,
												   const VFSFileInfo& metadata, const URI& uri,
												   CancellationToken token ) {
	std::vector<ArchiveVolume> volumes;
	const std::string_view name( path );
	const auto extension = name.substr( name.find_last_of( '.' ) + 1 );
	const bool nativeZip = String::iequals( extension, "zip" );
	const bool numberedZip =
		name.size() >= 8 && String::iequals( name.substr( name.size() - 8 ), ".zip.001" );
	const bool numbered7z =
		name.size() >= 7 && String::iequals( name.substr( name.size() - 7 ), ".7z.001" );
	const bool rar = String::iequals( extension, "rar" );
	if ( name.size() < 4 || ( !nativeZip && !numberedZip && !numbered7z && !rar ) )
		return Ok( std::move( volumes ) );

	ArchiveInput first( path );
	const auto format = rar ? first.rarVolume() : ArchiveInput::Rar::None;
	const auto lastDisk = nativeZip ? first.zipLastDisk().value_or( 0 ) : 0;
	if ( ( rar && format == ArchiveInput::Rar::None ) || ( nativeZip && lastDisk == 0 ) )
		return Ok( std::move( volumes ) );
	if ( lastDisk >= MaxVolumes )
		return Err( VFSError( VFSErrorCode::Unsupported, uri, "Archive volume limit exceeded" ) );

	const bool oldRarNaming = format == ArchiveInput::Rar::Rar4OldNaming;
	std::string_view prefix, suffix;
	size_t width = nativeZip || oldRarNaming ? 2 : 3;
	if ( rar && !oldRarNaming ) {
		const size_t end = name.size() - 4;
		const size_t digits = name.find_last_not_of( "0123456789", end - 1 ) + 1;
		if ( digits < 5 || digits == end || name[end - 1] != '1' ||
			 name.find_first_not_of( '0', digits ) != end - 1 ||
			 !String::iequals( name.substr( digits - 5, 5 ), ".part" ) )
			return Ok( std::move( volumes ) );
		prefix = name.substr( 0, digits );
		suffix = name.substr( end );
		width = end - digits;
	} else {
		prefix = name.substr( 0, name.size() - 3 );
	}

	const auto sevenZipSize = numbered7z ? first.sevenZipSize() : std::nullopt;
	Uint64 size = metadata.size().value_or( 0 );
	if ( !nativeZip )
		volumes.push_back( { path, metadata.revision } );
	// Old RAR volume extensions run from .r00 through .r99, then .s00 and so on.
	constexpr size_t LastOldRarVolume = ( 'z' - 'r' + 1 ) * 100 - 1;
	const size_t start = oldRarNaming ? 0 : nativeZip ? 1 : 2;
	const size_t end = oldRarNaming ? LastOldRarVolume : nativeZip ? lastDisk : MaxVolumes;
	for ( size_t number = start; number <= end; ++number ) {
		if ( token.isCancellationRequested() )
			return Err( cancelledError( uri ) );
		const auto index = std::to_string( oldRarNaming ? number % 100 : number );
		std::string next( prefix );
		if ( nativeZip || oldRarNaming )
			next += static_cast<char>( name[prefix.size()] + ( oldRarNaming ? number / 100 : 0 ) );
		if ( width > index.size() )
			next.append( width - index.size(), '0' );
		next += index;
		next += suffix;
		auto backing = URI::fromFSPath( next );
		auto info = LocalProvider::statSync( backing, next, true );
		if ( ( nativeZip || oldRarNaming ) && !info && info.error().is( VFSErrorCode::NotFound ) ) {
			// The selected archive may have been renamed without changing its siblings' case.
			auto& letter = next[prefix.size()];
			letter += letter >= 'a' && letter <= 'z' ? 'A' - 'a' : 'a' - 'A';
			auto alternative = URI::fromFSPath( next );
			auto alternateInfo = LocalProvider::statSync( alternative, next, true );
			if ( alternateInfo || !alternateInfo.error().is( VFSErrorCode::NotFound ) ) {
				backing = std::move( alternative );
				info = std::move( alternateInfo );
			}
		}
		if ( !info ) {
			if ( !info.error().is( VFSErrorCode::NotFound ) )
				return Err( std::move( info ).error() );
			if ( nativeZip )
				return Err( VFSError( VFSErrorCode::NotFound, backing, "Missing ZIP volume" ) );
			if ( numberedZip ) {
				auto complete = hasZipEnd( volumes, uri, token );
				if ( !complete )
					return Err( std::move( complete ).error() );
				if ( !complete.value() )
					return Err( VFSError( VFSErrorCode::NotFound, backing, "Missing ZIP volume" ) );
			}
			if ( sevenZipSize && size < *sevenZipSize )
				return Err( VFSError( VFSErrorCode::NotFound, backing, "Missing 7z volume" ) );
			if ( rar && ( volumes.size() == 1
							  ? first.rarContinues( format )
							  : ArchiveInput( volumes.back().path ).rarContinues( format ) ) )
				return Err( VFSError( VFSErrorCode::NotFound, backing, "Missing RAR volume" ) );
			if ( volumes.size() == 1 )
				volumes.clear();
			return Ok( std::move( volumes ) );
		}
		if ( !info.value().isRegularFile() )
			return Err( VFSError( VFSErrorCode::InvalidOperation, backing,
								  "Archive volume is not a regular file" ) );
		if ( numbered7z ) {
			const auto bytes = info.value().size().value_or( 0 );
			if ( bytes > std::numeric_limits<Uint64>::max() - size )
				return Err(
					VFSError( VFSErrorCode::Unsupported, uri, "Archive volume size overflow" ) );
			size += bytes;
		}
		volumes.push_back( { std::move( next ), info.value().revision } );
	}
	if ( nativeZip ) {
		volumes.push_back( { path, metadata.revision } );
		return Ok( std::move( volumes ) );
	}
	if ( oldRarNaming && !ArchiveInput( volumes.back().path ).rarContinues( format ) )
		return Ok( std::move( volumes ) );
	return Err( VFSError( VFSErrorCode::Unsupported, uri, "Archive volume limit exceeded" ) );
}

struct ArchiveNode {
	VFSFileInfo info;
	std::vector<size_t> children;
	std::string hardLink;
	Uint64 entry = NoEntry;
};

// Key each component by its parent. A deep shared prefix is stored once in the tree.
template <typename Name> struct ArchiveChildKey {
	Name name;
	Uint32 parent;

	template <typename Other> bool operator==( const ArchiveChildKey<Other>& other ) const {
		return parent == other.parent && name == other.name;
	}
};

struct ArchiveChildHash {
	using is_transparent = void;
	template <typename Name> size_t operator()( const ArchiveChildKey<Name>& key ) const {
		return hashCombine( std::hash<std::string_view>{}( key.name ), key.parent );
	}
};

using ArchiveChild = ArchiveChildKey<std::string>;
using ArchiveChildView = ArchiveChildKey<std::string_view>;

/** Where a closed member's reader waits, positioned after its entry, for an open of a later one. */
class ArchiveReaderSlot {
  public:
	/** @param anyDecoder Keep every decoder. The index's shared slot keeps only bounded TAR
	 * decoders, suspended so that an idle reader holds no descriptor. */
	explicit ArchiveReaderSlot( bool anyDecoder ) : mAnyDecoder( anyDecoder ) {}

	/** The waiting reader if it is positioned before entry; its position goes to position. */
	std::unique_ptr<LibArchiveReader> take( Uint64 entry, Uint64& position ) {
		std::lock_guard<std::mutex> lock( mMutex );
		if ( !mReader || mEntry >= entry )
			return {};
		position = mEntry;
		return std::move( mReader );
	}

	/** Keeps reader, positioned at entry, in place of the waiting one. Call it where the
	 * archive's calls run. */
	void recycle( std::unique_ptr<LibArchiveReader> reader, Uint64 entry ) {
		if ( !mAnyDecoder && ( !reader->canReuse() || !reader->suspend() ) )
			return;
		std::unique_ptr<LibArchiveReader> retired;
		{
			std::lock_guard<std::mutex> lock( mMutex );
			retired = std::move( mReader );
			mReader = std::move( reader );
			mEntry = entry;
		}
		// Native reader teardown never holds the slot lock.
	}

	std::unique_ptr<LibArchiveReader> release() {
		std::lock_guard<std::mutex> lock( mMutex );
		return std::move( mReader );
	}

  private:
	std::mutex mMutex;
	std::unique_ptr<LibArchiveReader> mReader;
	Uint64 mEntry = NoEntry;
	bool mAnyDecoder;
};

/** Immutable index; readers are independent and retain the library and revision they opened. */
struct ArchiveIndex {
	std::string path;
	std::vector<ArchiveVolume> volumes;
	std::vector<ArchiveNode> nodes;
	UnorderedMap<ArchiveChild, Uint32, ArchiveChildHash, std::equal_to<>> childrenByName;
	std::shared_ptr<LibArchive> library;
	FileRevision revision;
	LocalIOScheduler::Route route;
	/** At most one idle reader is kept, allowing sequential copies to advance without replaying
	 * each entry's archive prefix. */
	ArchiveReaderSlot idle{ false };

	VFSResult<size_t> find( std::string member, const URI& uri, bool follow = true,
							std::string* resolved = nullptr ) const {
		// Resolve links only within the archive. URI normalization clamps parent components at
		// the member root; no target is ever passed to a native filesystem API.
		for ( size_t links = 0; links <= 40; ++links ) {
			size_t start = 0;
			Uint32 child = 0;
			bool redirected = false;
			while ( start < member.size() ) {
				size_t end = member.find( '/', start );
				if ( end == std::string::npos )
					end = member.size();
				auto found = childrenByName.find( ArchiveChildView{
					std::string_view( member ).substr( start, end - start ), child } );
				if ( found == childrenByName.end() )
					return Err( VFSError( VFSErrorCode::NotFound, uri ) );
				child = found->second;
				const auto& node = nodes[child];
				if ( ( node.info.isSymlink() && ( follow || end < member.size() ) ) ||
					 !node.hardLink.empty() ) {
					const std::string& target =
						node.hardLink.empty() ? node.info.symlinkTarget : node.hardLink;
					if ( target.empty() || target.size() > 4096 ||
						 target.find_first_of( "\\:" ) != std::string::npos )
						return Err(
							VFSError( VFSErrorCode::Unsupported, uri, "Invalid archive link" ) );
					std::string path;
					if ( !node.hardLink.empty() || target.front() == '/' )
						path = "/" + target;
					else
						path = "/" + member.substr( 0, start ) + target;
					path += member.substr( end );
					URI normalized;
					normalized.setRawPath( std::move( path ) );
					normalized.normalize();
					member = normalized.getPath();
					while ( !member.empty() && member.front() == '/' )
						member.erase( member.begin() );
					redirected = true;
					break;
				}
				if ( end < member.size() && !node.info.isDirectory() )
					return Err( VFSError( VFSErrorCode::NotDirectory, uri ) );
				start = end + 1;
			}
			if ( redirected )
				continue;
			if ( uri.getPath().ends_with( '/' ) && !nodes[child].info.isDirectory() )
				return Err( VFSError( VFSErrorCode::NotDirectory, uri ) );
			if ( resolved )
				*resolved = std::move( member );
			return Ok( static_cast<size_t>( child ) );
		}
		return Err( VFSError( VFSErrorCode::TooManySymlinks, uri ) );
	}

	VFSResult<void> index( LibArchiveReader& reader, const URI& uri, CancellationToken token,
						   ArchiveIndexProgressCallback& onProgress ) {
		const auto hashRevision = []( const FileRevision& value ) {
			return std::hash<std::string_view>{}(
				{ reinterpret_cast<const char*>( value.data() ), value.size() } );
		};
		size_t stamp = hashRevision( revision );
		for ( const auto& volume : volumes )
			stamp = hashCombine( stamp, hashRevision( volume.revision ) );
		const auto directoryRevision =
			volumes.empty() ? revision : FileRevision::fromValues( { stamp } );
		VFSFileInfo root;
		root.name = "/";
		root.type = FileType::Directory;
		root.revision = directoryRevision;
		nodes.push_back( { std::move( root ), {}, {}, NoEntry } );
		size_t budget = MaxMetadata;
		System::Clock progressClock;
		for ( Uint64 ordinal = 0;; ++ordinal ) {
			auto next = reader.next( token );
			if ( !next )
				return Err( std::move( next ).error() );
			if ( !next.value() )
				break;
			if ( ordinal >= MaxEntries )
				return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
									  "Archive has too many entries" ) );
			if ( onProgress && ( ordinal == 0 ||
								 progressClock.getElapsedTime() >= System::Milliseconds( 200 ) ) ) {
				progressClock.restart();
				onProgress( ordinal + 1 );
			}
			const char* raw = reader.path();
			if ( !raw )
				return Err( VFSError( VFSErrorCode::Unsupported, uri,
									  "Archive filename cannot be decoded as UTF-8" ) );
			std::string_view name( raw );
			while ( name.starts_with( "./" ) )
				name.remove_prefix( 2 );
			if ( name == "." || name.empty() )
				continue;
			if ( !ArchiveLocation::safeEntry( name ) )
				continue;
			if ( name.ends_with( '/' ) )
				name.remove_suffix( 1 );
			auto info = reader.info();
			if ( !info )
				return Err( std::move( info ).error() );
			VFSFileInfo metadata = std::move( info ).value();
			const char* hardLink = reader.hardLink();
			if ( metadata.symlinkTarget.size() > 4096 ||
				 ( hardLink && std::char_traits<char>::length( hardLink ) > 4096 ) )
				return Err(
					VFSError( VFSErrorCode::InvalidOperation, uri, "Archive link is too long" ) );
			size_t start = 0;
			Uint32 parent = 0;
			while ( start < name.size() ) {
				size_t end = name.find( '/', start );
				if ( end == std::string_view::npos )
					end = name.size();
				bool last = end == name.size();
				bool folder = !last || metadata.isDirectory();
				const auto component = name.substr( start, end - start );
				auto found = childrenByName.find( ArchiveChildView{ component, parent } );
				Uint32 node;
				if ( found == childrenByName.end() ) {
					// Include both name copies, hash table and child list overhead, and growth
					// slack.
					const size_t cost = 2 * ( sizeof( ArchiveNode ) + sizeof( ArchiveChild ) + 32 +
											  2 * component.size() );
					if ( nodes.size() >= MaxEntries || cost > budget )
						return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
											  "Archive metadata budget exceeded" ) );
					budget -= cost;
					node = static_cast<Uint32>( nodes.size() );
					childrenByName.emplace( ArchiveChild{ std::string( component ), parent },
											node );
					nodes[parent].children.push_back( node );
					VFSFileInfo info;
					info.name = component;
					info.type = folder ? FileType::Directory : FileType::Unknown;
					info.hidden = info.name.starts_with( '.' );
					info.revision = directoryRevision;
					nodes.push_back( { std::move( info ), {}, {}, NoEntry } );
				} else {
					node = found->second;
				}
				auto& value = nodes[node];
				if ( folder && !value.info.isDirectory() ) {
					VFSFileInfo directory;
					directory.name = std::move( value.info.name );
					directory.hidden = value.info.hidden;
					directory.type = FileType::Directory;
					directory.revision = directoryRevision;
					value.info = std::move( directory );
					value.entry = NoEntry;
					value.hardLink.clear();
				}
				// As with ZIP, directories win collisions and duplicate files keep the first.
				if ( last && ( folder || !value.info.isDirectory() ) && value.entry == NoEntry ) {
					size_t cost =
						2 * ( metadata.symlinkTarget.size() +
							  ( hardLink ? std::char_traits<char>::length( hardLink ) : 0 ) );
					if ( cost > budget )
						return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
											  "Archive metadata budget exceeded" ) );
					budget -= cost;
					metadata.name = std::move( value.info.name );
					metadata.hidden = metadata.name.starts_with( '.' );
					metadata.revision = FileRevision::fromValues( { stamp, ordinal } );
					value.info = std::move( metadata );
					value.entry = ordinal;
					if ( hardLink )
						value.hardLink = hardLink;
				}
				parent = node;
				start = end + 1;
			}
		}
		return Ok();
	}

	/** child as a listing of its parent reports it: a hard link takes its target's metadata, and a
	 * symbolic link its target's type and size. */
	VFSFileInfo listedInfo( size_t child, const std::string& parent ) const {
		auto info = nodes[child].info;
		if ( !info.isSymlink() && nodes[child].hardLink.empty() )
			return info;
		// Without the listed directory's URI: its trailing slash would require a directory target.
		auto target = find( parent.empty() ? info.name : parent + "/" + info.name, URI() );
		if ( !target )
			return info;
		if ( !nodes[child].hardLink.empty() ) {
			std::string name = std::move( info.name );
			info = nodes[target.value()].info;
			info.name = std::move( name );
			info.hidden = info.name.starts_with( '.' );
		} else {
			info.targetType = nodes[target.value()].info.type;
			if ( auto size = nodes[target.value()].info.size() )
				info.setSize( *size );
		}
		return info;
	}

	/** A reader positioned at node's entry: slot's waiting reader when it is before the entry,
	 * otherwise a new one. Blocking: call it where the archive's calls run. */
	VFSResult<std::unique_ptr<LibArchiveReader>>
	openReader( size_t node, const URI& uri, CancellationToken token, ArchiveReaderSlot* slot ) {
		auto current = LocalProvider::statSync( URI::fromFSPath( path ), path, true );
		if ( !current || current.value().revision != revision )
			return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
								  "Archive changed while opening entry" ) );
		Uint64 position = NoEntry;
		auto reader = slot ? slot->take( nodes[node].entry, position ) : nullptr;
		Uint64 first = 0;
		if ( reader ) {
			first = position + 1;
			reader->setURI( uri );
			auto resumed = reader->resume( token );
			if ( !resumed )
				return Err( std::move( resumed ).error() );
		} else {
			reader = std::make_unique<LibArchiveReader>( library, path, volumes, uri );
			auto opened = reader->open( token );
			if ( !opened )
				return Err( std::move( opened ).error() );
		}
		current = LocalProvider::statSync( URI::fromFSPath( path ), path, true );
		if ( !current || current.value().revision != revision )
			return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
								  "Archive changed while opening entry" ) );
		reader->setURI( uri );
		for ( Uint64 i = first; i <= nodes[node].entry; ++i ) {
			auto next = reader->next( token );
			if ( !next )
				return Err( std::move( next ).error() );
			if ( !next.value() )
				return Err( VFSError( VFSErrorCode::IO, uri, "Archive entry is missing" ) );
		}
		return Ok( std::move( reader ) );
	}
};

class ArchiveFile : public FileHandleImpl, public std::enable_shared_from_this<ArchiveFile> {
  public:
	/** @param slot Where close() leaves the reader for a later entry. */
	ArchiveFile( std::shared_ptr<LocalIOScheduler> scheduler, std::shared_ptr<ArchiveIndex> index,
				 std::unique_ptr<LibArchiveReader> reader, std::shared_ptr<ArchiveReaderSlot> slot,
				 size_t node, URI uri ) :
		mScheduler( std::move( scheduler ) ),
		mIndex( std::move( index ) ),
		mReader( std::move( reader ) ),
		mSlot( std::move( slot ) ),
		mUri( std::move( uri ) ),
		mNode( static_cast<Uint32>( node ) ) {}

	VFSTask<size_t> read( Uint64 offset, std::span<Uint8> data, CancellationToken token ) override {
		auto work = [self = shared_from_this(), offset,
					 token]( std::span<Uint8> buffer ) -> VFSResult<size_t> {
			std::lock_guard<std::mutex> lock( self->mMutex );
			auto result = self->readInto( offset, buffer, token );
			if ( !result )
				self->mReusable = false;
			return result;
		};
		if ( !mIndex->route.isNetworkMount() ) {
			return mScheduler->submit<size_t>(
				mIndex->route,
				[work = std::move( work ), data]() mutable { return work( data ); } );
		}
		// A mount can return after its timeout, when data no longer exists. Commit only if
		// this call still owns completion; its work touches an independent buffer.
		return mScheduler->submitCommitted<size_t>(
			mIndex->route,
			[work = std::move( work ),
			 size = data.size()]() mutable -> VFSResult<std::vector<Uint8>> {
				std::vector<Uint8> buffer( size );
				auto result = work( buffer );
				if ( !result )
					return Err( std::move( result ).error() );
				buffer.resize( result.value() );
				return Ok( std::move( buffer ) );
			},
			[data]( VFSResult<std::vector<Uint8>>&& result ) -> VFSResult<size_t> {
				if ( !result )
					return Err( std::move( result ).error() );
				std::copy( result.value().begin(), result.value().end(), data.begin() );
				return Ok( result.value().size() );
			} );
	}

	VFSTask<size_t> write( Uint64, std::span<const Uint8>, CancellationToken ) override {
		return readyError<size_t>( readOnly( mUri ) );
	}

	VFSTask<void> truncate( Uint64 ) override { return readyError<void>( readOnly( mUri ) ); }

	VFSTask<void> flush() override { return readyValue<void>(); }

	VFSTask<VFSFileInfo> stat() override {
		return readyValue<VFSFileInfo>( mIndex->nodes[mNode].info );
	}

	VFSTask<void> close() override {
		return mScheduler->submit<void>(
			mIndex->route, [self = shared_from_this()]() -> VFSResult<void> {
				std::lock_guard<std::mutex> lock( self->mMutex );
				if ( self->mReusable && self->mReader ) {
					self->mSlot->recycle( std::move( self->mReader ),
										  self->mIndex->nodes[self->mNode].entry );
				}
				self->mReader.reset();
				return Ok();
			} );
	}

	ProviderCapabilities capabilities() const override { return ArchiveCapabilities; }

  private:
	VFSResult<size_t> readInto( Uint64 offset, std::span<Uint8> data, CancellationToken token ) {
		if ( token.isCancellationRequested() )
			return Err( cancelledError( mUri ) );
		if ( !mReader )
			return Err( VFSError( VFSErrorCode::InvalidOperation, mUri, "File closed" ) );
		if ( data.empty() )
			return Ok( size_t( 0 ) );
		const auto size = mIndex->nodes[mNode].info.size();
		if ( size && offset >= *size )
			return Ok( size_t( 0 ) );
		if ( offset < mPosition ) {
			auto reopened = mIndex->openReader( mNode, mUri, token, nullptr );
			if ( !reopened )
				return Err( std::move( reopened ).error() );
			mReader = std::move( reopened ).value();
			mPosition = 0;
		}
		std::array<Uint8, 16384> scratch;
		while ( mPosition < offset ) {
			auto got = mReader->read( std::span<Uint8>( scratch ).first(
										  std::min<Uint64>( scratch.size(), offset - mPosition ) ),
									  token );
			if ( !got )
				return got;
			if ( got.value() == 0 )
				return Err( VFSError( VFSErrorCode::IO, mUri, "Truncated archive entry" ) );
			mPosition += got.value();
		}
		size_t done = 0;
		const size_t wanted = size ? std::min<Uint64>( data.size(), *size - offset ) : data.size();
		while ( done < wanted ) {
			auto got = mReader->read(
				data.subspan( done, std::min<size_t>( wanted - done, 65536 ) ), token );
			if ( !got )
				return got;
			if ( got.value() == 0 ) {
				if ( size )
					return Err( VFSError( VFSErrorCode::IO, mUri, "Truncated archive entry" ) );
				break;
			}
			done += got.value();
			mPosition += got.value();
		}
		// Check the entry's end marker too: some compression/checksum errors surface only
		// when a read advances past the final output byte.
		if ( size && mPosition == *size ) {
			auto end = mReader->read( std::span<Uint8>( scratch ).first( 1 ), token );
			if ( !end )
				return end;
			if ( end.value() != 0 )
				return Err(
					VFSError( VFSErrorCode::IO, mUri, "Archive entry exceeds declared size" ) );
		}
		return Ok( done );
	}

	std::shared_ptr<LocalIOScheduler> mScheduler;
	std::shared_ptr<ArchiveIndex> mIndex;
	std::unique_ptr<LibArchiveReader> mReader;
	std::shared_ptr<ArchiveReaderSlot> mSlot;
	std::mutex mMutex;
	URI mUri;
	Uint64 mPosition = 0;
	Uint32 mNode; // The index is capped at MaxEntries, well below UINT32_MAX.
	bool mReusable = true;
};

} // namespace

namespace detail {

/** The extraction job's forward decoder, and the index whose revision its plan describes. */
class ArchiveExtractionReader {
  public:
	ArchiveExtractionReader( std::shared_ptr<LocalIOScheduler> scheduler,
							 std::shared_ptr<ArchiveIndex> index ) :
		scheduler( std::move( scheduler ) ), index( std::move( index ) ) {}

	~ArchiveExtractionReader() {
		// Native teardown can touch the backing file: run it where the archive's calls run.
		if ( auto reader = slot->release() ) {
			scheduler->submit<void>(
				index->route,
				[index = index, reader = std::move( reader )]() mutable -> VFSResult<void> {
					reader.reset();
					index.reset();
					return Ok();
				} );
		}
	}

	std::shared_ptr<LocalIOScheduler> scheduler;
	std::shared_ptr<ArchiveIndex> index;
	/** Shared with the payloads open through it, which return the decoder on close. */
	std::shared_ptr<ArchiveReaderSlot> slot{ std::make_shared<ArchiveReaderSlot>( true ) };
};

} // namespace detail

class ArchiveProviderImpl : public std::enable_shared_from_this<ArchiveProviderImpl> {
  public:
	ArchiveProviderImpl( std::shared_ptr<LocalIOScheduler> scheduler, std::string path ) :
		scheduler( std::move( scheduler ) ), mLibraryPath( std::move( path ) ) {}

	VFSResult<std::shared_ptr<LibArchive>> library( const URI& uri ) {
		std::call_once( mLoad, [&] {
			auto loaded = LibArchive::load( mLibraryPath, uri );
			if ( loaded )
				mLibrary = std::move( loaded ).value();
		} );
		if ( !mLibrary )
			return Err(
				VFSError( VFSErrorCode::Unsupported, uri,
						  "A compatible libarchive 3.x runtime library is not available" ) );
		return Ok( mLibrary );
	}

	template <typename T, typename F>
	VFSTask<T> run( const URI& uri, CancellationToken token, F&& fn,
					ArchiveIndexProgressCallback onIndexProgress = {} ) {
		if ( token.isCancellationRequested() )
			return readyError<T>( cancelledError( uri ) );
		auto address = ArchiveLocation::parse( uri, "archive" );
		if ( !address )
			return readyError<T>( std::move( address ).error() );
		auto native = LocalProvider::toNativePath( address.value().archive );
		if ( !native )
			return readyError<T>( std::move( native ).error() );
		std::string path = std::move( native ).value();
		std::string member = std::move( address ).value().member;
		while ( !member.empty() && member.front() == '/' )
			member.erase( member.begin() );
		while ( !member.empty() && member.back() == '/' )
			member.pop_back();
		return scheduler->submitResolved<T>(
			path, true,
			[self = shared_from_this(), uri, path, member = std::move( member ),
			 token = std::move( token ), fn = std::forward<F>( fn ),
			 onIndexProgress = std::move( onIndexProgress )]() mutable -> VFSResult<T> {
				if ( token.isCancellationRequested() )
					return Err( cancelledError( uri ) );
				auto index = self->load( path, uri, token, onIndexProgress );
				if ( !index )
					return Err( std::move( index ).error() );
				return fn( std::move( index ).value(), member, uri, token );
			} );
	}

	std::shared_ptr<LocalIOScheduler> scheduler;

  private:
	struct Cached {
		std::shared_ptr<ArchiveIndex> index;
		Uint64 used = 0;
	};

	VFSResult<std::shared_ptr<ArchiveIndex>> load( const std::string& path, const URI& uri,
												   CancellationToken token,
												   ArchiveIndexProgressCallback& onProgress ) {
		auto loaded = library( uri );
		if ( !loaded )
			return Err( std::move( loaded ).error() );
		const URI backing = URI::fromFSPath( path );
		auto before = LocalProvider::statSync( backing, path, true );
		if ( !before )
			return Err( std::move( before ).error() );
		if ( !before.value().isRegularFile() )
			return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
								  "Archive backing file is not a regular file" ) );
		const auto revision = before.value().revision;
		auto volumes = findVolumes( path, before.value(), uri, token );
		if ( !volumes )
			return Err( std::move( volumes ).error() );
		{
			std::lock_guard<std::mutex> lock( mMutex );
			for ( auto& cached : mCache ) {
				if ( cached.index && cached.index->path == path &&
					 cached.index->revision == revision &&
					 cached.index->volumes == volumes.value() ) {
					cached.used = ++mUsed;
					return Ok( cached.index );
				}
			}
		}
		if ( onProgress )
			onProgress( 0 );
		auto index = std::make_shared<ArchiveIndex>();
		index->path = path;
		index->volumes = std::move( volumes ).value();
		index->revision = revision;
		index->library = std::move( loaded ).value();
		index->route = scheduler->resolvedRouteFor( path, true );
		LibArchiveReader reader( index->library, index->path, index->volumes, uri );
		auto opened = reader.open( token );
		if ( !opened )
			return Err( std::move( opened ).error() );
		auto indexed = index->index( reader, uri, token, onProgress );
		if ( !indexed )
			return Err( std::move( indexed ).error() );
		auto after = LocalProvider::statSync( backing, path, true );
		if ( !after || after.value().revision != revision ||
			 !std::all_of( index->volumes.begin(), index->volumes.end(),
						   []( const ArchiveVolume& volume ) { return volume.isCurrent(); } ) )
			return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
								  "Archive changed while indexing" ) );
		std::shared_ptr<ArchiveIndex> retired;
		{
			std::lock_guard<std::mutex> lock( mMutex );
			auto slot = mCache.begin();
			for ( auto it = mCache.begin(); it != mCache.end(); ++it ) {
				if ( it->index && it->index->path == path ) {
					slot = it;
					break;
				}
				if ( it->used < slot->used )
					slot = it;
			}
			retired = std::move( slot->index );
			slot->index = index;
			slot->used = ++mUsed;
		}
		return Ok( std::move( index ) );
	}

	std::string mLibraryPath;
	std::shared_ptr<LibArchive> mLibrary;
	std::once_flag mLoad;
	std::mutex mMutex;
	std::array<Cached, 8> mCache;
	Uint64 mUsed = 0;
};

ArchiveProvider::ArchiveProvider( std::shared_ptr<LocalIOScheduler> scheduler,
								  std::string libraryPath ) :
	mImpl( std::make_shared<ArchiveProviderImpl>( std::move( scheduler ),
												  std::move( libraryPath ) ) ) {}

ArchiveProvider::~ArchiveProvider() = default;

URI ArchiveProvider::makeURI( const URI& archive, std::string_view member ) {
	return ArchiveLocation::make( "archive", archive, member );
}

VFSResult<URI> ArchiveProvider::archiveURI( const URI& uri ) {
	auto address = ArchiveLocation::parse( uri, "archive" );
	if ( !address )
		return Err( std::move( address ).error() );
	return Ok( std::move( address ).value().archive );
}

VFSResult<std::string> ArchiveProvider::memberPath( const URI& uri ) {
	auto address = ArchiveLocation::parse( uri, "archive" );
	if ( !address )
		return Err( std::move( address ).error() );
	return Ok( std::move( address ).value().member );
}

VFSTask<ArchiveSupport> ArchiveProvider::support( CancellationToken token ) {
	return mImpl->scheduler->submit<ArchiveSupport>(
		LocalIOScheduler::Route{},
		[impl = mImpl, token = std::move( token )]() -> VFSResult<ArchiveSupport> {
			if ( token.isCancellationRequested() )
				return Err( cancelledError( {} ) );
			auto library = impl->library( {} );
			if ( !library )
				return Err( std::move( library ).error() );
			return Ok( library.value()->support() );
		} );
}

bool ArchiveProvider::relocateURI( URI& uri, const URI& from, const URI& to ) const {
	auto address = detail::ArchiveLocation::parse( uri, scheme() );
	if ( !address || !VFSProvider::relocateURI( address.value().archive, from, to ) )
		return false;
	uri = makeURI( address.value().archive, address.value().member );
	return true;
}

ProviderCapabilities ArchiveProvider::capabilities( const URI& ) const {
	return ArchiveCapabilities;
}

VFSTask<VFSFileInfo> ArchiveProvider::stat( const URI& uri, const StatOptions& options,
											CancellationToken token ) {
	return stat( uri, options, std::move( token ), {} );
}

VFSTask<VFSFileInfo> ArchiveProvider::stat( const URI& uri, const StatOptions& options,
											CancellationToken token,
											ArchiveIndexProgressCallback onIndexProgress ) {
	return mImpl->run<VFSFileInfo>(
		uri, std::move( token ),
		[options]( const std::shared_ptr<ArchiveIndex>& index, const std::string& member,
				   const URI& uri, CancellationToken ) -> VFSResult<VFSFileInfo> {
			auto found = index->find( member, uri, options.followSymlinks );
			if ( !found )
				return Err( std::move( found ).error() );
			auto info = index->nodes[found.value()].info;
			if ( !member.empty() )
				info.name = member.substr( member.find_last_of( '/' ) + 1 );
			info.hidden = info.name.starts_with( '.' );
			return Ok( std::move( info ) );
		},
		std::move( onIndexProgress ) );
}

VFSTask<DirectoryHandle> ArchiveProvider::openDirectory( const URI& uri,
														 const DirectoryOpenOptions&,
														 CancellationToken token ) {
	return mImpl->run<DirectoryHandle>(
		uri, std::move( token ),
		[]( const std::shared_ptr<ArchiveIndex>& index, const std::string& member, const URI& uri,
			CancellationToken token ) -> VFSResult<DirectoryHandle> {
			auto found = index->find( member, uri );
			if ( !found )
				return Err( std::move( found ).error() );
			const auto& folder = index->nodes[found.value()];
			if ( !folder.info.isDirectory() )
				return Err( VFSError( VFSErrorCode::NotDirectory, uri ) );
			std::vector<VFSFileInfo> entries;
			entries.reserve( folder.children.size() );
			for ( auto child : folder.children ) {
				if ( token.isCancellationRequested() )
					return Err( cancelledError( uri ) );
				entries.push_back( index->listedInfo( child, member ) );
			}
			return Ok( DirectoryHandle(
				uri, std::make_shared<detail::VectorDirectoryImpl>( std::move( entries ) ) ) );
		} );
}

VFSTask<FileHandle> ArchiveProvider::open( const URI& uri, const OpenOptions& options,
										   CancellationToken token ) {
	if ( hasFlag( options.flags, OpenFlags::Write ) ||
		 hasFlag( options.flags, OpenFlags::Create ) ||
		 hasFlag( options.flags, OpenFlags::Truncate ) )
		return readyError<FileHandle>( readOnly( uri ) );
	return mImpl->run<FileHandle>(
		uri, std::move( token ),
		[scheduler = mImpl->scheduler]( std::shared_ptr<ArchiveIndex> index,
										const std::string& member, const URI& uri,
										CancellationToken token ) -> VFSResult<FileHandle> {
			auto found = index->find( member, uri );
			if ( !found )
				return Err( std::move( found ).error() );
			const auto& node = index->nodes[found.value()];
			if ( node.info.isDirectory() )
				return Err( VFSError( VFSErrorCode::IsDirectory, uri ) );
			if ( !node.info.isRegularFile() || node.entry == NoEntry )
				return Err( VFSError( VFSErrorCode::Unsupported, uri,
									  "Archive entry is not a regular file" ) );
			auto reader = index->openReader( found.value(), uri, token, &index->idle );
			if ( !reader )
				return Err( std::move( reader ).error() );
			// The index's slot lives as long as the index the file holds.
			std::shared_ptr<ArchiveReaderSlot> slot( index, &index->idle );
			return Ok( FileHandle(
				uri, std::make_shared<ArchiveFile>( scheduler, std::move( index ),
													std::move( reader ).value(), std::move( slot ),
													found.value(), uri ) ) );
		} );
}

VFSTask<ArchiveExtraction>
ArchiveProvider::planExtraction( const URI& uri, CancellationToken token,
								 ArchiveIndexProgressCallback onIndexProgress ) {
	return mImpl->run<ArchiveExtraction>(
		uri, std::move( token ),
		[scheduler = mImpl->scheduler]( std::shared_ptr<ArchiveIndex> index,
										const std::string& member, const URI& uri,
										CancellationToken token ) -> VFSResult<ArchiveExtraction> {
			auto found = index->find( member, uri );
			if ( !found )
				return Err( std::move( found ).error() );
			if ( !index->nodes[found.value()].info.isDirectory() )
				return Err( VFSError( VFSErrorCode::NotDirectory, uri ) );
			ArchiveExtraction plan;
			// Pairs of ( entry, position in plan.files ), sorted into archive order below.
			std::vector<std::pair<Uint64, size_t>> order;
			// A queue visits shallower directories first, so every parent precedes its children.
			std::vector<std::pair<size_t, std::string>> folders{ { found.value(), std::string() } };
			for ( size_t next = 0; next < folders.size(); ++next ) {
				if ( token.isCancellationRequested() )
					return Err( cancelledError( uri ) );
				const size_t folder = folders[next].first;
				// Moved out: adding children below can reallocate the queue.
				const std::string path = std::move( folders[next].second );
				const std::string listed = member.empty() ? path
										   : path.empty() ? member
														  : member + "/" + path;
				for ( auto child : index->nodes[folder].children ) {
					const auto& node = index->nodes[child];
					std::string childPath =
						path.empty() ? node.info.name : path + "/" + node.info.name;
					if ( node.info.isDirectory() ) {
						plan.directories.push_back( { childPath, node.info, false } );
						folders.emplace_back( child, std::move( childPath ) );
						continue;
					}
					order.emplace_back( node.entry, plan.files.size() );
					const bool streamed = node.info.type == FileType::Regular &&
										  node.hardLink.empty() && node.entry != NoEntry;
					plan.files.push_back(
						{ std::move( childPath ), index->listedInfo( child, listed ), streamed } );
				}
			}
			std::sort( order.begin(), order.end() );
			std::vector<ArchiveExtraction::Member> files;
			files.reserve( order.size() );
			for ( const auto& [entry, position] : order )
				files.push_back( std::move( plan.files[position] ) );
			plan.files = std::move( files );
			plan.reader = std::make_shared<detail::ArchiveExtractionReader>( std::move( scheduler ),
																			 std::move( index ) );
			return Ok( std::move( plan ) );
		},
		std::move( onIndexProgress ) );
}

VFSTask<FileHandle> ArchiveProvider::openExtracted( const URI& uri,
													const ArchiveExtraction& extraction,
													CancellationToken token ) {
	if ( token.isCancellationRequested() )
		return readyError<FileHandle>( cancelledError( uri ) );
	auto address = ArchiveLocation::parse( uri, "archive" );
	if ( !address )
		return readyError<FileHandle>( std::move( address ).error() );
	std::string member = std::move( address ).value().member;
	while ( !member.empty() && member.front() == '/' )
		member.erase( member.begin() );
	const auto& job = extraction.reader;
	return job->scheduler->submit<FileHandle>(
		job->index->route,
		[job, uri, member = std::move( member ),
		 token = std::move( token )]() -> VFSResult<FileHandle> {
			auto found = job->index->find( member, uri, false );
			if ( !found )
				return Err( std::move( found ).error() );
			const auto& node = job->index->nodes[found.value()];
			if ( node.info.type != FileType::Regular || !node.hardLink.empty() ||
				 node.entry == NoEntry ) {
				return Err( VFSError( VFSErrorCode::Unsupported, uri,
									  "Archive entry is not a streamed payload" ) );
			}
			auto reader = job->index->openReader( found.value(), uri, token, job->slot.get() );
			if ( !reader )
				return Err( std::move( reader ).error() );
			return Ok( FileHandle( uri, std::make_shared<ArchiveFile>(
											job->scheduler, job->index, std::move( reader ).value(),
											job->slot, found.value(), uri ) ) );
		} );
}

VFSTask<void> ArchiveProvider::mkdir( const URI& uri, const MkDirOptions&, CancellationToken ) {
	return readyError<void>( readOnly( uri ) );
}

VFSTask<void> ArchiveProvider::remove( const URI& uri, const RemoveOptions&, CancellationToken ) {
	return readyError<void>( readOnly( uri ) );
}

VFSTask<void> ArchiveProvider::rename( const URI& uri, const URI&, const RenameOptions&,
									   CancellationToken ) {
	return readyError<void>( readOnly( uri ) );
}

VFSTask<URI> ArchiveProvider::canonicalize( const URI& uri, CancellationToken token ) {
	return mImpl->run<URI>( uri, std::move( token ),
							[]( const std::shared_ptr<ArchiveIndex>& index,
								const std::string& member, const URI& uri,
								CancellationToken ) -> VFSResult<URI> {
								std::string resolved;
								auto found = index->find( member, uri, true, &resolved );
								if ( !found )
									return Err( std::move( found ).error() );
								auto backing = ArchiveProvider::archiveURI( uri );
								return Ok( ArchiveProvider::makeURI( backing.value(), resolved ) );
							} );
}

VFSTask<bool> ArchiveProvider::sameFileSystem( const URI& from, const URI& to,
											   CancellationToken token ) {
	if ( token.isCancellationRequested() )
		return readyError<bool>( cancelledError( from ) );
	if ( !VFSPath::validURI( from ) || !VFSPath::validURI( to ) )
		return readyError<bool>( VFSErrorCode::InvalidURI, to, "NUL in provider URI" );
	// Canonical URI paths include the backing archive path and the member path. Different
	// archive files remain comparable within one authority; UNC host aliases are uncertain.
	if ( from.hasSameAuthority( to ) )
		return readyValue<bool>( true );
	return readyError<bool>( VFSErrorCode::Unsupported, to,
							 "Cannot determine archive identity across provider authorities" );
}

}} // namespace EE::VFS
