#include "filedecompression.hpp"
#include <array>
#include <eepp/system/iostreaminflate.hpp>
#include <eepp/vfs/detail/filewriter.hpp>
#include <eepp/vfs/detail/transferstate.hpp>
#include <eepp/vfs/path.hpp>
#include <eepp/vfs/virtualfilesystem.hpp>

namespace EE { namespace VFS {

using detail::await;
using detail::FileWriter;
using System::IOStreamInflate;

Transfer FileDecompression::start( VirtualFileSystem& vfs, const std::shared_ptr<ThreadPool>& pool,
								   URI source, URI destination, Compression::Mode mode ) {
	auto state = std::make_shared<TransferState>();
	Transfer transfer( state );
	if ( !pool ) {
		state->complete( Err(
			VFSError( VFSErrorCode::InvalidOperation, destination, "VFS is shutting down" ) ) );
		return transfer;
	}
	pool->run( [&vfs, state = std::move( state ), source = std::move( source ),
				destination = std::move( destination ),
				mode] { state->complete( run( vfs, *state, source, destination, mode ) ); } );
	return transfer;
}

VFSResult<TransferResult> FileDecompression::run( VirtualFileSystem& vfs, TransferState& state,
												  const URI& source, const URI& destination,
												  Compression::Mode mode ) {
	if ( mode != Compression::MODE_GZIP && mode != Compression::MODE_BROTLI &&
		 mode != Compression::MODE_DEFLATE )
		return Err( VFSError( VFSErrorCode::Unsupported, source, "Unknown compression mode" ) );
	if ( !VFSPath::validURI( destination ) )
		return Err( VFSError( VFSErrorCode::InvalidURI, destination ) );
	const auto token = state.token();
	auto provider = vfs.providerFor( destination );
	if ( !provider )
		return Err( VFSError( VFSErrorCode::Unsupported, destination ) );
	auto existing = await( provider->stat( destination, StatOptions{ false }, token ) );
	if ( existing )
		return Err( VFSError( VFSErrorCode::AlreadyExists, destination ) );
	if ( !existing.error().is( VFSErrorCode::NotFound ) )
		return Err( std::move( existing ).error() );
	auto metadata = await( vfs.stat( source, {}, token ) );
	if ( !metadata )
		return Err( std::move( metadata ).error() );
	if ( !metadata.value().isRegularFile() || !metadata.value().size() )
		return Err( VFSError( VFSErrorCode::Unsupported, source,
							  "Decompression requires a regular file with a known length" ) );
	auto input = await( vfs.openStream( source, {}, token ) );
	if ( !input )
		return Err( std::move( input ).error() );
	auto& stream = *input.value();
	const auto size = *metadata.value().size();
	if ( static_cast<Uint64>( stream.getSize() ) != size )
		return Err( VFSError( VFSErrorCode::ChangedExternally, source ) );
	state.updateProgress(
		[&]( TransferProgress& progress ) {
			progress.currentSource = source;
			progress.currentDestination = destination;
			progress.bytesTotal = size;
			progress.filesTotal = 1;
		},
		true );

	Uint64 decodedSize = 0;
	FileWriter::ReplaceOptions options;
	options.overwrite = false;
	options.fsync = true;
	auto written = FileWriter::replace(
		*provider, destination, options, token,
		[&]( FileHandle& file ) -> VFSResult<void> {
			FileWriter::OutputStream output( file, token );
			IOStreamInflate decoder( output, mode );
			std::array<char, 32 * 1024> buffer;
			while ( stream.tell() < stream.getSize() ) {
				const auto count = stream.read( buffer.data(), buffer.size() );
				if ( stream.error() )
					return Err( *stream.error() );
				if ( count <= 0 || decoder.write( buffer.data(), count ) != count ) {
					if ( output.error )
						return Err( std::move( *output.error ) );
					return Err( VFSError( VFSErrorCode::IO, source, "Invalid compressed data" ) );
				}
				state.updateProgress(
					[&]( TransferProgress& progress ) { progress.bytesDone = stream.tell(); } );
			}
			if ( !decoder.isComplete() )
				return Err( VFSError( VFSErrorCode::IO, source, "Incomplete compressed stream" ) );
			decodedSize = output.getSize();
			return stream.close();
		},
		[&]() -> VFSResult<void> {
			auto current = await( vfs.stat( source, {}, token ) );
			if ( !current )
				return Err( std::move( current ).error() );
			const auto& revision = metadata.value().revision;
			if ( !current.value().isRegularFile() || current.value().size() != size ||
				 ( !revision.empty() && !revision.matches( current.value().revision ) ) )
				return Err( VFSError( VFSErrorCode::ChangedExternally, source ) );
			return Ok();
		} );
	if ( !written )
		return Err( std::move( written ).error() );
	state.updateProgress( []( TransferProgress& progress ) { progress.filesDone = 1; }, true );
	TransferResult result;
	result.bytesTransferred = decodedSize;
	result.filesTransferred = 1;
	return Ok( result );
}

}} // namespace EE::VFS
