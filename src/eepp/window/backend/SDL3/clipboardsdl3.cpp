#include <eepp/system/log.hpp>
#include <eepp/window/backend/SDL3/clipboardsdl3.hpp>
#include <eepp/window/backend/SDL3/windowsdl3.hpp>

#include <cstring>
#include <memory>
#include <utility>

#ifdef EE_BACKEND_SDL3

namespace EE { namespace Window { namespace Backend { namespace SDL3 {

ClipboardSDL::PrimarySelectionSupport ClipboardSDL::sPrimarySelectionSupport =
	PrimarySelectionSupport::Unknown;

namespace {

/** An offer, owned by SDL from the call that sets it until its cleanup callback. */
struct ClipboardDataContext {
	Clipboard::DataCallback callback;
	Clipboard::CleanupCallback cleanup;
	/** Set while the offer is being made: whether SDL already deleted it. */
	bool* deleted{ nullptr };

	/** Ends the offer. SDL can keep a refused one, which then provides no data. */
	void end() {
		callback = nullptr;
		if ( auto function = std::exchange( cleanup, nullptr ) )
			function();
	}
};

const void* SDLCALL clipboardDataCallback( void* userdata, const char* mimeType, size_t* size ) {
	auto context = static_cast<ClipboardDataContext*>( userdata );
	if ( context->callback )
		return context->callback( mimeType, size );
	*size = 0;
	return nullptr;
}

void SDLCALL clipboardCleanupCallback( void* userdata ) {
	std::unique_ptr<ClipboardDataContext> context( static_cast<ClipboardDataContext*>( userdata ) );
	if ( context->deleted )
		*context->deleted = true;
	context->end();
}

} // namespace

ClipboardSDL::ClipboardSDL( EE::Window::Window* window ) : Clipboard( window ) {}

ClipboardSDL::~ClipboardSDL() {}

void ClipboardSDL::init() {
	if ( sPrimarySelectionSupport == PrimarySelectionSupport::Unknown ) {
		const char* driver =
			nativePrimarySelectionEnabled() ? SDL_GetCurrentVideoDriver() : nullptr;
		sPrimarySelectionSupport =
			driver && ( std::strcmp( driver, "x11" ) == 0 || std::strcmp( driver, "wayland" ) == 0 )
				? PrimarySelectionSupport::Supported
				: PrimarySelectionSupport::Unsupported;
	}
}

void ClipboardSDL::setText( const std::string& text ) {
	SDL_SetClipboardText( text.c_str() );
}

std::string ClipboardSDL::getText() {
	char* text = SDL_GetClipboardText();
	std::string str( text ? text : "" );
	SDL_free( text );
	return str;
}

bool ClipboardSDL::hasPrimarySelection() const {
	return supportsPrimarySelection() ? SDL_HasPrimarySelectionText()
									  : Clipboard::hasPrimarySelection();
}

bool ClipboardSDL::supportsPrimarySelection() const {
	return sPrimarySelectionSupport == PrimarySelectionSupport::Supported;
}

std::string ClipboardSDL::getPrimarySelectionText() {
	if ( supportsPrimarySelection() ) {
		char* text = SDL_GetPrimarySelectionText();
		std::string str( text ? text : "" );
		SDL_free( text );
		return str;
	}
	return Clipboard::getPrimarySelectionText();
}

void ClipboardSDL::setPrimarySelectionText( const std::string& text ) {
	if ( supportsPrimarySelection() )
		SDL_SetPrimarySelectionText( text.c_str() );
	else
		Clipboard::setPrimarySelectionText( text );
}

String ClipboardSDL::getWideText() {
	return String::fromUtf8( getText() );
}

bool ClipboardSDL::setData( DataCallback callback, CleanupCallback cleanup,
							const std::vector<std::string>& mimeTypes ) {
	// SDL only takes the offer, even one it then refuses, with valid arguments and video.
	if ( !callback || mimeTypes.empty() || !SDL_WasInit( SDL_INIT_VIDEO ) ) {
		if ( cleanup )
			cleanup();
		return false;
	}

	std::vector<const char*> mimeTypePointers;
	mimeTypePointers.reserve( mimeTypes.size() );
	for ( const auto& mimeType : mimeTypes )
		mimeTypePointers.emplace_back( mimeType.c_str() );

	bool deleted = false;
	auto* context =
		new ClipboardDataContext{ std::move( callback ), std::move( cleanup ), &deleted };
	const bool accepted =
		SDL_SetClipboardData( clipboardDataCallback, clipboardCleanupCallback, context,
							  mimeTypePointers.data(), mimeTypePointers.size() );
	if ( !deleted ) {
		context->deleted = nullptr;
		if ( !accepted )
			context->end();
	}
	return accepted;
}

bool ClipboardSDL::clearData() {
	return SDL_ClearClipboardData();
}

Clipboard::Data ClipboardSDL::getData( const std::string& mimeType ) {
	size_t size = 0;
	void* data = SDL_GetClipboardData( mimeType.c_str(), &size );
	if ( !data )
		return {};

	const auto bytes = static_cast<const Uint8*>( data );
	Data result( bytes, bytes + size );
	SDL_free( data );
	return result;
}

std::vector<std::string> ClipboardSDL::getMimeTypes() {
	size_t count = 0;
	char** mimeTypes = SDL_GetClipboardMimeTypes( &count );
	if ( !mimeTypes )
		return {};

	std::vector<std::string> result;
	result.reserve( count );
	for ( size_t i = 0; i < count; ++i )
		result.emplace_back( mimeTypes[i] );
	SDL_free( mimeTypes );
	return result;
}

bool ClipboardSDL::hasData( const std::string& mimeType ) const {
	return SDL_HasClipboardData( mimeType.c_str() );
}

}}}} // namespace EE::Window::Backend::SDL3

#endif
