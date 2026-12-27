#ifndef EECLIP_HISTORY_HPP
#define EECLIP_HISTORY_HPP

#include <eepp/config.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace EEClip {

using namespace EE;

struct HistoryEntry {
	/** Shared with the store's worker and with publications, so saving never copies the text. */
	std::shared_ptr<const std::string> text;
	/** Unix time of the last copy or restoration. */
	Int64 time{};
	/** Unique while the application runs. Not saved. */
	Uint64 id{};
	bool pinned{};
};

/** The clipboard history: unique UTF-8 texts, the pinned ones first and each group ordered from the
 * most recent. Pinned entries never expire. */
class History {
  public:
	static constexpr size_t MinEntries{ 5 };

	static constexpr size_t MaxEntries{ 1000 };

	/** Limit for the text of all the entries. */
	static constexpr size_t MaxBytes{ 16 * 1024 * 1024 };

	explicit History( size_t limit );

	const std::vector<HistoryEntry>& entries() const { return mEntries; }

	const HistoryEntry* find( Uint64 id ) const;

	/** Adds a text, or moves it to the top of its group if it is already present. Returns false,
	 * changing nothing, for blank text. */
	bool add( std::string text, Int64 time );

	/** Moves an entry to the top of its group. */
	bool touch( Uint64 id, Int64 time );

	bool remove( Uint64 id );

	/** Returns false if the entry does not exist or the pinned entries would fill the history. */
	bool setPinned( Uint64 id, bool pinned );

	/** Removes every entry that is not pinned. */
	void clear();

	/** Number of entries kept, without counting the pinned ones. */
	void setLimit( size_t limit );

	/** Replaces the contents with loaded entries. */
	void restore( std::vector<HistoryEntry> entries );

	static std::string serialize( const std::vector<HistoryEntry>& entries );

	/** Returns nothing if the data is not a history. Invalid entries are skipped. */
	static std::optional<std::vector<HistoryEntry>> parse( std::string_view data );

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
