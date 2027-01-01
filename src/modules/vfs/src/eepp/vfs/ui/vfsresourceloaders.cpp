#include <eepp/network/http.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/webresourcecache.hpp>
#include <eepp/vfs/ui/vfsresourceloaders.hpp>

#include <algorithm>
#include <mutex>

using namespace EE::Network;
using namespace EE::System;
using EE::UI::WebResourceCache;
using EE::UI::WebResourceRequest;

namespace EE { namespace VFS {

namespace {

Http::Response::Status statusOf( VFSErrorCode code ) {
	switch ( code ) {
		case VFSErrorCode::NotFound:
		case VFSErrorCode::NotDirectory:
		case VFSErrorCode::IsDirectory:
			return Http::Response::NotFound;
		case VFSErrorCode::PermissionDenied:
			return Http::Response::Forbidden;
		case VFSErrorCode::AuthenticationFailed:
			return Http::Response::Unauthorized;
		case VFSErrorCode::InvalidURI:
			return Http::Response::BadRequest;
		case VFSErrorCode::Unsupported:
			return Http::Response::NotImplemented;
		case VFSErrorCode::TimedOut:
			return Http::Response::GatewayTimeout;
		case VFSErrorCode::ConnectionLost:
		case VFSErrorCode::HostKeyRejected:
		case VFSErrorCode::Cancelled:
			return Http::Response::ConnectionFailed;
		default:
			return Http::Response::InternalServerError;
	}
}

// Calls the completion exactly once: with a cancellation when nobody else did, because the file
// system or the workers dropped the operation.
class PendingLoad {
  public:
	PendingLoad( URI uri, WebResourceCache::FetchCompletion completion ) :
		mURI( std::move( uri ) ), mCompletion( std::move( completion ) ) {}

	PendingLoad( const PendingLoad& ) = delete;

	PendingLoad& operator=( const PendingLoad& ) = delete;

	~PendingLoad() {
		if ( mCompletion )
			fail( cancelledError( mURI ) );
	}

	void succeed( std::string body ) {
		complete( Http::Response::create( Http::Response::Ok, std::move( body ) ) );
	}

	void fail( const VFSError& error ) {
		complete( Http::Response::create( statusOf( error.code ), error.toString() ) );
	}

	// Blocks: runs on a worker.
	void read( IOStreamVFS& stream ) {
		std::string body;
		body.resize( static_cast<size_t>( stream.getSize() ) );
		const auto length = stream.read( body.data(), static_cast<ios_size>( body.size() ) );
		if ( stream.error() )
			fail( *stream.error() );
		else if ( static_cast<size_t>( length ) != body.size() )
			fail( VFSError( VFSErrorCode::IO, mURI, "The file changed while reading it" ) );
		else
			succeed( std::move( body ) );
	}

  private:
	URI mURI;
	WebResourceCache::FetchCompletion mCompletion;

	void complete( Http::Response response ) {
		auto completion = std::move( mCompletion );
		mCompletion = {};
		completion( std::move( response ) );
	}
};

class Loader {
  public:
	explicit Loader( VirtualFileSystem& vfs ) :
		mVFS( &vfs ), mPool( ThreadPool::createShared( 4 ) ) {}

	bool uses( const VirtualFileSystem& vfs ) const { return mVFS == &vfs; }

	void addSchemes( const std::shared_ptr<Loader>& self ) {
		for ( auto& scheme : mVFS->schemes() ) {
			if ( scheme == "file" ||
				 std::find( mSchemes.begin(), mSchemes.end(), scheme ) != mSchemes.end() )
				continue;
			WebResourceCache::setDefaultSchemeFetcher(
				scheme, [self]( const WebResourceRequest& request,
								WebResourceCache::FetchCompletion completion ) {
					self->load( request, std::move( completion ) );
				} );
			mSchemes.push_back( std::move( scheme ) );
		}
	}

	// A scene can still be calling load() in another thread, with its own copy of the fetcher.
	void shutdown() {
		for ( const auto& scheme : mSchemes )
			WebResourceCache::setDefaultSchemeFetcher( scheme, {} );
		mCancellation.cancel();
		std::shared_ptr<ThreadPool> pool;
		{
			std::lock_guard<std::mutex> lock( mMutex );
			mVFS = nullptr;
			pool = std::move( mPool );
		}
		// Destroying the pool here waits for the reads, that the cancellation stops.
	}

  private:
	std::mutex mMutex;
	VirtualFileSystem* mVFS;
	std::shared_ptr<ThreadPool> mPool;
	CancellationSource mCancellation;
	std::vector<std::string> mSchemes;

	void load( const WebResourceRequest& request, WebResourceCache::FetchCompletion completion ) {
		auto pending = std::make_shared<PendingLoad>( request.uri, std::move( completion ) );
		if ( request.method != Http::Request::Get ) {
			pending->fail( VFSError( VFSErrorCode::Unsupported, request.uri,
									 "A file can only be read, not sent a form" ) );
			return;
		}
		VFSTask<std::unique_ptr<IOStreamVFS>> opening;
		std::weak_ptr<ThreadPool> workers;
		{
			std::lock_guard<std::mutex> lock( mMutex );
			if ( !mVFS )
				return;
			workers = mPool;
			opening = mVFS->openStream( request.uri, {}, mCancellation.token(),
										VFSResourceLoaders::MaxResourceSize );
		}
		// The threads that open the streams are few and shared by the whole file system: read in
		// others.
		std::move( opening ).onComplete(
			[pending, workers]( std::optional<VFSResult<std::unique_ptr<IOStreamVFS>>> opened ) {
				if ( !opened )
					return;
				if ( !*opened ) {
					pending->fail( opened->error() );
				} else if ( auto pool = workers.lock() ) {
					pool->run( [pending, stream = std::move( opened->value() )] {
						pending->read( *stream );
					} );
				}
			} );
	}
};

std::shared_ptr<Loader> sLoader;

} // namespace

void VFSResourceLoaders::install( VirtualFileSystem& vfs ) {
	if ( sLoader && !sLoader->uses( vfs ) )
		uninstall();
	if ( !sLoader )
		sLoader = std::make_shared<Loader>( vfs );
	sLoader->addSchemes( sLoader );
}

void VFSResourceLoaders::uninstall() {
	if ( auto loader = std::move( sLoader ) )
		loader->shutdown();
}

}} // namespace EE::VFS
