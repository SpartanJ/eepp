#include "historymodel.hpp"

#include <algorithm>
#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sys.hpp>

namespace EEClip {

using namespace EE::System;
using namespace EE::UI::Models;

namespace {

constexpr size_t PreviewBytes = 256;
constexpr size_t TooltipBytes = 600;
constexpr size_t TooltipLines = 12;
constexpr std::string_view Ellipsis{ "…" };
constexpr std::string_view PinnedMark{ "★ " };

/** Cuts valid UTF-8 without splitting a character. */
std::string_view truncate( std::string_view text, size_t bytes ) {
	if ( text.size() <= bytes )
		return text;
	while ( bytes > 0 && ( static_cast<unsigned char>( text[bytes] ) & 0xC0 ) == 0x80 )
		--bytes;
	return text.substr( 0, bytes );
}

std::string tooltip( std::string_view text ) {
	auto shown = truncate( text, TooltipBytes );
	size_t end = 0;
	for ( size_t line = 0; line < TooltipLines && end != std::string_view::npos; ++line )
		end = shown.find( '\n', line ? end + 1 : 0 );
	if ( end != std::string_view::npos )
		shown = shown.substr( 0, end );
	std::string result( shown );
	if ( shown.size() < text.size() )
		result += Ellipsis;
	return result;
}

} // namespace

std::string HistoryModel::preview( std::string_view text ) {
	std::string result;
	bool blank = false;
	for ( size_t i = 0; i < text.size(); ++i ) {
		const auto character = static_cast<unsigned char>( text[i] );
		if ( character <= ' ' || character == 0x7F ) {
			blank = !result.empty();
			continue;
		}
		if ( ( character & 0xC0 ) != 0x80 && result.size() >= PreviewBytes ) {
			result += Ellipsis;
			break;
		}
		if ( blank )
			result += ' ';
		blank = false;
		result += text[i];
	}
	return result;
}

std::string HistoryModel::describe( const HistoryContent& content ) const {
	if ( content.kind == EntryKind::Text )
		return preview( content.text );
	if ( content.kind == EntryKind::Image ) {
		return String::format( "%s %d × %d, %s", mLabels.image, content.size.x, content.size.y,
							   FileSystem::sizeToString( content.bytes() ) );
	}
	const auto count = std::ranges::count( content.text, '\n' ) + 1;
	if ( count == 1 )
		return preview( content.text );
	std::string names;
	String::readBySeparator( content.text, [&names]( std::string_view path ) {
		if ( names.size() < PreviewBytes )
			names.append( names.empty() ? "" : ", " )
				.append( FileSystem::fileNameFromPath( std::string( path ) ) );
	} );
	return preview(
		String::format( "%d %s: %s", static_cast<int>( count ), mLabels.files, names ) );
}

void HistoryModel::refresh( std::string_view filter ) {
	mRows.clear();
	const auto today = Sys::epochToString( Sys::getUnixTimestamp(), "%Y-%m-%d" );
	for ( const auto& entry : mHistory.entries() ) {
		const auto& content = *entry.content;
		auto description = describe( content );
		if ( !filter.empty() && !String::icontains( std::string_view( content.text ), filter ) &&
			 ( content.kind != EntryKind::Image || !String::icontains( description, filter ) ) )
			continue;
		auto info = Sys::epochToString( entry.time, "%Y-%m-%d" );
		if ( info == today )
			info = Sys::epochToString( entry.time, "%H:%M" );
		if ( entry.pinned )
			info.insert( 0, PinnedMark );
		auto details = tooltip( content.kind == EntryKind::Image ? description : content.text );
		mRows.push_back( { std::move( description ), std::move( info ), std::move( details ),
						   entry.content, entry.id } );
	}
	invalidate();
}

Uint64 HistoryModel::entryId( const ModelIndex& index ) const {
	return index.row() >= 0 && static_cast<size_t>( index.row() ) < mRows.size()
			   ? mRows[index.row()].id
			   : 0;
}

HistoryContentPtr HistoryModel::content( const ModelIndex& index ) const {
	return index.row() >= 0 && static_cast<size_t>( index.row() ) < mRows.size()
			   ? mRows[index.row()].content
			   : nullptr;
}

Variant HistoryModel::data( const ModelIndex& index, ModelRole role ) const {
	if ( index.row() < 0 || static_cast<size_t>( index.row() ) >= mRows.size() )
		return {};
	const auto& row = mRows[index.row()];
	if ( role == ModelRole::Display )
		return Variant::fromRef( index.column() == Column::Text ? row.preview : row.info );
	if ( role == ModelRole::Icon && index.column() == Column::Text && mThumbnailOf ) {
		if ( auto thumbnail = mThumbnailOf( row.content ) )
			return Variant( std::move( thumbnail ) );
	}
	if ( role == ModelRole::Tooltip )
		return Variant::fromRef( row.tooltip );
	return {};
}

} // namespace EEClip
