#include <eepp/system/sha256.hpp>

#include <algorithm>
#include <eepp/core/utf.hpp>
#include <eepp/system/iostreamfile.hpp>
#include <limits>
#include <new>

#if defined( EE_OPENSSL )
// The low-level SHA API keeps the context inline. EVP uses an allocated context.
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/sha.h>
#elif defined( EE_MBEDTLS )
#include <mbedtls/sha256.h>
#endif

namespace EE { namespace System {

struct SHA256::Context::State {
#if defined( EE_OPENSSL )
	SHA256_CTX backend;
#elif defined( EE_MBEDTLS )
	mbedtls_sha256_context backend;

	State() { mbedtls_sha256_init( &backend ); }

	~State() { mbedtls_sha256_free( &backend ); }
#endif
	bool active{ false };
};

SHA256::Context::Context() {
	static_assert( sizeof( State ) <= sizeof( mStorage ) );
	static_assert( alignof( State ) <= alignof( Context ) );
	::new ( mStorage ) State;
}

SHA256::Context::~Context() {
	state().~State();
}

SHA256::Context::State& SHA256::Context::state() {
	return *std::launder( reinterpret_cast<State*>( mStorage ) );
}

SHA256::Result SHA256::fromStream( IOStream& stream ) {
	if ( !stream.isOpen() )
		return {};
	const auto size = stream.getSize();
	if ( size < 0 || stream.seek( 0 ) != 0 )
		return {};
	Context ctx;
	init( ctx );
	char buffer[4096];
	for ( auto remaining = size; remaining > 0; ) {
		const auto chunk = std::min( remaining, static_cast<ios_size>( sizeof( buffer ) ) );
		const auto read = stream.read( buffer, chunk );
		if ( read <= 0 || read > chunk )
			return {};
		update( ctx, buffer, static_cast<size_t>( read ) );
		remaining -= read;
	}
	return result( ctx );
}

SHA256::Result SHA256::fromFile( const std::string& path ) {
	if ( path.empty() || path.find( '\0' ) != std::string::npos )
		return {};
	IOStreamFile file( path );
	return fromStream( file );
}

SHA256::Result SHA256::fromMemory( const Uint8* data, Uint64 size ) {
	if ( size > std::numeric_limits<size_t>::max() )
		return {};
	Context ctx;
	init( ctx );
	update( ctx, data, static_cast<size_t>( size ) );
	return result( ctx );
}

SHA256::Result SHA256::fromString( const std::string& str ) {
	return fromString( std::string_view( str ) );
}

SHA256::Result SHA256::fromString( std::string_view str ) {
	return fromMemory( reinterpret_cast<const Uint8*>( str.data() ), str.size() );
}

SHA256::Result SHA256::fromString( const char* str ) {
	return str ? fromString( std::string_view( str ) ) : Result{};
}

SHA256::Result SHA256::fromString( const String& str ) {
	Context ctx;
	init( ctx );
	char buffer[256];
	auto* next = buffer;
	for ( auto codepoint : str ) {
		if ( next > buffer + sizeof( buffer ) - 4 ) {
			update( ctx, buffer, next - buffer );
			next = buffer;
		}
		next = Utf<8>::encode( codepoint, next );
	}
	update( ctx, buffer, next - buffer );
	return result( ctx );
}

void SHA256::init( Context& ctx ) {
	auto& state = ctx.state();
#if defined( EE_OPENSSL )
	state.active = SHA256_Init( &state.backend ) == 1;
#elif defined( EE_MBEDTLS )
	state.active = mbedtls_sha256_starts( &state.backend, 0 ) == 0;
#else
	state.active = false;
#endif
}

void SHA256::update( Context& ctx, const void* data, size_t size ) {
	auto& state = ctx.state();
	if ( !state.active || !size )
		return;
#if defined( EE_OPENSSL )
	state.active = data && SHA256_Update( &state.backend, data, size ) == 1;
#elif defined( EE_MBEDTLS )
	state.active = data && mbedtls_sha256_update( &state.backend, static_cast<const Uint8*>( data ),
												  size ) == 0;
#else
	(void)data;
	state.active = false;
#endif
}

bool SHA256::final( Digest& digest, Context& ctx ) {
	bool valid = false;
	auto& state = ctx.state();
	if ( state.active ) {
		state.active = false;
#if defined( EE_OPENSSL )
		valid = SHA256_Final( digest.data(), &state.backend ) == 1;
#elif defined( EE_MBEDTLS )
		valid = mbedtls_sha256_finish( &state.backend, digest.data() ) == 0;
#endif
	}
	if ( !valid )
		digest.fill( 0 );
	return valid;
}

SHA256::Result SHA256::result( Context& ctx ) {
	Result result;
	result.valid = final( result.digest, ctx );
	return result;
}

SHA256::HexDigest SHA256::hexDigest( const Digest& digest ) {
	constexpr char hex[] = "0123456789abcdef";
	HexDigest result{};
	for ( size_t i = 0; i < digest.size(); ++i ) {
		result[2 * i] = hex[digest[i] >> 4];
		result[2 * i + 1] = hex[digest[i] & 15];
	}
	return result;
}

}} // namespace EE::System
