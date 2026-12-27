#include <eepp/config.hpp>

#if defined( EE_CLIPBOARD_X11 ) || defined( EE_CLIPBOARD_WAYLAND )

#include <eepp/clipboard/platform/clipboardworker.hpp>

#include <cerrno>
#include <eepp/core/utf.hpp>
#include <fcntl.h>
#include <iterator>
#include <system_error>
#include <unistd.h>

namespace EE::System::Clipboard::Private {

PublishedText::PublishedText( std::string&& text ) : utf8( std::move( text ) ) {
	for ( auto it = utf8.begin(); it != utf8.end() && ( ascii || latin1 ); ) {
		Uint32 codepoint;
		it = Utf8::decode( it, utf8.end(), codepoint );
		ascii = ascii && codepoint < 0x80;
		latin1 = latin1 && ( codepoint == '\t' || codepoint == '\n' ||
							 ( codepoint >= 0x20 && codepoint < 0x7f ) ||
							 ( codepoint >= 0xa0 && codepoint <= 0xff ) );
	}
}

std::string PublishedText::toLatin1() const {
	std::string bytes;
	bytes.reserve( utf8.size() );
	Utf8::toLatin1( utf8.begin(), utf8.end(), std::back_inserter( bytes ) );
	return bytes;
}

void ClipboardWorker::start( Observer::ChangeCallback onChange,
							 Observer::StatusCallback onStatus ) {
	int ends[2];
	if ( pipe2( ends, O_CLOEXEC | O_NONBLOCK ) < 0 ) {
		onStatus( { ObserverState::NativeFailure, errno } );
		return;
	}
	mWakeRead = ends[0];
	mWakeWrite = ends[1];
	try {
		mThread = std::thread(
			[this, onChange = std::move( onChange ), onStatus] { work( onChange, onStatus ); } );
	} catch ( const std::system_error& error ) {
		onStatus( { ObserverState::NativeFailure, error.code().value() } );
	}
}

bool ClipboardWorker::submit( ClipboardRead&& request ) {
	{
		std::lock_guard lock( mMutex );
		if ( !mAccepting || mPending )
			return false;
		mPending.emplace( std::move( request ) );
	}
	wake();
	return true;
}

bool ClipboardWorker::submit( ClipboardPublication&& publication ) {
	{
		std::lock_guard lock( mMutex );
		auto& pending = mPendingPublications[static_cast<size_t>( publication.selection )];
		if ( !mAccepting || pending )
			return false;
		pending.emplace( std::move( publication ) );
	}
	wake();
	return true;
}

void ClipboardWorker::stop() {
	if ( mThread.joinable() ) {
		mStopping.store( true );
		wake();
		interrupt();
		mThread.join();
	}
	if ( mWakeRead >= 0 ) {
		::close( std::exchange( mWakeRead, -1 ) );
		::close( std::exchange( mWakeWrite, -1 ) );
	}
}

void ClipboardWorker::accept() {
	std::lock_guard lock( mMutex );
	mAccepting = true;
}

std::optional<ClipboardRead> ClipboardWorker::takeRead() {
	std::lock_guard lock( mMutex );
	return std::exchange( mPending, std::nullopt );
}

std::optional<ClipboardPublication> ClipboardWorker::takePublication() {
	std::lock_guard lock( mMutex );
	for ( auto& pending : mPendingPublications ) {
		if ( pending )
			return std::exchange( pending, std::nullopt );
	}
	return {};
}

void ClipboardWorker::wake() const {
	const char byte = 1;
	while ( ::write( mWakeWrite, &byte, 1 ) < 0 && errno == EINTR ) {
	}
}

void ClipboardWorker::clearWake() const {
	char bytes[64];
	while ( ::read( mWakeRead, bytes, sizeof( bytes ) ) < 0 && errno == EINTR ) {
	}
}

void ClipboardWorker::work( const Observer::ChangeCallback& onChange,
							const Observer::StatusCallback& onStatus ) {
	if ( isStopping() )
		return;
	const auto status = run( onChange, onStatus );
	std::optional<ClipboardRead> pending;
	decltype( mPendingPublications ) publications;
	{
		std::lock_guard lock( mMutex );
		mAccepting = false;
		pending = std::exchange( mPending, std::nullopt );
		publications.swap( mPendingPublications );
	}
	if ( pending )
		pending->complete( Err( isStopping() ? ReadError::Cancelled : ReadError::Unavailable ) );
	for ( auto& publication : publications ) {
		if ( publication ) {
			publication->complete(
				Err( isStopping() ? PublishError::Cancelled : PublishError::Unavailable ) );
		}
	}
	if ( !isStopping() )
		onStatus( status );
}

} // namespace EE::System::Clipboard::Private

#endif
