#include <eepp/graphics/font.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/primitives.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/scene/actionmanager.hpp>
#include <eepp/scene/actions/fade.hpp>
#include <eepp/scene/actions/move.hpp>
#include <eepp/scene/actions/rotate.hpp>
#include <eepp/scene/actions/scale.hpp>
#include <eepp/scene/scenemanager.hpp>
#include <eepp/scene/scenenode.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/uiborderdrawable.hpp>
#include <eepp/ui/uinode.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiskin.hpp>
#include <eepp/ui/uiskinstate.hpp>
#include <eepp/ui/uistate.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uitheme.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eepp/window/engine.hpp>

namespace EE { namespace UI {

void UINode::onDefaultFontChange( Font*, Float ) {}

void UINode::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	if ( mBackground )
		mBackground->invalidate();
	if ( mForeground )
		mForeground->invalidate();
	rescaleLogicalOrigins( newDensity / oldDensity );
	if ( mPhysicalGeometry & PhysicalPositionX )
		mDpPos.x = PixelDensity::pxToDp( mPosition.x );
	if ( mPhysicalGeometry & PhysicalPositionY )
		mDpPos.y = PixelDensity::pxToDp( mPosition.y );
	if ( mUISceneNode && mUISceneNode->getRoot() == this ) {
		mSize = mUISceneNode->getLayoutViewportPixelsSize();
		mDpSize = PixelDensity::pxToDp( mSize );
		mPhysicalGeometry |= PhysicalSize;
	} else {
		if ( mPhysicalGeometry & PhysicalWidth )
			mDpSize.x = PixelDensity::pxToDp( mSize.x );
		if ( mPhysicalGeometry & PhysicalHeight )
			mDpSize.y = PixelDensity::pxToDp( mSize.y );
	}
	rebuildPixelDensityGeometry();
}

void UINode::onAfterPixelDensityLayout() {
	// A size in dp keeps within its limits at the new density, against final sizes, as setting it
	// does: one a limit changes keeps the limited size, in dp.
	// An axis a collapsed parent has no size on yet keeps its size until it has one.
	const Sizef parentSize( mParentNode ? mParentNode->getPixelsSize() : Sizef( 1.f, 1.f ) );
	const bool fitsWidth = !( mPhysicalGeometry & PhysicalWidth ) && parentSize.x > 0.f;
	const bool fitsHeight = !( mPhysicalGeometry & PhysicalHeight ) && parentSize.y > 0.f;
	setRepairedPixelsSize( mSize, ( fitsWidth ? PhysicalWidth : 0 ) |
									  ( fitsHeight ? PhysicalHeight : 0 ) );
}

void UINode::rebuildPixelDensityGeometry() {
	Transformable::setPosition(
		{ mPhysicalGeometry & PhysicalPositionX ? mPosition.x : PixelDensity::dpToPx( mDpPos.x ),
		  mPhysicalGeometry & PhysicalPositionY ? mPosition.y
												: PixelDensity::dpToPx( mDpPos.y ) } );
	mSize = { mPhysicalGeometry & PhysicalWidth ? mSize.x : PixelDensity::dpToPx( mDpSize.x ),
			  mPhysicalGeometry & PhysicalHeight ? mSize.y : PixelDensity::dpToPx( mDpSize.y ) };
	invalidateSubtreeFit();
	updateCenter();
	Node::onSizeChange();
	setDirty();
	invalidateDraw();
}

UINode::FontSizeSource UINode::explicitFontSize( Float pixels ) const {
	return { pixels,
			 mUISceneNode ? mUISceneNode->getPixelDensity() : PixelDensity::getPixelDensity() };
}

Float UINode::resolveFontSize( const FontSizeSource& source, Float density,
							   Float currentSize ) const {
	if ( source.density > 0.f )
		return source.pixels * ( density / source.density );
	return mUISceneNode ? mUISceneNode->getUIThemeManager()->getDefaultFontSize() : currentSize;
}

UINode* UINode::New() {
	return eeNew( UINode, () );
}

UINode::UINode() :
	Node(),
	mFlags( UI_NODE_DEFAULT_FLAGS ),
	mState( UIState::StateFlagNormal ),
	mDragButton( EE_BUTTON_LMASK ),
	mSkinState( NULL ),
	mBackground( NULL ),
	mForeground( NULL ),
	mBorder( NULL ),
	mSkinColor( Color::White ),
	mUISceneNode( SceneManager::instance()->getUISceneNode() ) {
	mNodeFlags |=
		NODE_FLAG_UINODE | NODE_FLAG_OVER_FIND_ALLOWED | NODE_FLAG_PROVIDES_PARENT_TREE_CONTEXT;

	if ( NULL != mUISceneNode && NULL != mUISceneNode->getRoot() )
		setParent( (Node*)mUISceneNode->getRoot() );
}

UINode::~UINode() {
	if ( mUISceneNode ) {
		mUISceneNode->removeDensityTransitionNode( this );
		mUISceneNode->cancelDensityRebind( this );
	}
	removeSkin();

	eeSAFE_DELETE( mBackground );
	eeSAFE_DELETE( mForeground );
	eeSAFE_DELETE( mBorder );

	if ( isDragging() && getEventDispatcher() )
		getEventDispatcher()->setNodeDragging( NULL );
}

void UINode::worldToNodeTranslation( Vector2f& Pos ) const {
	Node* ParentLoop = mParentNode;

	Pos -= mPosition;

	while ( NULL != ParentLoop ) {
		const Vector2f& ParentPos = ParentLoop->isUINode()
										? ParentLoop->asType<UINode>()->getPixelsPosition()
										: ParentLoop->getPosition();

		Pos -= ParentPos;

		ParentLoop = ParentLoop->getParent();
	}
}

void UINode::nodeToWorldTranslation( Vector2f& Pos ) const {
	Node* ParentLoop = mParentNode;

	while ( NULL != ParentLoop ) {
		const Vector2f& ParentPos = ParentLoop->isUINode()
										? ParentLoop->asType<UINode>()->getPixelsPosition()
										: ParentLoop->getPosition();

		Pos += ParentPos;

		ParentLoop = ParentLoop->getParent();
	}
}

void UINode::setInternalPosition( const Vector2f& Pos ) {
	mPhysicalGeometry &= ~PhysicalPosition;
	mDpPos = Pos;
	Transformable::setPosition( PixelDensity::dpToPx( Pos ) );
	invalidateParentSubtreeFit();
	setDirty();
}

void UINode::setPosition( const Vector2f& Pos ) {
	mPhysicalGeometry &= ~PhysicalPosition;
	if ( Pos != mDpPos ) {
		setInternalPosition( Pos );
		onPositionChange();
	}
}

Node* UINode::setPosition( const Float& x, const Float& y ) {
	setPosition( Vector2f( x, y ) );
	return this;
}

UINode* UINode::setPixelsPosition( const Vector2f& Pos ) {
	mPhysicalGeometry |= PhysicalPosition;
	if ( mPosition != Pos ) {
		mDpPos = PixelDensity::pxToDp( Pos );
		Transformable::setPosition( Pos );
		invalidateParentSubtreeFit();
		setDirty();
		onPositionChange();
	}
	return this;
}

UINode* UINode::setPixelsPosition( const Float& x, const Float& y ) {
	setPixelsPosition( Vector2f( x, y ) );
	return this;
}

const Vector2f& UINode::getPosition() const {
	return mDpPos;
}

const Vector2f& UINode::getPixelsPosition() const {
	return mPosition;
}

void UINode::setInternalSize( const Sizef& size ) {
	Sizef s( fitMinMaxSizeDp( size ) );
	// The axes being set are in dp from now on, whatever their size: both, unless one alone is
	// being resized. That resize is this call only: a size set from its events sets both.
	const Uint8 sizedAxes = mSizedAxes;
	mSizedAxes = PhysicalSize;
	mPhysicalGeometry &= ~sizedAxes;
	// An axis that stays in pixels is not set here: its size, in dp too, is left as it is.
	if ( mPhysicalGeometry & PhysicalWidth )
		s.x = mDpSize.x;
	if ( mPhysicalGeometry & PhysicalHeight )
		s.y = mDpSize.y;

	const Sizef logicalPixels( PixelDensity::dpToPx( s ) );
	const Sizef pixels( ( mPhysicalGeometry & PhysicalWidth ) ? mSize.x : logicalPixels.x,
						( mPhysicalGeometry & PhysicalHeight ) ? mSize.y : logicalPixels.y );
	// The pixels too: an axis that stops being in pixels can keep its dp and change size.
	if ( s != mDpSize || pixels != mSize ) {
		mDpSize = s;
		mSize = pixels;
		invalidateSubtreeFit();
		mNodeFlags |= NODE_FLAG_POLYGON_DIRTY;
		updateCenter();
		onSizeChange();
		sendCommonEvent( Event::OnSizeChange );
		invalidateDraw();
	}
}

void UINode::setInternalPixelsSize( const Sizef& size ) {
	setInternalPixelsSize( size, PhysicalSize );
}

void UINode::setInternalPixelsSize( const Sizef& size, Uint8 physicalAxes ) {
	applyInternalPixelsSize( fitMinMaxSizePx( size ), physicalAxes );
}

void UINode::setRepairedPixelsSize( const Sizef& target, Uint8 axes ) {
	const Sizef fitted( fitMinMaxSizePx( target ) );
	const Sizef size( axes & PhysicalWidth ? fitted.x : mSize.x,
					  axes & PhysicalHeight ? fitted.y : mSize.y );
	if ( size == mSize )
		return;
	const Sizef previous( mSize );
	applyInternalPixelsSize( size, 0 );
	if ( reportSizeChangeToChildren() && mSize != previous ) {
		sendParentSizeChange(
			PixelDensity::pxToDp( Vector2f( mSize.x - previous.x, mSize.y - previous.y ) ) );
	}
}

void UINode::applyInternalPixelsSize( const Sizef& s, Uint8 physicalAxes ) {
	mPhysicalGeometry |= physicalAxes;

	if ( s != mSize ) {
		// An axis this call neither sets nor changes keeps its dp, also one kept in pixels.
		const Sizef logicalSize = PixelDensity::pxToDp( s );
		if ( s.x != mSize.x || ( physicalAxes & PhysicalWidth ) )
			mDpSize.x =
				( mPhysicalGeometry & PhysicalWidth ) ? eeceil( logicalSize.x ) : logicalSize.x;
		if ( s.y != mSize.y || ( physicalAxes & PhysicalHeight ) )
			mDpSize.y =
				( mPhysicalGeometry & PhysicalHeight ) ? eeceil( logicalSize.y ) : logicalSize.y;
		mSize = s;
		invalidateSubtreeFit();
		mNodeFlags |= NODE_FLAG_POLYGON_DIRTY;
		updateCenter();
		onSizeChange();
		sendCommonEvent( Event::OnSizeChange );
		invalidateDraw();
	}
}

void UINode::setInternalPixelsSizeOfChangedAxes( const Sizef& size ) {
	const Sizef target( fitMinMaxSizePx( size ) );
	setInternalPixelsSize( size, ( target.x != mSize.x ? PhysicalWidth : 0 ) |
									 ( target.y != mSize.y ? PhysicalHeight : 0 ) );
}

Node* UINode::setSize( const Sizef& size ) {
	const Sizef previousDp( mDpSize );
	const Sizef previousPx( mSize );
	// The units change even where the size stays; only a size that changes is reported.
	setInternalSize( size );

	if ( reportSizeChangeToChildren() ) {
		if ( mDpSize != previousDp )
			sendParentSizeChange( Vector2f( mDpSize.x - previousDp.x, mDpSize.y - previousDp.y ) );
		else if ( mSize != previousPx )
			sendParentSizeChange( PixelDensity::pxToDp(
				Vector2f( mSize.x - previousPx.x, mSize.y - previousPx.y ) ) );
	}

	return this;
}

Node* UINode::setSize( const Float& Width, const Float& Height ) {
	return setSize( Vector2f( Width, Height ) );
}

UINode* UINode::setPixelsSize( const Sizef& size ) {
	const Sizef previous( mSize );
	// The units change even where the size stays; only a size that changes is reported. A resize
	// of one axis is this call only: a size set from its events sets both.
	const Uint8 sizedAxes = mSizedAxes;
	mSizedAxes = PhysicalSize;
	setInternalPixelsSize( size, sizedAxes );

	if ( mSize != previous && reportSizeChangeToChildren() )
		sendParentSizeChange(
			PixelDensity::pxToDp( Vector2f( mSize.x - previous.x, mSize.y - previous.y ) ) );

	return this;
}

UINode* UINode::setPixelsSize( const Float& x, const Float& y ) {
	return setPixelsSize( Sizef( x, y ) );
}

void UINode::setInternalPixelsWidth( const Float& width ) {
	setInternalPixelsSize( Sizef( width, mSize.y ), PhysicalWidth );
}

void UINode::setInternalPixelsHeight( const Float& height ) {
	setInternalPixelsSize( Sizef( mSize.x, height ), PhysicalHeight );
}

void UINode::setInternalWidth( const Float& width ) {
	ScopedOp sized( [this] { mSizedAxes = PhysicalWidth; }, [this] { mSizedAxes = PhysicalSize; } );
	setInternalSize( Sizef( width, mDpSize.y ) );
}

void UINode::setInternalHeight( const Float& height ) {
	ScopedOp sized( [this] { mSizedAxes = PhysicalHeight; },
					[this] { mSizedAxes = PhysicalSize; } );
	setInternalSize( Sizef( mDpSize.x, height ) );
}

UINode* UINode::setWidth( Float width ) {
	ScopedOp sized( [this] { mSizedAxes = PhysicalWidth; }, [this] { mSizedAxes = PhysicalSize; } );
	setSize( Sizef( width, mDpSize.y ) );
	return this;
}

UINode* UINode::setHeight( Float height ) {
	ScopedOp sized( [this] { mSizedAxes = PhysicalHeight; },
					[this] { mSizedAxes = PhysicalSize; } );
	setSize( Sizef( mDpSize.x, height ) );
	return this;
}

UINode* UINode::setPixelsWidth( Float width ) {
	ScopedOp sized( [this] { mSizedAxes = PhysicalWidth; }, [this] { mSizedAxes = PhysicalSize; } );
	setPixelsSize( Sizef( width, mSize.y ) );
	return this;
}

UINode* UINode::setPixelsHeight( Float height ) {
	ScopedOp sized( [this] { mSizedAxes = PhysicalHeight; },
					[this] { mSizedAxes = PhysicalSize; } );
	setPixelsSize( Sizef( mSize.x, height ) );
	return this;
}

void UINode::fitSizeToLimits() {
	// A minimum or maximum changes no unit: each axis is fitted in its own, and the size changes
	// once, both axes at a time. A size all in dp is set again, as any other.
	if ( !( mPhysicalGeometry & PhysicalSize ) ) {
		setSize( mDpSize );
		return;
	}
	const Sizef dp( fitMinMaxSizeDp( mDpSize ) );
	const Sizef px( fitMinMaxSizePx( mSize ) );
	Sizef newDp( dp );
	Sizef newPx( PixelDensity::dpToPx( dp ) );
	if ( mPhysicalGeometry & PhysicalWidth ) {
		newPx.x = px.x;
		newDp.x = eeceil( PixelDensity::pxToDp( px.x ) );
	}
	if ( mPhysicalGeometry & PhysicalHeight ) {
		newPx.y = px.y;
		newDp.y = eeceil( PixelDensity::pxToDp( px.y ) );
	}
	if ( newDp == mDpSize && newPx == mSize )
		return;

	const Sizef previousDp( mDpSize );
	const Sizef previousPx( mSize );
	mDpSize = newDp;
	mSize = newPx;
	invalidateSubtreeFit();
	mNodeFlags |= NODE_FLAG_POLYGON_DIRTY;
	updateCenter();
	onSizeChange();
	sendCommonEvent( Event::OnSizeChange );
	invalidateDraw();

	if ( reportSizeChangeToChildren() ) {
		if ( mDpSize != previousDp )
			sendParentSizeChange( Vector2f( mDpSize.x - previousDp.x, mDpSize.y - previousDp.y ) );
		else
			sendParentSizeChange( PixelDensity::pxToDp(
				Vector2f( mSize.x - previousPx.x, mSize.y - previousPx.y ) ) );
	}
}

const UINode::SizeLimits& UINode::sizeLimits() const {
	static const SizeLimits None;
	return mSizeLimits ? *mSizeLimits : None;
}

UINode::SizeLimits& UINode::ensureSizeLimits() {
	if ( !mSizeLimits )
		mSizeLimits = std::make_unique<SizeLimits>();
	return *mSizeLimits;
}

void UINode::setMinSize( const Sizef& size ) {
	if ( size != sizeLimits().minSize ) {
		ensureSizeLimits().minSize = size;
		fitSizeToLimits();
	}
}

void UINode::setMinWidth( const Float& width ) {
	if ( width != sizeLimits().minSize.x ) {
		ensureSizeLimits().minSize.x = width;
		fitSizeToLimits();
	}
}

void UINode::setMinHeight( const Float& height ) {
	if ( height != sizeLimits().minSize.y ) {
		ensureSizeLimits().minSize.y = height;
		fitSizeToLimits();
	}
}

const Sizef& UINode::getCurMinSize() const {
	return sizeLimits().minSize;
}

const std::string& UINode::getMinWidthEq() const {
	return sizeLimits().minWidthEq;
}

void UINode::setMinSizeEq( const std::string& minWidthEq, const std::string& minHeightEq ) {
	if ( sizeLimits().minWidthEq != minWidthEq || sizeLimits().minHeightEq != minHeightEq ) {
		SizeLimits& limits = ensureSizeLimits();
		limits.minWidthEq = minWidthEq;
		limits.minHeightEq = minHeightEq;

		if ( !limits.minWidthEq.empty() ) {
			limits.minSize.x = lengthFromValueAsDp( limits.minWidthEq,
													PropertyRelativeTarget::ContainingBlockWidth );
		}

		if ( !limits.minHeightEq.empty() ) {
			limits.minSize.y = lengthFromValueAsDp( limits.minHeightEq,
													PropertyRelativeTarget::ContainingBlockHeight );
		}

		fitSizeToLimits();
	}
}

void UINode::setMinWidthEq( const std::string& minWidthEq ) {
	if ( sizeLimits().minWidthEq != minWidthEq ) {
		SizeLimits& limits = ensureSizeLimits();
		limits.minWidthEq = minWidthEq;

		if ( !limits.minWidthEq.empty() ) {
			limits.minSize.x = lengthFromValueAsDp( limits.minWidthEq,
													PropertyRelativeTarget::ContainingBlockWidth );
		}

		fitSizeToLimits();
	}
}

const std::string& UINode::getMinHeightEq() const {
	return sizeLimits().minHeightEq;
}

void UINode::setMinHeightEq( const std::string& minHeightEq ) {
	if ( sizeLimits().minHeightEq != minHeightEq ) {
		SizeLimits& limits = ensureSizeLimits();
		limits.minHeightEq = minHeightEq;

		if ( !limits.minHeightEq.empty() ) {
			limits.minSize.y = lengthFromValueAsDp( limits.minHeightEq,
													PropertyRelativeTarget::ContainingBlockHeight );
		}

		fitSizeToLimits();
	}
}

const std::string& UINode::getMaxWidthEq() const {
	return sizeLimits().maxWidthEq;
}

void UINode::setMaxSizeEq( const std::string& maxWidthEq, const std::string& maxHeightEq ) {
	if ( sizeLimits().maxWidthEq != maxWidthEq || sizeLimits().maxHeightEq != maxHeightEq ) {
		SizeLimits& limits = ensureSizeLimits();
		limits.maxWidthEq = maxWidthEq;
		limits.maxHeightEq = maxHeightEq;
		if ( limits.maxWidthEq == "none" )
			limits.maxWidthEq.clear();
		if ( limits.maxHeightEq == "none" )
			limits.maxHeightEq.clear();
		fitSizeToLimits();
	}
}

void UINode::setMaxWidthEq( const std::string& maxWidthEq ) {
	if ( sizeLimits().maxWidthEq != maxWidthEq ) {
		SizeLimits& limits = ensureSizeLimits();
		limits.maxWidthEq = maxWidthEq;
		if ( limits.maxWidthEq == "none" )
			limits.maxWidthEq.clear();
		onSizeChange();
	}
}

const std::string& UINode::getMaxHeightEq() const {
	return sizeLimits().maxHeightEq;
}

void UINode::setMaxHeightEq( const std::string& maxHeightEq ) {
	if ( sizeLimits().maxHeightEq != maxHeightEq ) {
		SizeLimits& limits = ensureSizeLimits();
		limits.maxHeightEq = maxHeightEq;
		if ( limits.maxHeightEq == "none" )
			limits.maxHeightEq.clear();
		onSizeChange();
	}
}

Sizef UINode::getMinMaxSizeExtraPx() const {
	return Sizef();
}

Sizef UINode::getMaxSize() const {
	const SizeLimits& limits = sizeLimits();
	const Sizef extra( PixelDensity::pxToDp( getMinMaxSizeExtraPx() ) );
	Sizef s;

	if ( !limits.maxWidthEq.empty() ) {
		Float length =
			lengthFromValueAsDp( limits.maxWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemax( s.x, length );
	}

	if ( !limits.maxHeightEq.empty() ) {
		Float length = lengthFromValueAsDp( limits.maxHeightEq,
											PropertyRelativeTarget::ContainingBlockHeight ) +
					   extra.y;
		s.y = eemax( s.y, length );
	}

	return s;
}

Sizef UINode::getMaxSizePx() const {
	const SizeLimits& limits = sizeLimits();
	const Sizef extra( getMinMaxSizeExtraPx() );
	Sizef s;

	if ( !limits.maxWidthEq.empty() ) {
		Float length =
			lengthFromValue( limits.maxWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemax( s.x, length );
	}

	if ( !limits.maxHeightEq.empty() ) {
		Float length =
			lengthFromValue( limits.maxHeightEq, PropertyRelativeTarget::ContainingBlockHeight ) +
			extra.y;
		s.y = eemax( s.y, length );
	}

	return s;
}

Sizef UINode::getMinSize() const {
	const SizeLimits& limits = sizeLimits();
	const Sizef extra( PixelDensity::pxToDp( getMinMaxSizeExtraPx() ) );
	Sizef s;

	if ( !limits.minWidthEq.empty() ) {
		Float length =
			lengthFromValueAsDp( limits.minWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemax( s.x, length );
	}

	if ( !limits.minHeightEq.empty() ) {
		Float length = lengthFromValueAsDp( limits.minHeightEq,
											PropertyRelativeTarget::ContainingBlockHeight ) +
					   extra.y;
		s.y = eemax( s.y, length );
	}

	return s;
}

Sizef UINode::getMinSizePx() const {
	const SizeLimits& limits = sizeLimits();
	const Sizef extra( getMinMaxSizeExtraPx() );
	Sizef s;

	if ( !limits.minWidthEq.empty() ) {
		Float length =
			lengthFromValue( limits.minWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemax( s.x, length );
	}

	if ( !limits.minHeightEq.empty() ) {
		Float length =
			lengthFromValue( limits.minHeightEq, PropertyRelativeTarget::ContainingBlockHeight ) +
			extra.y;
		s.y = eemax( s.y, length );
	}

	return s;
}

Sizef UINode::fitMinMaxSizePx( const Sizef& size ) const {
	if ( !mSizeLimits )
		return Sizef( std::max( size.x, 0.f ), std::max( size.y, 0.f ) );

	const SizeLimits& limits = *mSizeLimits;
	const Sizef extra( getMinMaxSizeExtraPx() );
	Sizef s( size );

	s.x = std::max( s.x, PixelDensity::dpToPx( limits.minSize.x ) );
	s.y = std::max( s.y, PixelDensity::dpToPx( limits.minSize.y ) );

	if ( !limits.minWidthEq.empty() ) {
		Float length =
			lengthFromValue( limits.minWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemax( s.x, length );
	}

	if ( !limits.minHeightEq.empty() ) {
		Float length =
			lengthFromValue( limits.minHeightEq, PropertyRelativeTarget::ContainingBlockHeight ) +
			extra.y;
		s.y = eemax( s.y, length );
	}

	if ( !limits.maxWidthEq.empty() ) {
		Float length =
			lengthFromValue( limits.maxWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemin( s.x, length );
	}

	if ( !limits.maxHeightEq.empty() ) {
		Float length =
			lengthFromValue( limits.maxHeightEq, PropertyRelativeTarget::ContainingBlockHeight ) +
			extra.y;
		s.y = eemin( s.y, length );
	}

	// In CSS a minimum above the maximum wins over it.
	if ( mFlags & UI_HTML_ELEMENT ) {
		if ( !limits.minWidthEq.empty() ) {
			Float length =
				lengthFromValue( limits.minWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
				extra.x;
			s.x = eemax( s.x, length );
		}

		if ( !limits.minHeightEq.empty() ) {
			Float length = lengthFromValue( limits.minHeightEq,
											PropertyRelativeTarget::ContainingBlockHeight ) +
						   extra.y;
			s.y = eemax( s.y, length );
		}
	}

	return s;
}

bool UINode::isScrollable() const {
	return 0 != ( mFlags & UI_SCROLLABLE );
}

Sizef UINode::fitMinMaxSizeDp( const Sizef& size ) const {
	if ( !mSizeLimits )
		return Sizef( std::max( size.x, 0.f ), std::max( size.y, 0.f ) );

	const SizeLimits& limits = *mSizeLimits;
	const Sizef extra( PixelDensity::pxToDp( getMinMaxSizeExtraPx() ) );
	Sizef s( size );

	s.x = std::max( s.x, limits.minSize.x );
	s.y = std::max( s.y, limits.minSize.y );

	if ( !limits.minWidthEq.empty() ) {
		Float length =
			lengthFromValueAsDp( limits.minWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemax( s.x, length );
	}

	if ( !limits.minHeightEq.empty() ) {
		Float length = lengthFromValueAsDp( limits.minHeightEq,
											PropertyRelativeTarget::ContainingBlockHeight ) +
					   extra.y;
		s.y = eemax( s.y, length );
	}

	if ( !limits.maxWidthEq.empty() ) {
		Float length =
			lengthFromValueAsDp( limits.maxWidthEq, PropertyRelativeTarget::ContainingBlockWidth ) +
			extra.x;
		s.x = eemin( s.x, length );
	}

	if ( !limits.maxHeightEq.empty() ) {
		Float length = lengthFromValueAsDp( limits.maxHeightEq,
											PropertyRelativeTarget::ContainingBlockHeight ) +
					   extra.y;
		s.y = eemin( s.y, length );
	}

	// In CSS a minimum above the maximum wins over it.
	if ( mFlags & UI_HTML_ELEMENT ) {
		if ( !limits.minWidthEq.empty() ) {
			Float length = lengthFromValueAsDp( limits.minWidthEq,
												PropertyRelativeTarget::ContainingBlockWidth ) +
						   extra.x;
			s.x = eemax( s.x, length );
		}

		if ( !limits.minHeightEq.empty() ) {
			Float length = lengthFromValueAsDp( limits.minHeightEq,
												PropertyRelativeTarget::ContainingBlockHeight ) +
						   extra.y;
			s.y = eemax( s.y, length );
		}
	}

	return s;
}

void UINode::updateOriginPoint() {
	Node::updateOriginPoint();

	if ( mRotationOriginPoint.OriginType == OriginPoint::OriginEquation ) {
		if ( !mRotationOriginPoint.getXEq().empty() ) {
			mRotationOriginPoint.x = lengthFromValue( mRotationOriginPoint.getXEq(),
													  PropertyRelativeTarget::LocalBlockWidth );
		}

		if ( !mRotationOriginPoint.getYEq().empty() ) {
			mRotationOriginPoint.y = lengthFromValue( mRotationOriginPoint.getYEq(),
													  PropertyRelativeTarget::LocalBlockHeight );
		}
	}

	if ( mScaleOriginPoint.OriginType == OriginPoint::OriginEquation ) {
		if ( !mScaleOriginPoint.getXEq().empty() ) {
			mScaleOriginPoint.x = lengthFromValue( mScaleOriginPoint.getXEq(),
												   PropertyRelativeTarget::LocalBlockWidth );
		}

		if ( !mScaleOriginPoint.getYEq().empty() ) {
			mScaleOriginPoint.y = lengthFromValue( mScaleOriginPoint.getYEq(),
												   PropertyRelativeTarget::LocalBlockHeight );
		}
	}
}

Rect UINode::getRect() const {
	return Rect( Vector2i( mDpPos.x, mDpPos.y ), Sizei( mDpSize.x, mDpSize.y ) );
}

Rectf UINode::getRectBox() const {
	return Rectf( mPosition, mSize );
}

const Sizef& UINode::getSize() const {
	return mDpSize;
}

void UINode::drawHighlightFocus() {
	if ( ( mFlags & UI_HIGHLIGHT ) ||
		 ( NULL != getEventDispatcher() && mSceneNode->getHighlightFocus() &&
		   getEventDispatcher()->getFocusNode() == this ) ) {
		Primitives P;
		P.setFillMode( DRAW_LINE );
		P.setBlendMode( getBlendMode() );
		P.setColor( mSceneNode->getHighlightFocusColor() );
		P.setLineWidth( PixelDensity::dpToPxI( 1 ) );
		P.drawRectangle( getScreenBounds() );
	}
}

void UINode::drawOverNode() {
	if ( NULL != getEventDispatcher() && mSceneNode->getHighlightOver() &&
		 getEventDispatcher()->getMouseOverNode() == this ) {
		Primitives P;
		P.setFillMode( DRAW_LINE );
		P.setBlendMode( getBlendMode() );
		P.setColor( mSceneNode->getHighlightOverColor() );
		P.setLineWidth( PixelDensity::dpToPxI( 1 ) );
		P.drawRectangle( getScreenBounds() );
	}
}

void UINode::drawDroppableHovering() {
	Primitives P;
	P.setFillMode( DRAW_FILL );
	P.setBlendMode( getBlendMode() );
	P.setColor( getDroppableHoveringColor() );
	P.setLineWidth( PixelDensity::dpToPxI( 1 ) );
	P.drawRectangle( getScreenBounds() );
}

void UINode::updateDebugData() {
	if ( NULL != mSceneNode && mSceneNode->getDrawDebugData() && isWidget() &&
		 NULL != getEventDispatcher() && getEventDispatcher()->getMouseOverNode() == this ) {
		UIWidget* widget = asType<UIWidget>();

		String text = "Tag: " + String::fromUtf8( widget->getStyleSheetTag() ) + "\n";

		if ( !mId.empty() ) {
			text += "ID: " + mId + "\n";
		}

		if ( !widget->getStyleSheetClasses().empty() ) {
			text += "Classes: " + String::join( widget->getStyleSheetClasses(), ' ' ) + "\n";
		}

		if ( widget->getStyleSheetPseudoClasses() ) {
			text += "Pseudo Classes: " +
					String::join( widget->getStyleSheetPseudoClassesStrings(), ' ' ) + "\n";
		}

		text += String::format(
			"X: %.2fpx (%.2fdp) Y: %.2fpx (%.2fdp)\nW: %.2fpx (%.2fdp) H: %.2fpx (%.2fdp)",
			mPosition.x, mDpPos.x, mPosition.y, mDpPos.y, mSize.x, mDpSize.x, mSize.y, mDpSize.y );

		if ( widget->getPadding() != Rectf( 0, 0, 0, 0 ) ) {
			Rectf p( widget->getPadding() );
			text += String::format( "\npadding: %.2f %.2f %.2f %.2f", p.Top, p.Right, p.Bottom,
									p.Left );
		}

		if ( widget->getLayoutMargin() != Rectf( 0, 0, 0, 0 ) ) {
			Rectf m( widget->getLayoutMargin() );
			text +=
				String::format( "\nmargin: %.2f %.2f %.2f %.2f", m.Top, m.Right, m.Bottom, m.Left );
		}

		widget->setTooltipText( text );
	}
}

void UINode::drawBox() {
	if ( NULL != mSceneNode && mSceneNode->getDrawBoxes() ) {
		Primitives P;
		P.setFillMode( DRAW_LINE );
		P.setBlendMode( getBlendMode() );
		P.setColor( Color::fromPointer( this ) );
		P.setLineWidth( PixelDensity::dpToPxI( 1 ) );
		P.drawRectangle( getScreenBounds() );
	}
}

void UINode::drawSkin() {
	if ( NULL != mSkinState ) {
		mSkinState->setStateColor( mSkinState->getCurrentState(), mSkinColor );

		if ( mFlags & UI_SKIN_KEEP_SIZE_ON_DRAW ) {
			Sizef rSize =
				PixelDensity::dpToPx( getSkinSize( getSkin(), mSkinState->getCurrentState() ) );
			Sizef diff = ( mSize - rSize ) * 0.5f;

			mSkinState->draw( std::trunc( mScreenPos.x ) + eefloor( diff.x ),
							  std::trunc( mScreenPos.y ) + eefloor( diff.y ),
							  eefloor( rSize.getWidth() ), eefloor( rSize.getHeight() ),
							  (Uint32)mAlpha );
		} else {
			mSkinState->draw( std::trunc( mScreenPos.x ), std::trunc( mScreenPos.y ),
							  eefloor( mSize.getWidth() ), eefloor( mSize.getHeight() ),
							  (Uint32)mAlpha );
		}
	}
}

void UINode::draw() {}

Uint32 UINode::onMouseDown( const Vector2i& position, const Uint32& flags ) {
	if ( NULL != getEventDispatcher() && !getEventDispatcher()->isNodeDragging() &&
		 !( getEventDispatcher()->getLastPressTrigger() & mDragButton ) &&
		 ( flags & mDragButton ) && isDragEnabled() && !isDragging() ) {
		startDragging( position.asFloat() );
	}

	pushState( UIState::StatePressed );

	return Node::onMouseDown( position, flags );
}

Uint32 UINode::onMouseUp( const Vector2i& Pos, const Uint32& Flags ) {
	if ( isDragEnabled() && isDragging() && ( Flags & mDragButton ) ) {
		setDragging( false );

		if ( NULL != getEventDispatcher() )
			getEventDispatcher()->setNodeDragging( NULL );
	}

	popState( UIState::StatePressed );

	return Node::onMouseUp( Pos, Flags );
}

Uint32 UINode::onCalculateDrag( const Vector2f& position, const Uint32& flags ) {
	if ( isDragEnabled() && isDragging() && NULL != getEventDispatcher() ) {
		EventDispatcher* eventDispatcher = getEventDispatcher();

		if ( !( flags /*press trigger*/ & mDragButton ) ) {
			setDragging( false );
			eventDispatcher->setNodeDragging( NULL );
			return 1;
		}

		Vector2f pos( eefloor( position.x ), eefloor( position.y ) );
		if ( mDragPoint != pos && ( std::abs( mDragPoint.x - pos.x ) > 1.f ||
									std::abs( mDragPoint.y - pos.y ) > 1.f ) ) {
			Sizef dragDiff;
			dragDiff.x = ( mFlags & UI_DRAG_HORIZONTAL ) ? (Float)( mDragPoint.x - pos.x ) : 0;
			dragDiff.y = ( mFlags & UI_DRAG_VERTICAL ) ? (Float)( mDragPoint.y - pos.y ) : 0;

			if ( onDrag( pos, flags, dragDiff ) ) {
				setPixelsPosition( mPosition - dragDiff );
				mDragPoint = pos;
				eventDispatcher->setNodeDragging( this );
			}
		}
	}

	return 1;
}

Uint32 UINode::onValueChange() {
	sendCommonEvent( Event::OnValueChange );
	invalidateDraw();
	return 1;
}

Uint32 UINode::getHorizontalAlign() const {
	return mFlags & UI_HALIGN_MASK;
}

UINode* UINode::setHorizontalAlign( Uint32 halign ) {
	setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );
	mFlags &= ~UI_HALIGN_MASK;
	mFlags |= halign & UI_HALIGN_MASK;

	onAlignChange();
	return this;
}

Uint32 UINode::getVerticalAlign() const {
	return mFlags & UI_VALIGN_MASK;
}

UINode* UINode::setVerticalAlign( Uint32 valign ) {
	mFlags &= ~UI_VALIGN_MASK;
	mFlags |= valign & UI_VALIGN_MASK;

	onAlignChange();
	return this;
}

UINode* UINode::setGravity( Uint32 hvalign ) {
	setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );
	mFlags &= ~( UI_VALIGN_MASK | UI_HALIGN_MASK );
	mFlags |= ( hvalign & ( UI_VALIGN_MASK | UI_HALIGN_MASK ) );

	onAlignChange();
	return this;
}

UINodeDrawable* UINode::setBackgroundFillEnabled( bool enabled ) {
	const bool changed = enabled != ( 0 != ( mFlags & UI_FILL_BACKGROUND ) );
	writeFlag( UI_FILL_BACKGROUND, enabled ? 1 : 0 );

	if ( enabled && NULL == mBackground ) {
		getBackground();
	}

	if ( changed )
		invalidateDraw();

	return mBackground;
}

UINode* UINode::setBackgroundDrawable( DrawablePtr drawable, int index ) {
	setBackgroundFillEnabled( true )->setDrawable( index, std::move( drawable ) );
	return this;
}

UINode* UINode::setBackgroundDrawable( const std::string& drawable, int index ) {
	setBackgroundFillEnabled( true )->setDrawable( index, drawable );
	return this;
}

UINode* UINode::setBackgroundColor( const Color& color ) {
	setBackgroundFillEnabled( true )->setBackgroundColor( color );
	return this;
}

UINode* UINode::setBackgroundTint( const Color& color, int index ) {
	setBackgroundFillEnabled( true )->setDrawableColor( index, color );
	return this;
}

UINode* UINode::setBackgroundPositionX( const std::string& positionX, int index ) {
	setBackgroundFillEnabled( true )->setDrawablePositionX( index, positionX );
	return this;
}

UINode* UINode::setBackgroundPositionY( const std::string& positionY, int index ) {
	setBackgroundFillEnabled( true )->setDrawablePositionY( index, positionY );
	return this;
}

UINode* UINode::setBackgroundRepeat( const std::string& repeatRule, int index ) {
	setBackgroundFillEnabled( true )->setDrawableRepeat( index, repeatRule );
	return this;
}

UINode* UINode::setBackgroundSize( const std::string& size, int index ) {
	setBackgroundFillEnabled( true )->setDrawableSize( index, size );
	return this;
}

UINode* UINode::setBackgroundOrigin( const std::string& origin, int index ) {
	setBackgroundFillEnabled( true )->setDrawableOrigin( index, origin );
	return this;
}

UINode* UINode::setBackgroundClip( const std::string& clip, int index ) {
	setBackgroundFillEnabled( true )->setDrawableClip( index, clip );
	return this;
}

UINode* UINode::setBackgroundAttachment( const std::string& attachment, int index ) {
	setBackgroundFillEnabled( true )->setDrawableAttachment( index, attachment );
	return this;
}

Color UINode::getBackgroundColor() const {
	return NULL != mBackground ? mBackground->getBackgroundColor() : Color::Transparent;
}

Color UINode::getBackgroundTint( int index ) const {
	return mBackground ? mBackground->getLayer( index )->getColor() : Color::White;
}

UINode* UINode::setBorderRadius( const unsigned int& corners ) {
	setBorderEnabled( true )->setRadius( corners );
	setBackgroundFillEnabled( true )->setBorderRadius( corners );
	return this;
}

UINode* UINode::setTopLeftRadius( const std::string& radius ) {
	setBorderEnabled( true )->setTopLeftRadius( radius );
	setBackgroundFillEnabled( true )->getBackgroundDrawable().setTopLeftRadius( radius );
	return this;
}

UINode* UINode::setTopRightRadius( const std::string& radius ) {
	setBorderEnabled( true )->setTopRightRadius( radius );
	setBackgroundFillEnabled( true )->getBackgroundDrawable().setTopRightRadius( radius );
	return this;
}

UINode* UINode::setBottomLeftRadius( const std::string& radius ) {
	setBorderEnabled( true )->setBottomLeftRadius( radius );
	setBackgroundFillEnabled( true )->getBackgroundDrawable().setBottomLeftRadius( radius );
	return this;
}

UINode* UINode::setBottomRightRadius( const std::string& radius ) {
	setBorderEnabled( true )->setBottomRightRadius( radius );
	setBackgroundFillEnabled( true )->getBackgroundDrawable().setBottomRightRadius( radius );
	return this;
}

Uint32 UINode::getBorderRadius() const {
	return NULL != mBorder ? mBorder->getRadius() : 0;
}

UINodeDrawable* UINode::setForegroundFillEnabled( bool enabled ) {
	const bool changed = enabled != ( 0 != ( mFlags & UI_FILL_FOREGROUND ) );
	writeFlag( UI_FILL_FOREGROUND, enabled ? 1 : 0 );

	if ( enabled && NULL == mForeground ) {
		getForeground();
	}

	if ( changed )
		invalidateDraw();

	return mForeground;
}

UINode* UINode::setForegroundDrawable( DrawablePtr drawable, int index ) {
	setForegroundFillEnabled( true )->setDrawable( index, std::move( drawable ) );
	return this;
}

UINode* UINode::setForegroundDrawable( const std::string& drawable, int index ) {
	setForegroundFillEnabled( true )->setDrawable( index, drawable );
	return this;
}

Color UINode::getForegroundColor() const {
	return NULL != mForeground ? mForeground->getBackgroundColor() : Color::Transparent;
}

Color UINode::getForegroundTint( int index ) const {
	return mForeground ? mForeground->getLayer( index )->getColor() : Color::White;
}

UINode* UINode::setForegroundColor( const Color& color ) {
	setForegroundFillEnabled( true )->setBackgroundColor( color );
	return this;
}

UINode* UINode::setForegroundTint( const Color& color, int index ) {
	setForegroundFillEnabled( true )->setDrawableColor( index, color );
	return this;
}

UINode* UINode::setForegroundPositionX( const std::string& positionX, int index ) {
	setForegroundFillEnabled( true )->setDrawablePositionX( index, positionX );
	return this;
}

UINode* UINode::setForegroundPositionY( const std::string& positionY, int index ) {
	setForegroundFillEnabled( true )->setDrawablePositionY( index, positionY );
	return this;
}

UINode* UINode::setForegroundRepeat( const std::string& repeatRule, int index ) {
	setForegroundFillEnabled( true )->setDrawableRepeat( index, repeatRule );
	return this;
}

UINode* UINode::setForegroundSize( const std::string& size, int index ) {
	setForegroundFillEnabled( true )->setDrawableSize( index, size );
	return this;
}

UINode* UINode::setForegroundRadius( const unsigned int& corners ) {
	setForegroundFillEnabled( true )->setBorderRadius( corners );
	return this;
}

Uint32 UINode::getForegroundRadius() const {
	return NULL != mForeground ? mForeground->getBorderRadius() : 0;
}

UINode* UINode::setForegroundTopLeftRadius( const std::string& radius ) {
	setForegroundFillEnabled( true )->getBackgroundDrawable().setTopLeftRadius( radius );
	return this;
}

UINode* UINode::setForegroundTopRightRadius( const std::string& radius ) {
	setForegroundFillEnabled( true )->getBackgroundDrawable().setTopRightRadius( radius );
	return this;
}

UINode* UINode::setForegroundBottomLeftRadius( const std::string& radius ) {
	setForegroundFillEnabled( true )->getBackgroundDrawable().setBottomLeftRadius( radius );
	return this;
}

UINode* UINode::setForegroundBottomRightRadius( const std::string& radius ) {
	setForegroundFillEnabled( true )->getBackgroundDrawable().setBottomRightRadius( radius );
	return this;
}

const Sizef& UINode::getForegroundTopLeftRadius() const {
	static const Sizef zero;
	if ( NULL != mForeground )
		return mForeground->getBackgroundDrawable().getRadiuses().topLeft;
	return zero;
}

const Sizef& UINode::getForegroundTopRightRadius() const {
	static const Sizef zero;
	if ( NULL != mForeground )
		return mForeground->getBackgroundDrawable().getRadiuses().topRight;
	return zero;
}

const Sizef& UINode::getForegroundBottomLeftRadius() const {
	static const Sizef zero;
	if ( NULL != mForeground )
		return mForeground->getBackgroundDrawable().getRadiuses().bottomLeft;
	return zero;
}

const Sizef& UINode::getForegroundBottomRightRadius() const {
	static const Sizef zero;
	if ( NULL != mForeground )
		return mForeground->getBackgroundDrawable().getRadiuses().bottomRight;
	return zero;
}

UIBorderDrawable* UINode::setBorderEnabled( bool enabled ) const {
	// Getters call this too, so it can't invalidate unless something changed.
	const bool changed = enabled != ( 0 != ( mFlags & UI_BORDER ) );
	const_cast<UINode*>( this )->writeFlag( UI_BORDER, enabled ? 1 : 0 );

	if ( enabled && NULL == mBorder ) {
		getBorder();

		if ( NULL == mBackground ) {
			getBackground();
		}
	}

	if ( changed )
		const_cast<UINode*>( this )->invalidateDraw();

	return NULL != mBorder ? mBorder : NULL;
}

UINode* UINode::setBorderColor( const Color& color ) {
	auto* border = setBorderEnabled( true );
	if ( border->getColor() != color ) {
		border->setColor( color );
		invalidateDraw();
	}
	return this;
}

Color UINode::getBorderColor() {
	return setBorderEnabled( true )->getColor();
}

UINode* UINode::setBorderWidth( const unsigned int& width ) {
	setBorderEnabled( true )->setLineWidth( width );
	return this;
}

Float UINode::getBorderWidth() const {
	return NULL != mBorder ? mBorder->getLineWidth() : 1.f;
}

UINode* UINode::setFlags( const Uint64& flags ) {
	if ( NULL == mBackground && ( flags & UI_FILL_BACKGROUND ) )
		setBackgroundFillEnabled( true );

	if ( NULL == mForeground && ( flags & UI_FILL_FOREGROUND ) )
		setForegroundFillEnabled( true );

	if ( NULL == mBorder && ( flags & UI_BORDER ) )
		setBorderEnabled( true );

	UIStyle::onFlagsChange( mFlags, mFlags | flags );
	mFlags |= flags;

	// Setting physical alignment bits replaces a logical (start/end) alignment. UI_HALIGN_LEFT
	// is zero and therefore undetectable here; setHorizontalAlign() handles it.
	if ( Font::getHorizontalAlign( flags ) )
		setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );

	if ( Font::getHorizontalAlign( flags ) || Font::getVerticalAlign( flags ) ) {
		onAlignChange();
	}

	return this;
}

UINode* UINode::unsetFlags( const Uint64& flags ) {
	if ( flags & UI_HALIGN_MASK )
		setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );
	UIStyle::onFlagsChange( mFlags, mFlags & ~flags );
	mFlags &= ~flags;

	if ( Font::getHorizontalAlign( flags ) || Font::getVerticalAlign( flags ) ) {
		onAlignChange();
	}

	return this;
}

UINode* UINode::resetFlags( Uint64 newFlags ) {
	setLogicalAlignSlot( LogicalAlignSlot::Gravity, UIHorizontalAlignment::Left );
	UIStyle::onFlagsChange( mFlags, newFlags );
	mFlags = newFlags;
	return this;
}

void UINode::drawBackground() {
	if ( ( mFlags & UI_FILL_BACKGROUND ) && NULL != mBackground ) {
		mBackground->draw( mScreenPos.trunc(), mSize.floor(), mAlpha );
	}
}

void UINode::drawForeground() {
	if ( ( mFlags & UI_FILL_FOREGROUND ) && NULL != mForeground ) {
		mForeground->draw( mScreenPos.trunc(), mSize.floor(), (Uint32)mAlpha );
	}
}

void UINode::drawBorder() {
	if ( ( mFlags & UI_BORDER ) && NULL != mBorder ) {
		mBorder->setAlpha( mAlpha );
		mBorder->draw( mScreenPos.trunc(), mSize.floor() );
	}
}

void UINode::smartClipStart( const ClipType& reqClipType, bool needsClipPlanes ) {
	if ( mClip.getClipType() != reqClipType )
		return;
	switch ( mClip.getClipType() ) {
		case ClipType::PaddingBox: {
			const Rectf& pd = getPixelsPadding();
			clipSmartEnable( mScreenPos.x + pd.Left, mScreenPos.y + pd.Top,
							 mSize.getWidth() - pd.Left - pd.Right,
							 mSize.getHeight() - pd.Top - pd.Bottom, needsClipPlanes );
			break;
		}
		case ClipType::ContentBox: {
			clipSmartEnable( mScreenPos.x, mScreenPos.y, mSize.getWidth(), mSize.getHeight(),
							 needsClipPlanes );
			break;
		}
		case ClipType::BorderBox: {
			Rectf borderDiff;
			if ( mBorder )
				borderDiff = mBorder->getBorderBoxDiff();
			clipSmartEnable( mScreenPos.x + borderDiff.Left, mScreenPos.y + borderDiff.Top,
							 mSize.getWidth() + borderDiff.Right,
							 mSize.getHeight() + borderDiff.Bottom, needsClipPlanes );
			break;
		}
		case ClipType::None: {
			break;
		}
	}
}

void UINode::smartClipEnd( const ClipType& reqClipType, bool needsClipPlanes ) {
	if ( mVisible && isClipped() && mClip.getClipType() == reqClipType ) {
		clipEnd( needsClipPlanes );
	}
}

void UINode::smartClipStart( const ClipType& reqClipType ) {
	smartClipStart( reqClipType, isMeOrParentTreeScaledOrRotatedOrFrameBuffer() );
}

void UINode::smartClipEnd( const ClipType& reqClipType ) {
	smartClipEnd( reqClipType, isMeOrParentTreeScaledOrRotatedOrFrameBuffer() );
}

Color UINode::getDroppableHoveringColor() {
	const PropertyDefinition* def =
		StyleSheetSpecification::instance()->getProperty( "droppable-hovering-color" );
	Color color = Color::fromString( def->getDefaultValue() );
	if ( isWidget() ) {
		UIWidget* widget = asType<UIWidget>();
		std::string colorString = widget->getPropertyString( def );
		if ( !colorString.empty() ) {
			color = Color::fromString( colorString );
		} else {
			colorString = mUISceneNode->getRoot()->getPropertyString( def );
			if ( !colorString.empty() )
				color = Color::fromString( colorString );
		}
	}
	return color;
}

void UINode::nodeDraw() {
	if ( mVisible ) {
		if ( mNodeFlags & NODE_FLAG_POSITION_DIRTY )
			updateScreenPos();

		if ( mNodeFlags & NODE_FLAG_POLYGON_DIRTY )
			updateWorldPolygon();

		const bool intersected = mWorldBounds.intersect( mUISceneNode->getVisibleWorldBounds() );

		// Nothing of this node or below it can be seen: don't walk the subtree. Long scrolled
		// content keeps most of its nodes out of view, and visiting them costs more than drawing
		// the rest.
		if ( !intersected && !( mNodeFlags & NODE_FLAG_DROPPABLE_HOVERING ) &&
			 ( isClipped() || subtreeFitsBounds() ) )
			return;

		matrixSet();

		bool needsClipPlanes =
			mClip.getClipType() != ClipType::None && isMeOrParentTreeScaledOrRotatedOrFrameBuffer();

		if ( intersected && 0.f != mAlpha )
			drawShadow();

		smartClipStart( ClipType::BorderBox, needsClipPlanes );

		if ( intersected ) {
			smartClipStart( ClipType::ContentBox, needsClipPlanes );

			if ( 0.f != mAlpha ) {
				drawBackground();

				drawSkin();
			}

			smartClipStart( ClipType::PaddingBox, needsClipPlanes );

			draw();

			drawChildren();

			smartClipEnd( ClipType::PaddingBox, needsClipPlanes );

			if ( 0.f != mAlpha )
				drawForeground();

			smartClipEnd( ClipType::ContentBox, needsClipPlanes );
		} else if ( !isClipped() ) {
			drawChildren();
		}

		if ( intersected )
			drawBorder();

		if ( mNodeFlags & NODE_FLAG_DROPPABLE_HOVERING )
			drawDroppableHovering();

		if ( intersected ) {
			drawHighlightFocus();

			drawOverNode();

			updateDebugData();

			drawBox();
		}

		smartClipEnd( ClipType::BorderBox, needsClipPlanes );

		matrixUnset();
	}
}

void UINode::drawShadow() {}

void UINode::clearForeground() {
	eeSAFE_DELETE( mForeground );
}

void UINode::clearBackground() {
	eeSAFE_DELETE( mBackground );
}

const ClipType& UINode::getClipType() const {
	return mClip.getClipType();
}

UINode* UINode::setClipType( const ClipType& clipType ) {
	if ( mClip.getClipType() != clipType ) {
		mClip.setClipType( clipType );
		if ( mClip.getClipType() != ClipType::None ) {
			clipEnable();
		} else {
			clipDisable();
		}
	}
	return this;
}

bool UINode::hasBorder() const {
	return ( mFlags & UI_BORDER ) != 0;
}

const Rectf& UINode::getPixelsPadding() const {
	static const Rectf Zero{};
	return Zero;
}

UINodeDrawable* UINode::getBackground() const {
	if ( NULL == mBackground ) {
		mBackground = UINodeDrawable::New( const_cast<UINode*>( this ) );
		if ( mFlags & UI_HTML_ELEMENT )
			mBackground->setBackgroundMode( BackgroundMode::Html );
	}

	return mBackground;
}

bool UINode::hasBackground() const {
	return mBackground != nullptr;
}

UINodeDrawable* UINode::getForeground() const {
	if ( NULL == mForeground ) {
		mForeground = UINodeDrawable::New( const_cast<UINode*>( this ) );
	}

	return mForeground;
}

bool UINode::hasForeground() const {
	return mForeground != nullptr;
}

UIBorderDrawable* UINode::getBorder() const {
	if ( NULL == mBorder ) {
		mBorder = UIBorderDrawable::New( this );
		mBorder->setColor( Color::Transparent );
		if ( mFlags & UI_HTML_ELEMENT ) {
			// CSS border-style has an initial value of none. Non-HTML eepp widgets retain the
			// framework's legacy solid programmatic-border default.
			mBorder->setLeftStyle( "none" );
			mBorder->setRightStyle( "none" );
			mBorder->setTopStyle( "none" );
			mBorder->setBottomStyle( "none" );
		}
		// mBorder->setLineWidth( PixelDensity::dpToPx( 1 ) );
	}

	return mBorder;
}

void UINode::setThemeByName( const std::string& Theme ) {
	setTheme( getUISceneNode()->getUIThemeManager()->getByName( Theme ) );
}

void UINode::setTheme( UITheme* Theme ) {
	setThemeSkin( Theme, "widget" );
}

UINode* UINode::setThemeSkin( const std::string& skinName ) {
	return setThemeSkin( getUISceneNode()->getUIThemeManager()->getDefaultTheme(), skinName );
}

UINode* UINode::setThemeSkin( UITheme* Theme, const std::string& skinName ) {
	if ( NULL != Theme ) {
		setSkin( Theme->getSkin( skinName ) );
	}

	return this;
}

UINode* UINode::setSkin( const UISkin& Skin ) {
	removeSkin();
	mSkinState = UISkinState::New( Skin.cloneSkin() );

	onThemeLoaded();

	return this;
}

UINode* UINode::setSkin( UISkin* skin ) {
	if ( NULL != skin ) {
		if ( NULL != mSkinState && mSkinState->getSkin() == skin )
			return this;

		Uint32 InitialState = UIState::StateFlagNormal;

		if ( NULL != mSkinState ) {
			InitialState = mSkinState->getState();
		}

		removeSkin();

		mSkinState = UISkinState::New( skin->cloneSkin() );
		mSkinState->setState( InitialState );

		onThemeLoaded();
	} else {
		removeSkin();
	}

	return this;
}

UINode* UINode::setSkinColor( const Color& color ) {
	if ( color != mSkinColor ) {
		mSkinColor = color;
		invalidateDraw();
	}
	return this;
}

const Color& UINode::getSkinColor() const {
	return mSkinColor;
}

void UINode::removeSkin() {
	eeSAFE_DELETE( mSkinState );
}

void UINode::onStateChange() {
	invalidateDraw();
}

void UINode::onEnabledChange() {
	if ( !mEnabled ) {
		pushState( UIState::StateDisabled );
	} else {
		popState( UIState::StateDisabled );
	}

	Node::onEnabledChange();
}

void UINode::onAlignChange() {
	invalidateDraw();
}

UINode* UINode::setHorizontalAlignment( UIHorizontalAlignment alignment ) {
	const Uint32 physical = resolveHorizontalAlignment( alignment, getDirection() );
	const bool changed = ( mFlags & UI_HALIGN_MASK ) != physical;
	setLogicalAlignSlot( LogicalAlignSlot::Gravity, alignment );
	mFlags &= ~UI_HALIGN_MASK;
	mFlags |= physical;
	if ( changed )
		onAlignChange();
	return this;
}

UIHorizontalAlignment UINode::getHorizontalAlignment() const {
	UIHorizontalAlignment logical = getLogicalAlignSlot( LogicalAlignSlot::Gravity );
	return isLogicalAlignment( logical ) ? logical : horizontalAlignmentFromFlags( mFlags );
}

UIHorizontalAlignment UINode::getLogicalAlignSlot( LogicalAlignSlot slot ) const {
	const Uint8 shift = static_cast<Uint8>( slot ) * LogicalAlignSlotBits;
	switch ( ( mLogicalAlign >> shift ) & LogicalAlignSlotMask ) {
		case 1:
			return UIHorizontalAlignment::Start;
		case 2:
			return UIHorizontalAlignment::End;
		default:
			return UIHorizontalAlignment::Left;
	}
}

void UINode::setLogicalAlignSlot( LogicalAlignSlot slot, UIHorizontalAlignment alignment ) {
	const Uint8 shift = static_cast<Uint8>( slot ) * LogicalAlignSlotBits;
	Uint8 value = 0;
	if ( alignment == UIHorizontalAlignment::Start )
		value = 1;
	else if ( alignment == UIHorizontalAlignment::End )
		value = 2;
	mLogicalAlign = ( mLogicalAlign & ~( LogicalAlignSlotMask << shift ) ) | ( value << shift );
}

bool UINode::resolveLogicalAlignSlot( LogicalAlignSlot slot, Uint32& physical ) {
	const UIHorizontalAlignment logical = getLogicalAlignSlot( slot );
	if ( !isLogicalAlignment( logical ) )
		return false;
	const Uint32 current = physical & UI_HALIGN_MASK;
	if ( current != resolveHorizontalAlignment( logical, UIDirection::LeftToRight ) &&
		 current != resolveHorizontalAlignment( logical, UIDirection::RightToLeft ) ) {
		setLogicalAlignSlot( slot, UIHorizontalAlignment::Left );
		return false;
	}
	physical = resolveHorizontalAlignment( logical, getDirection() );
	return true;
}

UINode* UINode::setDirection( UIDirection direction ) {
	return setDirectionOverride( direction == UIDirection::RightToLeft
									 ? UIDirectionValue::RightToLeft
									 : UIDirectionValue::LeftToRight );
}

UINode* UINode::setDirectionOverride( UIDirectionValue direction ) {
	if ( getDirectionOverride() != direction || getDocumentDirectionOverride() != direction )
		applyDirectionOverride( direction, true );
	return this;
}

void UINode::storeDocumentDirectionOverride( UIDirectionValue direction ) {
	mLogicalAlign =
		( mLogicalAlign & ~DocumentDirectionMask ) |
		( ( static_cast<Uint8>( direction ) & DirectionSpecifiedMask ) << DocumentDirectionShift );
}

void UINode::applyDirectionOverride( UIDirectionValue direction, bool updateDocumentDirection ) {
	if ( updateDocumentDirection )
		storeDocumentDirectionOverride( direction );
	else if ( getDirectionOverride() == direction )
		return;
	mDirectionState = ( mDirectionState & ~DirectionSpecifiedMask ) |
					  ( static_cast<Uint8>( direction ) & DirectionSpecifiedMask );
	refreshEffectiveDirection();
}

UINode* UINode::clearDirectionOverride() {
	return setDirectionOverride( UIDirectionValue::Inherit );
}

TextDirection UINode::getTextBaseDirection() const {
	return isDirectionExplicit() ? toTextDirection( getDirection() ) : TextDirection::Unspecified;
}

UINode* UINode::setMirrorOnRTL( bool mirror ) {
	if ( mirror == isMirroredOnRTL() )
		return this;
	if ( mirror )
		mDirectionState |= DirectionMirrorRequested;
	else
		mDirectionState &= ~DirectionMirrorRequested;
	updateLogicalDirectionState();
	return this;
}

void UINode::updateLogicalDirectionState() {
	Uint32 halign = mFlags & UI_HALIGN_MASK;
	if ( resolveLogicalAlignSlot( LogicalAlignSlot::Gravity, halign ) &&
		 halign != ( mFlags & UI_HALIGN_MASK ) ) {
		mFlags = ( mFlags & ~UI_HALIGN_MASK ) | halign;
		onAlignChange();
	}

	const bool wantMirror = isMirroredOnRTL() && isRTL();
	if ( wantMirror != ( ( mDirectionState & DirectionMirrorApplied ) != 0 ) ) {
		if ( wantMirror )
			mDirectionState |= DirectionMirrorApplied;
		else
			mDirectionState &= ~DirectionMirrorApplied;
		setScale( Vector2f( -getScale().x, getScale().y ) );
	}
}

void UINode::onDirectionChanged() {
	// Layers placed at start or end move to the other edge.
	if ( mBackground )
		mBackground->invalidate();
	if ( mForeground )
		mForeground->invalidate();
	invalidateDraw();
	sendCommonEvent( Event::OnDirectionChange );
}

void UINode::refreshEffectiveDirection() {
	const auto direction = getDirectionOverride();
	const auto documentDirection = getDocumentDirectionOverride();
	Uint8 inherited = 0;
	if ( direction == UIDirectionValue::Inherit ||
		 documentDirection == UIDirectionValue::Inherit ) {
		// Both directions inherit from the same UI ancestor, within the current scene.
		for ( Node* parent = getDirectionParent(); parent && !parent->isSceneNode();
			  parent = parent->getParent() ) {
			if ( parent->isUINode() ) {
				inherited = parent->asType<UINode>()->mDirectionState;
				break;
			}
		}
	}

	Uint8 effective;
	switch ( direction ) {
		case UIDirectionValue::RightToLeft:
			effective = DirectionEffectiveRTL | DirectionEffectiveExplicit;
			break;
		case UIDirectionValue::LeftToRight:
			effective = DirectionEffectiveExplicit;
			break;
		case UIDirectionValue::Inherit:
		default:
			effective = inherited & DirectionEffectiveMask;
			break;
	}

	if ( documentDirection == UIDirectionValue::RightToLeft ||
		 ( documentDirection == UIDirectionValue::Inherit &&
		   ( inherited & DocumentDirectionRTL ) ) )
		effective |= DocumentDirectionRTL;

	const Uint8 changed = ( mDirectionState ^ effective ) & InheritedDirectionMask;
	if ( !changed )
		return;

	const bool propagationPending = ( mDirectionState & DirectionPropagationPending ) != 0;
	mDirectionState =
		( mDirectionState & ~InheritedDirectionMask ) | effective | DirectionPropagationPending;
	if ( ( changed & DocumentDirectionRTL ) && isWidget() ) {
		if ( auto* style = asType<UIWidget>()->getUIStyle() )
			style->onDocumentDirectionChanged();
	}
	if ( changed & DirectionEffectiveMask ) {
		updateLogicalDirectionState();
		onDirectionChanged();
	} else {
		// Owned menus inherit document direction through their owner, outside the subtree.
		sendCommonEvent( Event::OnDirectionChange );
	}
	propagateDirectionToChildren( this );
	if ( !propagationPending )
		mDirectionState &= ~DirectionPropagationPending;
}

void UINode::propagateDirectionToChildren( Node* node ) {
	Node* child = node->getFirstChild();
	while ( child ) {
		if ( child->isUINode() ) {
			// Children with their own override keep their direction and stop the propagation.
			child->asType<UINode>()->refreshEffectiveDirection();
		} else if ( !child->isSceneNode() ) {
			propagateDirectionToChildren( child );
		}
		child = child->getNextNode();
	}
}

void UINode::pushState( const Uint32& State, bool emitEvent ) {
	if ( !( mState & ( 1 << State ) ) ) {
		mState |= 1 << State;

		if ( NULL != mSkinState )
			mSkinState->pushState( State );

		if ( emitEvent ) {
			onStateChange();

			if ( mState & UIState::StateFlagFocusWithin )
				sendCommonEvent( Event::OnFocusWithin );
		} else {
			invalidateDraw();
		}
	}
}

void UINode::popState( const Uint32& State, bool emitEvent ) {
	if ( mState & ( 1 << State ) ) {
		mState &= ~( 1 << State );

		if ( NULL != mSkinState )
			mSkinState->popState( State );

		if ( emitEvent ) {
			onStateChange();

			if ( mState & UIState::StateFlagFocusWithin )
				sendCommonEvent( Event::OnFocusWithinLoss );
		} else {
			invalidateDraw();
		}
	}
}

void UINode::setThemeToChildren( UITheme* Theme ) {
	Node* ChildLoop = mChild;

	while ( NULL != ChildLoop ) {
		if ( ChildLoop->isUINode() ) {
			UINode* node = static_cast<UINode*>( ChildLoop );
			node->setThemeToChildren( Theme );
			node->setTheme( Theme ); // First set the theme to children to let the father override
									 // the children forced themes
		}

		ChildLoop = ChildLoop->getNextNode();
	}
}

UISkin* UINode::getSkin() const {
	if ( NULL != mSkinState )
		return mSkinState->getSkin();

	return NULL;
}

void UINode::writeFlag( const Uint64& Flag, const Uint32& Val ) {
	const Uint64 flags = Val ? mFlags | Flag : mFlags & ~Flag;
	UIStyle::onFlagsChange( mFlags, flags );
	mFlags = flags;
}

void UINode::applyDefaultTheme() {
	getUISceneNode()->getUIThemeManager()->applyDefaultTheme( this );
}

Rectf UINode::makePadding( bool PadLeft, bool PadRight, bool PadTop, bool PadBottom,
						   bool SkipFlags ) const {
	Rectf tPadding( 0, 0, 0, 0 );

	if ( mFlags & UI_AUTO_PADDING || SkipFlags ) {
		if ( NULL != mSkinState && NULL != mSkinState->getSkin() ) {
			Rectf rPadding = mSkinState->getSkin()->getBorderSize();

			if ( PadLeft ) {
				tPadding.Left = rPadding.Left;
			}

			if ( PadRight ) {
				tPadding.Right = rPadding.Right;
			}

			if ( PadTop ) {
				tPadding.Top = rPadding.Top;
			}

			if ( PadBottom ) {
				tPadding.Bottom = rPadding.Bottom;
			}
		}
	}

	return PixelDensity::pxToDp( tPadding );
}

Sizef UINode::getSkinSize( UISkin* Skin, const Uint32& State ) const {
	if ( NULL != Skin ) {
		return Skin->getSize( State );
	}

	return Sizef::Zero;
}

Sizef UINode::getSkinSize( const Uint32& state ) const {
	if ( NULL != getSkin() ) {
		return getSkin()->getSize( state );
	}

	return Sizef::Zero;
}

void UINode::onThemeLoaded() {
	invalidateDraw();
}

void UINode::onChildCountChange( Node* child, const bool& removed ) {
	Node::onChildCountChange( child, removed );
}

void UINode::worldToNode( Vector2i& pos ) const {
	Vector2f toPos( convertToNodeSpace( Vector2f( pos.x, pos.y ) ) );
	pos = Vector2i( toPos.x / PixelDensity::getPixelDensity(),
					toPos.y / PixelDensity::getPixelDensity() );
}

void UINode::nodeToWorld( Vector2i& pos ) const {
	Vector2f toPos( convertToWorldSpace( Vector2f( pos.x * PixelDensity::getPixelDensity(),
												   pos.y * PixelDensity::getPixelDensity() ) ) );
	pos = Vector2i( toPos.x, toPos.y );
}

void UINode::worldToNode( Vector2f& pos ) const {
	Vector2f toPos( convertToNodeSpace( pos ) );
	pos = Vector2f( toPos.x / PixelDensity::getPixelDensity(),
					toPos.y / PixelDensity::getPixelDensity() );
}

void UINode::nodeToWorld( Vector2f& pos ) const {
	Vector2f toPos( convertToWorldSpace( Vector2f( pos.x * PixelDensity::getPixelDensity(),
												   pos.y * PixelDensity::getPixelDensity() ) ) );
	pos = Vector2f( toPos.x, toPos.y );
}

Node* UINode::getWindowContainer() const {
	const Node* node = this;

	while ( node != NULL ) {
		if ( node->isType( UI_TYPE_WINDOW ) ) {
			return static_cast<const UIWindow*>( node )->getContainer();
		} else if ( mSceneNode == node ) {
			if ( mSceneNode->isUISceneNode() ) {
				return static_cast<UISceneNode*>( mSceneNode )->getRoot();
			} else {
				return mSceneNode;
			}
		}

		node = node->getParent();
	}

	return mSceneNode;
}

bool UINode::isTabFocusable() const {
	return 0 != ( mFlags & UI_TAB_FOCUSABLE );
}

const Vector2f& UINode::getDragPoint() const {
	return mDragPoint;
}

void UINode::setDragPoint( const Vector2f& Point ) {
	mDragPoint = Point;
}

Uint32 UINode::onDrag( const Vector2f&, const Uint32&, const Sizef& ) {
	return 1;
}

Uint32 UINode::onDragStart( const Vector2i& pos, const Uint32& flags ) {
	sendMouseEvent( Event::OnDragStart, pos, flags );
	return 1;
}

Uint32 UINode::onDragStop( const Vector2i& pos, const Uint32& flags ) {
	sendMouseEvent( Event::OnDragStop, pos, flags );
	return 1;
}

Uint32 UINode::onDrop( UINode* widget ) {
	DropEvent event( this, widget, Event::OnNodeDropped );
	sendEvent( &event );
	return 1;
}

Uint32 UINode::onMouseOver( const Vector2i& position, const Uint32& flags ) {
	Node::onMouseOver( position, flags );

	pushState( UIState::StateHover );

	return 1;
}

Uint32 UINode::onMouseLeave( const Vector2i& position, const Uint32& flags ) {
	Node::onMouseLeave( position, flags );

	popState( UIState::StateHover );
	popState( UIState::StatePressed );

	return 1;
}

bool UINode::isDragEnabled() const {
	return 0 != ( mFlags & UI_DRAG_ENABLE );
}

void UINode::setDragEnabled( const bool& enable ) {
	writeFlag( UI_DRAG_ENABLE, true == enable );
}

bool UINode::isDragging() const {
	return 0 != ( mNodeFlags & NODE_FLAG_DRAGGING );
}

void UINode::setDragging( bool dragging, bool emitDropEvent ) {
	if ( NULL == getEventDispatcher() )
		return;

	writeNodeFlag( NODE_FLAG_DRAGGING, dragging );

	if ( dragging ) {
		NodeMessage tMsg( this, NodeMessage::DragStart, getEventDispatcher()->getPressTrigger() );
		messagePost( &tMsg );

		onDragStart( getEventDispatcher()->getMousePos(), getEventDispatcher()->getPressTrigger() );
	} else {
		NodeMessage tMsg( this, NodeMessage::DragStop, getEventDispatcher()->getPressTrigger() );
		messagePost( &tMsg );

		onDragStop( getEventDispatcher()->getMousePos(), getEventDispatcher()->getPressTrigger() );

		if ( emitDropEvent ) {
			bool enabled = isEnabled();
			mEnabled = false;
			Node* found = getUISceneNode()->overFind( getEventDispatcher()->getMousePosf() );
			if ( found && found->isUINode() ) {
				NodeDropMessage msg( found, NodeMessage::Drop, this );
				found->messagePost( &msg );
				found->asType<UINode>()->onDrop( this );
			}
			mEnabled = enabled;
		}
	}
}

void UINode::startDragging( const Vector2f& position ) {
	setDragging( true );

	if ( NULL != getEventDispatcher() )
		getEventDispatcher()->setNodeDragging( this );

	mDragPoint = position;
}

bool UINode::ownsChildPosition() const {
	return 0 != ( mFlags & UI_OWNS_CHILDREN_POSITION );
}

void UINode::setDragButton( const Uint32& Button ) {
	mDragButton = Button;
}

const Uint32& UINode::getDragButton() const {
	return mDragButton;
}

void UINode::onWidgetFocusLoss() {
	sendCommonEvent( Event::OnWidgetFocusLoss );
	invalidateDraw();
}

Node* UINode::setFocus( NodeFocusReason reason ) {
	if ( NULL != getEventDispatcher() )
		getEventDispatcher()->setFocusNode( this, reason );
	return this;
}

Node* UINode::getPercentageContainer() const {
	Node* parent = getParent();
	while ( parent && parent->isUINode() &&
			!static_cast<const UINode*>( parent )->isPercentageContainer() )
		parent = parent->getParent();
	return parent;
}

/** @return Whether the length depends on nothing but the pixel density. */
static bool isAbsoluteLength( const StyleSheetLength& length ) {
	return length.getUnit() == StyleSheetLength::Unit::Dp ||
		   length.getUnit() == StyleSheetLength::Unit::Px;
}

Float UINode::getPropertyRelativeTargetContainerLength(
	const PropertyRelativeTarget& relativeTarget, const Float& defaultValue,
	const Uint32& propertyIndex ) const {
	Float containerLength = defaultValue;
	switch ( relativeTarget ) {
		case PropertyRelativeTarget::ContainingBlockWidth: {
			const Node* container = getPercentageContainer();
			containerLength = container ? container->getPixelsSize().getWidth() : 0;
			break;
		}
		case PropertyRelativeTarget::ContainingBlockHeight: {
			const Node* container = getPercentageContainer();
			containerLength = container ? container->getPixelsSize().getHeight() : 0;
			break;
		}
		case PropertyRelativeTarget::LocalBlockWidth:
			containerLength = getPixelsSize().getWidth();
			break;
		case PropertyRelativeTarget::LocalBlockHeight:
			containerLength = getPixelsSize().getHeight();
			break;
		case PropertyRelativeTarget::BackgroundWidth:
			containerLength =
				getPixelsSize().getWidth() -
				getBackground()->getLayer( propertyIndex )->getDrawableSize().getWidth();
			break;
		case PropertyRelativeTarget::BackgroundHeight:
			containerLength =
				getPixelsSize().getHeight() -
				getBackground()->getLayer( propertyIndex )->getDrawableSize().getHeight();
			break;
		case PropertyRelativeTarget::ForegroundWidth:
			containerLength =
				getPixelsSize().getWidth() -
				getForeground()->getLayer( propertyIndex )->getDrawableSize().getWidth();
			break;
		case PropertyRelativeTarget::ForegroundHeight:
			containerLength =
				getPixelsSize().getHeight() -
				getForeground()->getLayer( propertyIndex )->getDrawableSize().getHeight();
			break;
		case PropertyRelativeTarget::LocalBlockRadiusWidth:
			containerLength = getPixelsSize().getWidth() * 0.5f;
			break;
		case PropertyRelativeTarget::LocalBlockRadiusHeight:
			containerLength = getPixelsSize().getHeight() * 0.5f;
			break;
		case PropertyRelativeTarget::None:
		default:
			break;
	}
	return containerLength;
}

Float UINode::lengthFromValue( std::string_view value, const PropertyRelativeTarget& relativeTarget,
							   const Float& defaultValue, const Uint32& propertyIndex ) const {
	Float containerLength =
		getPropertyRelativeTargetContainerLength( relativeTarget, defaultValue, propertyIndex );
	return convertLength( StyleSheetLength::fromString( value, defaultValue ), containerLength );
}

Float UINode::lengthFromValue( const StyleSheetProperty& property,
							   const Float& defaultValue ) const {
	if ( property.getPropertyDefinition() &&
		 property.getPropertyDefinition()->getPropertyId() == PropertyId::FontSize ) {
		StyleSheetLength length( property.asStyleSheetLength() );
		auto parentFontSize = [this]() {
			Float fontSize = 12.f * PixelDensity::getPixelDensity();
			Node* parentNode = getParent();
			while ( parentNode ) {
				if ( parentNode->isWidget() ) {
					fontSize = getAbsoluteFontSize( parentNode->asType<UIWidget>() );
					break;
				}
				parentNode = parentNode->getParent();
			}
			return fontSize;
		};
		auto resolveFontRelativeLength = [this, &parentFontSize]( const StyleSheetLength& len ) {
			const Float parentSize = parentFontSize();
			Font* font = nullptr;
			if ( getUISceneNode() && getUISceneNode()->getUIThemeManager() )
				font = getUISceneNode()->getUIThemeManager()->getDefaultFont();
			return len.asPixels( parentSize, Sizef::Zero, getSceneNode()->getDPI(), parentSize,
								 parentSize, font );
		};

		if ( length.getUnit() == StyleSheetLength::Unit::Percentage ) {
			return resolveFontRelativeLength( length );
		}

		static constexpr std::string_view FontSizeNames[] = {
			"xx-small", "x-small",	"small",	 "medium",	"large",
			"x-large",	"xx-large", "xxx-large", "smaller", "larger" };

		auto it = property.isPlainLength()
					  ? std::end( FontSizeNames )
					  : std::find( std::begin( FontSizeNames ), std::end( FontSizeNames ),
								   property.getValue() );

		if ( it != std::end( FontSizeNames ) ) {
			std::string_view keyword = *it;
			StyleSheetLength res;
			if ( keyword == "xx-small" ) {
				res.setValue( 9.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "x-small" ) {
				res.setValue( 10.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "small" ) {
				res.setValue( 13.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "medium" ) {
				res.setValue( 16.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "large" ) {
				res.setValue( 18.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "x-large" ) {
				res.setValue( 24.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "xx-large" ) {
				res.setValue( 32.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "xxx-large" ) {
				res.setValue( 48.f, StyleSheetLength::Unit::Px );
			} else if ( keyword == "smaller" ) {
				res.setValue( 0.85f, StyleSheetLength::Unit::Em );
			} else if ( keyword == "larger" ) {
				res.setValue( 1.2f, StyleSheetLength::Unit::Em );
			}
			if ( res.getUnit() == StyleSheetLength::Unit::Em )
				return resolveFontRelativeLength( res );
			return convertLength( res, 0 );
		} else if ( property.getValue() == "inherit" ) {
			Node* parentNode = getParent();
			if ( parentNode && parentNode->isWidget() ) {
				Float parentPxSize = getAbsoluteFontSize( parentNode->asType<UIWidget>() );
				StyleSheetLength res;
				res.setValue( PixelDensity::pxToDp( parentPxSize ), StyleSheetLength::Unit::Dp );
				return convertLength( res, 0 );
			}
			StyleSheetLength res;
			res.setValue( 12, StyleSheetLength::Unit::Dp );
			return convertLength( res, 0 );
		}

		if ( length.getUnit() != StyleSheetLength::Unit::Em &&
			 length.getUnit() != StyleSheetLength::Unit::Ex &&
			 length.getUnit() != StyleSheetLength::Unit::Ch )
			return convertLength( length, 0 );

		return resolveFontRelativeLength( length );
	}
	return convertPropertyLength( property, defaultValue );
}

Float UINode::convertPropertyLength( const StyleSheetProperty& property,
									 Float defaultValue ) const {
	const StyleSheetLength length( property.asStyleSheetLength( defaultValue ) );
	// The container has no say in an absolute length.
	const Float containerLength = isAbsoluteLength( length )
									  ? 0.f
									  : getPropertyRelativeTargetContainerLength(
											property.getPropertyDefinition()->getRelativeTarget(),
											defaultValue, property.getIndex() );
	return convertLength( length, containerLength );
}

Float UINode::lengthFromValueAsDp( const std::string& value,
								   const PropertyRelativeTarget& relativeTarget,
								   const Float& defaultValue, const Uint32& propertyIndex ) const {
	Float containerLength =
		getPropertyRelativeTargetContainerLength( relativeTarget, defaultValue, propertyIndex );
	return convertLengthAsDp( StyleSheetLength::fromString( value, defaultValue ),
							  containerLength );
}

Float UINode::lengthFromValueAsDp( const StyleSheetProperty& property,
								   const Float& defaultValue ) const {
	return PixelDensity::pxToDp( convertPropertyLength( property, defaultValue ) );
}

Uint32 UINode::onFocus( NodeFocusReason reason ) {
	pushState( UIState::StateFocus );

	return Node::onFocus( reason );
}

Uint32 UINode::onFocusLoss() {
	popState( UIState::StateFocus );

	return Node::onFocusLoss();
}

void UINode::onSceneChange() {
	Node::onSceneChange();
	auto* nextScene = mSceneNode && mSceneNode->isUISceneNode()
						  ? static_cast<UISceneNode*>( mSceneNode )
						  : nullptr;
	auto* previousScene = mUISceneNode;
	if ( previousScene && previousScene != nextScene ) {
		const Float snapshotDensity = previousScene->removeDensityTransitionNode( this );
		const Float pendingDensity = previousScene->cancelDensityRebind( this );
		const Float previousDensity = pendingDensity > 0.f ? pendingDensity : snapshotDensity;
		if ( nextScene && previousDensity != nextScene->getPixelDensity() &&
			 previousScene->getWindow() == nextScene->getWindow() ) {
			nextScene->mPendingDensityRebinds.push_back( { this, previousDensity } );
		}
	}
	if ( mUISceneNode != mSceneNode )
		onUISceneNodeChange( nextScene );
	if ( nextScene )
		mUISceneNode = nextScene;
#ifdef EE_DEBUG
	// Same-window scene rebinding is an existing supported mechanism for embedded documents.
	// Cross-window rebinding cannot safely migrate input and native-window dependencies.
	eeASSERT( !previousScene || !mUISceneNode || previousScene == mUISceneNode ||
			  previousScene->getWindow() == mUISceneNode->getWindow() );
#endif
}

void UINode::onUISceneNodeChange( UISceneNode* ) {}

void UINode::onParentTreeChange() {
	refreshEffectiveDirection();
}

Float UINode::convertLength( const CSS::StyleSheetLength& length,
							 const Float& containerLength ) const {
	// Most of the lengths: they need nothing from the scene.
	if ( isAbsoluteLength( length ) ) {
		// In an HTML element a px is scaled as a dp.
		return length.getUnit() == StyleSheetLength::Unit::Dp || ( mFlags & UI_HTML_ELEMENT )
				   ? PixelDensity::dpToPx( length.getValue() )
				   : length.getValue();
	}

	Float rootFontSize = 12.f * PixelDensity::getPixelDensity();
	Float elFontSize = rootFontSize;

	if ( length.getUnit() == StyleSheetLength::Unit::Rem && getUISceneNode() ) {
		UIWidget* docRoot = isWidget() ? const_cast<UINode*>( this )->asType<UIWidget>() : nullptr;
		if ( docRoot ) {
			while ( docRoot->getParent() && docRoot->getParent()->isWidget() ) {
				if ( docRoot->getElementTag() == "html" )
					break;
				docRoot = docRoot->getParent()->asType<UIWidget>();
			}
			rootFontSize = getAbsoluteFontSize( docRoot );
		} else {
			rootFontSize = getAbsoluteFontSize( getUISceneNode()->getRoot() );
		}
	} else if ( ( length.getUnit() == StyleSheetLength::Unit::Em ||
				  length.getUnit() == StyleSheetLength::Unit::Ex ||
				  length.getUnit() == StyleSheetLength::Unit::Ch ) &&
				isWidget() ) {
		elFontSize = getAbsoluteFontSize( asConstType<UIWidget>() );
	}

	Font* font = nullptr;
	if ( getUISceneNode() && getUISceneNode()->getUIThemeManager() )
		font = getUISceneNode()->getUIThemeManager()->getDefaultFont();

	const Sizef& viewportSize = getUISceneNode() ? getUISceneNode()->getViewportPixelsSize()
												 : getSceneNode()->getPixelsSize();
	return length.asPixels( containerLength, viewportSize, getSceneNode()->getDPI(), elFontSize,
							rootFontSize, font );
}

std::string UINode::pixelsLengthToString( Float pixels ) const {
	return mFlags & UI_HTML_ELEMENT ? String::fromFloat( PixelDensity::pxToDp( pixels ), "dp" )
									: String::fromFloat( pixels, "px" );
}

Float UINode::convertLengthAsDp( const StyleSheetLength& length,
								 const Float& containerLength ) const {
	return PixelDensity::pxToDp( convertLength( length, containerLength ) );
}

UISceneNode* UINode::getUISceneNode() const {
	return mUISceneNode;
}

Input* UINode::getInput() const {
	return mUISceneNode->getWindow()->getInput();
}

Rectf UINode::getLocalDpBounds() const {
	return Rectf( 0, 0, mDpSize.getWidth(), mDpSize.getHeight() );
}

Float UINode::getAbsoluteFontSize( const UIWidget* widget ) const {
	std::string pxStr = widget->getPropertyString(
		StyleSheetSpecification::instance()->getProperty( PropertyId::FontSize ) );
	if ( pxStr.empty() ) {
		// Non-text widgets, such as button icons, use their parent's computed font size.
		for ( auto* parent = widget->getParent(); parent; parent = parent->getParent() ) {
			if ( parent->isWidget() )
				return getAbsoluteFontSize( parent->asType<UIWidget>() );
		}
		return 12.f * PixelDensity::getPixelDensity();
	}
	StyleSheetLength len( pxStr );
	if ( len.getUnit() == StyleSheetLength::Unit::Rem ) {
		Float rootFontSize = 12.f * PixelDensity::getPixelDensity();
		if ( widget->getUISceneNode() ) {
			UIWidget* docRoot = const_cast<UIWidget*>( widget );
			while ( docRoot->getParent() && docRoot->getParent()->isWidget() ) {
				if ( docRoot->getElementTag() == "html" )
					break;
				docRoot = docRoot->getParent()->asType<UIWidget>();
			}
			rootFontSize = getAbsoluteFontSize( docRoot );
		}
		return len.getValue() * rootFontSize;
	} else if ( len.getUnit() == StyleSheetLength::Unit::Em ||
				len.getUnit() == StyleSheetLength::Unit::Percentage ) {
		Float parentFontSize = 12.f;
		Node* pNode = widget->getParent();
		while ( pNode ) {
			if ( pNode->isWidget() ) {
				parentFontSize = getAbsoluteFontSize( pNode->asType<UIWidget>() );
				break;
			}
			pNode = pNode->getParent();
		}
		if ( len.getUnit() == StyleSheetLength::Unit::Em )
			return len.getValue() * parentFontSize;
		return ( len.getValue() / 100.f ) * parentFontSize;
	}
	return widget->convertLength( len, 0 );
}

bool UINode::isCreatingNode() const {
	return mFlags & UI_CREATING_NODE;
}

void UINode::click() {
	Vector2f pos;
	nodeToWorld( pos );
	getEventDispatcher()->sendMouseClick( this, pos.ceil().asInt(), EE_BUTTON_LMASK );
}

}} // namespace EE::UI
