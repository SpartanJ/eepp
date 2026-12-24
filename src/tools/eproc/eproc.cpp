#include "eproc.hpp"
#include "../appprofileoptions.hpp"
#include "performancelayout.hpp"
#include "processactions.hpp"
#include "processtablestate.hpp"
#include "processview.hpp"
#include "settingspanel.hpp"

#include <args/args.hxx>
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/tools/uifontpickerdialog.hpp>
#include <eepp/ui/tools/uisettingspanel.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uimenu.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwidgetcreator.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/input.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <string_view>
#include <unordered_map>
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
#include <signal.h>
#include <unistd.h>
#endif

namespace eproc {

using namespace EE::UI::Tools;
using namespace ProcessTableState;

namespace {

constexpr String::HashType kStartupPublishTag = String::hash( "eproc-startup-publish" );
constexpr size_t kPerformanceHistorySamples = 600;
constexpr double kPerformanceVisibleSeconds = 60.0;
static_assert( kPerformanceHistorySamples >=
			   kPerformanceVisibleSeconds * 1000 / AppConfig::MinRefreshIntervalMs + 2 );

constexpr int kForceKillSignal = 9; // SIGKILL on Linux; TerminateProcess on Windows.
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
constexpr int kEndProcessSignal = SIGTERM;
#else
constexpr int kEndProcessSignal = kForceKillSignal;
#endif

class ProcessFilterModel final : public Model {
  public:
	ProcessFilterModel( UISceneNode* ui, bool programsOnlySupported ) :
		mCount( programsOnlySupported ? ProcessModel::FilterModeCount
									  : ProcessModel::ProgramsOnly ) {
		// Entries mirror ProcessModel::FilterMode; the optional Programs Only entry is last.
		static constexpr const char* filters[][3] = {
			{ "eproc_filter_all_processes", "All Processes", "list-view" },
			{ "eproc_filter_all_processes_tree", "All Processes, Tree", "node-tree" },
			{ "eproc_filter_system_processes", "System Processes", "computer" },
			{ "eproc_filter_user_processes", "User Processes", "group" },
			{ "eproc_filter_own_processes", "Own Processes", "user" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
			{ "eproc_filter_applications", "Applications", "window" },
#else
			{ "eproc_filter_programs_only", "Programs Only", "window" },
#endif
		};
		static_assert( std::size( filters ) == ProcessModel::FilterModeCount );
		for ( size_t i = 0; i < mCount; ++i )
			mEntries[i] = { ui->i18n( filters[i][0], filters[i][1] ),
							ui->findIcon( filters[i][2] ) };
	}

	size_t rowCount( const ModelIndex& parent = {} ) const override {
		return parent.isValid() ? 0 : mCount;
	}

	size_t columnCount( const ModelIndex& = {} ) const override { return 1; }

	Variant data( const ModelIndex& index, ModelRole role = ModelRole::Display ) const override {
		if ( !isValid( index ) )
			return {};
		const auto& entry = mEntries[index.row()];
		if ( role == ModelRole::Display )
			return Variant( &entry.text );
		if ( role == ModelRole::Icon )
			return Variant( entry.icon );
		return {};
	}

  private:
	struct Entry {
		String text;
		UIIcon* icon{ nullptr };
	};
	std::array<Entry, ProcessModel::FilterModeCount> mEntries;
	size_t mCount;
};

String endProcessLabel( UISceneNode* ui, size_t count ) {
	return count <= 1 ? ui->i18n( "eproc_end_process", "End Process" )
					  : ui->i18n( "eproc_end_processes", "End Processes" );
}

String forceKillLabel( UISceneNode* ui, size_t count ) {
	return count == 1 ? ui->i18n( "eproc_forcibly_kill_process", "Forcibly Kill Process" )
					  : ui->i18n( "eproc_forcibly_kill_processes", "Forcibly Kill Processes" );
}

String formatUptime( UISceneNode* ui, double uptimeSeconds ) {
	const Int64 seconds = std::isfinite( uptimeSeconds ) && uptimeSeconds > 0
							  ? static_cast<Int64>( uptimeSeconds )
							  : 0;
	const Int64 days = seconds / 86400;
	const Int64 hours = ( seconds / 3600 ) % 24;
	const Int64 minutes = ( seconds / 60 ) % 60;
	String result;
	auto append = [&]( Int64 value, const char* singularKey, const char* singular,
					   const char* pluralKey, const char* plural ) {
		if ( !result.empty() )
			result += ", ";
		result += String::format(
			ui->i18n( value == 1 ? singularKey : pluralKey, value == 1 ? singular : plural )
				.toUtf8(),
			static_cast<long long>( value ) );
	};
	if ( days > 0 )
		append( days, "eproc_uptime_day", "%lld day", "eproc_uptime_days", "%lld days" );
	if ( hours > 0 )
		append( hours, "eproc_uptime_hour", "%lld hour", "eproc_uptime_hours", "%lld hours" );
	if ( minutes > 0 )
		append( minutes, "eproc_uptime_minute", "%lld minute", "eproc_uptime_minutes",
				"%lld minutes" );
	if ( result.empty() )
		append( seconds, "eproc_uptime_second", "%lld second", "eproc_uptime_seconds",
				"%lld seconds" );
	return result;
}

String processColumnTooltip( UISceneNode* ui, size_t column ) {
	switch ( column ) {
		case ProcessModel::ColIcon:
			return ui->i18n( "eproc_tip_icon", "Application icon, when available." );
		case ProcessModel::ColName:
			return ui->i18n( "eproc_tip_name", "Process name reported by the operating system." );
		case ProcessModel::ColPid:
			return ui->i18n( "eproc_tip_pid", "Process identifier (PID)." );
		case ProcessModel::ColUsername:
			return ui->i18n( "eproc_tip_username", "User account that owns the process." );
		case ProcessModel::ColCpu:
			return ui->i18n( "eproc_tip_cpu", "CPU usage during the latest sampling interval." );
		case ProcessModel::ColMemory:
#if EE_PLATFORM == EE_PLATFORM_LINUX
			return ui->i18n(
				"eproc_tip_memory_linux",
				"Anonymous resident memory (RssAnon); falls back to RSS when unavailable." );
#elif EE_PLATFORM == EE_PLATFORM_WIN
			return ui->i18n(
				"eproc_tip_memory_windows",
				"Private committed memory; falls back to resident memory when unavailable." );
#else
			return ui->i18n( "eproc_tip_memory", "Resident memory of this process." );
#endif
		case ProcessModel::ColSharedMem:
			return ui->i18n( "eproc_tip_shared_memory",
							 "File-backed and shared resident memory (RssFile + RssShmem)." );
		case ProcessModel::ColGpuUsage:
			return ui->i18n( "eproc_tip_gpu_usage", "GPU engine usage reported for this process." );
		case ProcessModel::ColGpuDevice:
			return ui->i18n( "eproc_tip_gpu_device",
							 "Adapters used by this process; GPU numbers match the Performance "
							 "tab. A listed device may be idle." );
		case ProcessModel::ColGpuMemory:
			return ui->i18n( "eproc_tip_gpu_memory", "GPU memory reported for this process." );
		case ProcessModel::ColDownload:
			return ui->i18n( "eproc_tip_download",
							 "Estimated network receive rate for this process." );
		case ProcessModel::ColUpload:
			return ui->i18n( "eproc_tip_upload", "Estimated network send rate for this process." );
		case ProcessModel::ColTotalMemory:
			return ui->i18n( "eproc_tip_resident_memory",
							 "Resident memory of this process (RSS or working set). Shared pages "
							 "can appear in multiple processes." );
		case ProcessModel::ColVirtualSize:
			return ui->i18n( "eproc_tip_virtual_size",
							 "Virtual address space reserved or mapped by this process." );
		case ProcessModel::ColCpuTime:
			return ui->i18n( "eproc_tip_cpu_time", "Total CPU time consumed by this process." );
		case ProcessModel::ColNiceness:
			return ui->i18n( "eproc_tip_niceness", "Scheduling nice value of this process." );
		case ProcessModel::ColRelativeStartTime:
			return ui->i18n( "eproc_tip_start_time", "Time elapsed since this process started." );
		case ProcessModel::ColTty:
			return ui->i18n( "eproc_tip_tty", "Controlling terminal of this process." );
		case ProcessModel::ColIoRead:
			return ui->i18n( "eproc_tip_io_read", "Bytes read by this process since it started." );
		case ProcessModel::ColIoWrite:
			return ui->i18n( "eproc_tip_io_write",
							 "Bytes written by this process since it started." );
		case ProcessModel::ColCommand:
			return ui->i18n( "eproc_tip_command",
							 "Executable path and arguments, when available." );
		case ProcessModel::ColThreads:
			return ui->i18n( "eproc_tip_threads", "Number of threads in this process." );
		case ProcessModel::ColMemoryPercent:
			return ui->i18n( "eproc_tip_memory_percent",
							 "Memory column as a percentage of total physical memory." );
		case ProcessModel::ColFamilyMemory:
#if EE_PLATFORM == EE_PLATFORM_LINUX
			return ui->i18n(
				"eproc_tip_family_memory_linux",
				"Sum of proportional resident memory (PSS) for this process and all live "
				"descendants. Shared pages are apportioned; blank if any member is unavailable." );
#else
			return ui->i18n( "eproc_tip_family_memory",
							 "Sum of the Memory column for this process and all live descendants. "
							 "Approximate application memory." );
#endif
		case ProcessModel::ColFamilyMemoryPercent:
			return ui->i18n( "eproc_tip_family_memory_percent",
							 "Family Memory as a percentage of total physical memory." );
		default:
			return {};
	}
}

void hideUnsupportedProcessColumns( UIAbstractTableView& view ) {
	if ( !kUnavailableProcessColumns.empty() )
		view.setColumnsHidden( std::vector<size_t>( kUnavailableProcessColumns.begin(),
													kUnavailableProcessColumns.end() ),
							   true );
}

const char* sortOrderName( SortOrder order ) {
	switch ( order ) {
		case SortOrder::Ascending:
			return "ascending";
		case SortOrder::Descending:
			return "descending";
		default:
			return "none";
	}
}

bool parseSortOrder( const std::string& value, SortOrder& order ) {
	if ( value == "ascending" ) {
		order = SortOrder::Ascending;
		return true;
	}
	if ( value == "descending" ) {
		order = SortOrder::Descending;
		return true;
	}
	return false;
}

const char* usernameClass( const ProcessInfo& process ) {
	if ( process.status == ProcessStatus::Ended )
		return "eproc-process-username-ended";
	if ( process.tracerPid > 0 )
		return "eproc-process-username-traced";
#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( process.uid == static_cast<Int64>( getuid() ) )
#else
	if ( process.ownedByCurrentUser )
#endif
		return "eproc-process-username-own";
	if ( process.uid < 100 || !process.canLogin )
		return "eproc-process-username-system";
	return "eproc-process-username-other";
}

bool setCellClassEnabled( UITableCell& cell, std::string_view className, bool enabled ) {
	const bool hasClass = cell.hasClass( className );
	if ( enabled == hasClass )
		return false;
	if ( enabled )
		cell.addClass( std::string{ className } );
	else
		cell.removeClass( std::string{ className } );
	return true;
}

constexpr std::array<std::string_view, 5> kUsernameClasses = {
	"eproc-process-username-ended",	 "eproc-process-username-traced", "eproc-process-username-own",
	"eproc-process-username-system", "eproc-process-username-other",
};

constexpr std::array<std::string_view, 11> kCpuFillClasses = {
	"eproc-cpu-fill-0",	 "eproc-cpu-fill-10", "eproc-cpu-fill-20",	"eproc-cpu-fill-30",
	"eproc-cpu-fill-40", "eproc-cpu-fill-50", "eproc-cpu-fill-60",	"eproc-cpu-fill-70",
	"eproc-cpu-fill-80", "eproc-cpu-fill-90", "eproc-cpu-fill-100",
};

std::string formatPerformanceRate( Int64 bytes ) {
	return bytes > 0 ? formatBytesPerSecond( bytes ) : "0 B/s";
}

String performanceMetricName( UISceneNode* ui, size_t metric ) {
	static constexpr std::array<std::pair<const char*, const char*>, 4> names = { {
		{ "eproc_cpu", "CPU" },
		{ "eproc_memory", "Memory" },
		{ "eproc_gpu", "GPU" },
		{ "eproc_network", "Network" },
	} };
	return ui->i18n( names[metric].first, names[metric].second );
}

Color themeColor( UISceneNode* ui, const char* name, Color fallback ) {
	const auto value = ui->getRoot()->getUIStyle()->getVariable( name );
	return value.isEmpty() ? fallback : Color::fromString( value.getValue() );
}

} // namespace

App::App() = default;

App::~App() {
	// The worker may still publish a snapshot through mStagingMutex. Join it before member
	// destruction reaches the staging state and mutex.
	mThreadPool.reset();
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( mIconExecutor )
		mIconExecutor->shutdown();
#endif
}

int App::run( int argc, char* argv[] ) {
	constexpr const char* ConfigEnvironment = "EPROC_CONFIG_PATH";
	args::ArgumentParser parser( "eproc", AppProfileOptions::help( ConfigEnvironment ) );
	AppProfileOptions appProfile( parser, ConfigEnvironment, "config/eproc" );
	args::HelpFlag help( parser, "help", "Display this help menu", { 'h', "help" } );
	args::ValueFlag<Float> pixelDensity( parser, "pixel-density",
										 "Set default application pixel density",
										 { 'd', "pixel-density" } );
	const std::unordered_map<std::string, FontHinting> fontHintingMap{
		{ "none", FontHinting::None },
		{ "slight", FontHinting::Slight },
		{ "full", FontHinting::Full } };
	args::MapFlag<std::string, FontHinting> fontHinting(
		parser, "font-hinting", "Font hinting mode (accepted values: none, slight, full)",
		{ "font-hinting" }, fontHintingMap );
	const std::unordered_map<std::string, FontAntialiasing> fontAntialiasingMap{
		{ "none", FontAntialiasing::None },
		{ "grayscale", FontAntialiasing::Grayscale },
		{ "subpixel", FontAntialiasing::Subpixel } };
	args::MapFlag<std::string, FontAntialiasing> fontAntialiasing(
		parser, "font-antialiasing",
		"Font antialiasing mode (accepted values: none, grayscale, subpixel)",
		{ "font-antialiasing" }, fontAntialiasingMap );
	args::ValueFlag<std::string> prefersColorScheme(
		parser, "prefers-color-scheme",
		"Set the preferred color scheme (\"light\", \"dark\" or \"system\")",
		{ 'c', "prefers-color-scheme" } );
	try {
		AppProfileOptions::parse( parser, argc, argv );
	} catch ( const args::Help& ) {
		std::cout << parser;
		return EXIT_SUCCESS;
	} catch ( const args::ParseError& error ) {
		std::cerr << error.what() << '\n' << parser;
		return EXIT_FAILURE;
	} catch ( const args::ValidationError& error ) {
		std::cerr << error.what() << '\n' << parser;
		return EXIT_FAILURE;
	}
	auto configPath = appProfile.configPath( "eproc" );
	if ( configPath.empty() )
		return EXIT_FAILURE;
	mConfig = std::make_unique<AppConfig>( std::move( configPath ) );
	mConfig->load();
	mFontHinting = fontHinting ? fontHinting.Get() : mConfig->fontHinting;
	mFontAntialiasing = fontAntialiasing ? fontAntialiasing.Get() : mConfig->fontAntialiasing;
	mColorScheme = mConfig->colorScheme;
	mUpdateIntervalMs = mConfig->refreshIntervalMs;

	if ( pixelDensity ) {
		if ( !std::isfinite( pixelDensity.Get() ) || pixelDensity.Get() <= 0 ) {
			std::cerr << "Pixel density must be a positive finite number\n";
			return EXIT_FAILURE;
		}
		mPixelDensity = pixelDensity.Get();
	}
	if ( prefersColorScheme ) {
		const std::string& scheme = prefersColorScheme.Get();
		if ( scheme != "light" && scheme != "dark" && scheme != "system" ) {
			std::cerr << "Color scheme must be light, dark, or system\n";
			return EXIT_FAILURE;
		}
		mColorScheme = ColorSchemePreferences::fromStringExt( scheme );
	}
	if ( !init() )
		return EXIT_FAILURE;
	const int result = mApp->run();
	if ( !mWindowStateSaved )
		saveWindowState();
	return result;
}

bool App::init() {
	// Start collection before creating the window so the first frame can use the staged snapshot.
	startCollection();
	const Sizei storedSize = mConfig->windowState.size;
	const Uint32 windowWidth =
		storedSize.getWidth() > 0 ? static_cast<Uint32>( storedSize.getWidth() ) : 1280;
	const Uint32 windowHeight =
		storedSize.getHeight() > 0 ? static_cast<Uint32>( storedSize.getHeight() ) : 720;
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const char* windowIcon = "assets/icon/eproc-macos.png";
#else
	const char* windowIcon = "assets/icon/eproc.png";
#endif
	WindowSettings ws( windowWidth, windowHeight, "", WindowStyle::Default, WindowBackend::Default,
					   32, Sys::getResourcePath( "eproc" ) + windowIcon );
	ws.DensityMode = mConfig->pixelDensityMode;
	ws.DensityOverrides = mConfig->displayDensityOverrides;
	ContextSettings ctx( ContextSettings::desktop2D( mConfig->vsync ) );
	ctx.Multisamples = mConfig->multisamples;
	ctx.VSync = mConfig->vsync;
	ctx.FrameRateLimit = mConfig->frameRateLimit;
	ctx.Version = mConfig->rendererVersion;
	FontTrueTypePtr uiFont;
	if ( !mConfig->uiFontPath.empty() ) {
		uiFont = FontTrueType::New( "eproc-ui-font" );
		if ( !uiFont->loadFromFile( mConfig->uiFontPath ) )
			uiFont.reset();
	}
	UIApplication::Settings settings;
	settings.basePath = Sys::getResourcePath( "eproc" );
	settings.baseFont = uiFont.get();
	settings.threadPool = ThreadPool::createShared( 2 );
	const Float environmentDensity = PixelDensity::getEnvironmentPixelDensity();
	settings.pixelDensity = mPixelDensity.value_or(
		environmentDensity > 0.f ? environmentDensity : mConfig->pixelDensity );
	settings.fontHinting = mFontHinting;
	settings.fontAntialiasing = mFontAntialiasing;
	mApp = std::make_unique<UIApplication>( ws, settings, ctx );
	if ( mApp->getUI() && mApp->getWindow() ) {
		mApp->getWindow()->setTitle(
			mApp->getUI()->i18n( "eproc_window_title", "eproc - System Monitor" ) );
	}

	auto* ui = mApp->getUI();
	if ( !ui )
		return false;
	mApp->setUserThemesPath( mConfig->getConfigPath() + "themes" );
	mApp->setColorSchemePreference( mColorScheme );
	mApp->setUITheme( mConfig->uiTheme );
	if ( mConfig->uiFontSize > 0 )
		ui->applyDefaultFont( nullptr, PixelDensity::dpToPx( mConfig->uiFontSize ) );
	if ( !mConfig->fallbackFontPath.empty() ) {
		auto fallback = FontTrueType::New( "eproc-fallback-font", *ui->getResourceScope() );
		if ( fallback->loadFromFile( mConfig->fallbackFontPath ) )
			setFallbackFont( std::move( fallback ) );
	} else if ( auto fallback = ui->getResourceScope()->findFont( "DroidSansFallbackFull" ) ) {
		setFallbackFont( std::move( fallback ) );
	}

	restoreWindowState();
	if ( mApp->getWindow() ) {
		mApp->getWindow()->setCloseRequestCallback(
			[this]( EE::Window::Window* window ) { return closeWindow( window ); } );
		mApp->getWindow()->setQuitCallback( [this]( EE::Window::Window* window ) {
			if ( window->isOpen() && closeWindow( window ) )
				window->close();
		} );
	}

	UIWidgetCreator::registerWidget( "eproc-table-view", ProcessTableView::New );
	UIWidgetCreator::registerWidget( "eproc-tree-view", ProcessTreeView::New );
	UIWidgetCreator::registerWidget( "eproc-performance-layout", PerformanceLayout::New );
	mRoot = ui->loadLayoutFromString( R"xml(
	<style>
	<![CDATA[
	tableview::cell,
	treeview::cell {
		background-color: transparent;
		text-align: left;
	}
	tableview::cell.eproc-process-column-icon,
	treeview::cell.eproc-process-column-icon,
	tableview::cell.eproc-process-column-username,
	treeview::cell.eproc-process-column-username,
	tableview::cell.eproc-process-column-cpu,
	treeview::cell.eproc-process-column-cpu {
		text-align: center;
	}
	tableview::cell.eproc-cpu-fill-0,
	treeview::cell.eproc-cpu-fill-0 {
		background-image: none;
		background-size: 100% 0%;
	}
	tableview::cell.eproc-cpu-fill-10,
	treeview::cell.eproc-cpu-fill-10,
	tableview::cell.eproc-cpu-fill-20,
	treeview::cell.eproc-cpu-fill-20,
	tableview::cell.eproc-cpu-fill-30,
	treeview::cell.eproc-cpu-fill-30,
	tableview::cell.eproc-cpu-fill-40,
	treeview::cell.eproc-cpu-fill-40,
	tableview::cell.eproc-cpu-fill-50,
	treeview::cell.eproc-cpu-fill-50,
	tableview::cell.eproc-cpu-fill-60,
	treeview::cell.eproc-cpu-fill-60,
	tableview::cell.eproc-cpu-fill-70,
	treeview::cell.eproc-cpu-fill-70,
	tableview::cell.eproc-cpu-fill-80,
	treeview::cell.eproc-cpu-fill-80,
	tableview::cell.eproc-cpu-fill-90,
	treeview::cell.eproc-cpu-fill-90,
	tableview::cell.eproc-cpu-fill-100,
	treeview::cell.eproc-cpu-fill-100 {
		background-image: rectangle(solid, var(--item-hover));
		background-position: left bottom;
	}
	tableview::cell.eproc-cpu-fill-10,
	treeview::cell.eproc-cpu-fill-10 { background-size: 100% 10%; }
	tableview::cell.eproc-cpu-fill-20,
	treeview::cell.eproc-cpu-fill-20 { background-size: 100% 20%; }
	tableview::cell.eproc-cpu-fill-30,
	treeview::cell.eproc-cpu-fill-30 { background-size: 100% 30%; }
	tableview::cell.eproc-cpu-fill-40,
	treeview::cell.eproc-cpu-fill-40 { background-size: 100% 40%; }
	tableview::cell.eproc-cpu-fill-50,
	treeview::cell.eproc-cpu-fill-50 { background-size: 100% 50%; }
	tableview::cell.eproc-cpu-fill-60,
	treeview::cell.eproc-cpu-fill-60 { background-size: 100% 60%; }
	tableview::cell.eproc-cpu-fill-70,
	treeview::cell.eproc-cpu-fill-70 { background-size: 100% 70%; }
	tableview::cell.eproc-cpu-fill-80,
	treeview::cell.eproc-cpu-fill-80 { background-size: 100% 80%; }
	tableview::cell.eproc-cpu-fill-90,
	treeview::cell.eproc-cpu-fill-90 { background-size: 100% 90%; }
	tableview::cell.eproc-cpu-fill-100,
	treeview::cell.eproc-cpu-fill-100 { background-size: 100% 100%; }
	tableview::cell.eproc-process-username-own,
	treeview::cell.eproc-process-username-own {
		background-color: #00D0D432;
		border-top: 1dprd solid rgba(0, 255, 255, 0.026);
		border-bottom: 1dprd solid rgba(0, 255, 255, 0.085);
	}
	tableview::cell.eproc-process-username-system,
	treeview::cell.eproc-process-username-system {
		background-color: #DADCD732;
	}
	tableview::cell.eproc-process-username-other,
	treeview::cell.eproc-process-username-other {
		background-color: #029A3632;
	}
	tableview::cell.eproc-process-username-traced,
	treeview::cell.eproc-process-username-traced {
		background-color: #FFFF0088;
	}
	tableview::cell.eproc-process-username-ended,
	treeview::cell.eproc-process-username-ended {
		background-color: #D3D3D3;
	}
	tableview::cell.eproc-process-ended,
	treeview::cell.eproc-process-ended {
		color: var(--disabled-color);
		tint: var(--disabled-color);
	}
	tableview::cell.eproc-process-column-icon,
	treeview::cell.eproc-process-column-icon {
		tint: white;
	}
	tableview::cell.eproc-process-column-pid,
	treeview::cell.eproc-process-column-pid,
	tableview::cell.eproc-process-column-threads,
	treeview::cell.eproc-process-column-threads,
	tableview::cell.eproc-process-column-memory-percent,
	treeview::cell.eproc-process-column-memory-percent,
	tableview::cell.eproc-process-column-memory,
	treeview::cell.eproc-process-column-memory,
	tableview::cell.eproc-process-column-shared-memory,
	treeview::cell.eproc-process-column-shared-memory,
	tableview::cell.eproc-process-column-gpu-usage,
	treeview::cell.eproc-process-column-gpu-usage,
	tableview::cell.eproc-process-column-gpu-memory,
	treeview::cell.eproc-process-column-gpu-memory,
	tableview::cell.eproc-process-column-download,
	treeview::cell.eproc-process-column-download,
	tableview::cell.eproc-process-column-upload,
	treeview::cell.eproc-process-column-upload,
	tableview::cell.eproc-process-column-total-memory,
	treeview::cell.eproc-process-column-total-memory,
	tableview::cell.eproc-process-column-virtual-size,
	treeview::cell.eproc-process-column-virtual-size,
	tableview::cell.eproc-process-column-cpu-time,
	treeview::cell.eproc-process-column-cpu-time,
	tableview::cell.eproc-process-column-niceness,
	treeview::cell.eproc-process-column-niceness,
	tableview::cell.eproc-process-column-relative-start-time,
	treeview::cell.eproc-process-column-relative-start-time,
	tableview::cell.eproc-process-column-io-read,
	treeview::cell.eproc-process-column-io-read,
	tableview::cell.eproc-process-column-io-write,
	treeview::cell.eproc-process-column-io-write {
		text-align: right;
	}
	tableview::row:nth-child(even),
	treeview::row:nth-child(even) {
		background-color: var(--list-back-alt);
	}
	tableview::row:nth-child(even):hover,
	treeview::row:nth-child(even):hover {
		background-color: var(--item-hover);
	}

	tableview::row:nth-child(even):selected,
	treeview::row:nth-child(even):selected {
		background-color: var(--primary);
	}
	.eproc-performance-sidebar { background-color: var(--tab-back); }
	.eproc-performance-card {
		background-color: var(--list-back);
		border: 1dp solid var(--button-border);
		border-radius: 5dp;
	}
	.eproc-performance-card:hover {
		border: 1dp solid var(--primary);
	}
	.eproc-performance-card-selected { border: 2dp solid var(--primary); }
	.eproc-performance-card.eproc-performance-card-selected:hover { border: 3dp solid var(--primary); }
	.eproc-performance-muted { color: var(--font-hint); }
	.eproc-performance-chart { background-color: var(--list-back); }
	.eproc-performance-preview {
		background-color: var(--list-back);
		border: 1dp solid var(--button-border);
		border-radius: 4dp;
	}
	#settings {
		tint: var(--floating-icon);
		margin-top: 4dp;
		margin-right: 12dp;
		transition: all 0.15s;
		src: url("data:image/svg,<svg viewBox='0 0 24 24' width='24' height='24' fill='white'><path d='M2.13127 13.6308C1.9492 12.5349 1.95521 11.434 2.13216 10.3695C3.23337 10.3963 4.22374 9.86798 4.60865 8.93871C4.99357 8.00944 4.66685 6.93557 3.86926 6.17581C4.49685 5.29798 5.27105 4.51528 6.17471 3.86911C6.9345 4.66716 8.0087 4.99416 8.93822 4.60914C9.86774 4.22412 10.3961 3.23332 10.369 2.13176C11.4649 1.94969 12.5658 1.9557 13.6303 2.13265C13.6036 3.23385 14.1319 4.22422 15.0612 4.60914C15.9904 4.99406 17.0643 4.66733 17.8241 3.86975C18.7019 4.49734 19.4846 5.27153 20.1308 6.1752C19.3327 6.93499 19.0057 8.00919 19.3907 8.93871C19.7757 9.86823 20.7665 10.3966 21.8681 10.3695C22.0502 11.4654 22.0442 12.5663 21.8672 13.6308C20.766 13.6041 19.7756 14.1324 19.3907 15.0616C19.0058 15.9909 19.3325 17.0648 20.1301 17.8245C19.5025 18.7024 18.7283 19.4851 17.8247 20.1312C17.0649 19.3332 15.9907 19.0062 15.0612 19.3912C14.1316 19.7762 13.6033 20.767 13.6303 21.8686C12.5344 22.0507 11.4335 22.0447 10.3691 21.8677C10.3958 20.7665 9.86749 19.7761 8.93822 19.3912C8.00895 19.0063 6.93508 19.333 6.17532 20.1306C5.29749 19.503 4.51479 18.7288 3.86862 17.8252C4.66667 17.0654 4.99367 15.9912 4.60865 15.0616C4.22363 14.1321 3.23284 13.6038 2.13127 13.6308ZM11.9997 15.0002C13.6565 15.0002 14.9997 13.657 14.9997 12.0002C14.9997 10.3433 13.6565 9.00018 11.9997 9.00018C10.3428 9.00018 8.99969 10.3433 8.99969 12.0002C8.99969 13.657 10.3428 15.0002 11.9997 15.0002Z'></path></svg>");
		scale-type: expand;
	}
	#settings:hover { tint: var(--primary); }
	#end_process_btn { tint: var(--theme-error); }
	#end_process_btn:disabled { tint: var(--disabled-color); }
	#status_toggle { cursor: pointer; tint: var(--font); }
	#status_toggle:hover { tint: var(--primary); }
	]]>
	</style>
	<RelativeLayout id="main_layout" lw="mp" lh="mp">
		<vbox lw="mp" lh="mp">
		<TabWidget id="tab_widget" lw="mp" lh="mp">
			<!-- Process Table tab content -->
			<vbox id="process_table_area" lw="mp" lh="mp">
				<hbox id="toolbar" lw="mp" lh="wc" padding="4dp">
					<PushButton id="end_process_btn" lw="wc" lh="wc" margin-right="4dp" />
					<TextInput id="search_input" lw="0" lw8="1" lh="wc" margin-right="4dp" />
					<DropDownModelList id="filter_dropdown" lw="180dp" lh="wc" margin-right="4dp"
						menu-width-mode="expand-if-needed" />
				</hbox>
				<eproc-table-view id="process_table" lw="mp" lh="0" lw8="1"
					 column-width-mode="stretch-last" column-width-mode-menu="true"
					 table-flags="headers|row-search|focus-on-selection|auto-columns" />
				<eproc-tree-view id="process_tree" lw="mp" lh="0" lw8="1" visible="false"
					 column-width-mode="stretch-last" column-width-mode-menu="true"
					 table-flags="headers|row-search|focus-on-selection|auto-columns" />
				<hbox id="status_bar" lw="mp" lh="wc" padding="2dp 4dp 2dp 4dp">
					<TextView id="process_count" lw="0" lw8="0.25" lh="wc" />
					<TextView id="cpu_text" lw="0" lw8="0.25" lh="wc" />
					<TextView id="mem_text" lw="0" lw8="0.25" lh="wc" halign="right" />
					<TextView id="swap_text" lw="0" lw8="0.25" lh="wc" />
					<Image id="status_toggle" lw="28dp" lh="mp" gravity="center" scale-type="none" />
				</hbox>
			</vbox>
			<eproc-performance-layout id="performance_area" lw="mp" lh="mp">
				<ScrollView class="eproc-performance-sidebar" lw="276dp" lh="mp">
					<vbox id="perf_cards" lw="mp" lh="wc" padding="8dp" />
				</ScrollView>
				<vbox lw="0" lw8="1" lh="mp" padding="8dp">
					<hbox lw="mp" lh="wc" margin-bottom="8dp">
						<vbox lw="0" lw8="1" lh="wc">
							<TextView id="perf_title" lw="mp" lh="wc" />
							<TextView id="perf_summary" class="eproc-performance-muted" lw="mp" lh="wc" margin-bottom="8dp" />
						</vbox>
						<hbox id="perf_cpu_mode" lw="wc" lh="wc">
							<SelectButton id="perf_overall" lw="wc" lh="wc" margin-right="4dp" selected="true" />
							<SelectButton id="perf_per_core" lw="wc" lh="wc" />
						</hbox>
					</hbox>
					<Chart id="perf_detail_chart" class="eproc-performance-chart" lw="mp" lh="0" lw8="1" />
					<ScrollView id="perf_cores_scroll" lw="mp" lh="0" lw8="1" visible="false">
						<FlowLayout id="perf_cores_stack" lw="mp" lh="wc" row-valign="top" />
					</ScrollView>
					<TextView id="perf_detail" lw="mp" lh="wc" margin-top="8dp" word-wrap="true" />
				</vbox>
			</eproc-performance-layout>
			<!-- Tab definitions -->
			<Tab id="tab_process_table" owns="process_table_area" />
			<Tab id="tab_performance" owns="performance_area" />
		</TabWidget>
		</vbox>
		<Image id="settings" lw="16dp" lh="16dp" lg="top|right" gravity="center" />
	</RelativeLayout>
	)xml" );

	if ( !mRoot ) {
		return false;
	}

	setupUI();
	setupProcessTable();
	setupPerformance();
	setStatusExpanded( mConfig->statusExpanded );

	if ( !mCollector ) {
		UIMessageBox* platformMessage = UIMessageBox::New(
			UIMessageBox::OK,
			ui->i18n(
				"eproc_platform_wip_message",
				"eproc is currently a work in progress. This operating system is not implemented "
				"yet." ) );
		platformMessage->setTitle( ui->i18n( "eproc_platform_wip_title", "Work in Progress" ) );
		platformMessage->center();
		platformMessage->showWhenReady();
	}

	// Publish whatever finished during UI initialization. Neither process collection nor PSS
	// accounting may delay the first frame; later results arrive through the refresh tick.
	publishStagedSnapshot();

	setupRefreshTimer();

	return true;
}

void App::restoreWindowState() {
	if ( !mConfig || !mApp || !mApp->getWindow() )
		return;

	EE::Window::Window* window = mApp->getWindow();
	DisplayManager* displayManager = Engine::instance()->getDisplayManager();
	const auto& state = mConfig->windowState;
	if ( state.position != Vector2i( -1, -1 ) && displayManager && state.displayIndex >= 0 &&
		 state.displayIndex < displayManager->getDisplayCount() ) {
		window->setPosition( state.position.x, state.position.y );
	}

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	if ( state.maximized ) {
#if EE_PLATFORM == EE_PLATFORM_LINUX
		mApp->getUI()->runOnMainThread( [window] { window->maximize(); } );
#elif EE_PLATFORM != EE_PLATFORM_MACOS
		window->maximize();
#endif
	}
#endif
}

void App::saveWindowState() {
	if ( !mConfig || !mApp )
		return;

	if ( mTableView && mSortProxy )
		mConfig->processTableState = serializeProcessTableState();
	if ( mProcessModel ) {
		mConfig->filterMode = mProcessModel->getFilter();
		mConfig->treeView = mConfig->filterMode == ProcessModel::AllProcessesInTreeForm;
	}
	mConfig->captureWindowState( mApp->getWindow() );
	if ( !mConfig->save() )
		Log::error( "Could not save eproc window state to %s", mConfig->getConfigPath() );
	else
		mWindowStateSaved = true;
}

void App::savePreferences() {
	if ( !mConfig->save() )
		Log::error( "Could not save eproc settings to %s", mConfig->getConfigPath() );
}

void App::showSettings() {
	if ( mSettingsWindow ) {
		mSettingsWindow->show();
		mSettingsWindow->toFront();
		auto* panel = mSettingsWindow->find<Tools::UISettingsPanel>( "settings_panel_content" );
		panel->runOnMainThread( [panel] { panel->focusSearch(); } );
		return;
	}
	mSettingsWindow = SettingsPanel::create( *this );
	mSettingsWindow->on( Event::OnWindowClose,
						 [this]( const Event* ) { mSettingsWindow = nullptr; } );
}

void App::openFontPicker( bool fallbackFont ) {
	const Uint32 flags = Tools::UIFontPickerDialog::ShowStyle |
						 ( fallbackFont ? 0 : Tools::UIFontPickerDialog::ShowSize );
	auto* dialog = Tools::UIFontPickerDialog::New( flags );
	auto* scene = mApp->getUI();
	dialog->setTitle( scene->i18n( "select_font", "Select Font" ) );
	dialog->setCloseShortcut( KEY_ESCAPE );
	std::string path = fallbackFont ? mConfig->fallbackFontPath : mConfig->uiFontPath;
	if ( path.empty() ) {
		if ( fallbackFont ) {
			const auto& fallbacks = scene->getResourceScope()->getFontService().getFallbackFonts();
			if ( !fallbacks.empty() )
				path = FontTrueType::filePathOf( fallbacks.front().get() );
		} else {
			path = FontTrueType::filePathOf( scene->getUIThemeManager()->getDefaultFont() );
		}
	}
	if ( !path.empty() )
		dialog->setSelectedFont( path );
	if ( !fallbackFont ) {
		auto selection = dialog->getSelection();
		selection.size = static_cast<Uint32>(
			mConfig->uiFontSize > 0
				? mConfig->uiFontSize
				: PixelDensity::pxToDp( scene->getUIThemeManager()->getDefaultFontSize() ) );
		dialog->setSelection( selection );
	}
	dialog->setOnFontPicked( [this, fallbackFont]( const Tools::UIFontSelection& selection ) {
		if ( selection.font.path.empty() )
			return;
		auto* scene = mApp->getUI();
		auto font = FontTrueType::New( fallbackFont ? "eproc-fallback-font" : "eproc-ui-font",
									   *scene->getResourceScope() );
		if ( !font->loadFromFile( selection.font.path ) )
			return;
		if ( fallbackFont ) {
			mConfig->fallbackFontPath = selection.font.path;
			setFallbackFont( std::move( font ) );
		} else {
			mConfig->uiFontPath = selection.font.path;
			mConfig->uiFontSize = selection.size;
			scene->applyDefaultFont( font.get(), PixelDensity::dpToPx( mConfig->uiFontSize ) );
		}
		savePreferences();
	} );
	dialog->center();
	dialog->show();
}

void App::setUIFontSize( Float size ) {
	mConfig->uiFontSize = size;
	mApp->getUI()->applyDefaultFont( nullptr, PixelDensity::dpToPx( size ) );
	savePreferences();
}

void App::setFallbackFont( FontPtr font ) {
	for ( FontService* service : { &defaultResourceScope().getFontService(),
								   &mApp->getUI()->getResourceScope()->getFontService() } ) {
		while ( !service->getFallbackFonts().empty() )
			service->removeFallbackFont( service->getFallbackFonts().back().get() );
		service->addFallbackFont( font );
	}
	mApp->getUI()->invalidateDraw();
}

static nlohmann::json serializeProcessColumns( const UIAbstractTableView& view,
											   size_t columnCount ) {
	nlohmann::json state;
	state["widths"] = view.serializeColumnWidths();
	state["column_order"] = view.getColumnOrder();
	state["hidden_columns"] = nlohmann::json::array();
	for ( size_t column = 0; column < columnCount; ++column ) {
		if ( view.isColumnHidden( column ) )
			state["hidden_columns"].push_back( column );
	}
	return state;
}

static void restoreProcessColumns( UIAbstractTableView& view, const nlohmann::json& state,
								   size_t columnCount ) {
	if ( state.contains( "hidden_columns" ) && state["hidden_columns"].is_array() ) {
		std::vector<bool> hidden( columnCount, false );
		for ( const auto& column : state["hidden_columns"] ) {
			if ( !column.is_number_integer() )
				continue;
			const Int64 index = column.get<Int64>();
			if ( index >= 0 && static_cast<size_t>( index ) < columnCount )
				hidden[static_cast<size_t>( index )] = true;
		}
		std::vector<size_t> visible;
		visible.reserve( columnCount );
		for ( size_t column = 0; column < columnCount; ++column ) {
			if ( !hidden[column] && isProcessColumnSupported( column ) )
				visible.push_back( column );
		}
		// Always leave one column visible, even if a malformed state hides everything.
		if ( !visible.empty() )
			view.setColumnsVisible( visible );
	}
	hideUnsupportedProcessColumns( view );

	if ( state.contains( "column_order" ) && state["column_order"].is_array() &&
		 state["column_order"].size() == columnCount ) {
		std::vector<size_t> order;
		order.reserve( columnCount );
		for ( const auto& column : state["column_order"] ) {
			if ( !column.is_number_integer() || column.get<Int64>() < 0 )
				break;
			order.push_back( static_cast<size_t>( column.get<Int64>() ) );
		}
		if ( order.size() == columnCount )
			view.setColumnOrder( std::move( order ) );
	}

	if ( state.contains( "widths" ) &&
		 isValidWidths( state["widths"], columnCount,
						[&view]( size_t column ) { return view.isColumnHidden( column ); } ) ) {
		// Pixel restoration sets each width separately, so disable automatic sizing first.
		const bool pixelWidths = state["widths"]["mode"] == "pixels";
		if ( pixelWidths )
			view.setAutoColumnsWidth( false );
		if ( !view.unserializeColumnWidths( state["widths"] ) && pixelWidths )
			view.setAutoColumnsWidth( true );
	}
}

std::string App::serializeProcessTableState() const {
	if ( !mTableView || !mSortProxy )
		return {};

	nlohmann::json state = serializeProcessColumns( *mTableView, mSortProxy->columnCount() );
	state["version"] = kProcessTableStateVersion;
	state["sort"]["column"] = mSortProxy->keyColumn();
	state["sort"]["order"] = sortOrderName( mSortProxy->sortOrder() );
	if ( mTreeView ) {
		state["tree"] = serializeProcessColumns( *mTreeView, mTreeModel->columnCount() );
		state["tree"]["sort"]["column"] = mTreeModel->keyColumn();
		state["tree"]["sort"]["order"] = sortOrderName( mTreeModel->sortOrder() );
	}
	return state.dump();
}

static void restoreProcessSort( UIAbstractTableView& view, const nlohmann::json& state,
								size_t columnCount ) {
	if ( !state.contains( "sort" ) || !state["sort"].is_object() )
		return;
	const auto& sort = state["sort"];
	const int column = sort.contains( "column" ) && sort["column"].is_number_integer()
						   ? sort["column"].get<int>()
						   : -1;
	const std::string orderName = sort.contains( "order" ) && sort["order"].is_string()
									  ? sort["order"].get<std::string>()
									  : "none";
	SortOrder order = SortOrder::None;
	Model* model = view.getModel();
	if ( model && column >= 0 && static_cast<size_t>( column ) < columnCount &&
		 isProcessColumnSupported( static_cast<size_t>( column ) ) &&
		 parseSortOrder( orderName, order ) && order != SortOrder::None &&
		 model->isColumnSortable( column ) )
		view.sortByColumn( static_cast<size_t>( column ), order );
}

void App::restoreProcessTableState() {
	if ( !mConfig || mConfig->processTableState.empty() || !mTableView || !mSortProxy )
		return;

	nlohmann::json state = parse( mConfig->processTableState );
	if ( state.is_null() )
		return;

	const size_t columnCount = mSortProxy->columnCount();
	if ( !state.contains( "widths" ) ||
		 !isValidWidths( state["widths"], columnCount, [this]( size_t column ) {
			 return mTableView->isColumnHidden( column );
		 } ) )
		return;

	restoreProcessColumns( *mTableView, state, columnCount );
	restoreProcessSort( *mTableView, state, columnCount );

	if ( mTreeView && state.contains( "tree" ) && state["tree"].is_object() ) {
		restoreProcessColumns( *mTreeView, state["tree"], columnCount );
		restoreProcessSort( *mTreeView, state["tree"], columnCount );
	}
}

bool App::closeWindow( EE::Window::Window* ) {
	saveWindowState();
	return true;
}

void App::setupUI() {
	mTabWidget = mRoot->find<UITabWidget>( "tab_widget" );
	auto* settingsBtn = mRoot->find<UIWidget>( "settings" );
	mEndProcessBtn = mRoot->find<UIPushButton>( "end_process_btn" );
	mSearchInput = mRoot->find<UITextInput>( "search_input" );
	mFilterDropdown = mRoot->find<UIDropDownModelList>( "filter_dropdown" );
	mTableView = mRoot->find<UITableView>( "process_table" );
	mTreeView = mRoot->find<UITreeView>( "process_tree" );
	static_cast<ProcessTableView*>( mTableView )->setSearchInput( mSearchInput );
	static_cast<ProcessTreeView*>( mTreeView )->setSearchInput( mSearchInput );
	mStatusText = mRoot->find<UITextView>( "process_count" );
	mCpuText = mRoot->find<UITextView>( "cpu_text" );
	mMemText = mRoot->find<UITextView>( "mem_text" );
	mSwapText = mRoot->find<UITextView>( "swap_text" );
	mStatusToggle = mRoot->find<UIImage>( "status_toggle" );
	mStatusToggle->onClick( [this]( const MouseEvent* ) {
		setStatusExpanded( !mConfig->statusExpanded );
		savePreferences();
	} );

	auto* ui = mApp->getUI();
	ui->setKeyBindingCommand( "next-tab", [this] { mTabWidget->focusNextTab(); } );
	ui->setKeyBindingCommand( "previous-tab", [this] { mTabWidget->focusPreviousTab(); } );
	const auto selectTab = [this]( Uint32 index ) {
		if ( mTabWidget->getTabSelectedIndex() != index )
			mTabWidget->setTabSelected( index );
	};
	ui->setKeyBindingCommand( "switch-to-tab-1", [selectTab] { selectTab( 0 ); } );
	ui->setKeyBindingCommand( "switch-to-tab-2", [selectTab] { selectTab( 1 ); } );
	ui->addKeyBindingString( "mod+tab", "next-tab" );
	ui->addKeyBindingString( "mod+shift+tab", "previous-tab" );
	ui->addKeyBindingString( "mod+1", "switch-to-tab-1" );
	ui->addKeyBindingString( "mod+2", "switch-to-tab-2" );
	mRoot->find<UITab>( "tab_process_table" )
		->setText( ui->i18n( "eproc_process_table_tab", "Process Table" ) );
	mRoot->find<UITab>( "tab_performance" )
		->setText( ui->i18n( "eproc_performance_tab", "Performance" ) );
	mEndProcessBtn->setText( endProcessLabel( ui, 0 ) );
	mEndProcessBtn->setIcon(
		ui->findIconDrawable( "indeterminate-circle", PixelDensity::dpToPxI( 16 ) ) );
	mSearchInput->setHint( ui->i18n( "eproc_quick_search_hint", "Quick search" ) );
	mStatusText->setText( ui->i18n( "eproc_process_count", "0 processes" ) );
	mCpuText->setText( ui->i18n( "eproc_cpu_status", "CPU: 0%" ) );
	mMemText->setText( ui->i18n( "eproc_memory_status", "Memory: 0 / 0" ) );
	mSwapText->setText( ui->i18n( "eproc_swap_status", "Swap: 0 / 0" ) );

	// Tabs are declared in the XML layout via Tab elements with owns= attributes.
	for ( size_t index = 0; index < mTabFocus.size(); ++index ) {
		auto* content = mTabWidget->getTab( index )->getOwnedWidget();
		mTabFocus[index].focusConnection =
			content->connect( Event::OnFocusWithin, [this, index]( const Event* event ) {
				auto* focused = mApp->getUI()->getEventDispatcher()->getFocusNode();
				// Tab selection briefly focuses the container; preserve its last focused child.
				if ( mTabFocusRestorePending || !focused || focused == event->getNode() ||
					 !focused->isWidget() || !event->getNode()->isParentOf( focused ) )
					return;
				auto& state = mTabFocus[index];
				if ( state.node == focused && state.closeConnection )
					return;
				state.closeConnection =
					focused->connect( Event::OnClose, [this, index]( const Event* ) {
						mTabFocus[index].node = nullptr;
					} );
				state.node = focused;
			} );
	}
	mTabSelectedConnection = mTabWidget->connect( Event::OnTabSelected, [this]( const Event* ) {
		// Mouse-down and Shift+Tab processing can move focus again after selection finishes.
		if ( mTabFocusRestorePending )
			return;
		mTabFocusRestorePending = true;
		mTabWidget->runOnMainThread( [this] { restoreTabFocus(); } );
	} );

	mFilterDropdown->getListView()->setIconSize( PixelDensity::dpToPxI( 16 ) );
	mFilterDropdown->setModel( std::make_shared<ProcessFilterModel>(
		ui, mCollector && GuiWindowTracker::supportsProgramsOnly() ) );
	mFilterDropdown->getListView()->setSelection( mFilterDropdown->getModel()->index( 0, 0 ) );

	// Connect events
	settingsBtn->on( Event::MouseClick, [this]( const Event* ) { showSettings(); } );
	if ( mEndProcessBtn )
		mEndProcessBtn->onClick( [this]( const MouseEvent* ) { onEndProcess(); } );

	if ( mSearchInput ) {
		mSearchInput->on( Event::OnTextChanged, [this]( const Event* ) { onSearchChanged(); } );
		mSearchInput->on( Event::KeyDown, [this]( const Event* event ) {
			const KeyEvent* key = event->asKeyEvent();
			if ( key->getKeyCode() != KEY_DOWN || key->getSanitizedMod() != KEYMOD_NONE )
				return;
			focusFirstProcessRow( activeProcessView() );
		} );
	}

	if ( mFilterDropdown )
		mFilterDropdown->on( Event::OnItemSelected, [this]( const Event* ) { onFilterChanged(); } );

	mApp->getUI()->on( Event::KeyUp, [this]( const Event* event ) {
		if ( event->asKeyEvent()->getKeyCode() == KEY_F11 ) {
			UIWidgetInspector::create( mApp->getUI() );
		}
	} );

	mSearchInput->setFocus();
}

void App::restoreTabFocus() {
	mTabFocusRestorePending = false;
	const auto index = mTabWidget->getTabSelectedIndex();
	if ( index >= mTabFocus.size() )
		return;
	auto* tab = mTabWidget->getTabSelected();
	auto* content = tab->getOwnedWidget();
	const auto& state = mTabFocus[index];
	// Connection expiry also protects against widgets deleted without a close notification.
	auto* focused = state.closeConnection ? state.node : nullptr;
	if ( focused && content->isParentOf( focused ) ) {
		for ( auto* ancestor = focused; ancestor; ancestor = ancestor->getParent() ) {
			if ( !ancestor->isVisible() || !ancestor->isEnabled() || ancestor->isClosing() ) {
				focused = nullptr;
				break;
			}
			if ( ancestor == content )
				break;
		}
	} else {
		focused = nullptr;
	}
	if ( !focused )
		focused = tab->getId() == "tab_process_table" ? mSearchInput : content;
	focused->setFocus();
}

void App::setStatusExpanded( bool expanded ) {
	mConfig->statusExpanded = expanded;
	mStatusToggle->setDrawable( mApp->getUI()->findIconDrawable(
		expanded ? "arrow-down-s" : "arrow-up-s", PixelDensity::dpToPxI( 20 ) ) );
	mStatusToggle->setTooltipText( mApp->getUI()->i18n(
		expanded ? "eproc_collapse_system_details" : "eproc_expand_system_details",
		expanded ? "Collapse system details" : "Expand system details" ) );
	if ( !expanded ) {
		if ( mStatusDetails ) {
			// Move focus out of the panel before its queued destruction.
			mStatusToggle->setFocus();
			mStatusDetails->setVisible( false );
			mStatusDetails->close();
			mStatusDetails = nullptr;
			for ( auto& metric : mPerformanceMetrics )
				metric.status = {};
		}
		return;
	}
	if ( !mStatusDetails ) {
		auto* statusBar = mRoot->find<UIWidget>( "status_bar" );
		mStatusDetails = mApp->getUI()->loadLayoutFromString(
			R"xml(<hbox id="status_details" lw="mp" lh="wc" padding="6dp" />)xml",
			statusBar->getParent() );
		mStatusDetails->toPosition( statusBar->getNodeIndex() );
	}
	updateStatusDetails();
}

void App::updateStatusDetails() {
	if ( !mStatusDetails )
		return;
	for ( size_t i = 0; i < mPerformanceMetrics.size(); ++i ) {
		auto& performance = mPerformanceMetrics[i];
		auto& metric = performance.status;
		if ( !performance.available ) {
			if ( metric.card )
				metric.card->setVisible( false );
			continue;
		}
		if ( !metric.card ) {
			metric.card = mApp->getUI()->loadLayoutFromString(
				R"xml(<vbox class="eproc-performance-card" lw="0" lw8="1" lh="wc" padding="6dp" margin-right="4dp">
					<hbox lw="mp" lh="wc" margin-bottom="4dp">
						<TextView id="title" lw="0" lw8="1" lh="wc" />
						<TextView id="value" lw="wc" lh="wc" />
					</hbox>
					<Chart id="chart" class="eproc-performance-preview" lw="mp" lh="64dp" />
					<TextView id="detail" class="eproc-performance-muted" lw="mp" lh="wc"
						margin-top="4dp" text-overflow="ellipsis" clip="content-box" />
				</vbox>)xml",
				mStatusDetails );
			// Keep CPU / memory / GPU / network order when a metric first appears later.
			Uint32 position = 0;
			for ( size_t preceding = 0; preceding < i; ++preceding )
				position += mPerformanceMetrics[preceding].status.card != nullptr;
			metric.card->toPosition( position );
			metric.card->find<UITextView>( "title" )->setText( performance.name );
			metric.value = metric.card->find<UITextView>( "value" );
			metric.detail = metric.card->find<UITextView>( "detail" );
			metric.chart = metric.card->find<UIChart>( "chart" );
			// Share history and series without allocating another sample buffer.
			// Chart viewports and styling remain local to this panel.
			metric.chart->setModel( mPerformanceMetrics[i].preview->sharedModel() );
			metric.chart->setChartStyle( mPerformanceMetrics[i].preview->chartStyle() );
			if ( performance.type != PerformanceMetricType::Network )
				metric.chart->setAxisRange( metric.chart->yAxis(), { 0.0, 100.0 } );
		}
		metric.card->setVisible( true );
		metric.card->find<UITextView>( "title" )->setText( performance.name );
		metric.value->setText( mPerformanceMetrics[i].value->getText() );
		String detail;
		const auto& sys = mProcessModel->getSystemInfo();
		if ( i == 0 ) {
			detail = String::format(
				mApp->getUI()
					->i18n( "eproc_cpu_compact_details", "%d logical processors\n%zu processes" )
					.toUtf8(),
				sys.cpuCount, mPerformanceProcessCount );
		} else if ( i == 1 ) {
			detail = String::format(
				mApp->getUI()
					->i18n( "eproc_memory_compact_details", "In use  %s\nTotal  %s" )
					.toUtf8(),
				formatKiBIEC( sys.getUsedMemoryKB() ).c_str(),
				formatKiBIEC( sys.totalMemory ).c_str() );
		} else {
			detail = mPerformanceMetrics[i].detail;
			String::replaceAll( detail, "    ", "\n" );
		}
		metric.detail->setText( detail );
		metric.card->setTooltipText( mPerformanceMetrics[i].summary );
		const double now = mPerformanceClock.getElapsedTime().asSeconds();
		metric.chart->setAxisRange( metric.chart->xAxis(),
									{ now - kPerformanceVisibleSeconds, now } );
	}
	mStatusDetails->setVisible(
		std::any_of( mPerformanceMetrics.begin(), mPerformanceMetrics.end(),
					 []( const PerformanceMetric& metric ) { return metric.available; } ) );
}

void App::setupPerformance() {
	const Color gridColor =
		Color( themeColor( mApp->getUI(), "--separator", Color( 100, 113, 124 ) ), 45 );
	mPerformanceDetailChart = mRoot->find<UIChart>( "perf_detail_chart" );
	mPerformanceTitle = mRoot->find<UITextView>( "perf_title" );
	mPerformanceSummary = mRoot->find<UITextView>( "perf_summary" );
	mPerformanceDetail = mRoot->find<UITextView>( "perf_detail" );
	mCoreChartScroll = mRoot->find<UIWidget>( "perf_cores_scroll" );
	mCoreChartStack = mRoot->find<UIWidget>( "perf_cores_stack" );
	mCpuModeControls = mRoot->find<UIWidget>( "perf_cpu_mode" );
	mOverallButton = mRoot->find<UISelectButton>( "perf_overall" );
	mPerCoreButton = mRoot->find<UISelectButton>( "perf_per_core" );
	mOverallButton->setText( mApp->getUI()->i18n( "eproc_overall", "Overall" ) );
	mPerCoreButton->setText( mApp->getUI()->i18n( "eproc_per_core", "Per core" ) );
	mOverallButton->onClick( [this]( const MouseEvent* ) { setPerCoreView( false ); } );
	mPerCoreButton->onClick( [this]( const MouseEvent* ) { setPerCoreView( true ); } );

	ChartStyle detailStyle = mPerformanceDetailChart->chartStyle();
	detailStyle.verticalGrid.mode = ChartGridMode::ScreenInterval;
	detailStyle.verticalGrid.spacing = 64.0;
	detailStyle.horizontalGrid.mode = ChartGridMode::AxisTicks;
	detailStyle.verticalGrid.color = gridColor;
	detailStyle.horizontalGrid.color = gridColor;
	detailStyle.leftMargin = 68.f;
	detailStyle.bottomMargin = 28.f;
	detailStyle.minimumAxisMargin = 46.f;
	mPerformanceDetailChart->setChartStyle( detailStyle );

	mPerformanceMetrics.push_back( createPerformanceMetric(
		PerformanceMetricType::Cpu, performanceMetricName( mApp->getUI(), 0 ) ) );
	mPerformanceMetrics.push_back( createPerformanceMetric(
		PerformanceMetricType::Memory, performanceMetricName( mApp->getUI(), 1 ) ) );
	mPerformanceMetrics.push_back(
		createPerformanceMetric( PerformanceMetricType::Gpu,
								 mApp->getUI()->i18n( "eproc_gpu_all", "GPU (all adapters)" ) ) );
	mPerformanceMetrics.push_back( createPerformanceMetric(
		PerformanceMetricType::Network, performanceMetricName( mApp->getUI(), 3 ) ) );
	auto* performanceLayout = mRoot->find<PerformanceLayout>( "performance_area" );
	performanceLayout->setCommand( "previous-performance-metric", [this] {
		if ( mSelectedPerformanceMetric > 0 )
			selectPerformanceMetric( mSelectedPerformanceMetric - 1 );
	} );
	performanceLayout->setCommand( "next-performance-metric", [this] {
		if ( mSelectedPerformanceMetric + 1 < mPerformanceMetrics.size() )
			selectPerformanceMetric( mSelectedPerformanceMetric + 1 );
	} );
	performanceLayout->getKeyBindings().addKeybindString( "up", "previous-performance-metric" );
	performanceLayout->getKeyBindings().addKeybindString( "down", "next-performance-metric" );
	selectPerformanceMetric( 0 );
}

App::PerformanceMetric App::createPerformanceMetric( PerformanceMetricType type, const String& name,
													 std::string id ) {
	PerformanceMetric metric;
	metric.type = type;
	metric.name = name;
	metric.gpuId = std::move( id );
	metric.card = mApp->getUI()->loadLayoutFromString(
		R"xml(<hbox class="eproc-performance-card" lw="mp" lh="72dp" padding="5dp" margin-bottom="6dp">
			<Chart id="preview" class="eproc-performance-preview" lw="80dp" lh="mp" margin-right="8dp" />
			<vbox lw="0" lw8="1" lh="mp">
				<TextView id="title" lw="mp" lh="wc" />
				<TextView id="model" class="eproc-performance-muted" lw="mp" lh="wc" text-overflow="ellipsis" clip="content-box" visible="false" />
				<TextView id="value" lw="mp" lh="wc" />
			</vbox>
		</hbox>)xml",
		mRoot->find<UIWidget>( "perf_cards" ) );
	metric.preview = metric.card->find<UIChart>( "preview" );
	metric.value = metric.card->find<UITextView>( "value" );
	metric.title = metric.card->find<UITextView>( "title" );
	metric.model = metric.card->find<UITextView>( "model" );
	metric.title->setText( name );
	const char* colorName = type == PerformanceMetricType::Cpu		? "--primary"
							: type == PerformanceMetricType::Memory ? "--theme-warning"
							: type == PerformanceMetricType::Gpu	? "--theme-success"
																	: "--font-highlight";
	const Color fallback = type == PerformanceMetricType::Cpu	   ? Color( 49, 178, 224 )
						   : type == PerformanceMetricType::Memory ? Color( 190, 151, 226 )
						   : type == PerformanceMetricType::Gpu	   ? Color( 119, 203, 135 )
																   : Color( 91, 196, 223 );
	const Color color = themeColor( mApp->getUI(), colorName, fallback );
	metric.primary = std::make_shared<RingXYDataSource>( kPerformanceHistorySamples );
	auto& line = metric.preview->addLineSeries(
		type == PerformanceMetricType::Gpu ? mApp->getUI()->i18n( "eproc_gpu_usage", "Usage" )
										   : name );
	line.setDataSource( metric.primary );
	line.setColor( color );
	line.setFilled( true );
	metric.preview->xAxis().setFormatter(
		[this]( double value, double ) { return formatPerformanceTime( value ); } );
	if ( type == PerformanceMetricType::Network ) {
		metric.preview->yAxis().setFormatter( []( double value, double ) {
			if ( !std::isfinite( value ) || value <= 0 )
				return String( "0 B/s" );
			return String( formatPerformanceRate( static_cast<Int64>(
				std::min( value, static_cast<double>( std::numeric_limits<Int64>::max() ) ) ) ) );
		} );
	} else {
		metric.preview->yAxis().setFormatter(
			[]( double value, double ) { return String::format( "%.0f%%", value ); } );
	}
	if ( type == PerformanceMetricType::Network ) {
		metric.secondary = std::make_shared<RingXYDataSource>( kPerformanceHistorySamples );
		auto& upload =
			metric.preview->addLineSeries( mApp->getUI()->i18n( "eproc_upload", "Upload" ) );
		upload.setDataSource( metric.secondary );
		upload.setColor( themeColor( mApp->getUI(), "--theme-error", Color( 236, 115, 103 ) ) );
		upload.setFilled( true );
	}
	ChartStyle smallStyle = metric.preview->chartStyle();
	smallStyle.leftMargin = smallStyle.rightMargin = smallStyle.topMargin =
		smallStyle.bottomMargin = smallStyle.minimumAxisMargin = 2.f;
	smallStyle.tickLength = 0.f;
	smallStyle.showTickLabels = false;
	smallStyle.seriesWidthScale = 0.5f;
	smallStyle.axisColor = Color( 0, 0, 0, 0 );
	smallStyle.tickColor = Color( 0, 0, 0, 0 );
	smallStyle.tickLabelColor = Color( 0, 0, 0, 0 );
	metric.preview->setChartStyle( smallStyle );
	if ( type != PerformanceMetricType::Network )
		metric.preview->setAxisRange( metric.preview->yAxis(), { 0.0, 100.0 } );
	metric.preview->setAxisRange( metric.preview->xAxis(), { -kPerformanceVisibleSeconds, 0.0 } );
	// The chart and text are display-only. Let the card receive clicks anywhere inside it.
	for ( Node* child = metric.card->getFirstChild(); child; child = child->getNextNode() )
		child->writeNodeFlag( NODE_FLAG_OVER_FIND_ALLOWED, 0 );
	metric.card->onClick( [this, card = metric.card]( const MouseEvent* ) {
		for ( size_t i = 0; i < mPerformanceMetrics.size(); ++i ) {
			if ( mPerformanceMetrics[i].card == card ) {
				selectPerformanceMetric( i );
				break;
			}
		}
	} );
	metric.value->setText( mApp->getUI()->i18n( "eproc_unavailable", "Unavailable" ) );
	return metric;
}

void App::reconcileGpuMetrics( const std::vector<GpuInfo>& gpus ) {
	const size_t count = std::max<size_t>( 1, gpus.size() );
	bool changed = mPerformanceMetrics.size() != count + 3;
	for ( size_t i = 0; !changed && i < count; ++i ) {
		const std::string_view id = gpus.empty() ? std::string_view{} : gpus[i].id;
		changed = mPerformanceMetrics[i + 2].gpuId != id;
	}
	if ( !changed )
		return;

	UIWidget* selected = mPerformanceMetrics[mSelectedPerformanceMetric].card;
	std::vector<PerformanceMetric> metrics;
	metrics.reserve( count + 3 );
	auto take = [&]( PerformanceMetric& metric ) {
		metrics.push_back( std::move( metric ) );
		metric = {};
	};
	take( mPerformanceMetrics[0] );
	take( mPerformanceMetrics[1] );
	for ( size_t i = 0; i < count; ++i ) {
		const std::string_view id = gpus.empty() ? std::string_view{} : gpus[i].id;
		auto existing = std::find_if(
			mPerformanceMetrics.begin() + 2, mPerformanceMetrics.end() - 1,
			[&]( const PerformanceMetric& metric ) { return metric.card && metric.gpuId == id; } );
		if ( existing != mPerformanceMetrics.end() - 1 )
			take( *existing );
		else
			metrics.push_back(
				createPerformanceMetric( PerformanceMetricType::Gpu, {}, std::string{ id } ) );
	}
	take( mPerformanceMetrics.back() );
	for ( auto& metric : mPerformanceMetrics ) {
		if ( metric.card )
			metric.card->close();
		if ( metric.status.card )
			metric.status.card->close();
	}
	mPerformanceMetrics = std::move( metrics );
	mSelectedPerformanceMetric = 0;
	for ( size_t i = 0; i < mPerformanceMetrics.size(); ++i ) {
		auto& metric = mPerformanceMetrics[i];
		metric.card->toPosition( i );
		if ( metric.status.card )
			metric.status.card->toPosition( i );
		if ( metric.card == selected )
			mSelectedPerformanceMetric = i;
	}
	selectPerformanceMetric( mSelectedPerformanceMetric );
}

String App::formatPerformanceTime( double value ) const {
	const double elapsed = mPerformanceClock.getElapsedTime().asSeconds() - value;
	if ( elapsed < 2.0 )
		return mApp->getUI()->i18n( "eproc_now", "Now" );
	const int seconds = static_cast<int>( std::round( std::max( 0.0, elapsed ) ) );
	return String::format( "-%d:%02d", seconds / 60, seconds % 60 );
}

void App::selectPerformanceMetric( size_t metric ) {
	if ( metric >= mPerformanceMetrics.size() )
		return;
	mSelectedPerformanceMetric = metric;
	for ( size_t i = 0; i < mPerformanceMetrics.size(); ++i ) {
		auto* card = mPerformanceMetrics[i].card;
		if ( i == metric )
			card->addClass( "eproc-performance-card-selected" );
		else
			card->removeClass( "eproc-performance-card-selected" );
	}
	mPerformanceTitle->setText( mPerformanceMetrics[metric].name );
	mPerformanceSummary->setText( mPerformanceMetrics[metric].summary );
	mPerformanceDetail->setText( mPerformanceMetrics[metric].detail );
	mCpuModeControls->setVisible( metric == 0 && !mCoreHistory.empty() );
	mPerformanceDetailChart->setModel( mPerformanceMetrics[metric].preview->sharedModel() );
	if ( mPerformanceMetrics[metric].type != PerformanceMetricType::Network )
		mPerformanceDetailChart->setAxisRange( mPerformanceDetailChart->yAxis(), { 0.0, 100.0 } );
	const double now = mPerformanceClock.getElapsedTime().asSeconds();
	mPerformanceDetailChart->setAxisRange( mPerformanceDetailChart->xAxis(),
										   { now - kPerformanceVisibleSeconds, now } );
	mPerformanceDetailChart->setVisible( metric != 0 || !mPerCoreView );
	mCoreChartScroll->setVisible( metric == 0 && mPerCoreView );
}

void App::setPerCoreView( bool perCore ) {
	mPerCoreView = perCore && !mCoreHistory.empty();
	mConfig->performancePerCore = mPerCoreView;
	mOverallButton->setSelected( !mPerCoreView );
	mPerCoreButton->setSelected( mPerCoreView );
	if ( mPerCoreView && mCoreCharts.size() != mCoreHistory.size() )
		rebuildCoreCharts( mCoreHistory.size() );
	mPerformanceDetailChart->setVisible( !mPerCoreView );
	mCoreChartScroll->setVisible( mPerCoreView );
}

void App::rebuildCoreCharts( size_t count ) {
	mCoreChartStack->closeAllChildren();
	mCoreCharts.clear();
	mCoreLabels.clear();
	for ( size_t core = 0; core < count; ++core ) {
		auto* panel = mApp->getUI()->loadLayoutFromString(
			"<RelativeLayout lw=\"184dp\" lh=\"112dp\" margin-right=\"6dp\" "
			"margin-bottom=\"6dp\"><Chart id=\"core_chart\" lw=\"mp\" "
			"lh=\"mp\" /><TextView id=\"core_title\" lw=\"wc\" lh=\"wc\" "
			"lg=\"top|left\" margin-left=\"5dp\" margin-top=\"4dp\" />"
			"</RelativeLayout>",
			mCoreChartStack );
		auto* label = panel->find<UITextView>( "core_title" );
		const String coreName =
			String::format( mApp->getUI()->i18n( "eproc_cpu_core", "CPU %zu" ).toUtf8(), core );
		label->setText( coreName );
		label->writeNodeFlag( NODE_FLAG_OVER_FIND_ALLOWED, 0 );
		mCoreLabels.push_back( label );
		auto* chart = panel->find<UIChart>( "core_chart" );
		chart->addClass( "eproc-performance-chart" );
		auto& line = chart->addLineSeries( coreName );
		line.setDataSource( mCoreHistory[core] );
		line.setColor( themeColor( mApp->getUI(), "--primary", Color( 49, 178, 224 ) ) );
		line.setFilled( true );
		chart->xAxis().setFormatter( []( double, double ) { return String(); } );
		chart->yAxis().setFormatter( []( double, double ) { return String(); } );
		ChartStyle style = chart->chartStyle();
		style.leftMargin = 0.f;
		style.rightMargin = 0.f;
		style.topMargin = 0.f;
		style.bottomMargin = 0.f;
		style.minimumAxisMargin = 0.f;
		style.tickLength = 0.f;
		style.showTickLabels = false;
		style.axisColor = Color( 0, 0, 0, 0 );
		style.tickColor = Color( 0, 0, 0, 0 );
		style.tickLabelColor = Color( 0, 0, 0, 0 );
		style.verticalGrid.mode = ChartGridMode::ScreenInterval;
		style.verticalGrid.spacing = 24.0;
		style.verticalGrid.color =
			Color( themeColor( mApp->getUI(), "--separator", Color( 100, 113, 124 ) ), 35 );
		style.horizontalGrid.mode = ChartGridMode::DataInterval;
		style.horizontalGrid.spacing = 25.0;
		style.horizontalGrid.color =
			Color( themeColor( mApp->getUI(), "--separator", Color( 100, 113, 124 ) ), 35 );
		chart->setChartStyle( style );
		chart->setAxisRange( chart->yAxis(), { 0.0, 100.0 } );
		const double now = mPerformanceClock.getElapsedTime().asSeconds();
		chart->setAxisRange( chart->xAxis(), { now - kPerformanceVisibleSeconds, now } );
		mCoreCharts.push_back( chart );
	}
}

void App::updateProcessNetworkStatus( ProcessNetworkStatus status ) {
	if ( status == mLastNetworkStatus )
		return;
	mLastNetworkStatus = status;
	auto* ui = mApp->getUI();
	switch ( status ) {
		case ProcessNetworkStatus::Starting:
			mProcessNetworkDetails = ui->i18n( "eproc_process_network_starting",
											   "Per-process network monitoring is starting." );
			break;
		case ProcessNetworkStatus::Available:
			mProcessNetworkDetails =
				ui->i18n( "eproc_process_network_available",
						  "Per-process TCP/UDP send and receive monitoring is active." );
			break;
		case ProcessNetworkStatus::AccessDenied:
			mProcessNetworkDetails = ui->i18n(
				"eproc_process_network_access_denied",
				"Windows denied per-process network monitoring. Check the account's tracing "
				"permissions or run with administrator access. Retrying automatically." );
			break;
		case ProcessNetworkStatus::Unavailable:
			mProcessNetworkDetails = ui->i18n(
				"eproc_process_network_unavailable",
				"Per-process network monitoring is unavailable. Retrying automatically." );
			break;
		case ProcessNetworkStatus::DataLost:
			mProcessNetworkDetails =
				ui->i18n( "eproc_process_network_data_lost",
						  "Per-process network data was incomplete during this interval. "
						  "The next complete sample will resume monitoring." );
			break;
		default:
			mProcessNetworkDetails.clear();
			break;
	}
	// Header tooltips change only with monitoring state, never on every row or render tick.
	for ( auto* view : { static_cast<UIAbstractTableView*>( mTableView ),
						 static_cast<UIAbstractTableView*>( mTreeView ) } ) {
		if ( !view )
			continue;
		for ( size_t column : { ProcessModel::ColDownload, ProcessModel::ColUpload } ) {
			if ( auto* header = view->getHeaderColumn( column ) ) {
				String text = processColumnTooltip( ui, column );
				if ( !mProcessNetworkDetails.empty() )
					text += "\n" + mProcessNetworkDetails;
				header->setTooltipText( text );
			}
		}
	}
}

void App::updatePerformance( const SystemInfo& sysInfo,
							 const std::vector<ProcessInfo>& processes ) {
	mPerformanceProcessCount = processes.size();
	updateProcessNetworkStatus( sysInfo.processNetworkStatus );
	auto* ui = mApp->getUI();
	const double now = mPerformanceClock.getElapsedTime().asSeconds();
	const double memoryPercent =
		sysInfo.totalMemory > 0 ? 100.0 * sysInfo.getUsedMemoryKB() / sysInfo.totalMemory : 0.0;
	reconcileGpuMetrics( sysInfo.gpus );
	auto& network = mPerformanceMetrics.back();
	Int64 download = 0, upload = 0;
	bool hasNetwork = false;
	for ( const auto& process : processes ) {
		if ( process.netDownload >= 0 ) {
			download += process.netDownload;
			hasNetwork = true;
		}
		if ( process.netUpload >= 0 ) {
			upload += process.netUpload;
			hasNetwork = true;
		}
	}
	const bool systemNetwork = sysInfo.networkDownload >= 0 && sysInfo.networkUpload >= 0;
	if ( systemNetwork ) {
		download = sysInfo.networkDownload;
		upload = sysInfo.networkUpload;
		hasNetwork = true;
	}
	mPerformanceMetrics[0].available = sysInfo.totalMemory > 0 && std::isfinite( sysInfo.cpuUsage );
	mPerformanceMetrics[1].available = sysInfo.totalMemory > 0;
	network.available = hasNetwork;
	mPerformanceMetrics[0].primary->append( { now, sysInfo.cpuUsage } );
	mPerformanceMetrics[1].primary->append( { now, memoryPercent } );
	if ( hasNetwork ) {
		network.primary->append( { now, static_cast<double>( download ) } );
		network.secondary->append( { now, static_cast<double>( upload ) } );
	}
	mPerformanceMetrics[0].value->setText( String::format( "%.1f%%", sysInfo.cpuUsage ) );
	mPerformanceMetrics[1].value->setText( String::format( "%.1f%%", memoryPercent ) );
	network.value->setText(
		hasNetwork ? String::format( ui->i18n( "eproc_network_value", "%s down" ).toUtf8(),
									 formatPerformanceRate( download ).c_str() )
				   : ui->i18n( "eproc_unavailable", "Unavailable" ).toUtf8() );

	for ( size_t i = 2; i + 1 < mPerformanceMetrics.size(); ++i ) {
		auto& metric = mPerformanceMetrics[i];
		GpuInfo fallback;
		if ( sysInfo.gpus.empty() ) {
			fallback.usage = sysInfo.gpuUsage;
			fallback.memory = sysInfo.gpuMemory;
			fallback.usageTracked = fallback.usage < 0;
			fallback.memoryTracked = fallback.memory < 0;
			for ( const auto& process : processes ) {
				if ( fallback.usageTracked && process.gpuUsage >= 0 )
					fallback.usage =
						std::min( 100, std::max( fallback.usage, 0 ) + process.gpuUsage );
				if ( fallback.memoryTracked && process.gpuMemory >= 0 )
					fallback.memory = std::max<Int64>( fallback.memory, 0 ) + process.gpuMemory;
			}
		}
		const auto& gpu = sysInfo.gpus.empty() ? fallback : sysInfo.gpus[i - 2];
		metric.name =
			sysInfo.gpus.empty()
				? ui->i18n( "eproc_gpu_all", "GPU (all adapters)" ).toUtf8()
				: String::format( ui->i18n( "eproc_gpu_number", "GPU %zu" ).toUtf8(), i - 2 );
		metric.title->setText( metric.name );
		metric.model->setText( gpu.name );
		metric.model->setVisible( !gpu.name.empty() );
		metric.card->setTooltipText( gpu.name.empty() ? gpu.id : gpu.name + "\n" + gpu.id );
		metric.available = !sysInfo.gpus.empty() || gpu.usage >= 0 || gpu.memory >= 0;
		if ( gpu.usage >= 0 ) {
			metric.primary->append( { now, static_cast<double>( gpu.usage ) } );
			metric.value->setText( String::format(
				ui->i18n( gpu.usageTracked ? "eproc_gpu_tracked_value" : "eproc_gpu_system_value",
						  gpu.usageTracked ? "%d%% tracked" : "%d%% system" )
					.toUtf8(),
				gpu.usage ) );
		} else {
			metric.value->setText( ui->i18n( "eproc_unavailable", "Unavailable" ) );
		}
		metric.summary = gpu.name.empty() ? metric.name : String( gpu.name );
		const String usage = gpu.usage >= 0
								 ? String::format( "%d%%", gpu.usage )
								 : ui->i18n( "eproc_unavailable", "Unavailable" ).toUtf8();
		std::string memory = gpu.memory >= 0
								 ? formatKiBIEC( gpu.memory )
								 : ui->i18n( "eproc_unavailable", "Unavailable" ).toUtf8();
		if ( gpu.totalMemory >= 0 )
			memory += " / " + formatKiBIEC( gpu.totalMemory );
		metric.detail = String::format(
			"%s  %s    %s  %s",
			ui->i18n( gpu.usageTracked ? "eproc_gpu_tracked_usage" : "eproc_gpu_usage",
					  gpu.usageTracked ? "Tracked usage" : "Usage" )
				.toUtf8()
				.c_str(),
			usage.toUtf8().c_str(),
			ui->i18n( gpu.memoryTracked ? "eproc_gpu_tracked_memory" : "eproc_gpu_memory",
					  gpu.memoryTracked ? "Tracked GPU memory" : "GPU memory" )
				.toUtf8()
				.c_str(),
			memory.c_str() );
	}

	if ( mCoreHistory.size() < sysInfo.coreCpuUsage.size() ) {
		mCoreHistory.reserve( sysInfo.coreCpuUsage.size() );
		while ( mCoreHistory.size() < sysInfo.coreCpuUsage.size() )
			mCoreHistory.push_back(
				std::make_shared<RingXYDataSource>( kPerformanceHistorySamples ) );
	}
	for ( size_t i = 0; i < sysInfo.coreCpuUsage.size(); ++i )
		mCoreHistory[i]->append( { now, sysInfo.coreCpuUsage[i] } );
	if ( mConfig->performancePerCore && !mPerCoreView && !mCoreHistory.empty() )
		setPerCoreView( true );
	for ( auto& metric : mPerformanceMetrics )
		metric.preview->setAxisRange( metric.preview->xAxis(),
									  { now - kPerformanceVisibleSeconds, now } );
	mPerformanceDetailChart->setAxisRange( mPerformanceDetailChart->xAxis(),
										   { now - kPerformanceVisibleSeconds, now } );
	for ( auto* chart : mCoreCharts )
		chart->setAxisRange( chart->xAxis(), { now - kPerformanceVisibleSeconds, now } );
	mCpuModeControls->setVisible( mSelectedPerformanceMetric == 0 && !mCoreHistory.empty() );
	if ( mPerCoreView && mCoreCharts.size() != mCoreHistory.size() )
		rebuildCoreCharts( mCoreHistory.size() );
	for ( size_t i = 0; i < mCoreLabels.size() && i < sysInfo.coreCpuUsage.size(); ++i )
		mCoreLabels[i]->setText(
			String::format( ui->i18n( "eproc_cpu_core_usage", "CPU %zu    %.1f%%" ).toUtf8(), i,
							sysInfo.coreCpuUsage[i] ) );

	mPerformanceMetrics[0].summary = String::format(
		ui->i18n( "eproc_cpu_summary", "%.1f%% utilization" ).toUtf8(), sysInfo.cpuUsage );
	mPerformanceMetrics[0].detail =
		String::format( mApp->getUI()
							->i18n( "eproc_performance_cpu_details",
									"%d logical processors    %zu processes    Uptime: %s" )
							.toUtf8(),
						sysInfo.cpuCount, processes.size(),
						formatUptime( mApp->getUI(), sysInfo.uptimeSeconds ).toUtf8().c_str() );
	mPerformanceMetrics[1].summary = String::format(
		ui->i18n( "eproc_memory_summary", "%.1f%% physical memory" ).toUtf8(), memoryPercent );
	mPerformanceMetrics[1].detail =
		String::format( ui->i18n( "eproc_memory_details",
								  "In use  %s    Available  %s    Total  %s    Swap  %s / %s" )
							.toUtf8(),
						formatKiBIEC( sysInfo.getUsedMemoryKB() ).c_str(),
						formatKiBIEC( sysInfo.availableMemory ).c_str(),
						formatKiBIEC( sysInfo.totalMemory ).c_str(),
						formatKiBIEC( sysInfo.getUsedSwapKB() ).c_str(),
						formatKiBIEC( sysInfo.totalSwap ).c_str() );
	network.summary =
		ui->i18n( systemNetwork ? "eproc_network_system_summary" : "eproc_network_tracked_summary",
				  systemNetwork ? "System network traffic" : "Tracked process network traffic" );
	if ( hasNetwork ) {
		network.detail = String::format(
			ui->i18n( "eproc_network_details", "Download  %s    Upload  %s" ).toUtf8(),
			formatPerformanceRate( download ).c_str(), formatPerformanceRate( upload ).c_str() );
	} else {
		network.detail =
			ui->i18n( "eproc_network_unavailable", "Network data is unavailable on this system" );
	}
	mPerformanceTitle->setText( mPerformanceMetrics[mSelectedPerformanceMetric].name );
	mPerformanceSummary->setText( mPerformanceMetrics[mSelectedPerformanceMetric].summary );
	mPerformanceDetail->setText( mPerformanceMetrics[mSelectedPerformanceMetric].detail );
}

void App::setupProcessTable() {
	mProcessModel = ProcessModel::create( mApp->getUI() );
#if EE_PLATFORM == EE_PLATFORM_WIN
	mIconExecutor = std::make_unique<MainThreadExecutor>( mApp->getUI() );
	mSystemIcons = UISystemIconTheme::New( *mThreadPool, *mIconExecutor );
	mSystemIcons->setOnIconsLoaded( [this] {
		if ( mTableView )
			mTableView->invalidateDraw();
		if ( mTreeView )
			mTreeView->invalidateDraw();
	} );
	mProcessModel->setSystemIconTheme( mSystemIcons );
#endif
	mProcessModel->setDivideCpuUsage( mConfig->divideCpuUsage );
	mTreeModel = ProcessTreeModel::create( mProcessModel );
	mSortProxy = SortingProxyModel::New( mProcessModel );

	for ( UIAbstractTableView* view : { static_cast<UIAbstractTableView*>( mTableView ),
										static_cast<UIAbstractTableView*>( mTreeView ) } ) {
		if ( !view )
			continue;
		view->setSelectionKind( UIAbstractView::SelectionKind::Multiple );
		view->setColumnReorderingEnabled( true );
		if ( view == mTreeView )
			view->setModel( mTreeModel );
		else
			view->setModel( mSortProxy );
		view->moveColumn( ProcessModel::ColGpuDevice, ProcessModel::ColGpuMemory + 1 );
		view->moveColumn( ProcessModel::ColCommand, ProcessModel::ColCount - 1 );
		for ( size_t column = 0; column < ProcessModel::ColCount; ++column ) {
			if ( auto* header = view->getHeaderColumn( column ) )
				header->setTooltipText( processColumnTooltip( mApp->getUI(), column ) );
		}
		view->setColumnsHidden(
			std::vector<size_t>( kOptionalProcessColumns.begin(), kOptionalProcessColumns.end() ),
			true );
#if EE_PLATFORM == EE_PLATFORM_MACOS
		view->setColumnHidden( ProcessModel::ColTotalMemory, false );
#endif
		hideUnsupportedProcessColumns( *view );
		view->setSetupCellCb( [this]( UITableCell* cell ) { updateProcessCell( cell, true ); } );
		view->setOnUpdateCellCb(
			[this]( UITableCell* cell, Model* ) { updateProcessCell( cell, false ); } );
		view->setOnHeaderContextMenuCb( [this]( UIPopUpMenu* menu, size_t column ) {
			for ( Uint32 i = 0; i < menu->getCount(); ) {
				const UIWidget* item = menu->getItem( i );
				if ( item->getId() == "show-column" &&
					 !isProcessColumnSupported( static_cast<size_t>( item->getData() ) ) )
					menu->remove( i );
				else
					++i;
			}
			if ( column != ProcessModel::ColCpu )
				return;
			menu->addSeparator();
			menu->addCheckBox( mApp->getUI()->i18n( "eproc_divide_cpu_usage",
													"Divide CPU usage by number of CPUs" ),
							   mConfig->divideCpuUsage )
				->setId( "divide-cpu-usage" );
			menu->on( Event::OnItemClicked, [this]( const Event* event ) {
				if ( event->getNode()->getId() != "divide-cpu-usage" )
					return;
				std::vector<Int64> selected = selectedPids();
				captureTreeExpansion();
				if ( mTreeView )
					mTreeView->clearViewMetadata();
				mConfig->divideCpuUsage = !mConfig->divideCpuUsage;
				mProcessModel->setDivideCpuUsage( mConfig->divideCpuUsage );
				restoreTreeExpansion();
				restoreSelection( selected );
			} );
		} );
		view->setRowHeight( PixelDensity::dpToPx( 18 ) );
		view->setMainColumn( ProcessModel::ColName );
		view->setSortIconSize( 12 );
		view->setIconSize( PixelDensity::dpToPxI( 16 ) );
		view->setColumnWidth( ProcessModel::ColIcon, PixelDensity::dpToPx( 26 ) );
		view->setColumnWidth( ProcessModel::ColName, PixelDensity::dpToPx( 200 ) );
		view->setColumnWidth( ProcessModel::ColCommand, PixelDensity::dpToPx( 160 ) );

		view->setOnSelectionChange( [this]() { onSelectionChange(); } );
		view->on( Event::KeyDown, [this, view]( const Event* event ) {
			const KeyEvent* key = event->asKeyEvent();
			if ( view == activeProcessView() && key->getKeyCode() == KEY_A &&
				 ( key->getSanitizedMod() & KeyMod::getDefaultModifier() ) && !view->isEditing() ) {
				view->selectAll();
			}
		} );
		view->onModelEvent( [this]( const ModelEvent* event ) {
			if ( event->getModelEventType() == ModelEventType::OpenMenu )
				showProcessContextMenu( event->getModelIndex() );
		} );
	}

	// The original opens sorted by memory usage, descending, which surfaces the heavy processes
	// instead of the kernel threads that /proc happens to enumerate first. Sorting through the
	// view (not the model directly) also renders the sort indicator in the header.
	mTableView->sortByColumn( ProcessModel::ColMemory, SortOrder::Descending );
	if ( mConfig->filterMode == ProcessModel::ProgramsOnly &&
		 ( !mCollector || !GuiWindowTracker::supportsProgramsOnly() ) )
		mConfig->filterMode = ProcessModel::AllProcesses;
	if ( mConfig->filterMode > ProcessModel::AllProcesses &&
		 mConfig->filterMode < ProcessModel::FilterModeCount ) {
		mFilterDropdown->getListView()->setSelection(
			mFilterDropdown->getModel()->index( mConfig->filterMode, 0 ) );
		if ( mProcessModel->getFilter() != mConfig->filterMode )
			onFilterChanged();
	}

	// Column visibility, widths, order, and sorting do not depend on process data. Restore
	// them while the models are empty, before the first snapshot can size or paint the views.
	restoreProcessTableState();
	reconcileProportionalMemory();
}

void App::updateProcessCell( UITableCell* cell, bool initial ) {
	if ( !cell )
		return;

	// Apply this batch synchronously below; queueing each class change would repeat
	// the same style work on the following frame.
	const bool wasLoading = cell->isLoadingState();
	cell->setLoadingState( true );
	const ModelIndex index = cell->getCurIndex();
	if ( initial ) {
		const Variant columnClass = index.model()->data( index, ModelRole::Class );
		cell->setClass( std::string{ columnClass.asStdStringView() } );
	}
	if ( index.column() == ProcessModel::ColGpuDevice ) {
		const Variant tooltip = index.model()->data( index, ModelRole::Tooltip );
		cell->setTooltipText( tooltip.isValid() ? tooltip.asString() : String{} );
	}
	const ProcessInfo* process = processForIndex( index );
	bool classesChanged = setCellClassEnabled( *cell, "eproc-process-ended",
											   process && process->status == ProcessStatus::Ended );

	const std::string_view desiredUsernameClass =
		process && index.column() == ProcessModel::ColUsername ? usernameClass( *process )
															   : std::string_view{};
	for ( const auto className : kUsernameClasses )
		classesChanged |=
			setCellClassEnabled( *cell, className, className == desiredUsernameClass );
	const int cpuUsage = process && index.column() == ProcessModel::ColCpu
							 ? mProcessModel->displayedCpuUsage( *process )
							 : 0;
	const size_t fillIndex =
		cpuUsage > 0 ? static_cast<size_t>( std::min( 10, ( cpuUsage + 9 ) / 10 ) ) : 0;
	// A removed class does not reset its CSS background image, so every reused cell
	// must receive an explicit fill class, including the 0% state.
	for ( size_t i = 0; i < kCpuFillClasses.size(); ++i ) {
		if ( i != fillIndex )
			classesChanged |= setCellClassEnabled( *cell, kCpuFillClasses[i], false );
	}
	classesChanged |= setCellClassEnabled( *cell, kCpuFillClasses[fillIndex], true );
	cell->setLoadingState( wasLoading );
	// New cells receive these classes before the view's initial style pass. Recycled cells
	// need only their own style reapplied; text color/alignment propagate to their children.
	if ( classesChanged && !initial )
		cell->reloadStyle( false, true, true );
}

void App::startCollection() {
	mCollector = Metrics::ProcessCollector::create();
	if ( !mCollector ) {
		Log::error( "eproc: no process collector for this platform, the table will stay empty" );
		return;
	}

	// A single worker keeps the collector's previous-sample state exclusive to one thread, and
	// keeps /proc walking off the UI thread entirely.
	//
	// terminateOnClose must stay false: the pool destructor then joins the worker, which
	// guarantees no in-flight collect() can outlive mCollector. App's destructor explicitly
	// joins the pool before destroying the staging mutex that the worker uses.
	mThreadPool = ThreadPool::createShared( 1, false );

	// Config is available before any table exists. Include PSS in the first snapshot and
	// overlap the cold scan with window/UI initialization when the saved active view needs it.
	mCollectProportionalMemory =
		showsFamilyMemory( parse( mConfig->processTableState ),
						   mConfig->filterMode == ProcessModel::AllProcessesInTreeForm );

	// Timed from this first dispatch so the next sample lands a full period later, giving the CPU
	// deltas a meaningful window instead of the few milliseconds of a back-to-back pair.
	mDispatchClock.getElapsedTimeAndReset();
	collectAsync();
}

void App::setupRefreshTimer() {
	if ( !mCollector )
		return;

	// The worker finishes a snapshot long before the next sample is due, so the tick only polls
	// for staged results and dispatches a new sample once the refresh period has elapsed.
	// Publishing only at the sampling cadence would delay the first visible snapshot.
	mRoot->setInterval( [this] { onRefreshTick(); }, Milliseconds( mTickIntervalMs ) );

	// During startup, consume ready data on the next UI update instead of leaving it staged
	// for up to 100 ms. Never wait for the worker; keep the normal poll once startup is done.
	mRoot->setInterval(
		[this] {
			const bool collecting = mCollectInFlight.load();
			publishStagedSnapshot();
			if ( !collecting )
				mRoot->removeActionsByTag( kStartupPublishTag );
		},
		Time::Zero, kStartupPublishTag );
}

void App::onRefreshTick() {
	publishStagedSnapshot();
	if ( mCollectInFlight.load() )
		return;
	reconcileProportionalMemory();
	if ( mCollectionRequested ) {
		mCollectionRequested = false;
		mDispatchClock.getElapsedTimeAndReset();
		collectAsync();
		return;
	}

	if ( mDispatchClock.getElapsedTime().asMilliseconds() < mUpdateIntervalMs )
		return;

	mDispatchClock.getElapsedTimeAndReset();
	collectAsync();
}

void App::collectAsync() {
	if ( !mCollector || !mThreadPool )
		return;

	// Never overlap collections: CPU usage is computed from the delta against the instance's
	// previous sample, so concurrent runs would corrupt it.
	if ( mCollectInFlight.exchange( true ) )
		return;
	const bool collectProportionalMemory = mCollectProportionalMemory;
	const bool initialCollection = mInitialCollection;
	mInitialCollection = false;
	mThreadPool->run( [this, collectProportionalMemory, initialCollection] {
		// Policy travels with the job; the collector and its caches stay worker-owned.
		mCollector->setCollectProportionalMemory( collectProportionalMemory );
		SystemInfo sysInfo;

		std::vector<ProportionalMemorySample> memory;
		bool publishedBase = false;
		const auto publishBase = [this,
								  &publishedBase]( std::vector<Metrics::ProcessInfo>&& samples,
												   SystemInfo&& sysInfo ) {
			auto processes = prepareProcessRows( samples );
			Lock lock( mStagingMutex );
			mStagedProcesses = std::move( processes );
			mStagedSystemInfo = std::move( sysInfo );
			mStagedFamilyMemoryReady = false;
			mStagedReady = true;
			publishedBase = true;
		};
		const bool collected =
			initialCollection
				? mCollector->collectInitial( mCollectedProcesses, sysInfo, publishBase, &memory )
				: mCollector->collect( mCollectedProcesses, sysInfo );
		if ( collected ) {
			if ( publishedBase ) {
				Lock lock( mStagingMutex );
				mStagedProportionalMemory = std::move( memory );
				mStagedProportionalMemoryReady = true;
			} else {
				auto processes = prepareProcessRows( mCollectedProcesses );
				Lock lock( mStagingMutex );
				mStagedProcesses = std::move( processes );
				mStagedSystemInfo = std::move( sysInfo );
				mStagedFamilyMemoryReady = true;
				mStagedReady = true;
				// A newer ordinary snapshot supersedes any unconsumed startup completion.
				mStagedProportionalMemory.clear();
				mStagedProportionalMemoryReady = false;
			}
		}

		mCollectInFlight.store( false );
	} );
}

std::vector<ProcessInfo> App::prepareProcessRows( std::vector<Metrics::ProcessInfo>& samples ) {
	std::vector<ProcessInfo> processes;
	processes.reserve( samples.size() );
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	++mProcessIconPass;
#endif
	for ( auto& sample : samples ) {
		auto& process = processes.emplace_back( std::move( sample ) );
#if EE_PLATFORM == EE_PLATFORM_WIN
		process.iconPath = mCollector->executablePath( process );
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
		// Resolve once per process incarnation, on the worker and outside the staging lock.
		auto& icon = mProcessIcons[process.pid];
		if ( icon.startTime != process.startTime || process.startTime <= 0 ) {
			const auto& executablePath = mCollector->executablePath( process );
#if EE_PLATFORM == EE_PLATFORM_MACOS
			icon.path = mProcessIconResolver.resolve( executablePath );
#else
			icon.path = mProcessIconResolver.iconFor( executablePath, process.name );
#endif
			icon.startTime = process.startTime;
		}
		icon.pass = mProcessIconPass;
		process.iconPath = icon.path;
#else
		// No process icons on this platform.
		(void)process;
#endif
	}
	samples.clear();
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	// Amortize pruning while retaining the icon paths for processes in the current snapshot.
	if ( mProcessIconPass % 60 == 0 ) {
		for ( auto it = mProcessIcons.begin(); it != mProcessIcons.end(); ) {
			if ( it->second.pass != mProcessIconPass )
				it = mProcessIcons.erase( it );
			else
				++it;
		}
	}
#endif
	return processes;
}

void App::publishStagedSnapshot() {
	std::vector<ProcessInfo> processes;
	SystemInfo sysInfo;
	std::vector<ProportionalMemorySample> memory;
	bool hasSnapshot = false;
	bool hasMemory = false;
	bool familyMemoryReady = true;

	{
		Lock lock( mStagingMutex );
		if ( !mStagedReady && !mStagedProportionalMemoryReady )
			return;
		hasSnapshot = mStagedReady;
		hasMemory = mStagedProportionalMemoryReady;
		familyMemoryReady = mStagedFamilyMemoryReady || hasMemory;
		if ( hasSnapshot ) {
			processes = std::move( mStagedProcesses );
			sysInfo = std::move( mStagedSystemInfo );
			mStagedReady = false;
		}
		if ( hasMemory ) {
			memory = std::move( mStagedProportionalMemory );
			mStagedProportionalMemoryReady = false;
		}
	}

	// Window ownership is needed by the Programs Only filter, so it is refreshed on the UI thread
	// once per published snapshot rather than per tick.
	if ( hasSnapshot && mProcessModel && mCollector && GuiWindowTracker::supportsProgramsOnly() ) {
		mGuiWindows.refresh();
		mProcessModel->setGuiWindowPids( UnorderedSet<Int64>( mGuiWindows.windowPids().begin(),
															  mGuiWindows.windowPids().end() ) );
		for ( auto& process : processes ) {
			if ( process.iconPath.empty() && mGuiWindows.hasWindowForPid( process.pid ) )
				process.windowIcon = mGuiWindows.iconForPid( process.pid );
		}
	}

	// A full model reset clears the view's selection (SortingProxyModel drops it on every
	// invalidation), so selected processes are remembered by PID and re-selected afterwards. PIDs
	// are stable across snapshots while row indexes are not: the table re-sorts on every update.
	std::vector<Int64> selected = selectedPids();
	captureTreeExpansion();
	if ( mTreeView )
		mTreeView->clearViewMetadata();

	if ( hasSnapshot && mPerformanceDetailChart )
		updatePerformance( sysInfo, processes );
	if ( mProcessModel ) {
		if ( hasSnapshot ) {
			mProcessModel->applySnapshot( std::move( processes ), sysInfo, familyMemoryReady,
										  memory );
		} else if ( hasMemory ) {
			mProcessModel->applyProportionalMemory( memory );
		}
	}

	updateStatusBar();
	restoreTreeExpansion();
	restoreSelection( selected );
}

UIAbstractTableView* App::activeProcessView() const {
	return mTreeMode ? static_cast<UIAbstractTableView*>( mTreeView )
					 : static_cast<UIAbstractTableView*>( mTableView );
}

void App::reconcileProportionalMemory() {
	UIAbstractTableView* view = activeProcessView();
	const bool enabled = view && ( !view->isColumnHidden( ProcessModel::ColFamilyMemory ) ||
								   !view->isColumnHidden( ProcessModel::ColFamilyMemoryPercent ) );
	if ( enabled == mCollectProportionalMemory )
		return;
	mCollectProportionalMemory = enabled;
	// Normally startup prediction matches restoration. Correct a mismatch, or a later
	// visibility/view change, as soon as the current collection finishes.
	mCollectionRequested = enabled;
}

void App::captureTreeExpansion() {
	if ( !mTreeMode || !mTreeExpansionInitialized || !mTreeView || !mTreeModel || !mProcessModel ||
		 mTreeSearchActive )
		return;
	mExpandedTreePids.clear();
	for ( size_t row = 0; row < mProcessModel->visibleCount(); ++row ) {
		const ProcessInfo* process = mProcessModel->getProcessByRow( static_cast<int>( row ) );
		if ( process && mTreeView->isExpanded( mTreeModel->indexForPid( process->pid ) ) )
			mExpandedTreePids.push_back( process->pid );
	}
}

void App::restoreTreeExpansion() {
	if ( !mTreeMode || !mTreeView || !mTreeModel )
		return;
	std::vector<ModelIndex> indexes;
	if ( mTreeSearchActive ) {
		for ( Int64 pid : mProcessModel->textMatchedPids() ) {
			ModelIndex parent = mTreeModel->indexForPid( pid ).parent();
			while ( parent.isValid() ) {
				indexes.push_back( parent );
				parent = parent.parent();
			}
		}
		if ( !indexes.empty() )
			mTreeView->setExpanded( indexes, true );
		return;
	}
	if ( !mTreeExpansionInitialized ) {
		mTreeExpansionInitialized = mTreeModel->rowCount() > 0;
		if ( mTreeExpansionInitialized )
			mTreeView->expandAll();
		return;
	} else {
		indexes.reserve( mExpandedTreePids.size() );
		for ( Int64 pid : mExpandedTreePids ) {
			ModelIndex index = mTreeModel->indexForPid( pid );
			if ( index.isValid() )
				indexes.push_back( index );
		}
	}
	if ( !indexes.empty() )
		mTreeView->setExpanded( indexes, true );
}

void App::restoreSelection( const std::vector<Int64>& pids ) {
	UIAbstractTableView* view = activeProcessView();
	if ( pids.empty() || !view || !mProcessModel )
		return;

	std::vector<ModelIndex> indexes;
	indexes.reserve( pids.size() );
	for ( Int64 pid : pids ) {
		ModelIndex index;
		if ( mTreeMode ) {
			index = mTreeModel->indexForPid( pid );
		} else {
			int row = mProcessModel->rowForPid( pid );
			if ( row >= 0 )
				index = mSortProxy->mapToProxy( mProcessModel->index( row, 0 ) );
		}
		if ( index.isValid() )
			indexes.push_back( index );
	}
	if ( !indexes.empty() ) {
		view->getSelection().set( indexes );
		if ( mTreeMode )
			mTreeView->openModelIndexParentTree( indexes.front() );
	}
}

void App::updateStatusBar() {
	if ( !mProcessModel )
		return;

	const auto& sys = mProcessModel->getSystemInfo();

	if ( mStatusText )
		mStatusText->setText( String::format(
			mApp->getUI()->i18n( "eproc_process_count_format", "%zu processes" ).toUtf8(),
			mProcessModel->visibleCount() ) );

	if ( mCpuText )
		mCpuText->setText(
			String::format( mApp->getUI()->i18n( "eproc_cpu_status_format", "CPU: %d%%" ).toUtf8(),
							static_cast<Int32>( sys.cpuUsage ) ) );

	if ( mMemText )
		mMemText->setText( String::format(
			mApp->getUI()->i18n( "eproc_memory_status_format", "Memory: %s / %s" ).toUtf8(),
			formatKiBIEC( sys.getUsedMemoryKB() ).c_str(),
			formatKiBIEC( sys.getTotalMemoryKB() ).c_str() ) );

	if ( mSwapText ) {
		mSwapText->setVisible( sys.totalSwap >= 0 );
		if ( sys.totalSwap >= 0 ) {
			mSwapText->setText( String::format(
				mApp->getUI()->i18n( "eproc_swap_status_format", "Swap: %s / %s" ).toUtf8(),
				formatKiBIEC( sys.getUsedSwapKB() ).c_str(),
				formatKiBIEC( sys.totalSwap ).c_str() ) );
		}
	}
	updateStatusDetails();
}

void App::onEndProcess() {
	std::vector<Int64> pids = selectedPids();
	const std::string label = endProcessLabel( mApp->getUI(), pids.size() ).toUtf8();
	requestSignal( std::move( pids ), kEndProcessSignal, label, true );
}

void App::onSearchChanged() {
	if ( mSearchInput && mProcessModel ) {
		std::vector<Int64> selected = selectedPids();
		captureTreeExpansion();
		if ( mTreeView )
			mTreeView->clearViewMetadata();
		const std::string text = mSearchInput->getText().toUtf8();
		mTreeSearchActive = !text.empty();
		mProcessModel->setTextFilter( text );
		restoreTreeExpansion();
		restoreSelection( selected );
		updateStatusBar();
	}
}

void App::onFilterChanged() {
	if ( mFilterDropdown && mProcessModel ) {
		const ModelIndex index = mFilterDropdown->getListView()->getSelection().first();
		if ( !index.isValid() || index.row() < 0 || index.row() >= ProcessModel::FilterModeCount )
			return;
		const auto selected = static_cast<ProcessModel::FilterMode>( index.row() );
		std::vector<Int64> selectedPidsBeforeSwitch = selectedPids();
		captureTreeExpansion();
		if ( mTreeView )
			mTreeView->clearViewMetadata();
		mProcessModel->setFilter( selected );
		mTreeMode = selected == ProcessModel::AllProcessesInTreeForm;
		mTableView->setVisible( !mTreeMode );
		mTreeView->setVisible( mTreeMode );
		restoreTreeExpansion();
		restoreSelection( selectedPidsBeforeSwitch );
		updateStatusBar();
	}
}

void App::onSelectionChange() {
	// Update End Process button state
	UIAbstractTableView* view = activeProcessView();
	if ( mEndProcessBtn && view ) {
		bool hasProcess = false;
		size_t processCount = 0;
		for ( const auto& index : view->getSelection().indexes() ) {
			const ProcessInfo* proc = processForIndex( index );
			if ( proc && proc->status != ProcessStatus::Ended ) {
				hasProcess = true;
				++processCount;
			}
		}
		mEndProcessBtn->setEnabled( hasProcess );
		mEndProcessBtn->setText( endProcessLabel( mApp->getUI(), processCount ) );
	}
}

const ProcessInfo* App::processForIndex( const ModelIndex& index ) const {
	if ( !mProcessModel || !index.isValid() )
		return nullptr;
	if ( index.model() == mTreeModel.get() )
		return mTreeModel->processForIndex( index );
	if ( index.model() == mSortProxy.get() )
		return mProcessModel->getProcessByRow( mSortProxy->mapToSource( index ).row() );
	return nullptr;
}

std::vector<Int64> App::selectedPids() const {
	std::vector<Int64> pids;

	UIAbstractTableView* view = activeProcessView();
	if ( !mProcessModel || !view )
		return pids;

	const auto indexes = view->getSelection().indexes();
	pids.reserve( indexes.size() );
	for ( const auto& proxyIndex : indexes ) {
		const ProcessInfo* proc = processForIndex( proxyIndex );
		if ( proc && proc->status != ProcessStatus::Ended )
			pids.push_back( proc->pid );
	}

	return pids;
}

void App::selectProcess( Int64 pid ) {
	UIAbstractTableView* view = activeProcessView();
	if ( pid <= 0 || !mProcessModel || !view )
		return;

	int row = mProcessModel->rowForPid( pid );

	// The active filter may be hiding the target, so drop it instead of silently doing nothing
	// (the original clears its text filter for the same reason).
	if ( row < 0 && mSearchInput && !mSearchInput->getText().empty() ) {
		mSearchInput->setText( "" );
		if ( mTreeSearchActive )
			onSearchChanged();
		row = mProcessModel->rowForPid( pid );
	}

	if ( row < 0 )
		return;

	ModelIndex index = mTreeMode ? mTreeModel->indexForPid( pid )
								 : mSortProxy->mapToProxy( mProcessModel->index( row, 0 ) );
	if ( index.isValid() ) {
		if ( mTreeMode )
			mTreeView->openModelIndexParentTree( index );
		view->setSelection( index );
	}
}

void App::requestSignal( std::vector<Int64> pids, int signal, const std::string& actionLabel,
						 bool confirm ) {
	if ( pids.empty() )
		return;

	const size_t processCount = pids.size();
	const Int64 firstPid = pids.front();
	auto send = [pids = std::move( pids ), signal]() {
		for ( Int64 pid : pids )
			sendProcessSignal( pid, signal );
	};

	if ( !confirm ) {
		send();
		return;
	}

	const std::string target =
		processCount == 1
			? String::format(
				  mApp->getUI()->i18n( "eproc_process_target", "process %lld" ).toUtf8(),
				  static_cast<long long>( firstPid ) )
			: String::format(
				  mApp->getUI()->i18n( "eproc_processes_target", "%zu processes" ).toUtf8(),
				  processCount );
	const std::string message =
		String::format( mApp->getUI()->i18n( "eproc_confirm_action", "%s %s?" ).toUtf8(),
						actionLabel.c_str(), target.c_str() );

	UIMessageBox* box = UIMessageBox::New( UIMessageBox::OK_CANCEL, message );
	box->setTitle( actionLabel );
	box->on( Event::OnConfirm, [send]( const Event* ) { send(); } );
	box->center();
	box->showWhenReady();
}

void App::showProcessContextMenu( const ModelIndex& proxyIndex ) {
	UIAbstractTableView* view = activeProcessView();
	if ( !view )
		return;

	// Right-clicking outside the selection moves the selection to the clicked row, as the
	// original does, so the menu always acts on what the user pointed at.
	if ( const ProcessInfo* clicked = processForIndex( proxyIndex ) ) {
		bool alreadySelected = false;
		for ( const auto& selected : view->getSelection().indexes() ) {
			const ProcessInfo* process = processForIndex( selected );
			if ( process && process->pid == clicked->pid ) {
				alreadySelected = true;
				break;
			}
		}
		if ( !alreadySelected )
			view->setSelection( proxyIndex, false );
	}

	const std::vector<Int64> pids = selectedPids();
	if ( pids.empty() )
		return;

	const bool singleProcess = view->getSelection().size() == 1;
	const ProcessInfo* proc = singleProcess ? processForIndex( proxyIndex ) : nullptr;
	const Int64 parentPid = proc ? proc->parentPid : 0;
	const Int64 tracerPid = proc ? proc->tracerPid : 0;
	std::string copyCommandLine = proc ? proc->commandLine : std::string();

	struct SignalItem {
		const char* id;
		const char* key;
		const char* label;
		int signal;
	};

// The same signal set the original offers, in the same order.
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	static const std::array<SignalItem, 8> signalItems = { {
		{ "signal-stop", "eproc_signal_suspend", "Suspend (STOP)", SIGSTOP },
		{ "signal-cont", "eproc_signal_continue", "Continue (CONT)", SIGCONT },
		{ "signal-hup", "eproc_signal_hangup", "Hangup (HUP)", SIGHUP },
		{ "signal-int", "eproc_signal_interrupt", "Interrupt (INT)", SIGINT },
		{ "signal-term", "eproc_signal_terminate", "Terminate (TERM)", SIGTERM },
		{ "signal-kill", "eproc_signal_kill", "Kill (KILL)", SIGKILL },
		{ "signal-usr1", "eproc_signal_user1", "User 1 (USR1)", SIGUSR1 },
		{ "signal-usr2", "eproc_signal_user2", "User 2 (USR2)", SIGUSR2 },
	} };
#endif

	UIPopUpMenu* menu = UIPopUpMenu::New();
	menu->setId( "process_context_menu" );
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	UIPopUpMenu* signalMenu = UIPopUpMenu::New();
	signalMenu->setId( "process_signal_menu" );
	for ( const auto& item : signalItems )
		signalMenu->add( mApp->getUI()->i18n( item.key, item.label ) )->setId( item.id );
	// Menu item events go to their immediate menu, not the parent context menu.
	signalMenu->on( Event::OnItemClicked, [this, pids]( const Event* event ) {
		const auto* item = event->getNode()->asType<UIMenuItem>();
		if ( !item )
			return;
		for ( const auto& sig : signalItems ) {
			if ( item->getId() == sig.id ) {
				requestSignal( pids, sig.signal,
							   mApp->getUI()->i18n( "eproc_send_signal", "Send Signal" ).toUtf8(),
							   false );
				break;
			}
		}
	} );
	menu->addSubMenu( mApp->getUI()->i18n( "eproc_send_signal", "Send Signal" ), nullptr,
					  signalMenu )
		->setId( "send-signal" );
#endif
	if ( singleProcess && proc ) {
		menu->add( mApp->getUI()->i18n( "eproc_jump_to_parent", "Jump to Parent Process" ) )
			->setId( "jump-parent" );
		if ( tracerPid > 0 ) {
			menu->add( mApp->getUI()->i18n( "eproc_jump_to_tracer",
											"Jump to Process Debugging This One" ) )
				->setId( "jump-tracer" );
		}
		menu->add( mApp->getUI()->i18n( "eproc_copy_command_line", "Copy Command Line" ) )
			->setId( "copy-command-line" );
	}

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_WIN || \
	EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_BSD
	menu->addSeparator();
	menu->add( endProcessLabel( mApp->getUI(), pids.size() ) )->setId( "end-process" );
	menu->add( forceKillLabel( mApp->getUI(), pids.size() ) )->setId( "kill-process" );
#endif

	menu->on( Event::OnItemClicked,
			  [this, pids, parentPid, tracerPid,
			   copyCommandLine = std::move( copyCommandLine )]( const Event* event ) {
				  UIMenuItem* item = event->getNode()->asType<UIMenuItem>();
				  if ( !item )
					  return;

				  const std::string id( item->getId() );

				  if ( id == "jump-parent" ) {
					  selectProcess( parentPid );
				  } else if ( id == "jump-tracer" ) {
					  selectProcess( tracerPid );
				  } else if ( id == "copy-command-line" ) {
					  if ( !copyCommandLine.empty() && mApp->getWindow()->getClipboard() )
						  mApp->getWindow()->getClipboard()->setText( copyCommandLine );
				  } else if ( id == "end-process" ) {
					  requestSignal( pids, kEndProcessSignal,
									 endProcessLabel( mApp->getUI(), pids.size() ).toUtf8(), true );
				  } else if ( id == "kill-process" ) {
					  requestSignal( pids, kForceKillSignal,
									 forceKillLabel( mApp->getUI(), pids.size() ).toUtf8(), true );
				  }
			  } );

	Vector2f pos( mApp->getWindow()->getInput()->getMousePos().asFloat() );
	menu->nodeToWorldTranslation( pos );
	UIMenu::findBestMenuPos( pos, menu );
	menu->setPixelsPosition( pos );
	menu->show();
}

} // namespace eproc

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	eproc::App app;
	return app.run( argc, argv );
}
