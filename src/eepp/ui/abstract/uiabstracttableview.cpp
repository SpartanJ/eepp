#include <eepp/system/scopedop.hpp>
#include <eepp/ui/abstract/uiabstracttableview.hpp>

#include <algorithm>
#include <eepp/graphics/font.hpp>
#include <eepp/system/thread.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiscrollbar.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>
#include <nlohmann/json.hpp>

namespace EE { namespace UI { namespace Abstract {

static constexpr String::HashType onModelUpdateTag = String::hash( "onModelUpdate" );

class TableHeaderLayout : public UILinearLayout {
  public:
	TableHeaderLayout( const std::string& tag ) :
		UILinearLayout( tag, UIOrientation::Horizontal ) {}

	// Keep the view's automatic geometry cache in its existing owned layout, without changing
	// UIAbstractTableView's public object layout or allocating a separate state object.
	Float autoRowHeight{ 0 };
	Float overflowWidth{ 0 };
	Float stretchBaseWidth{ 0 };
	int stretchedColumn{ -1 };
	bool updatingRowHeight{ false };

	void updateLayout() override {
		UITableHeaderColumn* dragged = nullptr;
		Vector2f dragPosition;
		for ( Node* child = getFirstChild(); child; child = child->getNextNode() ) {
			auto* header = static_cast<UITableHeaderColumn*>( child );
			if ( header->isDragging() && !header->isResizing() ) {
				dragged = header;
				dragPosition = header->getPixelsPosition();
				break;
			}
		}
		UILinearLayout::updateLayout();
		if ( dragged )
			dragged->setPixelsPosition( dragPosition );
	}

  protected:
	void drawChildren() override {
		Node* dragged = nullptr;
		for ( Node* child = getFirstChild(); child; child = child->getNextNode() ) {
			auto* header = static_cast<UITableHeaderColumn*>( child );
			if ( header->isDragging() && !header->isResizing() ) {
				dragged = child;
				continue;
			}
			if ( child->isVisible() )
				child->nodeDraw();
		}
		if ( dragged && dragged->isVisible() )
			dragged->nodeDraw();
	}
};

template <typename Callback> static void consumeVariantText( const Variant& value, Callback&& cb ) {
	switch ( value.getType() ) {
		case Variant::Type::String:
			cb( value.asString() );
			break;
		case Variant::Type::StringPtr:
			cb( value.asStringPtr() );
			break;
		case Variant::Type::StdString:
			cb( value.asStdString() );
			break;
		case Variant::Type::StdStringPtr:
			cb( value.asStdStringPtr() );
			break;
		case Variant::Type::cstr:
			cb( value.asCStr() );
			break;
		default:
			cb( value.toString() );
			break;
	}
}

UIAbstractTableView::UIAbstractTableView( const std::string& tag ) :
	UIAbstractView( tag ),
	mDragBorderDistance( PixelDensity::dpToPx( DefaultDragBorderDistance ) ),
	mIconSize( PixelDensity::dpToPxI( DefaultIconSize ) ),
	mSortIconSize( PixelDensity::dpToPxI( DefaultSortIconSize ) ) {
	mHeader = eeNew( TableHeaderLayout, ( mTag + "::header" ) );
	mHeader->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	mHeader->setParent( this )->setVisible( true )->setEnabled( true );
	mHeader->setUpdateLayoutEvenIfNotVisible( true );
	mVScroll->on( Event::OnAlphaChange, [this]( const Event* ) {
		if ( mVScroll->getAlpha() != 0.f && mVScroll->getAlpha() != 1.f )
			return;
		if ( mColumnWidthMode != ColumnWidthMode::Pixels ) {
			if ( mScrollViewType != ScrollViewType::Outside )
				createOrUpdateColumns( false );
		} else {
			updateColumnsWidth();
		}
	} );
}

void UIAbstractTableView::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIAbstractView::onPixelDensityChange( oldDensity, newDensity );
	if ( mDensityDefaultMetrics & 1 )
		mDragBorderDistance = PixelDensity::dpToPx( DefaultDragBorderDistance );
	if ( mDensityDefaultMetrics & 2 )
		mIconSize = PixelDensity::dpToPxI( DefaultIconSize );
	if ( mDensityDefaultMetrics & 4 )
		mSortIconSize = PixelDensity::dpToPxI( DefaultSortIconSize );
	scheduleRowHeightUpdate();
}

UIAbstractTableView::~UIAbstractTableView() {
	// Tree views detach earlier, while members used by their accessibility source are alive. Keep
	// this idempotent fallback for table views and custom subclasses.
	detachAccessibilitySource();
}

Uint32 UIAbstractTableView::getType() const {
	return UI_TYPE_ABSTRACTTABLEVIEW;
}

bool UIAbstractTableView::isType( const Uint32& type ) const {
	return UIAbstractTableView::getType() == type ? true : UIAbstractView::isType( type );
}

Float UIAbstractTableView::getRowHeight() const {
	if ( mRowHeight != 0 )
		return mRowHeight;
	const Float height = static_cast<TableHeaderLayout*>( mHeader )->autoRowHeight;
	// Empty views and views with every column hidden still need a positive row stride.
	return height > 0 ? height : PixelDensity::dpToPx( 16 );
}

Uint32 UIAbstractTableView::onMessage( const NodeMessage* msg ) {
	switch ( msg->getMsg() ) {
		case NodeMessage::TableCellMetricsChange:
			if ( mRowHeight == 0 )
				scheduleRowHeightUpdate();
			return 1;
		case NodeMessage::TableHeaderMetricsChange:
			if ( !mMeasuringHeaders )
				mHeaderMetricsChanged = true;
			scheduleRowHeightUpdate();
			return 1;
	}
	return UIAbstractView::onMessage( msg );
}

void UIAbstractTableView::scheduleRowHeightUpdate() {
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	if ( layout->updatingRowHeight )
		return;
	// Restart one pending action as font/theme changes visit the text nodes. Read font metrics
	// from the styled cells without measuring model text or doing layout during hit testing.
	debounce(
		[this] {
			auto* layout = static_cast<TableHeaderLayout*>( mHeader );
			layout->updatingRowHeight = true;
			const Float previousRowHeight = getRowHeight();
			const Float previousHeaderHeight = getHeaderHeight();
			updateRowHeight();
			if ( mHeaderMetricsChanged ) {
				mHeaderMetricsChanged = false;
				remeasureColumns();
				invalidateDraw();
			} else if ( previousRowHeight != getRowHeight() ||
						previousHeaderHeight != getHeaderHeight() ) {
				createOrUpdateColumns( false );
				invalidateDraw();
			}
			layout->updatingRowHeight = false;
		},
		Time::Zero, String::hash( "updateTableRowHeight" ) );
}

static Float singleLineHeight( const UITextView& label ) {
	const auto* font = label.getFont();
	const auto& padding = label.getPixelsPadding();
	return ( font ? eefloor( font->getLineSpacing( label.getFontSize() ) ) : 0.f ) + padding.Top +
		   padding.Bottom;
}

void UIAbstractTableView::updateRowHeight() {
	// Header buttons become fixed-size after column layout. Measure their natural content
	// directly; reading their assigned height prevents both font updates and shrinking.
	mHeaderHeight = 0;
	Float defaultRowHeight = 0;
	Float rowPadding = 0;
	for ( auto& column : mColumn ) {
		auto* header = column.widget;
		if ( !header || !column.visible )
			continue;
		const auto& padding = header->getPixelsPadding();
		const Float verticalPadding = padding.Top + padding.Bottom;
		auto& label = *header->getTextView();
		const Float textHeight = label.getPixelsSize().getHeight();
		rowPadding = eemax( rowPadding, verticalPadding );
		defaultRowHeight =
			eemax( defaultRowHeight, eeceil( singleLineHeight( label ) + verticalPadding ) );
		const auto* extra = header->getExtraInnerWidget();
		const Float skinHeight = PixelDensity::dpToPx(
			eemax( header->getSkinSize().getHeight(),
				   header->getSkinSize( UIState::StateFlagSelected ).getHeight() ) );
		column.minHeight =
			eeceil( eemax( skinHeight,
						   eemax( textHeight, extra ? extra->getPixelsSize().getHeight() : 0.f ) ) +
					verticalPadding );
		column.minHeight =
			header->fitMinMaxSizePx( { header->getPixelsSize().getWidth(), column.minHeight } )
				.getHeight();
		mHeaderHeight = eemax( mHeaderHeight, column.minHeight );
	}
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	layout->autoRowHeight = 0;
	if ( mRowHeight != 0 )
		return;
	for ( const auto& row : mWidgets ) {
		for ( const auto& entry : row ) {
			auto* widget = entry.second;
			if ( !widget || !widget->isType( UI_TYPE_TABLECELL ) )
				continue;
			auto* cell = widget->asType<UITableCell>();
			const auto index = cell->getCurIndex();
			if ( !index.isValid() || isColumnHidden( index.column() ) )
				continue;
			const auto& padding = cell->getPixelsPadding();
			// A uniform row fits one line in the cell's font. Preserve the theme's header
			// spacing while keeping multiline labels and header-only geometry out of the stride.
			layout->autoRowHeight =
				eemax( layout->autoRowHeight,
					   eeceil( singleLineHeight( *cell->getTextView() ) +
							   eemax( rowPadding, padding.Top + padding.Bottom ) ) );
		}
	}
	if ( layout->autoRowHeight == 0 )
		layout->autoRowHeight = defaultRowHeight;
}

void UIAbstractTableView::setRowHeight( const Float& rowHeight ) {
	if ( mRowHeight != rowHeight ) {
		mRowHeight = rowHeight;
		scheduleRowHeightUpdate();
		createOrUpdateColumns( false );
	}
}

void UIAbstractTableView::setColumnWidth( const size_t& colIndex, const Float& width ) {
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	const bool stretched =
		layout->stretchedColumn >= 0 && colIndex == static_cast<size_t>( layout->stretchedColumn );
	// Against the width asked for before, which a minimum can have widened: given again only
	// when it differs, or a cap held the column narrower than it.
	const auto& col = columnData( colIndex );
	if ( !col.manuallySet ||
		 ( stretched ? layout->stretchBaseWidth : col.requestedWidth ) != width ||
		 ( !stretched && col.width < width ) ) {
		if ( stretched )
			restoreStretchedColumn();
		columnData( colIndex ).setWidth( width, true );
		updateHeaderSize();
		onColumnSizeChange( colIndex );
		createOrUpdateColumns( false );
	}
}

void UIAbstractTableView::setColumnMaxWidth( const size_t& colIndex, const Float& width ) {
	if ( columnData( colIndex ).maxWidth != width ) {
		columnData( colIndex ).maxWidth = width;
		// Fitted shares must be reapplied when a cap grows too: resize callbacks can relax
		// the previous, narrower view's cap after onSizeChange has already fitted the columns.
		if ( mColumnWidthMode != ColumnWidthMode::Pixels || columnData( colIndex ).width > width ) {
			updateHeaderSize();
			onColumnSizeChange( colIndex );
			createOrUpdateColumns( false );
		}
	}
}

void UIAbstractTableView::setColumnsWidth( const Float& width ) {
	if ( !getModel() )
		return;
	restoreStretchedColumn();
	for ( size_t i = 0; i < getModel()->columnCount(); i++ ) {
		columnData( i ).setWidth( width, true );
		onColumnSizeChange( i );
	}
	updateHeaderSize();
	createOrUpdateColumns( false );
}

void UIAbstractTableView::setColumnsMaxWidth( const Float& width ) {
	if ( !getModel() )
		return;
	bool needsRefresh = false;
	for ( size_t i = 0; i < getModel()->columnCount(); i++ ) {
		if ( columnData( i ).width > width ||
			 ( mColumnWidthMode != ColumnWidthMode::Pixels && columnData( i ).maxWidth != width ) )
			needsRefresh = true;
		columnData( i ).maxWidth = width;
		onColumnSizeChange( i );
	}
	if ( needsRefresh ) {
		updateHeaderSize();
		createOrUpdateColumns( false );
	}
}

const Float& UIAbstractTableView::getColumnWidth( const size_t& colIndex ) const {
	return columnData( colIndex ).width;
}

Float UIAbstractTableView::getColumnWidthPercentage( const size_t& colIndex ) const {
	return columnData( colIndex ).percentage;
}

std::vector<Float> UIAbstractTableView::getColumnsWidthPercentage() const {
	std::vector<Float> percentages;
	size_t count = getModel() ? getModel()->columnCount() : mColumn.size();
	percentages.reserve( count );
	for ( size_t i = 0; i < count; ++i )
		percentages.emplace_back( columnData( i ).percentage );
	return percentages;
}

UIAbstractTableView::ColumnWidthMode UIAbstractTableView::getColumnWidthMode() const {
	return mColumnWidthMode;
}

void UIAbstractTableView::setColumnWidthMode( ColumnWidthMode mode, bool convertCurrentWidths ) {
	if ( mode == mColumnWidthMode )
		return;
	static_cast<TableHeaderLayout*>( mHeader )->overflowWidth = 0;
	if ( mode == ColumnWidthMode::Percentage )
		setAutoColumnsWidth( false );
	else if ( mode == ColumnWidthMode::StretchLast && mColumnWidthMode == ColumnWidthMode::Pixels &&
			  mAutoColumnsWidth && getModel() && !columnData( mMainColumn ).manuallySet )
		columnData( mMainColumn ).setWidth( 0 );
	if ( mode == ColumnWidthMode::Pixels )
		restoreStretchedColumn();
	else if ( mode == ColumnWidthMode::Percentage && convertCurrentWidths )
		syncColumnPercentages();
	static_cast<TableHeaderLayout*>( mHeader )->stretchedColumn = -1;
	mColumnWidthMode = mode;
	createOrUpdateColumns( false );
}

bool UIAbstractTableView::isColumnWidthModeMenuEnabled() const {
	return mColumnWidthModeMenuEnabled;
}

void UIAbstractTableView::setColumnWidthModeMenuEnabled( bool enabled ) {
	mColumnWidthModeMenuEnabled = enabled;
}

void UIAbstractTableView::setColumnWidthPercentage( const size_t& colIndex, Float percentage ) {
	if ( mColumnWidthMode != ColumnWidthMode::Percentage )
		setColumnWidthMode( ColumnWidthMode::Percentage );
	if ( !getModel() || colIndex >= getModel()->columnCount() )
		return;
	auto& column = columnData( colIndex );
	int adjacent = adjacentVisibleColumn( colIndex );
	if ( adjacent >= 0 ) {
		auto& sibling = columnData( adjacent );
		Float combined = column.percentage + sibling.percentage;
		column.percentage = eeclamp( percentage, 0.f, combined );
		sibling.percentage = combined - column.percentage;
	} else {
		column.percentage = 100.f;
	}
	createOrUpdateColumns( false );
}

void UIAbstractTableView::setColumnsWidthPercentage( const std::vector<Float>& percentages ) {
	const size_t columnCount = getModel() ? getModel()->columnCount() : percentages.size();
	if ( mColumn.size() < columnCount )
		mColumn.resize( columnCount );
	const size_t suppliedColumnCount = eemin( percentages.size(), columnCount );
	Float total = 0;
	for ( size_t i = 0; i < suppliedColumnCount; ++i ) {
		columnData( i ).percentage = eemax( 0.f, percentages[i] );
		if ( !getModel() || !isColumnHidden( i ) )
			total += columnData( i ).percentage;
	}
	size_t missingVisibleColumns = 0;
	for ( size_t i = suppliedColumnCount; i < columnCount; ++i )
		if ( !getModel() || !isColumnHidden( i ) )
			++missingVisibleColumns;
	const Float missingPercentage =
		missingVisibleColumns > 0 ? eemax( 0.f, 100.f - total ) / missingVisibleColumns : 0.f;
	for ( size_t i = suppliedColumnCount; i < columnCount; ++i ) {
		columnData( i ).percentage = !getModel() || !isColumnHidden( i ) ? missingPercentage : 0.f;
		total += columnData( i ).percentage;
	}
	if ( total > 0 )
		for ( size_t i = 0; i < columnCount; ++i )
			if ( !getModel() || !isColumnHidden( i ) )
				columnData( i ).percentage = columnData( i ).percentage / total * 100.f;
	setAutoColumnsWidth( false );
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	layout->overflowWidth = 0;
	layout->stretchedColumn = -1;
	mColumnWidthMode = ColumnWidthMode::Percentage;
	if ( getModel() )
		createOrUpdateColumns( false );
}

nlohmann::json UIAbstractTableView::serializeColumnWidths() const {
	if ( !getModel() && !mPendingSerializedColumnWidths.empty() )
		return nlohmann::json::parse( mPendingSerializedColumnWidths, nullptr, false, true );
	nlohmann::json saved;
	const bool percentage = mColumnWidthMode == ColumnWidthMode::Percentage;
	saved["mode"] = percentage										   ? "percentage"
					: mColumnWidthMode == ColumnWidthMode::StretchLast ? "stretch-last"
																	   : "pixels";
	if ( percentage ) {
		saved["widths"] = getColumnsWidthPercentage();
		const Float overflowWidth = static_cast<const TableHeaderLayout*>( mHeader )->overflowWidth;
		if ( overflowWidth > 0 )
			saved["overflow-width"] = PixelDensity::pxToDp( overflowWidth );
		return saved;
	}
	std::vector<Float> widths;
	if ( !getModel() )
		return saved;
	widths.reserve( getModel()->columnCount() );
	const auto* layout = static_cast<const TableHeaderLayout*>( mHeader );
	for ( size_t i = 0; i < getModel()->columnCount(); ++i ) {
		const Float width = static_cast<int>( i ) == layout->stretchedColumn
								? layout->stretchBaseWidth
								: getColumnWidth( i );
		widths.emplace_back( PixelDensity::pxToDp( width ) );
	}
	if ( mColumnWidthMode == ColumnWidthMode::StretchLast && mAutoColumnsWidth ) {
		auto& automatic = saved["auto-columns"] = nlohmann::json::array();
		for ( size_t i = 0; i < getModel()->columnCount(); ++i ) {
			if ( !columnData( i ).manuallySet )
				automatic.push_back( i );
		}
	}
	saved["widths"] = std::move( widths );
	return saved;
}

bool UIAbstractTableView::unserializeColumnWidths( const nlohmann::json& saved ) {
	const nlohmann::json* widths = &saved;
	ColumnWidthMode mode = ColumnWidthMode::Percentage;
	if ( saved.is_object() ) {
		if ( !saved.contains( "widths" ) || !saved["widths"].is_array() )
			return false;
		widths = &saved["widths"];
		const auto name = saved.value( "mode", "percentage" );
		if ( name == "pixels" )
			mode = ColumnWidthMode::Pixels;
		else if ( name == "stretch-last" )
			mode = ColumnWidthMode::StretchLast;
	} else if ( !saved.is_array() ) {
		return false;
	}
	std::vector<Float> values;
	values.reserve( widths->size() );
	for ( const auto& value : *widths ) {
		if ( !value.is_number() )
			return false;
		values.emplace_back( value.get<Float>() );
	}
	if ( !getModel() ) {
		mPendingSerializedColumnWidths = saved.dump();
		return true;
	}
	mPendingSerializedColumnWidths.clear();
	if ( mode == ColumnWidthMode::Percentage ) {
		setColumnsWidthPercentage( values );
		if ( saved.is_object() && saved.contains( "overflow-width" ) &&
			 saved["overflow-width"].is_number() ) {
			const Float width = PixelDensity::dpToPx( saved["overflow-width"].get<Float>() );
			if ( std::isfinite( width ) && eefloor( width + 0.5f ) > getContentSpaceWidth() ) {
				static_cast<TableHeaderLayout*>( mHeader )->overflowWidth = eefloor( width + 0.5f );
				createOrUpdateColumns( false );
			}
		}
	} else if ( mode == ColumnWidthMode::StretchLast ) {
		if ( values.size() != getModel()->columnCount() )
			return false;
		restoreStretchedColumn();
		for ( size_t i = 0; i < values.size(); ++i )
			columnData( i ).setWidth( PixelDensity::dpToPx( values[i] ), true );
		const auto automatic = saved.find( "auto-columns" );
		mAutoColumnsWidth = automatic != saved.end() && automatic->is_array();
		if ( mAutoColumnsWidth ) {
			for ( const auto& index : *automatic ) {
				if ( index.is_number_integer() && index >= 0 && index < values.size() )
					columnData( index.get<size_t>() ).manuallySet = false;
			}
		}
		if ( mColumnWidthMode != mode )
			setColumnWidthMode( mode, false );
		else
			createOrUpdateColumns( false );
	} else {
		if ( values.size() != getModel()->columnCount() )
			return false;
		setColumnWidthMode( mode, false );
		for ( size_t i = 0; i < values.size(); ++i )
			setColumnWidth( i, PixelDensity::dpToPx( values[i] ) );
	}
	return true;
}

void UIAbstractTableView::restorePendingColumnWidths() {
	if ( !getModel() || mPendingSerializedColumnWidths.empty() )
		return;
	std::string serialized( std::move( mPendingSerializedColumnWidths ) );
	mPendingSerializedColumnWidths.clear();
	auto widths = nlohmann::json::parse( serialized, nullptr, false, true );
	if ( !widths.is_discarded() )
		unserializeColumnWidths( widths );
}

void UIAbstractTableView::selectAll() {
	if ( !getModel() )
		return;
	std::vector<ModelIndex> indexes;
	indexes.reserve( getItemCount() );
	for ( size_t itemIndex = 0; itemIndex < getItemCount(); ++itemIndex )
		indexes.push_back( getModel()->index( itemIndex ) );
	getSelection().set( indexes );
}

std::vector<ModelIndex> UIAbstractTableView::getSelectionRange( const ModelIndex& start,
																const ModelIndex& end ) const {
	std::vector<ModelIndex> range;
	if ( !getModel() )
		return range;
	int minRow = eemin( start.row(), end.row() );
	int maxRow = eemax( start.row(), end.row() );
	for ( int i = minRow; i <= maxRow; ++i ) {
		range.push_back( getModel()->index( i, start.column() ) );
	}
	return range;
}

void UIAbstractTableView::extendSelectionTo( const ModelIndex& index ) {
	if ( !getModel() || !getModel()->isValid( index ) )
		return;
	if ( mSelectionKind != SelectionKind::Multiple ) {
		getSelection().set( index );
		return;
	}
	ModelIndex anchor = mSelectionAnchor;
	if ( !anchor.isValid() || !getModel()->isValid( anchor ) )
		anchor = getSelection().isEmpty() ? index : getSelection().first();
	mExtendingSelection = true;
	getSelection().set( getSelectionRange( anchor, index ) );
	mExtendingSelection = false;
	mSelectionAnchor = anchor;
	mSelectionCursor = index;
}

void UIAbstractTableView::onModelSelectionChange() {
	UIAbstractView::onModelSelectionChange();
	// Any other change starts a new range there.
	if ( !mExtendingSelection )
		mSelectionAnchor = mSelectionCursor = getSelection().first();
}

size_t UIAbstractTableView::getItemCount() const {
	if ( !getModel() )
		return 0;
	return getModel()->rowCount();
}

void UIAbstractTableView::onModelUpdate( unsigned flags ) {
	mPendingUpdateFlags.fetch_or( flags );
	if ( !Engine::instance()->isMainThread() ) {
		removeActionsByTag( onModelUpdateTag );
		runOnMainThread(
			[this] {
				modelUpdate( mPendingUpdateFlags.exchange( 0 ) );
				createOrUpdateColumns( true );
				restorePendingColumnWidths();
			},
			Time::Zero, onModelUpdateTag );
	} else {
		UIAbstractView::onModelUpdate( flags );
		createOrUpdateColumns( true );
		restorePendingColumnWidths();
	}
}

void UIAbstractTableView::resetColumnData() {
	Model* model = getModel();
	if ( !model )
		return;
	size_t count = model->columnCount();
	// minWidth comes from the header text (which the model may change); maxWidth is set by the
	// application (setColumnMaxWidth) and must survive model updates.
	for ( size_t i = 0; i < count; i++ )
		columnData( i ).minWidth = 0;
}

void UIAbstractTableView::createOrUpdateColumns( bool resetColumnData ) {
	Model* model = getModel();
	if ( !model )
		return;

	restoreStretchedColumn();
	size_t count = model->columnCount();
	bool orderChanged = mColumnOrder.size() != count;
	if ( orderChanged ) {
		mColumnOrder.erase( std::remove_if( mColumnOrder.begin(), mColumnOrder.end(),
											[count]( size_t column ) { return column >= count; } ),
							mColumnOrder.end() );
		mColumnOrder.reserve( count );
		for ( size_t column = 0; column < count; ++column ) {
			if ( std::find( mColumnOrder.begin(), mColumnOrder.end(), column ) ==
				 mColumnOrder.end() )
				mColumnOrder.push_back( column );
		}
	}
	Float totalWidth = 0;
	auto visibleColCount = visibleColumnCount();

	if ( resetColumnData )
		this->resetColumnData();

	for ( size_t i = 0; i < count; i++ ) {
		ColumnData& col = columnData( i );
		if ( !col.widget ) {
			orderChanged = true;
			col.widget = eeNew( UITableHeaderColumn, ( mTag, this, i ) );
			// The view assigns fixed column bounds after measuring the natural header height.
			col.widget->unsetFlags( UI_AUTO_SIZE );
			col.widget->setParent( mHeader );
			col.widget->setEnabled( true );
			col.widget->setVisible( true );
			scheduleRowHeightUpdate();
		}
		col.visible = !isColumnHidden( i );
		col.widget->setVisible( col.visible );
		if ( !col.visible )
			continue;
		if ( col.minWidth == 0 ) {
			ScopedOp measuring( [this] { mMeasuringHeaders = true; },
								[this] { mMeasuringHeaders = false; } );
			col.widget->setLayoutSizePolicy( SizePolicy::WrapContent, SizePolicy::WrapContent );
			col.widget->setText( model->columnName( i ) );
			col.widget->reloadStyle( true, true, true );
			col.minWidth = col.headerWidth = col.widget->getPixelsSize().getWidth();
			col.minHeight = col.widget->getPixelsSize().getHeight();
		}
		col.fitWidth();
		col.widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		col.widget->setPixelsSize( col.width, getHeaderHeight() );
	}

	if ( mColumnWidthMode == ColumnWidthMode::Percentage ) {
		updatePercentageColumnWidths();
	} else {
		const bool stretch = mColumnWidthMode == ColumnWidthMode::StretchLast;
		const int last = stretch ? lastVisibleColumn() : -1;
		if ( mAutoColumnsWidth && ( stretch || visibleColCount > 1 ) ) {
			Float usedWidth = 0;
			for ( size_t i = 0; i < count; ++i ) {
				if ( isColumnHidden( i ) ||
					 ( stretch ? static_cast<int>( i ) == last : i == mMainColumn ) )
					continue;
				auto& col = columnData( i );
				if ( !col.manuallySet ) {
					Float width = eemax( col.width, getMaxColumnContentWidth( i, true ) );
					if ( col.maxWidth > 0 )
						width = eemin( width, eemax( col.maxWidth, col.minWidth ) );
					col.setWidth( stretch ? eeceil( width ) : width );
				}
				usedWidth += col.width;
			}
			if ( !stretch ) {
				Float contentWidth = getContentSpaceWidth();
				const bool needsVerticalScroll = shouldVerticalScrollBeVisible();
				if ( !mVScroll->isVisible() && needsVerticalScroll )
					contentWidth -= getVerticalScrollBar()->getPixelsSize().getWidth();
				else if ( mVScroll->isVisible() && !needsVerticalScroll )
					contentWidth += getVerticalScrollBar()->getPixelsSize().getWidth();
				auto& main = columnData( mMainColumn );
				main.setWidth( eemax( contentWidth - usedWidth,
									  getMaxColumnContentWidth( mMainColumn, true ) ) );
				usedWidth += main.width;
				if ( mFitAllColumnsToWidget && usedWidth > contentWidth ) {
					size_t widest = 0;
					for ( size_t i = 1; i < count; ++i ) {
						if ( columnData( i ).width > columnData( widest ).width )
							widest = i;
					}
					const Float width = columnData( widest ).width - ( usedWidth - contentWidth );
					if ( width > 0 )
						columnData( widest ).setWidth( width );
				}
			}
		}
		if ( stretch )
			updateStretchLastColumn();
	}
	mHeaderHeight = 0;
	for ( size_t i = 0; i < count; i++ ) {
		ColumnData& col = columnData( i );
		if ( !col.visible )
			continue;
		mHeaderHeight = eemax( mHeaderHeight, col.minHeight );
	}

	for ( size_t i = 0; i < count; i++ ) {
		ColumnData& col = columnData( i );
		if ( !col.visible )
			continue;
		if ( mColumnWidthMode == ColumnWidthMode::Pixels ) {
			col.fitWidth();
		}
		if ( col.widget ) {
			col.widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
			col.widget->setPixelsSize( col.width, getHeaderHeight() );
		}
		totalWidth += col.width;
	}

	if ( count < mColumn.size() ) {
		for ( size_t i = count; i < mColumn.size(); i++ ) {
			ColumnData& col = columnData( i );
			col.width = 0;
			col.visible = false;
			if ( col.widget ) {
				col.widget->close();
				col.widget = nullptr;
			}
		}
	}
	if ( orderChanged )
		applyColumnOrder();

	mHeader->setPixelsSize( totalWidth, getHeaderHeight() );
	bool visible = mHeader->isVisible();
	mHeader->setVisible( true );
	mHeader->updateLayout();
	mHeader->setVisible( visible );

	updateColumnsWidth();

	// Reflect the model's sort state in the header. The indicator is otherwise only produced by
	// the header-click path, which leaves a programmatic sort (and the initial sort order of a
	// freshly attached model) showing no indicator at all.
	if ( model->isSortable() ) {
		int keyColumn = model->keyColumn();
		// A model with no key column is unsorted, and its reported sort order is meaningless.
		SortOrder sortOrder = keyColumn < 0 ? SortOrder::None : model->sortOrder();
		if ( keyColumn != mSortIndicatorColumn || sortOrder != mSortIndicatorOrder )
			applySortIndicator( keyColumn < 0 ? 0 : static_cast<size_t>( keyColumn ), sortOrder );
	}
}

Float UIAbstractTableView::getHeaderHeight() const {
	return areHeadersVisible() ? eeceil( columnData( 0 ).widget ? mHeaderHeight : 16 ) : 0;
}

Sizef UIAbstractTableView::getContentSize() const {
	if ( !getModel() )
		return {};
	size_t count = getModel()->columnCount();
	Sizef size( mRowHeaderWidth, 0.f );
	for ( size_t i = 0; i < count; i++ )
		if ( !isColumnHidden( i ) )
			size.x += columnData( i ).width;
	size.y = getHeaderHeight();
	size.y += getItemCount() * getRowHeight();
	return size;
}

bool UIAbstractTableView::areHeadersVisible() const {
	return mHeader->isVisible();
}

void UIAbstractTableView::setHeadersVisible( bool visible ) {
	if ( mHeader->isVisible() != visible ) {
		mHeader->setVisible( visible );
		scheduleRowHeightUpdate();
		createOrUpdateColumns( false );
	}
}

void UIAbstractTableView::onSizeChange() {
	UIAbstractView::onSizeChange();
	createOrUpdateColumns( false );
}

void UIAbstractTableView::syncColumnPercentages() {
	if ( !getModel() )
		return;
	const size_t count = getModel()->columnCount();
	Float totalWidth = 0;
	for ( size_t i = 0; i < count; ++i ) {
		if ( !isColumnHidden( i ) )
			totalWidth += columnData( i ).width;
	}
	if ( totalWidth <= 0 )
		return;
	// Preserve the fitted pixel widths as proportions for future layout and serialization.
	for ( size_t i = 0; i < count; ++i ) {
		if ( !isColumnHidden( i ) )
			columnData( i ).percentage = columnData( i ).width / totalWidth * 100.f;
	}
}

void UIAbstractTableView::onColumnSizeChange( const size_t& colIndex, bool fromUserInteraction ) {
	if ( fromUserInteraction && mColumnWidthMode == ColumnWidthMode::Pixels )
		mAutoColumnsWidth = false;
	if ( !fromUserInteraction || mColumnWidthMode == ColumnWidthMode::Pixels || !getModel() )
		return;

	auto& column = columnData( colIndex );
	const auto* header = static_cast<const UITableHeaderColumn*>( column.widget );
	const bool dragging = header && header->isResizing();
	const bool stretch = ( mColumnWidthMode == ColumnWidthMode::StretchLast ) !=
						 ( dragging && header->isShiftResize() );
	const int preferred =
		stretch ? lastVisibleColumn() : adjacentVisibleColumn( colIndex, !dragging );
	if ( dragging && ( preferred < 0 || static_cast<size_t>( preferred ) == colIndex ) ) {
		column.setWidth( header->getPixelsSize().getWidth(), true );
		return;
	}
	const Float oldWidth = header ? header->getPixelsSize().getWidth() : column.width;
	const Float minWidth = eeceil( column.minWidth );
	const Float width = eemax( minWidth, eefloor( column.width + 0.5f ) );
	column.setWidth( column.maxWidth == 0
						 ? width
						 : eemin( width, eemax( minWidth, eefloor( column.maxWidth ) ) ),
					 true );
	const Float contentWidth = getContentSpaceWidth();
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	if ( stretch && mColumnWidthMode == ColumnWidthMode::StretchLast ) {
		updateStretchLastColumn();
		if ( header && colIndex != static_cast<size_t>( preferred ) )
			column.widget->setPixelsSize( column.width, getHeaderHeight() );
	} else {
		// Adjacent resizing preserves the current total even after a stretch drag overflowed.
		Float remaining = oldWidth - column.width;
		if ( stretch || preferred < 0 ) {
			remaining = contentWidth;
			for ( size_t i : mColumnOrder ) {
				if ( !isColumnHidden( i ) )
					remaining -= columnData( i ).width;
			}
		}
		fitColumnWidths( remaining, colIndex, preferred, stretch && preferred >= 0 );
		if ( preferred >= 0 && layout->stretchedColumn == preferred ) {
			// An adjacent drag can explicitly reduce the last column below its saved width.
			layout->stretchBaseWidth =
				eemin( layout->stretchBaseWidth, columnData( preferred ).width );
		}
	}
	if ( mColumnWidthMode == ColumnWidthMode::Percentage ) {
		const Float totalWidth = UIAbstractTableView::getContentSize().getWidth() - mRowHeaderWidth;
		layout->overflowWidth = totalWidth > contentWidth ? totalWidth : 0;
		syncColumnPercentages();
	}
	updateHeaderSize();
	mHeader->updateLayout();
}

void UIAbstractTableView::updatePercentageColumnWidths() {
	if ( !getModel() )
		return;
	Float contentWidth = getContentSpaceWidth();
	Float totalPercentage = 0;
	int visibleColumns = 0;
	for ( size_t i = 0; i < getModel()->columnCount(); ++i ) {
		if ( !isColumnHidden( i ) ) {
			totalPercentage += columnData( i ).percentage;
			visibleColumns++;
		}
	}
	if ( totalPercentage <= 0 && visibleColumns > 0 ) {
		for ( size_t i = 0; i < getModel()->columnCount(); ++i )
			if ( !isColumnHidden( i ) )
				columnData( i ).percentage = 100.f / visibleColumns;
		totalPercentage = 100.f;
	}
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	if ( layout->overflowWidth <= contentWidth )
		layout->overflowWidth = 0;
	contentWidth = eefloor( eemax( contentWidth, layout->overflowWidth ) );
	Float cumulativePercentage = 0;
	Float previousBoundary = 0;
	Float assignedWidth = 0;
	for ( size_t i = 0; i < getModel()->columnCount(); ++i ) {
		if ( isColumnHidden( i ) )
			continue;
		auto& column = columnData( i );
		cumulativePercentage += column.percentage;
		Float boundary = eefloor( contentWidth * cumulativePercentage / totalPercentage + 0.5f );
		Float width = boundary - previousBoundary;
		Float minWidth = eeceil( column.minWidth );
		width = column.maxWidth != 0
					? eeclamp( width, minWidth, eemax( minWidth, eefloor( column.maxWidth ) ) )
					: eemax( width, minWidth );
		column.setWidth( width, true );
		assignedWidth += width;
		previousBoundary = boundary;
	}
	fitColumnWidths( contentWidth - assignedWidth, getModel()->columnCount(), -1 );
}

int UIAbstractTableView::lastVisibleColumn() const {
	for ( auto it = mColumnOrder.rbegin(); it != mColumnOrder.rend(); ++it )
		if ( !isColumnHidden( *it ) )
			return static_cast<int>( *it );
	return -1;
}

void UIAbstractTableView::restoreStretchedColumn() {
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	if ( layout->stretchedColumn >= 0 ) {
		columnData( layout->stretchedColumn ).width = layout->stretchBaseWidth;
		layout->stretchedColumn = -1;
	}
}

void UIAbstractTableView::updateStretchLastColumn() {
	restoreStretchedColumn();
	const int last = lastVisibleColumn();
	if ( last < 0 )
		return;
	Float available = getContentSpaceWidth();
	for ( size_t i : mColumnOrder ) {
		if ( i != static_cast<size_t>( last ) && !isColumnHidden( i ) )
			available -= columnData( i ).width;
	}
	auto* layout = static_cast<TableHeaderLayout*>( mHeader );
	auto& column = columnData( last );
	layout->stretchedColumn = last;
	layout->stretchBaseWidth = column.width;
	// The last column can fill spare space without losing its width when it moves or stops fitting.
	column.width = eemax( column.width, available );
	if ( column.maxWidth > 0 )
		column.width =
			eemin( column.width, eemax( eeceil( column.minWidth ), eefloor( column.maxWidth ) ) );
	if ( column.widget )
		column.widget->setPixelsSize( column.width, getHeaderHeight() );
}

void UIAbstractTableView::fitColumnWidths( Float remaining, size_t resized, int preferred,
										   bool allowOverflow ) {
	const auto adjust = [&]( size_t index ) {
		auto& column = columnData( index );
		const Float minWidth = eeceil( column.minWidth );
		const Float maxWidth = column.maxWidth == 0 ? eemax( minWidth, column.width + remaining )
													: eemax( minWidth, eefloor( column.maxWidth ) );
		const Float width = eeclamp( column.width + remaining, minWidth, maxWidth );
		remaining -= width - column.width;
		if ( width != column.width )
			column.setWidth( width, true );
	};

	if ( preferred >= 0 )
		adjust( preferred );
	else {
		for ( auto it = mColumnOrder.rbegin(); remaining != 0 && it != mColumnOrder.rend(); ++it ) {
			if ( *it != resized && !isColumnHidden( *it ) )
				adjust( *it );
		}
	}
	// Limit the requested resize if the other columns have reached their bounds.
	if ( !allowOverflow && remaining != 0 && resized < getModel()->columnCount() )
		adjust( resized );

	for ( size_t i : mColumnOrder ) {
		auto& column = columnData( i );
		if ( column.widget && !isColumnHidden( i ) )
			column.widget->setPixelsSize( column.width, getHeaderHeight() );
	}
}

int UIAbstractTableView::adjacentVisibleColumn( size_t column, bool fallback ) const {
	if ( !getModel() )
		return -1;
	auto current = std::find( mColumnOrder.begin(), mColumnOrder.end(), column );
	if ( current == mColumnOrder.end() )
		return -1;
	for ( auto it = current + 1; it != mColumnOrder.end(); ++it )
		if ( !isColumnHidden( *it ) )
			return static_cast<int>( *it );
	if ( !fallback )
		return -1;
	for ( auto it = current; it != mColumnOrder.begin(); ) {
		if ( !isColumnHidden( *--it ) )
			return static_cast<int>( *it );
	}
	return -1;
}

Float UIAbstractTableView::getMaxColumnContentWidth( const size_t&, bool ) {
	return 0;
}

void UIAbstractTableView::onColumnResizeToContent( const size_t& colIndex ) {
	const bool keepAutomatic =
		mColumnWidthMode == ColumnWidthMode::StretchLast && mAutoColumnsWidth;
	// Explicit fit-to-content bypasses limits that subclasses apply only during automatic sizing.
	mAutoColumnsWidth = false;
	const Float width = getMaxColumnContentWidth( colIndex, true );
	mAutoColumnsWidth = keepAutomatic;
	restoreStretchedColumn();
	columnData( colIndex ).setWidth( width, true );
	if ( mColumnWidthMode != ColumnWidthMode::Pixels ) {
		onColumnSizeChange( colIndex, true );
		return;
	}
	createOrUpdateColumns( false );
}

void UIAbstractTableView::updateHeaderSize() {
	if ( !getModel() )
		return;
	size_t count = getModel()->columnCount();
	Float totalWidth = 0;
	for ( size_t i = 0; i < count; i++ ) {
		const ColumnData& col = columnData( i );
		if ( col.visible )
			totalWidth += col.width;
	}
	mHeader->setPixelsSize( totalWidth, getHeaderHeight() );
}

int UIAbstractTableView::visibleColumn() {
	for ( size_t i = 0; i < getModel()->columnCount(); i++ ) {
		if ( columnData( i ).visible )
			return i;
	}
	return -1;
}

bool UIAbstractTableView::getAutoExpandOnSingleColumn() const {
	return mAutoExpandOnSingleColumn;
}

void UIAbstractTableView::setAutoExpandOnSingleColumn( bool autoExpandOnSingleColumn ) {
	if ( autoExpandOnSingleColumn != mAutoExpandOnSingleColumn ) {
		mAutoExpandOnSingleColumn = autoExpandOnSingleColumn;
		updateColumnsWidth();
	}
}

void UIAbstractTableView::columnResizeToContent( const size_t& colIndex ) {
	onColumnResizeToContent( colIndex );
}

Float UIAbstractTableView::getContentSpaceWidth() const {
	return eefloor( getPixelsSize().getWidth() - getPixelsPadding().Left -
					getPixelsPadding().Right -
					( mVScroll->isVisible() && ( mScrollViewType == ScrollViewType::Outside ||
												 mVScroll->getAlpha() != 0.f )
						  ? mVScroll->getPixelsSize().getWidth()
						  : 0 ) );
}

void UIAbstractTableView::setTheme( UITheme* theme ) {
	UIAbstractView::setTheme( theme );
	// Columns are at least as wide as their headers, which the theme's padding and fonts size,
	// and automatic widths only grow, to keep columns steady as rows scroll by. Both would keep
	// what the previous theme measured: measure them again once the new theme's styles apply,
	// which happens after the theme is set. The same theme counts too: applying it again, as a
	// switch between its light and dark variants does, restyles the headers. Outside a scene there
	// is nothing to defer to: the columns are measured on joining one.
	if ( NULL == getSceneNode() ) {
		mRemeasureColumnsInScene = true;
		return;
	}
	debounce( [this] { remeasureColumns(); }, Time::Zero,
			  String::hash( "UIAbstractTableView::setTheme" ) );
}

void UIAbstractTableView::remeasureColumns() {
	// The column stretched over the free width gets back its own width first, which is the one
	// to measure again; the stretch is redone after.
	restoreStretchedColumn();
	for ( auto& col : mColumn ) {
		// A minimum the application gave stays; the one the header gave is measured again, as is
		// a width that only the header gave, or any automatic one.
		const bool fromHeader = col.minWidth == col.headerWidth;
		if ( !col.manuallySet &&
			 ( mAutoColumnsWidth || ( fromHeader && col.width <= eeceil( col.headerWidth ) ) ) )
			col.setWidth( 0 );
		// A width given by hand that only a header widened goes back to what was asked for, 0
		// leaving the header to decide it.
		else if ( col.manuallySet && fromHeader )
			col.width = col.requestedWidth;
		if ( fromHeader )
			col.minWidth = 0;
	}
	createOrUpdateColumns( false );
}

void UIAbstractTableView::onSceneChange() {
	UIAbstractView::onSceneChange();
	if ( mRemeasureColumnsInScene && NULL != getSceneNode() ) {
		mRemeasureColumnsInScene = false;
		debounce( [this] { remeasureColumns(); }, Time::Zero,
				  String::hash( "UIAbstractTableView::setTheme" ) );
	}
}

void UIAbstractTableView::updateColumnsWidth() {
	if ( mColumnWidthMode != ColumnWidthMode::Pixels )
		return;
	if ( mAutoExpandOnSingleColumn || mAutoColumnsWidth ) {
		int col = 0;
		if ( visibleColumnCount() == 1 && ( col = visibleColumn() ) != -1 ) {
			Float width = mFitAllColumnsToWidget ? getContentSpaceWidth()
												 : eemax( getContentSpaceWidth(),
														  getMaxColumnContentWidth( col, true ) );
			bool shouldVScrollBeVisible = shouldVerticalScrollBeVisible();
			const bool verticalScrollConsumesWidth =
				mScrollViewType == ScrollViewType::Outside || mVScroll->getAlpha() != 0.f;
			mAutoExpandedColumnUsesVerticalScroll =
				shouldVScrollBeVisible && verticalScrollConsumesWidth;
			if ( verticalScrollConsumesWidth ) {
				if ( !mVScroll->isVisible() && shouldVScrollBeVisible )
					width -= getVerticalScrollBar()->getPixelsSize().getWidth();
				else if ( mVScroll->isVisible() && !shouldVScrollBeVisible )
					width += getVerticalScrollBar()->getPixelsSize().getWidth();
			}
			if ( columnData( col ).width != width ) {
				columnData( col ).setWidth( width );
				updateHeaderSize();

				ColumnData& colData = columnData( col );
				if ( colData.widget )
					colData.widget->setPixelsSize( colData.width, getHeaderHeight() );

				onColumnSizeChange( col );
			}
		}
	}
}

Uint32 UIAbstractTableView::onFocus( NodeFocusReason reason ) {
	if ( !Sys::isMobile() )
		UITableCell::startTextInputOnFocus( this );
	return UIAbstractView::onFocus( reason );
}

Uint32 UIAbstractTableView::onFocusLoss() {
	if ( !Sys::isMobile() )
		UITableCell::stopTextInputOnFocusLoss( this );
	return UIAbstractView::onFocusLoss();
}

const Float& UIAbstractTableView::getDragBorderDistance() const {
	return mDragBorderDistance;
}

void UIAbstractTableView::setDragBorderDistance( const Float& dragBorderDistance ) {
	mDensityDefaultMetrics &= ~1;
	mDragBorderDistance = dragBorderDistance;
}

Vector2f UIAbstractTableView::getColumnPosition( const size_t& index ) {
	const auto& col = columnData( index );
	return col.widget ? col.widget->getPixelsPosition() : Vector2f::Zero;
}

int UIAbstractTableView::visibleColumnCount() const {
	if ( !getModel() )
		return 0;
	int count = 0;
	for ( size_t i = 0; i < getModel()->columnCount(); i++ ) {
		if ( columnData( i ).visible )
			count++;
	}
	return count;
}

UIAbstractTableView::ColumnData& UIAbstractTableView::columnData( const size_t& column ) const {
	if ( column >= mColumn.size() )
		mColumn.resize( column + 1 );
	return mColumn[column];
}

bool UIAbstractTableView::isColumnHidden( const size_t& column ) const {
	return !columnData( column ).visible;
}

UITableHeaderColumn* UIAbstractTableView::getHeaderColumn( const size_t& column ) const {
	return column < mColumn.size() ? static_cast<UITableHeaderColumn*>( mColumn[column].widget )
								   : nullptr;
}

void UIAbstractTableView::setColumnHidden( const size_t& column, bool hidden ) {
	if ( columnData( column ).visible != !hidden ) {
		columnData( column ).visible = !hidden;
		scheduleRowHeightUpdate();
		createOrUpdateColumns( false );
		// Header/cell widgets are implementation details; their visibility events are suppressed.
		// Refresh the view's virtual cells and native clients' cached children explicitly.
		notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
	}
}

void UIAbstractTableView::setColumnsHidden( const std::vector<size_t>& columns, bool hidden ) {
	bool changed = false;
	for ( auto col : columns ) {
		changed |= columnData( col ).visible != !hidden;
		columnData( col ).visible = !hidden;
	}
	createOrUpdateColumns( false );
	if ( changed ) {
		scheduleRowHeightUpdate();
		notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
	}
}

void UIAbstractTableView::setColumnReorderingEnabled( bool enabled ) {
	mColumnReorderingEnabled = enabled;
}

bool UIAbstractTableView::isColumnReorderingEnabled() const {
	return mColumnReorderingEnabled;
}

const std::vector<size_t>& UIAbstractTableView::getColumnOrder() const {
	return mColumnOrder;
}

bool UIAbstractTableView::setColumnOrder( std::vector<size_t> order ) {
	if ( !getModel() || order.size() != getModel()->columnCount() )
		return false;
	std::vector<bool> seen( order.size(), false );
	for ( size_t column : order ) {
		if ( column >= order.size() || seen[column] )
			return false;
		seen[column] = true;
	}
	if ( order == mColumnOrder )
		return true;
	mColumnOrder = std::move( order );
	applyColumnOrder();
	if ( mColumnWidthMode == ColumnWidthMode::StretchLast )
		createOrUpdateColumns( false );
	return true;
}

bool UIAbstractTableView::moveColumn( size_t column, size_t position ) {
	if ( position >= mColumnOrder.size() )
		return false;
	auto from = std::find( mColumnOrder.begin(), mColumnOrder.end(), column );
	if ( from == mColumnOrder.end() )
		return false;
	auto to = mColumnOrder.begin() + position;
	if ( from == to )
		return false;
	if ( from < to )
		std::rotate( from, from + 1, to + 1 );
	else
		std::rotate( to, from, from + 1 );
	applyColumnOrder();
	if ( mColumnWidthMode == ColumnWidthMode::StretchLast )
		createOrUpdateColumns( false );
	return true;
}

void UIAbstractTableView::applyColumnOrder() {
	for ( size_t position = 0; position < mColumnOrder.size(); ++position ) {
		auto* header = columnData( mColumnOrder[position] ).widget;
		if ( header )
			header->toPosition( static_cast<Uint32>( position ) );
	}
	mHeader->updateLayout();
	invalidateDraw();
	notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
}

void UIAbstractTableView::reorderColumnAt( size_t column, Float centerX ) {
	auto found = std::find( mColumnOrder.begin(), mColumnOrder.end(), column );
	if ( found == mColumnOrder.end() )
		return;
	const size_t current = static_cast<size_t>( found - mColumnOrder.begin() );
	size_t target = current;
	for ( size_t i = current; i > 0; --i ) {
		const auto& previous = columnData( mColumnOrder[i - 1] );
		if ( !previous.visible || !previous.widget )
			continue;
		const Float midpoint = previous.widget->getPixelsPosition().x + previous.width * 0.5f;
		if ( centerX >= midpoint )
			break;
		target = i - 1;
	}
	if ( target == current ) {
		for ( size_t i = current + 1; i < mColumnOrder.size(); ++i ) {
			const auto& next = columnData( mColumnOrder[i] );
			if ( !next.visible || !next.widget )
				continue;
			const Float midpoint = next.widget->getPixelsPosition().x + next.width * 0.5f;
			if ( centerX <= midpoint )
				break;
			target = i;
		}
	}
	if ( target != current )
		moveColumn( column, target );
}

void UIAbstractTableView::setColumnsVisible( const std::vector<size_t>& columns ) {
	if ( !getModel() )
		return;

	// Check if the columns visible are the same
	if ( !mColumn.empty() && !columns.empty() ) {
		if ( mColumn.size() < 64 ) {
			Uint64 colFlags = 0;
			Uint64 newColFlags = 0;
			for ( size_t i = 0; i < mColumn.size(); ++i ) {
				if ( mColumn[i].visible )
					colFlags |= 1ll << i;
			}

			for ( auto col : columns )
				newColFlags |= 1ll << col;

			if ( colFlags == newColFlags )
				return;
		} else {
			// Should use a dynamic_bitset
			std::vector<bool> colFlags( mColumn.size() );
			std::vector<bool> newColFlags( mColumn.size() );

			for ( size_t i = 0; i < mColumn.size(); ++i )
				colFlags[i] = mColumn[i].visible;

			for ( size_t col : columns )
				newColFlags[col] = true;

			if ( colFlags == newColFlags )
				return;
		}
	}

	for ( size_t i = 0; i < getModel()->columnCount(); i++ )
		columnData( i ).visible = false;

	bool foundMainColumn = false;
	for ( auto col : columns ) {
		columnData( col ).visible = true;
		if ( col == mMainColumn )
			foundMainColumn = true;
	}

	if ( !foundMainColumn && !columns.empty() )
		mMainColumn = columns[0];

	createOrUpdateColumns( true );
	// Unchanged column sets returned above. Like the other column setters, refresh the view's
	// virtual cells and native clients' cached children.
	notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
}

UITableRow* UIAbstractTableView::createRow() {
	mUISceneNode->invalidateStyle( this );
	mUISceneNode->invalidateStyleState( this, true );
	UITableRow* rowWidget = UITableRow::New( mTag + "::row" );
	rowWidget->setParent( this );
	rowWidget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	rowWidget->reloadStyle( true, true, true );
	rowWidget->on( Event::MouseDown, [this]( const Event* event ) {
		if ( !( event->asMouseEvent()->getFlags() & ( EE_BUTTON_LMASK | EE_BUTTON_RMASK ) ) ||
			 !isRowSelection() ||
			 !getUISceneNode()->getEventDispatcher()->justPressTriggered( EE_BUTTON_LMASK |
																		  EE_BUTTON_RMASK ) )
			return;
		auto index = event->getNode()->asType<UITableRow>()->getCurIndex();
		if ( event->asMouseEvent()->getFlags() & EE_BUTTON_RMASK ) {
			bool selectedRow = false;
			for ( const auto& selected : getSelection().indexes() ) {
				if ( selected.row() == index.row() && selected.parent() == index.parent() ) {
					selectedRow = true;
					break;
				}
			}
			if ( !selectedRow )
				getSelection().set( index );
		} else if ( mSelectionKind == SelectionKind::Single &&
					( getInput()->getSanitizedModState() & KeyMod::getDefaultModifier() ) ) {
			getSelection().remove( index );
		} else {
			if ( mSelectionKind == SelectionKind::Multiple &&
				 ( getInput()->getSanitizedModState() & KeyMod::getDefaultModifier() ) ) {
				getSelection().toggle( index );
				// Ctrl+click moves the anchor to the clicked row.
				mSelectionAnchor = mSelectionCursor = index;
			} else if ( mSelectionKind == SelectionKind::Multiple &&
						( getInput()->getSanitizedModState() & KEYMOD_SHIFT ) &&
						!getSelection().isEmpty() ) {
				extendSelectionTo( index );
			} else if ( mSelectionKind == SelectionKind::Multiple ) {
				if ( !getSelection().contains( index ) )
					getSelection().set( index );
			} else {
				getSelection().set( index );
			}
		}
	} );
	rowWidget->on( Event::MouseClick, [this]( const Event* event ) {
		if ( !( event->asMouseEvent()->getFlags() & EE_BUTTON_LMASK ) || !isRowSelection() ||
			 mSingleClickNavigation )
			return;

		auto index = event->getNode()->asType<UITableRow>()->getCurIndex();
		if ( 0 == getInput()->getSanitizedModState() ) {
			getSelection().set( index );
		}
	} );
	onRowCreated( rowWidget );
	return rowWidget;
}

UITableRow* UIAbstractTableView::updateRow( const int& rowIndex, const ModelIndex& index,
											const double& yOffset ) {
	if ( rowIndex >= (int)mRows.size() )
		mRows.resize( rowIndex + 1, nullptr );
	UITableRow* rowWidget = nullptr;
	if ( mRows[rowIndex] == nullptr ) {
		rowWidget = createRow();
		mRows[rowIndex] = rowWidget;
	} else {
		rowWidget = mRows[rowIndex];
	}
	rowWidget->setCurIndex( index );
	rowWidget->setPixelsSize( getContentSize().getWidth(), getRowHeight() );
	rowWidget->setPixelsPosition( { static_cast<Float>( mRowHeaderWidth - mScrollOffset.x ),
									static_cast<Float>( yOffset - mScrollOffset.y ) } );
	if ( isRowSelection() ) {
		if ( getSelection().contains( index ) ) {
			rowWidget->pushState( UIState::StateSelected );
		} else {
			rowWidget->popState( UIState::StateSelected );
		}
	}
	return rowWidget;
}

UITableRow* UIAbstractTableView::getCellRow( const int& rowIndex, const ModelIndex& index,
											 const double& yOffset ) {
	if ( rowIndex < (int)mRows.size() && mRows[rowIndex] != nullptr )
		return mRows[rowIndex];
	return updateRow( rowIndex, index, yOffset );
}

void UIAbstractTableView::onScrollChange() {
	mHeader->setPixelsPosition( mRowHeaderWidth + -mScrollOffset.x, 0 );
}

void UIAbstractTableView::onContentSizeChange() {
	if ( mUpdatingColumnsForScrollbars ) {
		UIScrollableWidget::onContentSizeChange();
		return;
	}

	bool verticalScrollWasVisible = mVScroll->isVisible();
	UIScrollableWidget::onContentSizeChange();
	const bool autoExpandedSingleColumn = mAutoExpandOnSingleColumn && visibleColumnCount() == 1;
	const bool columnsDependOnContentWidth = mColumnWidthMode != ColumnWidthMode::Pixels ||
											 mAutoColumnsWidth || autoExpandedSingleColumn;
	const bool verticalScrollConsumesWidth =
		mVScroll->isVisible() &&
		( mScrollViewType == ScrollViewType::Outside || mVScroll->getAlpha() != 0.f );
	// Visibility can be updated before this callback begins, so comparing only the state before and
	// after the base implementation can miss a stale auto-expanded width.
	const bool autoExpandedColumnIsStale =
		autoExpandedSingleColumn &&
		mAutoExpandedColumnUsesVerticalScroll != verticalScrollConsumesWidth;
	if ( !columnsDependOnContentWidth ||
		 ( verticalScrollWasVisible == mVScroll->isVisible() && !autoExpandedColumnIsStale ) )
		return;

	mUpdatingColumnsForScrollbars = true;
	for ( int iteration = 0; iteration < 2; ++iteration ) {
		bool visibilityUsedForColumns = mVScroll->isVisible();
		createOrUpdateColumns( false );
		UIScrollableWidget::onContentSizeChange();
		if ( visibilityUsedForColumns == mVScroll->isVisible() )
			break;
	}
	mUpdatingColumnsForScrollbars = false;
}

void UIAbstractTableView::bindNavigationClick( UIWidget* widget ) {
	mWidgetsClickCbId[widget].push_back(
		widget->on( Event::MouseDoubleClick, [this]( const Event* event ) {
			auto mouseEvent = static_cast<const MouseEvent*>( event );
			auto cellIdx = mouseEvent->getNode()->asType<UITableCell>()->getCurIndex();
			auto idx = mouseEvent->getNode()->getParent()->asType<UITableRow>()->getCurIndex();
			if ( isEditable() && ( mEditTriggers & EditTrigger::DoubleClicked ) && getModel() &&
				 getModel()->isEditable( cellIdx ) ) {
				beginEditing( cellIdx, mouseEvent->getNode()->asType<UIWidget>() );
			} else if ( ( mouseEvent->getFlags() & EE_BUTTON_LMASK ) &&
						( !mSingleClickNavigation || mPreviewOnClick ) ) {
				onOpenModelIndex( idx, event );
			}
		} ) );

	mWidgetsClickCbId[widget].push_back(
		widget->on( Event::MouseClick, [this]( const Event* event ) {
			auto mouseEvent = static_cast<const MouseEvent*>( event );
			auto idx = mouseEvent->getNode()->getParent()->asType<UITableRow>()->getCurIndex();
			if ( mouseEvent->getFlags() & EE_BUTTON_RMASK ) {
				onOpenMenuModelIndex( idx, event );
			} else if ( ( mouseEvent->getFlags() & EE_BUTTON_LMASK ) && mPreviewOnClick ) {
				onPreviewModelIndex( idx, event );
			} else if ( ( mouseEvent->getFlags() & EE_BUTTON_LMASK ) && mSingleClickNavigation ) {
				onOpenModelIndex( idx, event );
			} else if ( isCellSelection() && ( mouseEvent->getFlags() & EE_BUTTON_LMASK ) ) {
				auto cellIdx = mouseEvent->getNode()->asType<UITableCell>()->getCurIndex();
				if ( getInput()->isControlPressed() ) {
					getSelection().remove( cellIdx );
				} else {
					getSelection().set( cellIdx );
				}
			}
		} ) );
}

UIWidget* UIAbstractTableView::createCell( UIWidget* rowWidget, const ModelIndex& index ) {
	UITableCell* widget = UITableCell::New( mTag + "::cell" );
	return setupCell( widget, rowWidget, index );
}

UIWidget* UIAbstractTableView::setupCell( UITableCell* widget, UIWidget* rowWidget,
										  const ModelIndex& index ) {
	mUISceneNode->invalidateStyle( this );
	mUISceneNode->invalidateStyleState( this, true );
	widget->setParent( rowWidget );
	widget->unsetFlags( UI_AUTO_SIZE );
	widget->setClipType( ClipType::ContentBox );
	widget->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
	widget->setTextAlignment( UIHorizontalAlignment::Start );
	widget->setCurIndex( index );
	bindNavigationClick( widget );

	if ( mSetupCellCb )
		mSetupCellCb( widget );

	return widget;
}

UIWidget* UIAbstractTableView::updateCell( const Vector2<Int64>& posIndex, const ModelIndex& index,
										   const size_t&, const double& yOffset ) {
	if ( posIndex.y >= (int)mWidgets.size() )
		mWidgets.resize( posIndex.y + 1 );
	auto* widget = mWidgets[posIndex.y][posIndex.x];
	if ( !widget ) {
		UIWidget* rowWidget = getCellRow( posIndex.y, index, yOffset );
		widget = createCell( rowWidget, index );
		mWidgets[posIndex.y][posIndex.x] = widget;
		widget->reloadStyle( true, true, true );
	}
	const auto& colData = columnData( index.column() );
	if ( !colData.visible ) {
		widget->setVisible( false, false );
		return widget;
	} else {
		widget->setVisible( true, false );
	}
	widget->setPixelsSize( colData.width, getRowHeight() );
	widget->setPixelsPosition( { getColumnPosition( index.column() ).x, 0 } );
	if ( widget->isType( UI_TYPE_TABLECELL ) ) {
		UITableCell* cell = widget->asType<UITableCell>();
		updateTableCellData( cell, index );

		bool isVisible = false;
		Variant icon( getModel()->data( index, ModelRole::Icon ) );
		if ( icon.is( Variant::Type::Drawable ) && icon.asDrawable() ) {
			isVisible = true;
			cell->setIcon( icon.asDrawable() );
		} else if ( icon.is( Variant::Type::Icon ) && icon.asIcon() ) {
			isVisible = true;
			cell->setIcon( createCellIcon( cell, icon.asIcon() ) );
		}
		if ( cell->hasIcon() )
			cell->getIcon()->setVisible( isVisible );

		cell->updateCell( getModel() );

		if ( mOnUpdateCellCb )
			mOnUpdateCellCb( cell, getModel() );
	}

	if ( isCellSelection() ) {
		if ( getSelection().contains( index ) ) {
			widget->pushState( UIState::StateSelected );
		} else {
			widget->popState( UIState::StateSelected );
		}
	}

	return widget;
}

DrawablePtr UIAbstractTableView::createCellIcon( UITableCell* cell, UIIcon* icon ) const {
	const auto& source = icon->getSource( mIconSize );
	if ( !source )
		return {};
	auto* image = cell->getIcon();
	size_t size = mIconSize;
	if ( !image->getMaxWidthEq().empty() ) {
		// Glyphs match the text's em size; native images may have padding and fill the larger
		// CSS box. FitInside only scales down, so each needs an appropriately sized source.
		size = eemax( size, static_cast<size_t>( source->getDrawableType() == Drawable::GLYPH
													 ? cell->getTextView()->getFontSize()
													 : image->getPixelsSize().getWidth() ) );
	}
	const auto& sizedSource = size == mIconSize ? source : icon->getSource( size );
	if ( !sizedSource )
		return {};
	return cell->getIconInstance( sizedSource );
}

void UIAbstractTableView::updateTableCellData( UITableCell* cell, const ModelIndex& index ) {
	cell->setCurIndex( index );

	if ( getModel()->classModelRoleEnabled() ) {
		bool needsReloadStyle = false;
		Variant cls( getModel()->data( index, ModelRole::Class ) );
		cell->setLoadingState( true );
		if ( cls.isValid() ) {
			const bool isStdStringLike = cls.isStdStringLike();
			std::string convertedClass;
			const std::string_view className =
				isStdStringLike ? cls.asStdStringView()
								: std::string_view{ convertedClass = cls.toString() };
			const bool hasClass = cell->hasClass( className );

			needsReloadStyle =
				cell->getClasses().empty() || cell->getClasses().size() != 1 || !hasClass;

			if ( !hasClass ) {
				if ( cls.is( Variant::Type::StdString ) )
					cell->setClass( cls.asStdString() );
				else if ( cls.is( Variant::Type::StdStringPtr ) )
					cell->setClass( cls.asStdStringPtr() );
				else if ( isStdStringLike )
					cell->setClass( std::string{ className } );
				else
					cell->setClass( std::move( convertedClass ) );
			}
		} else {
			needsReloadStyle = !cell->getClasses().empty();
			cell->resetClass();
		}
		cell->setLoadingState( false );
		// Other rules match the cell now, which can depend on the state of its row: the style has
		// to be loaded again to follow it, not only applied.
		if ( needsReloadStyle )
			cell->reloadStyle();
	}

	if ( getModel()->tooltipModelRoleEnabled() ) {
		Variant tooltip( getModel()->data( index, ModelRole::Tooltip ) );
		if ( tooltip.isValid() )
			consumeVariantText( tooltip,
								[cell]( const auto& text ) { cell->setTooltipText( text ); } );
	}

	Variant txt( getModel()->data( index, ModelRole::Display ) );
	if ( txt.isValid() )
		consumeVariantText( txt, [cell]( const auto& text ) {
			// Cells are updated on every redraw: an unchanged UTF-8 text is not converted.
			if ( cell->getText() != text )
				cell->setText( text );
		} );
}

void UIAbstractTableView::moveSelection( int steps ) {
	if ( !getModel() )
		return;
	auto& model = *this->getModel();
	ModelIndex newIndex;
	if ( !getSelection().isEmpty() ) {
		auto oldIndex = getSelection().first();
		newIndex = model.index( oldIndex.row() + steps, oldIndex.column() );
	} else {
		newIndex = model.index( 0, 0 );
	}
	setSelection( newIndex );
}

void UIAbstractTableView::setSelection( const ModelIndex& index, bool scrollToSelection,
										bool openModelIndexTree ) {
	if ( !getModel() )
		return;
	auto& model = *this->getModel();
	if ( model.isValid( index ) ) {
		if ( openModelIndexTree )
			onOpenMenuModelIndex( index );
		getSelection().set( index );
		if ( scrollToSelection )
			scrollToIndex( index );
	}
}

void UIAbstractTableView::scrollToIndex( const ModelIndex& index ) {
	if ( !getModel() || !getModel()->isValid( index ) )
		return;
	auto rowHeight = getRowHeight();
	scrollToPosition(
		{ { static_cast<Float>( mScrollOffset.x ), getHeaderHeight() + index.row() * rowHeight },
		  { columnData( index.column() ).width, rowHeight } } );
}

const size_t& UIAbstractTableView::getIconSize() const {
	return mIconSize;
}

void UIAbstractTableView::setIconSize( const size_t& iconSize ) {
	mDensityDefaultMetrics &= ~2;
	mIconSize = iconSize;
}

const size_t& UIAbstractTableView::getSortIconSize() const {
	return mSortIconSize;
}

void UIAbstractTableView::setSortIconSize( const size_t& sortIconSize ) {
	mDensityDefaultMetrics &= ~4;
	mSortIconSize = sortIconSize;
}

void UIAbstractTableView::onOpenModelIndex( const ModelIndex& index, const Event* triggerEvent ) {
	ModelEvent event( getModel(), index, this, ModelEventType::Open, triggerEvent );
	sendEvent( &event );
}

void UIAbstractTableView::onPreviewModelIndex( const ModelIndex& index,
											   const Event* triggerEvent ) {
	// With modifiers the click is selecting several items.
	if ( getInput()->getSanitizedModState() != 0 )
		return;
	ModelEvent event( getModel(), index, this, ModelEventType::Preview, triggerEvent );
	sendEvent( &event );
}

void UIAbstractTableView::onOpenMenuModelIndex( const ModelIndex& index,
												const Event* triggerEvent ) {
	ModelEvent event( getModel(), index, this, ModelEventType::OpenMenu, triggerEvent );
	sendEvent( &event );
}

Float UIAbstractTableView::getRowHeaderWidth() const {
	return mRowHeaderWidth;
}

void UIAbstractTableView::setRowHeaderWidth( Float rowHeaderWidth ) {
	if ( mRowHeaderWidth == rowHeaderWidth )
		return;
	mRowHeaderWidth = rowHeaderWidth;
	onScrollChange();
	buildRowHeader();
}

bool UIAbstractTableView::isRowHeaderVisible() const {
	return mRowHeaderWidth > 0;
}

void UIAbstractTableView::setRowHeaderVisible( bool rowHeaderVisible ) {
	setRowHeaderWidth( rowHeaderVisible ? PixelDensity::dpToPx( 30 ) : 0.f );
}

bool UIAbstractTableView::hasOnUpdateCellCb() const {
	return mOnUpdateCellCb != nullptr;
}

void UIAbstractTableView::setOnUpdateCellCb(
	const std::function<void( UITableCell*, Model* )>& onUpdateCellCb ) {
	mOnUpdateCellCb = onUpdateCellCb;
}

bool UIAbstractTableView::hasSetupCellCb() const {
	return mSetupCellCb != nullptr;
}

void UIAbstractTableView::setSetupCellCb(
	const std::function<void( UITableCell* )>& onSetupCellCb ) {
	mSetupCellCb = onSetupCellCb;
}

void UIAbstractTableView::buildRowHeader() {
	if ( mRowHeaderWidth == 0 ) {
		if ( mRowHeader )
			mRowHeader->setVisible( false )->setEnabled( false );
		return;
	}

	if ( mRowHeader == nullptr ) {
		mRowHeader = UILinearLayout::NewWithTag( mTag + "::rowheader", UIOrientation::Vertical );
		mRowHeader->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
		mRowHeader->setParent( this )->setVisible( true )->setEnabled( true );
	}

	mRowHeader->setPaddingPixelsTop( mHeader->getPixelsSize().getHeight() );
	mRowHeader->setPixelsSize( { mRowHeaderWidth, getPixelsSize().getHeight() } );
	mRowHeader->setClipType( ClipType::PaddingBox );

	Uint32 rowsCount = Math::roundUp( mSize.getHeight() / getRowHeight() ) + 1;

	if ( mRowHeader->getChildCount() < rowsCount ) {
		int createCount = rowsCount - mRowHeader->getChildCount();
		for ( int i = 0; i < createCount; i++ ) {
			UIWidget* row = UIPushButton::NewWithTag( mTag + "::rowheader::row" );
			row->setLayoutSizePolicy( SizePolicy::Fixed, SizePolicy::Fixed );
			row->setParent( mRowHeader );
			row->setPixelsSize( mRowHeaderWidth, getRowHeight() );
		}
	}
}

void UIAbstractTableView::updateRowHeader( int realRowIndex, const ModelIndex& index,
										   Float yOffset ) {
	if ( !mRowHeader || mRowHeaderWidth == 0 )
		return;
	Node* child = mRowHeader->getChildAt( realRowIndex );
	if ( !child )
		return;
	UIPushButton* row = child->asType<UIPushButton>();

	row->setPixelsSize( mRowHeaderWidth, getRowHeight() );
	row->setLayoutPixelsMarginTop( eefloor( yOffset ) );

	if ( getModel() )
		row->setText( getModel()->rowName( index.row() ) );
}

void UIAbstractTableView::onRowCreated( UITableRow* row ) {
	RowCreatedEvent rowEvent( this, Event::OnRowCreated, row );
	sendEvent( &rowEvent );
}

void UIAbstractTableView::applySortIndicator( const size_t& colIndex, const SortOrder& sortOrder ) {
	// Clear any indicator left on another column.
	for ( size_t i = 0; i < mColumn.size(); ++i ) {
		if ( i == colIndex || !mColumn[i].widget )
			continue;
		UIImage* other = mColumn[i].widget->getExtraInnerWidget()->asType<UIImage>();
		if ( !other )
			continue;
		other->setForegroundFillEnabled( false );
		other->setDrawable( DrawablePtr{} );
	}

	if ( sortOrder == SortOrder::None || colIndex >= mColumn.size() || !mColumn[colIndex].widget ) {
		mSortIndicatorColumn = -1;
		mSortIndicatorOrder = SortOrder::None;
		return;
	}

	UIPushButton* button = mColumn[colIndex].widget;
	UIImage* image = button->getExtraInnerWidget()->asType<UIImage>();
	if ( !image ) {
		mSortIndicatorColumn = -1;
		mSortIndicatorOrder = SortOrder::None;
		return;
	}

	mSortIndicatorColumn = static_cast<int>( colIndex );
	mSortIndicatorOrder = sortOrder;

	std::string tag = button->getElementTag() + "::arrow";
	image->setElementTag( sortOrder == SortOrder::Ascending ? tag + "-up" : tag + "-down" );
	image->setForegroundFillEnabled( true );
	image->reloadStyle();
	if ( image->getForeground() )
		image->getForeground()->setAlpha( 255 );
	if ( image->getForeground() == nullptr ) {
		DrawablePtr icon = mUISceneNode->findIconDrawable(
			sortOrder == SortOrder::Ascending ? "arrow-down" : "arrow-up", mSortIconSize );
		if ( icon )
			image->setDrawable( std::move( icon ) );
	}
}

void UIAbstractTableView::sortByColumn( const size_t& colIndex, const SortOrder& sortOrder ) {
	Model* model = getModel();
	if ( !model || !model->isSortable() || !model->isColumnSortable( colIndex ) )
		return;

	// Sorting notifies the views, which refresh the header and pick the indicator up from the
	// model's new state.
	model->sort( colIndex, sortOrder );
}

void UIAbstractTableView::onSortColumn( const size_t& colIndex ) {
	Model* model = getModel();
	if ( !model )
		return;
	if ( model->isSortable() && model->isColumnSortable( colIndex ) ) {
		SortOrder sortOrder = model->sortOrder() == SortOrder::Ascending ? SortOrder::Descending
																		 : SortOrder::Ascending;
		applySortIndicator( colIndex, sortOrder );
		model->sort( colIndex, sortOrder );
	}
}

Uint32 UIAbstractTableView::onTextInput( const TextInputEvent& event ) {
	if ( !mRowSearchByName )
		return 0;
	if ( mSearchTextAction )
		removeAction( mSearchTextAction );
	mSearchTextAction =
		Actions::Runnable::New( [this] { resetSearchText(); }, Milliseconds( 750 ) );
	runAction( mSearchTextAction );
	mSearchText += String::trim( String::toLower( event.getText() ) );
	if ( mSearchText.empty() )
		return 1;
	ModelIndex index = findRowWithText( mSearchText );
	if ( index.isValid() ) {
		setSelection( index );
	} else {
		if ( mSearchText.size() >= 2 &&
			 mSearchText[mSearchText.size() - 2] == mSearchText[mSearchText.size() - 1] ) {
			mSearchText.pop_back();
			const Model* model = getModel();
			ModelIndex sel = getSelection().first();
			auto col = model->searchColumn();
			Int64 rowCount = model->rowCount( sel.parent() );
			for ( auto rowNext = sel.row() + 1; rowNext < rowCount; rowNext++ ) {
				ModelIndex next = model->index( rowNext, col, sel.parent() );
				Variant var = model->data( next );
				if ( var.isValid() &&
					 String::startsWith( String::toLower( var.toString() ), mSearchText ) ) {
					setSelection( model->index( next.row(), 0, next.parent() ) );
					return 1;
				}
			}

			ModelIndex fIndex = findRowWithText( mSearchText );
			if ( fIndex.isValid() )
				setSelection( fIndex );
		}
	}
	return 1;
}

void UIAbstractTableView::resetSearchText() {
	if ( mSearchTextAction )
		removeAction( mSearchTextAction );
	mSearchTextAction = nullptr;
	mSearchText = "";
}

bool UIAbstractTableView::tryBeginEditing( KeyBindings::Shortcut fromShortcut ) {
	if ( isEditable() && getSelection().first().isValid() && getModel() &&
		 getModel()->isEditable( getSelection().first() ) &&
		 ( mEditTriggers & EditTrigger::EditKeyPressed ) && !mEditShortcuts.empty() ) {
		fromShortcut = KeyBindings::sanitizeShortcut( fromShortcut );
		for ( const auto& shortcut : mEditShortcuts ) {
			if ( shortcut == fromShortcut ) {
				beginEditing( getSelection().first(), getCellFromIndex( getSelection().first() ) );
				return true;
			}
		}
	}
	return false;
}

Uint32 UIAbstractTableView::onKeyDown( const KeyEvent& event ) {
	if ( tryBeginEditing( KeyBindings::Shortcut{ event.getKeyCode(), event.getMod() } ) )
		return 1;
	return UIAbstractView::onKeyDown( event );
}

bool UIAbstractTableView::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::RowHeight:
			setRowHeight( lengthFromValue( attribute.getValue(), PropertyRelativeTarget::None ) );
			break;
		case PropertyId::IconSize:
			setIconSize(
				(size_t)lengthFromValue( attribute.getValue(), PropertyRelativeTarget::None ) );
			break;
		case PropertyId::SortIconSize:
			setSortIconSize(
				(size_t)lengthFromValue( attribute.getValue(), PropertyRelativeTarget::None ) );
			break;
		case PropertyId::MainColumn:
			setMainColumn( attribute.asInt() );
			break;
		case PropertyId::ColumnWidthMode:
			if ( String::iequals( attribute.getValue(), "stretch-last" ) )
				setColumnWidthMode( ColumnWidthMode::StretchLast );
			else if ( String::iequals( attribute.getValue(), "percentage" ) )
				setColumnWidthMode( ColumnWidthMode::Percentage );
			else
				setColumnWidthMode( ColumnWidthMode::Pixels );
			break;
		case PropertyId::ColumnWidthModeMenu:
			setColumnWidthModeMenuEnabled( attribute.asBool() );
			break;
		case PropertyId::RowHeaderWidth:
			setRowHeaderWidth(
				lengthFromValue( attribute.getValue(), PropertyRelativeTarget::None ) );
			break;
		case PropertyId::TableFlags: {
			Uint32 flags = 0;
			String::splitCb(
				[&flags]( std::string_view token ) {
					if ( String::iequals( token, "default" ) )
						flags |= UITABLE_DEFAULT_FLAGS;
					else if ( String::iequals( token, "headers" ) )
						flags |= TableFlagHeaders;
					else if ( String::iequals( token, "auto-expand" ) )
						flags |= TableFlagAutoExpand;
					else if ( String::iequals( token, "auto-columns" ) )
						flags |= TableFlagAutoColumns;
					else if ( String::iequals( token, "fit-columns" ) )
						flags |= TableFlagFitColumns;
					else if ( String::iequals( token, "single-click" ) )
						flags |= TableFlagSingleClick;
					else if ( String::iequals( token, "row-search" ) )
						flags |= TableFlagRowSearch;
					else if ( String::iequals( token, "row-header" ) )
						flags |= TableFlagRowHeader;
					else if ( String::iequals( token, "rubber-band" ) )
						flags |= TableFlagRubberBandSelection;
					return true;
				},
				attribute.getValue(), "|" );
			setTableFlags( flags );
			break;
		}
		default:
			return UIAbstractView::applyProperty( attribute );
	}

	return true;
}

std::string UIAbstractTableView::getPropertyString( const PropertyDefinition* propertyDef,
													const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::RowHeight:
			return String::fromFloat( getRowHeight(), "px" );
		case PropertyId::IconSize:
			return String::fromFloat( (Float)getIconSize(), "px" );
		case PropertyId::SortIconSize:
			return String::fromFloat( (Float)getSortIconSize(), "px" );
		case PropertyId::MainColumn:
			return String::toString( (Int64)getMainColumn() );
		case PropertyId::ColumnWidthMode:
			if ( mColumnWidthMode == ColumnWidthMode::StretchLast )
				return "stretch-last";
			return mColumnWidthMode == ColumnWidthMode::Percentage ? "percentage" : "pixels";
		case PropertyId::ColumnWidthModeMenu:
			return isColumnWidthModeMenuEnabled() ? "true" : "false";
		case PropertyId::RowHeaderWidth:
			return String::fromFloat( getRowHeaderWidth(), "px" );
		case PropertyId::TableFlags: {
			Uint32 flags = mTableFlags;
			std::string val;
			if ( flags & TableFlagHeaders )
				val += "headers|";
			if ( flags & TableFlagAutoExpand )
				val += "auto-expand|";
			if ( flags & TableFlagAutoColumns )
				val += "auto-columns|";
			if ( flags & TableFlagFitColumns )
				val += "fit-columns|";
			if ( flags & TableFlagSingleClick )
				val += "single-click|";
			if ( flags & TableFlagRowSearch )
				val += "row-search|";
			if ( flags & TableFlagRowHeader )
				val += "row-header|";
			if ( flags & TableFlagExpandersAsIcons )
				val += "expanders-as-icons|";
			if ( flags & TableFlagFocusOnSelection )
				val += "focus-on-selection|";
			if ( flags & TableFlagDisableClipping )
				val += "disable-clipping|";
			if ( flags & TableFlagRubberBandSelection )
				val += "rubber-band|";
			if ( !val.empty() )
				val.pop_back();
			return val;
		}
		default:
			return UIAbstractView::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UIAbstractTableView::getPropertiesImplemented() const {
	auto props = UIAbstractView::getPropertiesImplemented();
	props.insert( props.end(), { PropertyId::RowHeight, PropertyId::IconSize,
								 PropertyId::SortIconSize, PropertyId::MainColumn,
								 PropertyId::ColumnWidthMode, PropertyId::ColumnWidthModeMenu,
								 PropertyId::RowHeaderWidth, PropertyId::TableFlags } );
	return props;
}

bool UIAbstractTableView::getRowSearchByName() const {
	return mRowSearchByName;
}

void UIAbstractTableView::setRowSearchByName( bool rowSearchByName ) {
	mRowSearchByName = rowSearchByName;
}

bool UIAbstractTableView::getAutoColumnsWidth() const {
	return mAutoColumnsWidth;
}

void UIAbstractTableView::setAutoColumnsWidth( bool autoColumnsWidth ) {
	if ( mAutoColumnsWidth != autoColumnsWidth ) {
		mAutoColumnsWidth = autoColumnsWidth;
		if ( mAutoColumnsWidth ) {
			if ( mColumnWidthMode == ColumnWidthMode::StretchLast )
				createOrUpdateColumns( false );
			else
				updateColumnsWidth();
		}
	}
}

const size_t& UIAbstractTableView::getMainColumn() const {
	return mMainColumn;
}

void UIAbstractTableView::setMainColumn( const size_t& mainColumn ) {
	if ( mMainColumn != mainColumn ) {
		mMainColumn = mainColumn;
		createOrUpdateColumns( false );
		notifyAccessibilityEvent( AccessibilityEvent::ChildrenChanged );
	}
}

bool UIAbstractTableView::getSingleClickNavigation() const {
	return mSingleClickNavigation;
}

void UIAbstractTableView::setSingleClickNavigation( bool singleClickNavigation ) {
	if ( singleClickNavigation != mSingleClickNavigation ) {
		mSingleClickNavigation = singleClickNavigation;
		// Rebind the clicks
		for ( const auto& widgetIt : mWidgetsClickCbId ) {
			widgetIt.first->removeEventListener( widgetIt.second );
			bindNavigationClick( widgetIt.first );
		}
	}
}

bool UIAbstractTableView::getFitAllColumnsToWidget() const {
	return mFitAllColumnsToWidget;
}

void UIAbstractTableView::setFitAllColumnsToWidget( bool fitAllColumnsToWidget ) {
	mFitAllColumnsToWidget = fitAllColumnsToWidget;
}

void UIAbstractTableView::recalculateColumnsWidth() {
	createOrUpdateColumns( false );
}

Uint32 UIAbstractTableView::getTableFlags() const {
	return mTableFlags;
}

bool UIAbstractTableView::getFocusOnSelection() const {
	return mTableFlags & TableFlagFocusOnSelection;
}

void UIAbstractTableView::setFocusOnSelection( bool focusOnSelection ) {
	if ( focusOnSelection ) {
		mTableFlags |= TableFlagFocusOnSelection;
	} else {
		mTableFlags &= ~TableFlagFocusOnSelection;
		mFocusSelectionDirty = false;
	}
}

void UIAbstractTableView::setTableFlags( Uint32 flags ) {
	mTableFlags = flags;
	setHeadersVisible( flags & TableFlagHeaders );
	setAutoExpandOnSingleColumn( flags & TableFlagAutoExpand );
	setAutoColumnsWidth( flags & TableFlagAutoColumns );
	setFitAllColumnsToWidget( flags & TableFlagFitColumns );
	setSingleClickNavigation( flags & TableFlagSingleClick );
	setFocusOnSelection( flags & TableFlagFocusOnSelection );
	setRowSearchByName( flags & TableFlagRowSearch );
	setRowHeaderVisible( flags & TableFlagRowHeader );
}

UITableCell* UIAbstractTableView::getCellFromIndex( const ModelIndex& index ) const {
	if ( !index.isValid() )
		return nullptr;
	for ( const auto& row : mWidgets ) {
		for ( const auto& widget : row ) {
			if ( widget.second->isType( UI_TYPE_TABLECELL ) &&
				 widget.second->asType<UITableCell>()->getCurIndex() == index ) {
				return widget.second->asType<UITableCell>();
			}
		}
	}
	return nullptr;
}

}}} // namespace EE::UI::Abstract
