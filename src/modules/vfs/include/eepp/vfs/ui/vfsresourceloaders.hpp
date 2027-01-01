#ifndef EE_VFS_UI_VFSRESOURCELOADERS_HPP
#define EE_VFS_UI_VFSRESOURCELOADERS_HPP

#include <eepp/vfs/config.hpp>
#include <eepp/vfs/virtualfilesystem.hpp>

namespace EE { namespace VFS {

/** @brief Loads the resources of the UI (images, style sheets, fonts and documents) through a file
 * system.
 *
 * It installs a loader in UI::WebResourceCache for the scheme of every registered provider, except
 * file, that eepp loads by itself. After it, "sftp://host/img/a.png" or
 * "zip:///docs.zip!/img/a.png" can be used wherever an http(s) URL can.
 *
 * What a document can load is limited by UI::UISceneNode::canRequestResource(): a web page never
 * reaches these loaders.
 *
 * There is one installation per process. Call these functions from the main thread. */
class EE_VFS_API VFSResourceLoaders {
  public:
	/** Larger files fail to load. It is the default budget of the cache that keeps them. */
	static constexpr Uint64 MaxResourceSize = 64 * 1024 * 1024;

	/** Installs the loaders, in place of the ones of another file system. Call it again after
	 * registering a provider for a new scheme. */
	static void install( VirtualFileSystem& vfs = VirtualFileSystem::instance() );

	/** Removes the loaders, cancels what they are loading and waits for it. Must be called before
	 * destroying the file system. */
	static void uninstall();
};

}} // namespace EE::VFS

#endif
