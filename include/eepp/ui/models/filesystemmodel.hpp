#ifndef EE_UI_MODELS_FILESYSTEMMODEL_HPP
#define EE_UI_MODELS_FILESYSTEMMODEL_HPP

#include <array>
#include <atomic>
#include <memory>

#include <eepp/core/containers.hpp>
#include <eepp/system/fileinfo.hpp>
#include <eepp/system/translator.hpp>
#include <eepp/ui/models/model.hpp>
#include <eepp/ui/uiicon.hpp>

namespace EE { namespace System {
class ThreadPool;
}} // namespace EE::System

namespace EE { namespace UI { namespace Models {

enum FileSystemEventType {
	/// Sent when a file is created or renamed
	Add = 1,
	/// Sent when a file is deleted or renamed
	Delete = 2,
	/// Sent when a file is modified
	Modified = 3,
	/// Sent when a file is moved
	Moved = 4
};

struct FileEvent {
	FileSystemEventType type;
	std::string directory;
	std::string filename;
	std::string oldFilename;

	FileEvent( const FileSystemEventType& action, const std::string& directory,
			   const std::string& filename, const std::string& oldFilename = "" ) :
		type( action ), directory( directory ), filename( filename ), oldFilename( oldFilename ) {}
};

class EE_API FileSystemModel : public Model {
  public:
	enum class Mode { DirectoriesOnly, FilesAndDirectories };

	struct DisplayConfig {
		DisplayConfig() {}
		DisplayConfig(
			bool sortByName, bool foldersFirst, bool ignoreHidden,
			const std::vector<std::string>& acceptedExtensions = {},
			std::function<bool( const std::string& filepath )> fileIsVisibleFn = nullptr ) :
			sortByName( sortByName ),
			foldersFirst( foldersFirst ),
			ignoreHidden( ignoreHidden ),
			acceptedExtensions( acceptedExtensions ),
			fileIsVisibleFn( fileIsVisibleFn ) {}
		bool sortByName{ true };
		bool foldersFirst{ true };
		bool ignoreHidden{ false };
		std::vector<std::string> acceptedExtensions;
		std::function<bool( const std::string& filepath )> fileIsVisibleFn;
		bool operator==( const DisplayConfig& other ) {
			return sortByName == other.sortByName && foldersFirst == other.foldersFirst &&
				   ignoreHidden == other.ignoreHidden &&
				   acceptedExtensions == other.acceptedExtensions;
		}
		bool operator!=( const DisplayConfig& other ) { return !( *this == other ); }
	};

	enum Column {
		Icon = 0,
		Name,
		Size,
		Owner,
		Group,
		Permissions,
		ModificationTime,
		Inode,
		Path,
		SymlinkTarget,
		Count,
	};

	struct EE_API Node {
	  public:
		Node( const std::string& rootPath, FileSystemModel& model,
			  const std::shared_ptr<ThreadPool>& threadPool = {} );

		Node( FileInfo&& info, Node* parent, const FileSystemModel& model );

		const std::string& getName() const { return mName; }

		const String& getDisplayName() const { return mDisplayName; }

		Node* getParent() const { return mParent; }

		const FileInfo& info() const { return mInfo; }

		const std::string& fullPath() const;

		const std::string& getMimeType() const { return mMimeType; }

		size_t childCount() const { return mChildren.size(); }

		const Node& getChild( const size_t& index );

		void invalidate();

		bool inParentTree( Node* parent ) const;

		Node* findChildName( const std::string& name, const FileSystemModel& model,
							 bool forceRefresh = false );

		Int64 findChildRowFromInternalData( void* internalData, const FileSystemModel& model,
											bool forceRefresh = false );

		Int64 findChildRowFromName( const std::string& name, const FileSystemModel& model,
									bool forceRefresh = false );

		bool refresh( const FileSystemModel& model );

		~Node();

		FileSystemModel::Node* childWithPathExists( const std::string& path );

		Uint32 getHash() const { return mHash; }

	  private:
		friend class FileSystemModel;

		Node() {}

		Node* createChild( const std::string& childName, const FileSystemModel& model );

		void rename( const FileInfo& file );

		void updateChildren( const FileInfo& oldParentFile, const FileInfo& newParentFile );

		friend class FileSystemModel;
		std::string mName;
		String mDisplayName;
		std::string mMimeType;
		Node* mParent{ nullptr };
		const FileSystemModel* mModel{ nullptr };
		Uint64 mId{ 0 };
		FileInfo mInfo;
		std::vector<Node*> mChildren;
		bool mHasTraversed{ false };
		bool mIsTraversing{ false };
		bool mQueuedForTraversal{ false };
		bool mInfoDirty{ true };
		Uint32 mHash{ 0 };

		ModelIndex index( const FileSystemModel& model, int column ) const;

		void cleanChildren();

		bool traverseIfNeeded( const FileSystemModel& );

		bool refreshIfNeeded( const FileSystemModel&,
							  const std::shared_ptr<ThreadPool>& threadPool = nullptr );

		bool fetchData( const String& fullPath );

		void updateMimeType();
	};

	static std::shared_ptr<FileSystemModel>
	New( const std::string& rootPath, const Mode& mode = Mode::FilesAndDirectories,
		 const DisplayConfig& displayConfig = DisplayConfig(), Translator* translator = nullptr,
		 std::shared_ptr<ThreadPool> threadPool = {} );

	const Mode& getMode() const { return mMode; }

	const std::string& getRootPath() const;

	void setRootPath( const std::string& rootPath );

	Node* getNodeFromPath( std::string path, bool folderNode = false, bool invalidateTree = true );

	std::string_view getNodeRelativePath( const Node* ) const;

	void reload();

	void refresh();

	void update();

	const Node& node( const ModelIndex& index ) const;

	/**
	 * @brief Returns the node for a valid index, or nullptr for a stale index
	 * (node deleted by a background refresh). An invalid index resolves to the
	 * root.
	 */
	const Node* nodePtr( const ModelIndex& index ) const;

	virtual size_t treeColumn() const { return Column::Name; }
	virtual size_t rowCount( const ModelIndex& = ModelIndex() ) const;
	virtual size_t columnCount( const ModelIndex& = ModelIndex() ) const;
	virtual bool hasChildren( const ModelIndex& = ModelIndex() ) const;
	virtual std::string columnName( const size_t& column ) const;
	virtual Variant data( const ModelIndex&, ModelRole role = ModelRole::Display ) const;
	virtual ModelIndex parentIndex( const ModelIndex& ) const;
	virtual ModelIndex index( int row, int column = 0,
							  const ModelIndex& parent = ModelIndex() ) const;

	virtual UIIcon* iconFor( const Node& node, const ModelIndex& index ) const;

	void setMode( const Mode& mode );

	const DisplayConfig& getDisplayConfig() const;

	void setDisplayConfig( const DisplayConfig& displayConfig );

	const ModelIndex& getPreviouslySelectedIndex() const;

	void setPreviouslySelectedIndex( const ModelIndex& previouslySelectedIndex );

	/**
	 * @brief Processes a filesystem event (add/delete/move/modified).
	 *
	 * Must be called from the main thread when views are attached: the method
	 * mutates view selections and metadata. ecode's FileSystemListener
	 * dispatches watcher events to the main thread before calling this; direct
	 * callers are responsible for the same requirement.
	 */
	bool handleFileEvent( const FileEvent& event );

	/**
	 * @brief Processes a filesystem event using metadata captured when the event was received.
	 *
	 * This avoids querying the filesystem from the main thread and preserves the state observed by
	 * an asynchronous listener even if a later event changes the path before this event is applied.
	 */
	bool handleFileEvent( const FileEvent& event, const FileInfo& file );

	/**
	 * @brief Applies ordered filesystem events immediately, but coalesces the full model update
	 * until the batch ends or changes model. Individual row operations, persistent indexes and
	 * selection maintenance are not deferred. Use on the main thread, within a single drain.
	 */
	class EE_API EventBatch {
	  public:
		EventBatch() = default;
		~EventBatch();

		EventBatch( const EventBatch& ) = delete;
		EventBatch& operator=( const EventBatch& ) = delete;

		bool handleFileEvent( std::shared_ptr<FileSystemModel> model, const FileEvent& event,
							  const FileInfo& file );

	  private:
		std::shared_ptr<FileSystemModel> mPendingModel;
		void flush();
	};

	virtual bool isValid( const ModelIndex& index ) const;

	virtual bool classModelRoleEnabled() { return true; }

	~FileSystemModel();

  protected:
	std::atomic<bool> mInitOK;
	std::atomic<bool> mShuttingDown{ false };
	std::string mRootPath;
	std::string mRealRootPath;
	std::unique_ptr<Node> mRoot{ nullptr };
	Mode mMode{ Mode::FilesAndDirectories };
	DisplayConfig mDisplayConfig;
	std::array<std::string, Column::Count> mColumnNames;
	mutable std::shared_ptr<ThreadPool> mThreadPool;

	ModelIndex mPreviouslySelectedIndex{};

	Node* nodeRef( const ModelIndex& index ) const;

	bool isNodeAlive( const Node* node, Uint64 id ) const;

	mutable UnorderedSet<const Node*> mAliveNodes;
	mutable Uint64 mNextNodeId{ 1 };

	FileSystemModel( const std::string& rootPath, const Mode& mode,
					 const DisplayConfig& displayConfig, Translator* translator,
					 std::shared_ptr<ThreadPool> threadPool );

	size_t getFileIndex( Node* parent, const FileInfo& file, const Node* excludedNode = nullptr );

	bool handleFileEventLocked( const FileEvent& event, const FileInfo* preparedFile = nullptr );

	bool handleFileEvent( const FileEvent& event, const FileInfo* preparedFile,
						  bool notifyUpdate = true );

	void setupColumnNames( Translator* translator );
};

class EE_API DiskDrivesModel : public Model {
  public:
	enum Column {
		Icon = 0,
		Name,
		Count,
	};

	static std::shared_ptr<DiskDrivesModel> create( const std::vector<std::string>& data );

	static std::shared_ptr<DiskDrivesModel> create();

	virtual ~DiskDrivesModel() {}

	virtual size_t rowCount( const ModelIndex& ) const { return mData.size(); }

	virtual size_t columnCount( const ModelIndex& ) const { return 2; }

	virtual std::string columnName( const size_t& index ) const {
		return index == 0 ? "Icon" : "Name";
	}

	UIIcon* diskIcon() const;

	virtual Variant data( const ModelIndex& index, ModelRole role = ModelRole::Display ) const;

  private:
	explicit DiskDrivesModel( const std::vector<std::string>& data ) : mData( data ) {}

	std::vector<std::string> mData;
};

}}} // namespace EE::UI::Models

#endif // EE_UI_MODELS_FILESYSTEMMODEL_HPP
