#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_WIN

#include <eepp/clipboard/platform/windows/windowsclipboardobserver.hpp>

#include <algorithm>
#include <charconv>
#include <cstring>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// After windows.h, which they depend on.
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>

namespace EE::System::Clipboard::Private {

namespace {

constexpr wchar_t WindowClass[] = L"eeppClipboardWindow";

/** Registered formats with a MIME name. The first one of each is the one that is written. */
struct NamedFormat {
	const wchar_t* native;
	std::string_view name;
};
constexpr NamedFormat NamedFormats[]{
	{ L"HTML Format", HtmlFormat },
	{ L"Rich Text Format", RtfFormat },
	{ L"PNG", PngFormat },
	{ L"image/png", PngFormat },
	{ L"JFIF", JpegFormat },
	{ L"image/jpeg", JpegFormat },
	{ L"GIF", GifFormat },
	{ L"image/gif", GifFormat },
	{ L"Preferred DropEffect", CutFormat },
};

std::wstring wide( std::string_view text ) {
	std::wstring result(
		MultiByteToWideChar( CP_UTF8, 0, text.data(), static_cast<int>( text.size() ), nullptr, 0 ),
		L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, text.data(), static_cast<int>( text.size() ), result.data(),
						 static_cast<int>( result.size() ) );
	return result;
}

std::string utf8( std::wstring_view text ) {
	std::string result( WideCharToMultiByte( CP_UTF8, 0, text.data(),
											 static_cast<int>( text.size() ), nullptr, 0, nullptr,
											 nullptr ),
						'\0' );
	WideCharToMultiByte( CP_UTF8, 0, text.data(), static_cast<int>( text.size() ), result.data(),
						 static_cast<int>( result.size() ), nullptr, nullptr );
	return result;
}

template <typename T> struct ComDeleter {
	void operator()( T* object ) const { object->Release(); }
};
template <typename T> using ComPtr = std::unique_ptr<T, ComDeleter<T>>;

/** Calls a function that returns an object through its last argument. */
template <typename T, typename Function> ComPtr<T> create( Function function ) {
	T* object = nullptr;
	return ComPtr<T>( SUCCEEDED( function( &object ) ) ? object : nullptr );
}

ComPtr<IWICImagingFactory> imagingFactory() {
	return create<IWICImagingFactory>( []( IWICImagingFactory** factory ) {
		return CoCreateInstance( CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
								 IID_IWICImagingFactory, reinterpret_cast<void**>( factory ) );
	} );
}

/** Decodes the first frame of an image to a pixel format. */
ComPtr<IWICBitmapSource> decode( IWICImagingFactory& factory, std::string_view data,
								 const WICPixelFormatGUID& format ) {
	const auto stream = create<IWICStream>(
		[&factory]( IWICStream** stream ) { return factory.CreateStream( stream ); } );
	if ( !stream || FAILED( stream->InitializeFromMemory(
						reinterpret_cast<BYTE*>( const_cast<char*>( data.data() ) ),
						static_cast<DWORD>( data.size() ) ) ) )
		return {};
	const auto decoder = create<IWICBitmapDecoder>( [&]( IWICBitmapDecoder** decoder ) {
		return factory.CreateDecoderFromStream( stream.get(), nullptr,
												WICDecodeMetadataCacheOnDemand, decoder );
	} );
	if ( !decoder )
		return {};
	const auto frame = create<IWICBitmapFrameDecode>(
		[&decoder]( IWICBitmapFrameDecode** frame ) { return decoder->GetFrame( 0, frame ); } );
	if ( !frame )
		return {};
	return create<IWICBitmapSource>( [&]( IWICBitmapSource** source ) {
		return WICConvertBitmapSource( format, frame.get(), source );
	} );
}

/** Encodes a device independent bitmap, which is a BMP file without its first header. */
Result<ClipboardData, ReadError> pngFromBitmap( std::string_view bitmap ) {
	BITMAPINFOHEADER header;
	if ( bitmap.size() < sizeof( header ) )
		return Err( ReadError::InvalidData );
	std::memcpy( &header, bitmap.data(), sizeof( header ) );
	size_t offset = header.biSize;
	if ( header.biSize == sizeof( header ) && header.biCompression == BI_BITFIELDS )
		offset += 3 * sizeof( DWORD );
	if ( header.biClrUsed )
		offset += size_t{ header.biClrUsed } * sizeof( RGBQUAD );
	else if ( header.biBitCount <= 8 )
		offset += ( size_t{ 1 } << header.biBitCount ) * sizeof( RGBQUAD );
	if ( header.biSize < sizeof( header ) || offset > bitmap.size() )
		return Err( ReadError::InvalidData );
	BITMAPFILEHEADER file{};
	file.bfType = 0x4D42; // "BM"
	file.bfSize = static_cast<DWORD>( sizeof( file ) + bitmap.size() );
	file.bfOffBits = static_cast<DWORD>( sizeof( file ) + offset );
	std::string bmp( sizeof( file ) + bitmap.size(), '\0' );
	std::memcpy( bmp.data(), &file, sizeof( file ) );
	std::memcpy( bmp.data() + sizeof( file ), bitmap.data(), bitmap.size() );

	const auto factory = imagingFactory();
	if ( !factory )
		return Err( ReadError::NativeFailure );
	const auto source = decode( *factory, bmp, GUID_WICPixelFormat24bppBGR );
	if ( !source )
		return Err( ReadError::InvalidData );
	const auto stream = create<IStream>(
		[]( IStream** stream ) { return CreateStreamOnHGlobal( nullptr, TRUE, stream ); } );
	const auto encoder = create<IWICBitmapEncoder>( [&factory]( IWICBitmapEncoder** encoder ) {
		return factory->CreateEncoder( GUID_ContainerFormatPng, nullptr, encoder );
	} );
	if ( !stream || !encoder ||
		 FAILED( encoder->Initialize( stream.get(), WICBitmapEncoderNoCache ) ) )
		return Err( ReadError::NativeFailure );
	const auto frame = create<IWICBitmapFrameEncode>( [&encoder]( IWICBitmapFrameEncode** frame ) {
		return encoder->CreateNewFrame( frame, nullptr );
	} );
	HGLOBAL memory = nullptr;
	STATSTG stat{};
	if ( !frame || FAILED( frame->Initialize( nullptr ) ) ||
		 FAILED( frame->WriteSource( source.get(), nullptr ) ) || FAILED( frame->Commit() ) ||
		 FAILED( encoder->Commit() ) || FAILED( stream->Stat( &stat, STATFLAG_NONAME ) ) ||
		 FAILED( GetHGlobalFromStream( stream.get(), &memory ) ) )
		return Err( ReadError::NativeFailure );
	// The block can be larger than the stream.
	const auto* bytes = static_cast<const Uint8*>( GlobalLock( memory ) );
	if ( !bytes )
		return Err( ReadError::NativeFailure );
	ClipboardData png( bytes, bytes + stat.cbSize.QuadPart );
	GlobalUnlock( memory );
	return Ok( std::move( png ) );
}

/** A bitmap with transparency for the applications that do not read other images. */
std::string bitmapFromImage( std::string_view image ) {
	const auto factory = imagingFactory();
	const auto source = factory ? decode( *factory, image, GUID_WICPixelFormat32bppBGRA ) : nullptr;
	UINT width = 0;
	UINT height = 0;
	constexpr UINT64 maxBytes = Observer::MaxContentBytes * 4;
	if ( !source || FAILED( source->GetSize( &width, &height ) ) || !width || !height ||
		 UINT64{ width } * height * 4 > maxBytes )
		return {};
	BITMAPV5HEADER header{};
	header.bV5Size = sizeof( header );
	header.bV5Width = static_cast<LONG>( width );
	header.bV5Height = static_cast<LONG>( height ); // From the bottom, as everyone reads it.
	header.bV5Planes = 1;
	header.bV5BitCount = 32;
	header.bV5Compression = BI_BITFIELDS;
	header.bV5SizeImage = width * height * 4;
	header.bV5RedMask = 0x00FF0000;
	header.bV5GreenMask = 0x0000FF00;
	header.bV5BlueMask = 0x000000FF;
	header.bV5AlphaMask = 0xFF000000;
	header.bV5CSType = 0x73524742; // LCS_sRGB.
	header.bV5Intent = LCS_GM_IMAGES;
	const UINT stride = width * 4;
	std::string bitmap( sizeof( header ) + size_t{ stride } * height, '\0' );
	std::memcpy( bitmap.data(), &header, sizeof( header ) );
	auto* pixels = reinterpret_cast<BYTE*>( bitmap.data() + sizeof( header ) );
	for ( UINT y = 0; y < height; ++y ) {
		const WICRect row{ 0, static_cast<INT>( y ), static_cast<INT>( width ), 1 };
		if ( FAILED( source->CopyPixels( &row, stride, stride,
										 pixels + size_t{ stride } * ( height - 1 - y ) ) ) )
			return {};
	}
	return bitmap;
}

constexpr std::string_view FragmentStart{ "<!--StartFragment-->" };
constexpr std::string_view FragmentEnd{ "<!--EndFragment-->" };

/** "HTML Format" starts with the offsets of the document and of what was selected in it. */
std::string_view documentOf( std::string_view html ) {
	const auto offset = [html]( std::string_view name ) -> size_t {
		const auto position = html.find( name );
		if ( position == std::string_view::npos )
			return std::string_view::npos;
		// It can be -1 if there is only a fragment.
		size_t value = std::string_view::npos;
		const auto* first = html.data() + position + name.size();
		std::from_chars( first, html.data() + html.size(), value );
		return value;
	};
	for ( const auto& [start, end] : { std::pair{ "StartHTML:", "EndHTML:" },
									   std::pair{ "StartFragment:", "EndFragment:" } } ) {
		const auto from = offset( start );
		const auto to = std::min( offset( end ), html.size() );
		if ( from < to )
			return html.substr( from, to - from );
	}
	return {};
}

std::string htmlFormatOf( std::string_view html ) {
	std::string document( html );
	if ( document.find( FragmentStart ) == std::string::npos ||
		 document.find( FragmentEnd ) == std::string::npos ) {
		document = std::string( "<html><body>" )
					   .append( FragmentStart )
					   .append( html )
					   .append( FragmentEnd )
					   .append( "</body></html>" );
	}
	constexpr char header[] = "Version:0.9\r\nStartHTML:%010zu\r\nEndHTML:%010zu\r\n"
							  "StartFragment:%010zu\r\nEndFragment:%010zu\r\n";
	char offsets[160];
	// The numbers have a fixed width.
	const size_t start = std::snprintf( offsets, sizeof( offsets ), header, size_t{ 0 },
										size_t{ 0 }, size_t{ 0 }, size_t{ 0 } );
	std::snprintf( offsets, sizeof( offsets ), header, start, start + document.size(),
				   start + document.find( FragmentStart ) + FragmentStart.size(),
				   start + document.find( FragmentEnd ) );
	return offsets + document;
}

std::string dropFilesOf( const std::vector<std::string>& paths ) {
	std::wstring list;
	for ( const auto& path : paths )
		list.append( wide( path ) ).push_back( L'\0' );
	list.push_back( L'\0' );
	DROPFILES header{};
	header.pFiles = sizeof( header );
	header.fWide = TRUE;
	std::string data( sizeof( header ) + list.size() * sizeof( wchar_t ), '\0' );
	std::memcpy( data.data(), &header, sizeof( header ) );
	std::memcpy( data.data() + sizeof( header ), list.data(), list.size() * sizeof( wchar_t ) );
	return data;
}

/** The bytes of an open clipboard. Their size is that of the memory block, which can be larger. */
struct NativeData {
	explicit NativeData( UINT format ) :
		handle( GetClipboardData( format ) ), bytes( handle ? GlobalLock( handle ) : nullptr ) {}

	~NativeData() {
		if ( bytes )
			GlobalUnlock( handle );
	}

	NativeData( const NativeData& ) = delete;
	NativeData& operator=( const NativeData& ) = delete;

	std::string_view view() const {
		return bytes ? std::string_view( static_cast<const char*>( bytes ), GlobalSize( handle ) )
					 : std::string_view();
	}

	HANDLE handle;
	void* bytes;
};

bool store( UINT format, std::string_view data ) {
	// An empty block cannot be locked.
	HGLOBAL memory = GlobalAlloc( GMEM_MOVEABLE, std::max<size_t>( data.size(), 1 ) );
	void* bytes = memory ? GlobalLock( memory ) : nullptr;
	if ( bytes ) {
		std::memcpy( bytes, data.data(), data.size() );
		if ( data.empty() )
			*static_cast<char*>( bytes ) = 0;
		GlobalUnlock( memory );
		// The system owns it if it succeeds.
		if ( format && SetClipboardData( format, memory ) )
			return true;
	}
	if ( memory )
		GlobalFree( memory );
	return false;
}

/** The name of a format, or nothing if it has no use for other applications. */
std::string nameOf( UINT format ) {
	switch ( format ) {
		case CF_UNICODETEXT:
			return std::string( TextFormat );
		case CF_HDROP:
			return std::string( FileListFormat );
		case CF_DIB:
			return std::string( PngFormat );
		default:
			break;
	}
	wchar_t native[MaxFormatName + 1];
	const int size = GetClipboardFormatNameW( format, native, MaxFormatName + 1 );
	if ( size <= 0 )
		return {};
	const std::wstring_view name( native, size );
	const auto known = std::ranges::find( NamedFormats, name, &NamedFormat::native );
	return known != std::end( NamedFormats ) ? std::string( known->name ) : utf8( name );
}

} // namespace

struct WindowsClipboardObserver::Native {
	HANDLE wake{ nullptr };
	HWND window{ nullptr };
	bool listening{ false };
	bool com{ false };
};

WindowsClipboardObserver::WindowsClipboardObserver() : mNative( std::make_unique<Native>() ) {}

WindowsClipboardObserver::~WindowsClipboardObserver() {
	stop();
}

int WindowsClipboardObserver::open() {
	mNative->wake = CreateEventW( nullptr, FALSE, FALSE, nullptr );
	return mNative->wake ? 0 : static_cast<int>( GetLastError() );
}

void WindowsClipboardObserver::close() {
	CloseHandle( mNative->wake );
	mNative->wake = nullptr;
}

void WindowsClipboardObserver::wake() {
	SetEvent( mNative->wake );
}

int WindowsClipboardObserver::connect() {
	mNative->com = SUCCEEDED( CoInitializeEx( nullptr, COINIT_APARTMENTTHREADED ) );
	const HINSTANCE instance = GetModuleHandleW( nullptr );
	WNDCLASSW windowClass{};
	windowClass.lpfnWndProc = DefWindowProcW;
	windowClass.hInstance = instance;
	windowClass.lpszClassName = WindowClass;
	if ( !RegisterClassW( &windowClass ) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS )
		return static_cast<int>( GetLastError() );
	mNative->window = CreateWindowExW( 0, WindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
									   instance, nullptr );
	if ( !mNative->window || !AddClipboardFormatListener( mNative->window ) )
		return static_cast<int>( GetLastError() );
	mNative->listening = true;
	return 0;
}

void WindowsClipboardObserver::disconnect() {
	if ( mNative->listening )
		RemoveClipboardFormatListener( mNative->window );
	if ( mNative->window )
		DestroyWindow( mNative->window );
	if ( mNative->com )
		CoUninitialize();
	mNative->window = nullptr;
	mNative->listening = mNative->com = false;
}

void WindowsClipboardObserver::wait() {
	// Every message means that the clipboard may have changed.
	MsgWaitForMultipleObjects( 1, &mNative->wake, FALSE, INFINITE, QS_ALLINPUT );
	MSG message;
	while ( PeekMessageW( &message, nullptr, 0, 0, PM_REMOVE ) )
		DispatchMessageW( &message );
}

Uint64 WindowsClipboardObserver::sequence() {
	return GetClipboardSequenceNumber();
}

bool WindowsClipboardObserver::acquire() {
	return OpenClipboard( mNative->window );
}

void WindowsClipboardObserver::release() {
	CloseClipboard();
}

Result<std::vector<std::string>, ReadError> WindowsClipboardObserver::formats() {
	std::vector<std::string> names;
	SetLastError( ERROR_SUCCESS );
	for ( UINT format = EnumClipboardFormats( 0 ); format;
		  format = EnumClipboardFormats( format ) ) {
		auto name = nameOf( format );
		if ( !name.empty() && std::ranges::find( names, name ) == names.end() )
			names.push_back( std::move( name ) );
	}
	if ( GetLastError() != ERROR_SUCCESS )
		return Err( ReadError::NativeFailure );
	return Ok( std::move( names ) );
}

Result<ClipboardData, ReadError> WindowsClipboardObserver::read( const std::string& format,
																 size_t maxBytes ) {
	if ( format == TextFormat ) {
		const NativeData data( CF_UNICODETEXT );
		if ( !data.bytes )
			return Err( ReadError::UnsupportedFormat );
		std::wstring_view text( static_cast<const wchar_t*>( data.bytes ),
								data.view().size() / sizeof( wchar_t ) );
		text = text.substr( 0, text.find( L'\0' ) );
		// UTF-8 is never shorter in characters.
		return text.size() > maxBytes
				   ? Result<ClipboardData, ReadError>( Err( ReadError::TooLarge ) )
				   : Ok( bytesOf( utf8( text ) ) );
	}
	if ( format == FileListFormat ) {
		const NativeData data( CF_HDROP );
		if ( !data.bytes )
			return Err( ReadError::UnsupportedFormat );
		const auto drop = static_cast<HDROP>( data.handle );
		std::vector<std::string> paths;
		const UINT count = DragQueryFileW( drop, 0xFFFFFFFF, nullptr, 0 );
		for ( UINT i = 0; i < count; ++i ) {
			std::wstring path( DragQueryFileW( drop, i, nullptr, 0 ), L'\0' );
			DragQueryFileW( drop, i, path.data(), static_cast<UINT>( path.size() + 1 ) );
			paths.push_back( utf8( path ) );
		}
		return Ok( uriListOf( paths ) );
	}
	UINT native = 0;
	for ( const auto& known : NamedFormats ) {
		if ( known.name == format && !native ) {
			const UINT registered = RegisterClipboardFormatW( known.native );
			native = IsClipboardFormatAvailable( registered ) ? registered : 0;
		}
	}
	if ( !native && format == PngFormat ) {
		const NativeData bitmap( CF_DIB );
		return bitmap.bytes ? pngFromBitmap( bitmap.view() ) : Err( ReadError::UnsupportedFormat );
	}
	if ( !native )
		native = RegisterClipboardFormatW( wide( format ).c_str() );
	if ( !native || !IsClipboardFormatAvailable( native ) )
		return Err( ReadError::UnsupportedFormat );
	const NativeData data( native );
	auto view = data.view();
	if ( view.size() > maxBytes )
		return Err( ReadError::TooLarge );
	if ( format == CutFormat ) {
		DWORD effect = 0;
		std::memcpy( &effect, view.data(), std::min( view.size(), sizeof( effect ) ) );
		return Ok( bytesOf( effect & DROPEFFECT_MOVE ? "1" : "0" ) );
	}
	if ( format == HtmlFormat )
		view = documentOf( view.substr( 0, view.find( '\0' ) ) );
	else if ( format == RtfFormat )
		view = view.substr( 0, view.find( '\0' ) );
	return Ok( bytesOf( view ) );
}

Result<Uint64, PublishError> WindowsClipboardObserver::write( const PublishedContent& content ) {
	if ( !EmptyClipboard() )
		return Err( PublishError::NativeFailure );
	bool stored = true;
	if ( content.text ) {
		const auto text = wide( content.text->utf8 );
		stored = store( CF_UNICODETEXT, { reinterpret_cast<const char*>( text.c_str() ),
										  ( text.size() + 1 ) * sizeof( wchar_t ) } );
	}
	for ( const auto& [name, data] : content.formats ) {
		const auto bytes = viewOf( data );
		if ( name == TextFormat ) {
			// Only text that the application encoded itself gets here.
			const auto text = wide( bytes );
			stored &= store( CF_UNICODETEXT, { reinterpret_cast<const char*>( text.c_str() ),
											   ( text.size() + 1 ) * sizeof( wchar_t ) } );
			continue;
		}
		if ( name == FileListFormat ) {
			if ( const auto paths = pathsOf( data ); !paths.empty() )
				stored &= store( CF_HDROP, dropFilesOf( paths ) );
			continue;
		}
		const auto known = std::ranges::find( NamedFormats, name, &NamedFormat::name );
		const UINT native = known != std::end( NamedFormats )
								? RegisterClipboardFormatW( known->native )
								: RegisterClipboardFormatW( wide( name ).c_str() );
		if ( name == CutFormat ) {
			const DWORD effect = bytes.starts_with( '1' ) ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
			stored &=
				store( native, { reinterpret_cast<const char*>( &effect ), sizeof( effect ) } );
		} else {
			stored &=
				store( native, name == HtmlFormat ? htmlFormatOf( bytes ) : std::string( bytes ) );
		}
		if ( name.starts_with( "image/" ) && !IsClipboardFormatAvailable( CF_DIBV5 ) ) {
			if ( const auto bitmap = bitmapFromImage( bytes ); !bitmap.empty() )
				stored &= store( CF_DIBV5, bitmap );
		}
	}
	if ( !stored ) {
		EmptyClipboard();
		return Err( PublishError::NativeFailure );
	}
	return Ok( sequence() );
}

} // namespace EE::System::Clipboard::Private

#endif
