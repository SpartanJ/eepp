#ifndef EPROC_HPP
#define EPROC_HPP

#include "appconfig.hpp"
#include "guiwindowtracker.hpp"
#include "processmodel.hpp"
#if EE_PLATFORM == EE_PLATFORM_MACOS
#include "platform/macos/processiconresolvermacos.hpp"
#elif EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
#include "platform/posix/processiconresolver.hpp"
#endif
#include <array>
#include <atomic>
#include <eepp/core/containers.hpp>
#include <eepp/core/string.hpp>
#include <eepp/graphics/font.hpp>
#include <eepp/scene/eventconnection.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/system/metrics/processcollector.hpp>
#include <eepp/system/metrics/processinfo.hpp>
#include <eepp/system/mutex.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/ui/charts/xydatasource.hpp>
#include <eepp/ui/colorschemepreferences.hpp>
#if EE_PLATFORM == EE_PLATFORM_WIN
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/ui/uisystemicontheme.hpp>
#endif
#include <eepp/ui/charts/uichart.hpp>
#include <eepp/ui/models/sortingproxymodel.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uidropdownmodellist.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <eepp/ui/uitab.hpp>
#include <eepp/ui/uitableview.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uitextview.hpp>
#include <eepp/ui/uitreeview.hpp>
#include <memory>

namespace EE::Scene {

class Node;

} // namespace EE::Scene

namespace EE::UI {

class UITableCell;
class UIWidget;
class UIWindow;

} // namespace EE::UI

namespace EE::UI::Abstract {

class UIAbstractTableView;

} // namespace EE::UI::Abstract

namespace EE::UI::Models {

class ModelIndex;

} // namespace EE::UI::Models

namespace EE::Window {

class Window;

} // namespace EE::Window

using namespace EE;
using namespace EE::Graphics;
using namespace EE::Scene;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Charts;
using namespace EE::UI::Models;

namespace eproc {

using EE::System::Metrics::GpuInfo;
using EE::System::Metrics::ProcessNetworkStatus;

struct SettingsPanel;

class App {
  public:
	App();
	~App();

	int run( int argc, char* argv[] );

  private:
	friend struct SettingsPanel;

	bool init();
	void setupUI();

	void restoreTabFocus();

	void showSettings();

	void openFontPicker( bool fallbackFont = false );

	void setUIFontSize( Float size );

	void setFallbackFont( FontPtr font );

	void savePreferences();
	void setupProcessTable();

	void updateProcessCell( UITableCell* cell, bool initial );

	/** Restores the saved display, position, size, and maximized state. */
	void restoreWindowState();

	/** Captures and writes the current window state. */
	void saveWindowState();

	/** Restores the process table's columns, widths, and sorting state. */
	void restoreProcessTableState();

	/** Serializes the process table's columns, widths, and sorting state. */
	std::string serializeProcessTableState() const;

	/** Saves the state before the primary window is closed. */
	bool closeWindow( EE::Window::Window* window );

	/** Creates the collector and worker, and dispatches the first sample before window creation. */
	void startCollection();

	/** Starts the poll/dispatch timer. Requires the UI to exist. */
	void setupRefreshTimer();

	/** Collects the current snapshot and publishes it to the UI thread through the staging
	 *  buffer. Runs on a worker thread; never touches the model or any Node. */
	void collectAsync();

	std::vector<ProcessInfo> prepareProcessRows( std::vector<Metrics::ProcessInfo>& samples );

	/** UI-thread tick: publishes any staged snapshot, then schedules the next collection. */
	void onRefreshTick();

	/** Moves a staged snapshot into the model, preserving the selected process by PID. UI thread
	 *  only. */
	void publishStagedSnapshot();

	/** Re-selects surviving processes after a snapshot, when row indexes may have changed. */
	void restoreSelection( const std::vector<Int64>& pids );

	UIAbstractTableView* activeProcessView() const;

	void reconcileProportionalMemory();

	void captureTreeExpansion();

	void restoreTreeExpansion();

	void updateStatusBar();

	void setStatusExpanded( bool expanded );

	void updateStatusDetails();

	void setupPerformance();

	enum class PerformanceMetricType : Uint8 { Cpu, Memory, Gpu, Network };

	struct PerformanceMetric;

	PerformanceMetric createPerformanceMetric( PerformanceMetricType type, const String& name,
											   std::string id = {} );

	void reconcileGpuMetrics( const std::vector<GpuInfo>& gpus );

	/** Updates network permission/availability text and the two process-column tooltips. */
	void updateProcessNetworkStatus( ProcessNetworkStatus status );

	void updatePerformance( const SystemInfo& sysInfo, const std::vector<ProcessInfo>& processes );

	void selectPerformanceMetric( size_t metric );
	void setPerCoreView( bool perCore );
	void rebuildCoreCharts( size_t count );
	String formatPerformanceTime( double value ) const;
	void onEndProcess();
	void onSearchChanged();
	void onFilterChanged();
	void onSelectionChange();

	/** Builds and shows the process context menu for a right-clicked row. */
	void showProcessContextMenu( const ModelIndex& proxyIndex );

	/** PIDs of the currently selected rows. */
	std::vector<Int64> selectedPids() const;

	/** Maps a proxy index to the process behind it, or nullptr. */
	const ProcessInfo* processForIndex( const ModelIndex& index ) const;

	/** Sends @p signal to every pid in @p pids, asking for confirmation first when @p confirm. */
	void requestSignal( std::vector<Int64> pids, int signal, const std::string& actionLabel,
						bool confirm );

	/** Selects the row holding @p pid and scrolls it into view. */
	void selectProcess( Int64 pid );

	std::unique_ptr<AppConfig> mConfig;
	std::optional<Float> mPixelDensity;
	FontHinting mFontHinting{ FontHinting::Full };
	FontAntialiasing mFontAntialiasing{ FontAntialiasing::Grayscale };
	ColorSchemeExtPreference mColorScheme{ ColorSchemeExtPreference::System };
	std::unique_ptr<UIApplication> mApp;
	UIWidget* mRoot{ nullptr };
	UITabWidget* mTabWidget{ nullptr };
	struct TabFocusState {
		Node* node{ nullptr };
		EventConnection closeConnection;
		EventConnection focusConnection;
	};
	std::array<TabFocusState, 2> mTabFocus;
	EventConnection mTabSelectedConnection;
	UIWindow* mSettingsWindow{ nullptr };

	UIWidget* mProcessTableLayout{ nullptr };
	UIPushButton* mEndProcessBtn{ nullptr };
	UITextInput* mSearchInput{ nullptr };
	UIDropDownModelList* mFilterDropdown{ nullptr };
	UITableView* mTableView{ nullptr };
	UITreeView* mTreeView{ nullptr };
	UITextView* mStatusText{ nullptr };
	UITextView* mCpuText{ nullptr };
	UITextView* mMemText{ nullptr };
	UITextView* mSwapText{ nullptr };
	UIWidget* mStatusDetails{ nullptr };
	UIImage* mStatusToggle{ nullptr };
	struct StatusMetric {
		UIWidget* card{ nullptr };
		UIChart* chart{ nullptr };
		UITextView* value{ nullptr };
		UITextView* detail{ nullptr };
	};
	static_assert( sizeof( StatusMetric ) == 4 * sizeof( void* ) );
	UIChart* mPerformanceDetailChart{ nullptr };
	UIWidget* mCoreChartScroll{ nullptr };
	UIWidget* mCoreChartStack{ nullptr };
	UITextView* mPerformanceTitle{ nullptr };
	UITextView* mPerformanceSummary{ nullptr };
	UITextView* mPerformanceDetail{ nullptr };
	UISelectButton* mOverallButton{ nullptr };
	UISelectButton* mPerCoreButton{ nullptr };
	UIWidget* mCpuModeControls{ nullptr };
	struct PerformanceMetric {
		UIWidget* card{ nullptr };
		UIChart* preview{ nullptr };
		UITextView* value{ nullptr };
		UITextView* title{ nullptr };
		UITextView* model{ nullptr };
		std::shared_ptr<RingXYDataSource> primary;
		std::shared_ptr<RingXYDataSource> secondary;
		String name;
		String summary;
		String detail;
		std::string gpuId;
		StatusMetric status;
		PerformanceMetricType type{ PerformanceMetricType::Cpu };
		bool available{ false };
	};
	std::vector<PerformanceMetric> mPerformanceMetrics;
	String mProcessNetworkDetails;
	std::vector<UIChart*> mCoreCharts;
	std::vector<UITextView*> mCoreLabels;
	std::vector<std::shared_ptr<RingXYDataSource>> mCoreHistory;
	Clock mPerformanceClock;
	size_t mPerformanceProcessCount{ 0 };
	size_t mSelectedPerformanceMetric{ 0 };
	bool mPerCoreView{ false };
	bool mTabFocusRestorePending{ false };
	bool mInitialCollection{ true };
	ProcessNetworkStatus mLastNetworkStatus{ ProcessNetworkStatus::NotReported };

	std::shared_ptr<ProcessModel> mProcessModel;
	std::shared_ptr<ProcessTreeModel> mTreeModel;
	std::shared_ptr<SortingProxyModel> mSortProxy;
	std::vector<Int64> mExpandedTreePids;
	bool mTreeMode{ false };
	bool mTreeExpansionInitialized{ false };
	bool mTreeSearchActive{ false };
	bool mCollectProportionalMemory{ false };
	bool mCollectionRequested{ false };
	bool mWindowStateSaved{ false };

	// Window ownership backs the Programs Only filter. Refreshed on the UI thread, since Xlib is
	// not safe to drive from the collection worker.
	GuiWindowTracker mGuiWindows;

	// Collection runs on a worker thread so the render loop never blocks on /proc. The worker
	// owns mCollector exclusively; the UI thread only ever reads staged snapshots.
	std::unique_ptr<Metrics::ProcessCollector> mCollector;
	std::vector<Metrics::ProcessInfo> mCollectedProcesses;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS || \
	EE_PLATFORM == EE_PLATFORM_BSD
	struct CachedProcessIcon {
		std::string path;
		Int64 startTime{ -1 };
		Uint32 pass{ 0 };
	};
	UnorderedMap<Int64, CachedProcessIcon> mProcessIcons;
	Uint32 mProcessIconPass{ 0 };
#if EE_PLATFORM == EE_PLATFORM_MACOS
	ProcessIconResolverMacOS mProcessIconResolver;
#else
	ProcessIconResolver mProcessIconResolver;
#endif
#endif
#if EE_PLATFORM == EE_PLATFORM_WIN
	// Workers must stop before the UI executor and the scene used to dispatch icon uploads.
	std::unique_ptr<MainThreadExecutor> mIconExecutor;
	std::shared_ptr<UISystemIconTheme> mSystemIcons;
#endif
	std::shared_ptr<ThreadPool> mThreadPool;
	std::atomic<bool> mCollectInFlight{ false };
	Mutex mStagingMutex;
	std::vector<ProcessInfo> mStagedProcesses;
	std::vector<ProportionalMemorySample> mStagedProportionalMemory;
	SystemInfo mStagedSystemInfo;
	bool mStagedReady{ false };
	bool mStagedFamilyMemoryReady{ true };
	bool mStagedProportionalMemoryReady{ false };

	Uint32 mUpdateIntervalMs{ 1000 };

	// The publish poll runs much faster than the sampling cadence so a finished snapshot reaches
	// the table immediately instead of waiting for the next sample tick.
	Uint32 mTickIntervalMs{ 100 };
	Clock mDispatchClock;
};

} // namespace eproc

#endif // EPROC_HPP
