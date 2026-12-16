#ifndef EE_VFS_TRANSFERENGINE_HPP
#define EE_VFS_TRANSFERENGINE_HPP

#include <eepp/system/threadpool.hpp>
#include <eepp/vfs/detail/archiveextraction.hpp>
#include <eepp/vfs/fileinfo.hpp>
#include <eepp/vfs/options.hpp>
#include <eepp/vfs/transfer.hpp>
#include <memory>
#include <optional>
#include <vector>

namespace EE { namespace VFS {

class VirtualFileSystem;
class VFSProvider;
class ArchiveProvider;
class MTPProvider;

namespace detail {
class TransferState;
struct MTPUploadTarget;
struct MTPStagedDirectory;
} // namespace detail

/** Recursive copy or move of a batch of entries, across providers when necessary. A move within
 * one provider filesystem namespace is a rename when the provider can do it.
 *
 * Every entry is prepared (renamed, or scanned for the totals) before the first one is copied,
 * unless the entries overlap: those run one by one, each seeing what the previous ones did. */
class TransferEngine {
  public:
	/** Runs a copy (or a move) on pool and returns its handle. Without a pool (the VFS is shutting
	 * down) the transfer completes with an error. */
	static Transfer start( VirtualFileSystem& vfs, std::shared_ptr<System::ThreadPool> pool,
						   std::vector<TransferEntry> entries, const CopyOptions& options,
						   bool move, TransferConflictResolver onConflict = {} );

	TransferEngine( VirtualFileSystem& vfs, std::shared_ptr<detail::TransferState> state,
					std::vector<TransferEntry> entries, CopyOptions options, bool move,
					TransferConflictResolver onConflict );

	/** Blocks until the transfer finished. */
	VFSResult<TransferResult> run();

  private:
	struct Node {
		VFSFileInfo info;
		std::vector<Node> children;
		bool mtpNameConflict{};
	};

	/** The state of one entry of the batch, from its preparation until it was copied. */
	struct Root {
		URI source;
		URI destination;
		std::shared_ptr<VFSProvider> srcProvider;
		std::shared_ptr<VFSProvider> dstProvider;
		/** MTP attachments, kept alive across USB requests. */
		std::shared_ptr<void> sourceDevice;
		std::shared_ptr<void> destinationDevice;
		ArchiveProvider* archive{ nullptr };
		Node node;
		/** Set when an archive directory is extracted in archive order. */
		std::optional<detail::ArchiveExtraction> extraction;
		/** Source and destination canonical paths belong to the same provider namespace. */
		bool sameFileSystem{ false };
		/** A move collision was accepted before trying the native rename. */
		bool conflictResolved{ false };
	};

	static constexpr int MaxDepth = 256;

	/** @return True when processing an entry can change what another one reads, comparing their
	 * canonical paths on each server, or when two servers cannot be told apart. Links found inside
	 * folders are not considered. */
	bool entriesOverlap();

	/** Resolves the nearest existing ancestor of uri and appends the missing names to it. */
	VFSResult<URI> canonicalPath( VFSProvider& provider, URI uri );

	void publishTotals();

	/** Renames mRoot, or inspects and scans it.
	 * @return True when it still has to be copied. */
	VFSResult<bool> prepareRoot();

	VFSResult<void> copyRoot();

	VFSResult<void> checkCancelled( const URI& uri ) const;

	/** A move must never remove a source whose scanned revision is no longer current. */
	VFSResult<void> checkSource( const VFSFileInfo& info, const URI& uri );

	/** Includes aliases through existing destination ancestors, when canonicalization is supported.
	 */
	VFSResult<void> checkDirectoryDestination( const URI& sourceURI, const URI& destinationURI );

	/** A copy takes the content of a linked file: replaces the metadata of the link, such as its
	 * size, with its target's. */
	VFSResult<void> followFileLink( VFSFileInfo& info, const URI& uri );

	VFSResult<void> scan( Node& node, const URI& uri, const URI& destination, int depth );

	/** @return True if the entry (and everything below it) was fully copied. */
	VFSResult<bool> copyNode( const Node& node, const URI& source, URI destination, int depth );

	/** Copies an entry that is not a directory: a regular file's content. Links that cannot be
	 * reproduced, and special files, are skipped.
	 * @param extraction When set, the first attempt reads the payload from its forward decoder.
	 * @return True if the entry was copied. */
	VFSResult<bool> copyEntry( const VFSFileInfo& info, const URI& source, URI destination,
							   int depth, const detail::ArchiveExtraction* extraction = nullptr,
							   detail::MTPUploadTarget* stagedUpload = nullptr );

	VFSResult<bool> copyDirectory( const Node& node, const URI& source, URI destination,
								   int depth );
	VFSResult<bool> copyStagedDirectory( MTPProvider&, const Node&, const URI& source,
										 const URI& destination, int depth,
										 const detail::MTPStagedDirectory& );

	/** Resolves a conflict at destination and creates the directory when it is missing.
	 * @return Where the directory's content goes (renamed, perhaps), or nullopt when skipped. */
	VFSResult<std::optional<URI>> prepareDirectory( const VFSFileInfo& info, const URI& source,
													URI destination, int depth );

	/** Plans and validates the extraction of the archive directory in mRoot. */
	VFSResult<void> planExtraction();

	/** Copies an archive directory in archive order: one forward decoder reads every regular
	 * payload, and each destination directory is resolved once, before its first member. */
	VFSResult<void> extractArchive();

	/** Adds a scanned entry to the totals. */
	void countFile( const VFSFileInfo& info );

	void advanceFiles( const VFSFileInfo& info, bool addBytes = true );

	/** Advances the progress past everything below a directory that is not copied. */
	void advanceSkippedDirectory( const Node& node );

	/** Records the content copied for an entry, correcting the total if its size differs. */
	void addTransferredBytes( const VFSFileInfo& info, Uint64 bytes );

	/** @return True when both URIs name the same file through symlinks or "..". Hard links are
	 * not detected; FileWriter::replace() keeps their data safe. */
	VFSResult<bool> isSameFile( const URI& source, const URI& destination );

	VFSResult<ConflictResolution> resolveConflict( const VFSFileInfo& sourceInfo,
												   const VFSFileInfo& destinationInfo,
												   const URI& source, const URI& destination );

	VFSResult<URI> renamedDestination( const URI& destination, const std::string& name,
									   bool directory );
	VFSResult<std::optional<VFSFileInfo>> inspectDestination( const URI&, const StatOptions&,
															  detail::MTPUploadTarget* = nullptr );

	VFSResult<void> copyFile( const VFSFileInfo& info, const URI& source, const URI& destination,
							  bool overwrite, const detail::ArchiveExtraction* extraction,
							  detail::MTPUploadTarget* uploadTarget );

	VirtualFileSystem& mVfs;
	std::shared_ptr<detail::TransferState> mState;
	std::vector<TransferEntry> mEntries;
	CopyOptions mOptions;
	TransferConflictResolver mOnConflict;
	CancellationToken mToken;
	Root mRoot;
	TransferResult mResult;
	Uint64 mFilesTotal{ 0 };
	Uint64 mBytesTotal{ 0 };
	size_t mRootsRenamed{ 0 };
	bool mMove;
};

}} // namespace EE::VFS

#endif
