#ifndef EE_UI_FLEXLAYOUTER_HPP
#define EE_UI_FLEXLAYOUTER_HPP

#include <eepp/core/containers.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/math/rect.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/csslayouttypes.hpp>
#include <eepp/ui/uihelper.hpp>
#include <eepp/ui/uilayouter.hpp>

namespace EE { namespace UI {

class UIWidget;
class UITextNode;
class UIHTMLWidget;

class EE_API FlexLayouter : public UILayouter {
	friend class BlockLayouter;
	friend class UIRichText;

  public:
	struct FlexItem {
		UIWidget* widget;
		int order;
		Float flexGrow;
		Float flexShrink;
		Float flexBasisValue;
		bool flexBasisAuto;
		bool flexBasisContent;
		bool flexBasisIsPercentage;
		std::string flexBasisRaw;

		CSSAlignSelf alignSelf;

		Float outerMainSize;
		Float outerCrossSize;
		Float targetMainSize;
		Float hypotheticalMainSize{ 0.f };
		Float mainProperty{ 0.f };
		Float violation{ 0.f };
		// The padding and borders of the main axis.
		Float edgesMain{ 0.f };
		Float minCrossSize{ 0.f };
		Float maxCrossSize{ 0.f };
		// Whether the size properties of each axis are definite.
		bool definiteMain{ false };
		bool definiteCross{ false };
		// Whether crossSize is set by the item or the container, and not by the content.
		bool crossResolved{ false };
		bool stretches{ false };
		bool autoMinimumPending{ false };
		Float crossSize;
		Float mainPos;
		Float crossPos;

		// Margins along the flex axes
		Float marginMainStart{ 0.f };
		Float marginMainEnd{ 0.f };
		Float marginCrossStart{ 0.f };
		Float marginCrossEnd{ 0.f };

		Float minMainSize{ 0.f };
		Float maxMainSize{ std::numeric_limits<Float>::max() };
		bool frozen{ false };
		bool hasAutoMarginMainStart{ false };
		bool hasAutoMarginMainEnd{ false };
		bool hasAutoMarginCrossStart{ false };
		bool hasAutoMarginCrossEnd{ false };
		bool collapsed{ false };
		Float savedCrossSize{ 0.f };

		FlexItem() :
			widget( nullptr ),
			order( 0 ),
			flexGrow( 0.f ),
			flexShrink( 1.f ),
			flexBasisValue( 0.f ),
			flexBasisAuto( true ),
			flexBasisContent( false ),
			flexBasisIsPercentage( false ),
			alignSelf( CSSAlignSelf::Auto ),
			outerMainSize( 0.f ),
			outerCrossSize( 0.f ),
			targetMainSize( 0.f ),
			crossSize( 0.f ),
			mainPos( 0.f ),
			crossPos( 0.f ),
			collapsed( false ),
			savedCrossSize( 0.f ) {}
	};

	struct FlexLine {
		SmallVector<size_t, 16> itemIndices;
		Float mainSize;
		Float crossSize;
		Float crossPos;
		Float baseline{ 0.f };

		FlexLine() : mainSize( 0.f ), crossSize( 0.f ), crossPos( 0.f ) {}
	};

	FlexLayouter( UIWidget* container ) : UILayouter( container ) {}

	void updateLayout() override;
	void computeIntrinsicWidths() override;
	Float getMinIntrinsicWidth() override;
	Float getMaxIntrinsicWidth() override;

	Float getBaseline() const { return mContainerBaseline; }

	/** @return Whether the item's flex container assigned the size of the axis: the item's own
	 * layout keeps it, and lays out the content in it. */
	static bool assignsSize( const UIWidget* item, UILayouter::SizeAxis axis );

  protected:
	struct Axis {
		bool horizontal;
		bool reversed;
	};

	void collectFlexItems( SmallVector<FlexItem, 16>& items );

	void readContainerStyle( CSSFlexDirection& direction, CSSFlexWrap& wrap,
							 CSSJustifyContent& justify, CSSAlignItems& alignItems,
							 CSSAlignContent& alignContent, Float& columnGap, Float& rowGap );

	void readItemStyle( UIWidget* child, FlexItem& item );

	Axis getMainAxis( CSSFlexDirection direction ) const;

	Axis getCrossAxis( CSSFlexDirection direction ) const;

	/**
	 * Maps the item's physical margins to the flex axes. The main/cross start edges are the
	 * physical edges where the axes begin, which depend on the flex direction and, for
	 * horizontal axes, on the container's UI direction.
	 */
	void assignItemMargins( FlexItem& item, const Rectf& margin, const Axis& mainAxis,
							const Axis& crossAxis ) const;

	Float getItemCrossSize( UIWidget* child, const Axis& crossAxis ) const;

	/** @return The layouter of an item, null if it has none and only its size can be set. */
	UILayouter* getItemLayouter( UIWidget* widget ) const;

	/** @return Whether the size property of the axis is definite, and its border box size. */
	bool getDefiniteSize( UIWidget* widget, bool horizontal, Float& size ) const;

	/** @return Whether the widget has a size of the axis set from code, and no CSS one. */
	bool hasNaturalSize( UIWidget* widget, bool horizontal ) const;

	/** Lays out an item at a width. @return The height of its content, with its padding. */
	Float measureContentHeight( UIWidget* widget, Float width );

	void restoreOwnSize( UIWidget* widget );

	/** @return The min-content or max-content width of the widget, ignoring its own width. */
	Float getContentWidth( UIWidget* widget, bool minimum );

	/** Lays out an item with the sizes of the given axes assigned by this container: its own layout
	 * keeps them. Another axis takes the size of the content. An indefinite height is one that came
	 * from the content: percentages of the item's own flex items don't resolve against it. */
	void layoutItem( UIWidget* widget, Uint8 axes, const Sizef& size,
					 bool indefiniteHeight = false );

	/** @return The size of an item, and the height of its content, laid out as layoutItem does. The
	 * item is only laid out if this pass didn't measure it so yet: it may keep another layout. */
	FlexMeasures::Measure measureItem( UIWidget* widget, Uint8 axes, const Sizef& size );

	Rectf resolveItemMargins( UIWidget* widget ) const;

	void readItemLimits( FlexItem& item, bool horizontal, Float& minSize, Float& maxSize,
						 bool& hasMin ) const;

	Float getReplacedContentSize( const FlexItem& item, const Axis& mainAxis );

	void resolveAutoMinimum( FlexItem& item, const Axis& mainAxis );

	Float measureTextNodeHeight( UITextNode* textNode, Float width );

	void measureFlexItems( const Axis& mainAxis, const Axis& crossAxis,
						   const Float containerMainSize, const Float containerCrossSize,
						   bool indefiniteMainSize, bool indefiniteCrossSize );

	void generateFlexLines( SmallVector<FlexLine, 8>& lines, const Float containerMainSize,
							const Float mainGap );

	void resolveFlexibleLengths( FlexLine& line, const Float containerMainSize,
								 const Axis& mainAxis, const Float mainGap );

	void alignMainAxis( FlexLine& line, const Float containerMainSize, const Axis& mainAxis,
						const Float mainGap );

	void resolveCrossSizes( FlexLine& line, const Axis& crossAxis, const Axis& mainAxis );

	void alignCrossAxis( SmallVector<FlexLine, 8>& lines, const Axis& crossAxis,
						 const Float containerCrossSize, const Float crossGap );

	void applyLayout( const Axis& mainAxis, const Axis& crossAxis, const Rectf& containerPadding,
					  const Sizef& containerSize, bool indefiniteMainSize );

	SmallVector<FlexItem, 16> mItems;
	// The pass that computed the intrinsic widths.
	Uint64 mIntrinsicWidthsPass{ 0 };
	Float mContainerBaseline{ 0.f };
	CSSFlexDirection mDirection{ CSSFlexDirection::Row };
	CSSFlexWrap mWrap{ CSSFlexWrap::NoWrap };
	CSSJustifyContent mJustify{ CSSJustifyContent::FlexStart };
	CSSAlignItems mAlignItems{ CSSAlignItems::Stretch };
	CSSAlignContent mAlignContent{ CSSAlignContent::Stretch };
	Float mColumnGap{ 0.f };
	Float mRowGap{ 0.f };
};

}} // namespace EE::UI

#endif
