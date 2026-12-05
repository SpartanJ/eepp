#ifndef EPROC_PROCESS_INFO_HPP
#define EPROC_PROCESS_INFO_HPP

#include <eepp/core/core.hpp>
#include <eepp/graphics/drawable.hpp>
#include <eepp/system/metrics/processinfo.hpp>
#include <string>
#include <utility>

using namespace EE;
using namespace EE::Graphics;

namespace eproc {

using EE::System::Metrics::ProcessStatus;

struct ProcessInfo : EE::System::Metrics::ProcessInfo {
	ProcessInfo() = default;

	explicit ProcessInfo( EE::System::Metrics::ProcessInfo&& sample ) :
		EE::System::Metrics::ProcessInfo( std::move( sample ) ) {}

	// Sum of memory for this process and its live descendants (KiB). Linux uses PSS; other
	// platforms use the value shown in the Memory column. -1 means a member was unavailable.
	Int64 familyMemoryKB{ -1 };
	// Resolved icon file for this process, empty when none could be found.
	std::string iconPath;
	// X11 window icon used only when no desktop-entry icon was found.
	DrawablePtr windowIcon;

	// Sorting helpers
	/** Private memory when known, otherwise plain RSS. */
	Int64 getMemoryForSort() const { return vmURSS >= 0 ? vmURSS : vmRSS; }

	int getCpuForSort() const { return userUsage + sysUsage; }

	// Formatted display strings
	std::string formatMemory() const;
	std::string formatSharedMem() const;
	std::string formatCpu() const;
	std::string formatGpuUsage() const;
	std::string formatGpuMemory() const;
	std::string formatDownload() const;
	std::string formatUpload() const;
	std::string formatCpuTime( Int64 ticksPerSecond ) const;
	std::string formatRelativeStartTime( double uptimeSeconds, Int64 ticksPerSecond ) const;
};

/** Formats a KiB amount using the largest fitting binary unit (K/M/G/T/P), matching the short
 *  form used by the original process table (e.g. "0 K", "853.8 M", "4.2 G").
 *  Returns an empty string for negative input. */
std::string formatKiB( Int64 kib );

/** Formats a KiB amount using IEC units (KiB/MiB/GiB/TiB/PiB), used by the status bar.
 *  Returns an empty string for negative input. */
std::string formatKiBIEC( Int64 kib );

/** Formats a byte-per-second amount using the largest fitting binary unit (B/K/M/G).
 *  Returns an empty string for zero or negative input. */
std::string formatBytesPerSecond( Int64 bytes );

/** Formats a byte total using binary units. Returns an empty string for negative input. */
std::string formatBytes( Int64 bytes );

} // namespace eproc

#endif // EPROC_PROCESS_INFO_HPP
