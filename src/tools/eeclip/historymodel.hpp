#ifndef EECLIP_HISTORYMODEL_HPP
#define EECLIP_HISTORYMODEL_HPP

#include "history.hpp"
#include <eepp/ui/models/model.hpp>

namespace EEClip {

/** Presents the entries that match a filter, as one-line previews. */
class HistoryModel final : public UI::Models::Model {
  public:
	enum Column { Text, Info, Count };

	explicit HistoryModel( const History& history ) : mHistory( history ) {}

	/** Reads the history again. */
	void refresh( std::string_view filter );

	/** Zero when the index is not valid. */
	Uint64 entryId( const UI::Models::ModelIndex& index ) const;

	size_t rowCount( const UI::Models::ModelIndex& = {} ) const { return mRows.size(); }

	size_t columnCount( const UI::Models::ModelIndex& = {} ) const { return Column::Count; }

	UI::Models::Variant data( const UI::Models::ModelIndex& index,
							  UI::Models::ModelRole role = UI::Models::ModelRole::Display ) const;

	bool tooltipModelRoleEnabled() { return true; }

	/** Collapses blanks and control characters into single spaces, up to a length in bytes. */
	static std::string preview( std::string_view text );

  private:
	struct Row {
		std::string preview;
		std::string info;
		std::string tooltip;
		Uint64 id{};
	};

	const History& mHistory;
	std::vector<Row> mRows;
};

} // namespace EEClip

#endif
