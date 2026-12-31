#ifndef EE_UI_UIHTMLIMAGE_HPP
#define EE_UI_UIHTMLIMAGE_HPP

#include <eepp/network/uri.hpp>
#include <eepp/ui/uihtmlwidget.hpp>
#include <memory>

namespace EE { namespace Graphics {
class Text;
}} // namespace EE::Graphics

namespace EE { namespace UI {

class VectorRaster;

/** HTML replaced image element. CSS box/layout behavior comes from UIHTMLWidget. */
class EE_API UIHTMLImage : public UIHTMLWidget {
  public:
	using UINode::setPixelsSize;
	using UINode::setSize;

	/** A size given in code, outside a layout pass, is the image's own, even one equal to what
	 * max-width limited it to. */
	UINode* setPixelsSize( const Sizef& size );

	/** As setPixelsSize, for a size in dp. */
	Node* setSize( const Sizef& size );

	static UIHTMLImage* New();

	virtual ~UIHTMLImage();

	bool isReplacedElement() const { return true; }

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	virtual void draw();

	const DrawablePtr& getDrawable() const;

	UIHTMLImage* setDrawable( DrawablePtr drawable );

	UIHTMLImage* setDrawable( TexturePtr texture );

	const Color& getColor() const;

	UIHTMLImage* setColor( const Color& col );

	const Vector2f& getAlignOffset() const;

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual Float getMinIntrinsicWidth() const;

	virtual Float getMaxIntrinsicWidth() const;

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual void scheduledUpdate( const Time& time );

	virtual void updateLayout();

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	const UIScaleType& getScaleType() const;

	UIHTMLImage* setScaleType( const UIScaleType& scaleType );

	const std::string& getAlt() const;

	UIHTMLImage* setAlt( const std::string& alt );

	virtual bool isInline() const;

  protected:
	UIHTMLImage();

	virtual void onSizeChange();

	virtual void onSizePolicyChange();

	virtual void onAlignChange();

	virtual void onParentSizeChange( const Vector2f& sizeChange );

	virtual void onDisplayChange();

	virtual void onAttributesTransactionEnd();

	void autoSizeImage();

	/** Sizes an image without a drawable as its alternative text, wrapped to the width available,
	 * as browsers do with the images that they can't load. */
	void autoSizeAltText();

	/** Creates or updates the alternative text with the style of the text that contains the image,
	 * and removes it when it isn't shown. @return Whether it's shown. */
	bool updateAltText();

	/** @return The width of the alternative text in one line, or of its longest word. */
	Float altTextWidth( bool longestWord ) const;

	/** The drawable's size in physical pixels for layout. */
	Sizef layoutDrawableSize() const;

	void reconcileStyleSize();

	bool hasUnresolvedPercentageSize() const;

	void calcDestSize();

	void clearDrawable();

	void onDrawableResourceChange();

	void loadRemoteDrawable( const Network::URI& uri );

	DrawablePtr mDrawable;
	UIScaleType mScaleType{ UIScaleType::Expand };
	Color mColor;
	Vector2f mAlignOffset;
	Vector2f mDestSize;
	DrawableResourceConnection mResourceChangeConnection;
	// Created only for images whose source can be an SVG.
	std::unique_ptr<VectorRaster> mVectorRaster;
	Uint32 mSpriteChangeCb{ 0 };
	bool mDeferLoad : 1 { false };
	bool mNeedsStyleSizeReconciliation : 1 { false };
	// The width max-width last limited, and the width it limited it to: an image still that wide
	// starts from the width it had before, to grow back with its containing block.
	Float mWidthBeforeMaxWidth{ -1 };
	Float mMaxWidthLimited{ -1 };
	std::string mAlt;
	// Created only while the image has no drawable to show.
	std::unique_ptr<Graphics::Text> mAltText;
	// Held by the last remote source requested, to know in its callback if it's still wanted.
	std::shared_ptr<bool> mRemoteFailed;
};

}} // namespace EE::UI

#endif
