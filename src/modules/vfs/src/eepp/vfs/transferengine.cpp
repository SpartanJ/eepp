#include <eepp/system/time.hpp>
#include <eepp/vfs/transferengine.hpp>

#include <algorithm>
#include <eepp/core/containers.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/vfs/detail/archiveextraction.hpp>
#include <eepp/vfs/detail/filewriter.hpp>
#include <eepp/vfs/detail/providertype.hpp>
#include <eepp/vfs/detail/transferstate.hpp>
#include <eepp/vfs/path.hpp>
#include <eepp/vfs/providers/archiveprovider.hpp>
#include <eepp/vfs/providers/mtpprovider.hpp>
#include <eepp/vfs/providers/zipprovider.hpp>
#include <eepp/vfs/virtualfilesystem.hpp>

using namespace EE::System;

namespace EE { namespace VFS {

using detail::ArchiveExtraction;
using detail::await;
using detail::FileWriter;

namespace {

/** Reports how many entries an archive index has read, while indexing blocks the transfer. */
detail::ArchiveIndexProgressCallback
reportIndexing( const std::shared_ptr<detail::TransferState>& state ) {
	return [state = std::weak_ptr<detail::TransferState>( state )]( Uint64 entries ) {
		if ( auto transfer = state.lock(); transfer && !transfer->isCancelled() )
			transfer->updateActivity( { entries, TransferPhase::IndexingArchive } );
	};
}

} // namespace

Transfer TransferEngine::start( VirtualFileSystem& vfs, std::shared_ptr<ThreadPool> pool,
								URI source, URI destination, const CopyOptions& options, bool move,
								TransferConflictResolver onConflict ) {
	auto state = std::make_shared<detail::TransferState>();
	Transfer transfer( state );
	if ( !pool ) {
		state->complete(
			Err( VFSError( VFSErrorCode::InvalidOperation, source, "VFS is shutting down" ) ) );
		return transfer;
	}
	auto engine =
		std::make_shared<TransferEngine>( vfs, state, std::move( source ), std::move( destination ),
										  options, move, std::move( onConflict ) );
	pool->run( [engine = std::move( engine ), state]() { state->complete( engine->run() ); } );
	return transfer;
}

TransferEngine::TransferEngine( VirtualFileSystem& vfs,
								std::shared_ptr<detail::TransferState> state, URI source,
								URI destination, CopyOptions options, bool move,
								TransferConflictResolver onConflict ) :
	mVfs( vfs ),
	mState( std::move( state ) ),
	mSource( std::move( source ) ),
	mDestination( std::move( destination ) ),
	mOptions( options ),
	mOnConflict( std::move( onConflict ) ),
	mToken( mState->token() ),
	mMove( move ) {
	if ( mOptions.chunkSize == 0 )
		mOptions.chunkSize = FileWriter::IOChunkSize;
}

VFSResult<TransferResult> TransferEngine::run() {
	auto srcProvider = mVfs.providerFor( mSource );
	auto dstProvider = mVfs.providerFor( mDestination );
	if ( !srcProvider )
		return Err( VFSError( VFSErrorCode::Unsupported, mSource, "Unknown scheme" ) );
	if ( !dstProvider )
		return Err( VFSError( VFSErrorCode::Unsupported, mDestination, "Unknown scheme" ) );
	if ( mSource == mDestination )
		return Err( VFSError( VFSErrorCode::InvalidOperation, mSource,
							  "Source and destination are the same" ) );
	if ( !mMove ) {
		if ( auto* zip = dynamic_cast<ZipProvider*>( srcProvider.get() ) ) {
			if ( auto archive = mVfs.provider( "archive" );
				 archive && detail::isExactProvider<ArchiveProvider>( *archive ) ) {
				auto split = await( zip->splitArchiveURI( mSource, mToken ) );
				if ( !split )
					return Err( std::move( split ).error() );
				if ( !split.value().empty() ) {
					mSource = std::move( split ).value();
					srcProvider = std::move( archive );
				}
			}
		}
	}
	mSrcProvider = srcProvider.get();
	mDstProvider = dstProvider.get();
	if ( detail::isExactProvider<ArchiveProvider>( *mSrcProvider ) )
		mArchiveSource = static_cast<ArchiveProvider*>( mSrcProvider );

#if EE_PLATFORM == EE_PLATFORM_LINUX
	// Keep both attachments alive across USB requests, including time spent
	// waiting for a conflict decision or for a different filesystem.
	auto holdMTP =
		[&]( VFSProvider& provider,
			 const URI& uri ) -> VFSResult<std::shared_ptr<MTPProvider::AttachedDevice>> {
		if ( auto* mtp = dynamic_cast<MTPProvider*>( &provider ) )
			return await( mtp->holdDevice( uri, mToken ) );
		return Ok( std::shared_ptr<MTPProvider::AttachedDevice>{} );
	};
	auto sourceDevice = holdMTP( *mSrcProvider, mSource );
	if ( !sourceDevice )
		return Err( std::move( sourceDevice ).error() );
	auto destinationDevice = holdMTP( *mDstProvider, mDestination );
	if ( !destinationDevice )
		return Err( std::move( destinationDevice ).error() );
#endif

	if ( mSrcProvider == mDstProvider ) {
		auto same = await( mSrcProvider->sameFileSystem( mSource, mDestination, mToken ) );
		if ( !same )
			return Err( std::move( same ).error() );
		mSameFileSystem = same.value();
	}
	// Equivalent authorities can name the very same file. Check before even attempting a
	// native move; copy/delete must never publish onto, or remove, its own source.
	if ( mSameFileSystem && !mSource.hasSameAuthority( mDestination ) ) {
		auto destination = await( mDstProvider->stat( mDestination, {}, mToken ) );
		if ( destination ) {
			auto same = isSameFile( mSource, mDestination );
			if ( !same )
				return Err( std::move( same ).error() );
			if ( same.value() ) {
				return Err( VFSError( VFSErrorCode::InvalidOperation, mDestination,
									  "Source and destination are the same file" ) );
			}
		} else if ( !destination.error().is( VFSErrorCode::NotFound ) ) {
			return Err( std::move( destination ).error() );
		}
	}

	if ( mMove && mSameFileSystem && mOnConflict ) {
		for ( ;; ) {
			auto existing =
				await( mDstProvider->stat( mDestination, StatOptions{ false }, mToken ) );
			if ( !existing ) {
				if ( !existing.error().is( VFSErrorCode::NotFound ) )
					return Err( std::move( existing ).error() );
				break;
			}
			auto info = await( mSrcProvider->stat( mSource, StatOptions{ false }, mToken ) );
			if ( !info )
				return Err( std::move( info ).error() );
			if ( mOptions.overwrite == OverwritePolicy::MergeDirectories &&
				 info.value().isDirectory() && existing.value().isDirectory() ) {
				mRootConflictResolved = true;
				break;
			}
			auto resolved =
				resolveConflict( info.value(), existing.value(), mSource, mDestination );
			if ( !resolved )
				return Err( std::move( resolved ).error() );
			const auto& decision = resolved.value();
			if ( decision.action == ConflictAction::Skip ) {
				++mResult.filesSkipped;
				return Ok( mResult );
			}
			if ( decision.action == ConflictAction::Rename ) {
				auto renamed =
					renamedDestination( mDestination, decision.name, info.value().isDirectory() );
				if ( !renamed )
					return Err( std::move( renamed ).error() );
				mDestination = std::move( renamed ).value();
				continue;
			}
			if ( info.value().isDirectory() != existing.value().isDirectory() )
				return Err( VFSError( existing.value().isDirectory() ? VFSErrorCode::IsDirectory
																	 : VFSErrorCode::NotDirectory,
									  mDestination ) );
			mRootConflictResolved = true;
			break;
		}
	}
	if ( mMove && mSameFileSystem ) {
		auto renamed = await( mSrcProvider->rename(
			mSource, mDestination,
			RenameOptions{ mRootConflictResolved ||
						   ( !mOnConflict && mOptions.overwrite == OverwritePolicy::Overwrite ) },
			mToken ) );
		if ( renamed ) {
			mResult.renamed = true;
			mState->updateProgress(
				[&]( TransferProgress& p ) {
					p.currentSource = mSource;
					p.currentDestination = mDestination;
					p.filesDone = 1;
					p.filesTotal = 1;
				},
				true );
			return Ok( mResult );
		}
		const auto code = renamed.error().code;
		bool fallback = code == VFSErrorCode::Unsupported || code == VFSErrorCode::NotEmpty ||
						( code == VFSErrorCode::AlreadyExists &&
						  ( mOptions.overwrite != OverwritePolicy::Fail || mOnConflict ) ) ||
						( code == VFSErrorCode::IsDirectory &&
						  ( mOptions.overwrite != OverwritePolicy::Fail || mOnConflict ) );
		if ( !fallback )
			return Err( std::move( renamed ).error() );
	}

	// A copy-and-remove move cannot succeed without removal support. Reject it before
	// creating or replacing destination entries, but still allow native renames above.
	if ( mMove && !mSrcProvider->capabilities( mSource ).has( VFSCapability::Remove ) ) {
		return Err( VFSError( VFSErrorCode::Unsupported, mSource,
							  "Moving requires source removal support" ) );
	}

	auto rootInfo =
		await( mArchiveSource ? mArchiveSource->stat( mSource, StatOptions{ false }, mToken,
													  reportIndexing( mState ) )
							  : mSrcProvider->stat( mSource, StatOptions{ false }, mToken ) );
	if ( mArchiveSource )
		mState->updateActivity( {} );
	if ( !rootInfo )
		return Err( std::move( rootInfo ).error() );
#if EE_PLATFORM == EE_PLATFORM_LINUX
	// An MTP folder can only be deleted recursively. A copy-and-delete move must
	// preserve any children added on the device after the host scanned it.
	if ( mMove && rootInfo.value().isDirectory() && dynamic_cast<MTPProvider*>( mSrcProvider ) )
		return Err( VFSError( VFSErrorCode::Unsupported, mSource,
							  "Copy the MTP folder, then delete it explicitly" ) );
#endif
	if ( rootInfo.value().isSymlink() ) {
		// Providers cannot create links, so a copy takes the link's content. A move cannot:
		// removing what was copied would empty the link's target, not move the link.
		if ( mMove ) {
			return Err( VFSError( VFSErrorCode::Unsupported, mSource,
								  "Symbolic links can only be moved within their file system" ) );
		}
		rootInfo = await( mSrcProvider->stat( mSource, StatOptions{ true }, mToken ) );
		if ( !rootInfo )
			return Err( std::move( rootInfo ).error() );
	}

	if ( rootInfo.value().isDirectory() && mSameFileSystem ) {
		if ( auto checked = checkDirectoryDestination( mSource, mDestination ); !checked )
			return Err( std::move( checked ).error() );
	}

	// Archive directories are extracted in archive order: walking the tree would decode the
	// archive again for most members of a compressed or solid archive.
	if ( mArchiveSource && !mMove && mOptions.recursive && rootInfo.value().isDirectory() ) {
		if ( auto extracted = extractArchive( rootInfo.value() ); !extracted )
			return Err( std::move( extracted ).error() );
		return Ok( mResult );
	}

	// Scan first: totals for progress, and the copy phase reuses the listing instead of
	// enumerating (possibly remote) directories twice.
	Node root{ std::move( rootInfo ).value(), {} };
	Uint64 files = 0, bytes = 0;
	if ( auto scanned = scan( root, mSource, mDestination, 0, files, bytes ); !scanned )
		return Err( std::move( scanned ).error() );
	mState->updateProgress(
		[&]( TransferProgress& p ) {
			p.filesTotal = files;
			p.bytesTotal = bytes;
		},
		true );

	auto copied = copyNode( root, mSource, mDestination, 0 );
	if ( !copied )
		return Err( std::move( copied ).error() );
	return Ok( mResult );
}

VFSResult<void> TransferEngine::checkCancelled( const URI& uri ) const {
	if ( mToken.isCancellationRequested() )
		return Err( cancelledError( uri ) );
	return Ok();
}

VFSResult<void> TransferEngine::checkSource( const VFSFileInfo& info, const URI& uri ) {
	if ( info.revision.empty() )
		return Err(
			VFSError( VFSErrorCode::Unsupported, uri, "Moving requires a source revision" ) );
	auto current = await( mSrcProvider->stat( uri, StatOptions{ false }, mToken ) );
	if ( !current && !current.error().is( VFSErrorCode::NotFound ) )
		return Err( std::move( current ).error() );
	if ( !current || current.value().type != info.type ||
		 !info.revision.matches( current.value().revision ) ) {
		return Err(
			VFSError( VFSErrorCode::ChangedExternally, uri,
					  "Source changed during move; source retained and any copied data kept" ) );
	}
	return Ok();
}

VFSResult<void> TransferEngine::checkDirectoryDestination( const URI& sourceURI,
														   const URI& destinationURI ) {
	auto invalid = [&] {
		return Err( VFSError( VFSErrorCode::InvalidOperation, destinationURI,
							  "Cannot copy a directory into itself" ) );
	};
	if ( destinationURI.isSameOrChildOf( sourceURI ) )
		return invalid();
	auto source = await( mSrcProvider->canonicalize( sourceURI, mToken ) );
	if ( !source ) {
		if ( source.error().is( VFSErrorCode::Unsupported ) )
			return Ok();
		return Err( std::move( source ).error() );
	}
	URI ancestor = destinationURI;
	std::vector<std::string> missing;
	while ( true ) {
		auto resolved = await( mDstProvider->canonicalize( ancestor, mToken ) );
		if ( resolved ) {
			ancestor = std::move( resolved ).value();
			break;
		}
		if ( resolved.error().is( VFSErrorCode::Unsupported ) )
			return Ok();
		if ( !resolved.error().is( VFSErrorCode::NotFound ) )
			return Err( std::move( resolved ).error() );
		URI parent = ancestor.getParent();
		if ( parent == ancestor || missing.size() >= MaxDepth )
			return Err( std::move( resolved ).error() );
		missing.push_back( ancestor.getLastPathSegment() );
		ancestor = std::move( parent );
	}
	for ( auto it = missing.rbegin(); it != missing.rend(); ++it )
		ancestor = ancestor.withAppendedSegment( *it );
	ancestor.normalize();
	// Both paths have already been resolved in the same provider namespace. Use one authority
	// for the containment comparison so spelling an SSH alias cannot bypass it.
	ancestor.setAuthority( source.value().getAuthority() );
	if ( ancestor.isSameOrChildOf( source.value() ) )
		return invalid();
	return Ok();
}

VFSResult<void> TransferEngine::scan( Node& node, const URI& uri, const URI& destination, int depth,
									  Uint64& files, Uint64& bytes ) {
	if ( auto c = checkCancelled( uri ); !c )
		return c;
	if ( depth > MaxDepth )
		return Err( VFSError( VFSErrorCode::TooManySymlinks, uri, "Directory tree too deep" ) );
	if ( mMove &&
		 ( node.info.type == FileType::Regular || node.info.type == FileType::Directory ) &&
		 node.info.revision.empty() )
		return Err(
			VFSError( VFSErrorCode::Unsupported, uri, "Moving requires a source revision" ) );
	if ( !node.info.isDirectory() ) {
		++files;
		bytes += node.info.size().value_or( 0 );
		return Ok();
	}
	if ( !mOptions.recursive )
		return Err( VFSError( VFSErrorCode::IsDirectory, uri, "Recursive copy disabled" ) );
	auto listed = await( mVfs.listAll( uri, DirectoryOpenOptions{}, mToken ) );
	if ( !listed )
		return Err( std::move( listed ).error() );
	node.children.reserve( listed.value().size() );
	for ( auto& entry : listed.value() ) {
		if ( !VFSPath::validName( entry.name, destination ) )
			return Err( VFSError( VFSErrorCode::InvalidURI, destination,
								  "Directory entry is not a valid destination basename" ) );
		Node child{ std::move( entry ), {} };
		if ( child.info.isSymlink() && child.info.targetType == FileType::Directory ) {
			// Providers cannot create symlinks, and following directory links risks cycles:
			// symlinked directories inside the tree are skipped.
			node.children.push_back( std::move( child ) );
			continue;
		}
		if ( auto scanned = scan( child, uri.withAppendedSegment( child.info.name ),
								  destination.withAppendedSegment( child.info.name ), depth + 1,
								  files, bytes );
			 !scanned ) {
			return scanned;
		}
		node.mtpNameConflict |= child.mtpNameConflict;
		node.children.push_back( std::move( child ) );
	}
#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( !mMove && !node.mtpNameConflict && node.children.size() > 1 &&
		 mDstProvider->scheme() == "mtp" ) {
		// Direct uploads inside a new staged tree assume that sibling names are distinct.
		// Keep per-entry conflict decisions when the device may alias two source names.
		std::vector<std::string_view> names;
		names.reserve( node.children.size() );
		for ( const auto& child : node.children )
			names.push_back( child.info.name );
		std::ranges::sort( names, []( auto a, auto b ) { return String::icompare( a, b ) < 0; } );
		node.mtpNameConflict = std::ranges::adjacent_find( names, []( auto a, auto b ) {
								   return String::icompare( a, b ) == 0;
							   } ) != names.end();
	}
#endif
	return Ok();
}

VFSResult<bool> TransferEngine::copyNode( const Node& node, const URI& source, URI destination,
										  int depth ) {
	if ( !node.info.isDirectory() || ( depth > 0 && node.info.isSymlink() ) )
		return copyEntry( node.info, source, std::move( destination ), depth );
	if ( auto c = checkCancelled( source ); !c )
		return Err( std::move( c ).error() );
	return copyDirectory( node, source, destination, depth );
}

VFSResult<bool> TransferEngine::copyEntry( const VFSFileInfo& info, const URI& source,
										   URI destination, int depth,
										   const ArchiveExtraction* extraction,
										   detail::MTPUploadTarget* stagedUpload ) {
	if ( auto c = checkCancelled( source ); !c )
		return Err( std::move( c ).error() );

	if ( depth > 0 && info.isSymlink() && ( mMove || info.targetType == FileType::Directory ) ) {
		// Copying link contents during a move can remove the target before another link
		// is read, and cannot reproduce the link at the destination. Preserve the link itself.
		++mResult.filesSkipped;
		if ( info.targetType != FileType::Directory )
			advanceFiles( info );
		return Ok( false );
	}

	if ( !info.isRegularFile() ) {
		// Sockets, FIFOs, devices and dangling links are not copied.
		++mResult.filesSkipped;
		advanceFiles( info );
		return Ok( false );
	}
	if ( stagedUpload ) {
		auto copied = copyFile( info, source, destination, false, extraction, stagedUpload );
		if ( !copied )
			return Err( std::move( copied ).error() );
		++mResult.filesTransferred;
		advanceFiles( info, false );
		return Ok( true );
	}

	bool overwrite = ( !mOnConflict && mOptions.overwrite == OverwritePolicy::Overwrite ) ||
					 ( depth == 0 && mRootConflictResolved );
#if EE_PLATFORM == EE_PLATFORM_LINUX
	auto* mtpDestination = dynamic_cast<MTPProvider*>( mDstProvider );
#endif
	for ( ;; ) {
		detail::MTPUploadTarget* uploadTarget = nullptr;
#if EE_PLATFORM == EE_PLATFORM_LINUX
		detail::MTPUploadTarget prepared;
		if ( mtpDestination )
			uploadTarget = &prepared;
#endif
		auto inspected = inspectDestination( destination, {}, uploadTarget );
		if ( !inspected )
			return Err( std::move( inspected ).error() );
		if ( const auto& existing = inspected.value() ) {
			if ( mOnConflict && !( depth == 0 && mRootConflictResolved ) ) {
				auto resolved = resolveConflict( info, existing.value(), source, destination );
				if ( !resolved )
					return Err( std::move( resolved ).error() );
				const auto& decision = resolved.value();
				if ( decision.action == ConflictAction::Rename ) {
					auto renamed = renamedDestination( destination, decision.name, false );
					if ( !renamed )
						return Err( std::move( renamed ).error() );
					destination = std::move( renamed ).value();
					overwrite = false;
					continue;
				}
				if ( decision.action == ConflictAction::Skip ) {
					++mResult.filesSkipped;
					advanceFiles( info );
					return Ok( false );
				}
				overwrite = true;
			} else if ( !mOnConflict ) {
				if ( existing.value().isDirectory() )
					return Err( VFSError( VFSErrorCode::IsDirectory, destination ) );
				if ( mOptions.overwrite == OverwritePolicy::Fail ||
					 mOptions.overwrite == OverwritePolicy::MergeDirectories )
					return Err( VFSError( VFSErrorCode::AlreadyExists, destination ) );
				if ( mOptions.overwrite == OverwritePolicy::Skip ) {
					++mResult.filesSkipped;
					advanceFiles( info );
					return Ok( false );
				}
			}
			if ( mSameFileSystem ) {
				const auto actual =
					uploadTarget && existing->name != destination.getLastPathSegment()
						? destination.getParent().withAppendedSegment( existing->name )
						: destination;
				auto same = isSameFile( source, actual );
				if ( !same )
					return Err( std::move( same ).error() );
				if ( same.value() )
					return Err( VFSError( VFSErrorCode::InvalidOperation, destination,
										  "Source and destination are the same file" ) );
			}
			if ( existing.value().isDirectory() )
				return Err( VFSError( VFSErrorCode::IsDirectory, destination ) );
		}

		if ( mMove ) {
			if ( auto checked = checkSource( info, source ); !checked )
				return Err( std::move( checked ).error() );
			// A conflict decision can still use a native move, including an auto-renamed target.
			if ( mSameFileSystem && mOnConflict ) {
				auto renamed = await( mSrcProvider->rename( source, destination,
															RenameOptions{ overwrite }, mToken ) );
				if ( renamed ) {
					mResult.renamed = depth == 0;
					++mResult.filesTransferred;
					++mResult.sourcesRemoved;
					advanceFiles( info );
					return Ok( true );
				}
				if ( renamed.error().is( VFSErrorCode::AlreadyExists ) )
					continue;
				if ( !renamed.error().is( VFSErrorCode::Unsupported ) )
					return Err( std::move( renamed ).error() );
			}
		}
		auto copied = copyFile( info, source, destination, overwrite, extraction, uploadTarget );
		// The forward decoder has passed this payload: a retry opens it by path.
		extraction = nullptr;
		if ( !copied ) {
			// Resolve destinations which appeared while writing, without replaying completed files.
			if ( copied.error().is( VFSErrorCode::AlreadyExists ) ) {
				if ( mOnConflict )
					continue;
				if ( mOptions.overwrite == OverwritePolicy::Skip ) {
					++mResult.filesSkipped;
					advanceFiles( info );
					return Ok( false );
				}
			}
			return Err( std::move( copied ).error() );
		}
		break;
	}
	++mResult.filesTransferred;
	advanceFiles( info, false );

	if ( mMove ) {
		// The destination is recoverable even if reading or publishing it raced an editor.
		// A path re-stat cannot make the final unlink atomic; never delete a known newer source.
		if ( auto checked = checkSource( info, source ); !checked )
			return Err( std::move( checked ).error() );
		auto removed = await( mSrcProvider->remove( source, {}, mToken ) );
		if ( !removed )
			return Err( std::move( removed ).error() );
		++mResult.sourcesRemoved;
	}
	return Ok( true );
}

VFSResult<bool> TransferEngine::copyDirectory( const Node& node, const URI& source, URI destination,
											   int depth ) {
#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( !mMove && !node.mtpNameConflict ) {
		if ( auto* mtp = dynamic_cast<MTPProvider*>( mDstProvider ) ) {
			auto result = await( mtp->stageDirectory( destination, mToken ) );
			if ( !result )
				return Err( std::move( result ).error() );
			if ( const auto& staged = result.value() ) {
				auto copied =
					copyStagedDirectory( *mtp, node, source, destination, depth, *staged );
				if ( copied ) {
					auto published =
						await( mtp->publishStagedDirectory( destination, *staged, mToken ) );
					if ( published ) {
						++mResult.directoriesCreated;
						return copied;
					}
					copied = Err( std::move( published ).error() );
				}
				auto error = std::move( copied ).error();
				error.message +=
					". Check " + staged->name + " in the destination folder for the staged copy.";
				return Err( std::move( error ) );
			}
		}
	}
#endif
	auto prepared = prepareDirectory( node.info, source, std::move( destination ), depth );
	if ( !prepared )
		return Err( std::move( prepared ).error() );
	if ( !prepared.value() )
		return Ok( false );
	destination = std::move( *prepared.value() );

	bool complete = true;
	for ( const auto& child : node.children ) {
		auto copied = copyNode( child, source.withAppendedSegment( child.info.name ),
								destination.withAppendedSegment( child.info.name ), depth + 1 );
		if ( !copied )
			return copied;
		complete = complete && copied.value();
	}

	// A move only removes a source directory whose whole content was moved: skipped or
	// uncopyable entries keep it (and their data) in place.
	if ( mMove && complete ) {
		// Removing our children changes a directory's revision. Empty source directories have
		// no such expected changes and can still be checked against their scanned revision.
		if ( node.children.empty() ) {
			if ( auto checked = checkSource( node.info, source ); !checked )
				return Err( std::move( checked ).error() );
		}
		auto removed = await( mSrcProvider->remove( source, {}, mToken ) );
		if ( !removed )
			return Err( std::move( removed ).error() );
		++mResult.sourcesRemoved;
	}
	return Ok( complete );
}

#if EE_PLATFORM == EE_PLATFORM_LINUX
VFSResult<bool> TransferEngine::copyStagedDirectory( MTPProvider& mtp, const Node& node,
													 const URI& source, const URI& destination,
													 int depth,
													 const detail::MTPStagedDirectory& staged ) {
	std::vector<detail::MTPStagedChild> children;
	children.reserve( node.children.size() );
	bool complete = true;
	for ( const auto& child : node.children ) {
		const auto& name = child.info.name;
		const auto from = source.withAppendedSegment( name );
		const auto to = destination.withAppendedSegment( name );
		if ( child.info.isDirectory() && !child.info.isSymlink() ) {
			auto subdir = await( mtp.stageChildDirectory( to, staged, mToken ) );
			if ( !subdir )
				return Err( std::move( subdir ).error() );
			auto copied = copyStagedDirectory( mtp, child, from, to, depth + 1, subdir.value() );
			if ( !copied )
				return copied;
			++mResult.directoriesCreated;
			children.push_back( { name, 0, subdir.value().id, true } );
			complete = complete && copied.value();
			continue;
		}

		detail::MTPUploadTarget upload{ .stagedParent = &staged };
		auto copied = copyEntry( child.info, from, to, depth + 1, nullptr, &upload );
		if ( !copied )
			return copied;
		if ( copied.value() )
			children.push_back( { name, upload.stagedSize, upload.stagedId, false } );
		complete = complete && copied.value();
	}
	if ( auto verified =
			 await( mtp.verifyStagedDirectory( destination, staged, children, mToken ) );
		 !verified )
		return Err( std::move( verified ).error() );
	return Ok( complete );
}
#endif

VFSResult<std::optional<URI>> TransferEngine::prepareDirectory( const VFSFileInfo& info,
																const URI& source, URI destination,
																int depth ) {
	if ( mMove ) {
		if ( auto checked = checkSource( info, source ); !checked )
			return Err( std::move( checked ).error() );
	}
	for ( ;; ) {
		auto inspected = inspectDestination( destination, {} );
		if ( !inspected )
			return Err( std::move( inspected ).error() );
		if ( const auto& existing = inspected.value() ) {
			if ( mOnConflict && !( depth == 0 && mRootConflictResolved ) &&
				 ( mOptions.overwrite != OverwritePolicy::MergeDirectories ||
				   !existing.value().isDirectory() ) ) {
				auto resolved = resolveConflict( info, existing.value(), source, destination );
				if ( !resolved )
					return Err( std::move( resolved ).error() );
				const auto& decision = resolved.value();
				if ( decision.action == ConflictAction::Rename ) {
					auto renamed = renamedDestination( destination, decision.name, true );
					if ( !renamed )
						return Err( std::move( renamed ).error() );
					destination = std::move( renamed ).value();
					continue;
				}
				if ( decision.action == ConflictAction::Skip ) {
					++mResult.filesSkipped;
					return Ok( std::nullopt );
				}
			} else if ( !mOnConflict ) {
				if ( !existing.value().isDirectory() )
					return Err( VFSError( VFSErrorCode::NotDirectory, destination ) );
				if ( mOptions.overwrite == OverwritePolicy::Fail )
					return Err( VFSError( VFSErrorCode::AlreadyExists, destination ) );
			}
			if ( !existing.value().isDirectory() )
				return Err( VFSError( VFSErrorCode::NotDirectory, destination ) );
			if ( mDstProvider->scheme() == "mtp" &&
				 existing->name != destination.getLastPathSegment() )
				destination = destination.getParent().withAppendedSegment( existing->name );
		} else {
			MkDirOptions mkdir;
			if ( mOptions.preservePermissions &&
				 mDstProvider->capabilities( destination ).has( VFSCapability::Permissions ) ) {
				mkdir.permissions = info.permissions();
			}
			auto made = await( mDstProvider->mkdir( destination, mkdir, mToken ) );
			if ( !made ) {
				if ( mOnConflict && made.error().is( VFSErrorCode::AlreadyExists ) )
					continue;
				return Err( std::move( made ).error() );
			}
			++mResult.directoriesCreated;
		}
		break;
	}
	return Ok( std::move( destination ) );
}

VFSResult<void> TransferEngine::extractArchive( const VFSFileInfo& rootInfo ) {
	auto planned =
		await( mArchiveSource->planExtraction( mSource, mToken, reportIndexing( mState ) ) );
	mState->updateActivity( {} );
	if ( !planned )
		return Err( std::move( planned ).error() );
	const ArchiveExtraction& plan = planned.value();
	auto base = ArchiveProvider::memberPath( mSource );
	auto archive = ArchiveProvider::archiveURI( mSource );
	if ( !base || !archive )
		return Err( VFSError( VFSErrorCode::InvalidURI, mSource ) );
	std::string& member = base.value();
	while ( !member.empty() && member.back() == '/' )
		member.pop_back();
	member.push_back( '/' );
	auto sourceOf = [&]( std::string_view path ) {
		return ArchiveProvider::makeURI( archive.value(), member + std::string( path ) );
	};

	// Like scan(): every name must be valid at the destination, and the tree is bounded, before
	// anything is written.
	Uint64 files = 0, bytes = 0;
	auto validate = [this]( const ArchiveExtraction::Member& entry ) -> VFSResult<void> {
		const size_t slash = entry.path.rfind( '/' );
		const auto name = std::string_view( entry.path ).substr( slash + 1 );
		if ( !VFSPath::validName( name, mDestination ) )
			return Err( VFSError( VFSErrorCode::InvalidURI, mDestination,
								  "Directory entry is not a valid destination basename" ) );
		if ( std::count( entry.path.begin(), entry.path.end(), '/' ) >= MaxDepth )
			return Err(
				VFSError( VFSErrorCode::TooManySymlinks, mSource, "Directory tree too deep" ) );
		return Ok();
	};

	// A destination directory is resolved once, when the first member below it is reached:
	// archive order interleaves directories, a rename redirects every later descendant, and a
	// skip suppresses the whole subtree as in copyDirectory().
	struct Directory {
		const VFSFileInfo* info;
		std::optional<URI> destination;
		bool resolved{ false };
	};
	UnorderedMap<std::string_view, Directory> directories;
	directories.reserve( plan.directories.size() + 1 );
	directories.emplace( std::string_view(), Directory{ &rootInfo, {} } );
	for ( const auto& entry : plan.directories ) {
		if ( auto valid = validate( entry ); !valid )
			return valid;
		directories.emplace( entry.path, Directory{ &entry.info, {} } );
	}
	for ( const auto& entry : plan.files ) {
		if ( auto valid = validate( entry ); !valid )
			return valid;
		// As scan(): links to directories are skipped without being counted.
		if ( entry.info.isSymlink() && entry.info.targetType == FileType::Directory )
			continue;
		++files;
		bytes += entry.info.size().value_or( 0 );
	}
	mState->updateProgress(
		[&]( TransferProgress& p ) {
			p.filesTotal = files;
			p.bytesTotal = bytes;
		},
		true );

	auto parentOf = []( std::string_view path ) {
		const size_t slash = path.rfind( '/' );
		return slash == std::string_view::npos ? std::string_view() : path.substr( 0, slash );
	};
	// @return Where the content of the directory at path goes, nullopt when it is skipped.
	auto resolve = [&]( std::string_view path ) -> VFSResult<const std::optional<URI>*> {
		std::vector<std::pair<std::string_view, Directory*>> pending;
		Directory* target = nullptr;
		for ( std::string_view current = path;; current = parentOf( current ) ) {
			auto found = directories.find( current );
			if ( found == directories.end() )
				return Err( VFSError( VFSErrorCode::ProtocolError, sourceOf( current ),
									  "Archive member has no parent directory" ) );
			if ( !target )
				target = &found->second;
			if ( found->second.resolved )
				break;
			pending.emplace_back( current, &found->second );
			if ( current.empty() )
				break;
		}
		// Outermost first: each directory's parent destination is known.
		for ( auto it = pending.rbegin(); it != pending.rend(); ++it ) {
			auto& [current, directory] = *it;
			directory->resolved = true;
			if ( current.empty() ) {
				auto prepared = prepareDirectory( *directory->info, mSource, mDestination, 0 );
				if ( !prepared )
					return Err( std::move( prepared ).error() );
				directory->destination = std::move( prepared ).value();
				continue;
			}
			const auto& parent = directories.find( parentOf( current ) )->second.destination;
			if ( !parent )
				continue;
			const auto depth = std::count( current.begin(), current.end(), '/' ) + 1;
			auto prepared = prepareDirectory( *directory->info, sourceOf( current ),
											  parent->withAppendedSegment( std::string(
												  current.substr( current.rfind( '/' ) + 1 ) ) ),
											  static_cast<int>( depth ) );
			if ( !prepared )
				return Err( std::move( prepared ).error() );
			directory->destination = std::move( prepared ).value();
		}
		return Ok( &target->destination );
	};

	if ( auto root = resolve( {} ); !root )
		return Err( std::move( root ).error() );
	for ( const auto& entry : plan.files ) {
		auto parent = resolve( parentOf( entry.path ) );
		if ( !parent )
			return Err( std::move( parent ).error() );
		if ( !*parent.value() )
			continue;
		const auto name = std::string_view( entry.path ).substr( entry.path.rfind( '/' ) + 1 );
		auto copied = copyEntry(
			entry.info, sourceOf( entry.path ),
			parent.value()->value().withAppendedSegment( std::string( name ) ),
			static_cast<int>( std::count( entry.path.begin(), entry.path.end(), '/' ) + 1 ),
			entry.streamed ? &plan : nullptr );
		if ( !copied )
			return Err( std::move( copied ).error() );
	}
	// Directories that no file reached, such as empty ones, parents first.
	for ( const auto& entry : plan.directories ) {
		if ( auto cancelled = checkCancelled( mSource ); !cancelled )
			return cancelled;
		if ( auto resolved = resolve( entry.path ); !resolved )
			return Err( std::move( resolved ).error() );
	}
	return Ok();
}

void TransferEngine::advanceFiles( const VFSFileInfo& info, bool addBytes ) {
	mState->updateProgress(
		[&]( TransferProgress& p ) {
			++p.filesDone;
			if ( addBytes )
				p.bytesDone += info.size().value_or( 0 );
		},
		true );
}

VFSResult<bool> TransferEngine::isSameFile( const URI& source, const URI& destination ) {
	auto canonicalSource = await( mSrcProvider->canonicalize( source, mToken ) );
	if ( !canonicalSource )
		return Err( std::move( canonicalSource ).error() );
	auto canonicalDestination = await( mDstProvider->canonicalize( destination, mToken ) );
	if ( !canonicalDestination )
		return Err( std::move( canonicalDestination ).error() );
	return Ok( canonicalSource.value().getPath() == canonicalDestination.value().getPath() );
}

VFSResult<ConflictResolution> TransferEngine::resolveConflict( const VFSFileInfo& sourceInfo,
															   const VFSFileInfo& destinationInfo,
															   const URI& source,
															   const URI& destination ) {
	if ( auto cancelled = checkCancelled( source ); !cancelled )
		return Err( std::move( cancelled ).error() );
	TransferConflict conflict{ source, destination, sourceInfo, destinationInfo };
	auto task = mOnConflict( std::move( conflict ), mToken );
	while ( task.waitFor( Milliseconds( 20 ).toChrono() ) == TaskState::Pending ) {
		if ( auto cancelled = checkCancelled( source ); !cancelled )
			return Err( std::move( cancelled ).error() );
	}
	if ( auto cancelled = checkCancelled( source ); !cancelled )
		return Err( std::move( cancelled ).error() );
	auto resolved = await( std::move( task ) );
	if ( !resolved )
		return resolved;
	auto& decision = resolved.value();
	if ( decision.action == ConflictAction::Cancel )
		return Err( cancelledError( source ) );
	if ( decision.action == ConflictAction::OverwriteOlder ) {
		const auto src = sourceInfo.modifiedTime();
		const auto dst = destinationInfo.modifiedTime();
		decision.action =
			src && dst && *src > *dst && !sourceInfo.isDirectory() && !destinationInfo.isDirectory()
				? ConflictAction::Overwrite
				: ConflictAction::Skip;
	}
	return resolved;
}

VFSResult<URI> TransferEngine::renamedDestination( const URI& destination, const std::string& name,
												   bool directory ) {
	auto validate = [this, directory]( URI renamed ) -> VFSResult<URI> {
		if ( renamed == mSource )
			return Err( VFSError( VFSErrorCode::InvalidOperation, renamed,
								  "Source and destination must remain distinct" ) );
		if ( directory && mSameFileSystem ) {
			if ( auto checked = checkDirectoryDestination( mSource, renamed ); !checked )
				return Err( std::move( checked ).error() );
		}
		return Ok( std::move( renamed ) );
	};
	if ( !name.empty() ) {
		if ( !VFSPath::validName( name, destination.getParent() ) ||
			 name == destination.getLastPathSegment() )
			return Err( VFSError( VFSErrorCode::InvalidURI, destination, "Invalid new name" ) );
		return validate( destination.getParent().withAppendedSegment( name ) );
	}
	const auto original = destination.getLastPathSegment();
	auto parts = directory ? std::make_pair( original, std::string() )
						   : System::FileSystem::fileNameSplitExtension( original );
	for ( Uint64 number = 1;; ++number ) {
		if ( auto cancelled = checkCancelled( destination ); !cancelled )
			return Err( std::move( cancelled ).error() );
		URI candidate = destination.getParent().withAppendedSegment(
			parts.first + " (" + String::toString( number ) + ")" + parts.second );
		auto existing = inspectDestination( candidate, StatOptions{ false } );
		if ( !existing )
			return Err( std::move( existing ).error() );
		if ( !existing.value() )
			return validate( std::move( candidate ) );
	}
}

VFSResult<std::optional<VFSFileInfo>>
TransferEngine::inspectDestination( const URI& destination, const StatOptions& options,
									detail::MTPUploadTarget* uploadTarget ) {
#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( auto* mtp = dynamic_cast<MTPProvider*>( mDstProvider ) ) {
		auto target = await( mtp->prepareUpload( destination, mToken ) );
		if ( !target ) {
			if ( target.error().is( VFSErrorCode::NotFound ) )
				return Ok( std::optional<VFSFileInfo>{} );
			return Err( std::move( target ).error() );
		}
		auto existing = std::move( target.value().existing );
		if ( uploadTarget )
			*uploadTarget = std::move( target ).value();
		return Ok( std::move( existing ) );
	}
#else
	(void)uploadTarget;
#endif
	auto existing = await( mDstProvider->stat( destination, options, mToken ) );
	if ( existing )
		return Ok( std::optional<VFSFileInfo>( std::move( existing ).value() ) );
	if ( existing.error().is( VFSErrorCode::NotFound ) )
		return Ok( std::optional<VFSFileInfo>{} );
	return Err( std::move( existing ).error() );
}

VFSResult<void> TransferEngine::copyFile( const VFSFileInfo& info, const URI& source,
										  const URI& destination, bool overwrite,
										  const ArchiveExtraction* extraction,
										  detail::MTPUploadTarget* uploadTarget ) {
	bool openingArchiveEntry = mArchiveSource != nullptr;
	mState->updateProgress(
		[&]( TransferProgress& p ) {
			p.currentSource = source;
			p.currentDestination = destination;
		},
		true,
		openingArchiveEntry ? std::optional<TransferActivity>( { 0, TransferPhase::OpeningSource } )
							: std::nullopt );

	// MTP does not expose symlinks, and prepareUpload already looked up the destination.
	std::optional<URI> resolvedTarget;
	if ( !uploadTarget ) {
		auto target = FileWriter::resolveTarget( *mDstProvider, destination, mToken );
		if ( !target )
			return Err( std::move( target ).error() );
		resolvedTarget = std::move( target ).value();
	}

#if EE_PLATFORM == EE_PLATFORM_LINUX
	auto* mtpDestination = uploadTarget ? static_cast<MTPProvider*>( mDstProvider ) : nullptr;
	auto* mtpSource = mtpDestination ? dynamic_cast<MTPProvider*>( mSrcProvider ) : nullptr;
#endif
	auto srcOpened = await(
#if EE_PLATFORM == EE_PLATFORM_LINUX
		mtpSource ? mtpSource->openRead( source, mToken, true ) :
#endif
		extraction ? mArchiveSource->openExtracted( source, *extraction, mToken )
				   : mSrcProvider->open( source, OpenFlags::Read, mToken ) );
	if ( !srcOpened )
		return Err( std::move( srcOpened ).error() );
	FileHandle src( std::move( srcOpened ).value() );

#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( mtpDestination ) {
		auto openedInfo = await( src.stat() );
		if ( !openedInfo ) {
			await( src.close() );
			return Err( std::move( openedInfo ).error() );
		}
		auto size = openedInfo.value().size();
		if ( ( info.size() && size && info.size() != size ) ||
			 ( !info.revision.empty() && !openedInfo.value().revision.empty() &&
			   !info.revision.matches( openedInfo.value().revision ) ) ) {
			await( src.close() );
			return Err( VFSError( VFSErrorCode::ChangedExternally, source,
								  "Source changed before the MTP upload" ) );
		}
		if ( !size )
			size = info.size();
		if ( !size ) {
			await( src.close() );
			return Err( VFSError( VFSErrorCode::Unsupported, source,
								  "MTP upload requires a known file size" ) );
		}
		if ( openingArchiveEntry )
			mState->updateActivity( {} );

		Uint64 uploaded = 0;
		auto copied =
			await( mtpDestination->upload( destination, src, *size, openedInfo.value().revision,
										   overwrite, *uploadTarget, mToken, [&]( Uint64 bytes ) {
											   if ( bytes <= uploaded )
												   return;
											   mState->updateProgress( [&]( TransferProgress& p ) {
												   p.bytesDone += bytes - uploaded;
											   } );
											   uploaded = bytes;
										   } ) );
		await( src.close() );
		if ( copied )
			mResult.bytesTransferred += uploaded;
		else if ( uploaded )
			mState->updateProgress( [&]( TransferProgress& p ) { p.bytesDone -= uploaded; }, true );
		return copied;
	}
#endif

	FileWriter::ReplaceOptions replace;
	if ( mOptions.preservePermissions && info.permissions() )
		replace.exactPermissions = info.permissions();
	replace.overwrite = overwrite;
	std::vector<Uint8> buffer( mOptions.chunkSize );
	Uint64 offset = 0;
	auto copied = FileWriter::replace(
		*mDstProvider, *resolvedTarget, replace, mToken,
		[&]( FileHandle& dst ) -> VFSResult<void> {
			while ( true ) {
				if ( auto c = checkCancelled( source ); !c )
					return c;
				auto read = await( src.read( offset, buffer, mToken ) );
				if ( !read )
					return Err( std::move( read ).error() );
				size_t got = read.value();
				if ( got == 0 )
					return Ok();
				if ( auto written = FileWriter::writeFully(
						 dst, std::span<const Uint8>( buffer.data(), got ), mToken, offset );
					 !written ) {
					return written;
				}
				offset += got;
				mState->updateProgress(
					[got]( TransferProgress& p ) { p.bytesDone += got; }, openingArchiveEntry,
					openingArchiveEntry ? std::optional<TransferActivity>( TransferActivity{} )
										: std::nullopt );
				openingArchiveEntry = false;
			}
		},
		[]() -> VFSResult<void> { return Ok(); } );
	await( src.close() );
	if ( openingArchiveEntry )
		mState->updateActivity( {} );
	if ( copied ) {
		mResult.bytesTransferred += offset;
	} else if ( offset > 0 ) {
		// The temporary was discarded. Do not count it again if a publication conflict
		// resolves to retry or skip this entry.
		mState->updateProgress( [offset]( TransferProgress& p ) { p.bytesDone -= offset; }, true );
	}
	return copied;
}

}} // namespace EE::VFS
