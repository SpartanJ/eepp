#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uilinearlayout.hpp>
#include <eepp/ui/uiscenenode.hpp>

namespace EE { namespace UI {

namespace {

struct WeightedSpace {
	Float available;
	Float totalWeight;
	Float usedWeight{ 0 };
	Float assigned{ 0 };

	Float next( Float weight ) {
		// Cumulative integer edges keep independently rounded shares inside the pixel budget.
		usedWeight += weight;
		const Float end = eefloor( available * usedWeight / totalWeight + 0.5f );
		const Float size = end - assigned;
		assigned = end;
		return size;
	}
};

} // namespace

UILinearLayout* UILinearLayout::NewWithTag( const std::string& tag,
											const UIOrientation& orientation ) {
	return eeNew( UILinearLayout, ( tag, orientation ) );
}

UILinearLayout* UILinearLayout::New() {
	return eeNew( UILinearLayout, () );
}

UILinearLayout* UILinearLayout::NewVertical() {
	return eeNew( UILinearLayout, () );
}

UILinearLayout* UILinearLayout::NewHorizontal() {
	return ( eeNew( UILinearLayout, () ) )->setOrientation( UIOrientation::Horizontal );
}

UILinearLayout* UILinearLayout::NewVerticalWidthMatchParent( const std::string& tag ) {
	UILinearLayout* ll = eeNew( UILinearLayout, ( tag, UIOrientation::Vertical ) );
	ll->mWidthPolicy = SizePolicy::MatchParent;
	return ll;
}

UILinearLayout::UILinearLayout() :
	UILayout( "linearlayout" ), mOrientation( UIOrientation::Vertical ) {
	mFlags |= UI_OWNS_CHILDREN_POSITION;
	setClipType( ClipType::ContentBox );
}

UILinearLayout::UILinearLayout( const std::string& tag, const UIOrientation& orientation ) :
	UILayout( tag ), mOrientation( orientation ) {
	mFlags |= UI_OWNS_CHILDREN_POSITION;
	setClipType( ClipType::ContentBox );
}

UIOrientation UILinearLayout::getOrientation() const {
	return mOrientation;
}

Uint32 UILinearLayout::getType() const {
	return UI_TYPE_LINEAR_LAYOUT;
}

bool UILinearLayout::isType( const Uint32& type ) const {
	return UILinearLayout::getType() == type || UILayout::isType( type );
}

UILinearLayout* UILinearLayout::setOrientation( const UIOrientation& orientation ) {
	mOrientation = orientation;
	return this;
}

void UILinearLayout::updateLayout() {
	if ( !mVisible && !mUpdateLayoutEvenIfNotVisible ) {
		if ( mPacking )
			return;
		mPacking = true;
		setInternalPixelsSize( Sizef::Zero );
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
		mPacking = false;
	} else {
		if ( mOrientation == UIOrientation::Vertical )
			packVertical();
		else
			packHorizontal();
	}
	mDirtyLayout = false;
}

bool UILinearLayout::applyWidthPolicyOnChildren() {
	Node* child = mChild;
	bool weighted = false;

	while ( NULL != child ) {
		if ( child->isWidget() && child->isVisible() ) {
			UIWidget* widget = static_cast<UIWidget*>( child );

			if ( widget->getLayoutHeightPolicy() == SizePolicy::WrapContent ) {
				widget->setFlags( UI_AUTO_SIZE );
			}

			switch ( widget->getLayoutWidthPolicy() ) {
				case SizePolicy::WrapContent: {
					widget->setFlags( UI_AUTO_SIZE );
					break;
				}
				case SizePolicy::MatchParent: {
					int w = getPixelsSize().getWidth() - widget->getLayoutPixelsMargin().Left -
							widget->getLayoutPixelsMargin().Right - mPaddingPx.Left -
							mPaddingPx.Right;

					if ( (int)widget->getPixelsSize().getWidth() != w && w > 0 )
						widget->setPixelsWidth( w );

					break;
				}
				case SizePolicy::Fixed:
				default: {
				}
			}

			if ( widget->getLayoutHeightPolicy() == SizePolicy::MatchParent &&
				 widget->getLayoutWeight() == 0 &&
				 widget->getPixelsSize().getHeight() != getPixelsSize().getHeight() -
															widget->getLayoutPixelsMargin().Top -
															widget->getLayoutPixelsMargin().Bottom -
															mPaddingPx.Top - mPaddingPx.Bottom ) {
				widget->setPixelsHeight(
					getPixelsSize().getHeight() - widget->getLayoutPixelsMargin().Top -
					widget->getLayoutPixelsMargin().Bottom - mPaddingPx.Top - mPaddingPx.Bottom );
			}

			weighted |= widget->getLayoutWeight() > 0;
		}

		child = child->getNextNode();
	}

	return weighted;
}

bool UILinearLayout::applyHeightPolicyOnChildren() {
	Node* child = mChild;
	bool weighted = false;

	while ( NULL != child ) {
		if ( child->isWidget() && child->isVisible() ) {
			UIWidget* widget = static_cast<UIWidget*>( child );

			if ( widget->getLayoutWidthPolicy() == SizePolicy::WrapContent ) {
				widget->setFlags( UI_AUTO_SIZE );
			}

			switch ( widget->getLayoutHeightPolicy() ) {
				case SizePolicy::WrapContent: {
					widget->setFlags( UI_AUTO_SIZE );
					break;
				}
				case SizePolicy::MatchParent: {
					int h = getPixelsSize().getHeight() - widget->getLayoutPixelsMargin().Top -
							widget->getLayoutPixelsMargin().Bottom - mPaddingPx.Top -
							mPaddingPx.Bottom;

					if ( h != (int)widget->getPixelsSize().getHeight() && h > 0 )
						widget->setPixelsHeight( h );

					break;
				}
				case SizePolicy::Fixed:
				default: {
				}
			}

			if ( widget->getLayoutWidthPolicy() == SizePolicy::MatchParent &&
				 widget->getLayoutWeight() == 0 &&
				 widget->getPixelsSize().getWidth() != getPixelsSize().getWidth() -
														   widget->getLayoutPixelsMargin().Left -
														   widget->getLayoutPixelsMargin().Right -
														   mPaddingPx.Left - mPaddingPx.Right ) {
				widget->setPixelsWidth(
					getPixelsSize().getWidth() - widget->getLayoutPixelsMargin().Left -
					widget->getLayoutPixelsMargin().Right - mPaddingPx.Left - mPaddingPx.Right );
			}

			weighted |= widget->getLayoutWeight() > 0;
		}

		child = child->getNextNode();
	}

	return weighted;
}

void UILinearLayout::packVertical() {
	if ( mPacking )
		return;
	mPacking = true;
	setMatchParentIfNeededVerticalGrowth();

	const bool hasWeights = applyWidthPolicyOnChildren();

	Float curY = mPaddingPx.Top;
	Float maxX = 0;
	// The used size is only needed to share what is left between the weights, and each walk over
	// the children reads all of them from memory again.
	const auto [freeSize, totalWeight] =
		hasWeights ? getTotalUsedSize() : std::pair<Sizei, Float>{ Sizei(), 0.f };
	WeightedSpace weighted{ 0, totalWeight };
	if ( totalWeight > 0 ) {
		const Float extent = ( getLayoutHeightPolicy() == SizePolicy::MatchParent ||
							   getLayoutHeightPolicy() == SizePolicy::Fixed )
								 ? getPixelsSize().getHeight()
								 : getMatchParentHeight();
		weighted.available = eemax(
			eefloor( extent - mPaddingPx.Top - mPaddingPx.Bottom - freeSize.getHeight() ), 0.f );
	}

	Node* child = mChild;

	while ( NULL != child ) {
		if ( child->isWidget() && child->isVisible() ) {
			UIWidget* widget = child->asType<UIWidget>();
			Rectf margin = widget->getLayoutPixelsMargin();

			curY += eeceil( margin.Top );

			Vector2f pos( mPaddingPx.Left, curY );

			if ( widget->getLayoutWeight() > 0 && totalWeight > 0 ) {
				const Float newSize = weighted.next( widget->getLayoutWeight() );

				widget->setPixelsHeight( newSize );
			}

			switch ( Font::getHorizontalAlign( widget->getLayoutGravity() ) ) {
				case UI_HALIGN_CENTER:
					pos.x = mPaddingPx.Left +
							( getPixelsSize().getWidth() - mPaddingPx.Left - mPaddingPx.Right -
							  widget->getPixelsSize().getWidth() ) /
								2;
					break;
				case UI_HALIGN_RIGHT:
					pos.x = getPixelsSize().getWidth() - mPaddingPx.Right -
							widget->getPixelsSize().getWidth() -
							widget->getLayoutPixelsMargin().Right;
					break;
				case UI_HALIGN_LEFT:
				default:
					pos.x = widget->getLayoutPixelsMargin().Left + mPaddingPx.Left;
					break;
			}

			widget->setPixelsPosition( pos );

			curY += eeceil( widget->getPixelsSize().getHeight() + margin.Bottom );

			if ( widget->getLayoutWidthPolicy() != SizePolicy::MatchParent ) {
				maxX = eeceil( eemax( maxX, ( widget->getPixelsSize().getWidth() +
											  widget->getLayoutPixelsMargin().Left +
											  widget->getLayoutPixelsMargin().Right ) ) );
			}
		}

		child = child->getNextNode();
	}

	maxX += mPaddingPx.Left + mPaddingPx.Right;

	if ( getLayoutHeightPolicy() == SizePolicy::WrapContent ) {
		curY += mPaddingPx.Bottom;

		if ( curY != (int)getPixelsSize().getHeight() ) {
			setInternalPixelsHeight( curY );
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
		}
	} else if ( getLayoutHeightPolicy() == SizePolicy::MatchParent ) {
		// As its growth step sized it before packing, so both agree.
		int h = getMatchParentHeight();

		if ( h != (int)getPixelsSize().getHeight() )
			setInternalPixelsHeight( h );
	}

	if ( getLayoutWidthPolicy() == SizePolicy::WrapContent ) {
		Float w = fitMinMaxSizePx( Sizef( maxX, 0 ) ).getWidth();
		if ( getPixelsSize().getWidth() != w ) {
			if ( !( 0 != getLayoutWeight() && getParent()->isType( UI_TYPE_LINEAR_LAYOUT ) &&
					getParent()->asType<UILinearLayout>()->getOrientation() ==
						UIOrientation::Horizontal ) ) {
				if ( sizeLimits().minWidthEq.empty() ||
					 PixelDensity::dpToPx( sizeLimits().minSize.getWidth() ) < maxX ) {
					setInternalPixelsWidth( maxX );
					mPacking = false;
					packVertical();
					notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
				}
			}
		}
	}

	if ( getParent()->isUINode() &&
		 ( !getParent()->asType<UINode>()->ownsChildPosition() || isGravityOwner() ) ) {
		alignAgainstLayout();
	}
	mPacking = false;
}

void UILinearLayout::packHorizontal() {
	if ( mPacking )
		return;
	mPacking = true;
	Sizef size( getPixelsSize() );
	// The axes matching the parent are its to size, in pixels; another keeps its size and unit.
	Uint8 matchedAxes = 0;

	if ( getLayoutWidthPolicy() == SizePolicy::MatchParent ) {
		Float w = getMatchParentWidth();
		matchedAxes |= PhysicalWidth;

		if ( (int)w != (int)getPixelsSize().getWidth() )
			size.setWidth( w );
	}

	if ( getLayoutHeightPolicy() == SizePolicy::MatchParent && 0 == getLayoutWeight() ) {
		Float h = getMatchParentHeight();
		matchedAxes |= PhysicalHeight;

		if ( (int)h != (int)getPixelsSize().getHeight() )
			size.setHeight( h );
	}

	if ( matchedAxes ) {
		const Sizef previous( mSize );
		setInternalPixelsSize( size, matchedAxes );
		reportOwnSizeChange( previous );
	}

	const bool hasWeights = applyHeightPolicyOnChildren();

	Float curX = mPaddingPx.Left;
	Float maxY = 0;
	// The used size is only needed to share what is left between the weights, and each walk over
	// the children reads all of them from memory again.
	const auto [freeSize, totalWeight] =
		hasWeights ? getTotalUsedSize() : std::pair<Sizei, Float>{ Sizei(), 0.f };
	WeightedSpace weighted{ 0, totalWeight };
	if ( totalWeight > 0 ) {
		const Float extent = ( getLayoutWidthPolicy() == SizePolicy::MatchParent ||
							   getLayoutWidthPolicy() == SizePolicy::Fixed )
								 ? getPixelsSize().getWidth()
								 : getMatchParentWidth();
		weighted.available = eemax(
			eefloor( extent - mPaddingPx.Left - mPaddingPx.Right - freeSize.getWidth() ), 0.f );
	}

	// A horizontal linear layout is an inline row: in right-to-left contexts its first child is
	// placed at the right. Traverse in reverse to preserve node order and physical margins,
	// then move the occupied row to the right content edge after resolving the final width.
	const bool rtl = isRTL();
	Node* child = rtl ? mChildLast : mChild;

	while ( NULL != child ) {
		if ( child->isWidget() && child->isVisible() ) {
			UIWidget* widget = static_cast<UIWidget*>( child );
			Rectf margin = widget->getLayoutPixelsMargin();

			curX += eeceil( margin.Left );

			Vector2f pos( curX, mPaddingPx.Top );

			if ( widget->getLayoutWeight() > 0 && totalWeight > 0 ) {
				const Float newSize = weighted.next( widget->getLayoutWeight() );

				widget->setPixelsWidth( newSize );
			}

			switch ( Font::getVerticalAlign( widget->getLayoutGravity() ) ) {
				case UI_VALIGN_CENTER:
					pos.y = mPaddingPx.Top +
							( getPixelsSize().getHeight() - mPaddingPx.Top - mPaddingPx.Bottom -
							  widget->getPixelsSize().getHeight() ) /
								2;
					break;
				case UI_VALIGN_BOTTOM:
					pos.y = getPixelsSize().getHeight() - mPaddingPx.Bottom -
							widget->getPixelsSize().getHeight() -
							widget->getLayoutPixelsMargin().Bottom;
					break;
				case UI_VALIGN_TOP:
				default:
					pos.y = widget->getLayoutPixelsMargin().Top + mPaddingPx.Top;
					break;
			}

			widget->setPixelsPosition( pos );

			curX += eeceil( widget->getPixelsSize().getWidth() + margin.Right );

			if ( widget->getLayoutHeightPolicy() != SizePolicy::MatchParent ) {
				maxY = eeceil( eemax( maxY, ( widget->getPixelsSize().getHeight() +
											  widget->getLayoutPixelsMargin().Top +
											  widget->getLayoutPixelsMargin().Bottom ) ) );
			}
		}

		child = rtl ? child->getPrevNode() : child->getNextNode();
	}

	maxY += mPaddingPx.Top + mPaddingPx.Bottom;

	if ( getLayoutWidthPolicy() == SizePolicy::WrapContent ) {
		curX += mPaddingPx.Right;

		if ( curX != (int)getPixelsSize().getWidth() ) {
			setInternalPixelsWidth( curX );
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
		}
	} else if ( getLayoutWidthPolicy() == SizePolicy::MatchParent ) {
		int w = getMatchParentWidth();
		if ( w != (int)getPixelsSize().getWidth() )
			setInternalPixelsWidth( w );
	}

	if ( rtl ) {
		const Float occupiedEnd =
			curX - ( getLayoutWidthPolicy() == SizePolicy::WrapContent ? mPaddingPx.Right : 0.f );
		const Float shift = getPixelsSize().getWidth() - mPaddingPx.Right - occupiedEnd;
		for ( Node* node = mChild; node; node = node->getNextNode() ) {
			if ( node->isWidget() && node->isVisible() ) {
				UIWidget* widget = node->asType<UIWidget>();
				const Vector2f position = widget->getPixelsPosition();
				widget->setPixelsPosition( position.x + shift, position.y );
			}
		}
	}

	if ( getLayoutHeightPolicy() == SizePolicy::WrapContent ) {
		Float h = fitMinMaxSizePx( Sizef( 0, maxY ) ).getHeight();
		if ( getPixelsSize().getHeight() != h ) {
			if ( !( 0 != getLayoutWeight() && getParent()->isType( UI_TYPE_LINEAR_LAYOUT ) &&
					getParent()->asType<UILinearLayout>()->getOrientation() ==
						UIOrientation::Vertical ) ) {
				if ( sizeLimits().minHeightEq.empty() ||
					 PixelDensity::dpToPx( sizeLimits().minSize.getHeight() ) < maxY ) {
					setInternalPixelsHeight( maxY );
					mPacking = false;
					packHorizontal();
					notifyLayoutAttrChangeParent( LayoutInvalidation::ParentChildChange );
				}
			}
		}
	}

	if ( getParent()->isUINode() &&
		 ( !getParent()->asType<UINode>()->ownsChildPosition() || isGravityOwner() ) ) {
		alignAgainstLayout();
	}

	mPacking = false;
}

std::pair<Sizei, Float> UILinearLayout::getTotalUsedSize() {
	Node* child = mChild;
	Sizei size( 0, 0 );
	Float totalWeight = 0;

	while ( NULL != child ) {
		if ( child->isWidget() && child->isVisible() ) {
			UIWidget* widget = static_cast<UIWidget*>( child );
			totalWeight += eemax( widget->getLayoutWeight(), 0.f );
			Rectf margin = widget->getLayoutPixelsMargin();

			// Match the leading-margin and trailing-extent rounding used while packing.
			size.x += eeceil( margin.Left );

			size.y += eeceil( margin.Top );

			if ( ( widget->getLayoutWidthPolicy() == SizePolicy::Fixed ||
				   widget->getLayoutWidthPolicy() == SizePolicy::WrapContent ) &&
				 0 == widget->getLayoutWeight() && mOrientation == UIOrientation::Horizontal )
				size.x += eeceil( widget->getPixelsSize().getWidth() + margin.Right );
			else
				size.x += eeceil( margin.Right );

			if ( ( widget->getLayoutHeightPolicy() == SizePolicy::Fixed ||
				   widget->getLayoutHeightPolicy() == SizePolicy::WrapContent ) &&
				 0 == widget->getLayoutWeight() && mOrientation == UIOrientation::Vertical )
				size.y += eeceil( widget->getPixelsSize().getHeight() + margin.Bottom );
			else
				size.y += eeceil( margin.Bottom );
		}

		child = child->getNextNode();
	}

	return { size, totalWeight };
}

std::string UILinearLayout::getPropertyString( const PropertyDefinition* propertyDef,
											   const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::Orientation:
			return getOrientation() == UIOrientation::Horizontal ? "horizontal" : "vertical";
		case PropertyId::GravityOwner:
			return isGravityOwner() ? "true" : "false";
		default:
			return UILayout::getPropertyString( propertyDef, propertyIndex );
	}
}

std::vector<PropertyId> UILinearLayout::getPropertiesImplemented() const {
	auto props = UILayout::getPropertiesImplemented();
	auto local = { PropertyId::Orientation, PropertyId::GravityOwner };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UILinearLayout::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::Orientation:
			setOrientation( String::iequals( attribute.getValue(), "horizontal" )
								? UIOrientation::Horizontal
								: UIOrientation::Vertical );
			break;
		case PropertyId::GravityOwner: {
			setGravityOwner( attribute.asBool() );
			break;
		}
		default:
			return UILayout::applyProperty( attribute );
	}

	return true;
}

Uint32 UILinearLayout::onMessage( const NodeMessage* Msg ) {
	switch ( Msg->getMsg() ) {
		case NodeMessage::LayoutAttributeChange: {
			updateLayoutOnMessage( Msg );
			return 1;
		}
	}

	return 0;
}

}} // namespace EE::UI
