#include <algorithm>
#include <eepp/system/encryptionkey.hpp>
#include <eepp/system/sys.hpp>
#include <memory>
#include <new>

// The namespace keeps it apart from the copy that libssh2 uses, which can be in the same program.
#define MONOCYPHER_CPP_NAMESPACE EE::System::Monocypher
#include <monocypher/monocypher.h>

namespace EE { namespace System {

namespace {

constexpr Uint32 Version = 1;
constexpr size_t BlocksOffset = 4;
constexpr size_t PassesOffset = BlocksOffset + 4;
constexpr size_t SaltOffset = PassesOffset + 4;
constexpr size_t SaltSize = EncryptionKey::ParametersSize - SaltOffset;
constexpr size_t NonceSize = 24;

/** The second recommendation of RFC 9106: 64 MiB and three passes. A block has 1 KiB. */
constexpr Uint32 Blocks = 64 * 1024;
constexpr Uint32 Passes = 3;
constexpr Uint32 MinBlocks = 8;
constexpr Uint32 MaxBlocks = 1024 * 1024;
constexpr Uint32 MaxPasses = 64;

const Uint8* bytes( std::string_view text ) {
	return reinterpret_cast<const Uint8*>( text.data() );
}

Uint8* bytes( std::string& text ) {
	return reinterpret_cast<Uint8*>( text.data() );
}

void write32( char* to, Uint32 value ) {
	for ( int i = 0; i < 4; ++i )
		to[i] = static_cast<char>( value >> ( 8 * i ) );
}

Uint32 read32( const char* from ) {
	Uint32 value = 0;
	for ( int i = 0; i < 4; ++i )
		value |= static_cast<Uint32>( static_cast<Uint8>( from[i] ) ) << ( 8 * i );
	return value;
}

} // namespace

std::optional<EncryptionKey> EncryptionKey::generate() {
	EncryptionKey key;
	if ( !Sys::getRandomBytes( key.mKey.data(), key.mKey.size() ) )
		return {};
	return key;
}

std::optional<EncryptionKey> EncryptionKey::fromPassword( std::string_view password ) {
	std::array<char, ParametersSize> parameters;
	write32( parameters.data(), Version );
	write32( parameters.data() + BlocksOffset, Blocks );
	write32( parameters.data() + PassesOffset, Passes );
	if ( !Sys::getRandomBytes( parameters.data() + SaltOffset, SaltSize ) )
		return {};
	return fromPassword( password, { parameters.data(), parameters.size() } );
}

std::optional<EncryptionKey> EncryptionKey::fromPassword( std::string_view password,
														  std::string_view parameters ) {
	if ( parameters.size() != ParametersSize )
		return {};
	EncryptionKey key;
	std::ranges::copy( parameters, key.mParameters.data() );
	if ( !key.derive( password ) )
		return {};
	return key;
}

bool EncryptionKey::derive( std::string_view password ) {
	const auto blocks = read32( mParameters.data() + BlocksOffset );
	const auto passes = read32( mParameters.data() + PassesOffset );
	if ( read32( mParameters.data() ) != Version || blocks < MinBlocks || blocks > MaxBlocks ||
		 passes < 1 || passes > MaxPasses )
		return false;
	const std::unique_ptr<Uint64[]> memory( new ( std::nothrow ) Uint64[size_t( blocks ) * 128] );
	if ( !memory )
		return false;
	mFromPassword = true;
	Monocypher::crypto_argon2( mKey.data(), static_cast<Uint32>( mKey.size() ), memory.get(),
							   { CRYPTO_ARGON2_ID, blocks, passes, 1 },
							   { bytes( password ), bytes( parameters() ) + SaltOffset,
								 static_cast<Uint32>( password.size() ),
								 static_cast<Uint32>( SaltSize ) },
							   Monocypher::crypto_argon2_no_extras );
	return true;
}

EncryptionKey::~EncryptionKey() {
	wipe();
}

EncryptionKey::EncryptionKey( EncryptionKey&& other ) noexcept :
	mParameters( other.mParameters ), mKey( other.mKey ), mFromPassword( other.mFromPassword ) {
	other.wipe();
}

EncryptionKey& EncryptionKey::operator=( EncryptionKey&& other ) noexcept {
	if ( this != &other ) {
		mParameters = other.mParameters;
		mKey = other.mKey;
		mFromPassword = other.mFromPassword;
		other.wipe();
	}
	return *this;
}

void EncryptionKey::wipe() {
	Monocypher::crypto_wipe( mKey.data(), mKey.size() );
}

std::string_view EncryptionKey::parameters() const {
	return mFromPassword ? std::string_view( mParameters.data(), mParameters.size() )
						 : std::string_view();
}

std::optional<std::string> EncryptionKey::encrypt( std::string_view data,
												   std::string_view context ) const {
	std::string result( Overhead + data.size(), '\0' );
	auto* nonce = bytes( result );
	if ( !Sys::getRandomBytes( nonce, NonceSize ) )
		return {};
	Monocypher::crypto_aead_lock( nonce + Overhead, nonce + NonceSize, mKey.data(), nonce,
								  bytes( context ), context.size(), bytes( data ), data.size() );
	return result;
}

std::optional<std::string> EncryptionKey::decrypt( std::string_view data,
												   std::string_view context ) const {
	if ( data.size() < Overhead )
		return {};
	const auto* nonce = bytes( data );
	std::string result( data.size() - Overhead, '\0' );
	if ( Monocypher::crypto_aead_unlock( bytes( result ), nonce + NonceSize, mKey.data(), nonce,
										 bytes( context ), context.size(), nonce + Overhead,
										 result.size() ) != 0 )
		return {};
	return result;
}

EncryptionKey::Hash EncryptionKey::hash( std::string_view data ) const {
	Hash hash;
	Monocypher::crypto_blake2b_keyed( hash.data(), hash.size(), mKey.data() + mKey.size() / 2,
									  mKey.size() / 2, bytes( data ), data.size() );
	return hash;
}

}} // namespace EE::System

// Last, as it defines macros with short names.
#include <monocypher/monocypher.c>
