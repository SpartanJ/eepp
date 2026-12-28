#include "clipboardmonitor.hpp"

#include <algorithm>
#include <eepp/core/utf.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <iterator>
#include <utf8cpp/utf8.h>
#include <utility>

namespace EEClip {

using namespace EE::System;
using namespace EE::System::Clipboard;

namespace {

/** Set by password managers. The value "secret" asks clipboard managers to ignore the contents. */
constexpr std::string_view SecretHint{ "x-kde-passwordManagerHint" };
constexpr size_t MaxHintBytes = 64;
constexpr size_t MaxTextBytes = 1024 * 1024;
constexpr Uint32 SelectionTimer = 0x65656350;
/** Selecting text changes PRIMARY continuously. Read it once the selection settles. */
constexpr auto SelectionDelay = 400;

} // namespace

ClipboardMonitor::ClipboardMonitor( UI::UISceneNode& scene, Executor& executor,
									Callbacks callbacks ) :
	mScene( scene ),
	mExecutor( executor ),
	mCallbacks( std::move( callbacks ) ),
	mObserver(
		executor, [this]( const SelectionChange& change ) { changed( change ); },
		[this]( const ObserverStatus& status ) {
			mStatus = status;
			mCallbacks.statusChanged();
		} ) {}

ClipboardMonitor::~ClipboardMonitor() {
	stop();
}

void ClipboardMonitor::stop() {
	mStopped = true;
	mPending = {};
	mScene.removeActionsByTag( SelectionTimer );
	mObserver.stop();
}

bool ClipboardMonitor::captures( Selection selection ) const {
	return !mStopped && !mPaused && ( selection == Selection::Clipboard || mCaptureSelection );
}

void ClipboardMonitor::setPaused( bool paused ) {
	mPaused = paused;
	if ( paused )
		mPending = {};
}

void ClipboardMonitor::setCaptureSelection( bool capture ) {
	mCaptureSelection = capture;
	if ( !capture )
		mPending[static_cast<size_t>( Selection::Primary )].reset();
}

void ClipboardMonitor::changed( const SelectionChange& change ) {
	mPending[static_cast<size_t>( change.selection )].reset();
	if ( change.selection == Selection::Primary )
		mScene.removeActionsByTag( SelectionTimer );
	if ( !change.hasOwner || change.selfPublished || !captures( change.selection ) )
		return;
	if ( change.selection == Selection::Primary ) {
		mScene.setTimeout(
			[this, generation = change.generation] { ready( Selection::Primary, generation ); },
			Milliseconds( SelectionDelay ), SelectionTimer );
	} else {
		ready( change.selection, change.generation );
	}
}

void ClipboardMonitor::ready( Selection selection, Uint64 generation ) {
	if ( !captures( selection ) )
		return;
	mPending[static_cast<size_t>( selection )] = generation;
	next();
}

void ClipboardMonitor::next() {
	// The observer accepts one operation at a time.
	if ( mReading )
		return;
	for ( const auto selection : { Selection::Clipboard, Selection::Primary } ) {
		const auto generation =
			std::exchange( mPending[static_cast<size_t>( selection )], std::nullopt );
		if ( !generation )
			continue;
		mReading = true;
		(void)mObserver.inspect( selection, *generation )
			.then( mExecutor, [this, selection]( const Result<Offer, ReadError>& offer ) {
				if ( offer )
					read( offer.value() );
				else
					finish( selection, offer.error() );
			} );
		return;
	}
}

void ClipboardMonitor::read( const Offer& offer ) {
	if ( std::ranges::find( offer.formats, SecretHint ) == offer.formats.end() ) {
		readText( offer );
		return;
	}
	(void)mObserver.read( offer, SecretHint, { .maxBytes = MaxHintBytes } )
		.then( mExecutor, [this, offer]( const Result<ClipboardData, ReadError>& hint ) {
			if ( !hint && hint.error() == ReadError::Stale ) {
				finish( offer.selection, hint.error() );
				return;
			}
			// A hint that cannot be read protects the contents as well.
			if ( !hint || std::ranges::equal( hint.value(), std::string_view( "secret" ) ) ) {
				if ( captures( offer.selection ) )
					mCallbacks.skipped( Skipped::Secret );
				finish( offer.selection, {} );
				return;
			}
			readText( offer );
		} );
}

void ClipboardMonitor::readText( const Offer& offer ) {
	const auto format = offer.preferredTextFormat();
	if ( format.empty() || !captures( offer.selection ) ) {
		finish( offer.selection, {} );
		return;
	}
	(void)mObserver.read( offer, format )
		.then( mExecutor, [this, selection = offer.selection, latin1 = format == "STRING"](
							  const Result<ClipboardData, ReadError>& data ) {
			if ( !data ) {
				finish( selection, data.error() );
				return;
			}
			const auto& bytes = data.value();
			std::string text;
			if ( latin1 ) {
				text.reserve( bytes.size() );
				Utf8::fromLatin1( bytes.begin(), bytes.end(), std::back_inserter( text ) );
			} else {
				text.assign( bytes.begin(), bytes.end() );
			}
			if ( !utf8::is_valid( text.begin(), text.end() ) ) {
				finish( selection, ReadError::InvalidData );
				return;
			}
			// ISO-8859-1 grows when converted. Text that could not be restored is not captured.
			if ( text.size() > MaxTextBytes ) {
				finish( selection, ReadError::TooLarge );
				return;
			}
			if ( captures( selection ) )
				mCallbacks.captured( std::move( text ) );
			finish( selection, {} );
		} );
}

void ClipboardMonitor::finish( Selection selection, std::optional<ReadError> error ) {
	mReading = false;
	if ( error && captures( selection ) ) {
		switch ( *error ) {
			// The selection changed or disappeared. A newer change was or will be reported.
			case ReadError::Stale:
			case ReadError::NoSelection:
			case ReadError::Cancelled:
				break;
			case ReadError::TooLarge:
				mCallbacks.skipped( Skipped::TooLarge );
				break;
			default:
				mCallbacks.skipped( Skipped::Unreadable );
				break;
		}
	}
	next();
}

void ClipboardMonitor::publish( Selection selection, std::string text,
								std::function<void( bool )> done ) {
	(void)mObserver.publishText( selection, std::move( text ) )
		.then( mExecutor,
			   [this, done = std::move( done )]( const Result<Uint64, PublishError>& result ) {
				   if ( !mStopped )
					   done( static_cast<bool>( result ) );
			   } );
}

} // namespace EEClip
