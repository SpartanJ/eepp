#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_HAIKU

#include <eepp/clipboard/platform/haiku/haikuclipboardobserver.hpp>

#include <Application.h>
#include <Bitmap.h>
#include <BitmapStream.h>
#include <Clipboard.h>
#include <DataIO.h>
#include <Entry.h>
#include <Looper.h>
#include <Message.h>
#include <Node.h>
#include <Path.h>
#include <TranslationUtils.h>
#include <TranslatorFormats.h>
#include <TranslatorRoster.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace EE::System::Clipboard::Private {

namespace {

constexpr const char* NativeText = "text/plain"; // Always UTF-8.
/** An archived BBitmap. */
constexpr const char* NativeBitmap = "image/bitmap";
/** Tracker names each file "r<device>_<inode>", and tells how to paste it in "m<device>_<inode>".
 */
constexpr int32 TrackerCopy = 'Tcsl';
constexpr int32 TrackerMove = 'Tmsl';

/** Calls a function with the name and type of each field until it returns false. */
template <typename Function> void forEachField( const BMessage& message, Function function ) {
	char* name = nullptr;
	type_code type = 0;
	for ( int32 i = 0; message.GetInfo( B_ANY_TYPE, i, &name, &type ) == B_OK; ++i ) {
		if ( !function( name, type ) )
			return;
	}
}

std::vector<std::string> pathsIn( const BMessage& message ) {
	std::vector<std::string> paths;
	forEachField( message, [&]( const char* name, type_code type ) {
		entry_ref ref;
		for ( int32 i = 0; type == B_REF_TYPE && message.FindRef( name, i, &ref ) == B_OK; ++i ) {
			const BPath path( &ref );
			if ( path.InitCheck() == B_OK )
				paths.emplace_back( path.Path() );
		}
		return true;
	} );
	return paths;
}

bool isCut( const BMessage& message ) {
	bool cut = false;
	forEachField( message, [&]( const char* name, type_code type ) {
		int32 mode = 0;
		cut = type == B_INT32_TYPE && name[0] == 'm' && message.FindInt32( name, &mode ) == B_OK &&
			  mode == TrackerMove;
		return !cut;
	} );
	return cut;
}

/** Bitmaps belong to the application server, and need a BApplication. */
bool canUseBitmaps() {
	return be_app != nullptr;
}

Result<ClipboardData, ReadError> pngFromBitmap( const BMessage& message ) {
	BMessage archive;
	if ( message.FindMessage( NativeBitmap, &archive ) != B_OK || !canUseBitmaps() )
		return Err( ReadError::UnsupportedFormat );
	auto bitmap = std::make_unique<BBitmap>( &archive );
	if ( bitmap->InitCheck() != B_OK )
		return Err( ReadError::InvalidData );
	BBitmapStream stream( bitmap.release() ); // Takes it.
	BMallocIO png;
	if ( BTranslatorRoster::Default()->Translate( &stream, nullptr, nullptr, &png, B_PNG_FORMAT ) !=
		 B_OK )
		return Err( ReadError::NativeFailure );
	const auto* bytes = static_cast<const Uint8*>( png.Buffer() );
	return Ok( ClipboardData( bytes, bytes + png.BufferLength() ) );
}

void addBitmap( BMessage& message, const ClipboardData& image ) {
	if ( !canUseBitmaps() )
		return;
	BMemoryIO stream( image.data(), image.size() );
	const std::unique_ptr<BBitmap> bitmap( BTranslationUtils::GetBitmap( &stream ) );
	BMessage archive;
	if ( bitmap && bitmap->Archive( &archive ) == B_OK )
		message.AddMessage( NativeBitmap, &archive );
}

void addFiles( BMessage& message, const std::vector<std::string>& paths, bool cut ) {
	for ( const auto& path : paths ) {
		entry_ref ref;
		node_ref node;
		if ( get_ref_for_path( path.c_str(), &ref ) != B_OK ||
			 BNode( &ref ).GetNodeRef( &node ) != B_OK )
			continue;
		char name[64];
		std::snprintf( name, sizeof( name ), "r%" B_PRIdDEV "_%" B_PRIdINO, node.device,
					   node.node );
		message.AddRef( name, &ref );
		name[0] = 'm';
		message.AddInt32( name, cut ? TrackerMove : TrackerCopy );
	}
}

} // namespace

class HaikuClipboardObserver::Watcher final : public BLooper {
  public:
	explicit Watcher( HaikuClipboardObserver& observer ) :
		BLooper( "eepp clipboard" ), mObserver( observer ) {}

	void MessageReceived( BMessage* message ) override {
		if ( message->what == B_CLIPBOARD_CHANGED )
			mObserver.wake();
		else
			BLooper::MessageReceived( message );
	}

  private:
	HaikuClipboardObserver& mObserver;
};

struct HaikuClipboardObserver::Native {
	std::unique_ptr<BClipboard> clipboard;
	Watcher* watcher{ nullptr }; // Deletes itself when it quits.
};

HaikuClipboardObserver::HaikuClipboardObserver() : mNative( std::make_unique<Native>() ) {}

HaikuClipboardObserver::~HaikuClipboardObserver() {
	stop();
}

void HaikuClipboardObserver::wake() {
	{
		std::lock_guard lock( mWakeMutex );
		mWoken = true;
	}
	mWakeCondition.notify_one();
}

int HaikuClipboardObserver::connect() {
	// Tests use a clipboard of their own.
	const char* name = std::getenv( "EEPP_CLIPBOARD_NAME" );
	// A separate object, because be_clipboard keeps the changes that other threads prepare.
	mNative->clipboard = std::make_unique<BClipboard>( name && *name ? name : "system" );
	mNative->watcher = new Watcher( *this );
	if ( const auto thread = mNative->watcher->Run(); thread < B_OK ) {
		delete std::exchange( mNative->watcher, nullptr );
		return thread;
	}
	return mNative->clipboard->StartWatching( BMessenger( mNative->watcher ) );
}

void HaikuClipboardObserver::disconnect() {
	if ( mNative->watcher ) {
		mNative->clipboard->StopWatching( BMessenger( mNative->watcher ) );
		const auto thread = mNative->watcher->Thread();
		if ( mNative->watcher->Lock() )
			mNative->watcher->Quit();
		// It uses this object until then.
		status_t result;
		wait_for_thread( thread, &result );
		mNative->watcher = nullptr;
	}
	mNative->clipboard.reset();
}

void HaikuClipboardObserver::wait() {
	std::unique_lock lock( mWakeMutex );
	mWakeCondition.wait( lock, [this] { return mWoken; } );
	mWoken = false;
}

Uint64 HaikuClipboardObserver::sequence() {
	return mNative->clipboard->SystemCount();
}

bool HaikuClipboardObserver::acquire() {
	// Also gets the current contents.
	return mNative->clipboard->Lock();
}

void HaikuClipboardObserver::release() {
	mNative->clipboard->Unlock();
}

Result<std::vector<std::string>, ReadError> HaikuClipboardObserver::formats() {
	const auto* message = mNative->clipboard->Data();
	if ( !message )
		return Err( ReadError::NativeFailure );
	std::vector<std::string> names;
	const auto add = [&names]( std::string_view name ) {
		if ( !name.empty() && name.size() <= MaxFormatName &&
			 std::ranges::find( names, name ) == names.end() )
			names.emplace_back( name );
	};
	forEachField( *message, [&]( const std::string_view name, type_code type ) {
		if ( type == B_MIME_TYPE )
			add( name == NativeText ? TextFormat : name );
		else if ( type == B_REF_TYPE )
			add( FileListFormat );
		else if ( type == B_MESSAGE_TYPE && name == NativeBitmap && canUseBitmaps() )
			add( PngFormat );
		return true;
	} );
	if ( isCut( *message ) )
		add( CutFormat );
	return Ok( std::move( names ) );
}

Result<ClipboardData, ReadError> HaikuClipboardObserver::read( const std::string& format,
															   size_t maxBytes ) {
	const auto* message = mNative->clipboard->Data();
	if ( !message )
		return Err( ReadError::NativeFailure );
	const void* bytes = nullptr;
	ssize_t size = 0;
	const std::string native = format == TextFormat ? NativeText : format;
	if ( message->FindData( native.c_str(), B_MIME_TYPE, &bytes, &size ) == B_OK ) {
		if ( static_cast<size_t>( size ) > maxBytes )
			return Err( ReadError::TooLarge );
		return Ok( bytesOf( { static_cast<const char*>( bytes ), static_cast<size_t>( size ) } ) );
	}
	if ( format == FileListFormat )
		return Ok( uriListOf( pathsIn( *message ) ) );
	if ( format == CutFormat )
		return Ok( bytesOf( isCut( *message ) ? "1" : "0" ) );
	if ( format == PngFormat )
		return pngFromBitmap( *message );
	return Err( ReadError::UnsupportedFormat );
}

Result<Uint64, PublishError> HaikuClipboardObserver::write( const PublishedContent& content ) {
	auto& clipboard = *mNative->clipboard;
	if ( clipboard.Clear() != B_OK )
		return Err( PublishError::NativeFailure );
	auto& message = *clipboard.Data();
	bool stored = true;
	const auto store = [&]( const char* name, std::string_view data ) {
		// Messages do not have empty fields.
		if ( data.empty() )
			return;
		stored =
			message.AddData( name, B_MIME_TYPE, data.data(), data.size(), false ) == B_OK && stored;
	};
	if ( content.text )
		store( NativeText, content.text->utf8 );
	const auto cut = std::ranges::find( content.formats, CutFormat, &ContentFormat::name );
	const bool isCut = cut != content.formats.end() && viewOf( cut->data ).starts_with( '1' );
	for ( const auto& [name, data] : content.formats ) {
		if ( name == FileListFormat )
			addFiles( message, pathsOf( data ), isCut );
		if ( name != CutFormat )
			store( name == TextFormat ? NativeText : name.c_str(), viewOf( data ) );
		if ( name.starts_with( "image/" ) && !message.HasMessage( NativeBitmap ) )
			addBitmap( message, data );
	}
	if ( !stored || clipboard.Commit() != B_OK ) {
		clipboard.Revert();
		return Err( PublishError::NativeFailure );
	}
	return Ok( Uint64{ clipboard.LocalCount() } );
}

} // namespace EE::System::Clipboard::Private

#endif
