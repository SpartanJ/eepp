#include "vectorraster.hpp"
#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/image.hpp>
#include <eepp/graphics/sprite.hpp>
#include <eepp/graphics/texture.hpp>
#include <eepp/graphics/texturedrawable.hpp>
#include <eepp/network/http.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/css/propertydefinition.hpp>
#include <eepp/ui/uiicon.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/webresourcecache.hpp>
#include <eepp/window/engine.hpp>

namespace EE { namespace UI {

UIImage* UIImage::New() {
	return eeNew( UIImage, () );
}

UIImage* UIImage::NewWithTag( const std::string& tag ) {
	return eeNew( UIImage, ( tag ) );
}

UIImage::UIImage( const std::string& tag ) :
	UIWidget( tag ), mScaleType( UIScaleType::None ), mColor(), mAlignOffset( 0, 0 ) {
	mFlags |= UI_AUTO_SIZE;

	applyDefaultTheme();
}

UIImage::UIImage() : UIImage( "image" ) {}

void UIImage::onPixelDensityChange( Float oldDensity, Float newDensity ) {
	UIWidget::onPixelDensityChange( oldDensity, newDensity );
	// A size limit can depend on a parent that still has its pre-layout size. Keep the
	// drawable current for layout and fit the image once that parent has settled.
	mPendingDensityAutoSize =
		mUISceneNode && mUISceneNode->mDensityTransition &&
		( !sizeLimits().minWidthEq.empty() || !sizeLimits().maxWidthEq.empty() ||
		  !sizeLimits().minHeightEq.empty() || !sizeLimits().maxHeightEq.empty() );
	if ( mNamedIcon ) {
		// An owner-sized icon is recreated by its owner.
		if ( !mNamedIcon->sizedByOwner ) {
			mNamedIcon->sizeDp = 0;
			updateIconDrawable();
			calcDestSize();
		}
		return;
	}
	if ( auto drawable = UIIcon::recreateDrawableForDensity( mDrawable, newDensity ) ) {
		if ( mSizeFromDrawable && !mPendingDensityAutoSize )
			resizeToDrawable( *drawable );
		setDrawable( std::move( drawable ) );
	} else {
		onAutoSize();
	}
	calcDestSize();
}

void UIImage::onAfterPixelDensityLayout() {
	if ( mPendingDensityAutoSize ) {
		mPendingDensityAutoSize = false;
		const Sizef oldSize( mSize );
		if ( mSizeFromDrawable && mDrawable )
			resizeToDrawable( *mDrawable );
		onAutoSize();
		if ( mSize != oldSize )
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentReplacedFormatting );
		calcDestSize();
	}
	UIWidget::onAfterPixelDensityLayout();
}

UIImage::~UIImage() {
	clearDrawable();
}

Uint32 UIImage::getType() const {
	return UI_TYPE_IMAGE;
}

bool UIImage::isType( const Uint32& type ) const {
	return UIImage::getType() == type ? true : UIWidget::isType( type );
}

UIImage* UIImage::setDrawable( DrawablePtr drawable ) {
	if ( !mUpdatingIcon )
		mNamedIcon.reset();
	if ( drawable == mDrawable )
		return this;
	// The raster helper belongs to one source; the src handler sets it again.
	mVectorRaster.reset();

	Sizef oldSize( mSize );

	clearDrawable();

	mDrawable = std::move( drawable );
	sendCommonEvent( Event::OnResourceChange );

	if ( mDrawable ) {
		if ( mDrawable->getDrawableType() == Drawable::SPRITE ) {
			if ( !isSubscribedForScheduledUpdate() )
				subscribeScheduledUpdate();

			mSpriteChangeCb =
				static_cast<Sprite*>( mDrawable.get() )
					->pushEventsCallback( [this]( auto, auto, auto ) { invalidateDraw(); } );
		} else {
			if ( mDrawable->isDrawableResource() ) {
				mResourceChangeConnection =
					static_cast<DrawableResource*>( mDrawable.get() )
						->connectResourceChange(
							[this]( DrawableResource& ) { onDrawableResourceChange(); } );
			}
		}
	}
	if ( ( !mDrawable || mDrawable->getDrawableType() != Drawable::SPRITE ) &&
		 isSubscribedForScheduledUpdate() )
		unsubscribeScheduledUpdate();

	onAutoSize();

	if ( mSize != oldSize )
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentReplacedFormatting );

	autoAlign();

	invalidateDraw();

	return this;
}

UIImage* UIImage::setDrawable( TexturePtr texture ) {
	return setDrawable( texture ? TextureDrawable::New( std::move( texture ) ) : DrawablePtr{} );
}

Sizef UIImage::getContentNaturalPixelsSize() const {
	return mDrawable ? mDrawable->getNaturalPixelsSize() : Sizef::Zero;
}

void UIImage::onAutoSize() {
	if ( mPendingDensityAutoSize || !mDrawable )
		return;

	Sizef drawableSize = getContentNaturalPixelsSize();
	if ( drawableSize.getWidth() <= 0 || drawableSize.getHeight() <= 0 )
		return;

	Sizef size( getPixelsSize() );
	const bool needsNaturalSize = ( mFlags & UI_AUTO_SIZE ) && size == Sizef::Zero;
	if ( needsNaturalSize )
		size = drawableSize.asInt().asFloat();

	if ( mWidthPolicy == SizePolicy::WrapContent && mHeightPolicy == SizePolicy::WrapContent ) {
		size.x = (int)drawableSize.getWidth() + mPaddingPx.Left + mPaddingPx.Right;
		size.y = (int)drawableSize.getHeight() + mPaddingPx.Top + mPaddingPx.Bottom;

		if ( !sizeLimits().maxWidthEq.empty() ) {
			Float maxWidth = lengthFromValue( sizeLimits().maxWidthEq,
											  CSS::PropertyRelativeTarget::ContainingBlockWidth );

			if ( size.x > maxWidth ) {
				Float scale =
					( maxWidth - mPaddingPx.Left - mPaddingPx.Right ) / drawableSize.getWidth();
				size.x = maxWidth;
				size.y =
					(int)( drawableSize.getHeight() * scale ) + mPaddingPx.Top + mPaddingPx.Bottom;
			}
		}

		if ( !sizeLimits().maxHeightEq.empty() ) {
			Float maxHeight = lengthFromValue( sizeLimits().maxHeightEq,
											   CSS::PropertyRelativeTarget::ContainingBlockHeight );

			if ( size.y > maxHeight ) {
				Float scale =
					( maxHeight - mPaddingPx.Top - mPaddingPx.Bottom ) / drawableSize.getHeight();
				size.y = maxHeight;
				size.x =
					(int)( drawableSize.getWidth() * scale ) + mPaddingPx.Left + mPaddingPx.Right;
			}
		}
	} else if ( mWidthPolicy == SizePolicy::WrapContent ) {
		Float contentHeight = std::max( 0.f, size.y - mPaddingPx.Top - mPaddingPx.Bottom );
		size.x = (int)( contentHeight * ( drawableSize.getWidth() / drawableSize.getHeight() ) ) +
				 mPaddingPx.Left + mPaddingPx.Right;
		if ( !sizeLimits().maxWidthEq.empty() ) {
			size.x = std::min(
				size.x, lengthFromValue( sizeLimits().maxWidthEq,
										 CSS::PropertyRelativeTarget::ContainingBlockWidth ) );
		}
	} else if ( mHeightPolicy == SizePolicy::WrapContent ) {
		Float contentWidth = std::max( 0.f, size.x - mPaddingPx.Left - mPaddingPx.Right );

		if ( !sizeLimits().maxWidthEq.empty() ) {
			Float maxWidth = lengthFromValue( sizeLimits().maxWidthEq,
											  CSS::PropertyRelativeTarget::ContainingBlockWidth );
			Float maxContentWidth = std::max( 0.f, maxWidth - mPaddingPx.Left - mPaddingPx.Right );
			if ( contentWidth > maxContentWidth ) {
				contentWidth = maxContentWidth;
				size.x = maxWidth;
			}
		}

		size.y = (int)( contentWidth * ( drawableSize.getHeight() / drawableSize.getWidth() ) ) +
				 mPaddingPx.Top + mPaddingPx.Bottom;
		if ( !sizeLimits().maxHeightEq.empty() ) {
			size.y = std::min(
				size.y, lengthFromValue( sizeLimits().maxHeightEq,
										 CSS::PropertyRelativeTarget::ContainingBlockHeight ) );
		}
	}

	if ( mSize != size ) {
		// The axes it sizes are in pixels from then on: its natural size, or a wrap-content axis.
		// Another keeps its unit, also when a limit as max-width changes it.
		const Uint8 sizedAxes = ( needsNaturalSize ? PhysicalSize : 0 ) |
								( mWidthPolicy == SizePolicy::WrapContent ? PhysicalWidth : 0 ) |
								( mHeightPolicy == SizePolicy::WrapContent ? PhysicalHeight : 0 );
		setInternalPixelsSize( size, sizedAxes );
		mSizeFromDrawable = needsNaturalSize && mWidthPolicy == SizePolicy::Fixed &&
							mHeightPolicy == SizePolicy::Fixed && mSize == size;
	}
}

void UIImage::resizeToDrawable( Drawable& drawable ) {
	const auto size = drawable.getPixelsSize().asInt().asFloat();
	setInternalPixelsSize( size );
	mSizeFromDrawable = mSize == size;
}

void UIImage::calcDestSize() {
	if ( mScaleType == UIScaleType::Expand ) {
		mDestSize = Sizef( mSize.x - mPaddingPx.Left - mPaddingPx.Right,
						   mSize.y - mPaddingPx.Top - mPaddingPx.Bottom );
	} else if ( mScaleType == UIScaleType::FitInside ) {
		if ( NULL == mDrawable )
			return;

		Sizef pxSize( mDrawable->getNaturalPixelsSize() );
		if ( pxSize.x <= 0 || pxSize.y <= 0 ) {
			mDestSize = Sizef::Zero;
			autoAlign();
			return;
		}
		Float Scale1 = ( mSize.x - mPaddingPx.Left - mPaddingPx.Right ) / pxSize.x;
		Float Scale2 = ( mSize.y - mPaddingPx.Top - mPaddingPx.Bottom ) / pxSize.y;

		if ( Scale1 < 1 || Scale2 < 1 ) {
			if ( Scale2 < Scale1 )
				Scale1 = Scale2;

			mDestSize = Sizef( pxSize.x * Scale1, pxSize.y * Scale1 );
		} else {
			mDestSize = pxSize;
		}
	} else if ( mDrawable ) {
		mDestSize = mDrawable->getNaturalPixelsSize();
	}

	mDestSize = mDestSize.floor();

	autoAlign();

	if ( mVectorRaster )
		mVectorRaster->update( mDestSize );
}

void UIImage::draw() {
	UINode::draw();

	if ( mVisible && NULL != mDrawable && 0.f != mAlpha ) {
		calcDestSize();

		mDrawable->setColor( Node::getColor( mColor ) );
		mDrawable->draw( Vector2f( std::trunc( mScreenPos.x ) + std::trunc( mAlignOffset.x ),
								   std::trunc( mScreenPos.y ) + std::trunc( mAlignOffset.y ) ),
						 mDestSize );
		mDrawable->clearColor();
	}
}

const DrawablePtr& UIImage::getDrawable() const {
	return mDrawable;
}

const Color& UIImage::getColor() const {
	return mColor;
}

UIImage* UIImage::setColor( const Color& col ) {
	if ( mColor != col ) {
		mColor = col;
		invalidateDraw();
	}
	return this;
}

void UIImage::autoAlign() {
	if ( NULL == mDrawable )
		return;

	if ( Font::getHorizontalAlign( mFlags ) == UI_HALIGN_CENTER ) {
		mAlignOffset.x = ( mSize.getWidth() - mDestSize.x ) / 2;
	} else if ( Font::getHorizontalAlign( mFlags ) == UI_HALIGN_RIGHT ) {
		mAlignOffset.x = mSize.getWidth() - mDestSize.x - mPaddingPx.Right;
	} else {
		mAlignOffset.x = mPaddingPx.Left;
	}

	if ( Font::getVerticalAlign( mFlags ) == UI_VALIGN_CENTER ) {
		mAlignOffset.y = ( mSize.getHeight() - mDestSize.y ) / 2;
	} else if ( Font::getVerticalAlign( mFlags ) == UI_VALIGN_BOTTOM ) {
		mAlignOffset.y = mSize.getHeight() - mDestSize.y - mPaddingPx.Bottom;
	} else {
		mAlignOffset.y = mPaddingPx.Top;
	}
}

void UIImage::clearDrawable() {
	if ( mDrawable && mDrawable->getDrawableType() == Drawable::SPRITE ) {
		static_cast<Sprite*>( mDrawable.get() )->popEventsCallback( mSpriteChangeCb );
		mSpriteChangeCb = 0;
	}

	mResourceChangeConnection.disconnect();
	mDrawable.reset();
}

void UIImage::onDrawableResourceChange() {
	runOnMainThread( [this] {
		auto s = mSize;
		onAutoSize();
		calcDestSize();
		if ( mSize != s )
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentReplacedFormatting );
		invalidateDraw();
	} );
}

void UIImage::loadRemoteDrawable( const Network::URI& uri ) {
	UISceneNode* scene = getUISceneNode();
	if ( !scene )
		return;

	std::string url = uri.toString();
	if ( TexturePtr texture = scene->getResourceScope()->findTexture( url ) ) {
		TextureDrawable* current =
			mDrawable && mDrawable->getDrawableType() == Drawable::TEXTUREDRAWABLE
				? static_cast<TextureDrawable*>( mDrawable.get() )
				: nullptr;
		if ( !current || current->getTexture() != texture )
			setDrawable( std::move( texture ) );
		return;
	}
	WebResourceRequest request;
	request.uri = uri;
	request.kind = WebResourceKind::Image;
	request.proxy = Http::getEnvProxyURI();
	TexturePtr texture = scene->requestWebTexture(
		std::move( request ), [url = std::move( url )]( const WebResourceResult& result ) {
			if ( !result.success )
				Log::debug( "UIImage::loadRemoteDrawable: could not download image: %s. Error: "
							"%d\n%s",
							url, result.status, result.error );
		} );
	if ( texture ) {
		TextureDrawable* current =
			mDrawable && mDrawable->getDrawableType() == Drawable::TEXTUREDRAWABLE
				? static_cast<TextureDrawable*>( mDrawable.get() )
				: nullptr;
		if ( !current || current->getTexture() != texture )
			setDrawable( std::move( texture ) );
	}
}

void UIImage::onSizeChange() {
	mSizeFromDrawable = false;
	updateIconDrawable();
	onAutoSize();
	calcDestSize();
	UIWidget::onSizeChange();
}

void UIImage::onPaddingChange() {
	updateIconDrawable();
	UIWidget::onPaddingChange();
}

void UIImage::updateIconDrawable() {
	// Until the layout gives the image a height, use a common icon size.
	static constexpr Float FallbackIconSizeDp = 16;
	if ( !mNamedIcon || mNamedIcon->sizedByOwner || mUpdatingIcon )
		return;
	UIIcon* icon = getUISceneNode()->findIcon( mNamedIcon->name );
	if ( nullptr == icon )
		return;
	Float sizeDp = getSize().getHeight() - mPadding.Top - mPadding.Bottom;
	if ( sizeDp <= 0 )
		sizeDp = FallbackIconSizeDp;
	if ( sizeDp == mNamedIcon->sizeDp )
		return;
	DrawablePtr drawable = icon->createDrawableDp( sizeDp, getUISceneNode()->getPixelDensity() );
	if ( !drawable )
		return;
	mNamedIcon->sizeDp = sizeDp;
	mUpdatingIcon = true;
	setDrawable( std::move( drawable ) );
	mUpdatingIcon = false;
}

bool UIImage::setIcon( const std::string& iconName ) {
	if ( nullptr == getUISceneNode()->findIcon( iconName ) )
		return false;
	setDrawable( DrawablePtr{} );
	mNamedIcon = std::make_unique<NamedIcon>( NamedIcon{ iconName, 0, false } );
	updateIconDrawable();
	return true;
}

void UIImage::setIconSource( const std::string& iconName, Float sizeDp ) {
	mNamedIcon = std::make_unique<NamedIcon>( NamedIcon{ iconName, sizeDp, true } );
}

const std::string& UIImage::getIconName() const {
	static const std::string empty;
	return mNamedIcon ? mNamedIcon->name : empty;
}

Float UIImage::getIconSizeDp() const {
	return mNamedIcon ? mNamedIcon->sizeDp : 0;
}

void UIImage::onSizePolicyChange() {
	onAutoSize();
	UIWidget::onSizePolicyChange();
}

void UIImage::onAlignChange() {
	UIWidget::onAlignChange();
	onAutoSize();
	calcDestSize();
}

const Vector2f& UIImage::getAlignOffset() const {
	return mAlignOffset;
}

Float UIImage::getMinIntrinsicWidth() const {
	if ( mWidthPolicy == SizePolicy::Fixed )
		return getPropertyWidth();
	if ( mDrawable )
		return mDrawable->getMinIntrinsicWidth() + mPaddingPx.Left + mPaddingPx.Right;
	return mPaddingPx.Left + mPaddingPx.Right;
}

Float UIImage::getMaxIntrinsicWidth() const {
	if ( mWidthPolicy == SizePolicy::Fixed )
		return getPropertyWidth();
	if ( mDrawable )
		return mDrawable->getMaxIntrinsicWidth() + mPaddingPx.Left + mPaddingPx.Right;
	return mPaddingPx.Left + mPaddingPx.Right;
}

std::string UIImage::getPropertyString( const PropertyDefinition* propertyDef,
										const Uint32& propertyIndex ) const {
	if ( NULL == propertyDef )
		return "";

	switch ( propertyDef->getPropertyId() ) {
		case PropertyId::TextAlign:
			return UIHorizontalAlignmentHelper::toString( getTextAlignment() );
		case PropertyId::Gravity:
			return getGravityString();
		case PropertyId::Src:
			// TODO: Implement src.
			return "";
		case PropertyId::Icon:
			return getIconName();
		case PropertyId::ScaleType:
			return getScaleType() == UIScaleType::FitInside
					   ? "fit-inside"
					   : ( getScaleType() == UIScaleType::Expand ? "expand" : "none" );
		case PropertyId::Tint:
			return getColor().toHexString();
		default:
			return UIWidget::getPropertyString( propertyDef, propertyIndex );
	}
}

void UIImage::scheduledUpdate( const Time& time ) {
	if ( mDrawable && mDrawable->getDrawableType() == Drawable::SPRITE )
		static_cast<Sprite*>( mDrawable.get() )->update( time );
}

std::vector<PropertyId> UIImage::getPropertiesImplemented() const {
	auto props = UIWidget::getPropertiesImplemented();
	auto local = { PropertyId::ScaleType, PropertyId::Tint, PropertyId::TextAlign,
				   PropertyId::Gravity, PropertyId::Icon };
	props.insert( props.end(), local.begin(), local.end() );
	return props;
}

bool UIImage::applyProperty( const StyleSheetProperty& attribute ) {
	if ( !checkPropertyDefinition( attribute ) )
		return false;

	switch ( attribute.getPropertyDefinition()->getPropertyId() ) {
		case PropertyId::TextAlign:
			applyTextAlignProperty( attribute );
			break;
		case PropertyId::Src: {
			if ( attribute.getValue().empty() ) {
				setDrawable( DrawablePtr{} );
				break;
			}

			std::string path( attribute.getValue() );
			URI uri( path );
			UISceneNode* scene = getUISceneNode();

			if ( scene && uri.getScheme().empty() && !scene->getURI().empty() ) {
				uri = scene->solveRelativePath( uri );
				path = uri.toString();
			}

			if ( DrawableResolver::isRemoteURL( path ) ) {
				// The document can't load the ones of some schemes.
				if ( canRequestResource( uri ) )
					loadRemoteDrawable( uri );
				else
					setDrawable( DrawablePtr{} );
			} else if ( uri.getScheme() == "file" && !canLoadFiles() ) {
				setDrawable( DrawablePtr{} );
			} else if ( DrawablePtr deferred =
							mDeferLoad && scene && uri.getScheme() == "file"
								? scene->getDrawableResolver().resolveAsync( path )
								: DrawablePtr{} ) {
				setDrawable( std::move( deferred ) );
			} else if ( DrawablePtr createdDrawable = StyleSheetSpecification::instance()
														  ->getDrawableImageParser()
														  .createDrawable( path, mSize, this ) ) {
				setDrawable( std::move( createdDrawable ) );
			} else if ( scene ) {
				setDrawable( scene->getDrawableResolver().resolve( path ) );
			} else {
				DrawableResolver resolver( defaultResourceScope() );
				setDrawable( resolver.resolve( path ) );
			}
			mVectorRaster = VectorRaster::create( this, std::move( path ), [this] {
				return VectorRaster::textureDrawableOf( mDrawable );
			} );
			break;
		}
		case PropertyId::Icon: {
			const std::string& val = attribute.getValue();
			if ( !setIcon( val ) ) {
				if ( DrawablePtr icon = StyleSheetSpecification::instance()
											->getDrawableImageParser()
											.createDrawable( val, getPixelsSize(), this ) )
					setDrawable( std::move( icon ) );
			}
			break;
		}
		case PropertyId::ScaleType: {
			const std::string& val = attribute.getValue();
			if ( String::iequals( val, "expand" ) )
				setScaleType( UIScaleType::Expand );
			else if ( String::iequals( val, "fit-inside" ) ||
					  String::iequals( val, "fit_inside" ) || String::iequals( val, "fitinside" ) )
				setScaleType( UIScaleType::FitInside );
			else if ( String::iequals( val, "none" ) )
				setScaleType( UIScaleType::None );
			break;
		}
		case PropertyId::Tint:
			setColor( attribute.asColor() );
			break;
		case PropertyId::Width:
		case PropertyId::Height:
			unsetFlags( UI_AUTO_SIZE );
			return UIWidget::applyProperty( attribute );
		case PropertyId::Defer:
			mDeferLoad = attribute.getValue().empty() ? true : attribute.asBool();
			break;
		default:
			return UIWidget::applyProperty( attribute );
	}

	return true;
}

const UIScaleType& UIImage::getScaleType() const {
	return mScaleType;
}

UIImage* UIImage::setScaleType( const UIScaleType& scaleType ) {
	if ( mScaleType != scaleType ) {
		mScaleType = scaleType;
		calcDestSize();
		invalidateDraw();
	}
	return this;
}

}} // namespace EE::UI
