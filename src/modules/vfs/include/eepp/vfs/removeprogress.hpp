#ifndef EE_VFS_REMOVEPROGRESS_HPP
#define EE_VFS_REMOVEPROGRESS_HPP

#include <atomic>
#include <eepp/vfs/config.hpp>
#include <optional>

namespace EE { namespace VFS {

/** A live count of successful removals, including directories and links. The same counter
 * can be shared by a batch. It may keep advancing after a timed-out network mount call. */
struct EE_VFS_API RemoveProgress {
	std::atomic<Uint64> itemsRemoved{ 0 };

	/** The pre-scan estimate for this batch, when available. */
	std::optional<Uint64> itemsTotal() const noexcept {
		const auto total = mItemsTotal.load( std::memory_order_relaxed );
		return total ? std::optional<Uint64>( total ) : std::nullopt;
	}

  private:
	friend class VirtualFileSystem;

	std::atomic<Uint64> mItemsTotal{ 0 };
};

}} // namespace EE::VFS

#endif
