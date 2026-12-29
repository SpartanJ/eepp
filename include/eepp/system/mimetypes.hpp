#ifndef EE_SYSTEM_MIMETYPES_HPP
#define EE_SYSTEM_MIMETYPES_HPP

#include <eepp/config.hpp>
#include <string>
#include <vector>

namespace EE::System {

/** MIME types of file names, as Applications takes them to find the handlers of a file.
 *
 * Uses the freedesktop.org shared-mime-info database where it exists (globs2 and subclasses) and a
 * small built-in table elsewhere. Detection is by name only: file contents are never read, so it
 * works the same for local and remote files. The first call loads the database from disk, once per
 * process. Thread-safe.
 */
class EE_API MimeTypes {
  public:
	/** The type of names that match nothing. */
	static const std::string Unknown;

	/** MIME type of a file name (not a path), Unknown when nothing matches. The tables are
	 * immutable once loaded, so the reference stays valid. */
	static const std::string& forName( const std::string& name );

	/** Longest recognized suffix without the dot, preserving case (for example "tar.gz").
	 * Unknown suffixes and extensionless dotfiles return empty. */
	static std::string suffixForName( const std::string& name );

	/** The type and its parents (text/markdown -> text/plain), most specific first. */
	static std::vector<std::string> withParents( const std::string& mime );

  private:
	MimeTypes() = delete;

	struct Database;

	static const Database& database();
};

} // namespace EE::System

#endif
