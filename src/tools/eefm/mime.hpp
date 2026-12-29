#ifndef EEFM_MIME_HPP
#define EEFM_MIME_HPP

#include <eepp/core/containers.hpp>
#include <eepp/system/translator.hpp>
#include <eepp/vfs/fileinfo.hpp>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace eefm {

using namespace EE;
using namespace EE::System;
using namespace EE::VFS;

/** @brief Descriptions and icons of the MIME types that MimeTypes finds.
 *
 * Uses the freedesktop.org shared-mime-info database where it exists (icons and the per-type XML
 * comments) and a small built-in table elsewhere. Thread-safe.
 */
class MimeDatabase {
  public:
	static MimeDatabase& instance();

	/** MIME type of an entry ("inode/directory" for directories). The tables are immutable once
	 * loaded, so the reference stays valid. */
	const std::string& typeOf( const VFSFileInfo& info );

	/** Human readable description ("Markdown document"). Optional translations use the MIME
	 * type as their key. Consult the translator only on its owning thread. */
	std::string description( const std::string& mime, const std::string& name = {},
							 const Translator* translator = nullptr );

	/** Description of an entry, cached by type: cheap enough for sorting. */
	std::string describe( const VFSFileInfo& info, const Translator* translator = nullptr );

	/** Name of eefm's glyph icon for an entry (the fallback icon set). */
	std::string iconName( const VFSFileInfo& info );

	/** Freedesktop icon names for a type, most specific first: the shared-mime-info icon, the
	 * type's own name ("text-x-python"), its parents', its generic icon and the media's generic
	 * icon ("text-x-generic"). Folders are "folder". */
	std::vector<std::string> iconNames( const std::string& mime );

	/** iconNames() of an entry, cached by type (never evicted: the types are a closed set). */
	const std::vector<std::string>& iconNames( const VFSFileInfo& info );

  private:
	MimeDatabase();

	void load();

	std::mutex mMutex;
	bool mLoaded{ false };
	std::vector<std::string> mDataDirs;
	/** Type -> description; empty when the type has none (not looked up again). */
	UnorderedMap<std::string, std::string> mDescriptions;
	/** shared-mime-info icons and generic-icons: type -> icon name. */
	UnorderedMap<std::string, std::string> mIcons;
	UnorderedMap<std::string, std::string> mGenericIcons;
	/** iconNames() by type. Not an UnorderedMap: iconNames() returns references to the values,
	 * which must stay valid while the map grows. */
	std::unordered_map<std::string, std::vector<std::string>> mIconNamesByType;
};

} // namespace eefm

#endif
