#ifndef EECLIP_HISTORYMODEL_HPP
#define EECLIP_HISTORYMODEL_HPP

#include "history.hpp"
#include <eepp/graphics/drawable.hpp>
#include <eepp/ui/models/model.hpp>

namespace EEClip {

/** Presents the entries that match a filter, as one-line previews. */
class HistoryModel final : public UI::Models::Model {
  public:
	enum Column { Text, Info, Count };

	/** Gives the thumbnail of an image, or null. */
	using ThumbnailOf = std::function<Graphics::DrawablePtr( const HistoryContentPtr& )>;

	/** The names of what is not text, in the language of the user. */
	struct Labels {
		std::string image{ "Image" };
		std::string files{ "files" };
	};

	explicit HistoryModel( const History& history, ThumbnailOf thumbnailOf = {} ) :
		mHistory( history ), mThumbnailOf( std::move( thumbnailOf ) ) {}

	void setLabels( Labels labels ) { mLabels = std::move( labels ); }

	/** Reads the history again. */
	void refresh( std::string_view filter );

	/** Zero when the index is not valid. */
	Uint64 entryId( const UI::Models::ModelIndex& index ) const;

	/** Null when the index is not valid. */
	HistoryContentPtr content( const UI::Models::ModelIndex& index ) const;

	size_t rowCount( const UI::Models::ModelIndex& = {} ) const { return mRows.size(); }

	size_t columnCount( const UI::Models::ModelIndex& = {} ) const { return Column::Count; }

	UI::Models::Variant data( const UI::Models::ModelIndex& index,
							  UI::Models::ModelRole role = UI::Models::ModelRole::Display ) const;

	bool tooltipModelRoleEnabled() { return true; }

	/** Collapses blanks and control characters into single spaces, up to a length in bytes. */
	static std::string preview( std::string_view text );

	/** Describes an entry of any kind in one line. */
	std::string describe( const HistoryContent& content ) const;

  private:
	struct Row {
		std::string preview;
		std::string info;
		std::string tooltip;
		HistoryContentPtr content;
		Uint64 id{};
	};

	const History& mHistory;
	ThumbnailOf mThumbnailOf;
	Labels mLabels;
	std::vector<Row> mRows;
};

} // namespace EEClip

#endif
