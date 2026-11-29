#ifndef EE_SYSTEM_SHA256_HPP
#define EE_SYSTEM_SHA256_HPP

#include <array>
#include <cstddef>
#include <eepp/config.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/iostream.hpp>
#include <string>
#include <string_view>

namespace EE { namespace System {

/** SHA-256 (FIPS 180-4) message digest. */
class EE_API SHA256 {
  public:
	using Digest = std::array<Uint8, 32>;
	using HexDigest = std::array<char, std::tuple_size_v<Digest> * 2 + 1>;

	struct Result {
		Digest digest{};
		bool valid{ false };

		/** Returns NUL-terminated hexadecimal in a fixed-size buffer, or an empty C string. */
		HexDigest toHexString() const { return valid ? SHA256::hexDigest( digest ) : HexDigest{}; }

		bool operator==( const Result& other ) const = default;
	};

	/** Incremental state. The implementation keeps the crypto backend private. */
	class EE_API Context {
	  public:
		Context();

		~Context();

		Context( const Context& ) = delete;

		Context& operator=( const Context& ) = delete;

	  private:
		friend class SHA256;
		struct State;
		State& state();

		// Sized and aligned for the supported SHA-256 backends. The implementation checks both.
		alignas( Uint32 ) std::byte mStorage[116];
	};

	/** Hashes the entire stream from its start. */
	static Result fromStream( IOStream& stream );

	static Result fromFile( const std::string& path );

	static Result fromMemory( const Uint8* data, Uint64 size );

	static Result fromString( const std::string& str );

	static Result fromString( std::string_view str );

	static Result fromString( const char* str );

	/** Hashes the UTF-8 encoding of the string. */
	static Result fromString( const String& str );

	static void init( Context& ctx );

	static void update( Context& ctx, const void* data, size_t size );

	/** Finishes the digest. A subsequent hash requires init(). */
	static bool final( Digest& digest, Context& ctx );

	static Result result( Context& ctx );

	static HexDigest hexDigest( const Digest& digest );
};

}} // namespace EE::System

#endif
