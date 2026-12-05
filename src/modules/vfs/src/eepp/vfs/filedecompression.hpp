#ifndef EE_VFS_FILEDECOMPRESSION_HPP
#define EE_VFS_FILEDECOMPRESSION_HPP

#include <eepp/system/compression.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/vfs/transfer.hpp>

namespace EE { namespace VFS {

using detail::TransferState;
using System::Compression;
using System::ThreadPool;

class VirtualFileSystem;

class FileDecompression {
  public:
	static Transfer start( VirtualFileSystem& vfs, const std::shared_ptr<ThreadPool>& pool,
						   URI source, URI destination, Compression::Mode mode );

  private:
	static VFSResult<TransferResult> run( VirtualFileSystem& vfs, TransferState& state,
										  const URI& source, const URI& destination,
										  Compression::Mode mode );
};

}} // namespace EE::VFS

#endif
