#include <eepp/ui/uilayout.hpp>
#include <eepp/ui/uiscenenode.hpp>

namespace EE { namespace UI {

static UILayout::Metrics sMetrics;
static bool sMetricsEnabled{ false };

UILayout::UILayout( const std::string& tag ) : UIWidget( tag ) {
	mNodeFlags |= NODE_FLAG_LAYOUT;
	unsetFlags( UI_TAB_FOCUSABLE );
}

// The children from which drawing only a range of them pays off.
static constexpr Uint32 MinRangeChildren = 16;

void UILayout::drawChildren() {
	if ( mSubtreeFit == SubtreeFit::Drawn ) {
		// Nothing changed for a whole frame, so what is found out now is likely to last. Content
		// that changes on every frame never gets here.
		Uint32 count = 0;
		for ( Node* child = mChild; child && count < MinRangeChildren;
			  child = child->getNextNode() )
			++count;
		if ( count == MinRangeChildren )
			subtreeFitsBounds();
	}

	if ( mSubtreeFit == SubtreeFit::Fits )
		findChildrenOrder();

	if ( drawChildrenInView() )
		return;

	if ( mSubtreeFit == SubtreeFit::Unknown )
		mSubtreeFit = SubtreeFit::Drawn;
	UIWidget::drawChildren();
}

void UILayout::findChildrenOrder() {
	Uint32 count = 0;
	bool inColumn = true;
	bool inRow = true;
	Vector2f lastStart;
	Vector2f lastEnd;
	for ( Node* child = mChild; child && ( inColumn || inRow ); child = child->getNextNode() ) {
		if ( !child->isVisible() )
			continue;
		const auto* node = child->asType<UINode>();
		const Vector2f& start = node->getPixelsPosition();
		const Sizef& size = node->getPixelsSize();
		const Vector2f end( start.x + size.getWidth(), start.y + size.getHeight() );
		inColumn = inColumn && start.y >= lastStart.y && end.y >= lastEnd.y;
		inRow = inRow && start.x >= lastStart.x && end.x >= lastEnd.x;
		lastStart = start;
		lastEnd = end;
		++count;
	}

	if ( count < MinRangeChildren || !( inColumn || inRow ) ) {
		mSubtreeFit = SubtreeFit::FitsUnordered;
		return;
	}
	// Children in a single line pass both tests: the axis they spread along tells them apart.
	mSubtreeFit = inRow && ( !inColumn || lastStart.x > lastStart.y ) ? SubtreeFit::DrawnInRow
																	  : SubtreeFit::DrawnInColumn;
	mFirstDrawn = mChild;
}

bool UILayout::drawChildrenInView() {
	if ( mSubtreeFit < SubtreeFit::DrawnInColumn || isReverseDraw() || nullptr == mUISceneNode ||
		 isMeOrParentTreeScaledOrRotatedOrFrameBuffer() )
		return false;

	const bool column = mSubtreeFit == SubtreeFit::DrawnInColumn;
	const auto startOf = [column]( Node* node ) {
		const Vector2f& pos = node->asType<UINode>()->getPixelsPosition();
		return column ? pos.y : pos.x;
	};
	const auto endOf = [column, &startOf]( Node* node ) {
		const Sizef& size = node->asType<UINode>()->getPixelsSize();
		return startOf( node ) + ( column ? size.getHeight() : size.getWidth() );
	};

	// Wider than the view by more than any rounding: each child still tests its exact bounds.
	const Rectf& view = mUISceneNode->getVisibleWorldBounds();
	const Float viewStart = ( column ? view.Top - mScreenPos.y : view.Left - mScreenPos.x ) - 1.f;
	const Float viewEnd = ( column ? view.Bottom - mScreenPos.y : view.Right - mScreenPos.x ) + 1.f;

	// The bounds of hidden children say nothing: they are skipped, never compared.
	Node* first = mFirstDrawn;
	while ( first->getNextNode() && ( !first->isVisible() || endOf( first ) < viewStart ) )
		first = first->getNextNode();
	for ( Node* prev = first->getPrevNode();
		  prev && ( !prev->isVisible() || endOf( prev ) >= viewStart ); prev = prev->getPrevNode() )
		first = prev;

	mFirstDrawn = first;

	for ( Node* child = first; child; child = child->getNextNode() ) {
		if ( !child->isVisible() )
			continue;
		if ( startOf( child ) > viewEnd )
			break;
		child->nodeDraw();
	}
	return true;
}

void UILayout::onChildCountChange( Node* child, const bool& removed ) {
	if ( sMetricsEnabled )
		sMetrics.childCountChanges++;

	UIWidget::onChildCountChange( child, removed );

	if ( child->isLayout() ) {
		UILayout* layout = child->asType<UILayout>();
		if ( removed ) {
			mLayouts.erase( layout );
		} else {
			mLayouts.insert( layout );
		}
	}

	tryUpdateLayout();
}

void UILayout::onSizeChange() {
	UIWidget::onSizeChange();
	tryUpdateLayout();
}

void UILayout::onPaddingChange() {
	UIWidget::onPaddingChange();
	tryUpdateLayout();
}

void UILayout::onParentSizeChange( const Vector2f& sizeChange ) {
	UIWidget::onParentSizeChange( sizeChange );
	if ( !getParent()->isLayout() ) {
		mPacking = false;
		tryUpdateLayout();
	}
}

void UILayout::onLayoutUpdate() {
	sendCommonEvent( Event::OnLayoutUpdate );
}

void UILayout::onUISceneNodeChange( UISceneNode* scene ) {
	UIWidget::onUISceneNodeChange( scene );
	// The old scene no longer owns this pending pass. Preserve its reasons in the new scene
	// rather than leaving mDirtyLayout set with no queue entry to process it. A dirty ancestor
	// may have coalesced this layout's old entry, so use its flag instead of queue membership.
	if ( scene && mDirtyLayout )
		scene->invalidateLayout( this, mDirtyReasons );
}

const Sizef& UILayout::getSize() const {
	if ( mDirtyLayout )
		const_cast<UILayout*>( this )->updateLayout();
	return UIWidget::getSize();
}

void UILayout::updateLayout() {}

void UILayout::setLayoutDirty() {
	setLayoutDirty( 0 );
}

void UILayout::setLayoutDirty( LayoutInvalidationFlags reasons ) {
	if ( !mDirtyLayout ) {
		if ( sMetricsEnabled )
			sMetrics.invalidations++;

		mUISceneNode->invalidateLayout( this, reasons );
		mDirtyLayout = true;
	} else if ( reasons ) {
		mUISceneNode->invalidateLayout( this, reasons );
	}
}

bool UILayout::isGravityOwner() const {
	return mGravityOwner;
}

void UILayout::setGravityOwner( bool gravityOwner ) {
	mGravityOwner = gravityOwner;
}

void UILayout::tryUpdateLayout() {
	if ( mUISceneNode->isUpdatingLayouts() ) {
		if ( !isPacking() ) {
			if ( sMetricsEnabled ) {
				sMetrics.synchronousUpdates++;
			}
			updateLayout();
		}
	} else if ( !mDirtyLayout ) {
		setLayoutDirty( LayoutInvalidation::Self );
	}
}

void UILayout::updateLayoutOnMessage( const NodeMessage* msg ) {
	if ( mUpdatingChildLayouts && msg->getSender() != this )
		mChildLayoutChanged = true;
	else
		tryUpdateLayout();
}

void UILayout::updateLayoutTree() {
	if ( sMetricsEnabled )
		sMetrics.treeUpdates++;

	mCurrentLayoutReasons = mDirtyReasons;
	mUpdatingLayoutTree = true;
	updateLayout();

	mUpdatingChildLayouts = true;
	mChildLayoutChanged = false;
	for ( auto layout : mLayouts ) {
		layout->updateLayoutTree();
	}
	mUpdatingChildLayouts = false;

	if ( mChildLayoutChanged ) {
		mChildLayoutChanged = false;
		updateLayout();
	}

	mUpdatingLayoutTree = false;
	mDirtyReasons = 0;
	onLayoutUpdate();
	mCurrentLayoutReasons = 0;
}

bool UILayout::setMatchParentIfNeededVerticalGrowth() {
	bool sizeChanged = false;
	Sizef size( getPixelsSize() );
	// The axes matching the parent are its to size, in pixels; another keeps its size and unit.
	Uint8 matchedAxes = 0;

	if ( getLayoutWidthPolicy() == SizePolicy::MatchParent && 0 == getLayoutWeight() ) {
		Float w = getMatchParentWidth();
		matchedAxes |= PhysicalWidth;

		if ( (int)w != (int)getPixelsSize().getWidth() ) {
			sizeChanged = true;
			size.setWidth( w );
		}
	}

	if ( getLayoutHeightPolicy() == SizePolicy::MatchParent ) {
		Float h = getMatchParentHeight();
		matchedAxes |= PhysicalHeight;

		if ( (int)h != (int)getPixelsSize().getHeight() ) {
			sizeChanged = true;
			size.setHeight( h );
		}
	}

	if ( matchedAxes ) {
		const Sizef previous( mSize );
		setInternalPixelsSize( size, matchedAxes );
		reportOwnSizeChange( previous );
	}

	return sizeChanged;
}

void UILayout::updateLayoutWrappingContents() {
	auto oldWidthPolicy = mWidthPolicy;
	auto oldHeightPolicy = mHeightPolicy;

	if ( mWidthPolicy == SizePolicy::MatchParent )
		mWidthPolicy = SizePolicy::WrapContent;
	if ( mHeightPolicy == SizePolicy::MatchParent )
		mHeightPolicy = SizePolicy::WrapContent;

	updateLayout();

	mWidthPolicy = oldWidthPolicy;
	mHeightPolicy = oldHeightPolicy;
}

void UILayout::onAutoSizeChild( UIWidget* child ) {
	if ( sMetricsEnabled )
		sMetrics.autoSizeChildren++;

	if ( child->isLayout() ) {
		child->asType<UILayout>()->updateLayoutWrappingContents();
	} else {
		child->onAutoSize();
	}
}

void UILayout::resetMetrics() {
	sMetrics = {};
	sMetricsEnabled = true;
}

void UILayout::countFlexItemLayout() {
	if ( sMetricsEnabled )
		sMetrics.flexItemLayouts++;
}

UILayout::Metrics UILayout::getMetrics() {
	return sMetrics;
}

void UILayout::setMetricsEnabled( bool enabled ) {
	sMetricsEnabled = enabled;
}

void UILayout::countRichTextRebuild() {
	if ( sMetricsEnabled )
		sMetrics.richTextRebuilds++;
}

}} // namespace EE::UI
