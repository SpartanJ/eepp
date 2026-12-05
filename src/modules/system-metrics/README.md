# System metrics

The system metrics module collects process and host snapshots on Linux, macOS, Windows and
FreeBSD. Use `eepp_module_system_metrics_add()` for the `eepp-system-metrics-static` target or
`eepp_module_system_metrics_add( true )` for the `eepp-system-metrics` shared target. The shared
library loads alongside the shared eepp core library. If you link the static target outside
Premake, define `EE_SYSTEM_METRICS_STATIC` when compiling the consumer.

```cpp
#include <eepp/system/metrics/processcollector.hpp>

using namespace EE::System::Metrics;

auto collector = ProcessCollector::create();
std::vector<ProcessInfo> processes;
SystemInfo system;
if ( collector && collector->collect( processes, system ) ) {
	// Consume the snapshot.
}
```

Keep one collector for successive samples and call it from one thread at a time. The collector
keeps previous counter values and uses process start times to distinguish recycled PIDs. Run
collection on a worker when driving a GUI. Call `setCollectProportionalMemory( true )` to request
the optional proportional-memory readings. `collectInitial()` can deliver the initial process
and host snapshot through its callback before the proportional-memory scan completes. The
callback runs on the calling thread.

Use `SystemInfo::clockTicksPerSecond` to interpret process CPU and start-time counters. Memory
fields are in KiB and I/O totals are in bytes. Check the documented availability of each field
before using it. GPU and network coverage varies by platform, driver, and process permissions.
Process records contain native data. Consumers such as eproc own presentation and scheduling.
To get an executable path, call `executablePath()` with a process from the latest snapshot and
consume the returned string before the next collection or destruction of the snapshot or collector.
