#ifndef EE_SYSTEM_METRICS_PROCESS_COLLECTOR_MACOS_HPP
#define EE_SYSTEM_METRICS_PROCESS_COLLECTOR_MACOS_HPP

#include "../posix/processaccounts.hpp"
#include "processnetworkmonitormacos.hpp"
#include <array>
#include <eepp/system/metrics/processcollector.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <unordered_map>
#include <vector>

namespace EE::System::Metrics {

class ProcessCollectorMacOS final : public ProcessCollector {
  public:
	bool collect( std::vector<ProcessInfo>& processes, SystemInfo& sysInfo ) override;

  private:
	void collectGpu( SystemInfo& sysInfo );

	struct TickEntry {
		Uint64 startTime{ 0 };
		Uint64 userTime{ 0 };
		Uint64 sysTime{ 0 };
		Uint32 pass{ 0 };
		bool pathQueried{ false };
		std::string processName;
		std::string commandPath;
	};
	struct NetworkCounter {
		Uint32 received{ 0 };
		Uint32 sent{ 0 };
		Uint32 pass{ 0 };
	};

	std::unordered_map<Int64, TickEntry> mProcessTicks;
	std::unordered_map<std::string, NetworkCounter> mNetworkCounters;
	ProcessAccounts mAccounts;
	ProcessNetworkMonitorMacOS mNetworkMonitor;
	MonotonicClock::TimePoint mPrevSampleTime;
	std::array<Uint32, 4> mPrevCpuTicks{};
	std::vector<std::array<Uint32, 4>> mPrevCoreCpuTicks;
	std::vector<float> mLastCoreCpuUsage;
	float mLastCpuUsage{ 0.f };
	Uint32 mPass{ 0 };
	bool mHasCpuSample{ false };
};

} // namespace EE::System::Metrics

#endif // EE_SYSTEM_METRICS_PROCESS_COLLECTOR_MACOS_HPP
