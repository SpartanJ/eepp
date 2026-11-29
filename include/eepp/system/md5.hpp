#ifndef EE_SYSTEM_MD5_HPP
#define EE_SYSTEM_MD5_HPP

#include <array>
#include <eepp/config.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/iostream.hpp>

namespace EE { namespace System {

class EE_API MD5 {
  public:
	using Digest = std::array<Uint8, 16>;

	struct Result {
		Digest digest{};
		bool valid{ false };

		/** Returns an empty string if hashing failed. */
		std::string toHexString() const { return valid ? MD5::hexDigest( digest ) : ""; }

		bool operator==( const Result& other ) const {
			return valid == other.valid && digest == other.digest;
		}

		bool operator!=( const Result& other ) const { return !( *this == other ); }
	};

	struct Context {
		Uint32 lo, hi;
		Uint32 a, b, c, d;
		unsigned char buffer[64];
		Uint32 block[16];
	};

	/** @return Calculates the md5 hash from a stream */
	static Result fromStream( IOStream& stream );

	/** Calculates the md5 hash from a file */
	static Result fromFile( const std::string& path );

	/** Calculates the md5 hash from memory */
	static Result fromMemory( const Uint8* data, Uint64 size );

	/** Calculates the md5 hash from a string */
	static Result fromString( const std::string& str );

	/** Calculates the md5 hash from the bytes of a string view */
	static Result fromString( std::string_view str );

	/** Calculates the md5 hash from a string */
	static Result fromString( const String& str );

	static void init( Context& ctx );

	static void update( Context& ctx, const void* data, unsigned long size );

	static void final( Digest& result, Context& ctx );

	static Result result( Context& ctx );

	static std::string hexDigest( const Digest& digest );

  private:
	static const void* body( Context& ctx, const void* data, unsigned long size );
};

}} // namespace EE::System

#endif
