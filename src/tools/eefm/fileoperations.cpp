#include "fileoperations.hpp"
#include "arkdrop.hpp"
#include "bulkrenamedialog.hpp"
#include "config.hpp"
#include "desktopintegration.hpp"
#include "dialogs.hpp"
#include "eefm.hpp"
#include "location.hpp"
#include "mime.hpp"
#include "openwithdialog.hpp"
#include "operationspopup.hpp"
#include "panemanager.hpp"
#include "placescontroller.hpp"
#include "previewpanel.hpp"
#include "propertiesdialog.hpp"
#include "trash.hpp"
#include <atomic>
#include <eepp/system/applications.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sha1.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uitextedit.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/vfs/path.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/input.hpp>
#include <utility>

namespace eefm {

using namespace EE::VFS;

namespace {

const auto RemovalProgressAction = String::hash( "eefm-removal-progress" );
const auto TransferProgressAction = String::hash( "eefm-transfer-progress" );

} // namespace

FileOperations::FileOperations( App& app ) : mApp( app ), mUI( app.ui() ), mVFS( app.vfs() ) {}

FileOperations::~FileOperations() = default;

bool FileOperations::ActiveOperation::canCancel() const {
	return !std::holds_alternative<std::monostate>( work );
}

bool FileOperations::ActiveOperation::isCancelling() const {
	if ( auto* transfer = std::get_if<ActiveTransfer>( &work ) )
		return transfer->batch->cancelled;
	if ( auto* removal = std::get_if<ActiveRemoval>( &work ) )
		return removal->cancel.isCancellationRequested();
	return false;
}

void FileOperations::ActiveOperation::cancel() {
	if ( auto* transfer = std::get_if<ActiveTransfer>( &work ) ) {
		transfer->batch->cancelled = true;
		transfer->transfer.cancel();
	} else if ( auto* removal = std::get_if<ActiveRemoval>( &work ) ) {
		removal->cancel.cancel();
	}
}

void FileOperations::cancelOperations() {
	cancelContextMenu();
	if ( mRunningRemovals > 0 ) {
		mUI->removeActionsByTag( RemovalProgressAction );
		mRunningRemovals = 0;
	}
	if ( mProgressUpdateQueued ) {
		mUI->removeActionsByTag( TransferProgressAction );
		mProgressUpdateQueued = false;
	}
	if ( auto popup = mOperationsPopup.lock() )
		popup->close();
	mOperationsPopup.reset();
	for ( auto& entry : mOperations )
		entry.second.cancel();
	mOperations.clear();
	for ( auto& weak : mProperties ) {
		if ( auto dialog = weak.lock() )
			dialog->cancel();
	}
	mProperties.clear();
	for ( auto& weak : mRenames ) {
		if ( auto dialog = weak.lock() )
			dialog->cancel();
	}
	mRenames.clear();
}

bool FileOperations::hasRunningOperations() const {
	if ( !mOperations.empty() || mPendingOperations > 0 )
		return true;
	// Size measurements in properties dialogs are read-only: only applied changes count.
	return std::any_of( mRenames.begin(), mRenames.end(),
						[]( const auto& weak ) {
							auto dialog = weak.lock();
							return dialog && dialog->isRunning();
						} ) ||
		   std::any_of( mProperties.begin(), mProperties.end(), []( const auto& weak ) {
			   auto dialog = weak.lock();
			   return dialog && dialog->isApplying();
		   } );
}

void FileOperations::showOperations( int paneIndex ) {
	if ( auto popup = mOperationsPopup.lock(); popup && popup->isOpen() ) {
		const bool samePane = popup->pane() == paneIndex;
		popup->close();
		if ( samePane )
			return;
	}
	if ( std::none_of( mOperations.begin(), mOperations.end(), [paneIndex]( const auto& entry ) {
			 return entry.second.pane == paneIndex;
		 } ) ) {
		return;
	}
	auto popup = OperationsPopup::show( *mUI, *mApp.panes().pane( paneIndex ).transferText,
										paneIndex, [this]( Uint64 id ) { cancelOperation( id ); } );
	mOperationsPopup = popup;
	updateOperations();
}

void FileOperations::cancelOperation( Uint64 id ) {
	auto it = mOperations.find( id );
	if ( it == mOperations.end() )
		return;
	it->second.cancel();
	updateOperations();
}

void FileOperations::cancelPaneOperations( int paneIndex ) {
	for ( auto& entry : mOperations ) {
		if ( entry.second.pane == paneIndex )
			entry.second.cancel();
	}
	updateOperations();
}

void FileOperations::addDroppedFile( URI uri, std::optional<Vector2f> position ) {
	mDroppedFiles.push_back( std::move( uri ) );
	// Input has processed this frame's motion; the scene dispatcher updates afterward.
	mDropPosition =
		position
			? *position
			: mApp.window()->getInput()->getMousePosFromView( mApp.window()->getDefaultView() );
}

void FileOperations::reportError( const String& action, const VFSError& error ) {
	if ( error.is( VFSErrorCode::Cancelled ) )
		return;
	Dialogs::showError( mUI,
						String::format( mUI->i18n( "eefm_operation_error", "%s:\n%s" ).toUtf8(),
										action.toUtf8(), error.toString() ) );
}

void FileOperations::runTrashOperation( int paneIndex, URI uri, String label, String errorTitle,
										std::function<std::string()> work ) {
	const auto id = ++mLastOperationId;
	const auto path = uri.getFSPath();
	mOperations.emplace( id, ActiveOperation{ std::move( label ),
											  TransferProgress{ .currentSource = std::move( uri ) },
											  {},
											  paneIndex } );
	updateOperations();
	// Where the VFS runs the calls on path: on a network mount that stopped answering, the work
	// fails after the timeout instead of holding one of eefm's threads.
	mVFS->localIO()
		.submitResolved<std::string>(
			path, false,
			[work = std::move( work )]() -> VFSResult<std::string> { return Ok( work() ); } )
		.then( mApp.executor(), [this, id, errorTitle = std::move( errorTitle )](
									VFSResult<std::string> result ) {
			finishOperation( id );
			const std::string error =
				result ? std::move( result ).value() : std::move( result ).error().message;
			if ( !error.empty() ) {
				Dialogs::showError(
					mUI, String::format( mUI->i18n( "eefm_operation_error", "%s:\n%s" ).toUtf8(),
										 errorTitle.toUtf8(), error ) );
			}
		} );
}

// ---------------------------------------------------------------------------------------------
// Opening
// ---------------------------------------------------------------------------------------------

void FileOperations::openRow( FileTab* tab, size_t row ) {
	if ( row >= tab->model->rowCount() )
		return;
	if ( tab->model->entry( row ).isDirectory() ) {
		mApp.panes().navigate( tab, tab->model->entryURI( row ) );
		return;
	}
	const URI entry = tab->model->entryURI( row );
	if ( URI archive = Location::archiveRoot( entry, Location::ArchiveOpen::Default );
		 !archive.empty() ) {
		mApp.panes().navigate( tab, archive );
		return;
	}
	// Enter / double click on a multiple selection opens all the selected files.
	auto rows = tab->selectedRows();
	if ( std::find( rows.begin(), rows.end(), row ) == rows.end() )
		rows = { row };
	std::vector<URI> files;
	for ( size_t selected : rows ) {
		if ( !tab->model->entry( selected ).isDirectory() )
			files.push_back( tab->model->entryURI( selected ) );
	}
	openFiles( files );
}

void FileOperations::openSelectionInNewTabs( FileTab* tab ) {
	const auto rows = tab->selectedRows();
	for ( size_t row : rows ) {
		if ( !tab->model->entry( row ).isDirectory() )
			return;
	}
	const bool select = rows.size() == 1;
	for ( size_t row : rows ) {
		FileTab* opened = mApp.panes().openTab( *tab->pane, tab->model->entryURI( row ), select );
		if ( select && opened )
			opened->view->setFocus();
	}
}

bool FileOperations::canShowTarget() const {
	if ( !mApp.panes().ready() )
		return false;
	auto* tab = mApp.panes().currentTab();
	if ( !tab || tab->view->getSelection().size() != 1 )
		return false;
	const auto index = tab->view->getSelection().first();
	return index.row() >= 0 && static_cast<size_t>( index.row() ) < tab->model->rowCount() &&
		   tab->model->entry( index.row() ).isSymlink();
}

void FileOperations::showTarget() {
	if ( !canShowTarget() )
		return;
	auto* tab = mApp.panes().currentTab();
	URI link = tab->model->entryURI( tab->view->getSelection().first().row() );
	std::weak_ptr<VFSDirectoryModel> model = tab->model;
	// Keep only the resolved URI and hidden flag; metadata reads stay with the provider.
	using Target = std::pair<URI, bool>;
	mVFS->canonicalize( link )
		.thenDroppable(
			mApp.executor(),
			[vfs = mVFS]( VFSResult<URI>&& resolved ) -> VFSTask<Target> {
				if ( !resolved )
					return VFSTask<Target>::ready( Err( std::move( resolved ).error() ) );
				URI uri = std::move( resolved ).value();
				auto metadata = vfs->stat( uri );
				return std::move( metadata )
					.then( [uri = std::move( uri )](
							   VFSResult<VFSFileInfo>&& info ) mutable -> VFSResult<Target> {
						if ( !info )
							return Err( std::move( info ).error() );
						return Ok( Target{ std::move( uri ), info.value().hidden } );
					} );
			} )
		.thenDroppable( mApp.executor(), [this, tab, model,
										  link = std::move( link )]( VFSResult<Target>&& result ) {
			// Closing/navigating the tab or changing its selection supersedes this reveal.
			auto owner = model.lock();
			if ( !owner || mApp.panes().currentTab() != tab || tab->model != owner ||
				 !canShowTarget() ||
				 tab->model->entryURI( tab->view->getSelection().first().row() ) != link )
				return;
			if ( !result ) {
				reportError( mUI->i18n( "eefm_show_target", "Show Target" ), result.error() );
				return;
			}
			auto [target, hidden] = std::move( result ).value();
			// A reveal must remain visible even with a locked name filter or hidden files off.
			tab->pane->filterInput->setText( "" );
			if ( hidden )
				mApp.setShowHidden( true );
			tab->selectLater( Location::entryName( target ) );
			mApp.panes().navigate( tab, Location::parent( target ) );
			tab->view->setFocus();
		} );
}

namespace {

/** Where remote files are downloaded to be opened: private to the user (the shared /tmp is
 * not, on Linux and BSD). */
std::string remoteCacheDirectory() {
	std::string cache = Sys::getCachePath( "eefm" );
	FileSystem::dirAddSlashAtEnd( cache );
	cache += "remote/";
	return cache;
}

void downloadLocalCopies( VirtualFileSystem* vfs, Executor& executor, UISceneNode* ui,
						  const std::vector<URI>& uris,
						  std::function<void( std::vector<std::string> )> done ) {
	// All completions run on the UI executor. The extra count keeps synchronous failures from
	// finishing the group before every input has been scheduled.
	struct Pending {
		std::vector<std::string> paths;
		std::function<void( std::vector<std::string> )> done;
		size_t remaining;

		void complete() {
			if ( --remaining != 0 )
				return;
			paths.erase( std::remove_if( paths.begin(), paths.end(),
										 []( const std::string& path ) { return path.empty(); } ),
						 paths.end() );
			done( std::move( paths ) );
		}
	};
	auto pending = std::make_shared<Pending>(
		Pending{ std::vector<std::string>( uris.size() ), std::move( done ), uris.size() + 1 } );
	for ( size_t i = 0; i < uris.size(); ++i ) {
		if ( uris[i].getScheme() == "file" ) {
			pending->paths[i] = uris[i].getFSPath();
			pending->complete();
			continue;
		}
		// Each open gets a fresh private folder. Fail on any collision: never overwrite a
		// copy an external editor may have changed, including copies from earlier processes.
		static std::atomic<Uint64> serial{ 0 };
		std::string cache =
			remoteCacheDirectory() + SHA1::fromString( uris[i].toString() ).toHexString() + "/" +
			String::toString( Sys::getProcessID() ) + "-" + String::toString( Sys::getTicks() ) +
			"-" + String::toString( ++serial ) + "/";
		std::string local = cache + uris[i].getLastPathSegment();
		CopyOptions options;
		options.overwrite = OverwritePolicy::Fail;
		options.preservePermissions = false;
		// Cache directories may themselves live on a mount: create them through the VFS so
		// neither directory creation nor downloading blocks the UI thread.
		vfs->makeDirs( URI::fromFSPath( cache ), MkDirOptions{ 0700 } )
			.then( executor,
				   [vfs, source = uris[i], local,
					options]( VFSResult<void>&& made ) -> VFSTask<TransferResult> {
					   if ( !made )
						   return readyError<TransferResult>( std::move( made ).error() );
					   return vfs->copy( source, URI::fromFSPath( local ), options ).completion();
				   } )
			.then( executor, [pending, local = std::move( local ), i,
							  ui]( VFSResult<TransferResult>&& result ) mutable {
				if ( result && result.value().partial() ) {
					Dialogs::showMessage(
						ui->i18n( "eefm_local_copy_failed", "Could Not Open Local Copy" ),
						ui->i18n( "eefm_local_copy_incomplete",
								  "The file could not be copied completely. Its type may be "
								  "unsupported." ) );
				} else if ( result ) {
					pending->paths[i] = std::move( local );
				} else if ( !result.error().is( VFSErrorCode::Cancelled ) ) {
					Dialogs::showError( ui, String::format( ui->i18n( "eefm_download_failed",
																	  "Could not download %s:\n%s" )
																.toUtf8(),
															FileSystem::fileNameFromPath( local ),
															result.error().toString() ) );
				}
				pending->complete();
			} );
	}
	pending->complete();
}

} // namespace

void FileOperations::withLocalFiles( const std::vector<URI>& uris,
									 std::function<void( std::vector<std::string> )> done ) {
	if ( uris.empty() )
		return;
	// Every download may fail: open only what is left, if anything.
	auto open = [done = std::move( done )]( std::vector<std::string> paths ) {
		if ( !paths.empty() )
			done( std::move( paths ) );
	};
	if ( std::none_of( uris.begin(), uris.end(),
					   []( const URI& uri ) { return uri.getScheme() != "file"; } ) ) {
		downloadLocalCopies( mVFS, mApp.executor(), mUI, uris, std::move( open ) );
		return;
	}
	Dialogs::confirm(
		mUI, mUI->i18n( "eefm_open_local_copy", "Open Local Copy" ),
		String::format( mUI->i18n( "eefm_local_copy_question",
								   "These files will open as local copies. Changes are not "
								   "uploaded to the original location. Each open creates a new "
								   "copy; previous copies remain in %s. Continue?" )
							.toUtf8(),
						remoteCacheDirectory() ),
		[this, uris, open = std::move( open )]( bool accepted ) mutable {
			if ( !accepted )
				return;
			++mPendingOperations;
			downloadLocalCopies(
				mVFS, mApp.executor(), mUI, uris,
				[this, open = std::move( open )]( std::vector<std::string> paths ) {
					--mPendingOperations;
					open( std::move( paths ) );
				} );
		} );
}

void FileOperations::openFiles( const std::vector<URI>& uris ) {
	if ( uris.empty() )
		return;
	// Local programs run instead (as in other file managers). Only local ones: a downloaded
	// copy of a remote file is opened.
	auto local = std::find_if( uris.begin(), uris.end(),
							   []( const URI& uri ) { return uri.getScheme() == "file"; } );
	if ( local == uris.end() ) {
		openDocuments( uris );
		return;
	}
	// Telling them apart reads the files, each where the VFS reads it (files in one folder can
	// link into different mounts): a file whose mount stopped answering opens as a document.
	using Kind = DesktopIntegration::ExecutableKind;
	// Shared by the checks, and joined on the UI thread: no lock needed.
	struct Pending {
		std::vector<URI> uris;
		std::vector<Kind> kinds;
		size_t remaining;
	};
	auto pending = std::make_shared<Pending>(
		Pending{ uris, std::vector<Kind>( uris.size(), Kind::None ), uris.size() } );
	auto checked = [this, pending] {
		if ( --pending->remaining != 0 )
			return;
		std::vector<URI> documents;
		for ( size_t i = 0; i < pending->uris.size(); ++i ) {
			if ( pending->kinds[i] == Kind::None )
				documents.push_back( pending->uris[i] );
			else
				runProgram( pending->uris[i].getFSPath(), pending->kinds[i] == Kind::Script );
		}
		openDocuments( documents );
	};
	for ( size_t i = 0; i < uris.size(); ++i ) {
		if ( uris[i].getScheme() != "file" ) {
			checked();
			continue;
		}
		std::string path = uris[i].getFSPath();
		mVFS->localIO()
			.submitResolved<Kind>( path, true,
								   [path]() -> VFSResult<Kind> {
									   return Ok( DesktopIntegration::executableKind( path ) );
								   } )
			.thenDroppable( mApp.executor(), [pending, checked, i]( VFSResult<Kind> kind ) {
				if ( kind )
					pending->kinds[i] = kind.value();
				checked();
			} );
	}
}

void FileOperations::runProgram( const std::string& path, bool confirm ) {
	auto run = [this, path] {
		if ( !Applications::spawn( { path }, FileSystem::fileRemoveFileName( path ) ) )
			Dialogs::showError(
				mUI, String::format( mUI->i18n( "eefm_run_failed", "Could not run %s" ).toUtf8(),
									 path ) );
	};
	if ( !confirm ) {
		run();
		return;
	}
	// A script can be anything downloaded with the execute permission: ask first.
	Dialogs::confirm( mUI, mUI->i18n( "eefm_run_script", "Run Script" ),
					  String::format( mUI->i18n( "eefm_run_script_question",
												 "\"%s\" is an executable script. Run it?" )
										  .toUtf8()
										  .c_str(),
									  FileSystem::fileNameFromPath( path ).c_str() ),
					  [run]( bool accepted ) {
						  if ( accepted )
							  run();
					  } );
}

void FileOperations::openDocuments( const std::vector<URI>& uris ) {
	if ( uris.empty() )
		return;
	withLocalFiles( uris, [this]( std::vector<std::string> paths ) {
		for ( const auto& path : paths ) {
#if EE_PLATFORM != EE_PLATFORM_MACOS && EE_PLATFORM != EE_PLATFORM_WIN
			const std::string& mime =
				MimeDatabase::instance().typeForName( FileSystem::fileNameFromPath( path ) );
			auto app = Applications::defaultFor( URI::fromFSPath( path ),
												 MimeDatabase::instance().withParents( mime ) );
			if ( app && Applications::launch( *app, { path } ) )
				continue;
#endif
			// The native opener resolves the system default, including per-file overrides.
			if ( !Engine::instance()->openURI( URI::fromFSPath( path ).toString() ) )
				Dialogs::showError(
					mUI,
					String::format(
						mUI->i18n( "eefm_no_application", "No application can open %s" ).toUtf8(),
						path ) );
		}
	} );
}

void FileOperations::openWithCommand( const std::vector<URI>& uris ) {
	Dialogs::promptText(
		mUI, mUI->i18n( "eefm_open_with", "Open With" ),
		mUI->i18n( "eefm_open_with_command", "Command to open the files with:" ), "", false,
		[this, uris]( std::optional<std::string> command ) {
			if ( !command || String::trim( *command ).empty() )
				return;
			withLocalFiles( uris,
							[this, command = *command]( std::vector<std::string> paths ) {
								if ( !Applications::launchCommand( command, paths ) ) {
									Dialogs::showError(
										mUI, String::format( mUI->i18n( "eefm_run_command_failed",
																		"Could not run \"%s\"" )
																 .toUtf8(),
															 command ) );
								}
							} );
		} );
}

void FileOperations::openWith( const std::vector<URI>& uris, Application app ) {
	withLocalFiles(
		uris, [this, app = std::move( app )]( std::vector<std::string> paths ) {
			mApp.pool()
				->submit( [app = std::move( app ), paths = std::move( paths )]() mutable {
					return Applications::launch( app, paths ) ? std::string{}
															  : std::move( app.name );
				} )
				.then( mApp.executor(), [this]( std::string&& error ) {
					if ( !error.empty() )
						Dialogs::showError(
							mUI, String::format( mUI->i18n( "eefm_open_application_failed",
															"Could not open the files with %s" )
													 .toUtf8(),
												 error ) );
				} );
		} );
}

void FileOperations::openTerminalHere( FileTab* tab ) {
	URI uri = tab->model->uri();
	auto rows = tab->selectedRows();
	if ( rows.size() == 1 && tab->model->entry( rows[0] ).isDirectory() )
		uri = tab->model->entryURI( rows[0] );
	if ( uri.getScheme() != "file" ) {
		Dialogs::showError( mUI, mUI->i18n( "eefm_terminal_local_only",
											"A terminal can only be opened in local folders." ) );
		return;
	}
	if ( !DesktopIntegration::openTerminal( uri.getFSPath() ) )
		Dialogs::showError( mUI, mUI->i18n( "eefm_terminal_not_found",
											"No terminal emulator was found (set $TERMINAL)." ) );
}

// ---------------------------------------------------------------------------------------------
// Context menus
// ---------------------------------------------------------------------------------------------

void FileOperations::showContextMenu( FileTab* tab, bool background ) {
	const auto generation = ++mContextMenuGeneration;
	const auto position = mApp.window()->getInput()->getMousePos().asFloat();
	const auto rows = background ? std::vector<size_t>{} : tab->selectedRows();
	background = rows.empty();
	const auto& directory = tab->model->uri();
	const auto isFolder = [tab]( size_t row ) { return tab->model->entry( row ).isDirectory(); };
	const bool folders =
		directory.getScheme() == "file" && std::all_of( rows.begin(), rows.end(), isFolder );
	if ( !folders && ( background || std::any_of( rows.begin(), rows.end(), isFolder ) ) ) {
		buildContextMenu( tab, background, position, {} );
		return;
	}
	auto uris = background ? std::vector<URI>{ directory } : tab->selectedURIs();
	std::weak_ptr<VFSDirectoryModel> model = tab->model;
	// Launch Services (and an XDG database's first load) can touch disk. Keep the queries
	// off the UI thread and own their inputs until the worker and UI continuation finish.
	auto discover = [uri = uris.front(),
					 mime = folders
								? std::string( "inode/directory" )
								: MimeDatabase::instance().typeOf( tab->model->entry( rows[0] ) ),
					 folders]() -> VFSResult<OpenWithApplications> {
		OpenWithApplications apps;
#if EE_PLATFORM == EE_PLATFORM_WIN
		// Windows association discovery takes a filename extension.
		if ( !folders )
#endif
			apps.registered =
				Applications::forFile( uri, MimeDatabase::instance().withParents( mime ) );
		if ( folders && std::none_of( apps.registered.begin(), apps.registered.end(),
									  []( const Application& app ) {
										  return String::iequals( app.name, "ecode" );
									  } ) ) {
			apps.ecode = Sys::which( "ecode", { Sys::getProcessPath() } );
		}
		return Ok( std::move( apps ) );
	};
	// A native file may live on a disconnected network mount. Its metadata lookup uses
	// the same isolated, time-limited lane as other local VFS reads.
	auto task = uris.front().getScheme() == "file"
					? mVFS->localIO().submitResolved<OpenWithApplications>(
						  uris.front().getFSPath(), true, std::move( discover ) )
					: mApp.pool()->submit( std::move( discover ) );
	std::move( task ).thenDroppable(
		mApp.executor(), [this, tab, model, generation, position, background,
						  uris = std::move( uris )]( VFSResult<OpenWithApplications>&& result ) {
			// A tab may close or navigate while discovery runs. The weak model is checked
			// before dereferencing the borrowed tab, and a changed selection invalidates it.
			auto owner = model.lock();
			if ( generation != mContextMenuGeneration || !owner ||
				 mApp.panes().currentTab() != tab || tab->model != owner )
				return;
			if ( background ? tab->model->uri() != uris.front()
							: !tab->view->hasFocusWithin() || tab->selectedURIs() != uris )
				return;
			buildContextMenu( tab, background, position,
							  result ? std::move( result ).value() : OpenWithApplications{} );
		} );
}

void FileOperations::addOpenWithMenu( UIPopUpMenu* menu, std::vector<URI> uris, bool folders,
									  OpenWithApplications apps ) {
	auto* with = UIPopUpMenu::New();
	for ( size_t i = 0; i < apps.registered.size(); ++i ) {
		const auto& app = apps.registered[i];
		auto* item = with->add( String::fromUtf8( app.name ) );
		item->setId( "app" )->setData( i );
		mApp.setApplicationIcon( item, app );
	}
	if ( !apps.ecode.empty() )
		with->add( "ecode" )->setId( "open-in-ecode" );
	if ( with->getCount() > 0 )
		with->addSeparator();
	with->add( mUI->i18n( "eefm_choose_application", "Choose Application..." ) )
		->setId( "other-app" );
	menu->addSubMenu( mUI->i18n( "eefm_open_with", "Open With" ), nullptr, with )
		->setId( "open-with" );
	with->on( Event::OnItemClicked, [this, uris = std::move( uris ), folders,
									 apps = std::move( apps )]( const Event* event ) mutable {
		const auto& id = event->getNode()->getId();
		if ( id == "app" ) {
			size_t index = static_cast<size_t>( event->getNode()->getData() );
			if ( index < apps.registered.size() )
				openWith( uris, std::move( apps.registered[index] ) );
		} else if ( id == "open-in-ecode" ) {
			std::vector<std::string> argv;
			argv.reserve( uris.size() + 1 );
			argv.push_back( std::move( apps.ecode ) );
			for ( const auto& uri : uris )
				argv.push_back( uri.getFSPath() );
			mApp.pool()
				->submit( [argv = std::move( argv )] { return Applications::spawn( argv ); } )
				.thenDroppable( mApp.executor(), [this]( bool launched ) {
					if ( !launched ) {
						Dialogs::showError( mUI,
											String::format( mUI->i18n( "eefm_run_command_failed",
																	   "Could not run \"%s\"" )
																.toUtf8(),
															"ecode" ) );
					}
				} );
		} else if ( id == "other-app" ) {
			OpenWithDialog::show(
				mApp, std::move( uris ), std::move( apps.registered ), folders,
				[this]( const std::vector<URI>& files, Application application ) {
					openWith( files, std::move( application ) );
				},
				[this]( const std::vector<URI>& files ) { openWithCommand( files ); } );
		}
	} );
}

void FileOperations::buildContextMenu( FileTab* tab, bool background, Vector2f position,
									   OpenWithApplications applications ) {
	UIPopUpMenu* menu = UIPopUpMenu::New();
	menu->setCloseOnHide( true );
	// Enter is handled natively by UITableView rather than a scene command.
	const auto openShortcut = mUI->getKeyBindings().getShortcutString( { KEY_RETURN }, true );
	auto rows = background ? std::vector<size_t>{} : tab->selectedRows();
	auto uris = background ? std::vector<URI>{} : tab->selectedURIs();
	bool inTrash = Trash::contains( tab->model->uri() );
	const bool local = tab->model->uri().getScheme() == "file";
	bool allFolders = !rows.empty(), anyFolder = false;
	for ( size_t row : rows ) {
		bool dir = tab->model->entry( row ).isDirectory();
		allFolders = allFolders && dir;
		anyFolder = anyFolder || dir;
	}
	// Create New is offered on items too (as Dolphin): with a full, scrolled list there may be
	// no empty space to right click. It creates in the current folder.
	auto addCreateNew = [this, menu, tab] {
		UIPopUpMenu* create = UIPopUpMenu::New();
		create
			->add( mUI->i18n( "eefm_new_folder", "Folder..." ), mApp.menuIcon( "folder-add" ),
				   mApp.getKeybind( "new-folder" ) )
			->setId( "new-folder" );
		create
			->add( mUI->i18n( "eefm_new_text_file", "Text File..." ), mApp.menuIcon( "file-add" ) )
			->setId( "new-file" );
		create->on( Event::OnItemClicked, [this, tab]( const Event* event ) {
			std::string id( event->getNode()->getId() );
			if ( id == "new-folder" )
				newFolder( tab );
			else if ( id == "new-file" )
				newTextFile( tab );
		} );
		menu->addSubMenu( mUI->i18n( "eefm_create_new", "Create New" ), mApp.menuIcon( "file-add" ),
						  create );
		menu->addSeparator();
	};
	std::optional<Application> defaultApp;
	std::optional<Compression::Mode> decompression;
	const bool archive =
		!anyFolder && !uris.empty() &&
		!Location::archiveRoot( uris.front(), Location::ArchiveOpen::Default ).empty();
	const bool archiveDocument = !archive && !anyFolder && uris.size() == 1 &&
								 !Location::archiveRoot( uris.front() ).empty();
	if ( !rows.empty() ) {
		if ( !anyFolder ) {
			const auto& apps = applications.registered;
			if ( archive ) {
				menu->add( mUI->i18n( "eefm_open_in_eefm", "Open in eefm" ),
						   mApp.menuIcon( "eefm" ), openShortcut )
					->setId( "open-in-eefm" );
			}
			if ( !archive || !apps.empty() ) {
				String openText =
					apps.empty()
						? mUI->i18n( "eefm_open", "Open" )
						: String( String::format(
							  mUI->i18n( "eefm_open_with_application", "Open with %s" ).toUtf8(),
							  apps[0].name.c_str() ) );
				auto* item = menu->add( openText, mApp.menuIcon( "action-open-with" ),
										archive ? "" : openShortcut );
				item->setId( apps.empty() ? "open" : "open-app" );
				if ( !apps.empty() )
					mApp.setApplicationIcon( item, apps.front() );
			}
			if ( archiveDocument )
				menu->add( mUI->i18n( "eefm_browse_contents", "Browse Contents" ),
						   mApp.menuIcon( "mime-archive" ) )
					->setId( "browse-contents" );
			// Keep the application named by the action, independently of archive navigation.
			if ( !apps.empty() )
				defaultApp = apps.front();
		} else if ( allFolders ) {
			menu->add( mUI->i18n( "eefm_open", "Open" ), mApp.menuIcon( "mime-folder" ),
					   openShortcut )
				->setId( "open" );
			menu->add( mUI->i18n( "eefm_open_new_tab", "Open in New Tab" ),
					   mApp.menuIcon( "action-new-tab" ), mApp.getKeybind( "open-new-tab" ) )
				->setId( "open-tab" );
			if ( mApp.isSplit() ) {
				menu->add( mUI->i18n( "eefm_open_other_pane", "Open in Other Pane" ),
						   mApp.menuIcon( "view-split" ) )
					->setId( "open-other" );
			}
		}
		if ( !anyFolder || ( allFolders && local ) )
			addOpenWithMenu( menu, uris, allFolders, std::move( applications ) );
		if ( !anyFolder && rows.size() == 1 ) {
			menu->add( mUI->i18n( "eefm_quick_look", "Quick Look" ), mApp.menuIcon( "eye" ),
					   mApp.getKeybind( "quick-look" ) )
				->setId( "quick-look" );
		}
		if ( rows.size() == 1 && tab->model->entry( rows[0] ).isSymlink() ) {
			menu->add( mUI->i18n( "eefm_show_target", "Show Target" ), mApp.menuIcon( "go-parent" ),
					   mApp.getKeybind( "show-target" ) )
				->setId( "show-target" );
		}
		if ( !inTrash && uris.size() == 1 && ( archive || archiveDocument ) ) {
			const URI file = uris[0];
			const std::string folderName = Location::archiveFolderName( file );
			const URI folder = file.getParent().withAppendedSegment( folderName );
			const int paneIndex = tab->pane->index;
			UIPopUpMenu* extract = UIPopUpMenu::New();
			extract
				->add( String::format(
					mUI->i18n( "eefm_extract_to_folder", "Extract to \"%s/\"" ).toUtf8(),
					folderName.c_str() ) )
				->setId( "extract-folder" );
			extract->add( mUI->i18n( "eefm_extract_here", "Extract Here" ) )
				->setId( "extract-here" );
			extract->add( mUI->i18n( "eefm_extract_to", "Extract To..." ) )->setId( "extract-to" );
			extract->on(
				Event::OnItemClicked, [this, file, folder, paneIndex]( const Event* event ) {
					const std::string& id = event->getNode()->getId();
					if ( id == "extract-here" ) {
						extractArchive( file, file.getParent(), paneIndex );
					} else if ( id == "extract-folder" ) {
						extractArchive( file, folder, paneIndex );
					} else if ( id == "extract-to" ) {
						Dialogs::promptText(
							mUI, mUI->i18n( "eefm_extract_to", "Extract To..." ),
							mUI->i18n( "eefm_extract_destination",
									   "Destination folder (path or URI):" ),
							Location::text( folder ).toUtf8(), false,
							[this, file, paneIndex]( std::optional<std::string> destination ) {
								if ( !destination || String::trim( *destination ).empty() )
									return;
								extractArchive( file, Location::parse( *destination ), paneIndex );
							} );
					}
				} );
			menu->addSubMenu( mUI->i18n( "eefm_extract", "Extract" ),
							  mApp.menuIcon( "mime-archive" ), extract );
		} else if ( !inTrash && uris.size() == 1 && rows.size() == 1 &&
					tab->model->entry( rows.front() ).isRegularFile() ) {
			const auto extension = FileSystem::fileExtension( uris.front().getPath() );
			if ( extension == "gz" )
				decompression = Compression::MODE_GZIP;
			else if ( extension == "br" )
				decompression = Compression::MODE_BROTLI;
			if ( decompression )
				menu->add( mUI->i18n( "eefm_decompress", "Decompress" ),
						   mApp.menuIcon( "mime-archive" ) )
					->setId( "decompress" );
		}
		if ( !inTrash && !uris.empty() ) {
			std::string name = uris.size() == 1
								   ? ( allFolders ? uris.front().getLastPathSegment()
												  : FileSystem::fileNameSplitExtension(
														uris.front().getLastPathSegment() )
														.first )
								   : Location::entryName( tab->model->uri() );
			// A ZIP selected for recompression must not suggest replacing itself.
			if ( uris.size() == 1 && !allFolders &&
				 FileSystem::fileExtension( uris.front().getLastPathSegment(), true ) == "zip" )
				name = uris.front().getLastPathSegment();
			if ( name.empty() )
				name = "Archive";
			name += ".zip";
			const URI directory = tab->model->uri();
			const URI target =
				( directory.getScheme() == "file" ? directory
												  : URI::fromFSPath( Sys::getUserDirectory() ) )
					.withAppendedSegment( name );
			const int paneIndex = tab->pane->index;
			auto* compress = UIPopUpMenu::New();
			compress
				->add( String::format(
					mUI->i18n( "eefm_compress_named", "Compress to \"%s\"" ).toUtf8(), name ) )
				->setId( "compress-zip" )
				->setEnabled( directory.getScheme() == "file" );
			compress->add( mUI->i18n( "eefm_compress_to", "Compress To..." ) )
				->setId( "compress-to" );
			compress->on( Event::OnItemClicked,
						  [this, sources = uris, target, paneIndex]( const Event* event ) mutable {
							  if ( event->getNode()->getId() == "compress-zip" ) {
								  compressFiles( std::move( sources ), target, paneIndex );
							  } else {
								  Dialogs::promptText(
									  mUI, mUI->i18n( "eefm_compress_to", "Compress To..." ),
									  mUI->i18n( "eefm_compress_destination",
												 "Archive destination (local path or file URI):" ),
									  Location::clipboardText( target ), false,
									  [this, sources = std::move( sources ),
									   paneIndex]( std::optional<std::string> name ) mutable {
										  if ( name && !String::trim( *name ).empty() )
											  compressFiles( std::move( sources ),
															 Location::parse( *name ), paneIndex );
									  } );
							  }
						  } );
			menu->addSubMenu( mUI->i18n( "eefm_compress", "Compress" ),
							  mApp.menuIcon( "mime-archive" ), compress )
				->setId( "compress" );
		}
		// After the open actions, as Dolphin.
		if ( menu->getCount() > 0 )
			menu->addSeparator();
		addCreateNew();
		menu->add( mUI->i18n( "eefm_cut", "Cut" ), mApp.menuIcon( "cut" ),
				   mApp.getKeybind( "cut" ) )
			->setId( "cut" );
		menu->add( mUI->i18n( "eefm_copy", "Copy" ), mApp.menuIcon( "copy" ),
				   mApp.getKeybind( "copy" ) )
			->setId( "copy" );
		if ( !inTrash ) {
			menu->add( mUI->i18n( "eefm_duplicate_here", "Duplicate Here" ),
					   mApp.menuIcon( "copy" ), mApp.getKeybind( "duplicate" ) )
				->setId( "duplicate" );
		}
		menu->add( mUI->i18n( "eefm_copy_to_other_view", "Copy to Other View" ),
				   mApp.menuIcon( "copy" ), mApp.getKeybind( "copy-to-other-view" ) )
			->setId( "copy-to-other-view" )
			->setEnabled( mApp.isSplit() );
		menu->add( mUI->i18n( "eefm_move_to_other_view", "Move to Other View" ),
				   mApp.menuIcon( "cut" ), mApp.getKeybind( "move-to-other-view" ) )
			->setId( "move-to-other-view" )
			->setEnabled( mApp.isSplit() );
		menu->add( mUI->i18n( "eefm_copy_location", "Copy Location" ),
				   mApp.menuIcon( "action-copy-location" ) )
			->setId( "copy-location" );
		if ( rows.size() == 1 && allFolders && !clipboardFiles().uris.empty() ) {
			menu->add( mUI->i18n( "eefm_paste_into", "Paste into Folder" ),
					   mApp.menuIcon( "paste" ) )
				->setId( "paste-into" );
		}
		menu->addSeparator();
		if ( !inTrash && mVFS->capabilities( tab->model->uri() ).has( VFSCapability::Rename ) ) {
			menu->add( mUI->i18n( "eefm_rename", "Rename..." ), mApp.menuIcon( "edit" ),
					   mApp.getKeybind( "rename" ) )
				->setId( "rename" );
		}
		if ( inTrash ) {
			menu->add( mUI->i18n( "eefm_restore", "Restore" ), mApp.menuIcon( "action-restore" ) )
				->setId( "restore" );
		} else if ( Trash::supported( uris[0] ) ) {
			menu->add( mUI->i18n( "eefm_move_to_trash", "Move to Trash" ),
					   mApp.menuIcon( "place-trash" ), mApp.getKeybind( "trash" ) )
				->setId( "trash" );
		}
		menu->add( mUI->i18n( "eefm_delete", "Delete" ), mApp.menuIcon( "delete-bin" ),
				   mApp.getKeybind( "delete" ) )
			->setId( "delete" );
		menu->addSeparator();
		if ( rows.size() == 1 && allFolders ) {
			menu->add( mUI->i18n( "eefm_add_to_places", "Add to Places" ),
					   mApp.menuIcon( "action-add-place" ) )
				->setId( "add-place" );
		}
	} else {
		addCreateNew();
		if ( local ) {
			addOpenWithMenu( menu, { tab->model->uri() }, true, std::move( applications ) );
			menu->addSeparator();
		}
		if ( !clipboardFiles().uris.empty() ) {
			menu->add( mUI->i18n( "eefm_paste", "Paste" ), mApp.menuIcon( "paste" ),
					   mApp.getKeybind( "paste" ) )
				->setId( "paste" );
		}
		menu->add( mUI->i18n( "eefm_copy_location", "Copy Location" ),
				   mApp.menuIcon( "action-copy-location" ) )
			->setId( "copy-current-location" );
		menu->add( mUI->i18n( "eefm_add_to_places", "Add to Places" ),
				   mApp.menuIcon( "action-add-place" ) )
			->setId( "add-current-place" );
		menu->addSeparator();
		menu->addCheckBox( mUI->i18n( "eefm_show_hidden", "Show Hidden Files" ), mApp.showHidden(),
						   mApp.getKeybind( "toggle-hidden" ) )
			->setId( "hidden" );
		if ( inTrash ) {
			menu->add( mUI->i18n( "eefm_empty_trash", "Empty Trash" ),
					   mApp.menuIcon( "place-trash" ) )
				->setId( "empty-trash" );
		}
		menu->add( mUI->i18n( "eefm_refresh", "Reload" ), mApp.menuIcon( "view-refresh" ),
				   mApp.getKeybind( "refresh" ) )
			->setId( "refresh" );
	}
	if ( local ) {
		menu->add( mUI->i18n( "eefm_open_terminal_here", "Open Terminal Here" ),
				   mApp.menuIcon( "action-terminal" ), mApp.getKeybind( "terminal" ) )
			->setId( "terminal" );
	}
	menu->add( mUI->i18n( "eefm_properties", "Properties" ), mApp.menuIcon( "action-properties" ),
			   mApp.getKeybind( "properties" ) )
		->setId( "properties" );

	menu->on( Event::OnItemClicked, [this, tab, uris, rows, decompression,
									 defaultApp = std::move( defaultApp )]( const Event* event ) {
		std::string id( event->getNode()->getId() );
		if ( id == "open" || id == "open-in-eefm" ) {
			if ( !rows.empty() )
				openRow( tab, rows[0] );
		} else if ( id == "browse-contents" ) {
			mApp.panes().navigate( tab, Location::archiveRoot( uris.front() ) );
		} else if ( id == "decompress" && decompression ) {
			decompressFile( uris.front(), *decompression, tab->pane->index );
		} else if ( id == "open-app" ) {
			if ( defaultApp )
				openWith( uris, *defaultApp );
		} else if ( id == "quick-look" ) {
			mApp.quickPreview().show( true );
		} else if ( id == "open-tab" ) {
			openSelectionInNewTabs( tab );
		} else if ( id == "show-target" ) {
			showTarget();
		} else if ( id == "open-other" ) {
			if ( auto* other =
					 mApp.panes().currentTab( mApp.panes().pane( 1 - tab->pane->index ) ) )
				mApp.panes().navigate( other, uris[0] );
		} else if ( id == "cut" || id == "copy" ) {
			copySelection( id == "cut" );
		} else if ( id == "duplicate" ) {
			duplicateSelection();
		} else if ( id == "copy-to-other-view" || id == "move-to-other-view" ) {
			transferSelectionToOtherPane( id == "move-to-other-view" );
		} else if ( id == "copy-location" ) {
			std::string text;
			for ( const auto& uri : uris )
				text += ( text.empty() ? "" : "\n" ) + Location::clipboardText( uri );
			mApp.window()->getClipboard()->setText( text );
		} else if ( id == "copy-current-location" ) {
			mApp.window()->getClipboard()->setText( Location::clipboardText( tab->model->uri() ) );
		} else if ( id == "paste" ) {
			paste( tab );
		} else if ( id == "paste-into" ) {
			paste( tab, uris[0] );
		} else if ( id == "rename" ) {
			renameSelection();
		} else if ( id == "trash" ) {
			moveToTrash();
		} else if ( id == "restore" ) {
			restoreFromTrash( uris, tab->pane->index );
		} else if ( id == "delete" ) {
			deleteSelection();
		} else if ( id == "add-place" ) {
			mApp.places().add( uris[0] );
		} else if ( id == "add-current-place" ) {
			mApp.places().add( tab->model->uri() );
		} else if ( id == "hidden" ) {
			mApp.setShowHidden( !mApp.showHidden() );
		} else if ( id == "empty-trash" ) {
			emptyTrash();
		} else if ( id == "refresh" ) {
			tab->model->reload();
		} else if ( id == "terminal" ) {
			openTerminalHere( tab );
		} else if ( id == "properties" ) {
			showProperties( tab );
		}
	} );
	menu->showAtScreenPosition( position );
}

// ---------------------------------------------------------------------------------------------
// Clipboard and transfers
// ---------------------------------------------------------------------------------------------

void FileOperations::copySelection( bool cut ) {
	auto* tab = mApp.panes().currentTab();
	if ( !tab )
		return;
	auto uris = tab->selectedURIs();
	if ( uris.empty() )
		return;
	// The formats file managers exchange: text/uri-list (with CRLF), GNOME's copied-files list
	// with the operation first, and KDE's cut marker. Text readers get the URIs, one per line.
	std::string uriList, text;
	for ( const auto& uri : uris ) {
		uriList += uri.toString() + "\r\n";
		text += ( text.empty() ? "" : "\n" ) + uri.toString();
	}
	std::vector<std::pair<std::string, std::string>> data{
		{ "text/uri-list", uriList },
		{ "x-special/gnome-copied-files", ( cut ? "cut\n" : "copy\n" ) + text },
	};
	if ( cut )
		data.emplace_back( "application/x-kde-cutselection", "1" );
	for ( const auto& mimeType : Clipboard::getTextMimeTypes() )
		data.emplace_back( mimeType, text );
	auto* clipboard = mApp.window()->getClipboard();
	mClipboard = std::move( uris );
	mClipboardCut = cut;
	mClipboardText = text;
	if ( !clipboard->setMimeData( std::move( data ) ) )
		clipboard->setText( text );
}

void FileOperations::duplicateSelection() {
	auto* tab = mApp.panes().currentTab();
	if ( !tab || Trash::contains( tab->model->uri() ) )
		return;
	const auto uris = tab->selectedURIs();
	if ( !uris.empty() )
		transferFiles( uris, tab->model->uri(), false, tab->pane->index );
}

void FileOperations::transferSelectionToOtherPane( bool move ) {
	if ( !mApp.isSplit() )
		return;
	auto& panes = mApp.panes();
	auto* source = panes.currentTab();
	if ( !source )
		return;
	auto* target = panes.currentTab( panes.pane( 1 - source->pane->index ) );
	if ( !target )
		return;
	const auto uris = source->selectedURIs();
	if ( !uris.empty() )
		transferFiles( uris, target->model->uri(), move, target->pane->index );
}

FileOperations::ClipboardFiles FileOperations::clipboardFiles() const {
	auto* clipboard = mApp.window()->getClipboard();
	ClipboardFiles files;
	if ( clipboard->hasData( "text/uri-list" ) ) {
		for ( auto line : String::split( clipboard->getDataString( "text/uri-list" ), '\n' ) ) {
			// Lines end in CRLF (RFC 2483).
			String::trimInPlace( line, '\r' );
			String::trimInPlace( line );
			if ( line.empty() || line[0] == '#' )
				continue;
			URI uri( line );
			if ( !uri.getScheme().empty() )
				files.uris.push_back( std::move( uri ) );
		}
		std::string gnome = clipboard->hasData( "x-special/gnome-copied-files" )
								? clipboard->getDataString( "x-special/gnome-copied-files" )
								: std::string();
		files.cut = String::startsWith( gnome, "cut\n" ) ||
					( clipboard->hasData( "application/x-kde-cutselection" ) &&
					  String::startsWith(
						  clipboard->getDataString( "application/x-kde-cutselection" ), "1" ) );
		return files;
	}
	// Without MIME data (other backends): what was copied here, unless the text was replaced.
	if ( !mClipboard.empty() && clipboard->getText() == mClipboardText ) {
		files.uris = mClipboard;
		files.cut = mClipboardCut;
	}
	return files;
}

void FileOperations::paste( FileTab* tab, std::optional<URI> into ) {
	ClipboardFiles files = clipboardFiles();
	if ( files.uris.empty() )
		return;
	transferFiles( files.uris, into ? *into : tab->model->uri(), files.cut, tab->pane->index );
	if ( files.cut ) {
		// Cut files can be pasted once.
		mClipboard.clear();
		mApp.window()->getClipboard()->clearData();
	}
}

void FileOperations::dropInternalFiles( const URI& destination, int paneIndex ) {
	const auto& drag = FileTableView::currentDrag();
	dropFiles( drag.uris, destination, paneIndex, false, drag.releaseModifiers );
}

void FileOperations::dropFiles( const std::vector<URI>& uris, const URI& destination, int paneIndex,
								bool copy, std::optional<Uint16> releaseModifiers ) {
	std::vector<URI> sources;
	for ( const auto& uri : uris ) {
		// Dropping into the folder an item already is in, or a folder into itself, does nothing.
		if ( uri.getParent() == destination || destination.isSameOrChildOf( uri ) )
			continue;
		sources.push_back( uri );
	}
	if ( sources.empty() )
		return;
	if ( copy ) {
		transferFiles( sources, destination, false, paneIndex );
		return;
	}
	const Uint32 mods =
		releaseModifiers ? *releaseModifiers : mApp.window()->getInput()->getModState();
	if ( mods & KEYMOD_SHIFT ) {
		transferFiles( sources, destination, true, paneIndex );
		return;
	}
	if ( mods & KEYMOD_CTRL ) {
		transferFiles( sources, destination, false, paneIndex );
		return;
	}
	UIPopUpMenu* menu = UIPopUpMenu::New();
	menu->setCloseOnHide( true );
	auto* move =
		menu->add( mUI->i18n( "eefm_move_here", "Move Here" ), mApp.menuIcon( "cut" ), "Shift" );
	move->setId( "move" );
	auto* copyItem =
		menu->add( mUI->i18n( "eefm_copy_here", "Copy Here" ), mApp.menuIcon( "copy" ), "Ctrl" );
	copyItem->setId( "copy" );
	menu->addSeparator();
	menu->add( mUI->i18n( "eefm_cancel", "Cancel" ), mApp.menuIcon( "action-close" ), "Esc" )
		->setId( "cancel" );
	menu->on( Event::OnItemClicked, [this, menu, sources = std::move( sources ), destination,
									 paneIndex]( const Event* event ) mutable {
		const auto& id = event->getNode()->getId();
		menu->hide();
		if ( !sources.empty() && ( id == "move" || id == "copy" ) ) {
			transferFiles( std::exchange( sources, {} ), destination, id == "move", paneIndex );
		}
	} );
	menu->on( Event::KeyDown, [move, copyItem]( const Event* event ) {
		const auto key = static_cast<const KeyEvent*>( event )->getKeyCode();
		if ( key == KEY_LSHIFT || key == KEY_RSHIFT )
			move->activate();
		else if ( key == KEY_LCTRL || key == KEY_RCTRL )
			copyItem->activate();
	} );
	menu->on( Event::OnMenuHide, [this, menu]( const Event* ) {
		const auto* focus = mUI->getEventDispatcher()->getFocusNode();
		if ( focus && ( focus == menu || menu->isParentOf( focus ) ) ) {
			if ( auto* tab = mApp.panes().currentTab() )
				tab->view->setFocus();
		}
	} );
	menu->showOverMouseCursor();
}

void FileOperations::transferFiles( const std::vector<URI>& sources, const URI& destination,
									bool move, int paneIndex ) {
	auto batch = std::make_shared<TransferBatch>();
	std::vector<TransferEntry> entries;
	entries.reserve( sources.size() );
	batch->pane = paneIndex;
	batch->kind = move ? TransferKind::Move : TransferKind::Copy;
	for ( const auto& source : sources ) {
		std::string name = source.getLastPathSegment();
		if ( !validateName( name, destination ) )
			continue;
		URI target = destination.withAppendedSegment( name );
		if ( target == source ) {
			if ( move )
				continue; // Moving onto itself is a no-op.
			auto [base, extension] = FileSystem::fileNameSplitExtension( name );
			target = destination.withAppendedSegment( base + " (copy)" + extension );
		}
		entries.push_back( { source, std::move( target ) } );
	}
	if ( !entries.empty() )
		startTransfer( std::move( entries ), batch );
}

void FileOperations::extractArchive( const URI& file, const URI& destination, int paneIndex ) {
	URI root = Location::archiveRoot( file );
	if ( root.empty() )
		return;
	auto batch = std::make_shared<TransferBatch>();
	batch->pane = paneIndex;
	batch->kind = TransferKind::Extract;
	startTransfer( { { std::move( root ), destination } }, batch );
}

void FileOperations::decompressFile( const URI& file, Compression::Mode mode, int paneIndex ) {
	std::string name = FileSystem::fileRemoveExtension( file.getLastPathSegment() );
	if ( name.empty() || name == "." || name == ".." )
		name = "decompressed";
	const URI parent = file.getParent();
	if ( !validateName( name, parent ) )
		return;
	URI destination = parent.withAppendedSegment( name );
	auto batch = std::make_shared<TransferBatch>();
	batch->pane = paneIndex;
	batch->kind = TransferKind::Decompress;
	String label = String::format( mUI->i18n( "eefm_decompressing", "Decompressing %s" ).toUtf8(),
								   file.getLastPathSegment() );
	auto transfer = mVFS->decompress( file, destination, mode );
	trackTransfer( std::move( transfer ), std::move( destination ), batch, std::move( label ) );
}

void FileOperations::compressFiles( std::vector<URI> sources, URI destination, int paneIndex,
									Uint64 suffix ) {
	if ( destination.getScheme() != "file" ) {
		reportError( mUI->i18n( "eefm_compress", "Compress" ),
					 VFSError( VFSErrorCode::Unsupported, destination,
							   "Choose a local destination for the ZIP archive." ) );
		return;
	}
	auto path = destination.getPath();
	if ( !String::toLower( path ).ends_with( ".zip" ) ) {
		path += ".zip";
		destination.setRawPath( std::move( path ) );
	}
	if ( !validateName( destination.getLastPathSegment(), destination.getParent() ) )
		return;
	URI target = destination;
	if ( suffix > 0 ) {
		auto [base, extension] =
			FileSystem::fileNameSplitExtension( destination.getLastPathSegment() );
		target = destination.getParent().withAppendedSegment(
			base + " (" + String::toString( suffix ) + ")" + extension );
	}
	++mPendingOperations;
	mVFS->stat( target, StatOptions{ false } )
		.then( mApp.executor(), [this, sources = std::move( sources ),
								 destination = std::move( destination ),
								 target = std::move( target ), paneIndex,
								 suffix]( VFSResult<VFSFileInfo>&& existing ) mutable {
			--mPendingOperations;
			if ( !existing && !existing.error().is( VFSErrorCode::NotFound ) ) {
				reportError( mUI->i18n( "eefm_compress", "Compress" ), existing.error() );
				return;
			}
			// A running ZIP has not published its destination yet. Reserve its name too.
			const bool pending = std::any_of(
				mOperations.begin(), mOperations.end(), [&target]( const auto& entry ) {
					const auto* transfer = std::get_if<ActiveTransfer>( &entry.second.work );
					return transfer && transfer->batch->kind == TransferKind::Compress &&
						   entry.second.progress.currentDestination == target;
				} );
			if ( existing || pending ) {
				compressFiles( std::move( sources ), std::move( destination ), paneIndex,
							   suffix + 1 );
				return;
			}
			auto batch = std::make_shared<TransferBatch>();
			batch->pane = paneIndex;
			batch->kind = TransferKind::Compress;
			String label =
				String::format( mUI->i18n( "eefm_compressing", "Compressing to %s" ).toUtf8(),
								target.getLastPathSegment() );
			auto transfer = mVFS->createZip( std::move( sources ), target );
			trackTransfer( std::move( transfer ), std::move( target ), batch, std::move( label ) );
		} );
}

void FileOperations::startTransfer( std::vector<TransferEntry> entries,
									const std::shared_ptr<TransferBatch>& batch ) {
	const auto kind = batch->kind;
	CopyOptions options;
	if ( kind == TransferKind::Extract )
		options.overwrite = OverwritePolicy::MergeDirectories;
	auto onConflict = [this, batch, executor = &mApp.executor()]( TransferConflict conflict,
																  CancellationToken token ) {
		TaskResolver<VFSResult<ConflictResolution>> resolve;
		auto task = VFSTask<ConflictResolution>::create( resolve );
		// Own the request while it crosses from the transfer worker to the UI thread.
		executor->execute( [this, batch, conflict = std::move( conflict ), token,
							resolve = std::move( resolve )]() mutable {
			if ( batch->cancelled || token.isCancellationRequested() ) {
				resolve( Err( cancelledError( conflict.source ) ) );
				return;
			}
			const bool folder = conflict.sourceInfo.isDirectory();
			const auto srcTime = conflict.sourceInfo.modifiedTime();
			const auto dstTime = conflict.destinationInfo.modifiedTime();
			const bool sourceNewer = !folder && !conflict.destinationInfo.isDirectory() &&
									 srcTime && dstTime && *srcTime > *dstTime;
			auto answer = [batch, sourceNewer,
						   resolve = std::move( resolve )]( ConflictResolution decision ) mutable {
				if ( decision.action == ConflictAction::Skip ||
					 ( decision.action == ConflictAction::OverwriteOlder && !sourceNewer ) )
					++batch->conflictsSkipped;
				resolve( Ok( std::move( decision ) ) );
			};
			auto remembered = folder ? batch->folders : batch->files;
			// A remembered overwrite never authorizes replacing a different entry type.
			if ( remembered &&
				 ( *remembered == ConflictAction::Skip || *remembered == ConflictAction::Rename ||
				   conflict.sourceInfo.isDirectory() == conflict.destinationInfo.isDirectory() ) ) {
				answer( ConflictResolution{ {}, *remembered } );
				return;
			}
			batch->dialog = Dialogs::transferConflict(
				mUI, conflict,
				[batch, folder, answer = std::move( answer )]( ConflictResolution decision,
															   bool applyAll ) mutable {
					if ( decision.action == ConflictAction::Cancel )
						batch->cancelled = true;
					else if ( applyAll )
						( folder ? batch->folders : batch->files ) = decision.action;
					answer( std::move( decision ) );
				} );
			batch->dialog->on( Event::OnWindowClose,
							   [batch, dialog = batch->dialog]( const Event* ) {
								   if ( batch->dialog == dialog )
									   batch->dialog = nullptr;
							   } );
		} );
		return task;
	};
	const bool move = kind == TransferKind::Move;
	String label;
	if ( entries.size() > 1 ) {
		label = String::format( ( move ? mUI->i18n( "eefm_moving_items", "Moving %zu items" )
									   : mUI->i18n( "eefm_copying_items", "Copying %zu items" ) )
									.toUtf8(),
								entries.size() );
	} else {
		const auto labelFormat = kind == TransferKind::Extract
									 ? mUI->i18n( "eefm_extracting", "Extracting %s" )
								 : move ? mUI->i18n( "eefm_moving", "Moving %s" )
										: mUI->i18n( "eefm_copying", "Copying %s" );
		label = String::format( labelFormat.toUtf8(),
								Location::displayName( entries.front().source ).toUtf8() );
	}
	URI destination = entries.front().destination;
	auto transfer = move ? mVFS->move( std::move( entries ), options, std::move( onConflict ) )
						 : mVFS->copy( std::move( entries ), options, std::move( onConflict ) );
	trackTransfer( std::move( transfer ), std::move( destination ), batch, std::move( label ) );
}

void FileOperations::trackTransfer( Transfer transfer, URI destination,
									const std::shared_ptr<TransferBatch>& batch, String label ) {
	const auto kind = batch->kind;
	const bool createsFile = kind == TransferKind::Compress || kind == TransferKind::Decompress;
	const Uint64 id = ++mLastOperationId;
	auto subscription = transfer.onProgress(
		[this, id]( const TransferProgress& progress ) {
			auto it = mOperations.find( id );
			if ( it != mOperations.end() ) {
				it->second.progress = progress;
				queueProgressUpdate();
			}
		},
		&mApp.executor() );
	auto completion = transfer.completion();
	// Keep the output destination visible while the worker preflights the operation.
	ActiveOperation operation{
		std::move( label ),
		{},
		ActiveTransfer{ std::move( transfer ), std::move( subscription ), batch },
		batch->pane };
	if ( createsFile )
		operation.progress.currentDestination = destination;
	mOperations.emplace( id, std::move( operation ) );
	updateOperations();
	std::move( completion )
		.then( mApp.executor(), [this, id, destination = std::move( destination ), kind,
								 createsFile, batch]( VFSResult<TransferResult>&& result ) {
			auto it = mOperations.find( id );
			if ( it == mOperations.end() )
				return;
			const String label = std::move( it->second.label );
			finishOperation( id );
			// Views showing the folder that received the files, or its parent, recount their
			// subfolders (a watch does not see changes inside a subfolder). A transfer that
			// stopped midway keeps the entries it completed.
			const URI folder =
				kind == TransferKind::Extract ? destination : destination.getParent();
			for ( auto& pane : mApp.panes().all() ) {
				for ( auto& tab : pane->tabList ) {
					const auto& shown = tab->model->uri();
					if ( shown != folder && shown != folder.getParent() )
						continue;
					if ( result && createsFile && shown == folder )
						tab->selectLater( destination.getLastPathSegment() );
					tab->model->refresh();
				}
			}
			if ( result ) {
				if ( result.value().filesSkipped > batch->conflictsSkipped ) {
					Dialogs::showMessage(
						mUI->i18n( "eefm_partial_transfer", "Partial Transfer" ),
						String::format(
							mUI->i18n( "eefm_transfer_skipped_entries",
									   "%s:\n%llu entries were skipped (existing destinations, "
									   "symbolic links, or unsupported file types). Skipped source "
									   "entries were kept." )
								.toUtf8(),
							label.toUtf8(),
							static_cast<unsigned long long>( result.value().filesSkipped -
															 batch->conflictsSkipped ) ) );
				}
				return;
			}
			batch->cancelled = true;
			if ( result.error().is( VFSErrorCode::Cancelled ) ) {
				if ( batch->dialog && !batch->dialog->isClosing() )
					batch->dialog->closeWindow();
				return;
			}
			reportError( label, result.error() );
		} );
}

void FileOperations::finishOperation( Uint64 id ) {
	mOperations.erase( id );
	if ( auto popup = mOperationsPopup.lock() )
		popup->remove( id );
	updateOperations();
}

void FileOperations::queueProgressUpdate() {
	const Time interval = mApp.config().files.updateInterval();
	if ( interval == Time::Zero ) {
		updateOperations();
		return;
	}
	if ( mProgressUpdateQueued )
		return;
	mProgressUpdateQueued = true;
	mUI->setTimeout(
		[this] {
			mProgressUpdateQueued = false;
			updateOperations();
		},
		interval, TransferProgressAction );
}

void FileOperations::updateOperations() {
	auto popup = mOperationsPopup.lock();
	for ( auto& pane : mApp.panes().all() ) {
		size_t count = 0;
		// The sums of the operations whose totals are known.
		TransferProgress transferred, removed;
		transferred.filesTotal = transferred.bytesTotal = removed.filesTotal = 0;
		const String* label = nullptr;
		String indexingLabel;
		bool unknownTotal = false, canCancel = false;
		bool hasTransfers = false, hasRemovals = false;
		for ( const auto& [id, operation] : mOperations ) {
			if ( operation.pane != pane->index )
				continue;
			++count;
			const bool cancellable = operation.canCancel(), cancelling = operation.isCancelling();
			const auto* activeTransfer = std::get_if<ActiveTransfer>( &operation.work );
			const bool transfer = activeTransfer != nullptr;
			const auto activity =
				transfer ? activeTransfer->transfer.activity() : TransferActivity{};
			String archiveStatus;
			if ( activity.phase == TransferPhase::IndexingArchive ) {
				if ( activity.entriesIndexed == 0 ) {
					archiveStatus = mUI->i18n( "eefm_indexing_archive", "Indexing archive..." );
				} else if ( activity.entriesIndexed == 1 ) {
					archiveStatus = mUI->i18n( "eefm_archive_one_entry_indexed",
											   "Indexing archive... 1 entry found" );
				} else {
					archiveStatus = String::format(
						mUI->i18n( "eefm_archive_entries_indexed",
								   "Indexing archive... %llu entries found" )
							.toUtf8(),
						static_cast<unsigned long long>( activity.entriesIndexed ) );
				}
			}
			if ( popup && popup->isOpen() && popup->pane() == pane->index ) {
				popup->update( id, archiveStatus.empty() ? operation.label : archiveStatus,
							   operation.progress, transfer, cancellable, cancelling,
							   activity.phase == TransferPhase::OpeningSource );
			}
			if ( count == 1 ) {
				label = &operation.label;
				indexingLabel = std::move( archiveStatus );
			}
			const auto& progress = operation.progress;
			if ( !( transfer ? progress.bytesTotal : progress.filesTotal ) ) {
				unknownTotal = true;
			} else {
				auto& sum = transfer ? transferred : removed;
				sum.filesDone += progress.filesDone;
				*sum.filesTotal += progress.filesTotal.value_or( 0 );
				if ( transfer ) {
					sum.bytesDone += progress.bytesDone;
					*sum.bytesTotal += *progress.bytesTotal;
				}
			}
			hasTransfers |= transfer;
			hasRemovals |= std::holds_alternative<ActiveRemoval>( operation.work );
			canCancel |= cancellable && !cancelling;
		}
		pane->transferBox->setVisible( count > 0 );
		if ( count == 0 ) {
			pane->operationLoader->setVisible( false );
			if ( popup && popup->pane() == pane->index )
				popup->close();
			continue;
		}
		String text;
		if ( count == 1 ) {
			text = indexingLabel.empty() ? *label : std::move( indexingLabel );
		} else {
			text = String::format( mUI->i18n( "eefm_operations_count", "%zu operations" ).toUtf8(),
								   count );
		}
		// A single removal already shows its count in its label.
		String progressText = OperationsPopup::progressText( *mUI, transferred );
		if ( count > 1 && progressText.empty() && *removed.filesTotal > 0 )
			progressText = removedItemsText( removed );
		// The numbers come last next to a short count, and first before a name that can be long.
		if ( !progressText.empty() )
			text = count > 1 ? text + " · " + progressText : progressText + " · " + text;
		pane->transferText->setText( text );
		const bool determinate = !unknownTotal && !( hasTransfers && hasRemovals );
		pane->transferBar->setVisible( determinate );
		pane->operationLoader->setVisible( !determinate );
		pane->operationCancel->setEnabled( canCancel );
		pane->transferBar->setProgress(
			determinate ? OperationsPopup::percentDone( hasTransfers ? transferred : removed )
						: 0.f );
	}
}

// ---------------------------------------------------------------------------------------------
// Trash, delete and rename
// ---------------------------------------------------------------------------------------------

void FileOperations::moveToTrash() {
	auto* tab = mApp.panes().currentTab();
	if ( !tab )
		return;
	auto uris = tab->selectedURIs();
	if ( uris.empty() )
		return;
	if ( Trash::contains( tab->model->uri() ) || !Trash::supported( uris[0] ) ) {
		// Remote files and files already in the trash can only be deleted.
		deleteSelection();
		return;
	}
	String message =
		uris.size() == 1
			? String::format( mUI->i18n( "eefm_confirm_trash_one",
										 "Do you really want to move \"%s\" to the trash?" )
								  .toUtf8(),
							  uris[0].getLastPathSegment().c_str() )
			: String::format(
				  mUI->i18n( "eefm_confirm_trash_many",
							 "Do you really want to move these %zu items to the trash?" )
					  .toUtf8(),
				  uris.size() );
	Dialogs::confirm(
		mUI, mUI->i18n( "eefm_move_to_trash", "Move to Trash" ), message,
		[this, uris = std::move( uris ), paneIndex = tab->pane->index]( bool accepted ) {
			if ( !accepted )
				return;
			std::vector<std::string> paths;
			paths.reserve( uris.size() );
			for ( const auto& uri : uris )
				paths.push_back( uri.getFSPath() );
			runTrashOperation( paneIndex, uris.front(),
							   mUI->i18n( "eefm_moving_to_trash", "Moving to Trash..." ),
							   mUI->i18n( "eefm_trash_failed", "Could not move to the trash" ),
							   [paths = std::move( paths ), translator = &mUI->getTranslator()] {
								   return Trash::moveToTrash( paths, *translator );
							   } );
		} );
}

void FileOperations::deleteSelection() {
	auto* tab = mApp.panes().currentTab();
	if ( !tab )
		return;
	auto selection = tab->selectedURIs();
	if ( selection.empty() )
		return;
	String message =
		selection.size() == 1
			? String::format( mUI->i18n( "eefm_confirm_delete_one",
										 "Do you really want to permanently delete "
										 "\"%s\"?\nThis action cannot be undone." )
								  .toUtf8(),
							  selection[0].getLastPathSegment().c_str() )
			: String::format( mUI->i18n( "eefm_confirm_delete_many",
										 "Do you really want to permanently delete these %zu "
										 "items?\nThis action cannot be undone." )
								  .toUtf8(),
							  selection.size() );
	Dialogs::confirm( mUI, mUI->i18n( "eefm_delete", "Delete" ), message,
					  [this, selection = std::move( selection ),
					   paneIndex = tab->pane->index]( bool accepted ) mutable {
						  if ( accepted )
							  startRemoval( std::move( selection ), paneIndex );
					  } );
}

void FileOperations::startRemoval( std::vector<URI> selection, int paneIndex ) {
	const bool count =
		mApp.config().files.countBeforeDelete && selection.front().getScheme() == "file";
	const auto id = ++mLastOperationId;
	auto label = count ? mUI->i18n( "eefm_counting_removal_items", "Counting items..." )
					   : mUI->i18n( "eefm_deleting", "Deleting..." );
	auto& operation =
		mOperations
			.emplace( id, ActiveOperation{ std::move( label ),
										   {},
										   ActiveRemoval{ {}, std::make_shared<RemoveProgress>() },
										   paneIndex } )
			.first->second;
	if ( mRunningRemovals++ == 0 ) {
		// Removals are polled, so they need an interval even when updates are not limited.
		const Time interval = mApp.config().files.updateInterval();
		mUI->setInterval( [this] { updateRemovalProgress(); },
						  interval == Time::Zero ? Milliseconds( 200 ) : interval,
						  RemovalProgressAction );
	}
	// Consume the selection from the back while keeping its original order.
	std::reverse( selection.begin(), selection.end() );
	if ( !count ) {
		deleteNext( id, std::move( selection ) );
		return;
	}
	const auto& removal = std::get<ActiveRemoval>( operation.work );
	updateOperations();
	auto counting = mVFS->countRemovalItems( selection, removal.progress, removal.cancel.token() );
	std::move( counting )
		.then( mApp.executor(),
			   [this, id, selection = std::move( selection )]( VFSResult<void> result ) mutable {
				   auto it = mOperations.find( id );
				   // Shutdown clears the operations before their continuations are dropped.
				   if ( it == mOperations.end() )
					   return;
				   auto& operation = it->second;
				   auto& removal = std::get<ActiveRemoval>( operation.work );
				   if ( !result && result.error().is( VFSErrorCode::Cancelled ) )
					   removal.cancel.cancel();
				   operation.progress.filesTotal = removal.progress->itemsTotal();
				   updateRemovalLabel( operation );
				   deleteNext( id, std::move( selection ) );
			   } );
}

void FileOperations::deleteNext( Uint64 id, std::vector<URI> selection ) {
	auto it = mOperations.find( id );
	// Shutdown clears the operations, and the removal count, before continuations are dropped.
	if ( it == mOperations.end() )
		return;
	auto& operation = it->second;
	const auto& removal = std::get<ActiveRemoval>( operation.work );
	if ( selection.empty() || removal.cancel.isCancellationRequested() ) {
		if ( --mRunningRemovals == 0 )
			mUI->removeActionsByTag( RemovalProgressAction );
		finishOperation( id );
		return;
	}
	operation.progress.currentSource = std::move( selection.back() );
	selection.pop_back();
	updateOperations();
	mVFS->remove( operation.progress.currentSource, RemoveOptions{ true }, removal.cancel.token(),
				  removal.progress )
		.then( mApp.executor(), [this, id, selection = std::move( selection )](
									VFSResult<void>&& result ) mutable {
			auto it = mOperations.find( id );
			if ( it == mOperations.end() )
				return;
			auto& operation = it->second;
			const auto& uri = operation.progress.currentSource;
			if ( !result ) {
				if ( operation.progress.filesTotal ) {
					operation.progress.filesTotal.reset();
					updateRemovalLabel( operation );
				}
				reportError( String::format(
								 mUI->i18n( "eefm_delete_failed", "Could not delete %s" ).toUtf8(),
								 uri.getLastPathSegment() ),
							 result.error() );
			} else if ( Trash::contains( uri ) ) {
				// Deleting from the trash also drops what the trash recorded about it.
				const auto path = uri.getFSPath();
				mVFS->localIO()
					.submitResolved<void>( path, false,
										   [path]() -> VFSResult<void> {
											   Trash::forget( path );
											   return Ok();
										   } )
					.then( mApp.executor(), [this, id, selection = std::move( selection )](
												VFSResult<void>&& ) mutable {
						deleteNext( id, std::move( selection ) );
					} );
				return;
			}
			deleteNext( id, std::move( selection ) );
		} );
}

String FileOperations::removedItemsText( const TransferProgress& progress ) const {
	return String::format(
		mUI->i18n( "eefm_deleted_items_of_total", "%llu of %llu items deleted" ).toUtf8(),
		static_cast<unsigned long long>( progress.filesDone ),
		static_cast<unsigned long long>( *progress.filesTotal ) );
}

void FileOperations::updateRemovalLabel( ActiveOperation& operation ) {
	const auto done = operation.progress.filesDone;
	if ( operation.progress.filesTotal ) {
		operation.label = removedItemsText( operation.progress );
	} else if ( done == 0 ) {
		operation.label = mUI->i18n( "eefm_deleting", "Deleting..." );
	} else if ( done == 1 ) {
		operation.label = mUI->i18n( "eefm_deleted_one_item", "1 item deleted" );
	} else {
		operation.label =
			String::format( mUI->i18n( "eefm_deleted_items", "%llu items deleted" ).toUtf8(),
							static_cast<unsigned long long>( done ) );
	}
}

void FileOperations::updateRemovalProgress() {
	bool changed = false;
	for ( auto& entry : mOperations ) {
		auto& operation = entry.second;
		const auto* removal = std::get_if<ActiveRemoval>( &operation.work );
		if ( !removal )
			continue;
		const auto done = removal->progress->itemsRemoved.load( std::memory_order_relaxed );
		if ( done == operation.progress.filesDone )
			continue;
		operation.progress.filesDone = done;
		if ( operation.progress.filesTotal && done > *operation.progress.filesTotal )
			operation.progress.filesTotal.reset();
		updateRemovalLabel( operation );
		changed = true;
	}
	if ( changed )
		updateOperations();
}

void FileOperations::restoreFromTrash( const std::vector<URI>& uris, int paneIndex ) {
	if ( uris.empty() )
		return;
	std::vector<std::string> paths;
	paths.reserve( uris.size() );
	for ( const auto& uri : uris )
		paths.push_back( uri.getFSPath() );
	runTrashOperation( paneIndex, uris.front(),
					   mUI->i18n( "eefm_restoring_from_trash", "Restoring from Trash..." ),
					   mUI->i18n( "eefm_restore_failed", "Could not restore" ),
					   [paths = std::move( paths ), translator = &mUI->getTranslator()] {
						   return Trash::restore( paths, *translator );
					   } );
}

void FileOperations::emptyTrash() {
	Dialogs::confirm(
		mUI, mUI->i18n( "eefm_empty_trash", "Empty Trash" ),
		mUI->i18n( "eefm_confirm_empty_trash",
				   "Do you really want to empty the trash? All items will be deleted." ),
		[this, paneIndex = mApp.panes().activeIndex()]( bool accepted ) {
			if ( accepted ) {
				runTrashOperation(
					paneIndex, Trash::location().value_or( URI{} ),
					mUI->i18n( "eefm_emptying_trash", "Emptying Trash..." ),
					mUI->i18n( "eefm_empty_trash_failed", "Could not empty the trash" ),
					[translator = &mUI->getTranslator()] { return Trash::empty( *translator ); } );
			}
		} );
}

void FileOperations::renameSelection() {
	auto* tab = mApp.panes().currentTab();
	if ( !tab )
		return;
	if ( Trash::contains( tab->model->uri() ) ||
		 !mVFS->capabilities( tab->model->uri() ).has( VFSCapability::Rename ) )
		return;
	auto rows = tab->selectedRows();
	if ( rows.size() == 1 ) {
		const auto& entry = tab->model->entry( rows[0] );
		if ( entry.name.find( '\n' ) == std::string::npos )
			tab->view->beginRename( rows[0] );
		else
			renameMultiline( tab, entry );
	} else if ( rows.size() > 1 ) {
		std::erase_if( mRenames, []( const auto& dialog ) { return dialog.expired(); } );
		mRenames.push_back( BulkRenameDialog::show( mApp, *tab ) );
	}
}

void FileOperations::renameMultiline( FileTab* tab, const VFSFileInfo& entry ) {
	auto* box = UIMessageBox::New( UIMessageBox::TEXT_EDIT, {} );
	box->setTitle( mUI->i18n( "eefm_rename", "Rename..." ) );
	box->setCloseShortcut( { KEY_ESCAPE, KEYMOD_NONE } );
	auto* editor = box->getTextEdit();
	editor->setWordWrap( true );
	editor->setMaxWidthEq( "85vw" );
	editor->setSize( 480, 100 );
	const String name( entry.name );
	editor->setText( name );
	auto& document = editor->getDocument();
	const auto dot = entry.isDirectory() ? String::InvalidPos : name.rfind( U'.' );
	if ( dot != String::InvalidPos && dot > 0 ) {
		document.setSelection( Doc::TextRange(
			{ 0, 0 }, document.positionOffset( { 0, 0 }, static_cast<int>( dot ) ) ) );
	} else {
		document.selectAll();
	}

	box->on( Event::OnConfirm, [this, box, editor, model = std::weak_ptr( tab->model ),
								folder = tab->model->uri(), entry]( const Event* ) {
		auto* current = mApp.panes().currentTab();
		if ( current && current->model == model.lock() && current->model->uri() == folder ) {
			auto name = editor->getText().toUtf8();
			if ( name != entry.name )
				renameEntry( current, entry, name );
		}
		if ( !box->isClosing() )
			box->closeWindow();
	} );
	box->showWhenReady();
}

void FileOperations::renameEntry( FileTab* tab, const VFSFileInfo& entry,
								  const std::string& name ) {
	if ( !validateName( name, tab->model->uri() ) )
		return;
	URI source = entry.uriIn( tab->model->uri() );
	URI destination = source.getParent().withAppendedSegment( name );
	tab->selectLater( name );
	++mPendingOperations;
	mVFS->renameWithFallback( source, destination )
		.then( mApp.executor(),
			   [this, source = std::move( source ),
				destination = std::move( destination )]( VFSResult<void>&& result ) {
				   --mPendingOperations;
				   if ( !result ) {
					   reportError( mUI->i18n( "eefm_rename_failed", "Could not rename" ),
									result.error() );
				   } else {
					   mApp.panes().onEntryRenamed( source, destination );
				   }
			   } );
}

void FileOperations::newFolder( FileTab* tab ) {
	URI parent = tab->model->uri();
	Dialogs::promptText(
		mUI, mUI->i18n( "eefm_new_folder_title", "New Folder" ),
		String::format( mUI->i18n( "eefm_folder_name", "Create new folder in:\n%s" ).toUtf8(),
						Location::text( parent ).toUtf8() ),
		mUI->i18n( "eefm_new_folder_default", "New Folder" ).toUtf8(), false,
		[this, parent, tab]( std::optional<std::string> name ) {
			if ( !name || !validateName( *name, parent ) )
				return;
			tab->selectLater( *name );
			++mPendingOperations;
			mVFS->makeDir( parent.withAppendedSegment( *name ) )
				.then( mApp.executor(), [this]( VFSResult<void>&& result ) {
					--mPendingOperations;
					if ( !result ) {
						reportError(
							mUI->i18n( "eefm_new_folder_failed", "Could not create folder" ),
							result.error() );
					}
				} );
		} );
}

void FileOperations::newTextFile( FileTab* tab ) {
	URI parent = tab->model->uri();
	Dialogs::promptText(
		mUI, mUI->i18n( "eefm_new_text_file_title", "New Text File" ),
		mUI->i18n( "eefm_file_name", "File name:" ),
		mUI->i18n( "eefm_new_text_file_default", "Text File.txt" ).toUtf8(), false,
		[this, parent, tab]( std::optional<std::string> name ) {
			if ( !name || !validateName( *name, parent ) )
				return;
			tab->selectLater( *name );
			++mPendingOperations;
			mVFS->open( parent.withAppendedSegment( *name ),
						OpenFlags::Write | OpenFlags::Create | OpenFlags::Exclusive )
				.then( []( VFSResult<FileHandle>&& handle ) -> VFSTask<void> {
					if ( !handle )
						return readyError<void>( std::move( handle ).error() );
					return handle.value().close();
				} )
				.then( mApp.executor(), [this]( VFSResult<void>&& result ) {
					--mPendingOperations;
					if ( !result ) {
						reportError( mUI->i18n( "eefm_new_file_failed", "Could not create file" ),
									 result.error() );
					}
				} );
		} );
}

bool FileOperations::validateName( const std::string& name, const URI& directory ) {
	if ( VFSPath::validName( name, directory ) )
		return true;
	Dialogs::showError( mUI,
						mUI->i18n( "eefm_invalid_name", "Enter a valid file or folder name." ) );
	return false;
}

// ---------------------------------------------------------------------------------------------
// Properties
// ---------------------------------------------------------------------------------------------

void FileOperations::showProperties( FileTab* tab ) {
	std::erase_if( mProperties, []( const auto& dialog ) { return dialog.expired(); } );
	mProperties.push_back( PropertiesDialog::show( mApp, tab ) );
}

std::optional<FileOperations::DropDestination>
FileOperations::dropDestination( Vector2f position ) {
	Node* over = mUI->overFind( position );
	int target = mApp.panes().activeIndex();
	for ( int i = 0; i < 2; ++i ) {
		Pane& p = mApp.panes().pane( i );
		if ( over && p.root->getParent() == mApp.paneSplitter() &&
			 ( p.root == over || p.root->inParentTreeOf( over ) ) )
			target = i;
	}
	auto* tab = mApp.panes().currentTab( mApp.panes().pane( target ) );
	if ( !tab )
		return std::nullopt;
	// Onto a folder: into it (as drops between panes); anywhere else: the pane's folder.
	URI folder = tab->model->uri();
	if ( auto row = tab->view->rowOf( over );
		 row && *row < tab->model->rowCount() && tab->model->entry( *row ).isDirectory() )
		folder = tab->model->entryURI( *row );
	mApp.panes().focusPane( target );
	return DropDestination{ std::move( folder ), target };
}

void FileOperations::dropExternalFiles() {
	if ( mDroppedFiles.empty() )
		return;
	std::vector<URI> files = std::move( mDroppedFiles );
	mDroppedFiles.clear();
	// Captured with the file event, before further input can move the pointer.
	Vector2f position = *mDropPosition;
	mDropPosition.reset();
	auto destination = dropDestination( position );
	if ( !destination )
		return;
	// eefm's own drag dropped on eefm arrives here on Wayland, macOS and Windows (the system drag
	// started with it): it is resolved as the internal drag it is. Other files are copied.
	const auto& drag = FileTableView::currentDrag();
	dropFiles( files, destination->folder, destination->pane,
			   !( drag.native && files == drag.uris ) );
}

std::optional<std::string> FileOperations::localDropFolder( Vector2f position ) {
	auto destination = dropDestination( position );
	if ( !destination )
		return std::nullopt;
	// The source writes the files itself, so it can only reach local folders.
	if ( destination->folder.getScheme() != "file" ) {
		Dialogs::showError( mUI, mUI->i18n( "eefm_drop_local_only",
											"Files dragged from this application can only be "
											"dropped on local folders." ) );
		return std::nullopt;
	}
	return destination->folder.getFSPath();
}

void FileOperations::dropArchiveEntries( DataDrop drop ) {
	auto folder = localDropFolder( drop.position );
	if ( !folder )
		return;
	// Only a D-Bus call, Ark writes the files itself: on eefm's pool, not where the folder's
	// calls run. The folder's watcher shows the extracted files as Ark writes them.
	++mPendingOperations;
	mApp.pool()
		->submit( [drop = std::move( drop ), folder = std::move( *folder ),
				   translator = &mUI->getTranslator()] {
			return ArkDrop::extract( drop, folder, *translator );
		} )
		.then( mApp.executor(), [this]( std::string error ) {
			--mPendingOperations;
			if ( !error.empty() ) {
				Dialogs::showError( mUI, mUI->i18n( "eefm_extract_failed", "Could not extract" ) +
											 ":\n" + String::fromUtf8( error ) );
			}
		} );
}

} // namespace eefm
