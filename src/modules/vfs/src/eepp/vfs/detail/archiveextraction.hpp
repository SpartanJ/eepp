#ifndef EE_VFS_DETAIL_ARCHIVEEXTRACTION_HPP
#define EE_VFS_DETAIL_ARCHIVEEXTRACTION_HPP

#include <eepp/vfs/fileinfo.hpp>
#include <memory>
#include <string>
#include <vector>

namespace EE { namespace VFS { namespace detail {

class ArchiveExtractionReader;

/** The members below an archive directory, planned from its index for extraction in archive
 * order. Paths are relative to that directory and '/'-separated; the index validated each name
 * and applied its collision rules (the first duplicate wins, directories win over files). */
struct ArchiveExtraction {
	struct Member {
		std::string path;
		/** As a directory listing reports it: links carry their target's type and size. */
		VFSFileInfo info;
		/** A regular payload read by the forward decoder. Links and other entries are opened by
		 * path. */
		bool streamed{ false };
	};

	/** Explicit and implicit directories, every parent before its children. */
	std::vector<Member> directories;
	/** Every other member, in archive order. */
	std::vector<Member> files;
	/** The forward decoder, alive with the indexed revision of the archive. */
	std::shared_ptr<ArchiveExtractionReader> reader;
};

}}} // namespace EE::VFS::detail

#endif
