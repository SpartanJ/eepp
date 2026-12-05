#ifndef EE_SYSTEM_METRICS_PERFORMANCE_COUNTERS_WINDOWS_HPP
#define EE_SYSTEM_METRICS_PERFORMANCE_COUNTERS_WINDOWS_HPP

#include <eepp/core/containers.hpp>
#include <eepp/system/metrics/processcollector.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <pdh.h>
#include <string_view>

namespace EE::System::Metrics {

/** Optional WDDM GPU and per-logical-processor counters, sampled on the collection worker. */
class PerformanceCountersWindows {
  public:
	~PerformanceCountersWindows();

	PerformanceCountersWindows() = default;

	PerformanceCountersWindows( const PerformanceCountersWindows& ) = delete;

	PerformanceCountersWindows& operator=( const PerformanceCountersWindows& ) = delete;

	void collect( std::vector<ProcessInfo>& processes, SystemInfo& system );

  private:
	friend struct PerformanceCountersWindowsTestAccess;

	struct GpuSample {
		Int64 memory{ -1 };
		SmallVector<Uint32, 2> devices;
		int usage{ -1 };
	};

	struct CoreSample {
		unsigned index;
		float usage;
	};

	void initialize();

	void readAdapterNames();

	static std::string adapterId( std::wstring_view instance );

	static Uint32 adapterIndex( SystemInfo& system, std::wstring_view instance );

	PDH_FMT_COUNTERVALUE_ITEM_W* read( PDH_HCOUNTER counter, DWORD format, DWORD& count );

	static void recordDevice( GpuSample& process, Uint32 adapter );

	void readGpuUsage( SystemInfo& system );

	void readGpuMemory( PDH_HCOUNTER counter, bool perProcess, SystemInfo& system );

	static bool processInstance( std::wstring_view name, Int64& pid, std::wstring_view& engine );

	static bool coreInstance( std::wstring_view name, unsigned& index );

	PDH_HQUERY mQuery{ nullptr };
	PDH_HCOUNTER mCpu{ nullptr };
	PDH_HCOUNTER mGpu{ nullptr };
	PDH_HCOUNTER mProcessDedicated{ nullptr };
	PDH_HCOUNTER mProcessShared{ nullptr };
	PDH_HCOUNTER mAdapterDedicated{ nullptr };
	PDH_HCOUNTER mAdapterShared{ nullptr };
	// PDH owns variable-length instance names in this aligned, reusable result buffer.
	std::vector<Uint64> mBuffer;
	std::vector<CoreSample> mCores;
	UnorderedMap<Int64, GpuSample> mProcesses;
	std::vector<GpuInfo> mAdapters;
	UnorderedMap<std::wstring_view, double> mEngines;
	bool mInitialized{ false };
};

} // namespace EE::System::Metrics

#endif
