#ifndef EE_SYSTEM_METRICS_PROCESS_COLLECTOR_LINUX_HPP
#define EE_SYSTEM_METRICS_PROCESS_COLLECTOR_LINUX_HPP

#include "drmgpureader.hpp"
#include "nvidiagpureader.hpp"
#include "processnetworkmonitor.hpp"
#include <eepp/system/metrics/processcollector.hpp>

namespace EE::System::Metrics {

class ProcessCollectorLinux : public ProcessCollector {
  public:
	static std::optional<ProcessResourceSample> sampleProcess( Int64 pid, bool includeMemory );

	ProcessCollectorLinux();
	~ProcessCollectorLinux() override;

	bool collect( std::vector<ProcessInfo>& processes, SystemInfo& sysInfo ) override;

	const std::string& executablePath( const ProcessInfo& process ) const override;

	bool collectInitial( std::vector<ProcessInfo>& processes, SystemInfo& sysInfo,
						 const InitialSnapshotCallback& publishBase = {},
						 std::vector<ProportionalMemorySample>* memory = nullptr ) override;

	void setCollectProportionalMemory( bool enabled ) override {
		mCollectProportionalMemory = enabled;
	}

  private:
	friend struct ProcessCollectorLinuxTestAccess;

	// Cached per-uid identity, since passwd lookups can hit NSS.
	struct UserInfo {
		std::string name;
		bool canLogin{ false };
	};

	// Per-pid values tagged with the pass they were last seen in, so exited processes can be
	// pruned without rebuilding (and reallocating every node of) the map on each pass. The start
	// time pins an entry to one process incarnation, because a recycled pid would otherwise
	// inherit the figures of the process that died.
	struct TickEntry {
		long long ticks{ 0 };
		long long startTime{ 0 };
		Uint32 pass{ 0 };
		std::string executablePath;
	};

	struct PssEntry {
		Int64 value{ -1 };
		long long startTime{ 0 };
		// Last pass observing this incarnation, even when PSS collection is disabled.
		Uint32 alivePass{ 0 };
	};

	// KiB per memory page (e.g. 4 for a 4096-byte page size)
	long mPageSizeKb{ 4 };
	int mProcessorCount{ 1 };
	// Kernel clock ticks per second, used to size the minimum meaningful sampling window.
	long mJiffiesPerSecond{ 100 };

	// Previous CPU totals for delta calculation
	long long mPrevTotalCpu{ 0 };
	long long mPrevIdleCpu{ 0 };
	// Machine-wide jiffies that must elapse before a CPU delta is trusted (~200ms across cores).
	long long mMinSampleJiffies{ 0 };
	float mLastCpuUsage{ 0.f };
	struct CoreCpuSample {
		long long idle{ 0 };
		long long total{ 0 };
		float usage{ 0.f };
	};
	std::vector<CoreCpuSample> mCoreCpuSamples;

	UnorderedMap<long, TickEntry> mProcessTicks;
	UnorderedMap<long, PssEntry> mProcessPss;
	Uint32 mPass{ 0 };
	bool mCollectProportionalMemory{ false };

	// Reused between passes so the GPU queries do not allocate a fresh map every second.
	UnorderedMap<long, int> mGpuUsage;
	UnorderedMap<long, long> mGpuMemory;

	bool readCpuTimes( long long& idle, long long& total, SystemInfo& sysInfo );
	bool readProcessStat( ProcessInfo& proc, const char* statLine );
	void readProcessStatus( ProcessInfo& proc, const char* content, size_t length );
	void readProcessCmdline( ProcessInfo& proc, long pid );
	void readProcessIO( ProcessInfo& proc, long pid );
	void readSystemMemory( SystemInfo& sysInfo );
	void readSystemUptime( SystemInfo& sysInfo );
	void resolveUser( ProcessInfo& proc );
	void collectProcessPss( ProcessInfo& proc );

	void pruneCaches();

	/** Cached passwd lookup for a uid (name + login-shell capability). */
	const UserInfo& userInfo( long uid );

	UnorderedMap<long, UserInfo> mUserCache;

	NvidiaGpuReader mGpuReader;
	DrmGpuReader mDrmGpuReader;
	ProcessNetworkMonitor mNetworkMonitor;
};

} // namespace EE::System::Metrics

#endif // EE_SYSTEM_METRICS_PROCESS_COLLECTOR_LINUX_HPP
