#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_LINUX
#include "platform/linux/processcollectorlinux.hpp"
#include "utest.hpp"
#include <eepp/system/sys.hpp>
#include <unistd.h>

namespace EE::System::Metrics {

struct ProcessCollectorLinuxTestAccess {
	static void sample( ProcessCollectorLinux& collector, ProcessInfo& proc, Uint32 pass,
						bool enabled ) {
		collector.mPass = pass;
		collector.setCollectProportionalMemory( enabled );
		collector.collectProcessPss( proc );
	}

	static void seed( ProcessCollectorLinux& collector, const ProcessInfo& proc, Int64 value,
					  Uint32 pass ) {
		collector.mProcessPss[proc.pid] = { value, proc.startTime, pass };
	}

	static bool cached( const ProcessCollectorLinux& collector, Int64 pid ) {
		return collector.mProcessPss.find( pid ) != collector.mProcessPss.end();
	}

	static void prune( ProcessCollectorLinux& collector ) { collector.pruneCaches(); }
};

} // namespace EE::System::Metrics

using namespace EE::System::Metrics;
using Access = ProcessCollectorLinuxTestAccess;

UTEST( EProcLinuxCollector, TargetedSampleReportsIdentityTicksAndOptionalMemory ) {
	const auto cpu = ProcessCollector::sampleProcess( getpid(), false );
	ASSERT_TRUE( cpu.has_value() );
	EXPECT_TRUE( cpu->startTime > 0 );
	EXPECT_EQ( cpu->clockTicksPerSecond, sysconf( _SC_CLK_TCK ) );
	EXPECT_EQ( cpu->rssKiB, -1 );
	EXPECT_EQ( cpu->pssKiB, -1 );
	EXPECT_EQ( cpu->privateResidentKiB, -1 );

	const auto memory = ProcessCollector::sampleProcess( getpid(), true );
	ASSERT_TRUE( memory.has_value() );
	EXPECT_EQ( cpu->startTime, memory->startTime );
	EXPECT_EQ( cpu->clockTicksPerSecond, memory->clockTicksPerSecond );
	EXPECT_TRUE( memory->userTime >= cpu->userTime );
	EXPECT_TRUE( memory->systemTime >= cpu->systemTime );
	if ( access( "/proc/self/smaps_rollup", R_OK ) == 0 ) {
		EXPECT_TRUE( memory->rssKiB > 0 );
		EXPECT_TRUE( memory->pssKiB > 0 && memory->pssKiB <= memory->rssKiB );
		EXPECT_TRUE( memory->privateResidentKiB >= 0 &&
					 memory->privateResidentKiB <= memory->rssKiB );
	}
	EXPECT_FALSE( ProcessCollector::sampleProcess( 0, false ).has_value() );
	EXPECT_FALSE( ProcessCollector::sampleProcess( 1000000000, true ).has_value() );
}

UTEST( EProcLinuxCollector, HiddenPassesPreserveOnlyLiveProcessIncarnations ) {
	ProcessCollectorLinux collector;
	ProcessInfo proc;
	proc.pid = 1000000000; // Outside Linux's PID range; an accidental procfs read must fail.
	proc.startTime = 42;
	proc.vmRSS = 100;
	EXPECT_FALSE( Access::cached( collector, proc.pid ) );
	Access::seed( collector, proc, 123, 1 );
	for ( Uint32 pass = 2; pass <= 60; ++pass )
		Access::sample( collector, proc, pass, false );
	Access::prune( collector );
	ASSERT_TRUE( Access::cached( collector, proc.pid ) );
	Access::sample( collector, proc, 61, true ); // Different refresh bucket from PID.
	EXPECT_EQ( proc.vmPSS, 123 );
	++proc.startTime;
	Access::sample( collector, proc, 62, false );
	EXPECT_FALSE( Access::cached( collector, proc.pid ) );
	Access::sample( collector, proc, 63, true );
	EXPECT_EQ( proc.vmPSS, -1 );
	Access::seed( collector, proc, 123, 63 );
	ProcessInfo other;
	other.pid = proc.pid + 1;
	other.startTime = 43;
	other.vmRSS = 100;
	Access::sample( collector, other, 120, false );
	Access::prune( collector );
	EXPECT_FALSE( Access::cached( collector, proc.pid ) );
}

UTEST( EProcLinuxCollector, ZeroRssAvoidsProcfsAndBucketRefreshStillRuns ) {
	ProcessCollectorLinux collector;
	ProcessInfo proc;
	proc.pid = 1000000000;
	proc.startTime = 42;
	proc.vmRSS = 0;
	Access::sample( collector, proc, 1, true );
	EXPECT_EQ( proc.vmPSS, 0 );
	EXPECT_TRUE( Access::cached( collector, proc.pid ) );
	proc.vmRSS = 100;
	Access::seed( collector, proc, 123, 1 );
	Access::sample( collector, proc, 2, true );
	EXPECT_EQ( proc.vmPSS, 123 );
	Access::sample( collector, proc, 5, true );
	EXPECT_EQ( proc.vmPSS, -1 ); // Scheduled refresh fails for this nonexistent PID.
}

UTEST( EProcLinuxCollector, FirstEnabledSnapshotIncludesCurrentProcessPss ) {
	ProcessCollectorLinux collector;
	collector.setCollectProportionalMemory( true );
	std::vector<ProcessInfo> processes;
	SystemInfo system;
	ASSERT_TRUE( collector.collectInitial( processes, system ) );
	const auto current =
		std::find_if( processes.begin(), processes.end(),
					  []( const ProcessInfo& proc ) { return proc.pid == getpid(); } );
	ASSERT_TRUE( current != processes.end() );
	EXPECT_TRUE( current->vmPSS > 0 );
	EXPECT_TRUE( current->startTime > 0 );
	EXPECT_FALSE( collector.executablePath( *current ).empty() );
	EXPECT_TRUE( collector.executablePath( *current ) == EE::System::Sys::getProcessFilePath() );
	ProcessInfo otherIncarnation;
	otherIncarnation.pid = current->pid;
	otherIncarnation.startTime = current->startTime + 1;
	EXPECT_TRUE( collector.executablePath( otherIncarnation ).empty() );
	ASSERT_TRUE( Access::cached( collector, current->pid ) );
	ProcessInfo cached;
	cached.pid = current->pid;
	cached.startTime = current->startTime;
	cached.vmRSS = current->vmRSS;
	// Stay outside this PID's refresh bucket: a miss would read procfs again.
	const Uint32 pass = static_cast<Uint32>( current->pid ) % 5 == 2 ? 3 : 2;
	Access::sample( collector, cached, pass, true );
	EXPECT_EQ( cached.vmPSS, current->vmPSS );
}
UTEST( EProcLinuxCollector, PublishesBaseBeforeReturningCompletedMemorySamples ) {
	ProcessCollectorLinux collector;
	collector.setCollectProportionalMemory( true );
	std::vector<ProcessInfo> processes, base;
	std::vector<ProportionalMemorySample> memory;
	SystemInfo system, baseSystem;
	bool published = false;
	ASSERT_TRUE( collector.collectInitial(
		processes, system,
		[&]( std::vector<ProcessInfo>&& snapshot, SystemInfo&& info ) {
			published = true;
			base = std::move( snapshot );
			baseSystem = std::move( info );
		},
		&memory ) );
	ASSERT_TRUE( published );
	EXPECT_TRUE( processes.empty() );
	EXPECT_TRUE( baseSystem.totalMemory > 0 );
	const auto current = std::find_if(
		base.begin(), base.end(), []( const ProcessInfo& proc ) { return proc.pid == getpid(); } );
	ASSERT_TRUE( current != base.end() );
	EXPECT_EQ( current->vmPSS, -1 );
	ASSERT_TRUE(
		std::is_sorted( memory.begin(), memory.end(),
						[]( const auto& lhs, const auto& rhs ) { return lhs.pid < rhs.pid; } ) );
	const auto sample = std::find_if( memory.begin(), memory.end(),
									  []( const auto& sample ) { return sample.pid == getpid(); } );
	ASSERT_TRUE( sample != memory.end() );
	EXPECT_EQ( sample->startTime, current->startTime );
	EXPECT_TRUE( sample->valueKB > 0 );
	EXPECT_TRUE( Access::cached( collector, current->pid ) );
}

UTEST( EProcLinuxCollector, HiddenStartupDoesNotPublishPartialSnapshotOrCollectPss ) {
	ProcessCollectorLinux collector;
	std::vector<ProcessInfo> processes;
	std::vector<ProportionalMemorySample> memory;
	SystemInfo system;
	bool published = false;
	ASSERT_TRUE( collector.collectInitial(
		processes, system, [&]( std::vector<ProcessInfo>&&, SystemInfo&& ) { published = true; },
		&memory ) );
	EXPECT_FALSE( published );
	EXPECT_TRUE( memory.empty() );
	const auto current =
		std::find_if( processes.begin(), processes.end(),
					  []( const ProcessInfo& proc ) { return proc.pid == getpid(); } );
	ASSERT_TRUE( current != processes.end() );
	EXPECT_EQ( current->vmPSS, -1 );
	EXPECT_FALSE( Access::cached( collector, current->pid ) );
}

UTEST( EProcLinuxCollector, AdapterSnapshotsHaveUniqueIdentitiesAndMatchingProcessDevices ) {
	ProcessCollectorLinux collector;
	std::vector<ProcessInfo> processes;
	SystemInfo system;
	ASSERT_TRUE( collector.collect( processes, system ) );
	for ( size_t i = 0; i < system.gpus.size(); ++i ) {
		const auto& gpu = system.gpus[i];
		EXPECT_FALSE( gpu.id.empty() );
		EXPECT_TRUE( gpu.usage >= -1 && gpu.usage <= 100 );
		EXPECT_TRUE( gpu.memory >= -1 );
		EXPECT_TRUE( gpu.totalMemory >= -1 );
		for ( size_t j = i + 1; j < system.gpus.size(); ++j )
			EXPECT_TRUE( gpu.id != system.gpus[j].id );
	}
	for ( const auto& process : processes ) {
		for ( size_t i = 0; i < process.gpuDevices.size(); ++i ) {
			EXPECT_TRUE( process.gpuDevices[i] < system.gpus.size() );
			if ( i > 0 )
				EXPECT_TRUE( process.gpuDevices[i - 1] < process.gpuDevices[i] );
		}
	}
}

#endif
