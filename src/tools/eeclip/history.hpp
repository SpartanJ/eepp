#ifndef EECLIP_HISTORY_HPP
#define EECLIP_HISTORY_HPP

#include <eepp/clipboard/observer.hpp>
#include <eepp/math/size.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace EEClip {

using namespace EE;
using System::Clipboard::ClipboardData;
using System::Clipboard::ContentFormat;

enum class EntryKind : Uint8 { Text, Image, Files };

/** What was copied. It never changes, so that the views, the store and the publications share it.
 */
struct HistoryContent {
	EntryKind kind{ EntryKind::Text };
	/** Valid UTF-8: the copied text, or the paths of the files, one for each line. */
	std::string text;
	/** The styled versions of a text, the encoded image, or the list of URIs of the files. */
	std::vector<ContentFormat> formats;
	/** Pixels of an image, or zero if they are unknown. */
	Math::Sizei size;

	size_t bytes() const;

	/** Copies of the same text with another style are the same content. */
	bool isSame( const HistoryContent& other ) const;

	/** Returns nothing for blank or invalid text. */
	static std::optional<HistoryContent> fromText( std::string text,
												   std::vector<ContentFormat> formats = {} );

	/** Returns nothing if the data is not an image. */
	static std::optional<HistoryContent> fromImage( ContentFormat image );

	/** Takes a text/uri-list. Returns nothing unless every URI is a local file. */
	static std::optional<HistoryContent> fromUriList( std::string_view list );
};

using HistoryContentPtr = std::shared_ptr<const HistoryContent>;

struct HistoryEntry {
	HistoryContentPtr content;
	/** Unix time of the last copy or restoration. */
	Int64 time{};
	/** Unique while the application runs. Not saved. */
	Uint64 id{};
	bool pinned{};
};

/** The clipboard history: unique contents, the pinned ones first and each group ordered from the
 * most recent. Pinned entries never expire. */
class History {
  public:
	static constexpr size_t MinEntries{ 5 };

	static constexpr size_t MaxEntries{ 1000 };

	/** Limit for the contents of all the entries. */
	static constexpr size_t MaxBytes{ 64 * 1024 * 1024 };

	explicit History( size_t limit );

	const std::vector<HistoryEntry>& entries() const { return mEntries; }

	const HistoryEntry* find( Uint64 id ) const;

	/** Adds a content to the top of its group. If it is already present, its entry moves there and
	 * takes the styles of the new copy. */
	void add( HistoryContent content, Int64 time );

	/** Moves an entry to the top of its group. */
	bool touch( Uint64 id, Int64 time );

	bool remove( Uint64 id );

	/** Returns false if the entry does not exist or the pinned entries would fill the history. */
	bool setPinned( Uint64 id, bool pinned );

	/** Removes every entry that is not pinned. */
	void clear();

	/** Number of entries kept, without counting the pinned ones. */
	void setLimit( size_t limit );

	/** Adds loaded entries, which are older than the present ones. Present contents stay in their
	 * place, and are pinned if the loaded ones are. */
	void merge( std::vector<HistoryEntry> entries );

	/** Returns the name under which the data of a format can be read again. */
	using KeyOf = std::function<std::string( const HistoryContentPtr&, size_t format )>;

	using Read = std::function<std::optional<ClipboardData>( const std::string& key )>;

	/** The data of the formats is not included. */
	static std::string serialize( const std::vector<HistoryEntry>& entries, const KeyOf& keyOf );

	/** Returns nothing if the data is not a history. Invalid entries are skipped. */
	static std::optional<std::vector<HistoryEntry>> parse( std::string_view data,
														   const Read& read );

  private:
	std::vector<HistoryEntry> mEntries;
	size_t mLimit;
	Uint64 mLastId{};

	std::vector<HistoryEntry>::iterator iterator( Uint64 id );

	void place( HistoryEntry entry );

	void trim();
};

} // namespace EEClip

#endif
