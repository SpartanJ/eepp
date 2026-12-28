#include "history.hpp"

#include <algorithm>
#include <array>
#include <eepp/core/uri.hpp>
#include <eepp/graphics/image.hpp>
#include <nlohmann/json.hpp>
#include <utf8cpp/utf8.h>

namespace EEClip {

namespace {

constexpr int FormatVersion = 2;
constexpr std::string_view FileListFormat{ "text/uri-list" };
constexpr std::array<std::string_view, 3> KindNames{ "text", "image", "files" };
constexpr std::string_view Blanks{ " \t\r\n\v\f\0", 7 };

} // namespace

size_t HistoryContent::bytes() const {
	size_t bytes = text.size();
	for ( const auto& format : formats )
		bytes += format.data.size();
	return bytes;
}

bool HistoryContent::isSame( const HistoryContent& other ) const {
	return kind == other.kind && text == other.text &&
		   ( kind != EntryKind::Image || formats.front().data == other.formats.front().data );
}

std::optional<HistoryContent> HistoryContent::fromText( std::string text,
														std::vector<ContentFormat> formats ) {
	if ( text.find_first_not_of( Blanks ) == std::string::npos ||
		 !utf8::is_valid( text.begin(), text.end() ) )
		return {};
	return HistoryContent{ EntryKind::Text, std::move( text ), std::move( formats ), {} };
}

std::optional<HistoryContent> HistoryContent::fromImage( ContentFormat image ) {
	int width = 0;
	int height = 0;
	int channels = 0;
	if ( !Graphics::Image::getInfoFromMemory( image.data.data(), image.data.size(), &width, &height,
											  &channels ) ||
		 width <= 0 || height <= 0 )
		return {};
	HistoryContent content{ EntryKind::Image, {}, {}, { width, height } };
	content.formats.push_back( std::move( image ) );
	return content;
}

std::optional<HistoryContent> HistoryContent::fromUriList( std::string_view list ) {
	HistoryContent content{ EntryKind::Files, {}, {}, {} };
	std::string uris;
	while ( !list.empty() ) {
		const auto end =
			std::min( list.find_first_of( std::string_view( "\r\n\0", 3 ) ), list.size() );
		const auto uri = list.substr( 0, end );
		list.remove_prefix( std::min( end + 1, list.size() ) );
		// The lines that start with # are comments.
		if ( uri.empty() || uri.front() == '#' )
			continue;
		if ( !uri.starts_with( "file:" ) )
			return {};
		std::string path;
		try {
			path = URI( std::string( uri ) ).getFSPath();
		} catch ( const std::exception& ) {
			return {};
		}
		if ( path.empty() || !utf8::is_valid( path.begin(), path.end() ) )
			return {};
		if ( !content.text.empty() )
			content.text += '\n';
		content.text += path;
		uris.append( uri ).append( "\r\n" );
	}
	if ( content.text.empty() )
		return {};
	content.formats.push_back(
		{ std::string( FileListFormat ), ClipboardData( uris.begin(), uris.end() ) } );
	return content;
}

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
		bytes += entry.content->bytes();
		if ( entry.pinned )
			return false;
		++recent;
		return recent > 1 && ( recent > mLimit || bytes > MaxBytes );
	} );
}

void History::add( HistoryContent content, Int64 time ) {
	const auto existing = std::ranges::find_if( mEntries, [&content]( const HistoryEntry& entry ) {
		return entry.content->isSame( content );
	} );
	auto shared = std::make_shared<const HistoryContent>( std::move( content ) );
	if ( existing != mEntries.end() ) {
		existing->content = std::move( shared );
		touch( existing->id, time );
	} else {
		place( { std::move( shared ), time, ++mLastId } );
	}
	trim();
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
		size_t bytes = position->content->bytes();
		size_t count = 1;
		for ( const auto& entry : mEntries ) {
			if ( entry.pinned ) {
				bytes += entry.content->bytes();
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

void History::merge( std::vector<HistoryEntry> entries ) {
	const auto present = static_cast<std::ptrdiff_t>( mEntries.size() );
	mEntries.reserve( mEntries.size() + entries.size() );
	for ( auto& entry : entries ) {
		const auto end = mEntries.begin() + present;
		const auto same = std::find_if( mEntries.begin(), end, [&entry]( const auto& other ) {
			return other.content->isSame( *entry.content );
		} );
		if ( same != end ) {
			same->pinned |= entry.pinned;
			continue;
		}
		entry.id = ++mLastId;
		mEntries.push_back( std::move( entry ) );
	}
	std::ranges::stable_partition( mEntries, &HistoryEntry::pinned );
	trim();
}

std::string History::serialize( const std::vector<HistoryEntry>& entries, const KeyOf& keyOf ) {
	auto list = nlohmann::json::array();
	for ( const auto& entry : entries ) {
		const auto& content = *entry.content;
		auto formats = nlohmann::json::array();
		for ( size_t i = 0; i < content.formats.size(); ++i )
			formats.push_back(
				{ { "name", content.formats[i].name }, { "file", keyOf( entry.content, i ) } } );
		list.push_back( { { "kind", KindNames[static_cast<size_t>( content.kind )] },
						  { "text", content.text },
						  { "formats", std::move( formats ) },
						  { "time", entry.time },
						  { "pinned", entry.pinned } } );
	}
	return nlohmann::json{ { "version", FormatVersion }, { "entries", std::move( list ) } }.dump(
		-1, ' ', false, nlohmann::json::error_handler_t::replace );
}

std::optional<std::vector<HistoryEntry>> History::parse( std::string_view data, const Read& read ) {
	const auto json = nlohmann::json::parse( data, nullptr, false );
	if ( !json.is_object() )
		return {};
	const auto version = json.find( "version" );
	const auto list = json.find( "entries" );
	// Version 1 only has texts.
	if ( version == json.end() || ( *version != FormatVersion && *version != 1 ) ||
		 list == json.end() || !list->is_array() )
		return {};

	const auto string = []( const nlohmann::json& object, const char* name ) {
		const auto value = object.find( name );
		return value != object.end() && value->is_string() ? value->get<std::string>()
														   : std::string();
	};
	const auto parseContent = [&]( const nlohmann::json& item ) -> std::optional<HistoryContent> {
		std::vector<ContentFormat> formats;
		if ( const auto saved = item.find( "formats" ); saved != item.end() && saved->is_array() ) {
			for ( const auto& format : *saved ) {
				if ( !format.is_object() )
					continue;
				auto name = string( format, "name" );
				auto bytes = read( string( format, "file" ) );
				if ( !name.empty() && bytes )
					formats.push_back( { std::move( name ), std::move( *bytes ) } );
			}
		}
		const auto kind = string( item, "kind" );
		if ( kind.empty() || kind == KindNames[static_cast<size_t>( EntryKind::Text )] )
			return HistoryContent::fromText( string( item, "text" ), std::move( formats ) );
		if ( formats.empty() )
			return {};
		if ( kind == KindNames[static_cast<size_t>( EntryKind::Image )] )
			return HistoryContent::fromImage( std::move( formats.front() ) );
		if ( kind == KindNames[static_cast<size_t>( EntryKind::Files )] ) {
			const auto& uris = formats.front().data;
			return HistoryContent::fromUriList(
				{ reinterpret_cast<const char*>( uris.data() ), uris.size() } );
		}
		return {};
	};

	std::vector<HistoryEntry> entries;
	entries.reserve( std::min( list->size(), 2 * MaxEntries ) );
	for ( const auto& item : *list ) {
		if ( entries.size() == 2 * MaxEntries )
			break;
		if ( !item.is_object() )
			continue;
		auto content = parseContent( item );
		if ( !content )
			continue;
		const auto time = item.find( "time" );
		const auto pinned = item.find( "pinned" );
		entries.push_back(
			{ std::make_shared<const HistoryContent>( std::move( *content ) ),
			  time != item.end() && time->is_number_integer() ? time->get<Int64>() : 0, 0,
			  pinned != item.end() && pinned->is_boolean() && pinned->get<bool>() } );
	}
	return entries;
}

} // namespace EEClip
