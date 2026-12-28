#ifndef EE_SYSTEM_METRICS_PROCESS_COLLECTOR_HPP
#define EE_SYSTEM_METRICS_PROCESS_COLLECTOR_HPP

#include "processinfo.hpp"
#include <eepp/config.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The module and eepp core can use different link modes.
#if defined( EE_SYSTEM_METRICS_STATIC )
#define EE_SYSTEM_METRICS_API
#elif defined( EE_SYSTEM_METRICS_EXPORTS )
#define EE_SYSTEM_METRICS_API EE_API_EXPORT
#else
#define EE_SYSTEM_METRICS_API EE_API_IMPORT
#endif

namespace EE::System::Metrics {

/** Availability of per-process byte accounting, independent of interface-wide counters. */
enum class ProcessNetworkStatus : Uint8 {
	NotReported,
	Starting,
	Available,
	AccessDenied,
	Unavailable,
	DataLost
};

/** One physical adapter. IDs remain stable between samples; memory is in KiB. */
struct GpuInfo {
	std::string id;
	std::string name;
	Int64 memory{ -1 };
	Int64 totalMemory{ -1 };
	int usage{ -1 };
	bool usageTracked{ false };
	bool memoryTracked{ false };
};

struct SystemInfo {
	Int64 totalMemory{ 0 };
	Int64 freeMemory{ 0 };
	Int64 availableMemory{ 0 };
	Int64 totalSwap{ 0 };
	Int64 freeSwap{ 0 };
	int cpuCount{ 1 };
	float cpuUsage{ 0.f };
	// System-wide interface rates; per-process rates remain in ProcessInfo when available.
	Int64 networkDownload{ -1 };
	Int64 networkUpload{ -1 };
	int gpuUsage{ -1 };
	ProcessNetworkStatus processNetworkStatus{ ProcessNetworkStatus::NotReported };
	Int64 gpuMemory{ -1 };
	// Per-logical-CPU usage, indexed by CPU number when the platform provides it.
	std::vector<float> coreCpuUsage;
	std::vector<GpuInfo> gpus;
	// Number of units in ProcessInfo::{userTime,sysTime,startTime} per second.
	Int64 clockTicksPerSecond{ 100 };
	double uptimeSeconds{ 0.0 };

	Int64 getTotalMemoryKB() const { return totalMemory; }
	Int64 getUsedMemoryKB() const { return totalMemory - availableMemory; }
	Int64 getUsedSwapKB() const { return totalSwap - freeSwap; }
};

struct ProportionalMemorySample {
	Int64 pid{ 0 };
	Int64 startTime{ 0 };
	Int64 valueKB{ -1 };
};

/** A fresh sample for one PID. Memory fields are in KiB, with -1 for unavailable values. */
struct ProcessResourceSample {
	Int64 startTime{ 0 };
	Int64 userTime{ 0 };
	Int64 systemTime{ 0 };
	Int64 clockTicksPerSecond{ 0 };
	Int64 rssKiB{ -1 };
	Int64 pssKiB{ -1 };
	Int64 privateResidentKiB{ -1 };
};

class EE_SYSTEM_METRICS_API ProcessCollector {
  public:
	virtual ~ProcessCollector() = default;

	/** Collects every process and the system-wide counters into the given buffers.
	 *  Not thread-safe: one instance must never be used concurrently, because per-process CPU
	 *  usage is derived from the delta against the previous sample held by the instance.
	 *  @return true on success. */
	virtual bool collect( std::vector<ProcessInfo>& processes, SystemInfo& sysInfo ) = 0;

	using InitialSnapshotCallback = std::function<void( std::vector<ProcessInfo>&&, SystemInfo&& )>;

	/** Startup snapshot. Platforms may publish the base snapshot before expensive accounting
	 *  completes. In that case processes/system data move into publishBase and the completed,
	 *  PID-sorted memory samples are returned separately. All callbacks run on the owner thread. */
	virtual bool collectInitial( std::vector<ProcessInfo>& processes, SystemInfo& sysInfo,
								 const InitialSnapshotCallback& = {},
								 std::vector<ProportionalMemorySample>* = nullptr ) {
		return collect( processes, sysInfo );
	}

	/** Enables the optional, more expensive proportional-memory reading where available. */
	virtual void setCollectProportionalMemory( bool ) {}

	/** Executable path for a process in the latest snapshot, or an empty string. Consume the
	 * reference before the next collection or destruction of the snapshot or collector. */
	virtual const std::string& executablePath( const ProcessInfo& process ) const;

	/** Returns the collector for the running OS, or nullptr when the platform is unsupported. */
	static std::unique_ptr<ProcessCollector> create();

	/** Samples a single process without starting a collector or updating its caches.
	 * Linux supports this operation. Optional memory accounting walks the process's mappings.
	 * Returns no sample if the process is unavailable or its identity changes during sampling. */
	static std::optional<ProcessResourceSample> sampleProcess( Int64 pid, bool includeMemory );

  protected:
	ProcessCollector() = default;
};

} // namespace EE::System::Metrics

#endif // EE_SYSTEM_METRICS_PROCESS_COLLECTOR_HPP
