#ifndef EE_VFS_MTPPROVIDER_HPP
#define EE_VFS_MTPPROVIDER_HPP

#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include <eepp/vfs/provider.hpp>
#include <functional>
#include <optional>
#include <span>
#include <string_view>

namespace EE { namespace System {
class ThreadPool;
}} // namespace EE::System

namespace EE { namespace VFS {

class TransferEngine;

namespace detail {
struct MTPStagedDirectory {
	std::shared_ptr<const Uint64> sessionId;
	std::string name;
	Uint32 storageId{};
	Uint32 parentId{};
	Uint32 id{};
};

struct MTPStagedChild {
	std::string_view name;
	Uint64 size{};
	Uint32 id{};
	bool directory{};
};

struct MTPUploadTarget {
	std::optional<VFSFileInfo> existing;
	std::string temporaryName;
	std::shared_ptr<const Uint64> sessionId;
	Uint32 storageId{};
	Uint32 parentId{};
	const MTPStagedDirectory* stagedParent{};
	Uint64 stagedSize{};
	Uint32 stagedId{};
};
} // namespace detail

/** Linux USB Media Transfer Protocol. Both native libraries are loaded on demand. */
class EE_VFS_API MTPProvider final : public VFSProvider {
  public:
	struct Device {
		URI uri;
		std::string name;
	};

	explicit MTPProvider( std::shared_ptr<System::ThreadPool> localIO );
	~MTPProvider() override;

	/** Consume discovery changes on a worker. A forced snapshot also enumerates devices
	 * already connected at startup. Idle USB sessions are released on the USB worker. */
	std::optional<std::vector<Device>> devices( bool force );

	std::string_view scheme() const override { return "mtp"; }
	ProviderCapabilities capabilities( const URI& uri ) const override;
	VFSTask<VFSFileInfo> stat( const URI&, const StatOptions&, CancellationToken ) override;
	VFSTask<DirectoryHandle> openDirectory( const URI&, const DirectoryOpenOptions&,
											CancellationToken ) override;
	VFSTask<FileHandle> open( const URI&, const OpenOptions&, CancellationToken ) override;
	VFSTask<void> mkdir( const URI&, const MkDirOptions&, CancellationToken ) override;
	VFSTask<void> remove( const URI&, const RemoveOptions&, CancellationToken ) override;
	VFSTask<void> rename( const URI&, const URI&, const RenameOptions&,
						  CancellationToken ) override;
	VFSTask<URI> canonicalize( const URI&, CancellationToken ) override;
	VFSTask<bool> sameFileSystem( const URI&, const URI&, CancellationToken ) override;
	VFSTask<SpaceInfo> spaceInfo( const URI&, CancellationToken ) override;

	/** Ends the device's MTP session. The device and libmtp cache what a session has listed, so
	 * only a new session reports changes made outside it. libmtp resets Android devices when a
	 * session ends: this waits until the device enumerates again. A session that a transfer or
	 * an open file still uses is kept. */
	VFSTask<void> invalidate( const URI&, CancellationToken ) override;

  private:
	friend class TransferEngine;

	struct AttachedDevice;
	VFSTask<std::shared_ptr<AttachedDevice>> holdDevice( const URI&, CancellationToken );
	VFSTask<detail::MTPUploadTarget> prepareUpload( const URI&, CancellationToken );
	VFSTask<std::optional<detail::MTPStagedDirectory>> stageDirectory( const URI&,
																	   CancellationToken );
	VFSTask<detail::MTPStagedDirectory>
	stageChildDirectory( const URI&, const detail::MTPStagedDirectory&, CancellationToken );
	VFSTask<void> verifyStagedDirectory( const URI&, const detail::MTPStagedDirectory&,
										 std::span<const detail::MTPStagedChild>,
										 CancellationToken );
	VFSTask<void> publishStagedDirectory( const URI&, const detail::MTPStagedDirectory&,
										  CancellationToken );

	/** Transfers the known-size object directly from a VFS handle on the USB worker.
	 * MTP source handles are staged before calling this, so their reads never wait on USB. */
	VFSTask<void> upload( const URI& uri, FileHandle& source, Uint64 size, FileRevision revision,
						  bool overwrite, detail::MTPUploadTarget& target, CancellationToken token,
						  std::function<void( Uint64 )> progress );
	VFSTask<FileHandle> openRead( const URI&, CancellationToken, bool stage );

	class Impl;
	std::shared_ptr<Impl> mImpl;
};

}} // namespace EE::VFS
#endif

#endif
