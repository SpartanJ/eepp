#include "vectorraster.hpp"
#include <eepp/ui/accessibility/accessibilitywidgetresolver.hpp>
#include <eepp/ui/flexlayouter.hpp>
#include <eepp/ui/uihtmlimage.hpp>
#include <eepp/ui/webresourcecache.hpp>
#define PUGIXML_HEADER_ONLY
#include <eepp/graphics/pixeldensity.hpp>
#include <eepp/graphics/sprite.hpp>
#include <eepp/graphics/text.hpp>
#include <eepp/graphics/texturedrawable.hpp>
#include <eepp/network/http.hpp>
#include <eepp/system/log.hpp>
#include <eepp/ui/css/drawableimageparser.hpp>
#include <eepp/ui/uirichtext.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uistyle.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/window/engine.hpp>
#include <pugixml/pugixml.hpp>

namespace EE { namespace UI {

UIHTMLImage* UIHTMLImage::New() {
	return eeNew( UIHTMLImage, () );
}

UIHTMLImage::UIHTMLImage() : UIHTMLWidget( "img" ) {
	mFlags |= UI_HTML_ELEMENT;
	mWidthPolicy = mHeightPolicy = SizePolicy::WrapContent;
	setDisplay( CSSDisplay::Inline );
}

UIHTMLImage::~UIHTMLImage() {
	clearDrawable();
}

Uint32 UIHTMLImage::getType() const {
	return UI_TYPE_HTML_IMAGE;
}

bool UIHTMLImage::isType( const Uint32& type ) const {
	return type == getType() || UIHTMLWidget::isType( type );
}

void UIHTMLImage::loadFromXmlNode( const pugi::xml_node& node ) {
	for ( auto& attr : node.attributes() )
		if ( String::iequals( attr.name(), "alt" ) ) {
			mAlt = attr.value();
			break;
		}
	UIHTMLWidget::loadFromXmlNode( node );
}

void UIHTMLImage::draw() {
	if ( mVisible && getDrawable() && mAlpha != 0.f ) {
		UIHTMLWidget::draw();
		calcDestSize();
		mDrawable->setColor( Node::getColor( mColor ) );
		mDrawable->draw( { std::trunc( mScreenPos.x ) + std::trunc( mAlignOffset.x ),
						   std::trunc( mScreenPos.y ) + std::trunc( mAlignOffset.y ) },
						 mDestSize );
		mDrawable->clearColor();
		return;
	}
	if ( !mVisible || mAlpha == 0.f || mAlt.empty() )
		return;
	UINode::draw();
	if ( !updateAltText() )
		return;
	const Rectf edges = getPixelsContentOffset();
	const Sizef available( mSize.x - edges.Left - edges.Right, mSize.y - edges.Top - edges.Bottom );
	if ( available.x <= 0.f || available.y <= 0.f )
		return;
	const Sizef text( mAltText->getTextWidth(), mAltText->getTextHeight() );
	Color color = mAltText->getFontStyleConfig().FontColor;
	color.a = static_cast<Uint8>( mAlpha );
	mAltText->setFillColor( color );
	// A size given to the image can be too small for the text.
	const bool clips = text.x > available.x + 1.f || text.y > available.y + 1.f;
	if ( clips )
		clipSmartEnable( mScreenPos.x + edges.Left, mScreenPos.y + edges.Top, available.x,
						 available.y );
	mAltText->draw(
		std::trunc( mScreenPos.x + edges.Left + eemax( 0.f, ( available.x - text.x ) * 0.5f ) ),
		std::trunc( mScreenPos.y + edges.Top + eemax( 0.f, ( available.y - text.y ) * 0.5f ) ) );
	if ( clips )
		clipSmartDisable();
}

const DrawablePtr& UIHTMLImage::getDrawable() const {
	return mDrawable;
}

UIHTMLImage* UIHTMLImage::setDrawable( DrawablePtr drawable ) {
	mRemoteFailed.reset();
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
			if ( mDrawable->isDrawableResource() )
				mResourceChangeConnection =
					static_cast<DrawableResource*>( mDrawable.get() )
						->connectResourceChange(
							[this]( DrawableResource& ) { onDrawableResourceChange(); } );
		}
	}
	if ( ( !mDrawable || mDrawable->getDrawableType() != Drawable::SPRITE ) &&
		 isSubscribedForScheduledUpdate() )
		unsubscribeScheduledUpdate();
	autoSizeImage();
	if ( mSize != oldSize )
		notifyLayoutAttrChangeParent( LayoutInvalidation::ParentReplacedFormatting );
	calcDestSize();
	invalidateIntrinsicSize();
	invalidateDraw();
	return this;
}

UIHTMLImage* UIHTMLImage::setDrawable( TexturePtr texture ) {
	return setDrawable( texture ? TextureDrawable::New( std::move( texture ) ) : DrawablePtr{} );
}

const Color& UIHTMLImage::getColor() const {
	return mColor;
}

UIHTMLImage* UIHTMLImage::setColor( const Color& color ) {
	if ( mColor != color ) {
		mColor = color;
		invalidateDraw();
	}
	return this;
}

const Vector2f& UIHTMLImage::getAlignOffset() const {
	return mAlignOffset;
}

bool UIHTMLImage::applyProperty( const StyleSheetProperty& property ) {
	if ( !checkPropertyDefinition( property ) )
		return false;
	const PropertyId propertyId = property.getPropertyDefinition()->getPropertyId();
	switch ( propertyId ) {
		case PropertyId::Src: {
			if ( property.getValue().empty() ) {
				setDrawable( DrawablePtr{} );
				break;
			}
			std::string path( property.getValue() );
			URI uri( path );
			UISceneNode* scene = getUISceneNode();
			// The data of an embedded image isn't a location, and it can be large.
			if ( uri.getScheme() != "data" ) {
				URI resolved = resolveURI( uri );
				// What doesn't change is kept as it was written.
				if ( !resolved.getScheme().empty() && resolved != uri ) {
					uri = std::move( resolved );
					path = uri.toString();
				}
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
			} else if ( DrawablePtr drawable = StyleSheetSpecification::instance()
												   ->getDrawableImageParser()
												   .createDrawable( path, mSize, this ) ) {
				setDrawable( std::move( drawable ) );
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
		case PropertyId::ScaleType: {
			const auto& value = property.getValue();
			if ( String::iequals( value, "expand" ) )
				setScaleType( UIScaleType::Expand );
			else if ( String::iequals( value, "fit-inside" ) ||
					  String::iequals( value, "fit_inside" ) ||
					  String::iequals( value, "fitinside" ) )
				setScaleType( UIScaleType::FitInside );
			else if ( String::iequals( value, "none" ) )
				setScaleType( UIScaleType::None );
			break;
		}
		case PropertyId::Tint:
			setColor( property.asColor() );
			break;
		case PropertyId::Defer:
			mDeferLoad = property.getValue().empty() || property.asBool();
			break;
		default: {
			if ( isInAttributesTransaction() ) {
				switch ( propertyId ) {
					case PropertyId::Width:
					case PropertyId::Height:
					case PropertyId::MinWidth:
					case PropertyId::MinHeight:
					case PropertyId::MaxWidth:
					case PropertyId::MaxHeight:
					case PropertyId::PaddingLeft:
					case PropertyId::PaddingRight:
					case PropertyId::PaddingTop:
					case PropertyId::PaddingBottom:
					case PropertyId::BorderLeftWidth:
					case PropertyId::BorderRightWidth:
					case PropertyId::BorderTopWidth:
					case PropertyId::BorderBottomWidth:
					case PropertyId::BoxSizing:
						mNeedsStyleSizeReconciliation = true;
						break;
					default:
						break;
				}
			}
			return UIHTMLWidget::applyProperty( property );
		}
	}
	return true;
}

Float UIHTMLImage::getMinIntrinsicWidth() const {
	if ( mWidthPolicy == SizePolicy::Fixed )
		return getPropertyWidth();
	const Rectf edges = getPixelsContentOffset();
	Float width = 0.f;
	if ( getDrawable() && getDrawable()->isVectorRaster() ) {
		width = layoutDrawableSize().x;
	} else if ( getDrawable() ) {
		width = getDrawable()->getMinIntrinsicWidth() * PixelDensity::getPixelDensity() /
				getDrawable()->getRasterScale();
	} else {
		width = altTextWidth( true );
	}
	return width + edges.Left + edges.Right;
}

Float UIHTMLImage::getMaxIntrinsicWidth() const {
	if ( mWidthPolicy == SizePolicy::Fixed )
		return getPropertyWidth();
	const Rectf edges = getPixelsContentOffset();
	Float width = 0.f;
	if ( getDrawable() && getDrawable()->isVectorRaster() ) {
		width = layoutDrawableSize().x;
	} else if ( getDrawable() ) {
		width = getDrawable()->getMaxIntrinsicWidth() * PixelDensity::getPixelDensity() /
				getDrawable()->getRasterScale();
	} else {
		width = altTextWidth( false );
	}
	return width + edges.Left + edges.Right;
}

std::string UIHTMLImage::getPropertyString( const PropertyDefinition* property,
											const Uint32& index ) const {
	if ( !property )
		return "";
	if ( property->getPropertyId() == PropertyId::ScaleType )
		return getScaleType() == UIScaleType::FitInside
				   ? "fit-inside"
				   : ( getScaleType() == UIScaleType::Expand ? "expand" : "none" );
	if ( property->getPropertyId() == PropertyId::Tint )
		return getColor().toHexString();
	return UIHTMLWidget::getPropertyString( property, index );
}

void UIHTMLImage::scheduledUpdate( const Time& time ) {
	if ( mDrawable && mDrawable->getDrawableType() == Drawable::SPRITE )
		static_cast<Sprite*>( mDrawable.get() )->update( time );
}

void UIHTMLImage::updateLayout() {
	reconcileStyleSize();
	autoSizeImage();
	UIHTMLWidget::updateLayout();
}

std::vector<PropertyId> UIHTMLImage::getPropertiesImplemented() const {
	auto properties = UIHTMLWidget::getPropertiesImplemented();
	properties.insert( properties.end(), { PropertyId::ScaleType, PropertyId::Tint } );
	return properties;
}

const UIScaleType& UIHTMLImage::getScaleType() const {
	return mScaleType;
}

UIHTMLImage* UIHTMLImage::setScaleType( const UIScaleType& type ) {
	if ( mScaleType != type ) {
		mScaleType = type;
		calcDestSize();
		invalidateDraw();
	}
	return this;
}

Sizef UIHTMLImage::layoutDrawableSize() const {
	if ( !mDrawable )
		return Sizef::Zero;
	// An SVG raster made for the drawn size reports its SVG's natural size, so rerasterizing
	// doesn't change layout.
	if ( mDrawable->isVectorRaster() )
		return mDrawable->getNaturalPixelsSize();
	return mDrawable->getPixelsSize() *
		   ( PixelDensity::getPixelDensity() / mDrawable->getRasterScale() );
}

UINode* UIHTMLImage::setPixelsSize( const Sizef& size ) {
	// A width given in code, not by a layout pass, is no longer the one max-width limited it to.
	if ( ( mSizedAxes & PhysicalWidth ) &&
		 ( nullptr == getUISceneNode() || !getUISceneNode()->isUpdatingLayouts() ) )
		mMaxWidthLimited = -1.f;
	return UIHTMLWidget::setPixelsSize( size );
}

Node* UIHTMLImage::setSize( const Sizef& size ) {
	if ( ( mSizedAxes & PhysicalWidth ) &&
		 ( nullptr == getUISceneNode() || !getUISceneNode()->isUpdatingLayouts() ) )
		mMaxWidthLimited = -1.f;
	return UIHTMLWidget::setSize( size );
}

bool UIHTMLImage::updateAltText() {
	if ( mDrawable || mAlt.empty() || nullptr == getUISceneNode() ) {
		mAltText.reset();
		return false;
	}
	FontStyleConfig style;
	Node* parent = mParentNode;
	while ( parent && !parent->isType( UI_TYPE_RICHTEXT ) )
		parent = parent->getParent();
	if ( parent )
		style = parent->asType<UIRichText>()->getRichText().getFontStyleConfig();
	if ( nullptr == style.Font ) {
		auto* theme = getUISceneNode()->getUIThemeManager();
		style.Font = theme->getDefaultFont();
		style.CharacterSize = theme->getDefaultFontSize();
	}
	if ( nullptr == style.Font ) {
		mAltText.reset();
		return false;
	}
	if ( !mAltText ) {
		mAltText = std::make_unique<Text>();
		mAltText->setLineWrapMode( LineWrapMode::Word );
	}
	mAltText->setTextHints( getDefaultTextHints() );
	mAltText->setStyleConfig( style );
	mAltText->setString( String::fromUtf8( mAlt ) );
	return true;
}

Float UIHTMLImage::altTextWidth( bool longestWord ) const {
	if ( !mAltText )
		return 0.f;
	const String& string = mAltText->getString();
	const auto& style = mAltText->getFontStyleConfig();
	const Uint32 hints = mAltText->getTextHints();
	if ( !longestWord )
		return std::ceil( Text::getTextWidth( string, style, 4, hints ) );
	Float width = 0.f;
	for ( const auto& word : string.split( ' ' ) )
		width = eemax( width, Text::getTextWidth( word, style, 4, hints ) );
	return std::ceil( width );
}

void UIHTMLImage::autoSizeAltText() {
	const bool hadText = mAltText != nullptr;
	const bool hasText = updateAltText();
	if ( mDrawable || ( !hadText && !hasText ) )
		return;
	const Rectf edges = getPixelsContentOffset();
	const bool wrapsWidth = mWidthPolicy == SizePolicy::WrapContent &&
							!FlexLayouter::assignsSize( this, UILayouter::AxisWidth );
	const bool wrapsHeight = mHeightPolicy == SizePolicy::WrapContent &&
							 !FlexLayouter::assignsSize( this, UILayouter::AxisHeight );
	Sizef content;
	if ( hasText ) {
		// Without a known width available the text takes one line.
		Float available = 0.f;
		if ( wrapsWidth ) {
			available = getContainingBlockContentWidth();
			if ( !sizeLimits().maxWidthEq.empty() ) {
				Float maxWidth = lengthFromValue(
					sizeLimits().maxWidthEq, CSS::PropertyRelativeTarget::ContainingBlockWidth );
				if ( maxWidth > 0.f ) {
					maxWidth += getMinMaxSizeExtraPx().getWidth();
					available = available > 0.f ? eemin( available, maxWidth ) : maxWidth;
				}
			}
		} else {
			available = mSize.x;
		}
		mAltText->setMaxWrapWidth( eemax( 0.f, available - edges.Left - edges.Right ) );
		content = { std::ceil( mAltText->getTextWidth() ), std::ceil( mAltText->getTextHeight() ) };
	}
	const Sizef target( wrapsWidth ? content.x + edges.Left + edges.Right : mSize.x,
						wrapsHeight ? content.y + edges.Top + edges.Bottom : mSize.y );
	if ( mSize != target )
		setInternalPixelsSize( target, ( wrapsWidth ? PhysicalWidth : 0 ) |
										   ( wrapsHeight ? PhysicalHeight : 0 ) );
}

void UIHTMLImage::autoSizeImage() {
	if ( !mDrawable ) {
		autoSizeAltText();
		return;
	}
	mAltText.reset();
	Sizef drawableSize = layoutDrawableSize();
	if ( drawableSize.x <= 0.f || drawableSize.y <= 0.f )
		return;
	Sizef size = getPixelsSize();
	const Rectf edges = getPixelsContentOffset();
	const Sizef limitsEdges = getMinMaxSizeExtraPx();
	// A flex container sets the axes it assigned.
	const bool wrapsWidth = mWidthPolicy == SizePolicy::WrapContent &&
							!FlexLayouter::assignsSize( this, UILayouter::AxisWidth );
	const bool wrapsHeight = mHeightPolicy == SizePolicy::WrapContent &&
							 !FlexLayouter::assignsSize( this, UILayouter::AxisHeight );
	if ( wrapsWidth && wrapsHeight ) {
		size = { drawableSize.x + edges.Left + edges.Right,
				 drawableSize.y + edges.Top + edges.Bottom };
		if ( !sizeLimits().maxWidthEq.empty() ) {
			Float maxWidth = lengthFromValue( sizeLimits().maxWidthEq,
											  CSS::PropertyRelativeTarget::ContainingBlockWidth );
			if ( maxWidth > 0.f && size.x > ( maxWidth += limitsEdges.getWidth() ) ) {
				Float scale = ( maxWidth - edges.Left - edges.Right ) / drawableSize.x;
				size = { maxWidth, drawableSize.y * scale + edges.Top + edges.Bottom };
			}
		}
		if ( !sizeLimits().maxHeightEq.empty() ) {
			Float maxHeight = lengthFromValue( sizeLimits().maxHeightEq,
											   CSS::PropertyRelativeTarget::ContainingBlockHeight );
			if ( maxHeight > 0.f && size.y > ( maxHeight += limitsEdges.getHeight() ) ) {
				Float scale = ( maxHeight - edges.Top - edges.Bottom ) / drawableSize.y;
				size = { drawableSize.x * scale + edges.Left + edges.Right, maxHeight };
			}
		}
	} else if ( wrapsWidth ) {
		Float contentHeight = eemax( 0.f, size.y - edges.Top - edges.Bottom );
		size.x = contentHeight * drawableSize.x / drawableSize.y + edges.Left + edges.Right;
		if ( !sizeLimits().maxWidthEq.empty() ) {
			Float maxWidth = lengthFromValue( sizeLimits().maxWidthEq,
											  CSS::PropertyRelativeTarget::ContainingBlockWidth );
			if ( maxWidth > 0.f )
				size.x = eemin( size.x, maxWidth + limitsEdges.getWidth() );
		}
	} else if ( wrapsHeight ) {
		// max-width limits the width the image was given, not the one it last limited it to.
		if ( mMaxWidthLimited >= 0.f && size.x == mMaxWidthLimited )
			size.x = mWidthBeforeMaxWidth;
		mMaxWidthLimited = -1.f;
		const Float givenWidth = size.x;
		Float contentWidth = eemax( 0.f, size.x - edges.Left - edges.Right );
		if ( !sizeLimits().maxWidthEq.empty() &&
			 !FlexLayouter::assignsSize( this, UILayouter::AxisWidth ) ) {
			Float maxWidth = lengthFromValue( sizeLimits().maxWidthEq,
											  CSS::PropertyRelativeTarget::ContainingBlockWidth );
			if ( maxWidth > 0.f )
				maxWidth += limitsEdges.getWidth();
			Float maxContent = eemax( 0.f, maxWidth - edges.Left - edges.Right );
			if ( maxWidth > 0.f && contentWidth > maxContent ) {
				contentWidth = maxContent;
				size.x = maxWidth;
				mWidthBeforeMaxWidth = givenWidth;
				mMaxWidthLimited = eefloor( maxWidth );
			}
		}
		size.y = contentWidth * drawableSize.y / drawableSize.x + edges.Top + edges.Bottom;
		if ( !sizeLimits().maxHeightEq.empty() ) {
			Float maxHeight = lengthFromValue( sizeLimits().maxHeightEq,
											   CSS::PropertyRelativeTarget::ContainingBlockHeight );
			if ( maxHeight > 0.f )
				size.y = eemin( size.y, maxHeight + limitsEdges.getHeight() );
		}
	}
	// The wrap-content axes it sizes are in pixels from then on. Another axis keeps its unit,
	// also when a limit as max-width changes it, and its size when nothing does.
	const Sizef target( wrapsWidth || size.x != mSize.x ? eefloor( size.x ) : mSize.x,
						wrapsHeight || size.y != mSize.y ? eefloor( size.y ) : mSize.y );
	if ( mSize != target )
		setInternalPixelsSize( target, ( wrapsWidth ? PhysicalWidth : 0 ) |
										   ( wrapsHeight ? PhysicalHeight : 0 ) );
}

bool UIHTMLImage::hasUnresolvedPercentageSize() const {
	const auto* style = getUIStyle();
	const auto* width = style ? style->getProperty( PropertyId::Width ) : nullptr;
	const auto* height = style ? style->getProperty( PropertyId::Height ) : nullptr;
	const bool needsContainingWidth =
		( width && StyleSheetLength::isPercentage( width->value() ) ) ||
		StyleSheetLength::isPercentage( sizeLimits().minWidthEq ) ||
		StyleSheetLength::isPercentage( sizeLimits().maxWidthEq );
	const bool needsContainingHeight =
		( height && StyleSheetLength::isPercentage( height->value() ) ) ||
		StyleSheetLength::isPercentage( sizeLimits().minHeightEq ) ||
		StyleSheetLength::isPercentage( sizeLimits().maxHeightEq );
	return ( needsContainingWidth && getContainingBlockContentWidth() <= 0.f ) ||
		   ( needsContainingHeight && getContainingBlockContentHeight() <= 0.f );
}

void UIHTMLImage::reconcileStyleSize() {
	if ( !mNeedsStyleSizeReconciliation || hasUnresolvedPercentageSize() )
		return;
	mNeedsStyleSizeReconciliation = false;
	updateCSSContentBoxFixedSize();
	autoSizeImage();
}

void UIHTMLImage::onSizeChange() {
	autoSizeImage();
	calcDestSize();
	UIHTMLWidget::onSizeChange();
}

void UIHTMLImage::onSizePolicyChange() {
	autoSizeImage();
	UIHTMLWidget::onSizePolicyChange();
}

void UIHTMLImage::onAlignChange() {
	UIHTMLWidget::onAlignChange();
	calcDestSize();
}

void UIHTMLImage::onParentSizeChange( const Vector2f& change ) {
	UIHTMLWidget::onParentSizeChange( change );
	reconcileStyleSize();
	autoSizeImage();
}

void UIHTMLImage::onDisplayChange() {
	UIHTMLWidget::onDisplayChange();
	// CSS 2.2 §10.3.4: a block-level replaced element with width:auto uses its intrinsic width;
	// unlike an ordinary block box, it does not fill the containing block. max-width is applied
	// after decoding by autoSizeImage().
	const auto* width = getUIStyle() ? getUIStyle()->getProperty( PropertyId::Width ) : nullptr;
	if ( getLayoutWidthPolicy() == SizePolicy::MatchParent &&
		 ( width == nullptr || width->value() == "auto" ) )
		setLayoutWidthPolicy( SizePolicy::WrapContent );
}

void UIHTMLImage::onAttributesTransactionEnd() {
	UIHTMLWidget::onAttributesTransactionEnd();
	// Replaced sizing depends on the final width/height policies, min/max
	// constraints and intrinsic ratio, so reconcile it after the complete style
	// transaction instead of depending on property traversal order.
	reconcileStyleSize();
}

void UIHTMLImage::calcDestSize() {
	const Rectf edges = getPixelsContentOffset();
	if ( mScaleType == UIScaleType::Expand ) {
		mDestSize = { mSize.x - edges.Left - edges.Right, mSize.y - edges.Top - edges.Bottom };
	} else if ( mScaleType == UIScaleType::FitInside && mDrawable ) {
		Sizef pixels( mDrawable->getNaturalPixelsSize() );
		mDestSize = pixels;
		if ( pixels.x > 0 && pixels.y > 0 ) {
			Float scale = eemin( ( mSize.x - edges.Left - edges.Right ) / pixels.x,
								 ( mSize.y - edges.Top - edges.Bottom ) / pixels.y );
			if ( scale < 1.f )
				mDestSize *= scale;
		}
	} else if ( mDrawable ) {
		mDestSize = mDrawable->getNaturalPixelsSize();
	}
	mDestSize = mDestSize.floor();
	mAlignOffset = { edges.Left, edges.Top };

	if ( mVectorRaster )
		mVectorRaster->update( mDestSize );
}

void UIHTMLImage::clearDrawable() {
	if ( mDrawable && mDrawable->getDrawableType() == Drawable::SPRITE ) {
		static_cast<Sprite*>( mDrawable.get() )->popEventsCallback( mSpriteChangeCb );
		mSpriteChangeCb = 0;
	}
	mResourceChangeConnection.disconnect();
	mDrawable.reset();
}

void UIHTMLImage::onDrawableResourceChange() {
	runOnMainThread( [this] {
		// A deferred load that failed leaves an empty texture: drop it to show the alt text, as a
		// failed synchronous load does.
		if ( mDrawable && mDrawable->getDrawableType() == Drawable::TEXTUREDRAWABLE &&
			 !static_cast<TextureDrawable*>( mDrawable.get() )->getTexture() ) {
			setDrawable( DrawablePtr{} );
			return;
		}
		Sizef oldSize( mSize );
		autoSizeImage();
		calcDestSize();
		if ( mSize != oldSize )
			notifyLayoutAttrChangeParent( LayoutInvalidation::ParentReplacedFormatting );
		invalidateIntrinsicSize();
		invalidateDraw();
	} );
}

void UIHTMLImage::loadRemoteDrawable( const Network::URI& uri ) {
	UISceneNode* scene = getUISceneNode();
	if ( !scene )
		return;
	// A request that is replaced by another source no longer matters.
	mRemoteFailed.reset();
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
	auto failed = mRemoteFailed = std::make_shared<bool>( false );
	std::weak_ptr<bool> pending = mRemoteFailed;
	TexturePtr texture = scene->requestWebTexture(
		std::move( request ),
		[this, pending, url = std::move( url )]( const WebResourceResult& result ) {
			if ( result.success )
				return;
			Log::debug( "UIHTMLImage: could not download image: %s. Error: %d\n%s", url,
						result.status, result.error );
			// The texture stays as an empty placeholder: drop it to show the alt text. The image
			// can have been deleted, or have another source, by now.
			if ( auto state = pending.lock() ) {
				*state = true;
				setDrawable( DrawablePtr{} );
			}
		} );
	// It can fail before returning.
	if ( *failed )
		return;
	if ( texture ) {
		TextureDrawable* current =
			mDrawable && mDrawable->getDrawableType() == Drawable::TEXTUREDRAWABLE
				? static_cast<TextureDrawable*>( mDrawable.get() )
				: nullptr;
		if ( !current || current->getTexture() != texture )
			setDrawable( std::move( texture ) );
	}
	// Setting the placeholder forgot the request, which is still pending.
	mRemoteFailed = std::move( failed );
}

const std::string& UIHTMLImage::getAlt() const {
	return mAlt;
}

UIHTMLImage* UIHTMLImage::setAlt( const std::string& alt ) {
	if ( mAlt != alt ) {
		const auto previousRole =
			Accessibility::isActive() ? getAccessibilityRole() : AccessibilityRole::None;
		mAlt = alt;
		if ( Accessibility::isActive() )
			AccessibilityWidgetResolver::onHTMLTextChanged( this, previousRole );
		if ( !mDrawable ) {
			const Sizef oldSize( mSize );
			autoSizeImage();
			if ( mSize != oldSize )
				notifyLayoutAttrChangeParent( LayoutInvalidation::ParentReplacedFormatting );
			invalidateIntrinsicSize();
		}
		invalidateDraw();
	}
	return this;
}

bool UIHTMLImage::isInline() const {
	return getDisplay() == CSSDisplay::Inline && getCSSFloat() == CSSFloat::None && !isOutOfFlow();
}

}} // namespace EE::UI
