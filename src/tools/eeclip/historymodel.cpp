#include "historymodel.hpp"

#include <eepp/core/string.hpp>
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

void HistoryModel::refresh( std::string_view filter ) {
	mRows.clear();
	const auto today = Sys::epochToString( Sys::getUnixTimestamp(), "%Y-%m-%d" );
	for ( const auto& entry : mHistory.entries() ) {
		if ( !filter.empty() && !String::icontains( std::string_view( *entry.text ), filter ) )
			continue;
		auto info = Sys::epochToString( entry.time, "%Y-%m-%d" );
		if ( info == today )
			info = Sys::epochToString( entry.time, "%H:%M" );
		if ( entry.pinned )
			info.insert( 0, PinnedMark );
		mRows.push_back(
			{ preview( *entry.text ), std::move( info ), tooltip( *entry.text ), entry.id } );
	}
	invalidate();
}

Uint64 HistoryModel::entryId( const ModelIndex& index ) const {
	return index.row() >= 0 && static_cast<size_t>( index.row() ) < mRows.size()
			   ? mRows[index.row()].id
			   : 0;
}

Variant HistoryModel::data( const ModelIndex& index, ModelRole role ) const {
	if ( index.row() < 0 || static_cast<size_t>( index.row() ) >= mRows.size() )
		return {};
	const auto& row = mRows[index.row()];
	if ( role == ModelRole::Display )
		return Variant::fromRef( index.column() == Column::Text ? row.preview : row.info );
	if ( role == ModelRole::Tooltip )
		return Variant::fromRef( row.tooltip );
	return {};
}

} // namespace EEClip
