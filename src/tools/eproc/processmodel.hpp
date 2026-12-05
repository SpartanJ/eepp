#ifndef EPROC_PROCESS_MODEL_HPP
#define EPROC_PROCESS_MODEL_HPP

#include "processinfo.hpp"
#include <eepp/graphics/texturedrawable.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/system/metrics/processcollector.hpp>
#include <eepp/system/regex.hpp>
#include <eepp/ui/models/model.hpp>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace EE::UI {
class UISceneNode;
class UISystemIconTheme;
class UIIcon;
}

using namespace EE;
using namespace EE::Graphics;
using namespace EE::System;
using namespace EE::UI;
using namespace EE::UI::Models;

namespace eproc {

using EE::System::Metrics::ProportionalMemorySample;
using EE::System::Metrics::SystemInfo;

/** Presents a snapshot of the process list to the views.
 *
 *  Collection happens off the UI thread (see App::collectAsync), so this model never reads
 *  /proc itself: it only owns the last snapshot handed to it by applySnapshot(). All methods are
 *  UI-thread only. */
class ProcessModel : public Model {
  public:
	enum Columns : size_t {
		ColIcon = 0,
		ColName,
		ColPid,
		ColUsername,
		ColCpu,
		ColMemory,
		ColSharedMem,
		ColGpuUsage,
		ColGpuMemory,
		ColDownload,
		ColUpload,
		ColTotalMemory,
		ColVirtualSize,
		ColCpuTime,
		ColNiceness,
		ColRelativeStartTime,
		ColTty,
		ColIoRead,
		ColIoWrite,
		ColCommand,
		ColThreads,
		ColMemoryPercent,
		ColFamilyMemory,
		ColFamilyMemoryPercent,
		ColGpuDevice,
		ColCount
	};

	/** Mirrors ksysguard6's ProcessFilter::State. The numeric order matches the dropdown. */
	enum FilterMode {
		AllProcesses = 0,
		AllProcessesInTreeForm,
		SystemProcesses,
		UserProcesses,
		OwnProcesses,
		ProgramsOnly,
		FilterModeCount
	};

	static std::shared_ptr<ProcessModel> create( UISceneNode* ui ) {
		return std::shared_ptr<ProcessModel>( new ProcessModel( ui ) );
	}

	~ProcessModel();

	size_t rowCount( const ModelIndex& = ModelIndex() ) const override;
	size_t columnCount( const ModelIndex& = ModelIndex() ) const override;
	std::string columnName( const size_t& column ) const override;
	Variant data( const ModelIndex& index, ModelRole role = ModelRole::Display ) const override;
	ModelIndex index( int row, int column = 0,
					  const ModelIndex& parent = ModelIndex() ) const override;

	/** Replaces the snapshot and notifies the views. UI thread only. */
	void applySnapshot( std::vector<ProcessInfo>&& processes, const SystemInfo& sysInfo,
						bool familyMemoryReady = true,
						const std::vector<ProportionalMemorySample>& memory = {} );

	/** Applies completed, PID-sorted startup PSS samples to matching live incarnations without
	 *  advancing CPU/performance history or aging ended processes. UI thread only. */
	void applyProportionalMemory( const std::vector<ProportionalMemorySample>& memory );

	void setFilter( FilterMode mode );

	/** Optional native shell icons. The theme owns asynchronous loading and its cache. */
	void setSystemIconTheme( std::shared_ptr<UISystemIconTheme> theme );

	/** Quick search: a case-insensitive regular expression matched against the name, command,
	 *  username and PID columns (the original also lets the user search by PID). */
	void setTextFilter( const std::string& text );

	/** PIDs owning a top-level window, used by the Programs Only filter. Set this before
	 *  applySnapshot so the filter sees current data. */
	void setGuiWindowPids( UnorderedSet<Int64>&& pids );

	FilterMode getFilter() const { return mFilterMode; }
	void setDivideCpuUsage( bool divide ) {
		mDivideCpuUsage = divide;
		onModelUpdate();
	}

	int displayedCpuUsage( const ProcessInfo& proc ) const {
		const int usage = proc.getCpuForSort();
		return mDivideCpuUsage && mSystemInfo.cpuCount > 0 ? usage / mSystemInfo.cpuCount : usage;
	}
	const SystemInfo& getSystemInfo() const { return mSystemInfo; }

	/** Number of rows currently visible after filtering. */
	size_t visibleCount() const { return mFilteredProcesses.size(); }

	const std::vector<Int64>& textMatchedPids() const { return mTextMatchedPids; }

	const ProcessInfo* getProcessByRow( int row ) const;

	/** Row of the currently visible list holding @p pid, or -1 when it is filtered out or gone.
	 *  Used to re-select a process by identity across a snapshot, since rows reorder. */
	int rowForPid( Int64 pid ) const;

	/** The icon column carries no data of its own, so sorting it is meaningless. */
	bool isColumnSortable( const size_t& columnIndex ) const override {
		return columnIndex != ColIcon;
	}

	/** Enables per-column CSS classes for process table cells. */
	bool classModelRoleEnabled() override { return true; }

  private:
	explicit ProcessModel( UISceneNode* ui );

	void applyFilters();

	static bool mergeProportionalMemory( std::vector<ProcessInfo>& processes,
										 const std::vector<ProportionalMemorySample>& memory );

	void buildFamilyMemory( std::vector<ProcessInfo>& processes );

	/** Applies the active filter mode to a single process, mirroring the original's predicates. */
	bool accepts( const ProcessInfo& proc ) const;

	bool matchesText( const ProcessInfo& proc ) const;

	/** Loads (once) and caches the drawable for an icon file. */
	DrawablePtr iconFor( const std::string& path ) const;

	std::vector<ProcessInfo> mProcesses;
	std::vector<ProcessInfo*> mFilteredProcesses;
	UnorderedMap<Int64, int> mFamilyRowForPid;
	std::vector<int> mFamilyParents;
	std::vector<int> mFamilyPendingChildren;
	std::vector<size_t> mFamilyQueue;
	std::vector<Int64> mTextMatchedPids;
	UISceneNode* mUI{ nullptr };
	SystemInfo mSystemInfo;
	FilterMode mFilterMode{ AllProcesses };
	bool mDivideCpuUsage{ false };
	// Compiled once per filter change, never per row. Null means "no text filter".
	std::unique_ptr<RegEx> mTextRegex;
	// Set only when the typed text does not compile as a pattern (a group still open, a stray
	// quantifier): it is then searched literally, lowercased, so a half-typed pattern does not
	// blank the table. Empty when it is not in use.
	std::string mTextLiteral;
	UnorderedSet<Int64> mGuiPids;
	mutable UnorderedMap<std::string, DrawablePtr> mIconCache;
	std::shared_ptr<UISystemIconTheme> mSystemIcons;
	mutable UnorderedMap<std::string, UIIcon*> mNativeIconCache;
};

/** Hierarchical view of the visible rows owned by ProcessModel. Sorting changes only sibling
 *  indexes, leaving Node addresses stable for UITreeView's expansion metadata. */
class ProcessTreeModel : public Model, private Model::Client {
  public:
	static std::shared_ptr<ProcessTreeModel> create( std::shared_ptr<ProcessModel> source ) {
		return std::shared_ptr<ProcessTreeModel>( new ProcessTreeModel( std::move( source ) ) );
	}

	~ProcessTreeModel();

	size_t rowCount( const ModelIndex& parent = {} ) const override;

	size_t columnCount( const ModelIndex& parent = {} ) const override;

	std::string columnName( const size_t& column ) const override;

	Variant data( const ModelIndex& index, ModelRole role = ModelRole::Display ) const override;

	ModelIndex index( int row, int column = 0, const ModelIndex& parent = {} ) const override;

	ModelIndex parentIndex( const ModelIndex& index ) const override;

	bool isSortable() override { return true; }

	bool isColumnSortable( const size_t& column ) const override {
		return mSource->isColumnSortable( column );
	}

	int keyColumn() const override { return mSortColumn; }

	SortOrder sortOrder() const override { return mSortOrder; }

	void sort( const size_t& column, const SortOrder& order ) override;

	size_t treeColumn() const override { return ProcessModel::ColName; }

	bool classModelRoleEnabled() override { return true; }

	ModelIndex indexForPid( Int64 pid, int column = ProcessModel::ColName ) const;

	const ProcessInfo* processForIndex( const ModelIndex& index ) const;

  private:
	struct Node {
		std::vector<int> children;
		int sourceRow{ -1 };
		int parent{ -1 };
		int rowInParent{ -1 };
	};

	explicit ProcessTreeModel( std::shared_ptr<ProcessModel> source );

	void onModelUpdated( unsigned flags ) override;

	void rebuild();

	void sortChildren();

	std::shared_ptr<ProcessModel> mSource;
	std::vector<Node> mNodes;
	std::vector<int> mRoots;
	UnorderedMap<Int64, int> mNodeForPid;
	int mSortColumn{ -1 };
	SortOrder mSortOrder{ SortOrder::None };
};

} // namespace eproc

#endif // EPROC_PROCESS_MODEL_HPP
