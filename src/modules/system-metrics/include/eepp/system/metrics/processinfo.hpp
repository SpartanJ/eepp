#ifndef EE_SYSTEM_METRICS_PROCESS_INFO_HPP
#define EE_SYSTEM_METRICS_PROCESS_INFO_HPP

#include <eepp/core/core.hpp>
#include <eepp/core/small_vector.hpp>
#include <string>

namespace EE::System::Metrics {

enum class ProcessStatus : Uint8 {
	Running,
	Sleeping,
	DiskSleep,
	Zombie,
	Stopped,
	Paging,
	Ended,
	Other
};

struct ProcessInfo {
	Int64 pid{ 0 };
	Int64 parentPid{ 0 };
	std::string name;
	std::string username;

	// Real, effective, saved and filesystem user ids (all four from the status "Uid:" line).
	Int64 uid{ -1 };
	Int64 euid{ -1 };
	Int64 suid{ -1 };
	Int64 fsuid{ -1 };
	// True when the account's shell is a real login shell (used to tell system users apart).
	bool canLogin{ false };
	// Same check for the effective UID.
	bool euidCanLogin{ false };
	bool ownedByCurrentUser{ false };
	bool systemProcess{ false };
	bool userProcess{ false };

	ProcessStatus status{ ProcessStatus::Other };

	// CPU
	int userUsage{ 0 };
	int sysUsage{ 0 };
	Int64 userTime{ 0 };
	Int64 sysTime{ 0 };

	// Memory (kilobytes)
	Int64 vmSize{ -1 };
	Int64 vmRSS{ -1 };
	// Platform-specific private memory. Linux derives private resident pages from RSS minus
	// shared pages. Windows provides private commit. -1 means unavailable.
	Int64 vmURSS{ -1 };
	Int64 vmPSS{ -1 };
	Int64 sharedMem{ -1 };
	// True when the kernel reported the shared-memory breakdown, so vmURSS could be derived.
	bool hasSharedInfo{ false };
	// Some platforms supply the executable path as the command line.
	bool commandLineIsExecutablePath{ false };

	// Network rates (bytes per second, -1 if not available)
	Int64 netDownload{ -1 };
	Int64 netUpload{ -1 };

	// GPU (percentage, -1 if not available)
	int gpuUsage{ -1 };
	Int64 gpuMemory{ -1 };
	// Adapter indexes in the accompanying SystemInfo snapshot; two fit without allocation.
	SmallVector<Uint32, 2> gpuDevices;

	// Disk I/O totals (bytes, -1 if not available)
	Int64 ioReadBytes{ -1 };
	Int64 ioWriteBytes{ -1 };

	// Other
	int niceLevel{ 0 };
	int numThreads{ 0 };
	// Linux reconstructs argv here. Platforms without a public argv API may provide just the
	// executable path or the process name.
	std::string commandLine;
	// Controlling terminal device number, 0 when the process has none.
	Int64 ttyNr{ 0 };
	// Friendly Linux tty name (for example, "pts/2"). Empty when there is no controlling tty.
	std::string tty;
	// PID of the process tracing (debugging) this one, 0 when it is not traced.
	Int64 tracerPid{ 0 };
	// Process start time since boot, in SystemInfo::clockTicksPerSecond units. Together with PID
	// it identifies one incarnation of a process, which matters because PIDs are recycled.
	Int64 startTime{ 0 };
};

} // namespace EE::System::Metrics

#endif // EE_SYSTEM_METRICS_PROCESS_INFO_HPP
