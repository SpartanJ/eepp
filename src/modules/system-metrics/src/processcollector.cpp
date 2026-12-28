#include <eepp/system/log.hpp>
#include <eepp/system/metrics/processcollector.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include "platform/linux/processcollectorlinux.hpp"
#elif EE_PLATFORM == EE_PLATFORM_MACOS
#include "platform/macos/processcollectormacos.hpp"
#elif EE_PLATFORM == EE_PLATFORM_BSD && defined( __FreeBSD__ )
#include "platform/freebsd/processcollectorfreebsd.hpp"
#elif EE_PLATFORM == EE_PLATFORM_WIN
#include "platform/windows/processcollectorwindows.hpp"
#endif

namespace EE::System::Metrics {

const std::string& ProcessCollector::executablePath( const ProcessInfo& process ) const {
	static const std::string unavailable;
	return process.commandLineIsExecutablePath ? process.commandLine : unavailable;
}

std::optional<ProcessResourceSample> ProcessCollector::sampleProcess( Int64 pid,
																	  bool includeMemory ) {
#if EE_PLATFORM == EE_PLATFORM_LINUX
	return ProcessCollectorLinux::sampleProcess( pid, includeMemory );
#else
	(void)pid;
	(void)includeMemory;
	return {};
#endif
}

std::unique_ptr<ProcessCollector> ProcessCollector::create() {
#if EE_PLATFORM == EE_PLATFORM_LINUX
	return std::make_unique<ProcessCollectorLinux>();
#elif EE_PLATFORM == EE_PLATFORM_MACOS
	return std::make_unique<ProcessCollectorMacOS>();
#elif EE_PLATFORM == EE_PLATFORM_BSD && defined( __FreeBSD__ )
	return std::make_unique<ProcessCollectorFreeBSD>();
#elif EE_PLATFORM == EE_PLATFORM_WIN
	return std::make_unique<ProcessCollectorWindows>();
#else
	Log::error( "System metrics: no process collector available for this platform" );
	return nullptr;
#endif
}

} // namespace EE::System::Metrics
