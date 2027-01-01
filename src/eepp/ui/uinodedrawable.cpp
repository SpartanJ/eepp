#include "vectorraster.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <eepp/config.hpp>
#include <eepp/core/memorymanager.hpp>
#include <eepp/core/string.hpp>
#include <eepp/core/uri.hpp>
#include <eepp/graphics/arcdrawable.hpp>
#include <eepp/graphics/drawableresource.hpp>
#include <eepp/graphics/framebuffer.hpp>
#include <eepp/graphics/globalbatchrenderer.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/rectangledrawable.hpp>
#include <eepp/graphics/renderer/opengl.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/graphics/texture.hpp>
#include <eepp/graphics/texturedrawable.hpp>
#include <eepp/graphics/texturefactory.hpp>
#include <eepp/graphics/textureregion.hpp>
#include <eepp/math/easing.hpp>
#include <eepp/network/http.hpp>
#include <eepp/system/functionstring.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/css/stylesheetlength.hpp>
#include <eepp/ui/css/stylesheetspecification.hpp>
#include <eepp/ui/roundedclipshape.hpp>
#include <eepp/ui/uinode.hpp>
#include <eepp/ui/uinodedrawable.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <eepp/ui/webresourcecache.hpp>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
using namespace EE::Math::easing;

namespace EE { namespace UI {

namespace {

struct WhitespaceParts {
	std::array<std::string_view, 3> values;
	std::size_t count{ 0 };

	std::size_t size() const { return count; }
	bool empty() const { return count == 0; }
	std::string_view operator[]( std::size_t index ) const { return values[index]; }
};

WhitespaceParts splitWhitespace( std::string_view value ) {
	WhitespaceParts parts;
	std::size_t position = 0;
	while ( position < value.size() && parts.count < parts.values.size() ) {
		while ( position < value.size() &&
				std::isspace( static_cast<unsigned char>( value[position] ) ) )
			++position;
		const std::size_t start = position;
		while ( position < value.size() &&
				!std::isspace( static_cast<unsigned char>( value[position] ) ) )
			++position;
		if ( position > start )
			parts.values[parts.count++] = value.substr( start, position - start );
	}
	return parts;
}

} // namespace

void UINodeDrawable::repeatFromText( const std::string& text, RepeatX& repeatX, RepeatY& repeatY ) {
	auto parts = String::split( text, ' ' );

	std::string xVal;
	std::string yVal;

	if ( parts.size() == 1 ) {
		if ( "repeat-x" == parts[0] ) {
			xVal = "repeat";
			yVal = "no-repeat";
		} else if ( "repeat-y" == parts[0] ) {
			xVal = "no-repeat";
			yVal = "repeat";
		} else {
			xVal = parts[0];
			yVal = parts[0];
		}
	} else if ( parts.size() >= 2 ) {
		xVal = parts[0];
		yVal = parts[1];
	}

	auto parseOne = []( const std::string& val ) {
		if ( "no-repeat" == val )
			return RepeatX::NoRepeat;
		if ( "space" == val )
			return RepeatX::Space;
		if ( "round" == val )
			return RepeatX::Round;
		return RepeatX::Repeat;
	};

	repeatX = parseOne( xVal );
	repeatY = static_cast<RepeatY>( parseOne( yVal ) );
}

UINodeDrawable::LayerDrawable::Origin
UINodeDrawable::LayerDrawable::originFromText( const std::string& text ) {
	if ( "border-box" == text )
		return Origin::BorderBox;
	if ( "content-box" == text )
		return Origin::ContentBox;
	return Origin::PaddingBox;
}

UINodeDrawable::LayerDrawable::Clip
UINodeDrawable::LayerDrawable::clipFromText( const std::string& text ) {
	if ( "padding-box" == text )
		return Clip::PaddingBox;
	if ( "content-box" == text )
		return Clip::ContentBox;
	return Clip::BorderBox;
}

UINodeDrawable::LayerDrawable::Attachment
UINodeDrawable::LayerDrawable::attachmentFromText( const std::string& text ) {
	if ( "fixed" == text )
		return Attachment::Fixed;
	if ( "local" == text )
		return Attachment::Local;
	return Attachment::Scroll;
}

UINodeDrawable* UINodeDrawable::New( UINode* owner ) {
	return eeNew( UINodeDrawable, ( owner ) );
}

UINodeDrawable::UINodeDrawable( UINode* owner ) :
	Drawable( Drawable::UINODEDRAWABLE ),
	mOwner( owner ),
	mBackgroundColor( owner ),
	mNeedsUpdate( true ),
	mClipEnabled( false ),
	mSmooth( false ) {
	mBackgroundColor.setColor( Color::Transparent );
}

UINodeDrawable::~UINodeDrawable() {
	clearDrawables();
}

void UINodeDrawable::clearDrawables() {
	mGroup.clear();
	mBackgroundColor.setColor( Color::Transparent );
}

void UINodeDrawable::setBorderRadius( const Uint32& radius ) {
	if ( mBackgroundColor.getRadius() != (Int32)radius ) {
		mBackgroundColor.setRadius( radius );
		invalidateOwner();
	}
}

Uint32 UINodeDrawable::getBorderRadius() const {
	return mBackgroundColor.getRadius();
}

bool UINodeDrawable::layerExists( int index ) {
	return mGroup.find( index ) != mGroup.end();
}

bool UINodeDrawable::removeLayersFrom( int index ) {
	auto it = mGroup.lower_bound( index );
	if ( it == mGroup.end() )
		return false;
	mGroup.erase( it, mGroup.end() );
	invalidateOwner();
	return true;
}

UINodeDrawable::LayerDrawable* UINodeDrawable::getLayer( int index ) {
	auto it = mGroup.find( index );

	if ( it == mGroup.end() ) {
		mGroup[index] = LayerDrawablePtr( UINodeDrawable::LayerDrawable::New( this ) );

		// HTML background-repeat defaults to "repeat", non-HTML to
		// "no-repeat". The LayerDrawable constructor uses NoRepeat
		// (the eepp/non-HTML default), so reset it for Html mode.
		if ( mBackgroundMode == BackgroundMode::Html ) {
			auto* layer = mGroup[index].get();
			layer->setRepeatX( RepeatX::Repeat );
			layer->setRepeatY( RepeatY::Repeat );
		}
	}

	return mGroup[index].get();
}

void UINodeDrawable::setDrawable( int index, DrawablePtr drawable ) {
	if ( drawable != getLayer( index )->getDrawable() ) {
		getLayer( index )->setDrawable( std::move( drawable ) );
		invalidateOwner();
	}
}

void UINodeDrawable::setDrawable( int index, const std::string& drawable ) {
	auto* layer = getLayer( index );
	if ( drawable != layer->getDrawableRef() || layer->needsDensityRefresh() ) {
		layer->setDrawable( drawable );
		invalidateOwner();
	}
}

void UINodeDrawable::setDrawablePositionX( int index, const std::string& positionX ) {
	if ( getLayer( index )->setPositionX( positionX ) )
		invalidateOwner();
}

void UINodeDrawable::setDrawablePositionY( int index, const std::string& positionY ) {
	if ( getLayer( index )->setPositionY( positionY ) )
		invalidateOwner();
}

void UINodeDrawable::setDrawableRepeat( int index, const std::string& repeatRule ) {
	RepeatX rx;
	RepeatY ry;
	repeatFromText( repeatRule, rx, ry );
	const bool repeatXChanged = getLayer( index )->setRepeatX( rx );
	if ( getLayer( index )->setRepeatY( ry ) || repeatXChanged )
		invalidateOwner();

	for ( auto& layIt : mGroup ) {
		if ( layIt.second->getRepeatX() != RepeatX::NoRepeat ||
			 layIt.second->getRepeatY() != RepeatY::NoRepeat ) {
			setClipEnabled( true );
			break;
		}
	}
}

void UINodeDrawable::setDrawableSize( int index, const std::string& sizeEq ) {
	if ( getLayer( index )->setSizeEq( sizeEq ) )
		invalidateOwner();
}

void UINodeDrawable::setDrawableOrigin( int index, const std::string& origin ) {
	if ( getLayer( index )->setOrigin( origin ) )
		invalidateOwner();
}

void UINodeDrawable::setDrawableClip( int index, const std::string& clip ) {
	if ( getLayer( index )->setClip( clip ) )
		invalidateOwner();
}

void UINodeDrawable::setDrawableAttachment( int index, const std::string& attachment ) {
	if ( getLayer( index )->setAttachment( attachment ) )
		invalidateOwner();
}

void UINodeDrawable::setDrawableColor( int index, const Color& color ) {
	auto* layer = getLayer( index );
	if ( layer->getColor() != color ) {
		layer->setColor( color );
		invalidateOwner();
	}
}

void UINodeDrawable::setBackgroundColor( const Color& color ) {
	if ( mBackgroundColor.getColor() != color ) {
		mBackgroundColor.setColor( color );
		invalidateOwner();
	}
}

Color UINodeDrawable::getBackgroundColor() const {
	return mBackgroundColor.getColor();
}

bool UINodeDrawable::getClipEnabled() const {
	return mClipEnabled;
}

void UINodeDrawable::setClipEnabled( bool clipEnabled ) {
	mClipEnabled = clipEnabled;
}

void UINodeDrawable::invalidate() {
	mNeedsUpdate = true;
	mBackgroundColor.invalidate();
	for ( auto& layer : mGroup )
		layer.second->invalidate();
}

void UINodeDrawable::invalidateOwner() {
	if ( NULL != mOwner )
		mOwner->invalidateDraw();
}

UINode* UINodeDrawable::getOwner() const {
	return mOwner;
}

UIBackgroundDrawable& UINodeDrawable::getBackgroundDrawable() {
	return mBackgroundColor;
}

bool UINodeDrawable::hasDrawableLayers() const {
	return !mGroup.empty();
}

bool UINodeDrawable::isSmooth() const {
	return mSmooth;
}

void UINodeDrawable::setSmooth( bool smooth ) {
	mSmooth = smooth;
	getBackgroundDrawable().setSmooth( smooth );
}

void UINodeDrawable::setBackgroundMode( BackgroundMode mode ) {
	mBackgroundMode = mode;

	// HTML background-repeat defaults to "repeat", non-HTML defaults to
	// "no-repeat". When switching mode, update any existing layers that
	// still carry the LayerDrawable default (NoRepeat for both axes).
	if ( mode == BackgroundMode::Html ) {
		for ( auto& entry : mGroup ) {
			auto* layer = entry.second.get();
			if ( layer->getRepeatX() == RepeatX::NoRepeat &&
				 layer->getRepeatY() == RepeatY::NoRepeat ) {
				layer->setRepeatX( RepeatX::Repeat );
				layer->setRepeatY( RepeatY::Repeat );
			}
		}
	}
}

BackgroundMode UINodeDrawable::getBackgroundMode() const {
	return mBackgroundMode;
}

std::string
UINodeDrawable::getLayerInitialValue( const CSS::PropertyDefinition* definition ) const {
	const CSS::PropertyId id = definition->getPropertyId();
	if ( id == CSS::PropertyId::BackgroundTint || id == CSS::PropertyId::ForegroundTint )
		return "white";
	if ( ( id == CSS::PropertyId::BackgroundRepeat || id == CSS::PropertyId::ForegroundRepeat ) &&
		 mBackgroundMode == BackgroundMode::Html )
		return "repeat";
	return definition->getDefaultValue();
}

Sizef UINodeDrawable::getSize() {
	return mSize;
}

Sizef UINodeDrawable::getPixelsSize() {
	return mSize;
}

void UINodeDrawable::setSize( const Sizef& size ) {
	if ( size != mSize ) {
		mSize = size;
		onSizeChange();
	}
}

void UINodeDrawable::draw( const Vector2f& position, const Sizef& size ) {
	draw( position, size, 255 );
}

void UINodeDrawable::draw( const Vector2f& position, const Sizef& size, const Uint32& alpha ) {
	if ( position != mPosition ) {
		mPosition = position;
		invalidate();
	}

	if ( size != mSize ) {
		mSize = size;
		invalidate();
	}

	if ( mNeedsUpdate )
		update();

	if ( mClipEnabled || mBackgroundMode == BackgroundMode::Html )
		GLi->getClippingMask()->clipPlaneEnable( mPosition.x, mPosition.y, mSize.x, mSize.y );

	if ( mBackgroundColor.getColor().a != 0 ) {
		if ( alpha != 255 ) {
			Color color = mBackgroundColor.getColor();
			mBackgroundColor.setAlpha( alpha * color.a / 255 );
			mBackgroundColor.draw( position, size );
			mBackgroundColor.setAlpha( color.a );
		} else {
			mBackgroundColor.draw( position, size );
		}
	}

	// Layers that would spill past the rounded corners are drawn into an offscreen buffer and
	// composited through the rounded shape. A radio button's dot, for instance, sits well inside
	// its circle and draws directly.
	const bool masked = !mGroup.empty() && mBackgroundColor.hasRadius() &&
						!layersInsideBackgroundShape( position, size ) &&
						beginLayerBuffer( position, size );

	bool isPolySmooth = GLi->isPolygonSmooth();
	bool isLineSmooth = GLi->isLineSmooth();

	if ( mSmooth ) {
		if ( !isPolySmooth )
			GLi->polygonSmooth( true );

		if ( !isLineSmooth )
			GLi->lineSmooth( true );
	}

	// Draw in reverse order to respect the background-image specification:
	// "The background images are drawn on stacking context layers on top of each other. The first
	// layer specified is drawn as if it is closest to the user."
	for ( auto drawableIt = mGroup.rbegin(); drawableIt != mGroup.rend(); ++drawableIt ) {
		UINodeDrawable::LayerDrawable* drawable = drawableIt->second.get();

		bool clipContent = mBackgroundMode == BackgroundMode::Html &&
						   drawable->getClip() == LayerDrawable::Clip::ContentBox;
		Rectf contentRect;
		if ( clipContent && mOwner->isWidget() ) {
			Rectf pad = mOwner->asType<UIWidget>()->getPixelsPadding();
			contentRect.Left = mPosition.x + pad.Left;
			contentRect.Top = mPosition.y + pad.Top;
			contentRect.Right = mPosition.x + mSize.x - pad.Right;
			contentRect.Bottom = mPosition.y + mSize.y - pad.Bottom;
			GLi->getClippingMask()->clipPlaneEnable( contentRect.Left, contentRect.Top,
													 contentRect.Right - contentRect.Left,
													 contentRect.Bottom - contentRect.Top );
		}

		if ( alpha != 255 ) {
			Color color = drawable->getColor();
			drawable->setAlpha( alpha * color.a / 255 );
			drawable->draw( position, size );
			drawable->setAlpha( color.a );
		} else {
			drawable->draw( position, size );
		}

		if ( clipContent )
			GLi->getClippingMask()->clipPlaneDisable();
	}

	if ( mSmooth ) {
		if ( !isPolySmooth )
			GLi->polygonSmooth( isPolySmooth );

		if ( !isLineSmooth )
			GLi->lineSmooth( isLineSmooth );
	}

	if ( masked )
		endLayerBuffer( position, size );

	if ( mClipEnabled || mBackgroundMode == BackgroundMode::Html )
		GLi->getClippingMask()->clipPlaneDisable();
}

void UINodeDrawable::draw( const Vector2f& position ) {
	draw( position, mSize );
}

namespace {

/** Whether @p drawable draws only inside the box it is given (so its four corners bound it). */
bool drawsWithinItsBox( Drawable* drawable ) {
	switch ( drawable->getDrawableType() ) {
		case Drawable::TEXTURE:
			return true;
		case Drawable::TEXTUREREGION:
			return static_cast<TextureRegion*>( drawable )->getOffset() == Vector2i::Zero;
		case Drawable::RECTANGLE: {
			auto* rectangle = static_cast<RectangleDrawable*>( drawable );
			// A stroke is centered on the edge; rotation and scale move the corners.
			return rectangle->getFillMode() == DRAW_FILL && rectangle->getRotation() == 0.f &&
				   rectangle->getScale() == Vector2f::One;
		}
		default:
			return false;
	}
}

/** The function a drawable reference calls, empty for one without a function. */
std::string_view drawableRefFunction( std::string_view drawableRef ) {
	const size_t paren = drawableRef.find( '(' );
	return paren == std::string_view::npos ? std::string_view{}
										   : String::trim( drawableRef.substr( 0, paren ) );
}

bool isGradientRef( std::string_view drawableRef ) {
	const std::string_view name = drawableRefFunction( drawableRef );
	return name == "linear-gradient" || name == "repeating-linear-gradient" ||
		   name == "radial-gradient" || name == "repeating-radial-gradient";
}

/** Gradients and url() images are built the same at any size: the layer draws them at its size.
 * Shapes, icons and glyphs resolve lengths against it; references without a function (paths,
 * resource names) are rebuilt too, as before. */
bool drawableRefDependsOnSize( std::string_view drawableRef ) {
	return !isGradientRef( drawableRef ) && drawableRefFunction( drawableRef ) != "url";
}

} // namespace

bool UINodeDrawable::beginLayerBuffer( const Vector2f& position, const Sizef& size ) {
	UISceneNode* sceneNode = mOwner ? mOwner->getUISceneNode() : nullptr;
	if ( !sceneNode || sceneNode->mLayerFrameBufferFailed )
		return false;

	// A pixel of margin on each side keeps the composited edge, whose coverage ramp reaches half
	// a pixel past the shape, sampling cleared texels.
	mLayerOrigin = Vector2f( std::floor( position.x ) - 1, std::floor( position.y ) - 1 );
	const Sizei needed( (int)std::ceil( position.x + size.getWidth() - mLayerOrigin.x ) + 1,
						(int)std::ceil( position.y + size.getHeight() - mLayerOrigin.y ) + 1 );
	// Grown in steps, so nodes of similar sizes share the buffer without reallocating it.
	const auto roundUp = []( int value ) { return ( value + 63 ) / 64 * 64; };

	auto& frameBuffer = sceneNode->mLayerFrameBuffer;
	if ( !frameBuffer ) {
		frameBuffer = FrameBuffer::New( roundUp( needed.getWidth() ), roundUp( needed.getHeight() ),
										false, false, false, 4, sceneNode->getWindow() );
		if ( !frameBuffer || !frameBuffer->created() ) {
			Log::warning( "UINodeDrawable: unable to create the rounded layer buffer, background "
						  "layers will not be clipped to rounded corners" );
			frameBuffer.reset();
			sceneNode->mLayerFrameBufferFailed = true;
			return false;
		}
		frameBuffer->setName( "rounded-layers" );
		frameBuffer->setClearColor( ColorAf( 0, 0, 0, 0 ) );
		// Clipping is suspended below rather than translated into the buffer.
		frameBuffer->setAdjustCurrentClipping( false );
	} else if ( needed.getWidth() > frameBuffer->getWidth() ||
				needed.getHeight() > frameBuffer->getHeight() ) {
		frameBuffer->resize( std::max( frameBuffer->getWidth(), roundUp( needed.getWidth() ) ),
							 std::max( frameBuffer->getHeight(), roundUp( needed.getHeight() ) ) );
	}

	// The scissor box and the clip planes are in the coordinates of the screen, not of the
	// buffer: suspend them while drawing into it. The composite is clipped by them instead.
	ClippingMask* clippingMask = GLi->getClippingMask();
	// Sets any pending scissor first, so that the one restored later is the current one.
	GlobalBatchRenderer::instance()->draw();
	mLayerScissorsClipped = clippingMask->isScissorsClipEnabled();
	if ( mLayerScissorsClipped )
		GLi->disable( GL_SCISSOR_TEST );
	// Copied into a buffer kept between draws, so this does not allocate once it has grown.
	mLayerClipPlanes = clippingMask->getPlanesClipped();
	if ( !mLayerClipPlanes.empty() ) {
		GLi->clip2DPlaneDisable();
		clippingMask->setPlanesClipped( {} );
	}

	frameBuffer->bind();
	frameBuffer->clear();
	GLi->translatef( -mLayerOrigin.x, -mLayerOrigin.y, 0.f );
	return true;
}

void UINodeDrawable::endLayerBuffer( const Vector2f& position, const Sizef& size ) {
	FrameBuffer* frameBuffer = mOwner->getUISceneNode()->mLayerFrameBuffer.get();
	// Flushes the layers and restores the view and matrices.
	frameBuffer->unbind();

	ClippingMask* clippingMask = GLi->getClippingMask();
	if ( mLayerScissorsClipped )
		GLi->enable( GL_SCISSOR_TEST );
	if ( !mLayerClipPlanes.empty() )
		clippingMask->setPlanesClipped( mLayerClipPlanes );

	if ( !mClipShape )
		mClipShape = std::make_unique<RoundedClipShape>();
	auto* clipShape = static_cast<RoundedClipShape*>( mClipShape.get() );
	clipShape->set( mBackgroundColor.getRadiuses(), position, size );
	clipShape->setTexture( frameBuffer->getTexture().get(), position - mLayerOrigin );
	clipShape->draw( position, size );
}

bool UINodeDrawable::layersInsideBackgroundShape( const Vector2f& position, const Sizef& size ) {
	const BorderRadiuses radius =
		Borders::normalizeRadiuses( mBackgroundColor.getRadiuses(), size );
	// Points within a hundredth of a pixel of the edge count as inside.
	constexpr Float kEpsilon = 0.01f;
	const auto insideShape = [&]( const Vector2f& point ) {
		const Float left = point.x - position.x;
		const Float top = point.y - position.y;
		const Float right = position.x + size.getWidth() - point.x;
		const Float bottom = position.y + size.getHeight() - point.y;
		if ( left < -kEpsilon || top < -kEpsilon || right < -kEpsilon || bottom < -kEpsilon )
			return false;
		// Distances to the two edges that meet at each corner, and that corner's radii.
		const struct {
			Float dx, dy;
			Sizef r;
		} corners[4] = { { left, top, radius.topLeft },
						 { right, top, radius.topRight },
						 { right, bottom, radius.bottomRight },
						 { left, bottom, radius.bottomLeft } };
		for ( const auto& corner : corners ) {
			if ( corner.r.x <= 0.f || corner.r.y <= 0.f || corner.dx >= corner.r.x ||
				 corner.dy >= corner.r.y )
				continue;
			const Float ex = ( corner.r.x - corner.dx ) / corner.r.x;
			const Float ey = ( corner.r.y - corner.dy ) / corner.r.y;
			const Float limit = 1.f + kEpsilon / std::min( corner.r.x, corner.r.y );
			if ( ex * ex + ey * ey > limit * limit )
				return false;
		}
		return true;
	};
	for ( const auto& entry : mGroup ) {
		LayerDrawable* layer = entry.second.get();
		if ( !layer->mDrawable )
			continue;
		if ( layer->mRepeatX != RepeatX::NoRepeat || layer->mRepeatY != RepeatY::NoRepeat ||
			 layer->mAttachment == LayerDrawable::Attachment::Fixed )
			return false;
		// Resolve the layer's offset and size for this draw, as LayerDrawable::draw does.
		if ( layer->mPosition != position || layer->mSize != size ) {
			layer->mPosition = position;
			layer->mSize = size;
			layer->invalidate();
		}
		if ( layer->mNeedsUpdate )
			layer->update();
		const Vector2f origin( position + layer->mOffset );
		const Sizef& drawSize = layer->mDrawableSize;
		if ( layer->mDrawable->getDrawableType() == Drawable::ARC ) {
			// Circles (CSS circle()) are centered on their offset, with the radius taken from
			// the drawn width; check points around the outer edge of the shape.
			auto* arc = static_cast<ArcDrawable*>( layer->mDrawable.get() );
			const Vector2f center( origin + arc->getOffset() );
			Float reach = drawSize.getWidth() * 0.5f;
			if ( arc->getFillMode() == DRAW_LINE )
				reach += arc->getLineWidth() * 0.5f;
			// The coverage ramp reaches half a pixel further.
			reach += 0.5f;
			// This runs on every draw of a masked node: directions come from a table built once.
			static const std::array<Vector2f, 32> directions = [] {
				std::array<Vector2f, 32> table;
				for ( size_t i = 0; i < table.size(); ++i ) {
					const Float angle = 2.f * EE_PI * i / table.size();
					table[i] = Vector2f( std::cos( angle ), std::sin( angle ) );
				}
				return table;
			}();
			for ( const Vector2f& direction : directions ) {
				if ( !insideShape( center + direction * reach ) )
					return false;
			}
		} else if ( !drawsWithinItsBox( layer->mDrawable.get() ) ) {
			// Rotated, scaled, stroked or arbitrary shapes can reach outside the box tested
			// below: keep the mask for them.
			return false;
		} else if ( !insideShape( origin ) ||
					!insideShape( { origin.x + drawSize.getWidth(), origin.y } ) ||
					!insideShape(
						{ origin.x + drawSize.getWidth(), origin.y + drawSize.getHeight() } ) ||
					!insideShape( { origin.x, origin.y + drawSize.getHeight() } ) ) {
			return false;
		}
	}
	return true;
}

void UINodeDrawable::draw() {
	draw( mPosition, mSize );
}

void UINodeDrawable::onPositionChange() {
	invalidate();
}

void UINodeDrawable::onSizeChange() {
	invalidate();
}

void UINodeDrawable::update() {
	mBackgroundColor.setPosition( mPosition );
	mBackgroundColor.setSize( mSize );
	mNeedsUpdate = false;
}

/**** UINodeDrawable::LayerDrawable ****/

UINodeDrawable::LayerDrawable* UINodeDrawable::LayerDrawable::New( UINodeDrawable* container ) {
	return eeNew( UINodeDrawable::LayerDrawable, ( container ) );
}

UINodeDrawable::LayerDrawable::LayerDrawable( UINodeDrawable* container ) :
	Drawable( UINODEDRAWABLE_LAYERDRAWABLE ),
	mContainer( container ),
	mPositionX( "0px" ),
	mPositionY( "0px" ),
	mSizeEq( "auto" ),
	mNeedsUpdate( false ),
	mRepeatX( RepeatX::NoRepeat ),
	mRepeatY( RepeatY::NoRepeat ),
	mOriginEq( "padding-box" ),
	mClipEq( "border-box" ),
	mAttachmentEq( "scroll" ),
	mOrigin( Origin::PaddingBox ),
	mClip( Clip::BorderBox ),
	mAttachment( Attachment::Scroll ) {}

UINodeDrawable::LayerDrawable::~LayerDrawable() {
	mResourceChangeConnection.disconnect();
}

void UINodeDrawable::LayerDrawable::draw() {
	draw( mPosition, mSize );
}

void UINodeDrawable::LayerDrawable::draw( const Vector2f& position ) {
	draw( position, mSize );
}

static void repeatYdraw( Drawable* drawable, const Vector2f& position, const Vector2f& offset,
						 const Sizef& size, const Sizef& drawableSize ) {
	if ( drawableSize.getHeight() > 0 ) {
		Float startY = position.y + offset.y - drawableSize.getHeight();
		while ( startY > position.y - drawableSize.getHeight() ) {
			drawable->draw( Vector2f( position.x + offset.x, startY ), drawableSize );
			startY -= drawableSize.getHeight();
		};
		drawable->draw( position + offset, drawableSize );
		startY = position.y + offset.y + drawableSize.getHeight();
		while ( startY < position.y + size.getHeight() ) {
			drawable->draw( Vector2f( position.x + offset.x, startY ), drawableSize );
			startY += drawableSize.getHeight();
		};
	}
}

void UINodeDrawable::LayerDrawable::draw( const Vector2f& position, const Sizef& size ) {
	if ( position != mPosition ) {
		mPosition = position;
		invalidate();
	}

	if ( size != mSize ) {
		mSize = size;
		invalidate();
	}

	if ( mDrawable == NULL )
		return;

	if ( mNeedsUpdate )
		update();

	RGB prevColor = mDrawable->getColorFilter();
	if ( mColorWasSet )
		mDrawable->setColorFilter( getColor() );
	mDrawable->setAlpha( getAlpha() );

	Vector2f effectivePos = mPosition;
	if ( mAttachment == Attachment::Fixed ) {
		auto* sceneNode = mContainer->getOwner()->getUISceneNode();
		if ( sceneNode )
			effectivePos = sceneNode->getPosition();
	}

	auto drawY = [this, &effectivePos]( Float xPos, Float drawH, Sizef tileSz ) {
		switch ( mRepeatY ) {
			case RepeatY::NoRepeat:
				mDrawable->draw( Vector2f( xPos, effectivePos.y + mOffset.y ), tileSz );
				break;
			case RepeatY::Repeat:
				repeatYdraw( mDrawable.get(), effectivePos,
							 Vector2f( xPos - effectivePos.x, mOffset.y ), mSize, tileSz );
				break;
			case RepeatY::Space: {
				if ( drawH <= 0 )
					break;
				int count = (int)( mSize.getHeight() / drawH );
				if ( count < 1 )
					count = 1;
				Float totalTilesH = count * drawH;
				Float gap = ( mSize.getHeight() - totalTilesH ) / (Float)( count + 1 );
				for ( int i = 0; i < count; ++i ) {
					Float y = effectivePos.y + gap + (Float)i * ( drawH + gap );
					mDrawable->draw( Vector2f( xPos, y ), tileSz );
				}
				break;
			}
			case RepeatY::Round: {
				if ( drawH <= 0 )
					break;
				Float scale = mSize.getHeight() / drawH;
				int count = (int)Math::round( scale );
				if ( count < 1 )
					count = 1;
				Float roundedH = mSize.getHeight() / (Float)count;
				Float aspect = drawH > 0 ? tileSz.getWidth() / tileSz.getHeight() : 1.0f;
				Sizef roundSz( roundedH * aspect, roundedH );
				for ( int i = 0; i < count; ++i ) {
					Float y = effectivePos.y + (Float)i * roundedH;
					mDrawable->draw( Vector2f( xPos, y ), roundSz );
				}
				break;
			}
			default:
				break;
		}
	};

	switch ( mRepeatX ) {
		case RepeatX::NoRepeat:
			drawY( effectivePos.x + mOffset.x, mDrawableSize.getHeight(), mDrawableSize );
			break;
		case RepeatX::Repeat: {
			if ( mDrawableSize.getWidth() > 0 ) {
				Float startX = effectivePos.x + mOffset.x - mDrawableSize.getWidth();
				while ( startX > effectivePos.x - mDrawableSize.getWidth() ) {
					drawY( startX, mDrawableSize.getHeight(), mDrawableSize );
					startX -= mDrawableSize.getWidth();
				}
				drawY( effectivePos.x + mOffset.x, mDrawableSize.getHeight(), mDrawableSize );
				startX = effectivePos.x + mOffset.x + mDrawableSize.getWidth();
				while ( startX < effectivePos.x + mSize.getWidth() ) {
					drawY( startX, mDrawableSize.getHeight(), mDrawableSize );
					startX += mDrawableSize.getWidth();
				}
			}
			break;
		}
		case RepeatX::Space: {
			if ( mDrawableSize.getWidth() <= 0 )
				break;
			int count = (int)( mSize.getWidth() / mDrawableSize.getWidth() );
			if ( count < 1 )
				count = 1;
			Float totalTilesW = count * mDrawableSize.getWidth();
			Float gap = ( mSize.getWidth() - totalTilesW ) / (Float)( count + 1 );
			for ( int i = 0; i < count; ++i ) {
				Float x = effectivePos.x + gap + (Float)i * ( mDrawableSize.getWidth() + gap );
				drawY( x, mDrawableSize.getHeight(), mDrawableSize );
			}
			break;
		}
		case RepeatX::Round: {
			if ( mDrawableSize.getWidth() <= 0 )
				break;
			Float scale = mSize.getWidth() / mDrawableSize.getWidth();
			int count = (int)Math::round( scale );
			if ( count < 1 )
				count = 1;
			Float roundedW = mSize.getWidth() / (Float)count;
			Float aspect = mDrawableSize.getWidth() > 0
							   ? mDrawableSize.getHeight() / mDrawableSize.getWidth()
							   : 1.0f;
			Float roundedH = roundedW * aspect;
			Sizef roundSz( roundedW, roundedH );
			for ( int i = 0; i < count; ++i ) {
				Float x = effectivePos.x + (Float)i * roundedW;
				drawY( x, roundedH, roundSz );
			}
			break;
		}
		default:
			break;
	}
	if ( mColorWasSet )
		mDrawable->setColorFilter( prevColor );
}

Sizef UINodeDrawable::LayerDrawable::getSize() {
	return mSize;
}

Sizef UINodeDrawable::LayerDrawable::getPixelsSize() {
	return mSize;
}

void UINodeDrawable::LayerDrawable::setSize( const Sizef& size ) {
	if ( size != mSize ) {
		mSize = size;
		invalidate();
	}
}

const DrawablePtr& UINodeDrawable::LayerDrawable::getDrawable() const {
	return mDrawable;
}

const std::string& UINodeDrawable::LayerDrawable::getDrawableRef() const {
	return mDrawableRef;
}

void UINodeDrawable::LayerDrawable::setDrawable( DrawablePtr drawable ) {
	if ( drawable == mDrawable )
		return;

	mResourceChangeConnection.disconnect();

	mDrawable = std::move( drawable );
	mDrawableRef = "";
	mDrawableDensity = 0.f;
	// A pending raster of the previous source must not land on the new drawable.
	mVectorRaster.reset();
	mVectorRasterUnavailable = false;
	invalidate();

	if ( NULL != mDrawable && mDrawable->isDrawableResource() ) {
		mResourceChangeConnection = reinterpret_cast<DrawableResource*>( mDrawable.get() )
										->connectResourceChange( [this]( DrawableResource& ) {
											invalidate();
											mContainer->invalidateOwner();
										} );
	}
}

void UINodeDrawable::LayerDrawable::setDrawable( TexturePtr texture ) {
	setDrawable( texture ? TextureDrawable::New( std::move( texture ) ) : DrawablePtr{} );
}

void UINodeDrawable::LayerDrawable::setDrawable( const std::string& drawableRef ) {
	if ( drawableRef == "none" ) {
		setDrawable( DrawablePtr{} );
		return;
	}

	// Rebuilding the same reference keeps its raster helper, with the raster already made; the
	// drawable setter drops the helper of any other source.
	const bool sameSource = drawableRef == mDrawableRef;
	std::unique_ptr<VectorRaster> vectorRaster = sameSource ? std::move( mVectorRaster ) : nullptr;
	const bool vectorRasterUnavailable = sameSource && mVectorRasterUnavailable;

	mDrawableRefSize = mSize;

	if ( !loadRemoteDrawable( drawableRef ) ) {
		DrawablePtr drawable = createDrawable( drawableRef, mSize );
		setDrawable( std::move( drawable ) );
		// A gradient keeps its lengths in pixels, resolved at this density.
		UINode* owner = mContainer->getOwner();
		if ( isGradientRef( drawableRef ) && owner && owner->getUISceneNode() )
			mDrawableDensity = owner->getUISceneNode()->getPixelDensity();
	} else {
		invalidate();
	}

	mDrawableRef = drawableRef;
	mVectorRaster = std::move( vectorRaster );
	mVectorRasterUnavailable = vectorRasterUnavailable;
}

bool UINodeDrawable::LayerDrawable::loadRemoteDrawable( const std::string& value ) {
	FunctionString functionType = FunctionString::parse( value );
	std::string path;

	if ( !functionType.isEmpty() ) {
		if ( functionType.getName() != "url" || functionType.getParameters().empty() )
			return false;
		path = functionType.getParameters().at( 0 );
	} else {
		path = value;
	}

	if ( !path.empty() && path.front() == '\'' && path.back() == '\'' )
		String::trimInPlace( path, '\'' );
	else if ( !path.empty() && path.front() == '"' && path.back() == '"' )
		String::trimInPlace( path, '"' );

	UINode* owner = mContainer ? mContainer->getOwner() : nullptr;
	UISceneNode* scene = owner ? owner->getUISceneNode() : nullptr;
	if ( !scene )
		return false;

	URI uri( path );
	if ( uri.getScheme().empty() )
		uri = scene->solveRelativePath( uri );

	if ( owner->isWidget() ? !owner->asType<UIWidget>()->canRequestResource( uri )
						   : !scene->canRequestResource( uri ) )
		return false;

	const Float density = scene->getPixelDensity();
	if ( value == mDrawableRef && mDrawable && density == mDrawableDensity )
		return true;

	std::string url = uri.toString();
	TexturePtr texture = scene->getResourceScope()->findTexture( url );
	if ( !texture ) {
		WebResourceRequest request;
		request.uri = uri;
		request.kind = WebResourceKind::Image;
		request.proxy = Http::getEnvProxyURI();
		texture = scene->requestWebTexture(
			std::move( request ), [url = std::move( url )]( const WebResourceResult& result ) {
				if ( !result.success )
					Log::debug( "UINodeDrawable::LayerDrawable::loadRemoteDrawable: could not "
								"download image: %s. Error: %d\n%s",
								url, result.status, result.error );
			} );
	}
	if ( texture ) {
		TextureDrawable* current =
			mDrawable && mDrawable->getDrawableType() == Drawable::TEXTUREDRAWABLE
				? static_cast<TextureDrawable*>( mDrawable.get() )
				: nullptr;
		if ( !current || current->getTexture() != texture )
			setDrawable( std::move( texture ) );
	}

	mDrawableDensity = density;
	return true;
}

bool UINodeDrawable::LayerDrawable::needsDensityRefresh() const {
	if ( mDrawableDensity == 0.f )
		return false;
	auto* owner = mContainer->getOwner();
	auto* scene = owner ? owner->getUISceneNode() : nullptr;
	return scene && scene->getPixelDensity() != mDrawableDensity;
}

DrawablePtr UINodeDrawable::LayerDrawable::createDrawable( const std::string& value,
														   const Sizef& size ) {
	return CSS::StyleSheetSpecification::instance()->getDrawableImageParser().createDrawable(
		value, size, mContainer->getOwner() );
}

const Vector2f& UINodeDrawable::LayerDrawable::getOffset() const {
	if ( mNeedsUpdate )
		const_cast<LayerDrawable*>( this )->update();

	return mOffset;
}

UINodeDrawable::RepeatX UINodeDrawable::LayerDrawable::getRepeatX() const {
	return mRepeatX;
}

UINodeDrawable::RepeatY UINodeDrawable::LayerDrawable::getRepeatY() const {
	return mRepeatY;
}

bool UINodeDrawable::LayerDrawable::setRepeatX( RepeatX repeatX ) {
	if ( mRepeatX != repeatX ) {
		mRepeatX = repeatX;
		invalidate();
		return true;
	}
	return false;
}

bool UINodeDrawable::LayerDrawable::setRepeatY( RepeatY repeatY ) {
	if ( mRepeatY != repeatY ) {
		mRepeatY = repeatY;
		invalidate();
		return true;
	}
	return false;
}

void UINodeDrawable::LayerDrawable::invalidate() {
	mNeedsUpdate = true;
}

const Sizef& UINodeDrawable::LayerDrawable::getDrawableSize() const {
	if ( mNeedsUpdate )
		const_cast<LayerDrawable*>( this )->update();

	return mDrawableSize;
}

void UINodeDrawable::LayerDrawable::setDrawableSize( const Sizef& drawableSize ) {
	mDrawableSize = drawableSize;
}

Sizef UINodeDrawable::LayerDrawable::calcDrawableSize( const std::string& drawableSizeEq ) {
	if ( !mDrawable || ( mDrawable->getDrawableType() == Drawable::TEXTUREDRAWABLE &&
						 !static_cast<TextureDrawable*>( mDrawable.get() )->getTexture() ) )
		return Sizef::Zero;

	// An SVG raster made for the drawn size keeps its SVG's natural geometry, so swapping rasters
	// neither resizes nor moves the background.
	const Sizef naturalPixels = mDrawable->getNaturalPixelsSize();
	const Sizef naturalSize = mDrawable->getNaturalSize();

	Sizef size;
	if ( drawableSizeEq == "auto" ) {
		if ( mDrawable->getDrawableType() == Drawable::RECTANGLE ||
			 mDrawable->getDrawableType() == LINEARGRADIENT ||
			 mDrawable->getDrawableType() == REPEATINGLINEARGRADIENT ||
			 mDrawable->getDrawableType() == RADIALGRADIENT ||
			 mDrawable->getDrawableType() == REPEATINGRADIALGRADIENT ) {
			size = mSize;
		} else {
			size = naturalPixels;
			// For Html mode, mOffset (from calcPosition) is in CSS‑physical pixels
			// (scaled by PixelDensity via convertLength -> dpToPx), but
			// getPixelsSize() returns raw image pixels.  Scale the intrinsic
			// size so both values use the same coordinate system, otherwise
			// the visible sprite‑atlas region drifts when PixelDensity != 1.
			// An SVG's natural size is already at the density.
			if ( mContainer->getBackgroundMode() == BackgroundMode::Html &&
				 !mDrawable->isVectorRaster() ) {
				size *= PixelDensity::getPixelDensity() / mDrawable->getRasterScale();
			}
		}
	} else if ( drawableSizeEq == "expand" ) {
		size = mSize;
	} else if ( drawableSizeEq == "contain" ) {
		Sizef drawableSize( naturalSize );
		Float Scale1 = mSize.getWidth() / drawableSize.getWidth();
		Float Scale2 = mSize.getHeight() / drawableSize.getHeight();
		Scale1 = eemin( Scale1, Scale2 );
		size = Sizef( drawableSize.getWidth() * Scale1, drawableSize.getHeight() * Scale1 );
	} else if ( drawableSizeEq == "cover" ) {
		Sizef drawableSize( naturalSize );
		Float Scale1 = mSize.getWidth() / drawableSize.getWidth();
		Float Scale2 = mSize.getHeight() / drawableSize.getHeight();
		Scale1 = eemax( Scale1, Scale2 );
		size = Sizef( drawableSize.getWidth() * Scale1, drawableSize.getHeight() * Scale1 );
	} else {
		auto sizePart = splitWhitespace( drawableSizeEq );
		if ( sizePart.size() == 1 )
			sizePart.values[sizePart.count++] = "auto";

		if ( sizePart.size() == 2 ) {
			if ( sizePart[0] == "auto" && sizePart[1] == "auto" ) {
				if ( mDrawable->getDrawableType() == Drawable::RECTANGLE ||
					 mDrawable->getDrawableType() == Drawable::LINEARGRADIENT ||
					 mDrawable->getDrawableType() == Drawable::REPEATINGLINEARGRADIENT ||
					 mDrawable->getDrawableType() == Drawable::RADIALGRADIENT ||
					 mDrawable->getDrawableType() == Drawable::REPEATINGRADIALGRADIENT ) {
					size = mSize;
				} else {
					size = naturalSize;
				}
			} else if ( sizePart[0] != "auto" ) {
				// Percentages resolve against the box the layer is drawn in: the owner's own
				// size is not snapped to whole pixels, so 100% could overshoot the box.
				CSS::StyleSheetLength wl( sizePart[0] );
				size.x = mContainer->getOwner()->convertLength( wl, mSize.getWidth() );

				if ( sizePart[1] == "auto" ) {
					Sizef drawableSize( naturalSize );
					size.y =
						drawableSize.getHeight() * ( size.getWidth() / drawableSize.getWidth() );
				} else {
					CSS::StyleSheetLength hl( sizePart[1] );
					size.y = mContainer->getOwner()->convertLength( hl, mSize.getHeight() );
				}
			} else {
				CSS::StyleSheetLength hl( sizePart[1] );
				size.y = mContainer->getOwner()->convertLength( hl, mSize.getHeight() );

				Sizef drawableSize( naturalSize );
				size.x = drawableSize.getWidth() * ( size.getHeight() / drawableSize.getHeight() );
			}
		}
	}

	return size;
}

Vector2f UINodeDrawable::LayerDrawable::calcPosition( const std::string& positionXEq,
													  const std::string& positionYEq ) {
	Vector2f position( Vector2f::Zero );

	const std::string_view positionX =
		positionXEq.empty() ? std::string_view{ "center" } : std::string_view{ positionXEq };
	const std::string_view positionY =
		positionYEq.empty() ? std::string_view{ "center" } : std::string_view{ positionYEq };
	auto posX = splitWhitespace( positionX );
	auto posY = splitWhitespace( positionY );

	if ( posX.empty() || posY.empty() )
		return position;

	// start and end are the edges of the owner's direction.
	const bool rtl = mContainer->getOwner()->isRTL();
	for ( std::size_t i = 0; i < posX.count; ++i ) {
		if ( posX.values[i] == "start" )
			posX.values[i] = rtl ? "right" : "left";
		else if ( posX.values[i] == "end" )
			posX.values[i] = rtl ? "left" : "right";
	}

	bool needsRoundingX = positionX.back() == '%';
	bool needsRoundingY = positionY.back() == '%';

	// Like the layer size, positions resolve against the box the layer is drawn in.
	Float refWidth = mSize.getWidth();
	Float refHeight = mSize.getHeight();
	Float originOffX = 0;
	Float originOffY = 0;

	if ( mContainer->getBackgroundMode() == BackgroundMode::Html &&
		 mOrigin == Origin::ContentBox ) {
		Rectf pad = mContainer->getOwner()->getPixelsPadding();
		refWidth -= pad.Left + pad.Right;
		refHeight -= pad.Top + pad.Bottom;
		originOffX = pad.Left;
		originOffY = pad.Top;
	}

	if ( posX.size() == 2 ) {
		CSS::StyleSheetLength xl1( posX[0] );
		CSS::StyleSheetLength xl2( posX[1] );

		position.x =
			mContainer->getOwner()->convertLength( xl1, refWidth - mDrawableSize.getWidth() );

		Float xl2Val =
			mContainer->getOwner()->convertLength( xl2, refWidth - mDrawableSize.getWidth() );

		position.x += ( posX[0] == "right" ) ? -xl2Val : xl2Val;
	} else {
		CSS::StyleSheetLength xl( posX[0] );
		position.x =
			mContainer->getOwner()->convertLength( xl, refWidth - mDrawableSize.getWidth() );
	}

	if ( posY.size() == 2 ) {
		CSS::StyleSheetLength yl1( posY[0] );
		CSS::StyleSheetLength yl2( posY[1] );

		position.y =
			mContainer->getOwner()->convertLength( yl1, refHeight - mDrawableSize.getHeight() );

		Float xl2Val =
			mContainer->getOwner()->convertLength( yl2, refHeight - mDrawableSize.getHeight() );

		position.y += ( posY[0] == "bottom" ) ? -xl2Val : xl2Val;
	} else {
		CSS::StyleSheetLength yl( posY[0] );
		position.y =
			mContainer->getOwner()->convertLength( yl, refHeight - mDrawableSize.getHeight() );
	}

	position.x += originOffX;
	position.y += originOffY;

	if ( needsRoundingX )
		position.x = Math::round( position.x );

	if ( needsRoundingY )
		position.y = Math::round( position.y );

	return position;
}

const std::string& UINodeDrawable::LayerDrawable::getSizeEq() const {
	return mSizeEq;
}

bool UINodeDrawable::LayerDrawable::setSizeEq( const std::string& sizeEq ) {
	if ( mSizeEq != sizeEq ) {
		mSizeEq = sizeEq;
		invalidate();
		return true;
	}
	return false;
}

bool UINodeDrawable::LayerDrawable::setOrigin( const std::string& origin ) {
	if ( mOriginEq != origin ) {
		mOriginEq = origin;
		mOrigin = originFromText( origin );
		invalidate();
		return true;
	}
	return false;
}

bool UINodeDrawable::LayerDrawable::setClip( const std::string& clip ) {
	if ( mClipEq != clip ) {
		mClipEq = clip;
		mClip = clipFromText( clip );
		invalidate();
		return true;
	}
	return false;
}

bool UINodeDrawable::LayerDrawable::setAttachment( const std::string& attachment ) {
	if ( mAttachmentEq != attachment ) {
		mAttachmentEq = attachment;
		mAttachment = attachmentFromText( attachment );
		invalidate();
		return true;
	}
	return false;
}

UINodeDrawable::LayerDrawable::Origin UINodeDrawable::LayerDrawable::getOrigin() const {
	return mOrigin;
}

UINodeDrawable::LayerDrawable::Clip UINodeDrawable::LayerDrawable::getClip() const {
	return mClip;
}

UINodeDrawable::LayerDrawable::Attachment UINodeDrawable::LayerDrawable::getAttachment() const {
	return mAttachment;
}

const std::string& UINodeDrawable::LayerDrawable::getOriginEq() const {
	return mOriginEq;
}

const std::string& UINodeDrawable::LayerDrawable::getClipEq() const {
	return mClipEq;
}

const std::string& UINodeDrawable::LayerDrawable::getAttachmentEq() const {
	return mAttachmentEq;
}

const std::string& UINodeDrawable::LayerDrawable::getPositionY() const {
	return mPositionY;
}

bool UINodeDrawable::LayerDrawable::setPositionY( const std::string& positionY ) {
	if ( mPositionY != positionY ) {
		mPositionY = positionY;
		invalidate();
		return true;
	}
	return false;
}

const std::string& UINodeDrawable::LayerDrawable::getPositionX() const {
	return mPositionX;
}

bool UINodeDrawable::LayerDrawable::setPositionX( const std::string& positionX ) {
	if ( mPositionX != positionX ) {
		mPositionX = positionX;
		invalidate();
		return true;
	}
	return false;
}

void UINodeDrawable::LayerDrawable::setOffset( const Vector2f& offset ) {
	mOffset = offset;
}

std::string UINodeDrawable::LayerDrawable::getOffsetEq() {
	return String::fromFloat( mOffset.x, "px" ) + " " + String::fromFloat( mOffset.y, "px" );
}

void UINodeDrawable::LayerDrawable::onPositionChange() {
	invalidate();
}

void UINodeDrawable::LayerDrawable::onColorFilterChange() {
	mColorWasSet = true;
	invalidate();
}

void UINodeDrawable::LayerDrawable::update() {
	if ( mDrawable == NULL )
		return;

	// Drawables built from a reference can depend on the layer size. A copy, because the setter
	// resets the member it would otherwise be reading.
	if ( !mDrawableRef.empty() &&
		 ( ( mDrawableRefSize != mSize && drawableRefDependsOnSize( mDrawableRef ) ) ||
		   needsDensityRefresh() ) ) {
		const std::string drawableRef = mDrawableRef;
		setDrawable( drawableRef );
	}

	mDrawableSize = calcDrawableSize( mSizeEq );
	mOffset = calcPosition( mPositionX, mPositionY );

	mNeedsUpdate = false;

	updateVectorRaster();
}

void UINodeDrawable::LayerDrawable::updateVectorRaster() {
	if ( mDrawableRef.empty() ) {
		mVectorRaster.reset();
		return;
	}
	if ( !mVectorRaster ) {
		if ( mVectorRasterUnavailable )
			return;
		// Most layers never draw an SVG raster: create the helper only for those that do.
		if ( !mDrawable || !mDrawable->isVectorRaster() )
			return;
		UINode* owner = mContainer->getOwner();
		mVectorRaster = VectorRaster::create(
			owner,
			CSS::DrawableImageParser::urlSource( FunctionString::parse( mDrawableRef ), owner ),
			[this] { return VectorRaster::textureDrawableOf( mDrawable ); } );
		if ( !mVectorRaster ) {
			mVectorRasterUnavailable = true;
			return;
		}
	}
	mVectorRaster->update( mDrawableSize );
}

}} // namespace EE::UI
