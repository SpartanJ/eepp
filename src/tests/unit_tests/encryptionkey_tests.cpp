#include "utest.hpp"

#include <eepp/system/encryptionkey.hpp>
#include <eepp/system/sha256.hpp>
#include <utility>

using namespace EE;
using namespace EE::System;

namespace {

std::string fromHex( std::string_view hex ) {
	const auto digit = []( char c ) { return c <= '9' ? c - '0' : c - 'a' + 10; };
	std::string bytes;
	for ( size_t i = 0; i + 1 < hex.size(); i += 2 )
		bytes += static_cast<char>( digit( hex[i] ) * 16 + digit( hex[i + 1] ) );
	return bytes;
}

} // namespace

UTEST( EncryptionKey, decryptsOnlyItsData ) {
	const auto key = EncryptionKey::generate();
	const auto other = EncryptionKey::generate();
	ASSERT_TRUE( key && other );
	EXPECT_TRUE( key->parameters().empty() );
	const std::string text( "synthetic\0text", 14 );
	const auto encrypted = key->encrypt( text, "context" );
	ASSERT_TRUE( encrypted.has_value() );
	EXPECT_EQ( encrypted->size(), text.size() + EncryptionKey::Overhead );
	EXPECT_TRUE( encrypted->find( "synthetic" ) == std::string::npos );
	EXPECT_FALSE( key->encrypt( text, "context" ) == encrypted );
	EXPECT_TRUE( key->decrypt( *encrypted, "context" ) == text );
	EXPECT_FALSE( key->decrypt( *encrypted, "other" ).has_value() );
	EXPECT_FALSE( key->decrypt( *encrypted ).has_value() );
	EXPECT_FALSE( other->decrypt( *encrypted, "context" ).has_value() );
	EXPECT_TRUE( key->hash( text ) == key->hash( text ) );
	EXPECT_FALSE( key->hash( text ) == other->hash( text ) );
	EXPECT_TRUE( key->decrypt( *key->encrypt( "" ) ) == std::string() );
	// Its nonce, its code, its first and its last byte.
	for ( const auto position :
		  { size_t( 0 ), size_t( 24 ), EncryptionKey::Overhead, encrypted->size() - 1 } ) {
		auto modified = *encrypted;
		modified[position] ^= 1;
		EXPECT_FALSE( key->decrypt( modified, "context" ).has_value() );
	}
	for ( const size_t size : { size_t( 0 ), EncryptionKey::Overhead - 1, encrypted->size() - 1 } )
		EXPECT_FALSE( key->decrypt( encrypted->substr( 0, size ), "context" ).has_value() );
}

UTEST( EncryptionKey, movesTheKey ) {
	auto first = EncryptionKey::generate();
	auto second = EncryptionKey::generate();
	ASSERT_TRUE( first && second );
	const auto encrypted = first->encrypt( "synthetic" );
	ASSERT_TRUE( encrypted.has_value() );
	EncryptionKey moved( std::move( *first ) );
	EXPECT_TRUE( moved.decrypt( *encrypted ) == "synthetic" );
	EXPECT_FALSE( first->decrypt( *encrypted ).has_value() );
	*second = std::move( moved );
	EXPECT_TRUE( second->decrypt( *encrypted ) == "synthetic" );
	std::swap( first, second );
	EXPECT_TRUE( first->decrypt( *encrypted ) == "synthetic" );
}

UTEST( EncryptionKey, comesFromAPassword ) {
	const auto key = EncryptionKey::fromPassword( "contraseña" );
	const auto sameWords = EncryptionKey::fromPassword( "contraseña" );
	ASSERT_TRUE( key && sameWords );
	const std::string parameters( key->parameters() );
	EXPECT_EQ( parameters.size(), EncryptionKey::ParametersSize );
	EXPECT_FALSE( parameters == sameWords->parameters() );
	const auto encrypted = key->encrypt( "synthetic" );
	ASSERT_TRUE( encrypted.has_value() );
	const auto again = EncryptionKey::fromPassword( "contraseña", parameters );
	const auto wrong = EncryptionKey::fromPassword( "contrasena", parameters );
	ASSERT_TRUE( again && wrong );
	EXPECT_TRUE( again->decrypt( *encrypted ) == "synthetic" );
	EXPECT_TRUE( again->parameters() == parameters );
	EXPECT_FALSE( wrong->decrypt( *encrypted ).has_value() );
	EXPECT_FALSE( sameWords->decrypt( *encrypted ).has_value() );
}

UTEST( EncryptionKey, rejectsInvalidParameters ) {
	const auto parameters = fromHex( "010000004000000002000000000102030405060708090a0b0c0d0e0f" );
	ASSERT_TRUE( EncryptionKey::fromPassword( "", parameters ).has_value() );
	EXPECT_FALSE( EncryptionKey::fromPassword( "", "" ).has_value() );
	EXPECT_FALSE( EncryptionKey::fromPassword( "", parameters.substr( 1 ) ).has_value() );
	EXPECT_FALSE( EncryptionKey::fromPassword( "", parameters + ' ' ).has_value() );
	// Another version, and no memory or passes, or too much of them.
	for ( const auto& [offset, value] : std::initializer_list<std::pair<size_t, char>>{
			  { 0, 2 }, { 4, 0 }, { 7, 1 }, { 8, 0 }, { 11, 1 } } ) {
		auto invalid = parameters;
		invalid[offset] = value;
		EXPECT_FALSE( EncryptionKey::fromPassword( "", invalid ).has_value() );
	}
}

// Computed with other implementations: stored data has to be readable by later versions.
UTEST( EncryptionKey, keepsItsFormat ) {
	const auto key = EncryptionKey::fromPassword(
		"synthetic password",
		fromHex( "010000004000000002000000000102030405060708090a0b0c0d0e0f" ) );
	ASSERT_TRUE( key.has_value() );
	EXPECT_TRUE(
		key->decrypt( fromHex( "6465666768696a6b6c6d6e6f707172737475767778797a7b86ffee66e952a596"
							   "acdfa4f5b7a937cd6d87bdc6292e1ccdf7b8ef294f3c" ),
					  "context" ) == "synthetic text" );
	const auto hash = SHA256::hexDigest( key->hash( "synthetic text" ) );
	EXPECT_STREQ( hash.data(), "cf55dc077436da1d7d524c0a01fbc2ea549d2586157c786d6a0c472f02c5ac05" );
}
