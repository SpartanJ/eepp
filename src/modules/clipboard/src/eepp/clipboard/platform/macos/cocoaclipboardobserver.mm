#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_MACOS

#include <eepp/clipboard/platform/macos/cocoaclipboardobserver.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>

#import <AppKit/AppKit.h>

namespace EE::System::Clipboard::Private {

namespace {

/** Reading the change count takes about a microsecond. */
constexpr auto PollInterval = std::chrono::milliseconds( 250 );

struct NamedType {
	NSString* native;
	std::string_view name;
};

/** Types with a MIME name. The first one of each is the one that is written. */
const std::array<NamedType, 7>& namedTypes() {
	static const std::array<NamedType, 7> types{ { { NSPasteboardTypeString, TextFormat },
												   { NSPasteboardTypeHTML, HtmlFormat },
												   { NSPasteboardTypeRTF, RtfFormat },
												   { NSPasteboardTypePNG, PngFormat },
												   { @"public.jpeg", JpegFormat },
												   { @"com.compuserve.gif", GifFormat },
												   { NSPasteboardTypeFileURL, FileListFormat } } };
	return types;
}

std::string utf8( NSString* text ) {
	const char* bytes = [text UTF8String];
	return bytes ? bytes : "";
}

NSString* string( std::string_view text ) {
	return [[[NSString alloc] initWithBytes:text.data()
									 length:text.size()
								   encoding:NSUTF8StringEncoding] autorelease]
			   ?: @"";
}

NSData* dataOf( const ClipboardData& bytes ) {
	return [NSData dataWithBytes:bytes.data() length:bytes.size()];
}

ClipboardData bytesOf( NSData* data ) {
	const auto* bytes = static_cast<const Uint8*>( [data bytes] );
	return { bytes, bytes + [data length] };
}

std::string nameOf( NSString* type ) {
	for ( const auto& known : namedTypes() ) {
		if ( [type isEqualToString:known.native] )
			return std::string( known.name );
	}
	// Screenshots and many applications only offer TIFF, which few others read.
	return [type isEqualToString:NSPasteboardTypeTIFF] ? std::string( PngFormat ) : utf8( type );
}

NSString* typeOf( std::string_view name ) {
	const auto known = std::ranges::find( namedTypes(), name, &NamedType::name );
	return known != namedTypes().end() ? known->native : string( name );
}

/** Whether a name can be a uniform type identifier, which has the form of a reversed domain. */
bool isTypeIdentifier( std::string_view name ) {
	return name.find( '.' ) != std::string_view::npos &&
		   std::ranges::all_of( name, []( unsigned char c ) {
			   return std::isalnum( c ) || c == '.' || c == '-' || c >= 0x80;
		   } );
}

} // namespace

struct CocoaClipboardObserver::Native {
	NSPasteboard* pasteboard{ nil };
	NSAutoreleasePool* pool{ nil };
};

CocoaClipboardObserver::CocoaClipboardObserver() : mNative( std::make_unique<Native>() ) {}

CocoaClipboardObserver::~CocoaClipboardObserver() {
	stop();
}

void CocoaClipboardObserver::wake() {
	{
		std::lock_guard lock( mWakeMutex );
		mWoken = true;
	}
	mWakeCondition.notify_one();
}

int CocoaClipboardObserver::connect() {
	@autoreleasepool {
		// Tests use a pasteboard of their own.
		const char* name = std::getenv( "EEPP_CLIPBOARD_NAME" );
		mNative->pasteboard = [( name && *name ? [NSPasteboard pasteboardWithName:string( name )]
											   : [NSPasteboard generalPasteboard] ) retain];
	}
	return mNative->pasteboard ? 0 : 1;
}

void CocoaClipboardObserver::disconnect() {
	[mNative->pasteboard release];
	mNative->pasteboard = nil;
}

void CocoaClipboardObserver::wait() {
	std::unique_lock lock( mWakeMutex );
	mWakeCondition.wait_for( lock, PollInterval, [this] { return mWoken; } );
	mWoken = false;
}

Uint64 CocoaClipboardObserver::sequence() {
	@autoreleasepool {
		return static_cast<Uint64>( [mNative->pasteboard changeCount] );
	}
}

bool CocoaClipboardObserver::acquire() {
	mNative->pool = [[NSAutoreleasePool alloc] init];
	return true;
}

void CocoaClipboardObserver::release() {
	[mNative->pool drain];
	mNative->pool = nil;
}

Result<std::vector<std::string>, ReadError> CocoaClipboardObserver::formats() {
	std::vector<std::string> names;
	for ( NSString* type in [mNative->pasteboard types] ) {
		// These stand for types without a name.
		if ( [type hasPrefix:@"dyn."] )
			continue;
		auto name = nameOf( type );
		if ( !name.empty() && name.size() <= MaxFormatName &&
			 std::ranges::find( names, name ) == names.end() )
			names.push_back( std::move( name ) );
	}
	return Ok( std::move( names ) );
}

Result<ClipboardData, ReadError> CocoaClipboardObserver::read( const std::string& format,
															   size_t maxBytes ) {
	NSPasteboard* pasteboard = mNative->pasteboard;
	if ( format == FileListFormat ) {
		std::string list;
		NSArray* urls = [pasteboard
			readObjectsForClasses:@[ [NSURL class] ]
						  options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }];
		for ( NSURL* url in urls ) {
			// Finder can give references instead of paths.
			NSURL* path = [url filePathURL] ?: url;
			list += utf8( [path absoluteString] ) + "\r\n";
		}
		return list.empty() ? Result<ClipboardData, ReadError>(
								  Err( ReadError::UnsupportedFormat ) )
							: Ok( Private::bytesOf( list ) );
	}
	if ( format == TextFormat ) {
		NSString* text = [pasteboard stringForType:NSPasteboardTypeString];
		if ( !text )
			return Err( ReadError::UnsupportedFormat );
		// UTF-8 is never shorter in characters. The text can contain zeros.
		if ( [text length] > maxBytes )
			return Err( ReadError::TooLarge );
		NSData* data = [text dataUsingEncoding:NSUTF8StringEncoding allowLossyConversion:YES];
		return data ? Result<ClipboardData, ReadError>( Ok( bytesOf( data ) ) )
					: Err( ReadError::InvalidData );
	}
	NSData* data = [pasteboard dataForType:typeOf( format )];
	if ( !data && format == PngFormat ) {
		NSData* tiff = [pasteboard dataForType:NSPasteboardTypeTIFF];
		NSBitmapImageRep* image = tiff ? [NSBitmapImageRep imageRepWithData:tiff] : nil;
		data = [image representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
	}
	if ( !data )
		return Err( ReadError::UnsupportedFormat );
	if ( [data length] > maxBytes )
		return Err( ReadError::TooLarge );
	return Ok( bytesOf( data ) );
}

Result<Uint64, PublishError> CocoaClipboardObserver::write( const PublishedContent& content ) {
	// Each file is an item. The first item has everything else.
	NSMutableArray* items = [NSMutableArray array];
	NSPasteboardItem* main = [[[NSPasteboardItem alloc] init] autorelease];
	[items addObject:main];
	BOOL stored = YES;
	if ( content.text ) {
		stored = [main setString:string( content.text->utf8 ) forType:NSPasteboardTypeString];
	}
	std::vector<const ContentFormat*> others;
	for ( const auto& format : content.formats ) {
		const auto& [name, data] = format;
		if ( name == FileListFormat ) {
			NSPasteboardItem* item = main;
			for ( const auto& path : pathsOf( data ) ) {
				if ( !item ) {
					item = [[[NSPasteboardItem alloc] init] autorelease];
					[items addObject:item];
				}
				NSURL* url = [NSURL fileURLWithPath:string( path )];
				stored = [item setString:[url absoluteString] forType:NSPasteboardTypeFileURL] &&
						 stored;
				item = nil;
			}
			continue;
		}
		// Items only accept uniform type identifiers, so the other names go on the pasteboard.
		const auto known = std::ranges::find( namedTypes(), name, &NamedType::name );
		if ( known == namedTypes().end() && !isTypeIdentifier( name ) )
			others.push_back( &format );
		else
			stored = [main setData:dataOf( data ) forType:typeOf( name )] && stored;
		if ( name.starts_with( "image/" ) ) {
			// For the applications that only read TIFF.
			NSBitmapImageRep* image = [NSBitmapImageRep imageRepWithData:dataOf( data )];
			if ( NSData* tiff = [image TIFFRepresentation] )
				[main setData:tiff forType:NSPasteboardTypeTIFF];
		}
	}
	if ( !stored )
		return Err( PublishError::NativeFailure );
	NSPasteboard* pasteboard = mNative->pasteboard;
	const auto count = [pasteboard clearContents];
	stored = [pasteboard writeObjects:items];
	for ( const auto* format : others ) {
		if ( stored ) {
			[pasteboard addTypes:@[ string( format->name ) ] owner:nil];
			stored = [pasteboard setData:dataOf( format->data ) forType:string( format->name )];
		}
	}
	if ( !stored ) {
		return Err( [pasteboard changeCount] != count ? PublishError::NotAcquired
													  : PublishError::NativeFailure );
	}
	return Ok( static_cast<Uint64>( count ) );
}

} // namespace EE::System::Clipboard::Private

#endif
