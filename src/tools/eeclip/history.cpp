#include "history.hpp"

#include <algorithm>
#include <eepp/core/string.hpp>
#include <nlohmann/json.hpp>
#include <utf8cpp/utf8.h>

namespace EEClip {

namespace {

constexpr int FormatVersion = 1;
constexpr std::string_view Blanks{ " \t\r\n\v\f\0", 7 };

} // namespace

History::History( size_t limit ) : mLimit( std::clamp( limit, MinEntries, MaxEntries ) ) {}

std::vector<HistoryEntry>::iterator History::iterator( Uint64 id ) {
	return std::ranges::find( mEntries, id, &HistoryEntry::id );
}

const HistoryEntry* History::find( Uint64 id ) const {
	const auto entry = std::ranges::find( mEntries, id, &HistoryEntry::id );
	return entry == mEntries.end() ? nullptr : &*entry;
}

void History::place( HistoryEntry entry ) {
	auto position = mEntries.begin();
	if ( !entry.pinned )
		position = std::ranges::find( mEntries, false, &HistoryEntry::pinned );
	mEntries.insert( position, std::move( entry ) );
}

void History::trim() {
	size_t bytes = 0;
	size_t recent = 0;
	// The most recent entry always stays, even if the pinned ones leave no room for it.
	std::erase_if( mEntries, [&]( const HistoryEntry& entry ) {
		bytes += entry.text->size();
		if ( entry.pinned )
			return false;
		++recent;
		return recent > 1 && ( recent > mLimit || bytes > MaxBytes );
	} );
}

bool History::add( std::string text, Int64 time ) {
	if ( text.find_first_not_of( Blanks ) == std::string::npos )
		return false;
	const auto existing = std::ranges::find_if(
		mEntries, [&text]( const HistoryEntry& entry ) { return *entry.text == text; } );
	if ( existing != mEntries.end() )
		return touch( existing->id, time );
	place( { std::make_shared<const std::string>( std::move( text ) ), time, ++mLastId } );
	trim();
	return true;
}

bool History::touch( Uint64 id, Int64 time ) {
	const auto position = iterator( id );
	if ( position == mEntries.end() )
		return false;
	auto entry = std::move( *position );
	mEntries.erase( position );
	entry.time = time;
	place( std::move( entry ) );
	return true;
}

bool History::remove( Uint64 id ) {
	const auto position = iterator( id );
	if ( position == mEntries.end() )
		return false;
	mEntries.erase( position );
	return true;
}

bool History::setPinned( Uint64 id, bool pinned ) {
	const auto position = iterator( id );
	if ( position == mEntries.end() )
		return false;
	if ( position->pinned == pinned )
		return true;
	if ( pinned ) {
		size_t bytes = position->text->size();
		size_t count = 1;
		for ( const auto& entry : mEntries ) {
			if ( entry.pinned ) {
				bytes += entry.text->size();
				++count;
			}
		}
		if ( bytes > MaxBytes || count > MaxEntries )
			return false;
	}
	auto entry = std::move( *position );
	mEntries.erase( position );
	entry.pinned = pinned;
	place( std::move( entry ) );
	trim();
	return true;
}

void History::clear() {
	std::erase_if( mEntries, []( const HistoryEntry& entry ) { return !entry.pinned; } );
}

void History::setLimit( size_t limit ) {
	mLimit = std::clamp( limit, MinEntries, MaxEntries );
	trim();
}

void History::restore( std::vector<HistoryEntry> entries ) {
	mEntries = std::move( entries );
	std::ranges::stable_partition( mEntries, &HistoryEntry::pinned );
	for ( auto& entry : mEntries )
		entry.id = ++mLastId;
	trim();
}

std::string History::serialize( const std::vector<HistoryEntry>& entries ) {
	auto list = nlohmann::json::array();
	for ( const auto& entry : entries ) {
		list.push_back(
			{ { "text", *entry.text }, { "time", entry.time }, { "pinned", entry.pinned } } );
	}
	return nlohmann::json{ { "version", FormatVersion }, { "entries", std::move( list ) } }.dump(
		-1, ' ', false, nlohmann::json::error_handler_t::replace );
}

std::optional<std::vector<HistoryEntry>> History::parse( std::string_view data ) {
	const auto json = nlohmann::json::parse( data, nullptr, false );
	if ( !json.is_object() )
		return {};
	const auto version = json.find( "version" );
	const auto list = json.find( "entries" );
	if ( version == json.end() || *version != FormatVersion || list == json.end() ||
		 !list->is_array() )
		return {};
	std::vector<HistoryEntry> entries;
	entries.reserve( std::min( list->size(), 2 * MaxEntries ) );
	for ( const auto& item : *list ) {
		if ( entries.size() == 2 * MaxEntries )
			break;
		if ( !item.is_object() )
			continue;
		const auto text = item.find( "text" );
		const auto time = item.find( "time" );
		const auto pinned = item.find( "pinned" );
		if ( text == item.end() || !text->is_string() )
			continue;
		const auto& value = text->get_ref<const std::string&>();
		if ( value.find_first_not_of( Blanks ) == std::string::npos ||
			 !utf8::is_valid( value.begin(), value.end() ) )
			continue;
		entries.push_back(
			{ std::make_shared<const std::string>( value ),
			  time != item.end() && time->is_number_integer() ? time->get<Int64>() : 0, 0,
			  pinned != item.end() && pinned->is_boolean() && pinned->get<bool>() } );
	}
	return entries;
}

} // namespace EEClip
