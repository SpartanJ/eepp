#ifndef EE_SYSTEM_METRICS_PROCESS_COLLECTOR_FREEBSD_HPP
#define EE_SYSTEM_METRICS_PROCESS_COLLECTOR_FREEBSD_HPP

#include "../posix/processaccounts.hpp"
#include <eepp/system/metrics/processcollector.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <unordered_map>
#include <vector>

namespace EE::System::Metrics {

class ProcessCollectorFreeBSD final : public ProcessCollector {
  public:
	bool collect( std::vector<ProcessInfo>& processes, SystemInfo& sysInfo ) override;

	const std::string& executablePath( const ProcessInfo& process ) const override;

  private:
	struct TickEntry {
		std::string executablePath;
		Uint64 startTime{ 0 };
		Uint64 userTime{ 0 };
		Uint64 sysTime{ 0 };
		Uint32 pass{ 0 };
	};

	std::unordered_map<Int64, TickEntry> mProcessTicks;
	ProcessAccounts mAccounts;
	MonotonicClock::TimePoint mPrevSampleTime;
	std::vector<long> mCoreCpuTicks;
	std::vector<long> mPrevCoreCpuTicks;
	std::vector<float> mLastCoreCpuUsage;
	Uint64 mPrevTotalCpu{ 0 };
	Uint64 mPrevIdleCpu{ 0 };
	float mLastCpuUsage{ 0.f };
	Uint32 mPass{ 0 };
};

} // namespace EE::System::Metrics

#endif // EE_SYSTEM_METRICS_PROCESS_COLLECTOR_FREEBSD_HPP
