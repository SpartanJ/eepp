#ifndef EE_UI_UIIMAGE_HPP
#define EE_UI_UIIMAGE_HPP

#include <eepp/network/uri.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <memory>

namespace EE { namespace UI {

class VectorRaster;

class EE_API UIImage : public UIWidget {
  public:
	static UIImage* New();

	static UIImage* NewWithTag( const std::string& tag );

	virtual ~UIImage();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual const std::type_info& getPropertyValueClass() const { return typeid( UIImage ); }

	virtual void draw();

	const DrawablePtr& getDrawable() const;

	UIImage* setDrawable( DrawablePtr drawable );

	UIImage* setDrawable( TexturePtr texture );

	const Color& getColor() const;

	UIImage* setColor( const Color& col );

	const Vector2f& getAlignOffset() const;

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual Float getMinIntrinsicWidth() const;

	virtual Float getMaxIntrinsicWidth() const;

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual void scheduledUpdate( const Time& time );

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	const UIScaleType& getScaleType() const;

	UIImage* setScaleType( const UIScaleType& scaleType );

	/** Shows the named icon, rasterized at the content height and recreated when it changes.
	 *  @return false if no icon has that name; the image is left unchanged. */
	bool setIcon( const std::string& iconName );

	/** Records that the drawable was set by the image's owner from the named icon at sizeDp.
	 *  The image keeps that size; the owner recreates the drawable when the size or the pixel
	 *  density changes. A sizeDp of 0 means the owner has not rasterized it yet. */
	void setIconSource( const std::string& iconName, Float sizeDp );

	/** @return The name of the icon shown, or an empty string if the drawable is not a named
	 *  icon. */
	const std::string& getIconName() const;

	/** @return The size, in dp, the named icon was rasterized at; 0 if none. */
	Float getIconSizeDp() const;

  protected:
	virtual void onPixelDensityChange( Float oldDensity, Float newDensity );

	virtual void onAfterPixelDensityLayout();

	DrawablePtr mDrawable;
	UIScaleType mScaleType;
	Color mColor;
	Vector2f mAlignOffset;
	Vector2f mDestSize;
	DrawableResourceConnection mResourceChangeConnection;
	// Created only for images whose source can be an SVG.
	std::unique_ptr<VectorRaster> mVectorRaster;
	Uint32 mSpriteChangeCb{ 0 };
	bool mDeferLoad{ false };
	bool mSizeFromDrawable{ false };
	bool mUpdatingIcon{ false };
	bool mPendingDensityAutoSize{ false };
	struct NamedIcon {
		std::string name;
		// Size the current drawable was rasterized at; 0 before the first rasterization.
		Float sizeDp{ 0 };
		// Sized by the image's owner (see setIconSource()) instead of the content height.
		bool sizedByOwner{ false };
	};
	// Set only while the drawable is a named icon, which is recreated whenever its size or the
	// pixel density changes. Allocated on demand to keep plain images small.
	std::unique_ptr<NamedIcon> mNamedIcon;

	UIImage();

	explicit UIImage( const std::string& tag );

	virtual void onSizeChange();

	virtual void onPaddingChange();

	virtual void onSizePolicyChange();

	virtual void onAlignChange();

	void onAutoSize();

	/** @return The size of the content, in pixels, that the automatic sizes come from. It must not
	 * depend on a raster made for the size of the widget: each one would resize it again. */
	virtual Sizef getContentNaturalPixelsSize() const;

	void resizeToDrawable( Drawable& drawable );

	void calcDestSize();

	void autoAlign();

	void clearDrawable();

	void onDrawableResourceChange();

	void loadRemoteDrawable( const Network::URI& uri );

	void updateIconDrawable();
};

}} // namespace EE::UI

#endif
