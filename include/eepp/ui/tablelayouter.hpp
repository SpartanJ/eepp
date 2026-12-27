#ifndef EE_UI_TABLELAYOUTER_HPP
#define EE_UI_TABLELAYOUTER_HPP

#include <eepp/core/small_vector.hpp>
#include <eepp/ui/uilayouter.hpp>

#include <optional>

namespace EE { namespace UI {

class UIHTMLTableRow;
class UIHTMLTableCell;
class UIHTMLTableHead;
class UIHTMLTableBody;
class UIHTMLTableFooter;

enum class TableLayout { Auto, Fixed };

class EE_API TableLayouter : public UILayouter {
  public:
	TableLayouter( UIWidget* container ) : UILayouter( container ) {}

	void updateLayout() override;

	void computeIntrinsicWidths() override;

	void setTableLayout( TableLayout layout );

	TableLayout getTableLayout() const;

	/** Padding of the cells whose padding is not set by the document styles, in pixels. Without a
	 * value the cells keep their own padding. */
	void setCellPadding( std::optional<Float> padding );

	Float getCellPadding() const;

	void setCellSpacing( Float spacing );

	/** Sets the space between columns and between rows, in pixels. */
	void setCellSpacing( Float horizontal, Float vertical );

	Float getCellSpacing() const;

	Float getVerticalCellSpacing() const;

	Float getMinIntrinsicWidth() override;

	Float getMaxIntrinsicWidth() override;

  protected:
	SmallVector<UIHTMLTableRow*> mRows;
	SmallVector<Float> mColWidths;
	SmallVector<UIHTMLTableCell*> mCells;
	SmallVector<Uint32> mRowCellOffsets;
	SmallVector<Float> mColMinWidths;
	SmallVector<Float> mColMaxWidths;
	SmallVector<Float> mColSpecifiedWidths;
	TableLayout mTableLayout{ TableLayout::Auto };
	UIHTMLTableHead* mHead{ nullptr };
	UIHTMLTableBody* mBody{ nullptr };
	UIHTMLTableFooter* mFooter{ nullptr };
	std::optional<Float> mCellpadding;
	Float mCellspacing{ 0 };
	Float mVerticalCellSpacing{ 0 };
};

}} // namespace EE::UI

#endif
