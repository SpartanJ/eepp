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
#include <type_traits>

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

/** Directory links inside a tree are skipped, and are not part of the totals. */
bool isDirectoryLink( const VFSFileInfo& info ) {
	return info.isSymlink() && info.targetType == FileType::Directory;
}

} // namespace

Transfer TransferEngine::start( VirtualFileSystem& vfs, std::shared_ptr<ThreadPool> pool,
								std::vector<TransferEntry> entries, const CopyOptions& options,
								bool move, TransferConflictResolver onConflict ) {
	auto state = std::make_shared<detail::TransferState>();
	Transfer transfer( state );
	if ( !pool ) {
		state->complete( Err( VFSError( VFSErrorCode::InvalidOperation,
										entries.empty() ? URI() : std::move( entries[0].source ),
										"VFS is shutting down" ) ) );
		return transfer;
	}
	auto engine = std::make_shared<TransferEngine>( vfs, state, std::move( entries ), options, move,
													std::move( onConflict ) );
	pool->run( [engine = std::move( engine ), state]() { state->complete( engine->run() ); } );
	return transfer;
}

TransferEngine::TransferEngine( VirtualFileSystem& vfs,
								std::shared_ptr<detail::TransferState> state,
								std::vector<TransferEntry> entries, CopyOptions options, bool move,
								TransferConflictResolver onConflict ) :
	mVfs( vfs ),
	mState( std::move( state ) ),
	mEntries( std::move( entries ) ),
	mOptions( options ),
	mOnConflict( std::move( onConflict ) ),
	mToken( mState->token() ),
	mMove( move ) {
	if ( mOptions.chunkSize == 0 )
		mOptions.chunkSize = FileWriter::IOChunkSize;
}

VFSResult<TransferResult> TransferEngine::run() {
	const bool scanAhead = !entriesOverlap();
	static_assert( std::is_nothrow_move_constructible_v<Root>,
				   "Growing pending must move the scanned listings, not copy them" );
	std::vector<Root> pending;
	for ( size_t i = 0; i < mEntries.size(); ++i ) {
		mRoot = {};
		mRoot.source = std::move( mEntries[i].source );
		mRoot.destination = std::move( mEntries[i].destination );
		auto prepared = prepareRoot();
		if ( !prepared )
			return Err( std::move( prepared ).error() );
		if ( i + 1 == mEntries.size() )
			publishTotals();
		if ( !prepared.value() )
			continue;
		if ( scanAhead ) {
			pending.push_back( std::move( mRoot ) );
		} else if ( auto copied = copyRoot(); !copied ) {
			return Err( std::move( copied ).error() );
		}
	}
	for ( auto& root : pending ) {
		// Moving the root out also releases each listing as soon as it was copied.
		mRoot = std::move( root );
		if ( auto copied = copyRoot(); !copied )
			return Err( std::move( copied ).error() );
	}
	mResult.renamed = !mEntries.empty() && mRootsRenamed == mEntries.size();
	return Ok( mResult );
}

bool TransferEngine::entriesOverlap() {
	if ( mEntries.size() < 2 )
		return false;
	// Between different providers a copy cannot change what a later entry reads, so the paths only
	// need resolving, which is a round trip each on remote providers, when one is on both sides.
	UnorderedSet<std::string> sourceSchemes;
	for ( const auto& entry : mEntries )
		sourceSchemes.insert( entry.source.getScheme() );
	const bool sharedProvider =
		std::any_of( mEntries.begin(), mEntries.end(), [&]( const TransferEntry& entry ) {
			return sourceSchemes.contains( entry.destination.getScheme() );
		} );

	UnorderedMap<URI, URI> parents;
	// A path that cannot be resolved is compared as it is spelled: preparing it reports why.
	auto resolve = [&]( URI uri, bool followLink ) {
		// A folder can be spelled with or without its trailing separator.
		const std::string path = uri.getPath();
		const size_t last = path.find_last_not_of( '/' );
		if ( last != std::string::npos && last + 1 != path.size() )
			uri.setRawPath( path.substr( 0, last + 1 ) );
		auto provider = mVfs.providerFor( uri );
		URI parent = uri.getParent();
		if ( !provider || parent == uri )
			return uri;
		if ( followLink ) {
			if ( auto resolved = await( provider->canonicalize( uri, mToken ) ) )
				return std::move( resolved ).value();
		}
		auto found = parents.find( parent );
		if ( found == parents.end() ) {
			auto resolved = canonicalPath( *provider, parent );
			found =
				parents.emplace( parent, resolved ? std::move( resolved ).value() : parent ).first;
		}
		return found->second.withAppendedSegment( uri.getLastPathSegment() );
	};

	// Several authorities can name one server, such as SSH aliases: spell all of them as the first
	// one found, so that their paths compare.
	std::vector<std::pair<URI, URI>> authorities;
	bool unknownIdentity = false;
	auto unifyAuthority = [&]( URI uri ) {
		auto found =
			std::find_if( authorities.begin(), authorities.end(), [&]( const auto& known ) {
				return uri.hasSameAuthority( known.first );
			} );
		if ( found == authorities.end() ) {
			URI representative( uri );
			for ( const auto& [known, knownRepresentative] : authorities ) {
				auto provider = mVfs.providerFor( uri );
				if ( !provider || known.getScheme() != uri.getScheme() )
					continue;
				auto same = await( provider->sameFileSystem( known, uri, mToken ) );
				if ( !same ) {
					unknownIdentity = true;
				} else if ( same.value() ) {
					representative = knownRepresentative;
					break;
				}
			}
			authorities.emplace_back( uri, std::move( representative ) );
			found = authorities.end() - 1;
		}
		URI unified( found->second );
		unified.setRawPath( uri.getPath() );
		return unified;
	};

	// A move changes both of its sides, and renames ahead of the pending copies: none of its
	// paths may be related. A copy only reads its sources and writes its destinations.
	std::vector<TransferEntry> entries;
	entries.reserve( mEntries.size() );
	UnorderedSet<URI> sources, destinations;
	for ( const auto& entry : mEntries ) {
		if ( mToken.isCancellationRequested() )
			return false;
		TransferEntry resolved( entry );
		// A copy reads through a link given as its source; a move takes the link itself.
		if ( mMove || sharedProvider )
			resolved.source = unifyAuthority( resolve( std::move( resolved.source ), !mMove ) );
		if ( sharedProvider ) {
			resolved.destination =
				unifyAuthority( resolve( std::move( resolved.destination ), true ) );
		}
		// Servers that cannot be told apart may be the same one.
		if ( unknownIdentity )
			return true;
		const bool newSource = sources.insert( resolved.source ).second;
		const bool newDestination =
			( mMove ? sources : destinations ).insert( resolved.destination ).second;
		if ( mMove && ( !newSource || !newDestination ) )
			return true;
		entries.push_back( std::move( resolved ) );
	}
	const auto& written = mMove ? sources : destinations;

	// Entries usually share their parent folders: check each ancestor once.
	auto isBelow = []( const URI& uri, const UnorderedSet<URI>& roots,
					   UnorderedSet<URI>& checked ) {
		URI ancestor = uri.getParent();
		while ( checked.insert( ancestor ).second ) {
			if ( roots.contains( ancestor ) )
				return true;
			ancestor = ancestor.getParent();
		}
		return false;
	};
	UnorderedSet<URI> aboveSources, aboveDestinations;
	return std::any_of( entries.begin(), entries.end(), [&]( const TransferEntry& entry ) {
		return ( !mMove && destinations.contains( entry.source ) ) ||
			   isBelow( entry.source, written, aboveSources ) ||
			   isBelow( entry.destination, sources, aboveDestinations );
	} );
}

void TransferEngine::publishTotals() {
	mState->updateProgress(
		[this]( TransferProgress& p ) {
			p.filesTotal = mFilesTotal;
			p.bytesTotal = mBytesTotal;
		},
		true );
}

VFSResult<bool> TransferEngine::prepareRoot() {
	if ( auto c = checkCancelled( mRoot.source ); !c )
		return Err( std::move( c ).error() );
	auto& srcProvider = mRoot.srcProvider;
	auto& dstProvider = mRoot.dstProvider;
	srcProvider = mVfs.providerFor( mRoot.source );
	dstProvider = mVfs.providerFor( mRoot.destination );
	if ( !srcProvider )
		return Err( VFSError( VFSErrorCode::Unsupported, mRoot.source, "Unknown scheme" ) );
	if ( !dstProvider )
		return Err( VFSError( VFSErrorCode::Unsupported, mRoot.destination, "Unknown scheme" ) );
	if ( mRoot.source == mRoot.destination )
		return Err( VFSError( VFSErrorCode::InvalidOperation, mRoot.source,
							  "Source and destination are the same" ) );
	if ( !mMove ) {
		if ( auto* zip = dynamic_cast<ZipProvider*>( srcProvider.get() ) ) {
			if ( auto archive = mVfs.provider( "archive" );
				 archive && detail::isExactProvider<ArchiveProvider>( *archive ) ) {
				auto split = await( zip->splitArchiveURI( mRoot.source, mToken ) );
				if ( !split )
					return Err( std::move( split ).error() );
				if ( !split.value().empty() ) {
					mRoot.source = std::move( split ).value();
					srcProvider = std::move( archive );
				}
			}
		}
	}
	if ( detail::isExactProvider<ArchiveProvider>( *mRoot.srcProvider ) )
		mRoot.archive = static_cast<ArchiveProvider*>( mRoot.srcProvider.get() );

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
	auto sourceDevice = holdMTP( *mRoot.srcProvider, mRoot.source );
	if ( !sourceDevice )
		return Err( std::move( sourceDevice ).error() );
	mRoot.sourceDevice = std::move( sourceDevice ).value();
	auto destinationDevice = holdMTP( *mRoot.dstProvider, mRoot.destination );
	if ( !destinationDevice )
		return Err( std::move( destinationDevice ).error() );
	mRoot.destinationDevice = std::move( destinationDevice ).value();
#endif

	if ( mRoot.srcProvider == mRoot.dstProvider ) {
		auto same =
			await( mRoot.srcProvider->sameFileSystem( mRoot.source, mRoot.destination, mToken ) );
		if ( !same )
			return Err( std::move( same ).error() );
		mRoot.sameFileSystem = same.value();
	}
	// Equivalent authorities can name the very same file. Check before even attempting a
	// native move; copy/delete must never publish onto, or remove, its own source.
	if ( mRoot.sameFileSystem && !mRoot.source.hasSameAuthority( mRoot.destination ) ) {
		auto destination = await( mRoot.dstProvider->stat( mRoot.destination, {}, mToken ) );
		if ( destination ) {
			auto same = isSameFile( mRoot.source, mRoot.destination );
			if ( !same )
				return Err( std::move( same ).error() );
			if ( same.value() ) {
				return Err( VFSError( VFSErrorCode::InvalidOperation, mRoot.destination,
									  "Source and destination are the same file" ) );
			}
		} else if ( !destination.error().is( VFSErrorCode::NotFound ) ) {
			return Err( std::move( destination ).error() );
		}
	}

	if ( mMove && mRoot.sameFileSystem && mOnConflict ) {
		for ( ;; ) {
			auto existing =
				await( mRoot.dstProvider->stat( mRoot.destination, StatOptions{ false }, mToken ) );
			if ( !existing ) {
				if ( !existing.error().is( VFSErrorCode::NotFound ) )
					return Err( std::move( existing ).error() );
				break;
			}
			auto info =
				await( mRoot.srcProvider->stat( mRoot.source, StatOptions{ false }, mToken ) );
			if ( !info )
				return Err( std::move( info ).error() );
			if ( mOptions.overwrite == OverwritePolicy::MergeDirectories &&
				 info.value().isDirectory() && existing.value().isDirectory() ) {
				mRoot.conflictResolved = true;
				break;
			}
			auto resolved =
				resolveConflict( info.value(), existing.value(), mRoot.source, mRoot.destination );
			if ( !resolved )
				return Err( std::move( resolved ).error() );
			const auto& decision = resolved.value();
			if ( decision.action == ConflictAction::Skip ) {
				++mResult.filesSkipped;
				return Ok( false );
			}
			if ( decision.action == ConflictAction::Rename ) {
				auto renamed = renamedDestination( mRoot.destination, decision.name,
												   info.value().isDirectory() );
				if ( !renamed )
					return Err( std::move( renamed ).error() );
				mRoot.destination = std::move( renamed ).value();
				continue;
			}
			if ( info.value().isDirectory() != existing.value().isDirectory() )
				return Err( VFSError( existing.value().isDirectory() ? VFSErrorCode::IsDirectory
																	 : VFSErrorCode::NotDirectory,
									  mRoot.destination ) );
			mRoot.conflictResolved = true;
			break;
		}
	}
	if ( mMove && mRoot.sameFileSystem ) {
		auto renamed = await( mRoot.srcProvider->rename(
			mRoot.source, mRoot.destination,
			RenameOptions{ mRoot.conflictResolved ||
						   ( !mOnConflict && mOptions.overwrite == OverwritePolicy::Overwrite ) },
			mToken ) );
		if ( renamed ) {
			// What a renamed folder contains is unknown: it counts as one file without bytes.
			++mRootsRenamed;
			++mFilesTotal;
			mState->updateProgress(
				[&]( TransferProgress& p ) {
					p.currentSource = mRoot.source;
					p.currentDestination = mRoot.destination;
					++p.filesDone;
				},
				true );
			return Ok( false );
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
	if ( mMove && !mRoot.srcProvider->capabilities( mRoot.source ).has( VFSCapability::Remove ) ) {
		return Err( VFSError( VFSErrorCode::Unsupported, mRoot.source,
							  "Moving requires source removal support" ) );
	}

	auto rootInfo = await(
		mRoot.archive ? mRoot.archive->stat( mRoot.source, StatOptions{ false }, mToken,
											 reportIndexing( mState ) )
					  : mRoot.srcProvider->stat( mRoot.source, StatOptions{ false }, mToken ) );
	if ( mRoot.archive )
		mState->updateActivity( {} );
	if ( !rootInfo )
		return Err( std::move( rootInfo ).error() );
#if EE_PLATFORM == EE_PLATFORM_LINUX
	// An MTP folder can only be deleted recursively. A copy-and-delete move must
	// preserve any children added on the device after the host scanned it.
	if ( mMove && rootInfo.value().isDirectory() &&
		 dynamic_cast<MTPProvider*>( mRoot.srcProvider.get() ) )
		return Err( VFSError( VFSErrorCode::Unsupported, mRoot.source,
							  "Copy the MTP folder, then delete it explicitly" ) );
#endif
	if ( rootInfo.value().isSymlink() ) {
		// Providers cannot create links, so a copy takes the link's content. A move cannot:
		// removing what was copied would empty the link's target, not move the link.
		if ( mMove ) {
			return Err( VFSError( VFSErrorCode::Unsupported, mRoot.source,
								  "Symbolic links can only be moved within their file system" ) );
		}
		rootInfo = await( mRoot.srcProvider->stat( mRoot.source, StatOptions{ true }, mToken ) );
		if ( !rootInfo )
			return Err( std::move( rootInfo ).error() );
	}

	if ( rootInfo.value().isDirectory() && mRoot.sameFileSystem ) {
		if ( auto checked = checkDirectoryDestination( mRoot.source, mRoot.destination ); !checked )
			return Err( std::move( checked ).error() );
	}

	mRoot.node.info = std::move( rootInfo ).value();
	// Archive directories are extracted in archive order: walking the tree would decode the
	// archive again for most members of a compressed or solid archive.
	if ( mRoot.archive && !mMove && mOptions.recursive && mRoot.node.info.isDirectory() ) {
		if ( auto planned = planExtraction(); !planned )
			return Err( std::move( planned ).error() );
		return Ok( true );
	}

	// Scan first: totals for progress, and the copy phase reuses the listing instead of
	// enumerating (possibly remote) directories twice.
	if ( auto scanned = scan( mRoot.node, mRoot.source, mRoot.destination, 0 ); !scanned )
		return Err( std::move( scanned ).error() );
	return Ok( true );
}

VFSResult<void> TransferEngine::copyRoot() {
	if ( mRoot.extraction )
		return extractArchive();
	auto copied = copyNode( mRoot.node, mRoot.source, mRoot.destination, 0 );
	if ( !copied )
		return Err( std::move( copied ).error() );
	return Ok();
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
	auto current = await( mRoot.srcProvider->stat( uri, StatOptions{ false }, mToken ) );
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

VFSResult<URI> TransferEngine::canonicalPath( VFSProvider& provider, URI uri ) {
	std::vector<std::string> missing;
	while ( true ) {
		auto resolved = await( provider.canonicalize( uri, mToken ) );
		if ( resolved ) {
			uri = std::move( resolved ).value();
			break;
		}
		if ( !resolved.error().is( VFSErrorCode::NotFound ) )
			return resolved;
		URI parent = uri.getParent();
		if ( parent == uri || missing.size() >= MaxDepth )
			return resolved;
		missing.push_back( uri.getLastPathSegment() );
		uri = std::move( parent );
	}
	for ( auto it = missing.rbegin(); it != missing.rend(); ++it )
		uri = uri.withAppendedSegment( *it );
	uri.normalize();
	return Ok( std::move( uri ) );
}

VFSResult<void> TransferEngine::checkDirectoryDestination( const URI& sourceURI,
														   const URI& destinationURI ) {
	auto invalid = [&] {
		return Err( VFSError( VFSErrorCode::InvalidOperation, destinationURI,
							  "Cannot copy a directory into itself" ) );
	};
	if ( destinationURI.isSameOrChildOf( sourceURI ) )
		return invalid();
	auto source = await( mRoot.srcProvider->canonicalize( sourceURI, mToken ) );
	if ( !source ) {
		if ( source.error().is( VFSErrorCode::Unsupported ) )
			return Ok();
		return Err( std::move( source ).error() );
	}
	auto destination = canonicalPath( *mRoot.dstProvider, destinationURI );
	if ( !destination ) {
		if ( destination.error().is( VFSErrorCode::Unsupported ) )
			return Ok();
		return Err( std::move( destination ).error() );
	}
	URI resolved = std::move( destination ).value();
	// Both paths have already been resolved in the same provider namespace. Use one authority
	// for the containment comparison so spelling an SSH alias cannot bypass it.
	resolved.setAuthority( source.value().getAuthority() );
	if ( resolved.isSameOrChildOf( source.value() ) )
		return invalid();
	return Ok();
}

VFSResult<void> TransferEngine::followFileLink( VFSFileInfo& info, const URI& uri ) {
	if ( mMove || !info.isSymlink() || info.targetType != FileType::Regular )
		return Ok();
	auto target = await( mRoot.srcProvider->stat( uri, StatOptions{ true }, mToken ) );
	if ( !target ) {
		if ( target.error().is( VFSErrorCode::Cancelled ) )
			return Err( std::move( target ).error() );
		// Copying it will report why it cannot be read.
		return Ok();
	}
	std::string name = std::move( info.name );
	info = std::move( target ).value();
	info.name = std::move( name );
	return Ok();
}

VFSResult<void> TransferEngine::scan( Node& node, const URI& uri, const URI& destination,
									  int depth ) {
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
		countFile( node.info );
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
		if ( isDirectoryLink( child.info ) ) {
			// Providers cannot create symlinks, and following directory links risks cycles:
			// symlinked directories inside the tree are skipped.
			node.children.push_back( std::move( child ) );
			continue;
		}
		const URI childURI = uri.withAppendedSegment( child.info.name );
		if ( auto followed = followFileLink( child.info, childURI ); !followed )
			return followed;
		if ( auto scanned = scan( child, childURI,
								  destination.withAppendedSegment( child.info.name ), depth + 1 );
			 !scanned ) {
			return scanned;
		}
		node.mtpNameConflict |= child.mtpNameConflict;
		node.children.push_back( std::move( child ) );
	}
#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( !mMove && !node.mtpNameConflict && node.children.size() > 1 &&
		 mRoot.dstProvider->scheme() == "mtp" ) {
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
					 ( depth == 0 && mRoot.conflictResolved );
#if EE_PLATFORM == EE_PLATFORM_LINUX
	auto* mtpDestination = dynamic_cast<MTPProvider*>( mRoot.dstProvider.get() );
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
			if ( mOnConflict && !( depth == 0 && mRoot.conflictResolved ) ) {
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
			if ( mRoot.sameFileSystem ) {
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
			if ( mRoot.sameFileSystem && mOnConflict ) {
				auto renamed = await( mRoot.srcProvider->rename(
					source, destination, RenameOptions{ overwrite }, mToken ) );
				if ( renamed ) {
					mRootsRenamed += depth == 0;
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
		auto removed = await( mRoot.srcProvider->remove( source, {}, mToken ) );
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
		if ( auto* mtp = dynamic_cast<MTPProvider*>( mRoot.dstProvider.get() ) ) {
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
	if ( !prepared.value() ) {
		advanceSkippedDirectory( node );
		return Ok( false );
	}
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
		auto removed = await( mRoot.srcProvider->remove( source, {}, mToken ) );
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
			if ( mOnConflict && !( depth == 0 && mRoot.conflictResolved ) &&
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
			if ( mRoot.dstProvider->scheme() == "mtp" &&
				 existing->name != destination.getLastPathSegment() )
				destination = destination.getParent().withAppendedSegment( existing->name );
		} else {
			MkDirOptions mkdir;
			if ( mOptions.preservePermissions && mRoot.dstProvider->capabilities( destination )
													 .has( VFSCapability::Permissions ) ) {
				mkdir.permissions = info.permissions();
			}
			auto made = await( mRoot.dstProvider->mkdir( destination, mkdir, mToken ) );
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

VFSResult<void> TransferEngine::planExtraction() {
	auto planned =
		await( mRoot.archive->planExtraction( mRoot.source, mToken, reportIndexing( mState ) ) );
	mState->updateActivity( {} );
	if ( !planned )
		return Err( std::move( planned ).error() );
	mRoot.extraction = std::move( planned ).value();

	// Like scan(): every name must be valid at the destination, and the tree is bounded, before
	// anything is written.
	auto validate = [this]( const ArchiveExtraction::Member& entry ) -> VFSResult<void> {
		const size_t slash = entry.path.rfind( '/' );
		const auto name = std::string_view( entry.path ).substr( slash + 1 );
		if ( !VFSPath::validName( name, mRoot.destination ) )
			return Err( VFSError( VFSErrorCode::InvalidURI, mRoot.destination,
								  "Directory entry is not a valid destination basename" ) );
		if ( std::count( entry.path.begin(), entry.path.end(), '/' ) >= MaxDepth )
			return Err( VFSError( VFSErrorCode::TooManySymlinks, mRoot.source,
								  "Directory tree too deep" ) );
		return Ok();
	};
	for ( const auto& entry : mRoot.extraction->directories ) {
		if ( auto valid = validate( entry ); !valid )
			return valid;
	}
	for ( auto& entry : mRoot.extraction->files ) {
		if ( auto valid = validate( entry ); !valid )
			return valid;
		if ( entry.info.isSymlink() ) {
			URI uri = mRoot.source;
			for ( const auto& segment : String::split( entry.path, '/' ) )
				uri = uri.withAppendedSegment( segment );
			if ( auto followed = followFileLink( entry.info, uri ); !followed )
				return followed;
		}
		// As scan(): links to directories are skipped without being counted.
		if ( !isDirectoryLink( entry.info ) )
			countFile( entry.info );
	}
	return Ok();
}

VFSResult<void> TransferEngine::extractArchive() {
	const ArchiveExtraction& plan = *mRoot.extraction;
	auto base = ArchiveProvider::memberPath( mRoot.source );
	auto archive = ArchiveProvider::archiveURI( mRoot.source );
	if ( !base || !archive )
		return Err( VFSError( VFSErrorCode::InvalidURI, mRoot.source ) );
	std::string& member = base.value();
	while ( !member.empty() && member.back() == '/' )
		member.pop_back();
	member.push_back( '/' );
	auto sourceOf = [&]( std::string_view path ) {
		return ArchiveProvider::makeURI( archive.value(), member + std::string( path ) );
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
	directories.emplace( std::string_view(), Directory{ &mRoot.node.info, {} } );
	for ( const auto& entry : plan.directories )
		directories.emplace( entry.path, Directory{ &entry.info, {} } );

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
				auto prepared =
					prepareDirectory( *directory->info, mRoot.source, mRoot.destination, 0 );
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
		if ( !*parent.value() ) {
			if ( !isDirectoryLink( entry.info ) )
				advanceFiles( entry.info );
			continue;
		}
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
		if ( auto cancelled = checkCancelled( mRoot.source ); !cancelled )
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

void TransferEngine::countFile( const VFSFileInfo& info ) {
	++mFilesTotal;
	mBytesTotal += info.size().value_or( 0 );
}

void TransferEngine::advanceSkippedDirectory( const Node& node ) {
	Uint64 files = 0, bytes = 0;
	auto add = [&]( const auto& self, const Node& directory ) -> void {
		for ( const auto& child : directory.children ) {
			if ( isDirectoryLink( child.info ) )
				continue;
			if ( child.info.isDirectory() ) {
				self( self, child );
				continue;
			}
			++files;
			bytes += child.info.size().value_or( 0 );
		}
	};
	add( add, node );
	mState->updateProgress(
		[files, bytes]( TransferProgress& p ) {
			p.filesDone += files;
			p.bytesDone += bytes;
		},
		true );
}

void TransferEngine::addTransferredBytes( const VFSFileInfo& info, Uint64 bytes ) {
	mResult.bytesTransferred += bytes;
	const Uint64 scanned = info.size().value_or( 0 );
	if ( bytes == scanned )
		return;
	// The scanned size was unknown or changed since: keep the total exact.
	mBytesTotal = mBytesTotal - scanned + bytes;
	mState->updateProgress( [this]( TransferProgress& p ) {
		if ( p.bytesTotal )
			p.bytesTotal = mBytesTotal;
	} );
}

VFSResult<bool> TransferEngine::isSameFile( const URI& source, const URI& destination ) {
	auto canonicalSource = await( mRoot.srcProvider->canonicalize( source, mToken ) );
	if ( !canonicalSource )
		return Err( std::move( canonicalSource ).error() );
	auto canonicalDestination = await( mRoot.dstProvider->canonicalize( destination, mToken ) );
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
		if ( renamed == mRoot.source )
			return Err( VFSError( VFSErrorCode::InvalidOperation, renamed,
								  "Source and destination must remain distinct" ) );
		if ( directory && mRoot.sameFileSystem ) {
			if ( auto checked = checkDirectoryDestination( mRoot.source, renamed ); !checked )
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
	if ( auto* mtp = dynamic_cast<MTPProvider*>( mRoot.dstProvider.get() ) ) {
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
	auto existing = await( mRoot.dstProvider->stat( destination, options, mToken ) );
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
	bool openingArchiveEntry = mRoot.archive != nullptr;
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
		auto target = FileWriter::resolveTarget( *mRoot.dstProvider, destination, mToken );
		if ( !target )
			return Err( std::move( target ).error() );
		resolvedTarget = std::move( target ).value();
	}

#if EE_PLATFORM == EE_PLATFORM_LINUX
	auto* mtpDestination =
		uploadTarget ? static_cast<MTPProvider*>( mRoot.dstProvider.get() ) : nullptr;
	auto* mtpSource =
		mtpDestination ? dynamic_cast<MTPProvider*>( mRoot.srcProvider.get() ) : nullptr;
#endif
	auto srcOpened = await(
#if EE_PLATFORM == EE_PLATFORM_LINUX
		mtpSource ? mtpSource->openRead( source, mToken, true ) :
#endif
		extraction ? mRoot.archive->openExtracted( source, *extraction, mToken )
				   : mRoot.srcProvider->open( source, OpenFlags::Read, mToken ) );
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
			addTransferredBytes( info, uploaded );
		else if ( uploaded )
			mState->updateProgress( [&]( TransferProgress& p ) { p.bytesDone -= uploaded; }, true );
		return copied;
	}
#endif

	FileWriter::ReplaceOptions replace;
	if ( mOptions.preservePermissions &&
		 mRoot.dstProvider->capabilities( *resolvedTarget ).has( VFSCapability::Permissions ) ) {
		// The path can name another file since it was scanned. Only the open handle describes the
		// content that is copied: private data must not take the permissions of a public file.
		auto opened = await( src.stat() );
		if ( opened && opened.value().permissions() ) {
			replace.exactPermissions = opened.value().permissions();
		} else if ( opened || opened.error().is( VFSErrorCode::Unsupported ) ) {
			replace.exactPermissions = info.permissions();
		} else {
			await( src.close() );
			return Err( std::move( opened ).error() );
		}
	}
	replace.overwrite = overwrite;
	std::vector<Uint8> buffer( mOptions.chunkSize );
	Uint64 offset = 0;
	auto copied = FileWriter::replace(
		*mRoot.dstProvider, *resolvedTarget, replace, mToken,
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
		addTransferredBytes( info, offset );
	} else if ( offset > 0 ) {
		// The temporary was discarded. Do not count it again if a publication conflict
		// resolves to retry or skip this entry.
		mState->updateProgress( [offset]( TransferProgress& p ) { p.bytesDone -= offset; }, true );
	}
	return copied;
}

}} // namespace EE::VFS
