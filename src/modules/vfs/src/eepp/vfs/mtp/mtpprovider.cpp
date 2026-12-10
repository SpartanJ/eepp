#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include <eepp/vfs/providers/mtpprovider.hpp>

#include "mtpapi.hpp"
#include "mtpdiscovery.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <eepp/core/containers.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/system/uuid.hpp>
#include <eepp/vfs/detail/await.hpp>
#include <eepp/vfs/detail/memoryhandles.hpp>
#include <eepp/vfs/path.hpp>
#include <fcntl.h>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

namespace EE { namespace VFS {

using System::FileSystem;
using System::Milliseconds;
using System::MonotonicClock;
using System::Seconds;
using System::Sys;
using System::ThreadPool;
using System::Time;

namespace {

struct CloseTempFile {
	void operator()( std::FILE* file ) const { std::fclose( file ); }
};

using TempFile = std::unique_ptr<std::FILE, CloseTempFile>;

VFSError localError( const URI& uri, int error ) {
	return { error == ENOSPC ? VFSErrorCode::NoSpace : VFSErrorCode::IO, uri,
			 std::strerror( error ), error };
}

VFSResult<TempFile> temporaryFile( const URI& uri ) {
	TempFile file( tmpfile() );
	if ( !file || fcntl( fileno( file.get() ), F_SETFD, FD_CLOEXEC ) < 0 )
		return Err( localError( uri, errno ) );
	return Ok( std::move( file ) );
}

VFSResult<size_t> readLocal( const URI& uri, int fd, Uint64 offset, std::span<Uint8> data ) {
	if ( offset > static_cast<Uint64>( std::numeric_limits<off_t>::max() ) )
		return Err( VFSError( VFSErrorCode::InvalidOperation, uri, "Invalid file offset" ) );
	ssize_t count;
	do {
		count = pread( fd, data.data(), data.size(), static_cast<off_t>( offset ) );
	} while ( count < 0 && errno == EINTR );
	if ( count < 0 )
		return Err( localError( uri, errno ) );
	return Ok( static_cast<size_t>( count ) );
}

std::vector<std::string> pathSegments( const URI& uri ) {
	return String::split( uri.getPath(), '/' );
}

bool validURI( const URI& uri ) {
	return VFSPath::validURI( uri ) && uri.getScheme() == "mtp" && uri.getHost().empty() &&
		   uri.getUserInfo().empty() && uri.getPort() == 0 && uri.getRawQuery().empty() &&
		   uri.getFragment().empty() && ( uri.getPath().empty() || uri.getPath().front() == '/' );
}

constexpr auto DirectoryCaps = VFSCapability::List;
constexpr auto ReadCaps = VFSCapability::Read | VFSCapability::Seek | VFSCapability::RandomAccess;
constexpr auto WriteCaps = VFSCapability::Write | VFSCapability::Seek | VFSCapability::Truncate;

VFSFileInfo directoryInfo( std::string name ) {
	VFSFileInfo info;
	info.name = std::move( name );
	info.type = FileType::Directory;
	return info;
}

struct MTPObject {
	VFSFileInfo info;
	Uint32 storage{};
	Uint32 id{};
	Uint16 access{};
};

VFSFileInfo objectInfo( const MTP::MTPFile& file, std::string name, Uint64 sessionId ) {
	VFSFileInfo info;
	info.name = std::move( name );
	info.type = file.type == MTP::Folder ? FileType::Directory : FileType::Regular;
	info.hidden = info.name.front() == '.';
	if ( info.isRegularFile() )
		info.setSize( file.size );
	if ( file.modified )
		info.setModifiedTime( file.modified );
	info.setIdentity( { sessionId, file.id }, false );
	info.revision = FileRevision::fromValues(
		{ sessionId, file.id, file.size, static_cast<Uint64>( file.modified ) } );
	return info;
}

struct DestroyMTPFiles {
	void operator()( MTP::MTPFile* entry ) const {
		const auto& api = MTP::MTPAPI::get();
		while ( entry ) {
			auto* next = entry->next;
			api.destroyFile( entry );
			entry = next;
		}
	}
};

using MTPFiles = std::unique_ptr<MTP::MTPFile, DestroyMTPFiles>;

class StagedMTPFile final : public FileHandleImpl,
							public std::enable_shared_from_this<StagedMTPFile> {
  public:
	using Commit = std::function<VFSTask<void>( TempFile, Uint64 )>;

	StagedMTPFile( std::weak_ptr<ThreadPool> io, URI uri, TempFile file, VFSFileInfo info,
				   Commit commit = {} ) :
		mIO( io ),
		mUri( std::move( uri ) ),
		mFile( std::move( file ) ),
		mInfo( std::move( info ) ),
		mCommit( std::move( commit ) ),
		mWritable( !!mCommit ) {}

	VFSTask<size_t> read( Uint64 offset, std::span<Uint8> data, CancellationToken token ) override {
		if ( mWritable )
			return readyError<size_t>( VFSErrorCode::Unsupported, mUri );
		return run<size_t>( [offset, data, token]( StagedMTPFile& self ) -> VFSResult<size_t> {
			if ( token.isCancellationRequested() )
				return Err( cancelledError( self.mUri ) );
			return readLocal( self.mUri, fileno( self.mFile.get() ), offset, data );
		} );
	}

	VFSTask<size_t> write( Uint64 offset, std::span<const Uint8> data,
						   CancellationToken token ) override {
		if ( !mWritable )
			return readyError<size_t>( VFSErrorCode::ReadOnly, mUri );
		return run<size_t>( [offset, data, token]( StagedMTPFile& self ) -> VFSResult<size_t> {
			if ( token.isCancellationRequested() ) {
				self.mFailed = true;
				return Err( cancelledError( self.mUri ) );
			}
			const auto limit = static_cast<Uint64>( std::numeric_limits<off_t>::max() );
			if ( offset > limit || data.size() > limit - offset ) {
				self.mFailed = true;
				return Err(
					VFSError( VFSErrorCode::InvalidOperation, self.mUri, "Invalid file offset" ) );
			}
			ssize_t count;
			do {
				count = pwrite( fileno( self.mFile.get() ), data.data(), data.size(),
								static_cast<off_t>( offset ) );
			} while ( count < 0 && errno == EINTR );
			if ( count < 0 || ( count == 0 && !data.empty() ) ) {
				self.mFailed = true;
				return Err( localError( self.mUri, count < 0 ? errno : EIO ) );
			}
			if ( count > 0 )
				self.mInfo.setSize( std::max( self.mInfo.size().value_or( 0 ), offset + count ) );
			return Ok( static_cast<size_t>( count ) );
		} );
	}

	VFSTask<void> truncate( Uint64 size ) override {
		if ( !mWritable )
			return readyError<void>( VFSErrorCode::ReadOnly, mUri );
		return run<void>( [size]( StagedMTPFile& self ) -> VFSResult<void> {
			if ( size > static_cast<Uint64>( std::numeric_limits<off_t>::max() ) ) {
				self.mFailed = true;
				return Err(
					VFSError( VFSErrorCode::InvalidOperation, self.mUri, "Invalid file size" ) );
			}
			if ( ftruncate( fileno( self.mFile.get() ), static_cast<off_t>( size ) ) < 0 ) {
				self.mFailed = true;
				return Err( localError( self.mUri, errno ) );
			}
			self.mInfo.setSize( size );
			return Ok();
		} );
	}

	VFSTask<void> flush() override { return readyValue<void>(); }

	VFSTask<VFSFileInfo> stat() override {
		return run<VFSFileInfo>(
			[]( StagedMTPFile& self ) -> VFSResult<VFSFileInfo> { return Ok( self.mInfo ); } );
	}

	VFSTask<void> close() override {
		auto io = mIO.lock();
		if ( !io )
			return readyError<void>( VFSErrorCode::ConnectionLost, mUri );
		return io
			->submit( [self = shared_from_this()] {
				std::lock_guard lock( self->mMutex );
				return std::move( self->mFile );
			} )
			.then( [self = shared_from_this()]( TempFile&& file ) {
				if ( file && self->mWritable && !self->mFailed )
					return self->mCommit( std::move( file ), self->mInfo.size().value_or( 0 ) );
				return readyValue<void>();
			} );
	}

	ProviderCapabilities capabilities() const override { return mWritable ? WriteCaps : ReadCaps; }

  private:
	template <typename T, typename F> VFSTask<T> run( F fn ) {
		auto io = mIO.lock();
		if ( !io )
			return readyError<T>( VFSErrorCode::ConnectionLost, mUri );
		return io->submit( [self = shared_from_this(), fn]() -> VFSResult<T> {
			std::lock_guard lock( self->mMutex );
			if ( !self->mFile )
				return Err( VFSError( VFSErrorCode::InvalidOperation, self->mUri,
									  "File handle is closed" ) );
			return fn( *self );
		} );
	}

	std::weak_ptr<ThreadPool> mIO;
	URI mUri;
	std::mutex mMutex;
	TempFile mFile;
	VFSFileInfo mInfo;
	Commit mCommit;
	const bool mWritable;
	bool mFailed{ false };
};

class RemoteMTPFile final : public FileHandleImpl {
  public:
	using Read = std::function<VFSTask<size_t>( Uint64, std::span<Uint8>, CancellationToken )>;

	RemoteMTPFile( URI uri, VFSFileInfo info, Read read ) :
		mUri( std::move( uri ) ), mInfo( std::move( info ) ), mRead( std::move( read ) ) {}

	VFSTask<size_t> read( Uint64 offset, std::span<Uint8> data, CancellationToken token ) override {
		if ( token.isCancellationRequested() )
			return readyError<size_t>( cancelledError( mUri ) );
		const auto size = mInfo.size().value_or( 0 );
		if ( offset >= size || data.empty() )
			return readyValue<size_t>( 0 );
		return mRead( offset, data.first( std::min<Uint64>( data.size(), size - offset ) ),
					  std::move( token ) );
	}

	VFSTask<size_t> write( Uint64, std::span<const Uint8>, CancellationToken ) override {
		return readyError<size_t>( VFSErrorCode::ReadOnly, mUri );
	}
	VFSTask<void> truncate( Uint64 ) override {
		return readyError<void>( VFSErrorCode::ReadOnly, mUri );
	}
	VFSTask<void> flush() override { return readyValue<void>(); }
	VFSTask<VFSFileInfo> stat() override { return readyValue<VFSFileInfo>( mInfo ); }
	VFSTask<void> close() override { return readyValue<void>(); }
	ProviderCapabilities capabilities() const override { return ReadCaps; }

  private:
	URI mUri;
	VFSFileInfo mInfo;
	Read mRead;
};

} // namespace

struct MTPProvider::AttachedDevice : std::enable_shared_from_this<AttachedDevice> {
	MTPDiscovery::Device usb;
	std::string segment;
	std::atomic<bool> attached{ true };
	// Native sessions and their last-use time belong to the USB worker. A partial
	// read handle retains this session ID to prevent an idle release mid-read.
	std::unique_ptr<MTP::MTPDevice, void ( * )( MTP::MTPDevice* )> session{
		nullptr, MTP::MTPAPI::get().release };
	std::shared_ptr<const Uint64> sessionId;
	MonotonicClock::TimePoint lastUse;
	// Guarded by the discovery mutex. A device that libmtp resets on release enumerates again
	// under the same port. Discovery keeps it, and its URI, while absent during the release
	// (a reset can block for many seconds) and until this deadline after it.
	MonotonicClock::TimePoint returning;
	bool releasing{ false };
	// Belongs to the USB worker. Whether releasing the current session resets the device.
	bool resetsOnClose{ false };

	void releaseSession() {
		sessionId.reset();
		session.reset();
	}
};

class MTPProvider::Impl : public std::enable_shared_from_this<MTPProvider::Impl> {
  public:
	explicit Impl( std::shared_ptr<ThreadPool> io ) :
		mLocalIO( std::move( io ) ), mUSB( ThreadPool::createUnique( 1 ) ) {}

	~Impl() {
		{
			std::lock_guard lock( mDiscoveryMutex );
			mStopping = true;
			for ( const auto& device : mDevices )
				detach( device );
		}
		mUSB.reset();
	}

	std::optional<std::vector<Device>> devices( bool force ) {
		std::lock_guard lock( mDiscoveryMutex );
		refresh( force );
		// Discovery is already polled by eefm. Coalesce idle checks while a USB operation
		// runs, so a large upload cannot accumulate one queued task per timer tick.
		if ( !mDevices.empty() && !mIdleCheckQueued.exchange( true ) ) {
			mUSB->run( [this] {
				releaseIdleSessions();
				mIdleCheckQueued = false;
			} );
		}
		if ( !force && mReportedGeneration == mGeneration )
			return std::nullopt;
		mReportedGeneration = mGeneration;
		std::vector<Device> list;
		list.reserve( mDevices.size() );
		for ( const auto& device : mDevices ) {
			list.push_back(
				{ URI( "mtp:/" ).withAppendedSegment( device->segment ), device->usb.name } );
		}
		return list;
	}

	VFSTask<DirectoryHandle> listDevices( const URI& uri, CancellationToken token ) {
		return mUSB->submit(
			[this, uri, token = std::move( token )]() -> VFSResult<DirectoryHandle> {
				if ( token.isCancellationRequested() )
					return Err( cancelledError( uri ) );
				std::lock_guard lock( mDiscoveryMutex );
				refresh( false );
				if ( !mDiscovery || !mDiscovery->available() )
					return Err( VFSError( VFSErrorCode::Unsupported, uri,
										  "MTP requires libmtp.so.9 and libudev.so.1" ) );
				std::vector<VFSFileInfo> infos;
				infos.reserve( mDevices.size() );
				for ( const auto& device : mDevices )
					infos.push_back( directoryInfo( device->segment ) );
				return Ok( DirectoryHandle(
					uri, std::make_shared<detail::VectorDirectoryImpl>( std::move( infos ) ) ) );
			} );
	}

	template <typename T, typename F>
	VFSTask<T> run( const URI& uri, CancellationToken token, F fn ) {
		if ( token.isCancellationRequested() )
			return readyError<T>( cancelledError( uri ) );
		if ( !validURI( uri ) )
			return readyError<T>( VFSErrorCode::InvalidURI, uri );
		return mUSB->submit( [this, uri, token = std::move( token ),
							  fn = std::move( fn )]() mutable -> VFSResult<T> {
			if ( token.isCancellationRequested() )
				return Err( cancelledError( uri ) );
			auto path = pathSegments( uri );
			auto found = deviceFor( uri, path );
			if ( !found )
				return Err( std::move( found ).error() );
			auto device = std::move( found ).value();

			VFSResult<T> result = fn( *device, std::move( path ), uri, token );
			// Read the error only on the failure branch: GCC 13 reports the error of a
			// successful result as maybe uninitialized when the checks repeat !result.
			if ( result ) {
				if ( !device->attached )
					return Err( disconnected( uri ) );
				if ( device->session )
					device->lastUse = MonotonicClock::now();
				return result;
			}
			checkAttachment( *device );
			const VFSError& error = result.error();
			const bool connectionLost = error.is( VFSErrorCode::ConnectionLost );
			if ( !device->attached ) {
				if ( connectionLost )
					return result;
				auto lost = disconnected( uri );
				if ( !error.message.empty() )
					lost.message += ". " + error.message;
				return Err( std::move( lost ) );
			}
			if ( connectionLost )
				device->releaseSession();
			else if ( device->session )
				device->lastUse = MonotonicClock::now();
			return result;
		} );
	}

	/** Ends the session of the URI's device. See restartSession(). Unlike run(), this succeeds
	 * when the device is replaced by its next enumeration. */
	VFSTask<void> invalidate( const URI& uri, CancellationToken token ) {
		if ( token.isCancellationRequested() )
			return readyError<void>( cancelledError( uri ) );
		if ( !validURI( uri ) )
			return readyError<void>( VFSErrorCode::InvalidURI, uri );
		return mUSB->submit( [this, uri, token = std::move( token )]() -> VFSResult<void> {
			if ( token.isCancellationRequested() )
				return Err( cancelledError( uri ) );
			auto device = deviceFor( uri, pathSegments( uri ) );
			if ( !device )
				return Err( std::move( device ).error() );
			return restartSession( *device.value(), uri, token );
		} );
	}

	static VFSError disconnected( const URI& uri ) {
		return { VFSErrorCode::ConnectionLost, uri, "The MTP device was disconnected" };
	}

	/** Runs on the USB worker. Finds the device named by the first path segment. */
	VFSResult<std::shared_ptr<AttachedDevice>> deviceFor( const URI& uri,
														  const std::vector<std::string>& path ) {
		std::shared_ptr<AttachedDevice> device;
		{
			std::lock_guard lock( mDiscoveryMutex );
			if ( mStopping )
				return Err( disconnected( uri ) );
			refresh( false );
			if ( path.empty() )
				return Err( VFSError( VFSErrorCode::InvalidOperation, uri, "Select a device" ) );
			auto found = std::find_if( mDevices.begin(), mDevices.end(), [&]( const auto& item ) {
				return item->segment == path.front();
			} );
			if ( found != mDevices.end() )
				device = *found;
		}
		if ( !device ) {
			if ( !mDiscovery || !mDiscovery->available() )
				return Err( VFSError( VFSErrorCode::Unsupported, uri,
									  "MTP requires libmtp.so.9 and libudev.so.1" ) );
			return Err( disconnected( uri ) );
		}
		return Ok( std::move( device ) );
	}

	static VFSResult<void> connect( AttachedDevice& device, const URI& uri,
									const CancellationToken& token ) {
		if ( token.isCancellationRequested() )
			return Err( cancelledError( uri ) );
		if ( !device.attached )
			return Err( disconnected( uri ) );
		if ( device.session )
			return Ok();
		auto busy = [&] {
			return Err( VFSError( VFSErrorCode::IO, uri,
								  "MTP device is in use by another application", EBUSY ) );
		};
		if ( MTPDiscovery::interfaceClaimed( device.usb.sysPath ) )
			return busy();
		if ( access( device.usb.node.c_str(), R_OK | W_OK ) < 0 ) {
			if ( errno == ENOENT || errno == ENODEV )
				return Err( disconnected( uri ) );
			if ( errno == EACCES )
				return Err(
					VFSError( VFSErrorCode::PermissionDenied, uri,
							  "USB access denied. Check the MTP udev rules for this device." ) );
			return Err( localError( uri, errno ) );
		}

		const auto& api = MTP::MTPAPI::get();
		MTP::MTPRawDevice* detected = nullptr;
		int count = 0;
		const auto result = api.detect( &detected, &count );
		std::unique_ptr<MTP::MTPRawDevice, decltype( &std::free )> raw( detected, std::free );
		if ( result == MTP::Success && raw ) {
			for ( int i = 0; i < count; ++i ) {
				auto& candidate = raw.get()[i];
				if ( candidate.bus == device.usb.bus && candidate.address == device.usb.address ) {
					if ( token.isCancellationRequested() )
						return Err( cancelledError( uri ) );
					if ( !device.attached )
						return Err( disconnected( uri ) );
					device.session.reset( api.open( &candidate ) );
					if ( device.session ) {
						device.resetsOnClose =
							( candidate.entry.flags & MTP::ForceResetOnClose ) != 0;
						static std::atomic<Uint64> nextSessionId{ 1 };
						device.sessionId = std::make_shared<const Uint64>(
							nextSessionId.fetch_add( 1, std::memory_order_relaxed ) );
						return Ok();
					}
					break;
				}
			}
		}
		if ( !device.attached )
			return Err( disconnected( uri ) );
		if ( MTPDiscovery::interfaceClaimed( device.usb.sysPath ) )
			return busy();
		return Err( VFSError( VFSErrorCode::IO, uri,
							  "Could not open the MTP device. Unlock it, enable File Transfer, "
							  "and close any other application using it." ) );
	}

	static VFSError failure( const AttachedDevice& device, const URI& uri,
							 const CancellationToken& token, std::string message ) {
		const auto& api = MTP::MTPAPI::get();
		VFSErrorCode code = VFSErrorCode::IO;
		for ( auto* error = api.errors( device.session.get() ); error; error = error->next ) {
			if ( error->code == MTP::StorageFull )
				code = VFSErrorCode::NoSpace;
			else if ( error->code == MTP::NoDevice )
				code = VFSErrorCode::ConnectionLost;
			else if ( error->code == MTP::Cancelled )
				code = VFSErrorCode::Cancelled;
			if ( error->text && *error->text ) {
				message += ". ";
				message += error->text;
				break;
			}
		}
		api.clearErrors( device.session.get() );
		if ( token.isCancellationRequested() )
			return cancelledError( uri );
		if ( !device.attached )
			return disconnected( uri );
		return { code, uri, std::move( message ) };
	}

	static VFSResult<std::vector<MTPObject>> storages( AttachedDevice& device, const URI& uri,
													   const CancellationToken& token ) {
		if ( auto opened = connect( device, uri, token ); !opened )
			return Err( std::move( opened ).error() );
		const auto& api = MTP::MTPAPI::get();
		auto* session = device.session.get();
		api.clearErrors( session );
		if ( api.getStorage( session, 0 ) < 0 )
			return Err( failure( device, uri, token, "Could not list MTP storage" ) );
		if ( !session->storage )
			return Err(
				VFSError( VFSErrorCode::PermissionDenied, uri,
						  "No accessible storage. Unlock the device and allow File Transfer." ) );
		std::vector<MTPObject> result;
		for ( auto* storage = session->storage; storage; storage = storage->next ) {
			std::string name = storage->description ? storage->description : "";
			if ( !VFSPath::validName( name, uri ) )
				name = "Storage";
			result.push_back( { directoryInfo( std::move( name ) ), storage->id, MTP::StorageRoot,
								storage->access } );
		}
		for ( size_t i = 0; i < result.size(); ++i ) {
			const auto& name = result[i].info.name;
			if ( std::any_of( result.begin() + i + 1, result.end(), [&]( const MTPObject& other ) {
					 return other.info.name == name;
				 } ) ) {
				// Include the ID on every storage when labels are ambiguous.
				for ( auto& storage : result )
					storage.info.name += " [" + std::to_string( storage.storage ) + "]";
				break;
			}
		}
		return Ok( std::move( result ) );
	}

	static VFSResult<std::vector<MTPObject>> children( AttachedDevice& device,
													   const MTPObject& parent, const URI& uri,
													   const CancellationToken& token,
													   bool verifyAll = false ) {
		if ( token.isCancellationRequested() )
			return Err( cancelledError( uri ) );
		if ( !device.attached )
			return Err( disconnected( uri ) );
		if ( !parent.info.isDirectory() )
			return Err( VFSError( VFSErrorCode::NotDirectory, uri ) );

		const auto& api = MTP::MTPAPI::get();
		auto* session = device.session.get();
		api.clearErrors( session );
		MTPFiles files( api.getFiles( session, parent.storage, parent.id ) );
		if ( api.errors( session ) )
			return Err( failure( device, uri, token, "Could not list MTP directory" ) );
		std::vector<MTPObject> result;
		UnorderedSet<Uint32> seen;
		for ( const auto* file = files.get(); file; file = file->next ) {
			if ( !file->id || !file->name || !VFSPath::validName( file->name, uri ) ) {
				if ( verifyAll )
					return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
										  "The staged MTP folder contains an invalid entry" ) );
				continue;
			}
			// Android can repeat a handle in a listing while its rename events are pending.
			if ( !seen.insert( file->id ).second )
				continue;
			result.push_back( { objectInfo( *file, file->name, *device.sessionId ), parent.storage,
								file->id, parent.access } );
		}
		if ( token.isCancellationRequested() )
			return Err( cancelledError( uri ) );
		return Ok( std::move( result ) );
	}

	static VFSResult<std::optional<MTPObject>> lookup( std::vector<MTPObject> entries,
													   const std::string& name, const URI& uri ) {
		std::optional<MTPObject> result;
		for ( auto& entry : entries ) {
			if ( entry.info.name != name )
				continue;
			if ( result )
				return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
									  "Multiple MTP objects have the same name" ) );
			result = std::move( entry );
		}
		return Ok( std::move( result ) );
	}

	static VFSResult<MTPObject> resolve( AttachedDevice& device, std::span<const std::string> path,
										 const URI& uri, const CancellationToken& token ) {
		if ( path.size() == 1 )
			return Ok( MTPObject{ directoryInfo( path.front() ) } );
		auto entries = storages( device, uri, token );
		for ( size_t index = 1; index < path.size(); ++index ) {
			if ( !entries )
				return Err( std::move( entries ).error() );
			auto object = lookup( std::move( entries ).value(), path[index], uri );
			if ( !object )
				return Err( std::move( object ).error() );
			if ( !object.value() )
				return Err( VFSError( VFSErrorCode::NotFound, uri ) );
			if ( index + 1 == path.size() )
				return Ok( std::move( *object.value() ) );
			entries = children( device, *object.value(), uri, token );
		}
		return Err( VFSError( VFSErrorCode::InvalidURI, uri ) );
	}

	static VFSResult<MTPObject> writableParent( AttachedDevice& device,
												std::span<const std::string> path, const URI& uri,
												const CancellationToken& token ) {
		if ( path.size() < 3 || !VFSPath::validName( path.back(), uri ) )
			return Err(
				VFSError( VFSErrorCode::InvalidOperation, uri, "Select a folder in MTP storage" ) );
		auto parent = resolve( device, path.first( path.size() - 1 ), uri.getParent(), token );
		if ( !parent )
			return parent;
		if ( !parent.value().info.isDirectory() )
			return Err( VFSError( VFSErrorCode::NotDirectory, uri.getParent() ) );
		if ( parent.value().access != 0 )
			return Err( VFSError( VFSErrorCode::ReadOnly, uri ) );
		return parent;
	}

	static VFSResult<std::optional<MTPObject>> findChild( AttachedDevice& device,
														  const MTPObject& parent,
														  const std::string& name, const URI& uri,
														  const CancellationToken& token ) {
		auto entries = children( device, parent, uri.getParent(), token );
		if ( !entries )
			return Err( std::move( entries ).error() );
		return lookup( std::move( entries ).value(), name, uri );
	}

	struct ChildNameLookup {
		std::string_view name;
		Uint32 id{};
		bool ambiguous{};
		bool ignoreCase{};
		bool exact{};

		void match( std::string_view childName, Uint32 childId ) {
			const bool same = name == childName;
			if ( !same && ( exact || !ignoreCase || String::icompare( name, childName ) != 0 ) )
				return;
			if ( same && !exact ) {
				id = 0;
				ambiguous = false;
				exact = true;
			}
			if ( id == childId )
				return;
			ambiguous = id != 0;
			id = childId;
		}

		VFSResult<Uint32> uniqueId( const URI& uri ) const {
			if ( ambiguous )
				return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
									  "Multiple MTP objects have the same name" ) );
			return Ok( id );
		}
	};

	static bool tryChildNames( AttachedDevice& device, const MTPObject& parent,
							   const CancellationToken& token,
							   std::span<ChildNameLookup> lookups ) {
		// On some devices libmtp's full listing queries supported properties and the
		// file size for every sibling. Upload conflict checks only need names and handles.
		const auto& api = MTP::MTPAPI::get();
		if ( !api.getChildren || !api.getString || !parent.info.isDirectory() || !device.attached ||
			 token.isCancellationRequested() )
			return false;
		auto* session = device.session.get();
		api.clearErrors( session );
		Uint32* raw = nullptr;
		const int count = api.getChildren( session, parent.storage, parent.id, &raw );
		std::unique_ptr<Uint32, decltype( &std::free )> handles( raw, std::free );
		if ( count < 0 || ( count > 0 && !raw ) || api.errors( session ) )
			return false;
		if ( count == 0 )
			return !token.isCancellationRequested() && device.attached;

		// A device can report the same handle more than once while rename events are pending.
		std::sort( raw, raw + count );
		const auto* end = std::unique( raw, raw + count );
		for ( const auto* it = raw; it != end; ++it ) {
			if ( token.isCancellationRequested() || !device.attached )
				return false;
			if ( *it == 0 )
				continue;
			std::unique_ptr<char, decltype( &std::free )> childName(
				api.getString( session, *it, MTP::ObjectFileName ), std::free );
			if ( !childName || !*childName.get() )
				return false;
			const std::string_view name( childName.get() );
			for ( auto& lookup : lookups )
				lookup.match( name, *it );
		}
		return !api.errors( session ) && !token.isCancellationRequested() && device.attached;
	}

	static VFSResult<void> lookupChildNames( AttachedDevice& device, const MTPObject& parent,
											 const URI& uri, const CancellationToken& token,
											 std::span<ChildNameLookup> lookups ) {
		if ( tryChildNames( device, parent, token, lookups ) )
			return Ok();
		// Older libmtp versions and some devices cannot return names separately. A query
		// can also fail if an object disappeared, so replace any partial results.
		auto entries = children( device, parent, uri.getParent(), token );
		if ( !entries )
			return Err( std::move( entries ).error() );
		for ( auto& lookup : lookups ) {
			lookup = ChildNameLookup{ .name = lookup.name, .ignoreCase = lookup.ignoreCase };
			for ( const auto& entry : entries.value() )
				lookup.match( entry.info.name, entry.id );
		}
		return Ok();
	}

	static VFSResult<Uint32> findChildId( AttachedDevice& device, const MTPObject& parent,
										  std::string_view name, const URI& uri,
										  const CancellationToken& token,
										  bool ignoreCase = false ) {
		ChildNameLookup lookup{ .name = name, .ignoreCase = ignoreCase };
		if ( auto found = lookupChildNames( device, parent, uri, token, { &lookup, 1 } ); !found )
			return Err( std::move( found ).error() );
		return lookup.uniqueId( uri );
	}

	static VFSResult<MTPObject> stagedParent( AttachedDevice& device,
											  const detail::MTPStagedDirectory& staged,
											  const URI& uri ) {
		if ( !staged.sessionId || staged.sessionId != device.sessionId )
			return Err( disconnected( uri ) );
		VFSFileInfo info;
		info.type = FileType::Directory;
		return Ok( MTPObject{ std::move( info ), staged.storageId, staged.id } );
	}

	static VFSResult<detail::MTPStagedDirectory>
	createStagedDirectory( AttachedDevice& device, const MTPObject& parent, std::string name,
						   const URI& uri, const CancellationToken& token ) {
		if ( token.isCancellationRequested() )
			return Err( cancelledError( uri ) );
		const auto& api = MTP::MTPAPI::get();
		auto* session = device.session.get();
		api.clearErrors( session );
		const auto id = api.createFolder( session, name.data(), parent.id, parent.storage );
		if ( !id )
			return Err(
				failure( device, uri, token, "Could not create staged MTP folder " + name ) );
		MTPFiles directory( api.getFile( session, id ) );
		if ( !directory || directory->id != id || directory->type != MTP::Folder ||
			 !directory->name || directory->name != name || directory->storage != parent.storage ||
			 ( directory->parent != parent.id &&
			   !( parent.id == MTP::StorageRoot && directory->parent == 0 ) ) ||
			 api.errors( session ) )
			return Err(
				failure( device, uri, token, "Could not confirm staged MTP folder " + name ) );
		return Ok( detail::MTPStagedDirectory{ device.sessionId, std::move( name ), parent.storage,
											   parent.id, id } );
	}

	static bool renameObject( MTP::MTPDevice* session, Uint32 id, const std::string& name ) {
		const auto& api = MTP::MTPAPI::get();
		std::unique_ptr<MTP::MTPFile, decltype( api.destroyFile )> file( api.getFile( session, id ),
																		 api.destroyFile );
		return file && api.setFilename( session, file.get(), name.c_str() ) == 0;
	}

	static int reportDownload( std::uint64_t, std::uint64_t, const void* opaque ) {
		const auto& transfer = *static_cast<const Download*>( opaque );
		return transfer.token.isCancellationRequested() || !transfer.device.attached;
	}

	struct Download {
		const AttachedDevice& device;
		const CancellationToken& token;
	};

	struct Upload {
		AttachedDevice& device;
		const URI& uri;
		const CancellationToken& token;
		const std::function<void( Uint64 )>& progress;
		FileHandle* source{};
		Uint64 size{};
		Uint64 offset{};
		FileRevision sourceRevision{};
		int fd{ -1 };
		std::optional<VFSError> error{};

		bool cancelled() const { return token.isCancellationRequested() || !device.attached; }

		VFSResult<void> verifySource() const {
			if ( !source )
				return Ok(); // The provider owns the staged local file.
			Uint8 extra;
			auto trailing = detail::await( source->read( size, { &extra, 1 }, token ) );
			if ( !trailing )
				return Err( std::move( trailing ).error() );
			auto current = detail::await( source->stat() );
			if ( !current )
				return Err( std::move( current ).error() );
			if ( trailing.value() != 0 || current.value().size().value_or( size ) != size ||
				 ( !sourceRevision.empty() &&
				   !sourceRevision.matches( current.value().revision ) ) )
				return Err( VFSError( VFSErrorCode::ChangedExternally, source->uri(),
									  "Source changed during the MTP upload" ) );
			return Ok();
		}

		static Uint16 read( void*, void* opaque, Uint32 requested, unsigned char* data,
							Uint32* got ) {
			auto& transfer = *static_cast<Upload*>( opaque );
			*got = 0;
			const auto count = std::min<Uint64>( requested, transfer.size - transfer.offset );
			while ( *got < count ) {
				if ( transfer.cancelled() )
					return 2; // LIBMTP_HANDLER_RETURN_CANCEL
				std::span<Uint8> buffer( data + *got, count - *got );
				auto read = transfer.source
								? detail::await( transfer.source->read( transfer.offset, buffer,
																		transfer.token ) )
								: readLocal( transfer.uri, transfer.fd, transfer.offset, buffer );
				if ( !read || read.value() == 0 || read.value() > buffer.size() ) {
					transfer.error = !read
										 ? std::move( read ).error()
										 : VFSError( VFSErrorCode::IO, transfer.uri,
													 "Input ended before the upload was complete" );
					return 1; // LIBMTP_HANDLER_RETURN_ERROR
				}
				*got += static_cast<Uint32>( read.value() );
				transfer.offset += read.value();
			}
			return 0;
		}

		static int report( std::uint64_t sent, std::uint64_t total, const void* opaque ) {
			const auto& transfer = *static_cast<const Upload*>( opaque );
			if ( transfer.cancelled() )
				return 1;
			if ( transfer.progress && total >= transfer.size && sent > total - transfer.size )
				transfer.progress(
					std::min<Uint64>( sent - ( total - transfer.size ), transfer.size ) );
			return 0;
		}
	};

	struct UploadDestination {
		std::optional<MTPObject> existing;
		std::string temporaryName;
	};

	static VFSResult<UploadDestination>
	inspectUpload( AttachedDevice& device, const MTPObject& parent, const std::string& name,
				   const URI& uri, const CancellationToken& token,
				   std::string_view prefix = "eefm-upload-", std::string_view suffix = ".part" ) {
		static std::atomic<Uint64> sequence{ 0 };
		for ( ;; ) {
			auto temporary = std::string( prefix ) + std::to_string( getpid() ) + "-" +
							 std::to_string( sequence.fetch_add( 1, std::memory_order_relaxed ) );
			temporary += suffix;
			if ( temporary == name )
				continue;
			// Some MTP storage aliases names that differ only by case. Check the requested
			// name and the temporary name before sending data to either one.
			std::array names{ ChildNameLookup{ .name = name, .ignoreCase = true },
							  ChildNameLookup{ .name = temporary, .ignoreCase = true } };
			if ( auto listed = lookupChildNames( device, parent, uri, token, names ); !listed )
				return Err( std::move( listed ).error() );
			auto target = names[0].uniqueId( uri );
			if ( !target )
				return Err( std::move( target ).error() );
			if ( names[1].id )
				continue;

			UploadDestination destination{ std::nullopt, std::move( temporary ) };
			if ( target.value() ) {
				const auto& api = MTP::MTPAPI::get();
				MTPFiles file( api.getFile( device.session.get(), target.value() ) );
				if ( !file || !file->name || file->id != target.value() ||
					 String::icompare( file->name, name ) != 0 ||
					 api.errors( device.session.get() ) )
					return Err(
						failure( device, uri, token, "Could not read MTP destination metadata" ) );
				destination.existing =
					MTPObject{ objectInfo( *file, file->name, *device.sessionId ), parent.storage,
							   file->id, parent.access };
			}
			return Ok( std::move( destination ) );
		}
	}

	static VFSResult<void> publishUpload( Upload& transfer, const MTPObject& parent,
										  const std::string& name, Uint32 uploadId ) {
		auto& device = transfer.device;
		const auto& uri = transfer.uri;
		const auto& api = MTP::MTPAPI::get();
		auto* session = device.session.get();
		api.clearErrors( session );
		std::optional<VFSError> renameError;
		if ( !renameObject( session, uploadId, name ) )
			renameError = failure( device, uri, transfer.token,
								   "Could not publish the completed MTP upload" );
		// Check the device's reply against its listing. A rename may have taken effect
		// before an error came back, and some devices may change the requested name.
		auto published = findChildId( device, parent, name, uri, {} );
		if ( published && published.value() == uploadId ) {
			MTPFiles file( api.getFile( session, uploadId ) );
			if ( file && file->id == uploadId && file->type != MTP::Folder &&
				 file->size == transfer.size && !api.errors( session ) )
				return Ok();
			if ( api.errors( session ) && !renameError )
				return Err(
					failure( device, uri, {}, "Could not confirm the completed MTP upload" ) );
		}
		if ( renameError )
			return Err( std::move( *renameError ) );
		if ( !published )
			return Err( std::move( published ).error() );
		return Err(
			VFSError( VFSErrorCode::IO, uri, "Could not confirm the completed MTP upload" ) );
	}

	VFSResult<void> replaceUpload( Upload& transfer, const MTPObject& parent,
								   const MTPObject& previous, Uint32 uploadId ) {
		auto& device = transfer.device;
		const auto& uri = transfer.uri;
		const auto& token = transfer.token;
		const auto& name = previous.info.name;
		const auto previousId = previous.id;
		auto inspected = inspectUpload( device, parent, name, uri, token, "eefm-backup-", ".bak" );
		if ( !inspected )
			return Err( std::move( inspected ).error() );
		const auto& current = inspected.value().existing;
		const auto& backup = inspected.value().temporaryName;
		if ( !current || !previous.info.revision.matches( current->info.revision ) )
			return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
								  "MTP destination changed during upload" ) );
		if ( !checkAttachment( device ) || transfer.cancelled() )
			return Err( device.attached ? cancelledError( uri ) : disconnected( uri ) );

		const auto& api = MTP::MTPAPI::get();
		auto* session = device.session.get();
		auto entryAt = [&]( const std::string& child ) {
			return findChildId( device, parent, child, uri, {} );
		};
		auto recovery = [&]( VFSError cause ) {
			if ( !checkAttachment( device ) )
				cause.code = VFSErrorCode::ConnectionLost;
			else if ( cause.is( VFSErrorCode::Cancelled ) ||
					  cause.is( VFSErrorCode::AlreadyExists ) )
				cause.code = VFSErrorCode::IO;
			cause.message +=
				". Check " + backup + " in the destination folder for the previous version.";
			return Err( std::move( cause ) );
		};
		auto restore = [&]( VFSError cause ) {
			if ( !checkAttachment( device ) )
				return recovery( std::move( cause ) );
			auto target = entryAt( name );
			if ( target && target.value() == previousId )
				return Err( std::move( cause ) ); // The original already has its old name.
			if ( target && !target.value() ) {
				auto saved = entryAt( backup );
				if ( saved && saved.value() == previousId &&
					 renameObject( session, previousId, name ) ) {
					auto restored = entryAt( name );
					if ( restored && restored.value() == previousId )
						return Err( std::move( cause ) );
				}
			}
			return recovery( std::move( cause ) );
		};

		// MTP has no atomic replace. Keep the previous object under a recoverable
		// name until we can confirm the new object is visible at the requested name.
		if ( !renameObject( session, previousId, backup ) )
			return restore( failure( device, uri, token, "Could not save the previous MTP file" ) );
		if ( !checkAttachment( device ) || transfer.cancelled() )
			return restore( device.attached ? cancelledError( uri ) : disconnected( uri ) );
		std::array names{ ChildNameLookup{ backup },
						  ChildNameLookup{ .name = name, .ignoreCase = true } };
		auto listed = lookupChildNames( device, parent, uri, {}, names );
		if ( !listed || names[0].ambiguous || names[0].id != previousId || names[1].id )
			return restore(
				VFSError( VFSErrorCode::ChangedExternally, uri,
						  "Could not confirm the MTP destination was ready to replace" ) );
		if ( transfer.cancelled() )
			return restore( device.attached ? cancelledError( uri ) : disconnected( uri ) );
		if ( auto published = publishUpload( transfer, parent, name, uploadId ); !published )
			return restore( std::move( published ).error() );
		auto saved = entryAt( backup );
		if ( !saved || saved.value() != previousId )
			return recovery(
				VFSError( VFSErrorCode::IO, uri,
						  "MTP replacement saved. Could not confirm the backup for cleanup" ) );
		if ( !checkAttachment( device ) )
			return recovery( disconnected( uri ) );
		if ( api.deleteObject( session, previousId ) != 0 ) {
			auto error = failure( device, uri, {}, "MTP replacement saved. Backup cleanup failed" );
			auto remaining = entryAt( backup );
			if ( !remaining || remaining.value() )
				return recovery( std::move( error ) );
		}
		return Ok();
	}

	VFSResult<void> send( Upload& transfer, std::span<const std::string> path, bool overwrite,
						  detail::MTPUploadTarget* prepared = nullptr ) {
		auto& device = transfer.device;
		const auto& uri = transfer.uri;
		const auto& token = transfer.token;
		const auto* staging = prepared ? prepared->stagedParent : nullptr;
		auto parent = staging ? stagedParent( device, *staging, uri )
							  : writableParent( device, path, uri, token );
		if ( !parent )
			return Err( std::move( parent ).error() );
		const auto& name = path.back();
		UploadDestination destination;
		// A prepared upload selected a temporary name for an absent destination. The
		// destination is checked again after streaming, before publishing the file.
		if ( staging ) {
			destination.temporaryName = name;
		} else if ( prepared && !prepared->temporaryName.empty() &&
					prepared->sessionId == device.sessionId &&
					prepared->storageId == parent.value().storage &&
					prepared->parentId == parent.value().id ) {
			destination.temporaryName = std::move( prepared->temporaryName );
		} else {
			auto inspected = inspectUpload( device, parent.value(), name, uri, token );
			if ( !inspected )
				return Err( std::move( inspected ).error() );
			destination = std::move( inspected ).value();
		}
		if ( destination.existing && destination.existing->info.isDirectory() )
			return Err( VFSError( VFSErrorCode::IsDirectory, uri ) );
		if ( destination.existing && !overwrite )
			return Err( VFSError( VFSErrorCode::AlreadyExists, uri ) );

		const auto& api = MTP::MTPAPI::get();
		auto* session = device.session.get();
		if ( transfer.cancelled() )
			return Err( device.attached ? cancelledError( uri ) : disconnected( uri ) );
		auto& temporary = destination.temporaryName;

		MTP::MTPFile object{};
		object.name = temporary.data();
		object.parent = parent.value().id;
		object.storage = parent.value().storage;
		object.size = transfer.size;
		object.type = MTP::Unknown;
		api.clearErrors( session );
		const int status =
			api.upload( session, Upload::read, &transfer, &object, Upload::report, &transfer );
		checkAttachment( device );

		auto discard = [&] {
			// Keep interrupted staged trees available for recovery, including the current object.
			if ( staging || !device.attached )
				return;
			if ( !object.id ) {
				// Older libmtp versions only return the handle on success. The temporary name
				// was checked before uploading and is unique to this process and transfer.
				auto partial = findChild( device, parent.value(), temporary, uri, {} );
				if ( partial && partial.value() && partial.value()->info.isRegularFile() )
					object.id = partial.value()->id;
			}
			if ( object.id )
				api.deleteObject( session, object.id );
			api.clearErrors( session );
		};

		if ( status != 0 || transfer.offset != transfer.size || !object.id || transfer.error ||
			 transfer.cancelled() ) {
			auto cause = transfer.error ? std::move( *transfer.error )
										: failure( device, uri, token, "MTP upload failed" );
			discard();
			return Err( std::move( cause ) );
		}
		{
			api.clearErrors( session );
			MTPFiles staged( api.getFile( session, object.id ) );
			if ( !staged || !staged->name || staged->name != temporary ||
				 staged->type == MTP::Folder || staged->size != transfer.size ||
				 ( staging &&
				   ( staged->id != object.id || staged->parent != staging->id ||
					 staged->storage != staging->storageId || api.errors( session ) ) ) ) {
				auto cause = failure( device, uri, token,
									  "The MTP device did not store the complete upload" );
				if ( staged && staged->name && staged->name == temporary &&
					 staged->type != MTP::Folder )
					discard();
				return Err( std::move( cause ) );
			}
		}
		if ( auto result = transfer.verifySource(); !result ) {
			discard();
			return result;
		}
		if ( !checkAttachment( device ) || transfer.cancelled() ) {
			discard();
			return Err( device.attached ? cancelledError( uri ) : disconnected( uri ) );
		}
		if ( staging ) {
			prepared->stagedId = object.id;
			prepared->stagedSize = transfer.size;
			if ( transfer.progress )
				transfer.progress( transfer.size );
			return Ok();
		}
		VFSResult<void> published = Ok();
		if ( destination.existing ) {
			published = replaceUpload( transfer, parent.value(), *destination.existing, object.id );
		} else {
			auto target = findChildId( device, parent.value(), name, uri, token, true );
			if ( !target )
				published = Err( std::move( target ).error() );
			else if ( target.value() )
				published = Err( VFSError( VFSErrorCode::AlreadyExists, uri ) );
			else if ( !checkAttachment( device ) || transfer.cancelled() )
				published = Err( device.attached ? cancelledError( uri ) : disconnected( uri ) );
			else
				published = publishUpload( transfer, parent.value(), name, object.id );
		}
		if ( !published ) {
			// If the rename went through before the device returned an error, the ID may
			// already be the published file. Only discard a confirmed temporary object.
			auto partial = findChildId( device, parent.value(), temporary, uri, {} );
			if ( partial && partial.value() == object.id )
				discard();
			return published;
		}
		if ( transfer.progress )
			transfer.progress( transfer.size );
		return Ok();
	}

	FileHandle openPartial( AttachedDevice& device, const URI& uri, MTPObject object ) {
		auto read = [owner = weak_from_this(), sessionId = device.sessionId, uri, id = object.id](
						Uint64 offset, std::span<Uint8> data, CancellationToken token ) {
			auto impl = owner.lock();
			if ( !impl )
				return readyError<size_t>( disconnected( uri ) );
			return impl->run<size_t>(
				uri, std::move( token ),
				[sessionId, id, offset,
				 data]( auto& device, const auto&, const URI& uri,
						const CancellationToken& token ) -> VFSResult<size_t> {
					if ( sessionId != device.sessionId )
						return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
											  "MTP session changed. Reopen the file." ) );
					const auto& api = MTP::MTPAPI::get();
					auto* session = device.session.get();
					api.clearErrors( session );
					unsigned char* raw = nullptr;
					unsigned received = 0;
					// Bound libmtp's allocation even if a client supplies a very large buffer.
					const Uint32 count =
						static_cast<Uint32>( std::min<size_t>( data.size(), 1024 * 1024 ) );
					const int status =
						api.getPartial( session, id, offset, count, &raw, &received );
					std::unique_ptr<unsigned char, decltype( &std::free )> bytes( raw, std::free );
					if ( status != 0 )
						return Err(
							failure( device, uri, token, "Could not read the MTP object" ) );
					if ( token.isCancellationRequested() )
						return Err( cancelledError( uri ) );
					if ( !bytes || received == 0 || received > count )
						return Err(
							VFSError( VFSErrorCode::IO, uri, "Unexpected MTP object length" ) );
					std::memcpy( data.data(), bytes.get(), received );
					return Ok( static_cast<size_t>( received ) );
				} );
		};
		return FileHandle( uri, std::make_shared<RemoteMTPFile>( uri, std::move( object.info ),
																 std::move( read ) ) );
	}

	/** Ends the device's session, so the next request opens a new one. This discards libmtp's
	 * object metadata and, for devices reset on release, the device's own MTP state. Returns
	 * once a reset device enumerates again, so that the next request finds it. */
	VFSResult<void> restartSession( AttachedDevice& device, const URI& uri,
									const CancellationToken& token ) {
		// mDevices and run() hold one reference each. Transfers and read handles hold the
		// device or its session between USB requests: keep a session they still use.
		if ( !device.session || device.weak_from_this().use_count() > 2 ||
			 device.sessionId.use_count() > 1 )
			return Ok();
		const bool resets = device.resetsOnClose;
		release( device );
		if ( !resets )
			return Ok();
		const auto segment = device.segment;
		for ( ;; ) {
			if ( token.isCancellationRequested() )
				return Err( cancelledError( uri ) );
			{
				std::lock_guard lock( mDiscoveryMutex );
				refresh( false );
				if ( !device.attached ) {
					// Discovery replaced it with its next enumeration, under the same segment.
					if ( std::any_of( mDevices.begin(), mDevices.end(), [&]( const auto& next ) {
							 return next->segment == segment;
						 } ) )
						return Ok();
					return Err( disconnected( uri ) );
				}
				// Not enumerated again in time. The next request uses the device as it is.
				if ( device.returning <= MonotonicClock::now() ) {
					device.returning = {};
					return Ok();
				}
			}
			Sys::sleep( Milliseconds( 50 ) );
		}
	}

	const std::weak_ptr<ThreadPool>& localIO() const { return mLocalIO; }

  private:
	void releaseIdleSessions() {
		std::vector<std::shared_ptr<AttachedDevice>> idle;
		{
			std::lock_guard lock( mDiscoveryMutex );
			if ( mStopping )
				return;
			const auto now = MonotonicClock::now();
			for ( const auto& device : mDevices ) {
				// Directory watches keep open tabs active. Read handles and transfers hold
				// their own references through gaps between individual USB requests.
				if ( device->session && device.use_count() == 1 &&
					 device->sessionId.use_count() == 1 && now - device->lastUse >= Seconds( 5 ) )
					idle.push_back( device );
			}
		}
		// Releasing through libmtp can block. Discovery must be able to process unplug
		// independently of the USB worker.
		for ( const auto& device : idle )
			release( *device );
	}

	/** Runs on the USB worker. Releases the session, keeping a device that libmtp resets in
	 * discovery until it enumerates again or reenumerationTimeout() passes. */
	void release( AttachedDevice& device ) {
		if ( !device.resetsOnClose ) {
			device.releaseSession();
			return;
		}
		{
			std::lock_guard lock( mDiscoveryMutex );
			device.releasing = true;
		}
		device.releaseSession();
		std::lock_guard lock( mDiscoveryMutex );
		device.releasing = false;
		device.returning = MonotonicClock::now() + reenumerationTimeout();
	}

	bool checkAttachment( const AttachedDevice& device ) {
		std::lock_guard lock( mDiscoveryMutex );
		refresh( false );
		return device.attached;
	}

	void detach( const std::shared_ptr<AttachedDevice>& device ) {
		device->attached = false;
		mUSB->run( [device] { device->releaseSession(); } );
	}

	void refresh( bool force ) {
		if ( mStopping || !MTP::MTPAPI::get().available() )
			return;
		const bool first = !mDiscovery;
		if ( first )
			mDiscovery = std::make_unique<MTPDiscovery>();
		if ( !mDiscovery->available() )
			return;

		std::vector<std::string> removed;
		const bool changed = mDiscovery->changed( removed );
		const bool rescan = force || first || changed || mRetryScan;
		if ( !rescan )
			return;
		auto absent = [&]( const auto& device ) {
			return std::find( removed.begin(), removed.end(), device->usb.sysPath ) !=
				   removed.end();
		};
		auto retire = [&]( const auto& predicate ) {
			std::erase_if( mDevices, [&]( const auto& device ) {
				if ( !predicate( device ) )
					return false;
				detach( device );
				++mGeneration;
				return true;
			} );
		};
		const auto now = MonotonicClock::now();
		auto returning = [&]( const auto& device ) {
			return device->releasing || device->returning > now;
		};
		retire( [&]( const auto& device ) { return absent( device ) && !returning( device ); } );
		auto scan = mDiscovery->scan();
		mRetryScan = !scan;
		if ( !scan )
			return;
		// The port, serial number and name identify a device across enumerations; the bus
		// address and udev initialization time identify one enumeration of it.
		auto sameDevice = []( const auto& device, const MTPDiscovery::Device& usb ) {
			return device->usb.sysPath == usb.sysPath && device->usb.serial == usb.serial &&
				   device->usb.name == usb.name;
		};
		auto sameEnumeration = [&]( const auto& device, const MTPDiscovery::Device& usb ) {
			return sameDevice( device, usb ) && device->usb.bus == usb.bus &&
				   device->usb.address == usb.address && device->usb.initialized == usb.initialized;
		};
		retire( [&]( const auto& device ) {
			if ( std::any_of( scan->begin(), scan->end(),
							  [&]( const auto& usb ) { return sameEnumeration( device, usb ); } ) )
				return false;
			if ( returning( device ) &&
				 std::none_of( scan->begin(), scan->end(),
							   [&]( const auto& usb ) { return sameDevice( device, usb ); } ) ) {
				// Still enumerating after a reset. Check again until it returns or expires.
				mRetryScan = true;
				return false;
			}
			// Sessions and handles belong to one enumeration. The device that replaces this
			// one gets the same segment, so locations stay valid across resets and replugs.
			return true;
		} );
		for ( auto& usb : *scan ) {
			if ( std::any_of( mDevices.begin(), mDevices.end(), [&]( const auto& device ) {
					 return sameEnumeration( device, usb );
				 } ) )
				continue;
			auto device = std::make_shared<AttachedDevice>();
			device->segment = segmentFor( usb );
			device->usb = std::move( usb );
			mDevices.push_back( std::move( device ) );
			++mGeneration;
		}
	}

	/** A device's URI segment. It does not depend on the enumeration, so it survives resets. */
	std::string segmentFor( const MTPDiscovery::Device& usb ) const {
		const auto port = FileSystem::fileNameFromPath( usb.sysPath );
		auto segment = usb.name + " [" + ( usb.serial.empty() ? port : usb.serial ) + "]";
		std::replace( segment.begin(), segment.end(), '/', '-' );
		// Identical devices without distinct serial numbers.
		if ( std::any_of( mDevices.begin(), mDevices.end(),
						  [&]( const auto& device ) { return device->segment == segment; } ) )
			segment.insert( segment.size() - 1, " " + port );
		return segment;
	}

	static Time reenumerationTimeout() { return Seconds( 5 ); }

	std::weak_ptr<ThreadPool> mLocalIO;
	std::unique_ptr<ThreadPool> mUSB;
	std::mutex mDiscoveryMutex;
	std::unique_ptr<MTPDiscovery> mDiscovery;
	std::vector<std::shared_ptr<AttachedDevice>> mDevices;
	Uint64 mGeneration{ 0 };
	Uint64 mReportedGeneration{ 0 };
	bool mRetryScan{ false };
	bool mStopping{ false };
	std::atomic<bool> mIdleCheckQueued{ false };
};

MTPProvider::MTPProvider( std::shared_ptr<ThreadPool> localIO ) :
	mImpl( std::make_shared<Impl>( std::move( localIO ) ) ) {}

MTPProvider::~MTPProvider() = default;

std::optional<std::vector<MTPProvider::Device>> MTPProvider::devices( bool force ) {
	return mImpl->devices( force );
}

VFSTask<std::shared_ptr<MTPProvider::AttachedDevice>>
MTPProvider::holdDevice( const URI& uri, CancellationToken token ) {
	if ( validURI( uri ) && pathSegments( uri ).empty() )
		return readyValue<std::shared_ptr<AttachedDevice>>();
	return mImpl->run<std::shared_ptr<AttachedDevice>>(
		uri, std::move( token ), []( auto& device, const auto&, const auto&, const auto& ) {
			return Ok( device.shared_from_this() );
		} );
}

ProviderCapabilities MTPProvider::capabilities( const URI& uri ) const {
	const auto path = pathSegments( uri );
	if ( path.size() < 2 )
		return DirectoryCaps;
	return ReadCaps | WriteCaps | DirectoryCaps | VFSCapability::Create | VFSCapability::Remove |
		   VFSCapability::RecursiveRemove | VFSCapability::Rename | VFSCapability::FreeSpace;
}

VFSTask<void> MTPProvider::invalidate( const URI& uri, CancellationToken token ) {
	// Every listing of mtp:/ enumerates the devices again.
	if ( validURI( uri ) && pathSegments( uri ).empty() )
		return token.isCancellationRequested() ? readyError<void>( cancelledError( uri ) )
											   : readyValue<void>();
	return mImpl->invalidate( uri, std::move( token ) );
}

VFSTask<VFSFileInfo> MTPProvider::stat( const URI& uri, const StatOptions&,
										CancellationToken token ) {
	if ( token.isCancellationRequested() )
		return readyError<VFSFileInfo>( cancelledError( uri ) );
	if ( validURI( uri ) && pathSegments( uri ).empty() )
		return readyValue<VFSFileInfo>( directoryInfo( "" ) );
	return mImpl->run<VFSFileInfo>( uri, std::move( token ),
									[]( auto& device, const auto& path, const URI& uri,
										const CancellationToken& token ) -> VFSResult<VFSFileInfo> {
										auto object = Impl::resolve( device, path, uri, token );
										if ( !object )
											return Err( std::move( object ).error() );
										return Ok( std::move( object.value().info ) );
									} );
}

VFSTask<DirectoryHandle> MTPProvider::openDirectory( const URI& uri, const DirectoryOpenOptions&,
													 CancellationToken token ) {
	if ( token.isCancellationRequested() )
		return readyError<DirectoryHandle>( cancelledError( uri ) );
	if ( validURI( uri ) && pathSegments( uri ).empty() ) {
		return mImpl->listDevices( uri, std::move( token ) );
	}

	return mImpl->run<DirectoryHandle>(
		uri, std::move( token ),
		[]( auto& device, const auto& path, const URI& uri,
			const CancellationToken& token ) -> VFSResult<DirectoryHandle> {
			auto entries = [&]() -> VFSResult<std::vector<MTPObject>> {
				if ( path.size() == 1 )
					return Impl::storages( device, uri, token );
				auto parent = Impl::resolve( device, path, uri, token );
				if ( !parent )
					return Err( std::move( parent ).error() );
				return Impl::children( device, parent.value(), uri, token );
			}();
			if ( !entries )
				return Err( std::move( entries ).error() );

			std::vector<VFSFileInfo> infos;
			infos.reserve( entries.value().size() );
			for ( auto& entry : entries.value() )
				infos.push_back( std::move( entry.info ) );
			return Ok( DirectoryHandle(
				uri, std::make_shared<detail::VectorDirectoryImpl>( std::move( infos ) ) ) );
		} );
}

VFSTask<FileHandle> MTPProvider::openRead( const URI& uri, CancellationToken token, bool stage ) {
	return mImpl->run<FileHandle>(
		uri, std::move( token ),
		[impl = mImpl.get(), stage]( auto& device, const auto& path, const URI& uri,
									 const CancellationToken& token ) -> VFSResult<FileHandle> {
			auto object = Impl::resolve( device, path, uri, token );
			if ( !object )
				return Err( std::move( object ).error() );
			if ( object.value().info.isDirectory() )
				return Err( VFSError( VFSErrorCode::IsDirectory, uri ) );

			const auto& api = MTP::MTPAPI::get();
			if ( !stage && object.value().info.size().value_or( 0 ) <= UINT32_MAX &&
				 api.getPartial && api.hasCapability &&
				 api.hasCapability( device.session.get(), MTP::PartialObject ) ) {
				return Ok( impl->openPartial( device, uri, std::move( object ).value() ) );
			}
			auto file = temporaryFile( uri );
			if ( !file )
				return Err( std::move( file ).error() );
			Impl::Download context{ device, token };
			auto* session = device.session.get();
			api.clearErrors( session );
			if ( api.download( session, object.value().id, fileno( file.value().get() ),
							   Impl::reportDownload, &context ) != 0 )
				return Err( Impl::failure( device, uri, token, "Could not read the MTP file" ) );
			if ( token.isCancellationRequested() )
				return Err( cancelledError( uri ) );
			struct stat downloaded;
			if ( fstat( fileno( file.value().get() ), &downloaded ) != 0 )
				return Err( localError( uri, errno ) );
			if ( object.value().info.size() != static_cast<Uint64>( downloaded.st_size ) )
				return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
									  "MTP file size changed during download" ) );
			return Ok( FileHandle( uri, std::make_shared<StagedMTPFile>(
											impl->localIO(), uri, std::move( file ).value(),
											std::move( object.value().info ) ) ) );
		} );
}

VFSTask<FileHandle> MTPProvider::open( const URI& uri, const OpenOptions& options,
									   CancellationToken token ) {
	if ( options.flags == OpenFlags::Read )
		return openRead( uri, std::move( token ), false );
	if ( !hasFlag( options.flags, OpenFlags::Write ) ||
		 !hasFlag( options.flags, OpenFlags::Create ) || hasFlag( options.flags, OpenFlags::Read ) )
		return readyError<FileHandle>( VFSErrorCode::Unsupported, uri,
									   "MTP writes create a new file" );

	return mImpl->run<FileHandle>(
		uri, std::move( token ),
		[impl = mImpl.get()]( auto& device, const auto& path, const URI& uri,
							  const CancellationToken& token ) -> VFSResult<FileHandle> {
			auto parent = Impl::writableParent( device, path, uri, token );
			if ( !parent )
				return Err( std::move( parent ).error() );
			auto found = Impl::findChild( device, parent.value(), path.back(), uri, token );
			if ( !found )
				return Err( std::move( found ).error() );
			if ( found.value() )
				return Err( VFSError( VFSErrorCode::AlreadyExists, uri ) );
			auto file = temporaryFile( uri );
			if ( !file )
				return Err( std::move( file ).error() );

			auto commit = [weak = impl->weak_from_this(), attached = device.weak_from_this(), uri,
						   token]( TempFile file, Uint64 size ) {
				auto owner = weak.lock();
				if ( !owner )
					return readyError<void>( VFSErrorCode::ConnectionLost, uri );
				return owner->run<void>(
					uri, token,
					[impl = owner.get(), attached, file = std::move( file ),
					 size]( auto& device, const auto& path, const URI& uri,
							const CancellationToken& token ) -> VFSResult<void> {
						if ( attached.lock().get() != &device )
							return Err( Impl::disconnected( uri ) );
						const std::function<void( Uint64 )> progress;
						Impl::Upload upload{ .device = device,
											 .uri = uri,
											 .token = token,
											 .progress = progress,
											 .size = size,
											 .fd = fileno( file.get() ) };
						return impl->send( upload, path, false );
					} );
			};
			VFSFileInfo info;
			info.name = path.back();
			info.type = FileType::Regular;
			info.setSize( 0 );
			return Ok( FileHandle( uri, std::make_shared<StagedMTPFile>(
											impl->localIO(), uri, std::move( file ).value(),
											std::move( info ), std::move( commit ) ) ) );
		} );
}

VFSTask<detail::MTPUploadTarget> MTPProvider::prepareUpload( const URI& uri,
															 CancellationToken token ) {
	if ( validURI( uri ) && pathSegments( uri ).empty() ) {
		if ( token.isCancellationRequested() )
			return readyError<detail::MTPUploadTarget>( cancelledError( uri ) );
		return readyValue<detail::MTPUploadTarget>(
			detail::MTPUploadTarget{ .existing = directoryInfo( "" ) } );
	}
	return mImpl->run<detail::MTPUploadTarget>(
		uri, std::move( token ),
		[]( auto& device, std::span<const std::string> path, const URI& uri,
			const CancellationToken& token ) -> VFSResult<detail::MTPUploadTarget> {
			if ( path.size() < 3 ) {
				auto entry = Impl::resolve( device, path, uri, token );
				if ( !entry )
					return Err( std::move( entry ).error() );
				return Ok( detail::MTPUploadTarget{ .existing = std::move( entry.value().info ) } );
			}
			auto parent =
				Impl::resolve( device, path.first( path.size() - 1 ), uri.getParent(), token );
			if ( !parent )
				return Err( std::move( parent ).error() );
			auto inspected = Impl::inspectUpload( device, parent.value(), path.back(), uri, token );
			if ( !inspected )
				return Err( std::move( inspected ).error() );
			auto& destination = inspected.value();
			if ( destination.existing )
				return Ok( detail::MTPUploadTarget{ .existing =
														std::move( destination.existing->info ) } );
			return Ok(
				detail::MTPUploadTarget{ .temporaryName = std::move( destination.temporaryName ),
										 .sessionId = device.sessionId,
										 .storageId = parent.value().storage,
										 .parentId = parent.value().id } );
		} );
}

VFSTask<void> MTPProvider::upload( const URI& uri, FileHandle& source, Uint64 size,
								   FileRevision revision, bool overwrite,
								   detail::MTPUploadTarget& target, CancellationToken token,
								   std::function<void( Uint64 )> progress ) {
	return mImpl->run<void>(
		uri, std::move( token ),
		[impl = mImpl.get(), &source, size, revision, overwrite, &target,
		 progress = std::move( progress )]( auto& device, const auto& path, const URI& uri,
											const CancellationToken& token ) mutable {
			Impl::Upload upload{ .device = device,
								 .uri = uri,
								 .token = token,
								 .progress = progress,
								 .source = &source,
								 .size = size,
								 .sourceRevision = revision };
			return impl->send( upload, path, overwrite, &target );
		} );
}

VFSTask<std::optional<detail::MTPStagedDirectory>>
MTPProvider::stageDirectory( const URI& uri, CancellationToken token ) {
	using Stage = std::optional<detail::MTPStagedDirectory>;
	if ( token.isCancellationRequested() )
		return readyError<Stage>( cancelledError( uri ) );
	if ( validURI( uri ) && pathSegments( uri ).size() < 3 )
		return readyValue<Stage>();
	return mImpl->run<Stage>(
		uri, std::move( token ),
		[]( auto& device, auto path, const URI& uri,
			const CancellationToken& token ) -> VFSResult<Stage> {
			// Resolve without requiring write access here. The normal conflict path may skip
			// an existing destination even on read-only storage.
			auto parent = Impl::resolve( device, std::span( path ).first( path.size() - 1 ),
										 uri.getParent(), token );
			if ( !parent )
				return Err( std::move( parent ).error() );
			const auto& finalName = path.back();
			if ( !VFSPath::validName( finalName, uri ) )
				return Err(
					VFSError( VFSErrorCode::InvalidOperation, uri, "Invalid MTP folder name" ) );
			for ( ;; ) {
				auto name = "eefm-folder-" + System::UUID().toString() + ".part";
				if ( name == finalName )
					continue;
				std::array names{ Impl::ChildNameLookup{ .name = finalName, .ignoreCase = true },
								  Impl::ChildNameLookup{ .name = name, .ignoreCase = true } };
				if ( auto listed =
						 Impl::lookupChildNames( device, parent.value(), uri, token, names );
					 !listed )
					return Err( std::move( listed ).error() );
				auto final = names[0].uniqueId( uri );
				if ( !final )
					return Err( std::move( final ).error() );
				if ( final.value() || parent.value().access != 0 )
					return Ok( Stage{} );
				if ( names[1].id )
					continue;
				auto staged = Impl::createStagedDirectory( device, parent.value(),
														   std::move( name ), uri, token );
				if ( !staged )
					return Err( std::move( staged ).error() );
				return Ok( Stage( std::move( staged ).value() ) );
			}
		} );
}

VFSTask<detail::MTPStagedDirectory>
MTPProvider::stageChildDirectory( const URI& uri, const detail::MTPStagedDirectory& staged,
								  CancellationToken token ) {
	return mImpl->run<detail::MTPStagedDirectory>(
		uri, std::move( token ),
		[&staged]( auto& device, auto path, const URI& uri,
				   const CancellationToken& token ) -> VFSResult<detail::MTPStagedDirectory> {
			auto parent = Impl::stagedParent( device, staged, uri );
			if ( !parent )
				return Err( std::move( parent ).error() );
			return Impl::createStagedDirectory( device, parent.value(), std::move( path.back() ),
												uri, token );
		} );
}

VFSTask<void> MTPProvider::verifyStagedDirectory( const URI& uri,
												  const detail::MTPStagedDirectory& staged,
												  std::span<const detail::MTPStagedChild> expected,
												  CancellationToken token ) {
	return mImpl->run<void>(
		uri, std::move( token ),
		[&staged, expected]( auto& device, const auto&, const URI& uri,
							 const CancellationToken& token ) -> VFSResult<void> {
			auto parent = Impl::stagedParent( device, staged, uri );
			if ( !parent )
				return Err( std::move( parent ).error() );
			auto entries = Impl::children( device, parent.value(), uri, token, true );
			if ( !entries )
				return Err( std::move( entries ).error() );
			if ( entries.value().size() != expected.size() )
				return Err( VFSError(
					VFSErrorCode::ChangedExternally, uri,
					"The staged MTP folder contains " + std::to_string( entries.value().size() ) +
						" entries. Expected " + std::to_string( expected.size() ) ) );
			std::ranges::sort( entries.value(), {}, &MTPObject::id );
			for ( const auto& child : expected ) {
				const auto it =
					std::ranges::lower_bound( entries.value(), child.id, {}, &MTPObject::id );
				if ( it == entries.value().end() || it->id != child.id ||
					 it->info.name != child.name || it->info.isDirectory() != child.directory ||
					 ( !child.directory && it->info.size() != child.size ) )
					return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
										  "Could not verify staged MTP entry " +
											  std::string( child.name ) ) );
			}
			return Ok();
		} );
}

VFSTask<void> MTPProvider::publishStagedDirectory( const URI& uri,
												   const detail::MTPStagedDirectory& staged,
												   CancellationToken token ) {
	return mImpl->run<void>(
		uri, std::move( token ),
		[&staged]( auto& device, auto path, const URI& uri,
				   const CancellationToken& token ) -> VFSResult<void> {
			if ( auto stage = Impl::stagedParent( device, staged, uri ); !stage )
				return Err( std::move( stage ).error() );
			auto parent = Impl::writableParent( device, path, uri, token );
			if ( !parent )
				return Err( std::move( parent ).error() );
			if ( parent.value().storage != staged.storageId ||
				 parent.value().id != staged.parentId )
				return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
									  "MTP destination folder changed during the copy" ) );
			std::array names{ Impl::ChildNameLookup{ .name = path.back(), .ignoreCase = true },
							  Impl::ChildNameLookup{ staged.name } };
			if ( auto listed = Impl::lookupChildNames( device, parent.value(), uri, token, names );
				 !listed )
				return Err( std::move( listed ).error() );
			if ( names[0].id )
				return Err( VFSError( VFSErrorCode::AlreadyExists, uri,
									  "MTP destination appeared while copying the folder" ) );
			if ( names[1].ambiguous || names[1].id != staged.id )
				return Err( VFSError( VFSErrorCode::ChangedExternally, uri,
									  "The staged MTP folder moved or changed names" ) );
			if ( !device.attached )
				return Err( Impl::disconnected( uri ) );
			if ( token.isCancellationRequested() )
				return Err( cancelledError( uri ) );
			const auto& api = MTP::MTPAPI::get();
			auto* session = device.session.get();
			api.clearErrors( session );
			std::optional<VFSError> renameError;
			if ( !Impl::renameObject( session, staged.id, path.back() ) )
				renameError =
					Impl::failure( device, uri, {}, "Could not publish the staged MTP folder" );
			auto published = Impl::findChildId( device, parent.value(), path.back(), uri, {} );
			if ( published && published.value() == staged.id )
				return Ok();
			if ( renameError )
				return Err( std::move( *renameError ) );
			if ( !published )
				return Err( std::move( published ).error() );
			return Err(
				VFSError( VFSErrorCode::IO, uri, "Could not confirm the published MTP folder" ) );
		} );
}

VFSTask<void> MTPProvider::mkdir( const URI& uri, const MkDirOptions&, CancellationToken token ) {
	return mImpl->run<void>(
		uri, std::move( token ),
		[]( auto& device, auto path, const URI& uri,
			const CancellationToken& token ) -> VFSResult<void> {
			auto parent = Impl::writableParent( device, path, uri, token );
			if ( !parent )
				return Err( std::move( parent ).error() );
			auto found = Impl::findChildId( device, parent.value(), path.back(), uri, token, true );
			if ( !found )
				return Err( std::move( found ).error() );
			if ( found.value() )
				return Err( VFSError( VFSErrorCode::AlreadyExists, uri ) );
			const auto& api = MTP::MTPAPI::get();
			api.clearErrors( device.session.get() );
			if ( !api.createFolder( device.session.get(), path.back().data(), parent.value().id,
									parent.value().storage ) )
				return Err( Impl::failure( device, uri, token, "Could not create MTP folder" ) );
			return Ok();
		} );
}

VFSTask<void> MTPProvider::remove( const URI& uri, const RemoveOptions& options,
								   CancellationToken token ) {
	return mImpl->run<void>(
		uri, std::move( token ),
		[options]( auto& device, const auto& path, const URI& uri,
				   const CancellationToken& token ) -> VFSResult<void> {
			if ( path.size() < 3 )
				return Err( VFSError( VFSErrorCode::Unsupported, uri ) );
			auto object = Impl::resolve( device, path, uri, token );
			if ( !object )
				return Err( std::move( object ).error() );
			if ( object.value().access == 1 )
				return Err( VFSError( VFSErrorCode::ReadOnly, uri ) );
			if ( object.value().info.isDirectory() && !options.recursive )
				return Err( VFSError( VFSErrorCode::Unsupported, uri,
									  "MTP can only delete folders recursively" ) );
			const auto& api = MTP::MTPAPI::get();
			auto* session = device.session.get();
			api.clearErrors( session );
			if ( token.isCancellationRequested() )
				return Err( cancelledError( uri ) );
			if ( !device.attached )
				return Err( Impl::disconnected( uri ) );
			if ( api.deleteObject( session, object.value().id ) != 0 ) {
				auto error = Impl::failure( device, uri, token, "Could not delete MTP object" );
				if ( error.is( VFSErrorCode::IO ) ) {
					auto remaining = Impl::resolve( device, path, uri, token );
					if ( !remaining && remaining.error().is( VFSErrorCode::NotFound ) )
						return Ok();
				}
				return Err( std::move( error ) );
			}
			return Ok();
		} );
}

VFSTask<void> MTPProvider::rename( const URI& from, const URI& to, const RenameOptions& options,
								   CancellationToken token ) {
	if ( token.isCancellationRequested() )
		return readyError<void>( cancelledError( from ) );
	if ( !validURI( from ) || !validURI( to ) )
		return readyError<void>( VFSErrorCode::InvalidURI, to );
	if ( from.getParent() != to.getParent() )
		return readyError<void>( VFSErrorCode::Unsupported, to,
								 "MTP rename requires the same folder" );

	return mImpl->run<void>(
		from, std::move( token ),
		[to, options]( auto& device, const auto& path, const URI& uri,
					   const CancellationToken& token ) -> VFSResult<void> {
			if ( path.size() < 3 )
				return Err( VFSError( VFSErrorCode::InvalidOperation, to ) );
			std::string name = URI( to ).getLastPathSegment();
			if ( !VFSPath::validName( name, to ) )
				return Err( VFSError( VFSErrorCode::InvalidURI, to ) );
			auto parent = Impl::writableParent( device, path, uri, token );
			if ( !parent )
				return Err( std::move( parent ).error() );
			auto entries = Impl::children( device, parent.value(), uri.getParent(), token );
			if ( !entries )
				return Err( std::move( entries ).error() );
			Uint32 source = 0;
			for ( const auto& entry : entries.value() ) {
				if ( entry.info.name == path.back() ) {
					if ( source )
						return Err( VFSError( VFSErrorCode::InvalidOperation, uri,
											  "Multiple MTP objects have the same name" ) );
					source = entry.id;
				} else if ( String::icompare( entry.info.name, name ) == 0 ) {
					return Err( VFSError( options.overwrite ? VFSErrorCode::Unsupported
															: VFSErrorCode::AlreadyExists,
										  to ) );
				}
			}
			if ( !source )
				return Err( VFSError( VFSErrorCode::NotFound, uri ) );
			if ( name == path.back() )
				return Ok();
			if ( token.isCancellationRequested() )
				return Err( cancelledError( to ) );
			const auto& api = MTP::MTPAPI::get();
			api.clearErrors( device.session.get() );
			if ( !Impl::renameObject( device.session.get(), source, name ) )
				return Err( Impl::failure( device, to, token, "Could not rename MTP object" ) );
			return Ok();
		} );
}

VFSTask<URI> MTPProvider::canonicalize( const URI& uri, CancellationToken token ) {
	URI canonical = uri;
	canonical.normalize();
	auto result = stat( canonical, {}, std::move( token ) );
	return std::move( result ).then(
		[canonical = std::move( canonical )]( VFSResult<VFSFileInfo>&& info ) -> VFSResult<URI> {
			if ( !info )
				return Err( std::move( info ).error() );
			return Ok( std::move( canonical ) );
		} );
}

VFSTask<bool> MTPProvider::sameFileSystem( const URI& from, const URI& to,
										   CancellationToken token ) {
	if ( token.isCancellationRequested() )
		return readyError<bool>( cancelledError( from ) );
	if ( !validURI( from ) || !validURI( to ) )
		return readyError<bool>( VFSErrorCode::InvalidURI, to );
	const auto a = pathSegments( from );
	const auto b = pathSegments( to );
	return readyValue<bool>( a.size() >= 2 && b.size() >= 2 && a[0] == b[0] && a[1] == b[1] );
}

VFSTask<SpaceInfo> MTPProvider::spaceInfo( const URI& uri, CancellationToken token ) {
	if ( pathSegments( uri ).size() < 2 )
		return readyError<SpaceInfo>( VFSErrorCode::Unsupported, uri );
	return mImpl->run<SpaceInfo>(
		uri, std::move( token ),
		[]( auto& device, const auto& path, const URI& uri,
			const CancellationToken& token ) -> VFSResult<SpaceInfo> {
			auto entries = Impl::storages( device, uri, token );
			if ( !entries )
				return Err( std::move( entries ).error() );
			auto storage = Impl::lookup( std::move( entries ).value(), path[1], uri );
			if ( !storage )
				return Err( std::move( storage ).error() );
			if ( !storage.value() )
				return Err( VFSError( VFSErrorCode::NotFound, uri ) );
			for ( auto* data = device.session->storage; data; data = data->next ) {
				if ( data->id == storage.value()->storage && data->capacity != UINT64_MAX &&
					 data->freeBytes <= data->capacity )
					return Ok( SpaceInfo{ data->capacity, data->freeBytes, data->freeBytes } );
			}
			return Err( VFSError( VFSErrorCode::Unsupported, uri ) );
		} );
}

}} // namespace EE::VFS
#endif
