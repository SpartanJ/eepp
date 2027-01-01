# Virtual File System (eepp-vfs)

## Introduction

`eepp-vfs` is an optional module that gives applications one asynchronous, URI-based API
for local files, packed resources and remote servers:

| Scheme | Provider | Notes |
| --- | --- | --- |
| `file://` | `LocalProvider` | Native filesystem (POSIX and Win32). |
| `zip://` | `ZipProvider` | Read-only browsing and streaming reads of individual local ZIP archives. |
| `archive://` | `ArchiveProvider` | Read-only local archives through optional runtime-loaded libarchive 3.x. |
| `res://` | `ResourceProvider` | Read-only view of every open `Pack` (`System::PackFileIndex`). |
| `sftp://` | `SFTPProvider` | Built by default (`--without-vfs-sftp` disables it), libssh2 based, honors `~/.ssh/config`. |
| `mtp:/` | `MTPProvider` | USB devices on Linux. eefm registers the provider. The backend loads libmtp and libudev at runtime. |
| `mem://` | `MemoryProvider` | In-memory filesystem, mainly for tests. |

The module builds on the [async core](async_core.md), generic primitives that live in eepp core and
are useful on their own:

| Header | Type |
| --- | --- |
| `<eepp/core/result.hpp>` | `Result<T, E>`, `Ok()`, `Err()` |
| `<eepp/core/task.hpp>` | `Task<T>`, `TaskResolver<T>`, `makeReadyTask()` |
| `<eepp/core/cancellationtoken.hpp>` | `CancellationSource`, `CancellationToken`, `CancellationRegistration` |
| `<eepp/core/executor.hpp>` | `Executor`, `InlineExecutor` (`ThreadPool` is an `Executor` and has `submit()`) |
| `<eepp/scene/mainthreadexecutor.hpp>` | `MainThreadExecutor`: runs continuations on the UI thread |
| `<eepp/core/uri.hpp>` | `URI` (formerly `Network::URI`, which remains an alias) |

Link the module with `eepp_module_vfs_add()` in Premake and include `<eepp/vfs.hpp>`. The UI model
lives in `<eepp/vfs/ui/vfsdirectorymodel.hpp>` and is not part of the aggregate header.

`VFSPath::validURI(uri)` rejects embedded NULs in decoded paths and authorities before native
calls. `VFSPath::validName(name, directory)` checks a single basename before appending untrusted
names: empty names, dot entries, slashes and NULs are invalid. Local Windows destinations also
reject backslashes, reserved characters and device names. Remote POSIX names retain their own
rules on Windows; transfer scans validate them again against the destination's rules.

`VirtualFileSystem::relocateURI(saved, from, to)` updates a saved location after a successful
same-authority rename. It transforms normalized URIs synchronously without performing I/O. The
saved URI's provider handles the transformation: ordinary paths use prefix replacement, while
archive providers update the backing file and preserve the member path. Custom compound providers
can override `VFSProvider::relocateURI()` without application-side scheme checks. It returns `false`
and leaves `saved` unchanged when unaffected or its provider is unregistered.

Full desktop builds produce both `eepp-vfs-static` and the shared `eepp-vfs` library. In-tree
applications link the static archive. SDK consumers can link the shared VFS module and the shared
eepp core. Define `EE_VFS_STATIC` when linking the static VFS archive. VFS exports are controlled by
`EE_VFS_API`, independently of core eepp exports.

## Tasks, results and threads

Every VFS I/O operation returns `VFSTask<T>`, an alias of `Task<Result<T, VFSError>>`:

```cpp
auto& vfs = EE::VFS::VirtualFileSystem::instance();
MainThreadExecutor ui( sceneNode );

vfs.stat( URI( "sftp://makyo/home/black/notes.txt" ) )
	.then( ui, []( VFSResult<VFSFileInfo>&& info ) {
		if ( info )
			label->setText( info.value().name );
		else
			label->setText( info.error().toString() );
	} );
```

Rules:

- VFS methods never block and may be called from any thread.
- Tasks resolve on VFS threads. `then( fn )` runs where the task resolves; `then( executor, fn )`
  always goes through the executor. Touch UI or model state only from `then( uiExecutor, ... )`.
- A `Task` has one consumer: continuations consume it (`std::move( task ).then( ... )`).
  A continuation returning another task is flattened.
- If a producer is destroyed without resolving, its task chain becomes `Abandoned` instead of
  hanging. That is an infrastructure bug (reported by `TaskDiagnostics`), never a domain outcome.
- Cancellation is cooperative: pass `CancellationToken`s; cancelled operations complete with
  `VFSErrorCode::Cancelled`.
- `Task::wait()`/`get()` block. They exist for worker-thread adapters and tests; never use them
  on the UI thread.

Errors are typed (`VFSErrorCode`): callers branch on codes such as `NotFound`,
`PermissionDenied`, `ChangedExternally` or `HostKeyRejected`, never on errno or libssh2 values.

### Network mounts

A `file://` path can be on a network mount (NFS, SMB, SSHFS...). When its server stops answering,
a `hard` NFS mount blocks every call on it until the server is back, and nothing can interrupt the
blocked thread. `LocalIOScheduler` keeps that from spreading:

- Calls on local disks run on the I/O pool (`Config::ioThreads`). Calls under a network mount run
  on that mount's own lane (two threads), so a dead server never holds the threads every local
  folder needs. Mounts are found from the mount table, which never blocks.
- A path through a symbolic link into a mount is on that mount too. While any network mount is
  mounted, the provider first reads the path's links on the I/O pool (they are on local disks),
  stopping where the path enters a mount, then runs the call on that mount's lane. Watches and
  renames follow the links the same way.
- A call that takes longer than `Config::networkMountTimeout` (15 seconds by default) fails with
  `VFSErrorCode::TimedOut` ("server:/export is not responding"), and so does every call queued
  behind it. Until the stuck call returns, further calls on that mount fail at once. When it
  returns, its result is discarded and the mount works again.
  A timed-out read never writes into the caller's buffer afterwards (it reads into one of its own,
  copied only while the caller waits), and a write works from a copy. Closing a directory whose
  read is stuck never waits: the read closes it when it ends.
- Watches under a network mount poll through the VFS (`PollingWatchBackend`), whose calls time out,
  instead of using efsw.
- Listing a local folder never asks a mount's server: a network mount inside it is listed as a
  folder without metadata, and a symbolic link into a mount without its target's type.
- A rename between a local path and a network mount, or between two mounts, fails without calling
  the system with `Unsupported` (it would cross file systems), so a move copies and removes
  instead.

Applications that run their own blocking work on a local path (reading a file header, a trash
operation) can run it where the VFS runs that path's calls, with the same protection:

```cpp
vfs.localIO()
	.submit<bool>( path, [path]() -> VFSResult<bool> { return Ok( isExecutable( path ) ); } )
	.then( ui, []( VFSResult<bool>&& executable ) { ... } );
```

`localIO().submit( path, ... )` chooses the lane from the path as written; use
`submitResolved( path, followLast, ... )` when the path may go through a link. On Windows, links
are not followed yet: only UNC paths and mapped network drives are routed to a lane.

## Files and directories

```cpp
// Incremental listing: batches with an explicit end-of-directory flag.
vfs.openDirectory( uri );    // VFSTask<DirectoryHandle>; then handle.read( 256 ) per batch

vfs.listAll( uri );          // convenience: the whole directory
vfs.openStream( uri );       // VFSTask<std::unique_ptr<IOStreamVFS>>
vfs.writeAll( uri, data );   // atomic by default, returns the new VFSFileInfo
vfs.makeDirs( uri );
vfs.remove( uri, RemoveOptions{ true } );   // recursive
vfs.rename( from, to, RenameOptions{ true } );
vfs.canonicalize( uri );     // resolves symlinks/aliases; URIs are never canonicalized implicitly
```

`openStream()` opens an owned `IOStreamVFS`, validates its initial length, and leaves its contents
unread. Pass it to existing `IOStream` loaders on an application/loader worker, independently of
provider workers. Opening uses the normal VFS task API; the returned `IOStream` has synchronous
read, write, and seek operations. It is not an `AsyncIOStream`.

Small reads share a lazy 64 KiB cache, including header rewinds; large requests are split into at
most 256 KiB provider calls. EOF returns zero without another provider call. Errors and cancellation
also return zero when no bytes were read, with the typed cause available through `error()` and
`isOpen()` becoming false. The cancellation token stays attached for the stream's lifetime, even
for cache hits. A stream has one position and must not be used concurrently. Its destructor schedules
handle cleanup without waiting; explicit `close()` waits and reports cleanup errors.

The optional `maxSize` argument validates the length at open, and `getSize()` caches that length
(extended by writes through this stream). Unknown or unrepresentable lengths fail explicitly rather
than forcing a whole-file download. Writable streams use the same `OpenOptions` as `open()`.

```cpp
vfs.openStream( uri, {}, cancellation.token(), 2 * 1024 * 1024 )
    .then( loaderPool, []( VFSResult<std::unique_ptr<IOStreamVFS>>&& opened ) {
        if ( !opened )
            return;
        TextDocument document;
        document.loadFromStream( *opened.value() );
        // Inspect opened.value()->error() to distinguish provider failures from decoder failures.
    } );
```

`FileHandle` uses explicit offsets (`read( offset, span )`, `write( offset, span )`).

`VFSFileInfo` is a plain value. Unknown metadata stays unknown (`std::optional` accessors). It does
not store its own URI, because listings hold many entries and the caller always knows the URI it
listed: use `info.uriIn( directory )` for a listed entry (`VFSDirectoryModel::entryURI( row )` in
the model). `VFSFileInfo::revision` is an opaque token used for conflict detection:

```cpp
WriteOptions options;
options.expectedRevision = lastKnown.revision;   // from a previous stat/writeAll
vfs.writeAll( uri, text, options );              // fails with ChangedExternally if modified
```

Local metadata includes creation time where supported (including Haiku's `st_crtime`). Linux requests
birth time together with the usual metadata through `statx`, falling back to `fstatat` when
unavailable. Missing birth time stays unknown; metadata-change time is never used as a substitute.
SFTP v3 does not supply birth time.

Atomic writes go to a sibling temporary file, are flushed and renamed over the destination; a
symlinked destination is written through to its target. Providers report what they can do through
`capabilities( uri )` (for example `AtomicReplace`, `Fsync`, `Permissions`).

POSIX local recursive removal uses opened directory descriptors and never follows a replaced
child symlink. It can partially remove a tree before reporting cancellation, an I/O error, or
`ChangedExternally` when a directory replacement is detected. The supplied root's parent path
is resolved when traversal starts; this is not a sandbox for untrusted root paths. An unresolved
symlink in the immediate parent inside a network mount returns `Unsupported`; use the real
directory path. Nested network mounts must be removed separately. Providers advertising
`RecursiveRemove` provide their own directory-bound traversal. Other providers, including SFTP
and the current Windows backend, use the generic pathname walker. Inspected symlinks are removed
themselves, but concurrent directory/link replacement can redirect later child operations.
Coordinate writers before recursive removal on those providers; do not use that fallback to
delete an untrusted, concurrently modified tree.

Applications requiring directory-bound recursive removal should check
`vfs.capabilities( uri ).has( VFSCapability::RecursiveRemove )` before calling `remove()`.
The generic Windows/SFTP fallback remains available for stable trees; it does not promise
protection against concurrent directory or link replacement.

To observe deletion, pass a shared `RemoveProgress` to `remove()` and read its atomic counter
while the task runs. The built-in walks advance the count after each successful removal, including
directories and symlinks. The same counter can be shared by several removals. It gives a running
count without scanning ahead.

```cpp
auto progress = std::make_shared<RemoveProgress>();
auto task = vfs.remove( uri, RemoveOptions{ true }, token, progress );
auto deleted = progress->itemsRemoved.load();
```

To estimate a total, await `countRemovalItems( roots, progress, token )` before removing the
disjoint local roots. The scan counts files, directories, and links using the same units as
`itemsRemoved`. Read `progress->itemsTotal()` after the task completes. Remote roots, network
mounts, and incomplete scans leave the total unavailable. A tree that changes before deletion
may differ from the estimate.

### Copy and move

Recursive and cross-provider transfers are orchestrated by the VFS, not by providers:

```cpp
Transfer transfer = vfs.copy( URI( "sftp://makyo/srv/www" ), URI::fromFSPath( "/tmp/www" ) );
auto progress = transfer.onProgress( []( const TransferProgress& p ) { ... }, &uiExecutor );
transfer.completion().then( uiExecutor, []( VFSResult<TransferResult>&& r ) { ... } );
transfer.cancel();
```

To copy or move several entries, pass them together instead of starting one transfer for each:

```cpp
std::vector<TransferEntry> entries;
for ( const auto& source : selection )
    entries.push_back( { source, folder.withAppendedSegment( source.getLastPathSegment() ) } );
Transfer transfer = vfs.copy( std::move( entries ) );
```

`TransferProgress` always describes the whole operation: `filesDone` / `filesTotal` and `bytesDone` /
`bytesTotal` cover every entry, including everything inside folders. Totals are unset until all the
entries were scanned, which happens before the first one is copied. A link to a regular file counts
with the size of its target, which is what a copy transfers.

A batch copy processes its entries in order. A batch move first renames, in order, every entry that
supports a native rename, and then copies and removes the others, so a rename can complete before an
earlier entry that has to be copied. Each renamed entry counts as one file without bytes.

The first error, or a cancellation (including one answered to a conflict), stops the batch. There is
no rollback: completed renames and copies stay in place. The scan reports metadata and directory
listing failures before anything is copied, although a move may have renamed entries by then. It does
not open files: one whose metadata is readable can still fail when the copy reaches it, after earlier
files were copied.

When an entry can change what another one reads, such as a move of a folder and its child, or a copy
into a folder that is also a source, each entry is scanned and transferred before the next one, in
order. The totals then appear at the last entry. Paths are compared in canonical form, so an overlap
through a symbolic link or an SSH host alias is detected; links nested inside the copied folders are
not considered. Entries also run one by one when they use servers that cannot be told apart.

With `CopyOptions::preservePermissions`, a copied file takes the permissions reported by the open
source handle, so they belong to the content that was read even if the path was replaced after the
scan. Scanned permissions are only used when the handle cannot report them.

Moves use a native rename when both sides share a provider filesystem namespace and fall back to copy
plus removal of the entries that were completely copied; a source is never removed after a partial
transfer. The copy-and-remove fallback requires the source provider's `Remove` capability. Without
it (for example, on `zip://` and `res://`), the move returns `Unsupported` before modifying the
destination.

Copy-and-remove moves require nonempty source revisions. Each file is checked against its scanned
revision before copying and again immediately before removal. A detected change returns
`ChangedExternally`, retains the source and leaves any published destination copy available for
recovery. A provider without revisions returns `Unsupported`; use an explicit copy instead.
Revision checks are best effort: SFTP v3 revisions have second-resolution timestamps and size,
and a pathname can still change between the final stat and removal. This is not an atomic
conditional-delete operation. Native same-provider renames do not need these copy/delete checks.

Transfers resolve whether both authorities share a filesystem namespace. Equivalent local
authorities (`file:///` and `file://localhost/`) and SSH aliases sharing a resolved session are
checked using canonical paths before a destination can be modified. Self-transfers return
`InvalidOperation`. Unknown identity across authorities returns `Unsupported` conservatively;
every provider implements `sameFileSystem()` to resolve aliases or identify disjoint namespaces.
This contract also applies to same-authority transfers; authority text alone does not decide identity.
Namespace identity does not promise a rename across device boundaries.
Local overwrite renames compare native file identity (device/inode on POSIX, volume/file index
on Windows). Moving between hardlinks returns `InvalidOperation` and retains both names;
matching bytes or timestamps alone do not identify a file.

Separate SSH sessions are treated as different logical servers only when their connected TCP
endpoints differ and their verified host keys differ within the same key algorithm. Hostname
spellings alone are insufficient. Matching peers or keys, unobservable proxy/jump endpoints, and
incomparable key algorithms return `Unsupported` before destination writes. Transfers between
independently identified direct SSH servers remain supported. This cannot detect shared storage
(such as NFS) behind independent servers; remote moves retain the best-effort revision limitations
above, rather than providing a global physical-file identity guarantee.

Directory copies through one provider also compare canonical paths, resolving the nearest existing
destination ancestor before checking containment. This rejects a destination reached through a
symlink back into the source. Providers without canonicalization retain the lexical containment
check; concurrent alias changes remain outside this guarantee.

A successful completion with `result.partial()` means some entries were skipped. Inspect
`filesSkipped` and report a partial transfer to the user: existing files under `Skip`, directory
symlinks, dangling links and unsupported special files are left uncopied. Links to regular files
are copied as their contents. A move retains every skipped source entry.
During copy-and-remove moves, all child symlinks are skipped: copying their targets would not
reproduce the links, and removing a target could break another link before it is read.

File copies are written to a temporary sibling before publication. `Fail` and `Skip` also apply
when a destination appears while the copy is running. The `Overwrite` policy requires
`AtomicReplace`; otherwise the transfer returns `Unsupported` and preserves the old contents.
Creating a file with `Fail` or `Skip` requires `Rename`. Moving a symlink through the copy fallback
is unsupported; native same-filesystem renames still move the link itself.

The `copy()` and `move()` overloads that take an `onConflict` callback optionally resolve each collision during the transfer, including files inside merged directories.
The callback receives an owned `TransferConflict` with source/destination URIs and metadata and
returns `VFSTask<ConflictResolution>`. It runs on the transfer worker: dispatch
dialogs to the UI executor and resolve the task when the user answers. Cancellation stops waiting
for a decision. Completed entries are retained; the transfer continues from the conflicting entry.

The actions are `Overwrite`, `OverwriteOlder`, `Skip`, `Rename`, and `Cancel`. `OverwriteOlder`
requires both modification times and skips unless the source is newer. `Rename` accepts a validated
new basename; an empty name generates an available sibling name while preserving the extension.
Files and directories cannot overwrite one another. With `MergeDirectories`, existing directories
are merged without prompting, while file collisions still invoke the resolver.

Decisions apply to one entry. Applications implementing “Apply to All” should retain decisions for
the current operation, distinguishing directory merges from file overwrites. Explicit skips still
contribute to `TransferResult::filesSkipped`; callers can count their own skip decisions to
distinguish them from unsupported entries when reporting partial transfers.

`MergeDirectories` merges existing destination directories but reports `AlreadyExists` for files,
including files that appear during the copy. It supports copying an archive root into an existing
folder without overwriting files. The default `Fail` policy also rejects existing directories;
`Overwrite` and `Skip` merge directories and apply their respective policies to files.

Native renames also preserve an existing destination when safe replacement is unavailable.
On POSIX systems without a native no-replace rename, public no-overwrite `rename()` returns
`Unsupported` for a missing destination. High-level moves use the revision-checked copy/remove
fallback described above, including its final stat/unlink race; use copy without removal if source
writers cannot be coordinated and the source must never be deleted after a concurrent replacement.
Only the internal writer's exclusively created temporary siblings may use atomic hard-link
publication followed by unlinking the temporary name. Both names can briefly exist; if temporary
cleanup fails, the operation returns `IO` explaining that publication succeeded and both names may
remain. The destination is never removed to roll back that failure. File systems without hard
links (Haiku's BFS, FAT) instead reserve the destination with an exclusively created empty
placeholder, which fails like the link if anything exists, and rename the temporary over it.
Readers can briefly see the empty placeholder, a crash can leave it behind, and a writer that
deliberately overwrites the placeholder in that window is itself replaced. No link/unlink move of
an arbitrary public source, or existence-check-then-replacing-rename fallback, is used.

For user-initiated renames of local siblings, `renameWithFallback()` can reserve a missing
destination with an exclusive placeholder when the POSIX filesystem lacks native no-replace rename,
as on some FUSE NTFS mounts. It renames the source over that reservation without copying the
contents. The reservation is briefly visible and can survive a crash. Other writers must leave it
alone until the operation finishes. Use `rename()` when the destination must appear atomically.

Temporary publication assumes other writers cannot replace the writer's temporary pathname.
Exclusive creation prevents initial name collisions, but does not reserve the name until rename
or link/unlink publication. Atomic writes and copies therefore do not authenticate the published
bytes against a hostile directory owner or another writer with permission to replace that name.
Use a directory whose writers are trusted (or an application-private directory) for that guarantee.

### Operation feedback in eefm

Each pane's status bar summarizes its running copy, move, extraction, compression, deletion
and trash jobs. Pasting or dropping several items is one job. While it copies, the status bar shows
the files and bytes done out of their totals, and the progress bar covers the whole job; a job with
a single file shows only its bytes. With several jobs running, the status bar shows their number and
the sum of their files and bytes. Click the operation name/count or progress indicator to open a popup for that
pane, with the total progress of each job and the file it is processing. Jobs with an unknown total show a spinner. A permanent delete updates its item count as
entries are removed and shows the current selected file or directory in the popup. Each cancellable
job has a **Cancel** button. Cancellation stops remaining work, and entries already deleted
stay deleted. Jobs waiting to start or scan show **Preparing...**, and cancellation stays visible
as **Cancelling...** until the worker acknowledges it.

Escape, the popup's close button, or clicking outside dismisses the popup while jobs keep running.
Completed jobs disappear, and the popup closes when that pane has no remaining jobs. The status
bar's **Cancel All Operations** button requests cancellation for every cancellable job in that pane.

**Settings → Files → Behavior → Count Items Before Deleting on Local Disks** is off by default.
Enable it to count local entries before deleting and show a progress bar with a total.
SFTP and network mounts show the running count as entries are deleted.

Quitting or closing the window with **Exit on Close** enabled asks for confirmation while file
operations are running. **Keep Running** leaves the operations active, and **Exit Anyway** exits
through normal shutdown. Closing a window configured to stay in the background keeps its
operations running without an exit prompt.

## Recursive size measurements

`directoryStats()` measures a file, a directory tree, or a vector of selected URIs asynchronously.
It reports logical file bytes, optional allocated bytes, file and subfolder counts, and whether
unreadable entries or missing logical sizes made the result incomplete.

```cpp
CancellationSource cancel;
auto task = vfs.directoryStats( folder,
    [&uiExecutor]( const DirectoryStats& subtotal ) {
        // Progress runs on a worker. Own the snapshot when dispatching UI work.
        uiExecutor.execute( [subtotal] { /* display the subtotal */ } );
    }, cancel.token() );
std::move( task ).then( uiExecutor, []( VFSResult<DirectoryStats>&& result ) {
    // Check result.value().incomplete() before presenting an exact total.
} );
// Stop the scan without modifying files:
cancel.cancel();
```

Hidden entries are included. Symbolic links count as files, contribute no bytes, and are never
followed, including a selected root link. Directory metadata contributes to allocated space, but
not logical file size. Selected root directories are excluded from the subfolder count. Overlapping
URI selections are collapsed; hard links contribute bytes once when native identities are known.

Allocated size is reported by local providers. It is not estimated by rounding logical size to a
block boundary. A zero allocation is valid, including sparse files. Providers without allocation
metadata, such as archive and SFTP providers, still report logical totals but leave `allocatedSize`
unset. Allocated bytes describe filesystem allocation, not exclusive physical ownership of blocks
shared by filesystem clones or compression/deduplication.

Root errors fail the task. Errors below a root leave an incomplete subtotal and record the first
error and the number of unreadable entries. Cancellation returns `Cancelled` after publishing a
final subtotal. Progress is throttled to 200 ms plus the final snapshot. These measurements are
best effort, not an atomic snapshot of a tree being modified; directories deeper than 256 levels
are reported as incomplete.

## Watching

```cpp
vfs.watch( uri, WatchOptions{ /*recursive*/ true } )
	.then( ui, [this]( VFSResult<WatchHandle>&& watch ) {
		mWatch = std::move( watch ).value();
		mWatch.onEvents( ui, [this]( WatchEventBatch&& batch ) { ... } );
	} );
```

Events are relative to the watched root and arrive in coalesced batches through the executor you
choose. `RescanRequired` means continuity was lost (missed native events, reconnection, overflow):
re-list the directory. `WatchHandle::status()` reports `Active`, `Polling`, `Reconnecting` or
`Failed`, so a broken remote watch never looks healthy.

The generic polling backend refuses an initial snapshot above 100,000 entries with `Unsupported`.
If an existing watch exceeds that limit, it reports `Failed` and one `RescanRequired` event, then
stops polling that scope. Register smaller scopes to restore coverage. Partial snapshots are never
reported as complete watches. Any local native event received during registration causes
`RescanRequired`. Early event payloads are not replayed because newer live events can arrive
concurrently with publication of the registration.

Backends:

- `file://`: efsw native watching. Directories on a network mount are polled through the VFS
  instead (see Network mounts).
- `sftp://`: `efsw-agent --stdio` runs on the server through an exec channel of the same SSH
  connection (one agent per connection, many watches). When the agent dies or the connection drops,
  watches report `Reconnecting`, re-register and emit `RescanRequired`. If the agent is not
  installed they fall back to polling over SFTP. SFTP itself never depends on the agent.
- Anything else: polling through the VFS (`PollingWatchBackend`).

To establish a consistent view, watch first, list second, then apply the events that arrived during
the listing; `VFSDirectoryModel` does exactly that.

## Batch rename

`batchRename()` renames siblings using the provider's existing rename operation. It runs planning,
metadata preflight and execution on the orchestration pool, with cooperative cancellation:

```cpp
BatchRenamePattern pattern;
pattern.text = "Photo ###";
pattern.startIndex = 1;
auto task = vfs.batchRename( folder,
    { { "first.tar.gz", "tar.gz" }, { "second.txt", "txt" } }, pattern );
```

`BatchRenameItem` contains the original basename and a recognized extension without its dot. The
caller supplies its MIME/extension policy and passes an empty extension for directories. The
numbering follows input order. A consecutive `#` group sets zero padding; `Position::Before` and
`After` retain the old stem. `Mode::ReplaceText` performs literal, case-sensitive replacement and
trims leading spaces; `Mode::AddText` prepends/appends literal text. Extensions retain their case
and are appended only once. `BatchRenamePattern::apply()` exposes the same pure transformation for
previews, with no filesystem access. `allowUnnumbered` permits replacing names without a number
when the caller has established that their extensions distinguish the results.

The complete plan is checked for invalid/duplicate names, missing sources and existing destinations
before the first rename. Existing entries, including symbolic links, are never overwritten. The
provider still enforces collisions if a concurrent writer creates a target after preflight. Swaps
and cycles are not staged through temporary names; targets occupied by other batch items fail
preflight too.

The task's `BatchRenameResult` owns the original `items`, proposed `names`, a `completed` prefix
(including unchanged items), and an optional operation `error`. Inspect that error even when the
task result is successful. Planning errors have no completed items; cancellation or an execution
error may follow earlier completed renames, which remain applied. The result retains those names
so callers can refresh selection and relocate open locations after partial completion. This is a
sequence of provider operations, not a transaction against concurrent writers.

## Images, style sheets and documents of the UI

The UI can load its resources from every registered provider, wherever it accepts an `http(s)` URL:

```cpp
#include <eepp/vfs/ui/vfsresourceloaders.hpp>

VFSResourceLoaders::install( vfs );
markdownView->loadFromFile( "sftp://makyo/docs/README.md" ); // With its images.
image->setProperty( "src", "zip:///home/black/icons.zip!/folder.svg" );

// Before destroying the VFS:
VFSResourceLoaders::uninstall();
```

It covers `UIImage`, `<img>`, CSS backgrounds, fonts, style sheets and their `@import` rules, and the
documents of `UIWebView` and `UIMarkdownView`. Call `install()` again after registering a provider
with a new scheme. Files over 64 MiB fail to load. `file` keeps its own loader.

What a document can load depends on where it comes from: a web page can only load `http(s)`
resources, a document of another scheme also those that share its scheme and authority, and local
documents and application widgets everything. Only the last two can load local files. See
`UISceneNode::canRequestResource()` and `UISceneNode::canLoadFiles()`.

Applications can load other schemes without this module, with
`WebResourceCache::setDefaultSchemeFetcher()`.

## VFSDirectoryModel

A `UI::Models::Model` for one directory of any scheme:

```cpp
auto model = VFSDirectoryModel::New( uiExecutor );
tableView->setModel( model );
model->setURI( URI( "sftp://makyo/home/black" ) );
```

It enumerates incrementally (the first rows appear after the first batch), discards results of
previous navigations, stays live through watches (row inserts/deletes keep the selection), and
exposes `loadState()`, `error()` and `watchStatus()`.
`Config::naturalSort` orders ASCII digit runs in names by numeric value (`file2` before `file10`),
including name tie-breaks when sorting other columns. It defaults to false. Name comparisons ignore
ASCII case, with a bytewise tie-break for equal numbers/case; directories precede files in either
sort direction. The natural comparator does not allocate or overflow on long digit runs.
Fast listings coalesce subsequent batches before merging them into the sorted rows; slow listings
publish new rows at the next batch after 50 ms, and the last batch always flushes pending entries.

A file being written can change many times per second. Set `Config::updateInterval` to limit how
often listed entries update, and `Config::runAfter` to provide the UI-thread timer it needs:

```cpp
config.updateInterval = Milliseconds( 200 );
config.runAfter = [node]( const Time& delay, auto function ) {
    node->setTimeout( std::move( function ), delay );
};
```

The first change shows immediately and the last one is always applied. New, removed and renamed
entries do not wait. The default interval is zero, which applies every change as it arrives.

Updates follow the events of the watch. The exception is a watch whose
`WatchHandle::reportsOpenFileWrites()` is false: local folders on macOS and Windows, where
writes may only be reported when the file is closed. There, if `runAfter` is set, the model also reads growing files on
a timer, less and less often once their size stops changing, and then stops.

Columns are Name, Size, Modified, Type, Permissions, Owner, Group, Created, Accessed, File Extension,
Link Destination, Path and Folder Name; cells carry a per-column CSS class (`vfs_size`, ...).
Unknown timestamps and unavailable link targets display as empty cells. File Extension preserves
case, sorts without case sensitivity, and is empty for directories and extensionless dotfiles.
Path is the containing directory (a native path for local files, a URI for other providers);
Folder Name is its last path segment. Both are shared by every row of the current directory.
Applications customize the text with `setTypeProvider()`,
`setTimeFormatter()` and `setItemCountFormatter()`. With `Config::countDirectoryItems` (or
`setCountDirectoryItems()`), directories are counted in the background and the Size column shows
"N items". `setNameFilter( pattern, mode, caseSensitive )` filters rows by name with unanchored
`PlainText`, `Glob` or `RegEx` patterns, like Dolphin's filter bar.

## MTP

On Linux, eefm lists Android devices in **Devices** when USB File Transfer is enabled.
Selecting a device opens its storage through `mtp:/`. Browsing, copying in either direction,
creating folders, renaming within a folder, and deleting use the VFS. Apps can register the
provider explicitly by constructing an `MTPProvider` with their VFS I/O pool.

The backend uses `libudev.so.1` for discovery and `libmtp.so.9` for access. The user needs USB
permissions for the device, typically provided by the package that installs MTP udev rules.
If another application holds the MTP USB interface, release that application's MTP session
and refresh the tab in eefm.
eefm releases an idle session a few seconds after its last MTP tab closes and any
transfers finish. libmtp resets Android devices when releasing the session, and the device
enumerates again. A device's `mtp:/` location uses its name and USB serial number (or USB port),
so it stays the same across resets and replugs.
A session reports what the device and libmtp cached for it: changes made on the device by
other means, such as apps on an Android phone, may not appear until a new session starts.
**Reload** (F5) calls `VirtualFileSystem::invalidate()`, which ends the session; the next listing
opens a new one. The reload waits until a reset device enumerates again. A session still used by
a transfer or an open file is kept. Nothing else restarts sessions, so other listings and
transfer checks use the current session. Uploads stream to a temporary object whose final
name is published after eefm verifies the stored size and checks the source size and revision.
If a filename already exists, eefm can overwrite it or keep both copies. Overwrite keeps the
previous version as `eefm-backup-*.bak` until eefm confirms the new file at its final name.
If the device disconnects during this switch and the final name is missing after reconnecting,
rename the backup back to the original name. An interrupted upload may also leave an
`eefm-upload-*.part` object in the destination folder.

When copying a folder to a new MTP path, eefm copies and verifies the tree inside an
`eefm-folder-*.part` directory next to the requested destination. It publishes the tree with a
single folder rename after checking that the final name is available. An interruption or a
destination that appears during the copy can leave the staged folder in place for recovery.
An interrupted tree may contain an incomplete file.
Source folders with names that differ only by ASCII case use per-entry conflict handling along
the affected branch. Devices can map those names to the same file, so choosing **Keep Both**
gives the incoming file a distinct name. Other new subfolders can still use folder staging.
MTP exposes recursive folder deletion. To move a folder from MTP to another filesystem, copy
it and then explicitly delete the source folder after verifying the copy.

Run the Linux regression fixture after building unit tests with
`python3 projects/scripts/tests/test_eefm_mtp_linux.py`. It simulates a device through the
runtime library interfaces without accessing USB hardware.

## SFTP

SFTP is built by default (disable it with `--without-vfs-sftp`, Premake 4 or 5; it is never built
for emscripten). This compiles the vendored libssh2
(`src/thirdparty/libssh2`) against eepp's mbedTLS, or OpenSSL when `--with-openssl` is used.

`sftp://host/path` resolves `host` through OpenSSH configuration exactly like `ssh host` would:
`~/.ssh/config` and the system `ssh_config`, `Host`/`Match` (all client criteria), `Include`,
first-value-wins, `HostName`, `Port`, `User`, `IdentityFile`, `IdentityAgent`, `IdentitiesOnly`,
`ProxyJump`, `ProxyCommand`, `UserKnownHostsFile`, `StrictHostKeyChecking`, `HostKeyAlias`,
algorithm lists, hostname canonicalization and the final re-parse pass. A user or port in the URI
overrides the configuration. Passwords are rejected in URIs. `SSHConfigEvaluator` is usable on its
own and is tested against `ssh -G`.

Ed25519 identity files and host keys and the `curve25519-sha256` key exchange are supported with
both crypto backends. mbedTLS does not implement them, so the vendored libssh2 gets them from
Monocypher (`src/thirdparty/monocypher`, `src/thirdparty/libssh2/src/mbedtls_ed25519.c`).

Host keys follow `StrictHostKeyChecking`. Unless `HostKeyAlgorithms` is configured, the host key
algorithms that known_hosts already has keys for are preferred, as OpenSSH does. Changed keys are always refused. For unknown keys with
`ask`, the provider asks an application `SSHHostKeyVerifier`; secrets (passwords, passphrases,
keyboard-interactive answers) come from an `SSHAuthenticationHandler`. Both return tasks, so the
SSH I/O thread never blocks while the user answers. Accepted keys are appended atomically to the
user's known_hosts file.

Authentication order: ssh-agent, identity files (asking for passphrases), keyboard-interactive,
password, filtered by `PreferredAuthentications` and the `*Authentication` options.

Connections are pooled per effective configuration and shared by every operation and watch. All
sessions are driven by one non-blocking I/O thread. `posix-rename@openssh.com` (atomic replace),
`fsync@openssh.com` and `statvfs@openssh.com` are detected per server.

`SFTPProviderConfig::operationTimeout` bounds each started operation (30 seconds by default),
including waits for socket readiness. This applies even when `ServerAliveInterval` is unset.
Expiration fails the entire session and all queued operations with `TimedOut`; a later request
establishes a new session. Set a longer duration for operations expected to take more time.

eefm opens files from SFTP and other non-local providers as local copies after an explicit prompt.
Edits are not uploaded automatically. Each open downloads to a fresh private cache folder; earlier
copies remain available, so reopening cannot silently discard local edits.

`eefm` also provides **Quick Preview**, disabled by default. Enable it with **F11**,
**Show Panels → Quick Preview**, or **Configure eefm → Files → Quick Preview**. The panel follows
one selected file in the active pane and remembers its visibility and width between sessions.
Text is read-only and uses the syntax highlighting module; images use eepp's image viewer and
audio uses its player, with playback started explicitly. Selection changes and closing the panel
stop playback and cancel pending reads. Preview passes VFS streams directly to its loaders, including for archive
members and SFTP files, without creating local copies or whole-file VFS buffers. Text previews accept files up to 2 MiB;
image and audio previews accept files up to 128 MiB.

Image thumbnails are enabled by default in `eefm`. **Configure eefm → Files → Icons** controls
thumbnail display, cache format (QOI by default), persistence, shared-cache clearing, and optional archive/remote thumbnails.
See [Image thumbnails and EXIF orientation](image_thumbnails.md) for the reusable service and
cache behavior.

### efsw-agent

`efsw-agent` is part of efsw (`src/agent/efsw-agent.cpp`, protocol in
`include/efsw/agent_protocol.hpp`). It has no eepp dependency and only reports changes. Install it
on the server's `PATH`, or set `SFTPProviderConfig::watchAgentCommand`. The eepp build produces
`bin/efsw-agent` for the build host.

Agent/watch establishment allows five seconds before falling back to polling. Applications can
choose a different bound when registering the backend with
`provider->createWatchBackend( vfs, Milliseconds( 500 ) )`; SSH connection/authentication deadlines
remain independent.

### Known limitations

- FIDO security-key identity files (`ssh-keygen -t ed25519-sk` / `ecdsa-sk`) are not supported
  with either crypto backend: signing needs the hardware token (libfido2), which libssh2 leaves to
  the application. Such keys can be used through ssh-agent, which signs on the token's behalf
  (untested).
- `Match localnetwork` is not implemented on Windows.
- Jump hosts use their own `ssh_config` entries, but their own `ProxyJump`/`ProxyCommand` are
  ignored (the chain comes from the destination).
- Operations on one SSH connection are serialized; a long transfer delays metadata requests on the
  same connection.
- The efsw-agent is not deployed automatically.

## ZIP archives (`zip://`)

`ZipProvider` is registered by default. Build archive locations with `makeURI()` rather than
concatenating paths: the backing file URI and the path inside the archive are separate identities.
Locations use `zip:///path/archive.zip!/member`. The host, when present, identifies a local UNC
archive. Literal `!` characters in the backing path are doubled, so a directory named `packages!`
uses `packages!!/` before the archive boundary. Member names use ordinary URI escaping.
`withAppendedSegment()` appends a member; eefm handles crossing the archive root with Up.

```cpp
URI archive = URI::fromFSPath( "/home/me/downloads/package.zip" );
URI root = ZipProvider::makeURI( archive );
URI folder = root.withAppendedSegment( "docs" );

vfs.listAll( folder ).then( ui, []( VFSResult<std::vector<VFSFileInfo>>&& entries ) { ... } );
vfs.openStream( folder.withAppendedSegment( "README.txt" ) );
vfs.copy( folder, URI::fromFSPath( "/home/me/extracted-docs" ) );
```

Directories exist both for explicit directory entries (including empty directories) and implicitly
for the parents of files. Listings include uncompressed file sizes and entry timestamps. Permission bits are unspecified
(the archive API does not expose them), so copies receive the destination filesystem's defaults. Browsing
never registers an archive in `PackRegistry` or `PackFileIndex`, so archive contents do not become
application resources. Opening a missing archive reports `NotFound` and never creates a file.

The provider is read-only: creating, replacing, renaming or deleting entries returns `ReadOnly`.
Files stream through independent readers without extracting the entire entry into memory.
Sequential reads retain the decompression position; seeking backwards replays the compressed
prefix with bounded scratch memory. `Seek` is advertised; `RandomAccess` is not. CRC failures are
reported as `IO`, including when the final read requests exactly the remaining file size.

Changes to the backing file invalidate its cached index for new operations. Open handles keep
their original reader and metadata; modifying an archive in place can cause their reads to fail.
The normal VFS polling backend detects archive changes. Archives on network mounts use the local
I/O scheduler's mount isolation and timeouts.

Only `file://` backing archives are supported initially. Password-protected entries and unsupported
compression methods report `Unsupported`. ZIP symlink attributes are not followed: their stored
data is exposed as a regular file. Unsafe names (absolute paths, traversal components, backslashes
or drive/stream colons) are excluded. Indexes have no fixed entry limit beyond what the ZIP
format and libzip support; their memory grows with the size of the central directory.
Inconsistent central directories return `InvalidOperation`. At most eight indexes are cached;
existing handles can retain older indexes.

Legacy InfoZIP archives without ZIP64 records, whose 16-bit entry count wraps past 65,535, are
read using the central directory size; the recovered count must match the entries present.

In eefm, Enter or double-click on a local `.zip`, `.jar`, `.apk`, `.epub`, `.whl`, `.vsix`,
`.xpi`, `.cbz` or `.kmz` file enters it. These ZIP-based formats share `ZipProvider` and
`zip://` locations. For `.docx`, `.odt` and `.kra` documents, **Browse Contents** in the context
menu opens the ZIP container. Enter or double-click opens the document in its associated application.
The archive context menu offers **Open in eefm** for browsing and **Open with <application>**
for launching the named external application. The **Open With** submenu also opens files externally.
Files inside open through the usual
application flow, and copying entries out uses VFS transfers. Up at the archive root returns to its
containing folder and selects the archive. History and saved tabs retain archive locations. The
location bar displays a readable address such as
`zip:///home/me/downloads/package.zip!/docs`, which can also be typed or pasted there.

For lower-level archive access, construct `Zip archive(false)` to opt out of the resource registry
and call `archive.open(path, Zip::OpenMode::ReadOnly)`. `entryCount()`, `entry()` and `openStream()`
provide metadata and streaming access. Streams borrow the archive and must be destroyed before it;
callers sharing an archive across threads must serialize access. `open()` never creates a missing
file; writing starts explicitly with `create()`. The default constructor retains resource-pack
registration for the engine and other existing pack consumers.

### Creating ZIP archives

`createZip()` creates a new archive at a local `file://` destination from a selection of VFS
files and folders. Input can come from any readable provider. It returns the same `Transfer`
handle used by copy/move, with cancellation, coalesced progress and a completion task:

```cpp
auto operation = vfs.createZip( { URI::fromFSPath( "/home/me/project" ) },
                               URI::fromFSPath( "/home/me/project.zip" ) );
auto subscription = operation.onProgress( []( const TransferProgress& progress ) {
    // bytesDone / bytesTotal describe uncompressed input.
}, &uiExecutor );
operation.completion().then( uiExecutor, []( VFSResult<TransferResult>&& result ) {
    // Success means that the completed archive has been published.
} );
// operation.cancel();
```

Selected folders retain their top-level name. Files, hidden entries, empty folders, stored
permission bits and modification times are preserved. Symbolic links are stored as links and
never traversed. Unsupported special files fail the operation rather than silently disappearing.
Sources must remain stable while compression runs; observed changes fail before publication.
Existing destinations are never overwritten, including files that appear during compression.
The archive is written into an exclusive temporary sibling, then published on success; failure
or cancellation removes that temporary. Compression uses DEFLATE level 9 by default.

In eefm, the **Compress** context submenu offers **Compress to "name.zip"** and **Compress To...**.
The latter accepts a local path or file URI, including when the source is remote or inside an
archive. If the requested name already exists or another compression job is creating it, eefm
chooses the first available numbered name, such as `name (1).zip` or `name (2).zip`. Progress and
cancellation appear in the originating pane. The finished ZIP is selected in views showing the
destination folder.

For direct ZIP writing, `addFile(path, name)` and `addStream(factory, size, name)` defer reads until
`close()`. Stream factories open one input at a time, so an archive with many files does not keep
all of them open. `addData()` copies its input into owned storage; use it for small memory data,
not large files. `addDirectory()` preserves empty folders. Always check `close()` for finalization
errors, and use `discard()` to abandon queued changes without writing. `EntryOptions` controls
stored metadata and compression level. The legacy `Pack` memory overload remains available;
`addData()` and streaming sources accept lengths beyond its 32-bit limit.

`Zip(false).create(output)` can write directly into an empty, seekable `IOStream`. The caller
retains the output until `close()` or `discard()` and owns flushing and publication/rollback.
`setCancellationToken()` and `setProgressCallback()` apply during finalization, including within
one large entry. These operations run synchronously: call them from a worker, not the UI thread.

### Decompressing a single file

`VirtualFileSystem::decompress(source, destination, mode)` streams gzip, Brotli, or zlib-wrapped
Deflate data into a new file. Progress measures bytes read from the compressed input. The transfer
result reports the size of the decoded file. The VFS publishes the output after decoding succeeds
and leaves an existing destination in place.

In eefm, right-click a standalone `.gz` or `.br` file and choose **Decompress**. The output appears
beside the source with the compression suffix removed. Compressed TAR files use the archive
**Extract** menu.

## Runtime archives (`archive://`)

`ArchiveProvider` is registered by default but loads libarchive only when used, on an I/O worker.
It requires a compatible libarchive **3.x** shared library, with no libarchive development headers
or build-time link dependency. Missing libraries, unsupported ABI versions and missing required
symbols return `Unsupported`; the rest of the VFS, including bundled ZIP support, remains available.
Emscripten and iOS have no runtime backend.

Open the first RAR volume. For `archive.part01.rar` sets, open `archive.part01.rar`. For older
sets with `archive.r00`, `archive.r01`, and so on, open `archive.rar`. Keep the parts in the same
directory. The provider supplies the volumes in order for browsing and extraction.

For byte-split 7z and ZIP archives, open `archive.7z.001` or `archive.zip.001`. For native split
ZIP archives (`archive.z01`, `archive.z02`, …), open the final `archive.zip`. `zip://` detects
these ZIP volumes and reads them through the runtime archive backend.

```cpp
URI backing = URI::fromFSPath( "/home/me/downloads/source.tar.gz" );
URI root = ArchiveProvider::makeURI( backing );
vfs.listAll( root );
vfs.copy( root.withAppendedSegment( "source" ), URI::fromFSPath( "/home/me/source" ) );

auto provider = std::dynamic_pointer_cast<ArchiveProvider>( vfs.provider( "archive" ) );
provider->support().then( ui, []( VFSResult<ArchiveSupport>&& support ) {
    // version, formats and compression filters from the installed runtime library.
} );
```

Locations use `archive:///path/source.tar.gz!/member`, with the same bang escaping, member path
rules and archive-root navigation as `zip://`. Only local `file://` backing archives are accepted.
An optional constructor `libraryPath` selects an exact library; otherwise the provider tries the
platform's usual libarchive names (including `/usr/lib/libarchive.2.dylib` on macOS).

Supported readers are enabled individually: TAR (including GNU and PAX variants), CPIO, ar, 7z,
RAR/RAR5, ISO9660, CAB, LHA, XAR and ZIP, when supplied by the loaded library. Compression filters
include gzip, bzip2, xz, LZMA, lzip, zstd and lz4 when built into that library. `support()` reports
the enabled set. External decompression programs are never enabled. Recognition does not guarantee
every entry can be decoded: encrypted or unsupported entry data and detected corruption report
errors when read. Integrity checks follow the installed libarchive; there is no extra checksum pass.
In particular, libarchive 3.8.2's gzip reader does not verify the gzip trailer CRC.

`eefm` recognizes `.tar`, `.tar.gz`, `.tgz`, other common compressed TAR suffixes, `.7z`, `.rar`,
`.iso`, `.cab`, `.cpio`, `.ar`, `.deb`, `.udeb`, `.rpm`, `.xar`, `.lha`/`.lzh` and `.zipx` as
browsing candidates. Extensions are case-insensitive. A `.deb` or `.udeb` opens its outer ar
container. To browse a nested archive, copy it out first. ZIPX entries use the decoders supplied
by the loaded libarchive.

Right-click a single recognized local archive in `eefm` for the **Extract** submenu. The first
action extracts into a folder named after the archive (for example `package.tar.gz` into
`package/`); **Extract Here** uses its containing folder. **Extract To...** accepts a destination
folder path or URI, including writable SFTP locations. Extraction uses VFS transfers with progress,
cancellation and confirmation before overwriting existing files. Hidden entries are included.
The pane status shows bytes extracted. When libarchive builds its index, it shows the number
of entries found. The operations popup names the entry being opened during decoder setup.
It follows VFS copy semantics: links to files are copied as contents, while directory symlinks and
unsupported special entries are skipped and reported as a partial transfer. Links are not recreated.

The provider is read-only; moves out fail before copying because source removal is unavailable.
Indexing scans headers and skips entry data without extracting it into memory. Compressed archives
may require decompression during indexing. Each opened file has an independent streaming reader;
opening a late entry or seeking backwards can replay the archive prefix, so repeated random reads
can be expensive. For plain and gzip TAR, an explicit file close returns one idle reader to its
index: opening later entries can continue forward, avoiding repeated prefix decompression when
entries are opened in archive order. Other codecs and formats are released on close, so large
decoder windows or solid blocks are not retained by the index. `Seek` is supported, `RandomAccess`
is not.

Copying a directory out of an archive, including its root, reads the members in archive order
with one decoder owned by the transfer, so compressed and solid archives such as 7z are decoded
once rather than once per file. The transfer releases that decoder when it ends. Each destination
folder is created, or resolved through the conflict resolver, before its first member is
written: a renamed folder receives all of its members, and a skipped one skips its whole subtree.
Empty folders are created after the files. Links to files, and a file written again after another
writer created it during the copy, are read through separate readers.
Idle readers close their native files; reuse reopens at the saved input position and checks the
backing revision again. Cached decoder state therefore does not block deleting or replacing the
archive on Windows. Data is not cached as extracted files.

Symbolic and hard links resolve only inside the archive, with a 40-link limit; native filesystem
targets are never followed. Device nodes and FIFOs can be listed but cannot be opened as files.
Unsafe member names are excluded using the same checks as ZIP. Indexes have a 262,144-entry limit
and a conservative 64 MiB metadata budget, including implicit directories and indexed path components, with
at most eight cached indexes. These limits cover the provider's index, not libarchive's own decoder
working memory. Open handles can retain older indexes.

Backing-file revisions invalidate cached indexes for new operations. Existing readers retain their
opened file and library; reopening for a backward seek after replacement reports `ChangedExternally`.
In-place modifications may cause read errors. Network mounts use the local scheduler's isolated
lanes and buffer-safe timeouts, and archive changes can be watched through the VFS polling backend.

## Resources (`res://`)

`System::PackFileIndex` (formerly `System::VirtualFileSystem`) indexes the files of every open `Pack`. `res:///fonts/a.ttf` maps to the pack path
`fonts/a.ttf`; directories are implicit. The provider is read-only and extracts files to memory
when they are opened.
