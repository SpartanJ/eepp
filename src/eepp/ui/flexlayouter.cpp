#include <eepp/graphics/text.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/css/stylesheetproperty.hpp>
#include <eepp/ui/flexlayouter.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <eepp/ui/uilayout.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitextnode.hpp>
#include <eepp/ui/uitextspan.hpp>
#include <eepp/ui/uithememanager.hpp>

namespace EE { namespace UI {

namespace {

// Layout runs in the main thread. A pass is the one of the outermost flex container, with the ones
// of the containers nested in it.
Uint64 sPass{ 0 };
Uint32 sPassDepth{ 0 };

struct PassScope {
	PassScope() {
		if ( sPassDepth++ == 0 )
			sPass++;
	}

	~PassScope() { sPassDepth--; }
};

} // namespace

void FlexLayouter::collectFlexItems( SmallVector<FlexItem, 16>& items ) {
	items.clear();

	Node* child = mContainer->getFirstChild();
	while ( child ) {
		if ( !child->isWidget() ) {
			child = child->getNextNode();
			continue;
		}

		UIWidget* widget = child->asType<UIWidget>();

		// Check for visibility:collapse before the isVisible() test,
		// since isVisible() returns false for both hidden and collapse.
		bool isCollapsed = false;
		if ( widget->isType( UI_TYPE_HTML_WIDGET ) ) {
			isCollapsed =
				widget->asType<UIHTMLWidget>()->getVisibility() == CSSVisibility::Collapse;
		} else {
			// Non-HTML widgets (e.g. UITextNode): check via style property
			if ( widget->getUIStyle() ) {
				const auto* visProp = widget->getUIStyle()->getProperty( PropertyId::Visibility );
				if ( visProp )
					isCollapsed = String::iequals( visProp->value(), "collapse" );
			}
		}

		if ( !widget->isVisible() && !isCollapsed ) {
			child = child->getNextNode();
			continue;
		}

		if ( widget->isType( UI_TYPE_TEXTNODE ) ) {
			auto* textNode = widget->asType<UITextNode>();
			if ( textNode && textNode->isWhitespaceOnly() ) {
				child = child->getNextNode();
				continue;
			}
		}

		if ( widget->isType( UI_TYPE_HTML_WIDGET ) ) {
			auto* htmlWidget = widget->asType<UIHTMLWidget>();

			if ( htmlWidget->getDisplay() == CSSDisplay::None || htmlWidget->isOutOfFlow() ) {
				child = child->getNextNode();
				continue;
			}
		}

		FlexItem item;
		item.widget = widget;
		UIHTMLWidget::resolvePercentageSize( widget );
		item.collapsed = isCollapsed;
		readItemStyle( widget, item );

		items.push_back( item );
		child = child->getNextNode();
	}

	// Items with the same order keep their document order, so the sort must be stable. Nearly
	// always all of them have the same one: checking first avoids the buffer a stable sort needs.
	const auto byOrder = []( const FlexItem& a, const FlexItem& b ) { return a.order < b.order; };
	if ( !std::is_sorted( items.begin(), items.end(), byOrder ) )
		std::stable_sort( items.begin(), items.end(), byOrder );
}

FlexLayouter::Axis FlexLayouter::getMainAxis( CSSFlexDirection direction ) const {
	// CSS Flexbox §2/§5.1: row follows the inline axis, so its main-start is the inline-start
	// edge (the right edge in RTL). `reversed` means that the main axis starts at the physical
	// right (row) or bottom (column) edge.
	const bool rtl = mContainer->isRTL();
	switch ( direction ) {
		case CSSFlexDirection::Row:
			return { true, rtl };
		case CSSFlexDirection::RowReverse:
			return { true, !rtl };
		case CSSFlexDirection::Column:
			return { false, false };
		case CSSFlexDirection::ColumnReverse:
			return { false, true };
	}
	return { true, false };
}

FlexLayouter::Axis FlexLayouter::getCrossAxis( CSSFlexDirection direction ) const {
	// wrap-reverse swaps the cross-start and cross-end edges.
	const bool swapped = mWrap == CSSFlexWrap::WrapReverse;
	switch ( direction ) {
		case CSSFlexDirection::Row:
		case CSSFlexDirection::RowReverse:
			return { false, swapped };
		case CSSFlexDirection::Column:
		case CSSFlexDirection::ColumnReverse:
			// Columns use the inline axis as cross axis: cross-start is inline-start.
			return { true, mContainer->isRTL() != swapped };
	}
	return { false, false };
}

void FlexLayouter::assignItemMargins( FlexItem& item, const Rectf& margin, const Axis& mainAxis,
									  const Axis& crossAxis ) const {
	UIWidget* widget = item.widget;
	const bool leftAuto = widget->hasLayoutMarginLeftAuto();
	const bool rightAuto = widget->hasLayoutMarginRightAuto();
	const bool topAuto = widget->hasLayoutMarginTopAuto();
	const bool bottomAuto = widget->hasLayoutMarginBottomAuto();
	if ( mainAxis.horizontal ) {
		item.hasAutoMarginMainStart = mainAxis.reversed ? rightAuto : leftAuto;
		item.hasAutoMarginMainEnd = mainAxis.reversed ? leftAuto : rightAuto;
		item.marginMainStart =
			item.hasAutoMarginMainStart ? 0.f : ( mainAxis.reversed ? margin.Right : margin.Left );
		item.marginMainEnd =
			item.hasAutoMarginMainEnd ? 0.f : ( mainAxis.reversed ? margin.Left : margin.Right );
		item.marginCrossStart = crossAxis.reversed ? margin.Bottom : margin.Top;
		item.marginCrossEnd = crossAxis.reversed ? margin.Top : margin.Bottom;
		item.hasAutoMarginCrossStart = crossAxis.reversed ? bottomAuto : topAuto;
		item.hasAutoMarginCrossEnd = crossAxis.reversed ? topAuto : bottomAuto;
	} else {
		item.hasAutoMarginMainStart = mainAxis.reversed ? bottomAuto : topAuto;
		item.hasAutoMarginMainEnd = mainAxis.reversed ? topAuto : bottomAuto;
		item.marginMainStart =
			item.hasAutoMarginMainStart ? 0.f : ( mainAxis.reversed ? margin.Bottom : margin.Top );
		item.marginMainEnd =
			item.hasAutoMarginMainEnd ? 0.f : ( mainAxis.reversed ? margin.Top : margin.Bottom );
		item.marginCrossStart = crossAxis.reversed ? margin.Right : margin.Left;
		item.marginCrossEnd = crossAxis.reversed ? margin.Left : margin.Right;
		item.hasAutoMarginCrossStart = crossAxis.reversed ? rightAuto : leftAuto;
		item.hasAutoMarginCrossEnd = crossAxis.reversed ? leftAuto : rightAuto;
	}
}

namespace {

static Float getItemBaselineOffset( UIWidget* widget ) {
	if ( widget->isType( UI_TYPE_HTML_WIDGET ) )
		return widget->asType<UIHTMLWidget>()->getBaseline();
	if ( widget->isType( UI_TYPE_TEXTNODE ) )
		return widget->asType<UITextNode>()->getBaseline();
	return 0.f;
}

bool getFontStyleFromAncestor( UIWidget* widget, FontStyleConfig& outConfig ) {
	Node* n = widget;
	while ( n ) {
		if ( n->isType( UI_TYPE_RICHTEXT ) ) {
			outConfig = n->asType<UIRichText>()->getRichText().getFontStyleConfig();
			return outConfig.Font != nullptr;
		}
		n = n->getParent();
	}
	// Fallback: try the scene node's default font
	UISceneNode* sceneNode = widget->getUISceneNode();
	if ( sceneNode ) {
		Font* defaultFont = sceneNode->getUIThemeManager()->getDefaultFont();
		if ( defaultFont ) {
			outConfig = FontStyleConfig();
			outConfig.Font = defaultFont;
			outConfig.CharacterSize = 12;
			return true;
		}
	}
	return false;
}

} // namespace

void FlexLayouter::readContainerStyle( CSSFlexDirection& direction, CSSFlexWrap& wrap,
									   CSSJustifyContent& justify, CSSAlignItems& alignItems,
									   CSSAlignContent& alignContent, Float& columnGap,
									   Float& rowGap ) {
	if ( !mContainer->isType( UI_TYPE_HTML_WIDGET ) )
		return;

	auto* widget = mContainer->asType<UIHTMLWidget>();
	direction = widget->getFlexDirection();
	wrap = widget->getFlexWrap();
	justify = widget->getJustifyContent();
	alignItems = widget->getAlignItems();
	alignContent = widget->getAlignContent();

	columnGap = mContainer->lengthFromValue(
		widget->getColumnGap(), CSS::PropertyRelativeTarget::ContainingBlockWidth, 0.f );
	rowGap = mContainer->lengthFromValue( widget->getRowGap(),
										  CSS::PropertyRelativeTarget::ContainingBlockWidth, 0.f );
}

void FlexLayouter::readItemStyle( UIWidget* child, FlexItem& item ) {
	if ( !child->isType( UI_TYPE_HTML_WIDGET ) )
		return;

	auto* widget = child->asType<UIHTMLWidget>();
	item.flexGrow = widget->getFlexGrow();
	item.flexShrink = widget->getFlexShrink();

	std::string val = widget->getFlexBasis();
	String::toLowerInPlace( val );
	item.flexBasisRaw = val;
	if ( val == "auto" || val == "content" ) {
		item.flexBasisAuto = true;
		item.flexBasisContent = ( val == "content" );
		item.flexBasisValue = 0.f;
		item.flexBasisIsPercentage = false;
	} else {
		item.flexBasisAuto = false;
		item.flexBasisIsPercentage = val.find( '%' ) != std::string::npos;
		if ( item.flexBasisIsPercentage ) {
			// Store the raw percentage factor, resolve later in
			// measureFlexItems against the flex container's inner main size.
			item.flexBasisValue = 0.f;
		} else {
			Axis mainAxis = getMainAxis( mDirection );
			Float resolved = child->lengthFromValue( val, CSS::PropertyRelativeTarget::None, 0.f );
			item.flexBasisValue = mainAxis.horizontal
									  ? child->cssResolvedLengthToBorderBoxWidth( resolved )
									  : child->cssResolvedLengthToBorderBoxHeight( resolved );
		}
	}

	item.alignSelf = widget->getAlignSelf();
	item.order = widget->getOrder();
}

Float FlexLayouter::getItemCrossSize( UIWidget* child, const Axis& crossAxis ) const {
	return crossAxis.horizontal ? child->getPixelsSize().getWidth()
								: child->getPixelsSize().getHeight();
}

static CSSAlignSelf resolveAlignSelf( CSSAlignSelf alignSelf, CSSAlignItems alignItems ) {
	if ( alignSelf == CSSAlignSelf::Auto ) {
		switch ( alignItems ) {
			case CSSAlignItems::FlexStart:
				return CSSAlignSelf::FlexStart;
			case CSSAlignItems::FlexEnd:
				return CSSAlignSelf::FlexEnd;
			case CSSAlignItems::Center:
				return CSSAlignSelf::Center;
			case CSSAlignItems::Baseline:
				return CSSAlignSelf::Baseline;
			case CSSAlignItems::Stretch:
				return CSSAlignSelf::Stretch;
		}
	}
	return alignSelf;
}

UILayouter* FlexLayouter::getItemLayouter( UIWidget* widget ) const {
	if ( !widget->isType( UI_TYPE_HTML_WIDGET ) )
		return nullptr;
	UILayouter* layouter = widget->asType<UIHTMLWidget>()->getLayouter();
	return layouter != this ? layouter : nullptr;
}

bool FlexLayouter::assignsSize( const UIWidget* item, UILayouter::SizeAxis axis ) {
	if ( !item->isType( UI_TYPE_HTML_WIDGET ) )
		return false;
	const Node* parent = item->getParent();
	if ( !parent || !parent->isType( UI_TYPE_HTML_WIDGET ) ||
		 !parent->asConstType<UIHTMLWidget>()->isFlex() )
		return false;
	UILayouter* layouter = const_cast<UIWidget*>( item )->asType<UIHTMLWidget>()->getLayouter();
	return layouter && ( layouter->mAssignedAxes & axis );
}

bool FlexLayouter::getDefiniteSize( UIWidget* widget, bool horizontal, Float& size ) const {
	if ( ( horizontal ? widget->getLayoutWidthPolicy() : widget->getLayoutHeightPolicy() ) !=
		 SizePolicy::Fixed )
		return false;
	if ( widget->getUIStyle() ) {
		const auto* prop = widget->getUIStyle()->getProperty( horizontal ? PropertyId::Width
																		 : PropertyId::Height );
		if ( prop ) {
			size = horizontal ? widget->cssWidthPropertyToBorderBoxWidth( *prop )
							  : widget->cssHeightPropertyToBorderBoxHeight( *prop );
			return true;
		}
	}
	size = horizontal ? widget->getPixelsSize().getWidth() : widget->getPixelsSize().getHeight();
	// A size set from code is the item's own until this container assigns it another one.
	UILayouter* layouter = getItemLayouter( widget );
	const Uint8 axis = horizontal ? UILayouter::AxisWidth : UILayouter::AxisHeight;
	if ( layouter && ( layouter->mAssignedAxes & axis ) ) {
		const Float assigned =
			horizontal ? layouter->mAssignedSize.getWidth() : layouter->mAssignedSize.getHeight();
		if ( assigned == size )
			size = horizontal ? layouter->mOwnSize.getWidth() : layouter->mOwnSize.getHeight();
	}
	return true;
}

bool FlexLayouter::hasNaturalSize( UIWidget* widget, bool horizontal ) const {
	return ( horizontal ? widget->getLayoutWidthPolicy() : widget->getLayoutHeightPolicy() ) ==
			   SizePolicy::Fixed &&
		   !( widget->getUIStyle() && widget->getUIStyle()->getProperty(
										  horizontal ? PropertyId::Width : PropertyId::Height ) );
}

Float FlexLayouter::measureContentHeight( UIWidget* widget, Float width ) {
	UILayouter* layouter = getItemLayouter( widget );
	if ( !layouter )
		return widget->getPixelsSize().getHeight();
	const auto measure = measureItem( widget, AxisWidth, Sizef( width, 0.f ) );
	// Not the height of the box, which its limits already clamp.
	return measure.contentHeight >= 0.f ? measure.contentHeight : measure.size.getHeight();
}

void FlexLayouter::restoreOwnSize( UIWidget* widget ) {
	// A widget without a layouter sizes itself: it takes its size back from the one assigned.
	if ( widget->getLayoutWidthPolicy() == SizePolicy::WrapContent ||
		 widget->getLayoutHeightPolicy() == SizePolicy::WrapContent )
		mContainer->asType<UILayout>()->onAutoSizeChild( widget );
}

Float FlexLayouter::getContentWidth( UIWidget* widget, bool minimum ) {
	UILayouter* layouter = getItemLayouter( widget );
	if ( !layouter ) {
		restoreOwnSize( widget );
		const Float width = widget->getLayoutWidthPolicy() == SizePolicy::Fixed
								? 0.f
								: widget->getMaxIntrinsicWidth();
		return width > 0.f ? width : widget->getPixelsSize().getWidth();
	}
	// A size set from code, with no CSS one, stands for the content: it's its natural size.
	Float natural;
	if ( !minimum && hasNaturalSize( widget, true ) && getDefiniteSize( widget, true, natural ) )
		return natural;
	if ( widget->asType<UIHTMLWidget>()->isReplacedElement() ) {
		// Its width can come from its ratio and height: measure it, and leave it as it was.
		const Uint8 axes = layouter->mAssignedAxes;
		const Sizef assigned( layouter->mAssignedSize );
		const bool indefinite = layouter->mAssignedHeightIndefinite;
		Float height = 0.f;
		const bool hasHeight = getDefiniteSize( widget, false, height );
		layoutItem( widget, hasHeight ? AxisHeight : 0, Sizef( 0.f, height ) );
		const Float width = widget->getPixelsSize().getWidth();
		if ( axes )
			layoutItem( widget, axes, assigned, indefinite );
		return width;
	}
	// The content's own width, whatever the width of its box.
	auto* html = widget->asType<UIHTMLWidget>();
	const SizePolicy policy = html->mWidthPolicy;
	ScopedOp wrapping( [html] { html->mWidthPolicy = SizePolicy::WrapContent; },
					   [html, policy] { html->mWidthPolicy = policy; } );
	return minimum ? layouter->getMinIntrinsicWidth() : layouter->getMaxIntrinsicWidth();
}

void FlexLayouter::layoutItem( UIWidget* widget, Uint8 axes, const Sizef& size,
							   bool indefiniteHeight ) {
	UILayout::countFlexItemLayout();
	const Sizef current( widget->getPixelsSize() );
	Sizef target( axes & AxisWidth ? size.getWidth() : current.getWidth(),
				  axes & AxisHeight ? size.getHeight() : current.getHeight() );
	UILayouter* layouter = getItemLayouter( widget );
	if ( !layouter ) {
		if ( target != current )
			widget->setPixelsSize( target );
		return;
	}
	if ( layouter->isPacking() )
		return;

	auto* html = widget->asType<UIHTMLWidget>();
	bool relayout = html->isLayoutDirty() || layouter->mAssignedAxes != axes;

	// Remember the size of the axes that weren't assigned, or that were set since from outside.
	const Uint8 assigned = layouter->mAssignedAxes;
	if ( !( assigned & AxisWidth ) || current.getWidth() != layouter->mAssignedSize.getWidth() )
		layouter->mOwnSize.setWidth( current.getWidth() );
	if ( !( assigned & AxisHeight ) || current.getHeight() != layouter->mAssignedSize.getHeight() )
		layouter->mOwnSize.setHeight( current.getHeight() );
	layouter->mAssignedAxes = axes;

	// An axis that isn't assigned takes the size of the content.
	const SizePolicy widthPolicy = html->mWidthPolicy;
	const SizePolicy heightPolicy = html->mHeightPolicy;
	ScopedOp policies(
		[&] {
			if ( !( axes & AxisWidth ) )
				html->mWidthPolicy = SizePolicy::WrapContent;
			if ( !( axes & AxisHeight ) )
				html->mHeightPolicy = SizePolicy::WrapContent;
		},
		[&] {
			html->mWidthPolicy = widthPolicy;
			html->mHeightPolicy = heightPolicy;
		} );

	if ( layouter->mAssignedHeightIndefinite != indefiniteHeight ) {
		layouter->mAssignedHeightIndefinite = indefiniteHeight;
		relayout = true;
	}

	if ( target != current ) {
		// The resize alone would already run the layout that follows.
		const bool packing = layouter->mPacking;
		ScopedOp resizing( [&] { layouter->mPacking = true; },
						   [&] { layouter->mPacking = packing; } );
		widget->setPixelsSize( target );
		relayout |= widget->getPixelsSize() != current;
	}
	if ( relayout )
		html->updateLayout();
	layouter->mAssignedSize = widget->getPixelsSize();
	layouter->mAssignedContentHeight = layouter->mContentHeight;
}

UILayouter::FlexMeasures::Measure FlexLayouter::measureItem( UIWidget* widget, Uint8 axes,
															 const Sizef& size ) {
	UILayouter* layouter = getItemLayouter( widget );
	const Sizef assigned( axes & AxisWidth ? size.getWidth() : 0.f,
						  axes & AxisHeight ? size.getHeight() : 0.f );
	if ( layouter && layouter->mFlexMeasures && layouter->mFlexMeasures->pass == sPass &&
		 !widget->asType<UIHTMLWidget>()->isLayoutDirty() ) {
		const auto& measures = *layouter->mFlexMeasures;
		const Uint32 count = eemin<Uint32>( measures.count, eeARRAY_SIZE( measures.measures ) );
		for ( Uint32 i = 0; i < count; i++ )
			if ( measures.measures[i].axes == axes && measures.measures[i].assigned == assigned )
				return measures.measures[i];
	}

	layoutItem( widget, axes, size );
	FlexMeasures::Measure measure;
	measure.assigned = assigned;
	measure.size = widget->getPixelsSize();
	measure.axes = axes;
	if ( !layouter )
		return measure;
	measure.contentHeight = layouter->mContentHeight;
	if ( layouter->isPacking() )
		return measure;
	if ( !layouter->mFlexMeasures )
		layouter->mFlexMeasures = std::make_unique<FlexMeasures>();
	auto& measures = *layouter->mFlexMeasures;
	if ( measures.pass != sPass ) {
		measures.pass = sPass;
		measures.count = 0;
	}
	measures.measures[measures.count++ % eeARRAY_SIZE( measures.measures )] = measure;
	return measure;
}

Rectf FlexLayouter::resolveItemMargins( UIWidget* widget ) const {
	Rectf margin = widget->getLayoutPixelsMargin();

	// CSS §4.2: Percentage margins on flex items always resolve against
	// the flex container's inline size (width in horizontal writing mode).
	// The widget system may resolve top/bottom percentage margins against
	// the parent's height (ContainingBlockHeight), which is wrong for flex.
	// Re-resolve any percentage margins against the flex container's content width.
	if ( widget->getUIStyle() ) {
		const std::pair<PropertyId, Float*> sides[] = {
			{ PropertyId::MarginTop, &margin.Top },
			{ PropertyId::MarginRight, &margin.Right },
			{ PropertyId::MarginBottom, &margin.Bottom },
			{ PropertyId::MarginLeft, &margin.Left },
		};
		const Rectf padding = mContainer->getPixelsContentOffset();
		const Float width =
			eemax( 0.f, mContainer->getPixelsSize().getWidth() - padding.Left - padding.Right );
		for ( const auto& [id, side] : sides ) {
			const StyleSheetProperty* prop = widget->getBoxEdgeProperty( id );
			if ( prop && StyleSheetLength::isPercentage( prop->value() ) )
				*side = width * StyleSheetLength::fromString( prop->value() ).getValue() / 100.f;
		}
	}
	return margin;
}

static bool scrollsItsOverflow( UIWidget* widget ) {
	if ( !widget->getUIStyle() )
		return false;
	const auto* overflow = widget->getUIStyle()->getProperty( PropertyId::Overflow );
	return overflow && !String::iequals( overflow->asString(), "visible" );
}

void FlexLayouter::readItemLimits( FlexItem& item, bool horizontal, Float& minSize, Float& maxSize,
								   bool& hasMin ) const {
	minSize = 0.f;
	maxSize = std::numeric_limits<Float>::max();
	hasMin = false;
	if ( !item.widget->getUIStyle() )
		return;
	const auto* minProp = item.widget->getUIStyle()->getProperty(
		horizontal ? PropertyId::MinWidth : PropertyId::MinHeight );
	const auto* maxProp = item.widget->getUIStyle()->getProperty(
		horizontal ? PropertyId::MaxWidth : PropertyId::MaxHeight );
	const auto resolve = [&]( const StyleSheetProperty& prop ) {
		return horizontal ? item.widget->cssWidthPropertyToBorderBoxWidth( prop )
						  : item.widget->cssHeightPropertyToBorderBoxHeight( prop );
	};
	if ( minProp && !minProp->value().empty() && !String::iequals( minProp->value(), "auto" ) ) {
		// An explicit minimum replaces the automatic content minimum. In particular, min-width: 0
		// must permit a flex item to shrink below the min-content width of an image or other
		// descendant.
		minSize = resolve( *minProp );
		hasMin = true;
	}
	if ( maxProp && !maxProp->value().empty() && !String::iequals( maxProp->value(), "none" ) )
		maxSize = resolve( *maxProp );
}

static Float clampSize( Float size, Float minSize, Float maxSize ) {
	return eemax( minSize, eemin( size, maxSize ) );
}

Float FlexLayouter::getReplacedContentSize( const FlexItem& item, const Axis& mainAxis ) {
	// The size from its ratio where the other one is definite, or stretched to one, and its natural
	// size otherwise.
	const bool definite = item.definiteCross ||
						  ( item.stretches && item.crossResolved && mWrap == CSSFlexWrap::NoWrap );
	const Sizef size =
		measureItem( item.widget, definite ? ( mainAxis.horizontal ? AxisHeight : AxisWidth ) : 0,
					 Sizef( item.crossSize, item.crossSize ) )
			.size;
	return mainAxis.horizontal ? size.getWidth() : size.getHeight();
}

static bool isReplacedItem( UIWidget* widget ) {
	return widget->isType( UI_TYPE_HTML_WIDGET ) &&
		   widget->asType<UIHTMLWidget>()->isReplacedElement();
}

void FlexLayouter::resolveAutoMinimum( FlexItem& item, const Axis& mainAxis ) {
	// CSS Flexbox §4.5: a flex item doesn't shrink below its content, nor below the size it asks
	// for when that one is smaller.
	item.autoMinimumPending = false;
	Float content;
	if ( item.widget->isType( UI_TYPE_TEXTNODE ) ) {
		// Text wraps to any width, and the cross size grows to fit it.
		content = mainAxis.horizontal ? 0.f : item.widget->getPixelsSize().getHeight();
	} else if ( isReplacedItem( item.widget ) ) {
		content = getReplacedContentSize( item, mainAxis );
	} else if ( mainAxis.horizontal ) {
		content = getContentWidth( item.widget, true );
	} else {
		content = measureContentHeight( item.widget, item.crossSize );
	}
	if ( item.definiteMain )
		content = eemin( content, item.mainProperty );
	item.minMainSize = eemax( item.minMainSize, eemin( content, item.maxMainSize ) );
}

void FlexLayouter::measureFlexItems( const Axis& mainAxis, const Axis& crossAxis,
									 const Float containerMainSize, const Float containerCrossSize,
									 bool indefiniteMainSize, bool indefiniteCrossSize ) {
	for ( auto& item : mItems ) {
		UIWidget* widget = item.widget;
		assignItemMargins( item, resolveItemMargins( widget ), mainAxis, crossAxis );

		// Zero out cross-axis auto margins since they absorb free space during
		// cross-axis alignment and should not contribute to line cross sizing.
		if ( item.hasAutoMarginCrossStart )
			item.marginCrossStart = 0.f;
		if ( item.hasAutoMarginCrossEnd )
			item.marginCrossEnd = 0.f;

		// Collapsed items keep their cross size, and nothing of the main one.
		if ( item.collapsed ) {
			if ( !getDefiniteSize( widget, crossAxis.horizontal, item.savedCrossSize ) ) {
				if ( mainAxis.horizontal )
					layoutItem( widget, AxisWidth, Sizef( getContentWidth( widget, false ), 0.f ) );
				item.savedCrossSize = crossAxis.horizontal ? getContentWidth( widget, false )
														   : widget->getPixelsSize().getHeight();
			}
			item.targetMainSize = item.hypotheticalMainSize = 0.f;
			item.minMainSize = item.maxMainSize = 0.f;
			item.flexGrow = item.flexShrink = 0.f;
			item.marginMainStart = item.marginMainEnd = 0.f;
			continue;
		}

		bool hasMinMain = false;
		bool hasMinCross = false;
		readItemLimits( item, mainAxis.horizontal, item.minMainSize, item.maxMainSize, hasMinMain );
		readItemLimits( item, crossAxis.horizontal, item.minCrossSize, item.maxCrossSize,
						hasMinCross );

		// For text node flex items, measure text content to determine intrinsic size.
		// CSS Flexbox §4: text nodes inside a flex container become anonymous flex items
		// whose main size is based on their text content.
		if ( widget->isType( UI_TYPE_TEXTNODE ) ) {
			auto* textNode = widget->asType<UITextNode>();
			FontStyleConfig fontConfig;
			Float textWidth = 0.f;
			Float textHeight = 0.f;
			if ( !textNode->getText().empty() &&
				 getFontStyleFromAncestor( mContainer, fontConfig ) ) {
				textWidth = Text::getTextWidth( textNode->getText(), fontConfig );
				textHeight = (Float)fontConfig.Font->getFontHeight( fontConfig.CharacterSize );
			}
			if ( mainAxis.horizontal ) {
				item.targetMainSize = textWidth;
				item.crossSize = textHeight;
				widget->setInternalPixelsHeight( textHeight );
			} else {
				item.crossSize =
					indefiniteCrossSize ? textWidth : eemin( textWidth, containerCrossSize );
				widget->setInternalPixelsWidth( item.crossSize );
				item.targetMainSize = measureTextNodeHeight( textNode, item.crossSize );
				widget->setInternalPixelsHeight( item.targetMainSize );
				item.minMainSize = item.targetMainSize;
			}
			item.hypotheticalMainSize = item.targetMainSize;
			continue;
		}

		if ( !getItemLayouter( widget ) )
			restoreOwnSize( widget );

		item.definiteMain = getDefiniteSize( widget, mainAxis.horizontal, item.mainProperty );
		if ( item.definiteMain )
			item.mainProperty = eemin( item.mainProperty, item.maxMainSize );

		// The cross size comes first where it is known, as the content depends on it.
		const bool stretches =
			resolveAlignSelf( item.alignSelf, mAlignItems ) == CSSAlignSelf::Stretch &&
			!item.hasAutoMarginCrossStart && !item.hasAutoMarginCrossEnd;
		const Float availableCross =
			eemax( 0.f, containerCrossSize - item.marginCrossStart - item.marginCrossEnd );
		item.definiteCross = getDefiniteSize( widget, crossAxis.horizontal, item.crossSize );
		item.stretches = stretches && !item.definiteCross;
		item.crossResolved = item.definiteCross;
		if ( !item.definiteCross ) {
			if ( item.stretches && mWrap == CSSFlexWrap::NoWrap && !indefiniteCrossSize ) {
				item.crossSize = availableCross;
				item.crossResolved = true;
			} else if ( crossAxis.horizontal ) {
				item.crossSize = getContentWidth( widget, false );
				if ( !indefiniteCrossSize && item.crossSize > availableCross )
					item.crossSize = eemin(
						item.crossSize, eemax( getContentWidth( widget, true ), availableCross ) );
				item.crossResolved = true;
			}
		}
		if ( item.crossResolved )
			item.crossSize = clampSize( item.crossSize, item.minCrossSize, item.maxCrossSize );

		// CSS Flexbox §9.2: the flex base size. A percentage basis resolves against the container's
		// inner main size, and is the content's when that one is indefinite.
		const Rectf edges = widget->getPixelsContentOffset();
		item.edgesMain = mainAxis.horizontal ? edges.Left + edges.Right : edges.Top + edges.Bottom;
		bool contentBased = false;
		if ( !item.flexBasisAuto && !( item.flexBasisIsPercentage && indefiniteMainSize ) ) {
			Float basis = item.flexBasisValue;
			if ( item.flexBasisIsPercentage ) {
				basis = containerMainSize *
						StyleSheetLength::fromString( item.flexBasisRaw ).getValue() / 100.f;
				basis = mainAxis.horizontal ? widget->cssResolvedLengthToBorderBoxWidth( basis )
											: widget->cssResolvedLengthToBorderBoxHeight( basis );
			}
			item.targetMainSize = basis;
		} else if ( item.flexBasisAuto && !item.flexBasisContent &&
					getDefiniteSize( widget, mainAxis.horizontal, item.targetMainSize ) ) {
		} else {
			contentBased = true;
			if ( isReplacedItem( widget ) &&
				 ( !hasNaturalSize( widget, mainAxis.horizontal ) ||
				   !getDefiniteSize( widget, mainAxis.horizontal, item.targetMainSize ) ) ) {
				item.targetMainSize = getReplacedContentSize( item, mainAxis );
			} else if ( mainAxis.horizontal ) {
				item.targetMainSize = getContentWidth( widget, false );
			} else if ( !hasNaturalSize( widget, false ) ||
						!getDefiniteSize( widget, false, item.targetMainSize ) ) {
				item.targetMainSize = measureContentHeight( widget, item.crossSize );
			}
		}
		item.targetMainSize = eemax( item.targetMainSize, item.edgesMain );
		item.minMainSize = eemax( item.minMainSize, item.edgesMain );
		item.minCrossSize =
			eemax( item.minCrossSize,
				   crossAxis.horizontal ? edges.Left + edges.Right : edges.Top + edges.Bottom );

		if ( !hasMinMain && !scrollsItsOverflow( widget ) ) {
			// Only a size below the one the item asks for can reach the automatic minimum: it is
			// measured then, as it can need a layout of the content.
			item.autoMinimumPending = true;
			if ( !contentBased && !item.flexBasisAuto )
				resolveAutoMinimum( item, mainAxis );
		}
		item.hypotheticalMainSize =
			clampSize( item.targetMainSize, item.minMainSize, item.maxMainSize );
	}
}

void FlexLayouter::generateFlexLines( SmallVector<FlexLayouter::FlexLine, 8>& lines,
									  const Float containerMainSize, const Float mainGap ) {
	lines.clear();

	// CSS Flexbox §9.3: items are collected in order until the next one doesn't fit, and a line
	// has at least one.
	Float usedMain = 0.f;
	for ( size_t i = 0; i < mItems.size(); i++ ) {
		const auto& item = mItems[i];
		const Float outer = item.hypotheticalMainSize + item.marginMainStart + item.marginMainEnd;
		const bool breaks = !lines.empty() && mWrap != CSSFlexWrap::NoWrap &&
							usedMain + mainGap + outer > containerMainSize + 0.01f;
		if ( lines.empty() || breaks ) {
			lines.push_back( FlexLine() );
			usedMain = outer;
		} else {
			usedMain += mainGap + outer;
		}
		lines.back().itemIndices.push_back( i );
	}
}

void FlexLayouter::resolveFlexibleLengths( FlexLine& line, const Float containerMainSize,
										   const Axis& mainAxis, const Float mainGap ) {
	if ( line.itemIndices.empty() )
		return;

	// CSS Flexbox §9.7.
	const Float totalGaps = (Float)( line.itemIndices.size() - 1 ) * mainGap;
	Float hypotheticalSum = totalGaps;
	for ( size_t idx : line.itemIndices ) {
		const auto& item = mItems[idx];
		hypotheticalSum += item.hypotheticalMainSize + item.marginMainStart + item.marginMainEnd;
	}
	const bool grows = hypotheticalSum < containerMainSize;

	SmallVector<Float, 16> baseSizes;
	for ( size_t idx : line.itemIndices ) {
		auto& item = mItems[idx];
		baseSizes.push_back( item.targetMainSize );
		const Float factor = grows ? item.flexGrow : item.flexShrink;
		item.frozen = factor <= 0.f || ( grows ? item.targetMainSize > item.hypotheticalMainSize
											   : item.targetMainSize < item.hypotheticalMainSize );
		if ( item.frozen )
			item.targetMainSize = item.hypotheticalMainSize;
	}

	Float initialFree = 0.f;
	// Every round freezes at least one item.
	for ( size_t round = 0; round <= line.itemIndices.size(); round++ ) {
		Float used = totalGaps;
		Float factors = 0.f;
		Float scaledFactors = 0.f;
		bool anyFlexible = false;
		for ( size_t i = 0; i < line.itemIndices.size(); i++ ) {
			const auto& item = mItems[line.itemIndices[i]];
			used += ( item.frozen ? item.targetMainSize : baseSizes[i] ) + item.marginMainStart +
					item.marginMainEnd;
			if ( item.frozen )
				continue;
			anyFlexible = true;
			factors += grows ? item.flexGrow : item.flexShrink;
			scaledFactors += item.flexShrink * eemax( 0.f, baseSizes[i] - item.edgesMain );
		}
		if ( round == 0 )
			initialFree = containerMainSize - used;
		if ( !anyFlexible )
			break;

		// Factors that sum less than one take only that fraction of the space.
		Float free = containerMainSize - used;
		if ( factors < 1.f && eeabs( initialFree * factors ) < eeabs( free ) )
			free = initialFree * factors;

		Float violation = 0.f;
		for ( size_t i = 0; i < line.itemIndices.size(); i++ ) {
			auto& item = mItems[line.itemIndices[i]];
			if ( item.frozen )
				continue;
			Float size = baseSizes[i];
			if ( grows && free > 0.f )
				size += free * item.flexGrow / factors;
			else if ( !grows && free < 0.f && scaledFactors > 0.f )
				size += free * item.flexShrink * eemax( 0.f, baseSizes[i] - item.edgesMain ) /
						scaledFactors;
			if ( size < baseSizes[i] && item.autoMinimumPending )
				resolveAutoMinimum( item, mainAxis );
			item.targetMainSize = clampSize( size, item.minMainSize, item.maxMainSize );
			item.violation = item.targetMainSize - size;
			violation += item.violation;
		}

		for ( size_t idx : line.itemIndices ) {
			auto& item = mItems[idx];
			if ( !item.frozen &&
				 ( violation == 0.f || ( violation > 0.f && item.violation > 0.f ) ||
				   ( violation < 0.f && item.violation < 0.f ) ) )
				item.frozen = true;
		}
	}
}

void FlexLayouter::alignMainAxis( FlexLine& line, const Float containerMainSize,
								  const Axis& mainAxis, const Float mainGap ) {
	if ( line.itemIndices.empty() )
		return;

	const Float itemCount = (Float)line.itemIndices.size();
	Float free = containerMainSize - ( itemCount - 1.f ) * mainGap;
	Float autoMargins = 0.f;
	for ( size_t idx : line.itemIndices ) {
		const auto& item = mItems[idx];
		free -= item.targetMainSize + item.marginMainStart + item.marginMainEnd;
		autoMargins +=
			( item.hasAutoMarginMainStart ? 1.f : 0.f ) + ( item.hasAutoMarginMainEnd ? 1.f : 0.f );
	}

	// CSS Flexbox §8.1: Before justify-content, positive free space on the main axis is shared
	// equally by the auto margins.
	Float autoMargin = 0.f;
	if ( free > 0.f && autoMargins > 0.f ) {
		autoMargin = free / autoMargins;
		free = 0.f;
	}

	// Remaining free space is distributed by justify-content. Only start, center and end let the
	// items overflow the start edge.
	Float pos = 0.f;
	Float spacing = mainGap;
	const Float distributed = eemax( 0.f, free );
	// Without space to share, space-around and space-evenly keep the physical start edge visible.
	const Float overflowPos = mainAxis.reversed ? free : 0.f;
	switch ( mJustify ) {
		case CSSJustifyContent::FlexEnd:
			pos = free;
			break;
		case CSSJustifyContent::Center:
			pos = free * 0.5f;
			break;
		case CSSJustifyContent::SpaceBetween:
			if ( itemCount > 1.f )
				spacing += distributed / ( itemCount - 1.f );
			break;
		case CSSJustifyContent::SpaceAround:
			spacing += distributed / itemCount;
			pos = free < 0.f ? overflowPos : distributed / itemCount * 0.5f;
			break;
		case CSSJustifyContent::SpaceEvenly:
			spacing += distributed / ( itemCount + 1.f );
			pos = free < 0.f ? overflowPos : distributed / ( itemCount + 1.f );
			break;
		case CSSJustifyContent::FlexStart:
		default:
			break;
	}

	for ( size_t idx : line.itemIndices ) {
		auto& item = mItems[idx];
		pos += item.marginMainStart + ( item.hasAutoMarginMainStart ? autoMargin : 0.f );
		item.mainPos = pos;
		pos += item.targetMainSize + item.marginMainEnd +
			   ( item.hasAutoMarginMainEnd ? autoMargin : 0.f ) + spacing;
	}
}

Float FlexLayouter::measureTextNodeHeight( UITextNode* textNode, Float width ) {
	FontStyleConfig fontConfig;
	if ( textNode->getText().empty() || !getFontStyleFromAncestor( mContainer, fontConfig ) )
		return 0.f;
	Text* flexText = textNode->getFlexText();
	flexText->setStyleConfig( fontConfig );
	flexText->setString( textNode->getText() );
	flexText->setLineWrapMode( LineWrapMode::Word );
	flexText->setMaxWrapWidth( width > 0.f ? width : 10000.f );
	const Float height = flexText->getTextHeight();
	return height > 0.f ? height
						: (Float)fontConfig.Font->getFontHeight( fontConfig.CharacterSize );
}

void FlexLayouter::resolveCrossSizes( FlexLine& line, const Axis& crossAxis,
									  const Axis& mainAxis ) {
	Float maxCross = 0.f;
	Float maxBaselineAscent = 0.f;
	Float maxBaselineDescent = 0.f;
	for ( size_t idx : line.itemIndices ) {
		auto& item = mItems[idx];
		if ( item.collapsed ) {
			item.crossSize = item.savedCrossSize;
		} else if ( item.widget->isType( UI_TYPE_TEXTNODE ) ) {
			// For text nodes (anonymous flex items), the wrapped text height at the resolved main
			// size is the cross size of a row.
			if ( mainAxis.horizontal ) {
				item.widget->setInternalPixelsWidth( item.targetMainSize );
				item.crossSize =
					measureTextNodeHeight( item.widget->asType<UITextNode>(), item.targetMainSize );
				item.widget->setInternalPixelsHeight( item.crossSize );
			}
		} else if ( !item.crossResolved ) {
			// The height of an item of a row, at its final width.
			item.crossSize =
				clampSize( measureItem( item.widget, AxisWidth, Sizef( item.targetMainSize, 0.f ) )
							   .size.getHeight(),
						   item.minCrossSize, item.maxCrossSize );
		} else if ( !crossAxis.horizontal &&
					resolveAlignSelf( item.alignSelf, mAlignItems ) == CSSAlignSelf::Baseline ) {
			layoutItem( item.widget, AxisWidth | AxisHeight,
						Sizef( item.targetMainSize, item.crossSize ) );
		}
		if ( crossAxis.horizontal && !item.collapsed && !item.definiteCross &&
			 !( item.stretches && mWrap == CSSFlexWrap::NoWrap ) &&
			 isReplacedItem( item.widget ) ) {
			// The width of an image in a column comes from its ratio, at its final height.
			item.crossSize =
				clampSize( measureItem( item.widget, AxisHeight, Sizef( 0.f, item.targetMainSize ) )
							   .size.getWidth(),
						   item.minCrossSize, item.maxCrossSize );
		}
		item.outerCrossSize = item.crossSize + item.marginCrossStart + item.marginCrossEnd;

		// Baseline alignment only meaningful when cross axis is vertical
		if ( !crossAxis.horizontal && !item.hasAutoMarginCrossStart &&
			 !item.hasAutoMarginCrossEnd &&
			 resolveAlignSelf( item.alignSelf, mAlignItems ) == CSSAlignSelf::Baseline ) {
			const Float ascent = getItemBaselineOffset( item.widget ) + item.marginCrossStart;
			maxBaselineAscent = eemax( maxBaselineAscent, ascent );
			maxBaselineDescent = eemax( maxBaselineDescent, item.outerCrossSize - ascent );
		} else {
			maxCross = eemax( maxCross, item.outerCrossSize );
		}
	}
	line.baseline = maxBaselineAscent;
	line.crossSize = eemax( maxCross, maxBaselineAscent + maxBaselineDescent );
}

void FlexLayouter::alignCrossAxis( SmallVector<FlexLine, 8>& lines, const Axis& crossAxis,
								   const Float containerCrossSize, const Float crossGap ) {
	if ( lines.empty() )
		return;

	const Float lineCount = (Float)lines.size();
	Float pos = 0.f;
	Float spacing = crossGap;
	Float addPerLine = 0.f;

	if ( mWrap == CSSFlexWrap::NoWrap ) {
		// The line of a single-line container is as large as the container.
		lines[0].crossSize = containerCrossSize;
	} else {
		Float free = containerCrossSize - ( lineCount - 1.f ) * crossGap;
		for ( const auto& line : lines )
			free -= line.crossSize;
		const Float distributed = eemax( 0.f, free );
		// Same as in the main axis.
		const Float overflowPos = crossAxis.reversed ? free : 0.f;
		switch ( mAlignContent ) {
			case CSSAlignContent::FlexEnd:
				pos = free;
				break;
			case CSSAlignContent::Center:
				pos = free * 0.5f;
				break;
			case CSSAlignContent::SpaceBetween:
				if ( lineCount > 1.f )
					spacing += distributed / ( lineCount - 1.f );
				break;
			case CSSAlignContent::SpaceAround:
				spacing += distributed / lineCount;
				pos = free < 0.f ? overflowPos : distributed / lineCount * 0.5f;
				break;
			case CSSAlignContent::SpaceEvenly:
				spacing += distributed / ( lineCount + 1.f );
				pos = free < 0.f ? overflowPos : distributed / ( lineCount + 1.f );
				break;
			case CSSAlignContent::Stretch:
				addPerLine = distributed / lineCount;
				break;
			case CSSAlignContent::FlexStart:
			default:
				break;
		}
	}

	for ( auto& line : lines ) {
		line.crossPos = pos;
		line.crossSize += addPerLine;

		for ( size_t idx : line.itemIndices ) {
			auto& item = mItems[idx];
			const Float free = line.crossSize - item.outerCrossSize;
			item.crossPos = pos + item.marginCrossStart;

			// Cross-axis auto margins (§8.1): absorb free space before align-self.
			if ( item.hasAutoMarginCrossStart || item.hasAutoMarginCrossEnd ) {
				if ( item.hasAutoMarginCrossStart && free > 0.f )
					item.crossPos += item.hasAutoMarginCrossEnd ? free * 0.5f : free;
				continue;
			}

			switch ( resolveAlignSelf( item.alignSelf, mAlignItems ) ) {
				case CSSAlignSelf::FlexEnd:
					item.crossPos += free;
					break;
				case CSSAlignSelf::Center:
					item.crossPos += free * 0.5f;
					break;
				case CSSAlignSelf::Stretch:
					if ( item.stretches ) {
						item.crossSize =
							clampSize( line.crossSize - item.marginCrossStart - item.marginCrossEnd,
									   item.minCrossSize, item.maxCrossSize );
						item.crossResolved = true;
					}
					break;
				case CSSAlignSelf::Baseline:
					if ( line.baseline > 0.f )
						item.crossPos += line.baseline - item.marginCrossStart -
										 getItemBaselineOffset( item.widget );
					break;
				default:
					break;
			}
		}

		pos += line.crossSize + spacing;
	}
}

void FlexLayouter::applyLayout( const Axis& mainAxis, const Axis& crossAxis,
								const Rectf& containerPadding, const Sizef& containerSize,
								bool indefiniteMainSize ) {
	// Axis positions are relative to their start edge. A reversed axis starts at the physical
	// right/bottom edge (row-reverse, column-reverse, a row in RTL, the cross axis of a column
	// in RTL, or the one of wrap-reverse), so its items are placed from that edge.
	const auto place = [&]( bool horizontal, bool reversed, Float pos, Float size ) {
		if ( horizontal )
			return reversed ? containerSize.getWidth() - containerPadding.Right - pos - size
							: containerPadding.Left + pos;
		return reversed ? containerSize.getHeight() - containerPadding.Bottom - pos - size
						: containerPadding.Top + pos;
	};

	for ( auto& item : mItems ) {
		// Collapsed items are positioned, but take no space.
		const Float mainSize = item.collapsed ? 0.f : item.targetMainSize;
		const Float crossSize = item.collapsed ? 0.f : item.crossSize;
		const Float main = place( mainAxis.horizontal, mainAxis.reversed, item.mainPos, mainSize );
		const Float cross =
			place( crossAxis.horizontal, crossAxis.reversed, item.crossPos, crossSize );
		item.widget->setPixelsPosition( mainAxis.horizontal ? main : cross,
										mainAxis.horizontal ? cross : main );
		const Sizef size( mainAxis.horizontal ? mainSize : crossSize,
						  mainAxis.horizontal ? crossSize : mainSize );
		if ( item.widget->isType( UI_TYPE_TEXTNODE ) )
			item.widget->setPixelsSize( size );
		else
			layoutItem( item.widget, item.crossResolved ? AxisWidth | AxisHeight : (Uint8)AxisWidth,
						size, !mainAxis.horizontal && indefiniteMainSize && !item.definiteMain );
	}
}

void FlexLayouter::updateLayout() {
	if ( !mContainer->isType( UI_TYPE_HTML_WIDGET ) )
		return;

	auto* widget = mContainer->asType<UIHTMLWidget>();
	if ( widget->isInline() || mPacking )
		return;

	RichText* richText = widget->isType( UI_TYPE_RICHTEXT )
							 ? widget->asType<UIRichText>()->getRichTextPtr()
							 : nullptr;
	bool preserveFloatConstrainedBFCWidth =
		widget->establishesBlockFormattingContext() &&
		widget->getLayoutWidthPolicy() == SizePolicy::MatchParent && richText != nullptr &&
		!richText->getExternalFloatExclusions().empty();

	PassScope pass;
	mPacking = true;

	mContainer->beginAttributesTransaction();

	{
		auto* parent = mContainer->getParent();
		bool parentIsFlexContainer = parent && parent->isType( UI_TYPE_HTML_WIDGET ) &&
									 static_cast<UIHTMLWidget*>( parent )->isFlex();
		if ( !parentIsFlexContainer && !preserveFloatConstrainedBFCWidth )
			setMatchParentIfNeededVerticalGrowth();
	}

	readContainerStyle( mDirection, mWrap, mJustify, mAlignItems, mAlignContent, mColumnGap,
						mRowGap );

	const Rectf containerPadding = mContainer->getPixelsContentOffset();

	// A size assigned by an outer flex container is as definite as one of its own.
	const bool widthAssigned = assignsSize( mContainer, AxisWidth );
	const bool heightAssigned = assignsSize( mContainer, AxisHeight );
	const SizePolicy widthPolicy =
		widthAssigned ? SizePolicy::Fixed : mContainer->getLayoutWidthPolicy();
	const SizePolicy heightPolicy =
		heightAssigned ? SizePolicy::Fixed : mContainer->getLayoutHeightPolicy();

	Float containerWidth = mContainer->getPixelsSize().getWidth();
	Float containerHeight = mContainer->getPixelsSize().getHeight();

	if ( !widthAssigned && widthPolicy == SizePolicy::Fixed && mContainer->getUIStyle() ) {
		const auto* wprop = mContainer->getUIStyle()->getProperty( PropertyId::Width );
		if ( wprop ) {
			Float rawWidth = widget->cssWidthPropertyToBorderBoxWidth( *wprop );
			containerWidth =
				mContainer->fitMinMaxSizePx( Sizef( rawWidth, containerHeight ) ).getWidth();
		}
	}

	if ( !heightAssigned && heightPolicy == SizePolicy::Fixed && mContainer->getUIStyle() ) {
		const auto* hprop = mContainer->getUIStyle()->getProperty( PropertyId::Height );
		if ( hprop ) {
			Float rawHeight = widget->cssHeightPropertyToBorderBoxHeight( *hprop );
			containerHeight =
				mContainer->fitMinMaxSizePx( Sizef( containerWidth, rawHeight ) ).getHeight();
		}
	}

	Axis mainAxis = getMainAxis( mDirection );
	Axis crossAxis = getCrossAxis( mDirection );

	// A width from the content comes from it alone: it's resolved first, and the items are laid out
	// in it as in any other, percentages of it included.
	if ( widthPolicy == SizePolicy::WrapContent && mContainer->getFirstChild() ) {
		if ( mIntrinsicWidthsPass != sPass )
			mIntrinsicWidthsDirty = true;
		computeIntrinsicWidths();
		containerWidth =
			mContainer->fitMinMaxSizePx( Sizef( mMaxIntrinsicWidth, containerHeight ) ).getWidth();
		mContainer->setInternalPixelsWidth( containerWidth );
	}

	const Float totalPaddingMain = mainAxis.horizontal
									   ? containerPadding.Left + containerPadding.Right
									   : containerPadding.Top + containerPadding.Bottom;
	const Float totalPaddingCross = crossAxis.horizontal
										? containerPadding.Left + containerPadding.Right
										: containerPadding.Top + containerPadding.Bottom;

	Float containerMainSize = mainAxis.horizontal ? containerWidth : containerHeight;
	Float containerCrossSize = crossAxis.horizontal ? containerWidth : containerHeight;

	// Flex lines use the content box on both axes, including when the
	// container has an explicit width or height. The outer dimensions above
	// already include padding after CSS box-sizing resolution.
	containerMainSize -= totalPaddingMain;
	containerCrossSize -= totalPaddingCross;

	if ( containerMainSize < 0.f )
		containerMainSize = 0.f;
	if ( containerCrossSize < 0.f )
		containerCrossSize = 0.f;

	// Detect indefinite cross size: a height that depends on the content
	const bool indefiniteCrossSize =
		!crossAxis.horizontal && heightPolicy == SizePolicy::WrapContent;

	// When cross size is indefinite, zero out containerCrossSize so that
	// the flex algorithm sizes lines to content rather than using a stale
	// container size from a previous layout pass.
	if ( indefiniteCrossSize )
		containerCrossSize = 0.f;

	collectFlexItems( mItems );

	// Clear any stale RichText data from a previous block layout mode.
	// When a flex container has actual flex items, each item draws its own
	// content via UITextSpan::draw(). The parent's mRichText is stale and
	// should not be rendered, otherwise text appears twice (once from the
	// parent's RichText and once from the flex item's own draw()).
	if ( !mItems.empty() && mContainer->isType( UI_TYPE_RICHTEXT ) ) {
		mContainer->asType<UIRichText>()->getRichTextPtr()->clear();
	}

	if ( mItems.empty() ) {
		// If the container is a UITextSpan with its own text content (e.g. an <a> with
		// display:flex containing only text), process the text via RichText so the
		// container gets a proper content-based size.
		bool hasTextContent = false;
		if ( mContainer->isType( UI_TYPE_TEXTSPAN ) ) {
			auto* textSpan = mContainer->asType<UITextSpan>();
			auto* rt = textSpan->getRichTextPtr();
			if ( rt && !textSpan->getText().empty() &&
				 textSpan->getFontStyleConfig().Font != nullptr ) {
				hasTextContent = true;
				UIRichText::rebuildRichText( textSpan, *rt );
				rt->updateLayout();
				Float textW = rt->getSize().getWidth();
				Float textH = rt->getSize().getHeight();

				if ( widthPolicy == SizePolicy::WrapContent )
					mContainer->setInternalPixelsWidth( textW + containerPadding.Left +
														containerPadding.Right );
				else if ( widthPolicy == SizePolicy::Fixed )
					mContainer->setInternalPixelsWidth( containerWidth );
				else if ( preserveFloatConstrainedBFCWidth )
					mContainer->setInternalPixelsWidth( containerWidth );
				else
					mContainer->setInternalPixelsWidth(
						mContainer->getParent()
							? mContainer->getParent()->getPixelsSize().getWidth()
							: 0 );

				if ( heightPolicy == SizePolicy::WrapContent )
					mContainer->setInternalPixelsHeight( textH + containerPadding.Top +
														 containerPadding.Bottom );
				else if ( heightPolicy == SizePolicy::Fixed )
					mContainer->setInternalPixelsHeight( containerHeight );
			}
		}

		if ( !hasTextContent ) {
			Float totW = containerPadding.Left + containerPadding.Right;
			Float totH = containerPadding.Top + containerPadding.Bottom;
			mContentHeight = totH;

			if ( widthPolicy == SizePolicy::WrapContent )
				mContainer->setInternalPixelsWidth( totW );
			else if ( widthPolicy == SizePolicy::Fixed )
				mContainer->setInternalPixelsWidth( containerWidth );
			else if ( preserveFloatConstrainedBFCWidth )
				mContainer->setInternalPixelsWidth( containerWidth );
			else
				mContainer->setInternalPixelsWidth(
					mContainer->getParent() ? mContainer->getParent()->getPixelsSize().getWidth()
											: 0 );

			if ( heightPolicy == SizePolicy::WrapContent )
				mContainer->setInternalPixelsHeight( totH );
			else if ( heightPolicy == SizePolicy::Fixed )
				mContainer->setInternalPixelsHeight( containerHeight );
		}

		mContainer->endAttributesTransaction();
		mPacking = false;
		return;
	}

	// Detect indefinite main size: a height that depends on the content
	const bool indefiniteMainSize = !mainAxis.horizontal && heightPolicy == SizePolicy::WrapContent;

	// The gaps along the main axis are the ones between columns in a row, and between rows in a
	// column.
	const Float mainGap = mainAxis.horizontal ? mColumnGap : mRowGap;
	const Float crossGap = mainAxis.horizontal ? mRowGap : mColumnGap;

	// A height that depends on the items, within the limits of the container.
	const Float paddingHeight = containerPadding.Top + containerPadding.Bottom;
	const auto fitContentHeight = [&]( Float content ) {
		mContentHeight = content + paddingHeight;
		containerHeight =
			mContainer->fitMinMaxSizePx( Sizef( containerWidth, mContentHeight ) ).getHeight();
		return eemax( 0.f, containerHeight - paddingHeight );
	};

	measureFlexItems( mainAxis, crossAxis, containerMainSize, containerCrossSize,
					  indefiniteMainSize ||
						  ( !mainAxis.horizontal && heightAssigned && mAssignedHeightIndefinite ),
					  indefiniteCrossSize );

	if ( indefiniteMainSize ) {
		// Compute container main size from item outer sizes (CSS §9.3)
		Float content = (Float)( mItems.size() - 1 ) * mainGap;
		for ( const auto& item : mItems )
			content += item.hypotheticalMainSize + item.marginMainStart + item.marginMainEnd;
		containerMainSize = fitContentHeight( content );
	}

	SmallVector<FlexLine, 8> lines;
	generateFlexLines( lines, containerMainSize, mainGap );

	for ( auto& line : lines ) {
		resolveFlexibleLengths( line, containerMainSize, mainAxis, mainGap );
		alignMainAxis( line, containerMainSize, mainAxis, mainGap );
		resolveCrossSizes( line, crossAxis, mainAxis );
	}

	if ( indefiniteCrossSize ) {
		Float content = (Float)( lines.size() - 1 ) * crossGap;
		for ( const auto& line : lines )
			content += line.crossSize;
		containerCrossSize = fitContentHeight( content );
	}

	alignCrossAxis( lines, crossAxis, containerCrossSize, crossGap );

	applyLayout( mainAxis, crossAxis, containerPadding, Sizef( containerWidth, containerHeight ),
				 indefiniteMainSize );

	mContainer->setInternalPixelsWidth( containerWidth );
	mContainer->setInternalPixelsHeight( containerHeight );

	// CSS Flexbox §8.5: store the container's baseline for use by outer flex containers.
	// For row/row-reverse, baseline = first flex line's baseline offset from content top.
	// For column/column-reverse, baseline = last flex line's baseline offset from content top.
	{
		mContainerBaseline = 0.f;
		if ( !lines.empty() ) {
			size_t lineIdx = mainAxis.horizontal ? 0 : lines.size() - 1;
			const FlexLine& blLine = lines[lineIdx];
			Float maxBl = 0.f;
			for ( size_t idx : blLine.itemIndices ) {
				auto& item = mItems[idx];
				if ( item.collapsed )
					continue;
				maxBl =
					eemax( maxBl, getItemBaselineOffset( item.widget ) + item.marginCrossStart );
			}
			Float absp = crossAxis.horizontal ? 0.f : blLine.crossPos;
			mContainerBaseline = absp + maxBl;
		}
	}

	// CSS Flexbox §4.3: painting order follows order-modified document order.
	// Set flag so drawChildren() sorts by order when items have different order values.
	if ( mItems.size() > 1 ) {
		bool needsOrderSort = false;
		for ( size_t i = 1; i < mItems.size(); i++ ) {
			if ( mItems[i].order != mItems[0].order ) {
				needsOrderSort = true;
				break;
			}
		}
		mContainer->asType<UIHTMLWidget>()->setNeedsOrderSort( needsOrderSort );
	} else {
		mContainer->asType<UIHTMLWidget>()->setNeedsOrderSort( false );
	}

	mContainer->endAttributesTransaction();
	mPacking = false;
}

void FlexLayouter::computeIntrinsicWidths() {
	if ( !mIntrinsicWidthsDirty )
		return;

	if ( !mContainer->isType( UI_TYPE_HTML_WIDGET ) )
		return;

	if ( mContainer->getLayoutWidthPolicy() == SizePolicy::Fixed ) {
		mIntrinsicWidthsDirty = false;
		return;
	}

	PassScope pass;
	readContainerStyle( mDirection, mWrap, mJustify, mAlignItems, mAlignContent, mColumnGap,
						mRowGap );

	const Axis mainAxis = getMainAxis( mDirection );
	const Axis crossAxis = getCrossAxis( mDirection );

	SmallVector<FlexItem, 16> items;
	collectFlexItems( items );

	Float maxSum = 0.f;
	Float minSum = 0.f;
	Float maxWidest = 0.f;
	Float minWidest = 0.f;
	for ( auto& item : items ) {
		Float maxContent = 0.f;
		Float minContent = 0.f;
		Rectf margin;
		if ( !item.collapsed ) {
			UIWidget* widget = item.widget;
			assignItemMargins( item, resolveItemMargins( widget ), mainAxis, crossAxis );
			margin = widget->getLayoutPixelsMargin();
			if ( widget->hasLayoutMarginLeftAuto() )
				margin.Left = 0.f;
			if ( widget->hasLayoutMarginRightAuto() )
				margin.Right = 0.f;
			Float minWidth;
			Float maxWidth;
			bool hasMin;
			readItemLimits( item, true, minWidth, maxWidth, hasMin );
			const auto* width = widget->getUIStyle()
									? widget->getUIStyle()->getProperty( PropertyId::Width )
									: nullptr;
			const bool percentage = width && StyleSheetLength::isPercentage( width->value() );
			FontStyleConfig fontConfig;
			if ( widget->isType( UI_TYPE_TEXTNODE ) ) {
				auto* textNode = widget->asType<UITextNode>();
				if ( !textNode->getText().empty() &&
					 getFontStyleFromAncestor( mContainer, fontConfig ) )
					minContent = maxContent = Text::getTextWidth( textNode->getText(), fontConfig );
			} else if ( !percentage && getDefiniteSize( widget, true, maxContent ) ) {
				minContent = maxContent;
			} else {
				maxContent = getContentWidth( widget, false );
				minContent = eemin( maxContent, getContentWidth( widget, true ) );
			}
			// CSS Flexbox §9.9.1: the base size limits the contribution of an item that can't grow,
			// or can't shrink, from it.
			// The minimum of a multi-line container is the one of its widest item alone.
			if ( mainAxis.horizontal && !item.flexBasisAuto && !item.flexBasisIsPercentage ) {
				const Float ownMinContent = minContent;
				const Rectf edges = widget->getPixelsContentOffset();
				Float basis = eemax( item.flexBasisValue, edges.Left + edges.Right );
				if ( !hasMin && !scrollsItsOverflow( widget ) )
					basis = eemax( basis, eemin( minContent, getContentWidth( widget, true ) ) );
				if ( item.flexGrow <= 0.f ) {
					minContent = eemin( minContent, basis );
					maxContent = eemin( maxContent, basis );
				}
				if ( item.flexShrink <= 0.f ) {
					minContent = eemax( minContent, basis );
					maxContent = eemax( maxContent, basis );
				}
				if ( mWrap != CSSFlexWrap::NoWrap )
					minContent = ownMinContent;
			}
			minContent = clampSize( minContent, minWidth, maxWidth );
			maxContent = clampSize( maxContent, minWidth, maxWidth );
		}
		maxContent += margin.Left + margin.Right;
		minContent += margin.Left + margin.Right;
		maxSum += maxContent;
		minSum += minContent;
		maxWidest = eemax( maxWidest, maxContent );
		minWidest = eemax( minWidest, minContent );
	}

	const Rectf containerPadding = mContainer->getPixelsContentOffset();
	const Float padding = containerPadding.Left + containerPadding.Right;
	if ( mainAxis.horizontal && !items.empty() ) {
		const Float gaps = (Float)( items.size() - 1 ) * mColumnGap;
		mMaxIntrinsicWidth = maxSum + gaps + padding;
		// The lines of a multi-line container can be as narrow as its widest item.
		mMinIntrinsicWidth = ( mWrap == CSSFlexWrap::NoWrap ? minSum + gaps : minWidest ) + padding;
	} else {
		mMaxIntrinsicWidth = maxWidest + padding;
		mMinIntrinsicWidth = minWidest + padding;
	}

	mIntrinsicWidthsPass = sPass;
	mIntrinsicWidthsDirty = false;
}

Float FlexLayouter::getMinIntrinsicWidth() {
	computeIntrinsicWidths();
	return mMinIntrinsicWidth;
}

Float FlexLayouter::getMaxIntrinsicWidth() {
	computeIntrinsicWidths();
	return mMaxIntrinsicWidth;
}

}} // namespace EE::UI
