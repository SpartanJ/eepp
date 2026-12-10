#ifndef EE_VFS_MTPDISCOVERY_HPP
#define EE_VFS_MTPDISCOVERY_HPP

#include <eepp/core/noncopyable.hpp>
#include <optional>
#include <string>
#include <vector>

namespace EE { namespace VFS {

class MTPDiscovery : NonCopyable {
  public:
	struct Device {
		std::string sysPath;
		std::string node;
		std::string name;
		/** USB serial number. Empty if the device does not report one. */
		std::string serial;
		std::string initialized;
		unsigned bus{};
		unsigned address{};
	};

	MTPDiscovery();
	~MTPDiscovery();

	bool available() const { return mContext != nullptr; }

	/** Checks whether the MTP interface is already claimed by a userspace USB client. */
	static bool interfaceClaimed( const std::string& sysPath );

	/** Report USB changes, including disconnected paths that may have been reused before the
	 * snapshot. If notifications are unavailable, let the caller enumerate again. */
	bool changed( std::vector<std::string>& removed );
	std::optional<std::vector<Device>> scan() const;

  private:
	struct Context;
	struct Monitor;
	class API;

	static const API& api();

	Context* mContext{};
	Monitor* mMonitor{};
};

}} // namespace EE::VFS

#endif
