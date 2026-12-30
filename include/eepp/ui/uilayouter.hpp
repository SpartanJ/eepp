#ifndef EE_UI_UILAYOUTER_HPP
#define EE_UI_UILAYOUTER_HPP

#include <cstddef>
#include <eepp/config.hpp>
#include <eepp/math/size.hpp>
#include <eepp/ui/base.hpp>
#include <eepp/ui/uihelper.hpp>
#include <memory>

using namespace EE::Math;

namespace EE { namespace UI {

class UIWidget;

class EE_API UILayouter {
  public:
	enum SizeAxis : Uint8 { AxisWidth = 1 << 0, AxisHeight = 1 << 1 };

	UILayouter( UIWidget* container ) : mContainer( container ) {}
	virtual ~UILayouter() {}

	virtual void updateLayout() = 0;
	virtual void computeIntrinsicWidths() {}
	virtual Float getMinIntrinsicWidth() { return 0; }
	virtual Float getMaxIntrinsicWidth() { return 0; }

	virtual void invalidateIntrinsicWidths() {
		mIntrinsicWidthsDirty = true;
		mInlineContentDirty = true;
	}

	virtual bool isPacking() const { return mPacking; }

	/** @return The size policy of an axis of the container in effect: a size that its own flex
	 * container assigned to it is fixed, whatever its policy. */
	SizePolicy getUsedSizePolicy( SizeAxis axis ) const;

	/** @return Whether the content got another height since the flex container assigned its sizes.
	 */
	bool isContentHeightChanged() const { return mContentHeight != mAssignedContentHeight; }

	/** True while the inline formatting owner assigns its computed fragment boxes. */
	bool isPositioningInlineFragments() const { return mPositioningInlineFragments; }

  protected:
	friend class FlexLayouter;

	/** The sizes a flex item took in the layouts made to measure it. They hold for the pass of the
	 * outermost flex container that made them: nested containers measure the same items again. */
	struct FlexMeasures {
		struct Measure {
			Sizef assigned;
			Sizef size;
			Float contentHeight{ -1.f };
			Uint8 axes{ 0 };
		};
		Uint64 pass{ 0 };
		Uint32 count{ 0 };
		Measure measures[4];
	};

	UIWidget* mContainer;
	bool mPacking{ false };
	// These flags occupy existing padding, preserving the size and member offsets of layouters.
	bool mInlineContentDirty{ true };
	bool mInlineContentReusable{ false };
	bool mPositioningInlineFragments{ false };
	// The axes whose size the flex container of mContainer assigned, see FlexLayouter::assignsSize.
	Uint8 mAssignedAxes{ 0 };
	bool mAssignedHeightIndefinite{ false };
	size_t mResizedCount{ 0 };
	bool mIntrinsicWidthsDirty{ true };
	Float mMinIntrinsicWidth{ 0 };
	Float mMaxIntrinsicWidth{ 0 };
	Uint32 mPositionedFragmentsGeneration{ 0 };

	// The sizes last assigned, and the ones mContainer had of its own.
	Sizef mAssignedSize;
	Sizef mOwnSize;
	// The height the last layout got from the content, before any limit. Negative if unknown.
	Float mContentHeight{ -1.f };
	// The one it had when the flex container last assigned its sizes.
	Float mAssignedContentHeight{ -1.f };
	std::unique_ptr<FlexMeasures> mFlexMeasures;

	void setMatchParentIfNeededVerticalGrowth();
};

}} // namespace EE::UI

#endif
