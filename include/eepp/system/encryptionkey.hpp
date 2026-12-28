#ifndef EE_SYSTEM_ENCRYPTIONKEY_HPP
#define EE_SYSTEM_ENCRYPTIONKEY_HPP

#include <array>
#include <cstddef>
#include <eepp/config.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace EE { namespace System {

/** A secret key that encrypts and authenticates data, with XChaCha20-Poly1305. It is random, or
 * comes from a password with Argon2id. The key is erased from memory when it is destroyed. */
class EE_API EncryptionKey {
  public:
	/** Size of the parameters of a key that comes from a password. */
	static constexpr size_t ParametersSize{ 4 + 4 + 4 + 16 };

	/** What encrypt() adds to the size of the data. */
	static constexpr size_t Overhead{ 24 + 16 };

	using Hash = std::array<Uint8, 32>;

	/** A new random key. Returns nothing if the system has no random data. */
	static std::optional<EncryptionKey> generate();

	/** Derives a new key from a password, with a random salt. This takes 64 MiB of memory and is
	 * slow on purpose: do not call it from the main thread. Returns nothing if the system has no
	 * random data or memory. */
	static std::optional<EncryptionKey> fromPassword( std::string_view password );

	/** Derives the key that has these parameters. A wrong password returns another key, which
	 * decrypts nothing. Returns nothing if the parameters are not valid, or ask for more than 1 GiB
	 * of memory. */
	static std::optional<EncryptionKey> fromPassword( std::string_view password,
													  std::string_view parameters );

	~EncryptionKey();

	EncryptionKey( EncryptionKey&& other ) noexcept;

	EncryptionKey& operator=( EncryptionKey&& other ) noexcept;

	EncryptionKey( const EncryptionKey& ) = delete;

	EncryptionKey& operator=( const EncryptionKey& ) = delete;

	/** What is needed, with the password, to derive the key again: its version, cost and salt. It
	 * is not secret, and is stored with the data. Empty for a random key. */
	std::string_view parameters() const;

	/** Encrypts the data, different each time. The context is not encrypted or included, but
	 * decrypt() needs the same one: with the name of a file, for example, nobody can exchange two
	 * encrypted files. Returns nothing if the system has no random data. */
	std::optional<std::string> encrypt( std::string_view data,
										std::string_view context = {} ) const;

	/** Returns nothing if the key or the context are others, or if the data was modified. */
	std::optional<std::string> decrypt( std::string_view data,
										std::string_view context = {} ) const;

	/** A hash of the data that is always the same, and that nobody can compute without the key. */
	Hash hash( std::string_view data ) const;

  private:
	std::array<char, ParametersSize> mParameters{};
	/** The first half encrypts, and the second one is for the hashes. */
	std::array<Uint8, 64> mKey{};
	bool mFromPassword{ false };

	EncryptionKey() = default;

	bool derive( std::string_view password );

	void wipe();
};

}} // namespace EE::System

#endif
