#ifndef EEFM_FILEOPERATIONS_HPP
#define EEFM_FILEOPERATIONS_HPP

#include "pane.hpp"

#include <eepp/core/cancellationtoken.hpp>
#include <eepp/system/applications.hpp>
#include <eepp/vfs/removeprogress.hpp>
#include <eepp/vfs/transfer.hpp>
#include <eepp/vfs/virtualfilesystem.hpp>
#include <eepp/window/draganddrop.hpp>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace eefm {

using namespace EE::System;
using namespace EE::VFS;
using namespace EE::Window;

class App;

class PropertiesDialog;

class BulkRenameDialog;

class OperationsPopup;

/** @brief What eefm does with files: opening, the context menu, the clipboard, transfers, the
 * trash, renaming, creating and drops. */
class FileOperations {
  public:
	explicit FileOperations( App& app );

	~FileOperations();

	/** Opens a folder row (navigates there) or the selected files. */
	void openRow( FileTab* tab, size_t row );

	/** Opens the selected folders in new tabs of the pane. A single folder's tab is selected; a
	 * multiple selection stays in the background. Selections with files open nothing. */
	void openSelectionInNewTabs( FileTab* tab );

	/** Whether exactly one symbolic link is selected in the active tab. */
	bool canShowTarget() const;

	/** Resolves the selected link through the VFS and reveals its target in this tab. */
	void showTarget();

	/** Opens files with the chosen application, including archives. */
	void openWith( const std::vector<URI>& uris, Application app );

	void showContextMenu( FileTab* tab, bool background );

	/** Discards handler discovery for a context menu superseded by further input. */
	void cancelContextMenu() { ++mContextMenuGeneration; }

	void copySelection( bool cut );

	/** Copies the selected entries into their current folder without changing the clipboard. */
	void duplicateSelection();

	/** Copies or moves the selection to the other pane's current folder, preserving clipboard. */
	void transferSelectionToOtherPane( bool move );

	void paste( FileTab* tab, std::optional<URI> into = std::nullopt );

	void moveToTrash();

	void deleteSelection();

	void emptyTrash();

	/** Renames one item in place, or opens the bulk dialog for multiple items. */
	void renameSelection();

	/** A name typed in place: renames the entry. */
	void renameEntry( FileTab* tab, const VFSFileInfo& entry, const std::string& name );

	void newFolder( FileTab* tab );

	void showProperties( FileTab* tab );

	void openTerminalHere( FileTab* tab );

	/** Moves or copies eefm's current drag to the destination. */
	void dropInternalFiles( const URI& destination, int paneIndex );

	/** A file dropped from another application (one event per file), where it was dropped when
	 * the backend reports it. */
	void addDroppedFile( URI uri, std::optional<Vector2f> position );

	bool hasDroppedFiles() const { return !mDroppedFiles.empty(); }

	/** Copies the files dropped from other applications into the pane (or the folder row)
	 * where they were dropped. */
	void dropExternalFiles();

	/** Entries dragged out of Ark: Ark extracts them into the pane (or the folder row) where
	 * they were dropped. */
	void dropArchiveEntries( DataDrop drop );

	/** The local folder of the pane (or the folder row) under position, for a drop whose source
	 * writes the files itself (an archive manager extracting entries, a browser saving an
	 * image). A remote folder is refused, with an error. */
	std::optional<std::string> localDropFolder( Vector2f position );

	/** Toggles the live operations popup anchored to this pane's status indicator. */
	void showOperations( int paneIndex );

	/** Cancels the operations in this pane that support cancellation. */
	void cancelPaneOperations( int paneIndex );

	/** Cancels outstanding work before the VFS is destroyed. */
	void cancelOperations();

	/** Includes file jobs, background changes, and work in file operation dialogs. */
	bool hasRunningOperations() const;

  private:
	struct OpenWithApplications {
		std::vector<Application> registered;
		std::string ecode;
	};

	void buildContextMenu( FileTab* tab, bool background, Vector2f position,
						   OpenWithApplications apps );

	void addOpenWithMenu( UIPopUpMenu* menu, std::vector<URI> uris, bool folders,
						  OpenWithApplications apps );

	enum class TransferKind : Uint8 { Copy, Move, Extract, Compress, Decompress };

	/** One paste/drop/extraction: conflicts share decisions, and prompts are sequential. */
	struct TransferBatch {
		Uint64 conflictsSkipped{ 0 };
		UIWindow* dialog{ nullptr };
		std::optional<ConflictAction> files;
		std::optional<ConflictAction> folders;
		int pane{ 0 };
		TransferKind kind{ TransferKind::Copy };
		bool cancelled{ false };
	};

	struct ActiveTransfer {
		Transfer transfer;
		TransferProgressSubscription subscription;
		std::shared_ptr<TransferBatch> batch;
	};

	struct ActiveRemoval {
		CancellationSource cancel;
		std::shared_ptr<RemoveProgress> progress;
	};

	struct ActiveOperation {
		String label;
		TransferProgress progress;
		std::variant<std::monostate, ActiveTransfer, ActiveRemoval> work;
		int pane;

		bool canCancel() const;

		bool isCancelling() const;

		void cancel();
	};

	/** Where a drop lands: a folder row, else the folder of the pane under the pointer. */
	struct DropDestination {
		URI folder;
		int pane;
	};

	struct ClipboardFiles {
		std::vector<URI> uris;
		bool cut{ false };
	};

	/** The destination of a drop at position (the active pane's folder when no pane is there),
	 * which makes that pane the active one. */
	std::optional<DropDestination> dropDestination( Vector2f position );

	/** Runs the local programs among uris and opens the other files. */
	void openFiles( const std::vector<URI>& uris );

	/** Starts the program at path in its folder, after asking when confirm. */
	void runProgram( const std::string& path, bool confirm );

	/** Opens the files with their default applications. */
	void openDocuments( const std::vector<URI>& uris );

	void openWithCommand( const std::vector<URI>& uris );

	/** Downloads remote files to a local cache before calling done. */
	void withLocalFiles( const std::vector<URI>& uris,
						 std::function<void( std::vector<std::string> )> done );

	/** Files in the clipboard: copied here or in another file manager (text/uri-list, with the
	 * GNOME / KDE cut markers). */
	ClipboardFiles clipboardFiles() const;

	void restoreFromTrash( const std::vector<URI>& uris, int paneIndex );

	void startRemoval( std::vector<URI> selection, int paneIndex );

	void deleteNext( Uint64 id, std::vector<URI> selection );

	/** "X of Y items deleted", for a removal whose total is known. */
	String removedItemsText( const TransferProgress& progress ) const;

	void updateRemovalLabel( ActiveOperation& operation );

	void updateRemovalProgress();

	void renameMultiline( FileTab* tab, const VFSFileInfo& entry );

	void newTextFile( FileTab* tab );

	bool validateName( const std::string& name, const URI& directory );

	void dropFiles( const std::vector<URI>& uris, const URI& destination, int paneIndex, bool copy,
					std::optional<Uint16> releaseModifiers = {} );

	void transferFiles( const std::vector<URI>& sources, const URI& destination, bool move,
						int paneIndex );

	void extractArchive( const URI& file, const URI& destination, int paneIndex );

	void decompressFile( const URI& file, Compression::Mode mode, int paneIndex );

	/** Selects an unused ZIP name, numbering collisions before starting the transfer. */
	void compressFiles( std::vector<URI> sources, URI destination, int paneIndex,
						Uint64 suffix = 0 );

	/** @param destination What the transfer creates; any of its entries when there are several. */
	void trackTransfer( Transfer transfer, URI destination,
						const std::shared_ptr<TransferBatch>& batch, String label );

	/** Copies, moves or extracts entries that go to the same folder, as one operation. */
	void startTransfer( std::vector<TransferEntry> entries,
						const std::shared_ptr<TransferBatch>& batch );

	void cancelOperation( Uint64 id );

	void finishOperation( Uint64 id );

	void updateOperations();

	/** Shows new transfer progress after the update interval, together with what arrives meanwhile.
	 */
	void queueProgressUpdate();

	void reportError( const String& action, const VFSError& error );

	/** Runs a desktop trash job on the local I/O pool and reports its result on the UI thread. */
	void runTrashOperation( int paneIndex, URI uri, String label, String errorTitle,
							std::function<std::string()> work );

	App& mApp;
	UISceneNode* mUI;
	VirtualFileSystem* mVFS;
	std::map<Uint64, ActiveOperation> mOperations;
	std::vector<std::weak_ptr<PropertiesDialog>> mProperties;
	std::vector<std::weak_ptr<BulkRenameDialog>> mRenames;
	std::weak_ptr<OperationsPopup> mOperationsPopup;
	Uint64 mLastOperationId{ 0 };
	/** Rejects application discovery results from superseded context menu requests. */
	Uint64 mContextMenuGeneration{ 0 };
	/** Fallback for backends without clipboard MIME data: the files copied here, while the
	 * clipboard text is still mClipboardText. */
	std::vector<URI> mClipboard;
	std::string mClipboardText;
	bool mClipboardCut{ false };
	bool mProgressUpdateQueued{ false };
	/** UI-thread count for work without a row in the operations popup. */
	Uint32 mPendingOperations{ 0 };
	Uint32 mRunningRemovals{ 0 };
	/** Files dropped from other applications in the current frame, and where. */
	std::vector<URI> mDroppedFiles;
	std::optional<Vector2f> mDropPosition;
};

} // namespace eefm

#endif
