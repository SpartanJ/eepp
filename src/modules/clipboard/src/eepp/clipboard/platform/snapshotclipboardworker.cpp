#include <eepp/clipboard/platform/snapshotclipboardworker.hpp>

#include <algorithm>
#include <eepp/core/uri.hpp>
#include <exception>
#include <utility>

namespace EE::System::Clipboard::Private {

namespace {

/** Other applications keep the clipboard for a short time. */
constexpr auto RetryInterval = std::chrono::milliseconds( 5 );
constexpr auto PublishTimeout = std::chrono::milliseconds( 1000 );

} // namespace

std::vector<std::string> pathsOf( const ClipboardData& uriList ) {
	std::vector<std::string> paths;
	auto list = viewOf( uriList );
	while ( !list.empty() ) {
		const auto end = std::min( list.find_first_of( "\r\n" ), list.size() );
		const auto uri = list.substr( 0, end );
		list.remove_prefix( std::min( end + 1, list.size() ) );
		if ( !uri.starts_with( "file:" ) )
			continue;
		try {
			if ( auto path = URI( std::string( uri ) ).getFSPath(); !path.empty() )
				paths.push_back( std::move( path ) );
		} catch ( const std::exception& ) {
			// It is not a valid URI.
		}
	}
	return paths;
}

ClipboardData uriListOf( const std::vector<std::string>& paths ) {
	std::string list;
	for ( const auto& path : paths )
		list += URI::fromFSPath( path ).toString() + "\r\n";
	return bytesOf( list );
}

template <typename Interrupted>
bool SnapshotClipboardWorker::acquire( TimePoint deadline, Interrupted interrupted ) {
	while ( !acquire() ) {
		if ( isStopping() || interrupted() || std::chrono::steady_clock::now() >= deadline )
			return false;
		std::this_thread::sleep_for( RetryInterval );
	}
	return true;
}

ObserverStatus SnapshotClipboardWorker::run( const Observer::ChangeCallback& onChange,
											 const Observer::StatusCallback& onStatus ) {
	if ( const int error = connect() ) {
		disconnect();
		return { ObserverState::NativeFailure, error };
	}
	accept();
	std::optional<bool> manager;
	while ( !isStopping() ) {
		if ( manager != isManagerRequested() ) {
			manager = isManagerRequested();
			onStatus( { ObserverState::Ready, 0, false,
						*manager ? ManagerState::Unsupported : ManagerState::Off, true } );
		}
		update( onChange );
		if ( auto publication = takePublication() )
			publication->complete( serve( *publication, onChange ) );
		else if ( auto request = takeRead() )
			request->complete( serve( *request ) );
		else
			wait();
	}
	disconnect();
	return { ObserverState::Disconnected };
}

void SnapshotClipboardWorker::update( const Observer::ChangeCallback& onChange ) {
	const auto current = sequence();
	if ( mSequence == current )
		return;
	const bool initial = !std::exchange( mSequence, current );
	bool hasContents = true;
	// It is only empty if it says so.
	if ( acquire( std::chrono::steady_clock::now() + 10 * RetryInterval, [] { return false; } ) ) {
		const auto offered = formats();
		hasContents = !offered || !offered->empty();
		release();
	}
	onChange( { ++mGeneration, Selection::Clipboard,
				initial		  ? ChangeReason::Initial
				: hasContents ? ChangeReason::OwnerSet
							  : ChangeReason::Cleared,
				hasContents, false } );
}

ClipboardRead::Result SnapshotClipboardWorker::serve( const ClipboardRead& request ) {
	if ( request.selection != Selection::Clipboard )
		return Err( ReadError::NoSelection );
	const auto isStale = [&] {
		return request.generation != mGeneration || mSequence != sequence();
	};
	if ( isStale() )
		return Err( ReadError::Stale );
	const auto isCancelled = [&] { return request.cancel.isCancellationRequested(); };
	if ( !acquire( request.deadline, isCancelled ) )
		return Err( isStopping() || isCancelled() ? ReadError::Cancelled : ReadError::Timeout );
	ClipboardRead::Result result = Err( ReadError::Stale );
	if ( !isStale() ) {
		if ( request.format.empty() ) {
			if ( auto offered = formats(); !offered )
				result = Err( offered.error() );
			else if ( offered->empty() )
				result = Err( ReadError::NoSelection );
			else if ( offered->size() > MaxFormats )
				result = Err( ReadError::TooLarge );
			else
				result =
					Ok( Offer{ mGeneration, Selection::Clipboard, std::move( offered ).value() } );
		} else {
			auto data = read( request.format, request.maxBytes );
			if ( !data )
				result = Err( data.error() );
			else if ( data->size() > request.maxBytes )
				result = Err( ReadError::TooLarge );
			else
				result = Ok( std::move( data ).value() );
		}
		// The number can also change when an application produces the data that it had promised.
		if ( isExclusive() )
			mSequence = sequence();
		else if ( isStale() )
			result = Err( ReadError::Stale );
	}
	release();
	if ( isCancelled() )
		return Err( ReadError::Cancelled );
	if ( std::chrono::steady_clock::now() >= request.deadline )
		return Err( ReadError::Timeout );
	return result;
}

ClipboardPublication::Result
SnapshotClipboardWorker::serve( ClipboardPublication& publication,
								const Observer::ChangeCallback& onChange ) {
	if ( publication.selection != Selection::Clipboard )
		return Err( PublishError::Unavailable );
	const auto content = PublishedContent::create( std::move( publication.content ) );
	if ( !content )
		return Err( content.error() );
	if ( !acquire( std::chrono::steady_clock::now() + PublishTimeout, [] { return false; } ) )
		return Err( isStopping() ? PublishError::Cancelled : PublishError::NotAcquired );
	const auto written = write( **content );
	release();
	if ( !written )
		return Err( written.error() );
	// If another application replaced them already, that is the next change.
	mSequence = written.value();
	onChange( { ++mGeneration, Selection::Clipboard, ChangeReason::OwnerSet, true, true } );
	return Ok( mGeneration );
}

} // namespace EE::System::Clipboard::Private
