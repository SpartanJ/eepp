#ifndef EE_SYSTEM_APPPROFILE_HPP
#define EE_SYSTEM_APPPROFILE_HPP

#include <eepp/config.hpp>
#include <string>
#include <string_view>

namespace EE::System {

class EE_API AppProfile {
  public:
	/** Select a custom configuration path. A nonempty profile takes priority, followed by the
	 * named environment variable. Portable mode falls back to portableDirectory beside the
	 * executable when portable is true or portable_mode.txt is present there. Returns an empty
	 * string when the application should use its platform default. */
	static std::string customPath( std::string_view portableDirectory,
								   const std::string& environment, const std::string& profile,
								   bool portable );

	/** Create the directory and any missing parents. On success, replace path with the resolved
	 * path and append a directory separator. Returns false on failure. */
	static bool ensureDirectory( std::string& path );
};

} // namespace EE::System

#endif
