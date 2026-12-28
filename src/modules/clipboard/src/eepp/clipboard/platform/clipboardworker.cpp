#include <eepp/clipboard/platform/clipboardworker.hpp>

#include <algorithm>
#include <eepp/core/utf.hpp>
#include <iterator>
#include <system_error>
#include <utf8cpp/utf8.h>
#include <utility>

namespace EE::System::Clipboard::Private {

namespace {

/** The names under which the backends offer the text of a publication. */
constexpr std::string_view TextFormats[]{ "UTF8_STRING", "text/plain;charset=utf-8", "text/plain",
										  "STRING", "TEXT" };
/** Targets with a meaning of their own in X11. Refused everywhere, so that a publication does not
 * depend on the platform. */
constexpr std::string_view ReservedFormats[]{
	"TARGETS", "MULTIPLE",		  "TIMESTAMP",		  "INCR",
	"DELETE",  "INSERT_PROPERTY", "INSERT_SELECTION", "SAVE_TARGETS" };

template <size_t Size>
bool contains( const std::string_view ( &names )[Size], std::string_view name ) {
	return std::ranges::find( names, name ) != std::end( names );
}

} // namespace

PublishedText::PublishedText( std::string&& text ) : utf8( std::move( text ) ) {
	for ( auto it = utf8.begin(); it != utf8.end() && ( ascii || latin1 ); ) {
		Uint32 codepoint;
		it = Utf8::decode( it, utf8.end(), codepoint );
		ascii = ascii && codepoint < 0x80;
		latin1 = latin1 && ( codepoint == '\t' || codepoint == '\n' ||
							 ( codepoint >= 0x20 && codepoint < 0x7f ) ||
							 ( codepoint >= 0xa0 && codepoint <= 0xff ) );
	}
	if ( latin1 && !ascii ) {
		latin1Bytes.reserve( utf8.size() );
		Utf8::toLatin1( utf8.begin(), utf8.end(), std::back_inserter( latin1Bytes ) );
	}
}

Result<std::shared_ptr<const PublishedContent>, PublishError>
PublishedContent::create( Content&& content ) {
	auto published = std::make_shared<PublishedContent>();
	if ( content.text ) {
		if ( !utf8::is_valid( content.text->begin(), content.text->end() ) )
			return Err( PublishError::InvalidText );
		published->text.emplace( std::move( *content.text ) );
	}
	auto& formats = content.formats;
	if ( ( formats.empty() && !published->text ) || formats.size() > MaxFormats / 2 )
		return Err( PublishError::InvalidRequest );
	for ( auto it = formats.begin(); it != formats.end(); ++it ) {
		const auto& name = it->name;
		if ( name.empty() || name.size() > MaxFormatName ||
			 name.find( '\0' ) != std::string::npos || contains( ReservedFormats, name ) ||
			 ( published->text && contains( TextFormats, name ) ) ||
			 std::find_if( formats.begin(), it,
						   [&name]( const auto& other ) { return other.name == name; } ) != it )
			return Err( PublishError::InvalidRequest );
	}
	published->formats = std::move( formats );
	return Ok( std::shared_ptr<const PublishedContent>( std::move( published ) ) );
}

void ClipboardWorker::start( Observer::ChangeCallback onChange,
							 Observer::StatusCallback onStatus ) {
	if ( const int error = open() ) {
		onStatus( { ObserverState::NativeFailure, error } );
		return;
	}
	try {
		mThread = std::thread(
			[this, onChange = std::move( onChange ), onStatus] { work( onChange, onStatus ); } );
	} catch ( const std::system_error& error ) {
		close();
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
		close();
	}
}

void ClipboardWorker::setManager( bool enabled ) {
	if ( mThread.joinable() && mManager.exchange( enabled ) != enabled )
		wake();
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
