#ifndef EE_UI_UINODEDRAWABLE_HPP
#define EE_UI_UINODEDRAWABLE_HPP

#include <atomic>
#include <eepp/graphics/drawable.hpp>
#include <eepp/graphics/texture.hpp>
#include <eepp/math/ease.hpp>
#include <eepp/scene/action.hpp>
#include <eepp/ui/uibackgrounddrawable.hpp>
#include <map>
#include <memory>

using namespace EE::Graphics;
using namespace EE::Scene;

namespace EE { namespace UI {

namespace CSS {
class PropertyDefinition;
}

class UINode;
class VectorRaster;

enum class BackgroundMode { Native, Html };

class EE_API UINodeDrawable : public Drawable {
  public:
	enum class RepeatX { NoRepeat, Repeat, Space, Round };
	enum class RepeatY { NoRepeat, Repeat, Space, Round };

	static void repeatFromText( const std::string& text, RepeatX& repeatX, RepeatY& repeatY );

	class EE_API LayerDrawable : public Drawable {
	  public:
		enum class Origin { PaddingBox, BorderBox, ContentBox };
		enum class Clip { BorderBox, PaddingBox, ContentBox };
		enum class Attachment { Scroll, Fixed, Local };

		static Origin originFromText( const std::string& text );
		static Clip clipFromText( const std::string& text );
		static Attachment attachmentFromText( const std::string& text );

		static LayerDrawable* New( UINodeDrawable* container );

		LayerDrawable( UINodeDrawable* container );
		LayerDrawable( const LayerDrawable& ) = delete;
		LayerDrawable& operator=( const LayerDrawable& ) = delete;

		virtual ~LayerDrawable();

		bool isStateful() { return false; }

		virtual void draw();

		virtual void draw( const Vector2f& position );

		virtual void draw( const Vector2f& position, const Sizef& size );

		virtual Sizef getSize();

		virtual Sizef getPixelsSize();

		virtual void setSize( const Sizef& size );

		const DrawablePtr& getDrawable() const;

		const std::string& getDrawableRef() const;

		void setDrawable( DrawablePtr drawable );

		void setDrawable( TexturePtr texture );

		void setDrawable( const std::string& drawableRef );

		void setOffset( const Vector2f& offset );

		const Vector2f& getOffset() const;

		std::string getOffsetEq();

		void setPositionEq( const std::string& offset );

		/** @return True if the value changed. */
		bool setSizeEq( const std::string& size );

		const std::string& getSizeEq() const;

		RepeatX getRepeatX() const;

		RepeatY getRepeatY() const;

		/** @return True if the value changed. */
		bool setRepeatX( RepeatX repeatX );

		/** @return True if the value changed. */
		bool setRepeatY( RepeatY repeatY );

		void invalidate();

		const Sizef& getDrawableSize() const;

		void setDrawableSize( const Sizef& drawableSize );

		Sizef calcDrawableSize( const std::string& drawableSizeEq );

		Vector2f calcPosition( const std::string& positionXEq, const std::string& positionYEq );

		const std::string& getPositionX() const;

		/** @return True if the value changed. */
		bool setPositionX( const std::string& positionX );

		const std::string& getPositionY() const;

		/** @return True if the value changed. */
		bool setPositionY( const std::string& positionY );

		/** @return True if the value changed. */
		bool setOrigin( const std::string& origin );

		/** @return True if the value changed. */
		bool setClip( const std::string& clip );

		/** @return True if the value changed. */
		bool setAttachment( const std::string& attachment );

		Origin getOrigin() const;

		Clip getClip() const;

		Attachment getAttachment() const;

		const std::string& getOriginEq() const;

		const std::string& getClipEq() const;

		const std::string& getAttachmentEq() const;

	  protected:
		friend class UINodeDrawable;

		UINodeDrawable* mContainer;
		Sizef mSize;
		Sizef mDrawableSize;
		Vector2f mOffset;
		std::string mPositionX;
		std::string mPositionY;
		std::string mSizeEq;
		bool mNeedsUpdate{ false };
		bool mColorWasSet{ false };
		// The drawable reference names no SVG source to rasterize again.
		bool mVectorRasterUnavailable{ false };
		// The density a remote image or a gradient was made for, 0 for any other drawable.
		Float mDrawableDensity{ 0.f };
		DrawablePtr mDrawable;
		std::string mDrawableRef;
		Sizef mDrawableRefSize;
		DrawableResourceConnection mResourceChangeConnection;
		// Created only for layers that draw an SVG raster.
		std::unique_ptr<VectorRaster> mVectorRaster;
		RepeatX mRepeatX{ RepeatX::NoRepeat };
		RepeatY mRepeatY{ RepeatY::NoRepeat };
		std::string mOriginEq{ "padding-box" };
		std::string mClipEq{ "border-box" };
		std::string mAttachmentEq{ "scroll" };
		Origin mOrigin{ Origin::PaddingBox };
		Clip mClip{ Clip::BorderBox };
		Attachment mAttachment{ Attachment::Scroll };
		virtual void onPositionChange();

		virtual void onColorFilterChange();

		void update();

		void updateVectorRaster();

		bool needsDensityRefresh() const;

		DrawablePtr createDrawable( const std::string& value, const Sizef& size );

		bool loadRemoteDrawable( const std::string& value );
	};

	static UINodeDrawable* New( UINode* owner );

	UINodeDrawable( UINode* owner );
	UINodeDrawable( const UINodeDrawable& ) = delete;
	UINodeDrawable& operator=( const UINodeDrawable& ) = delete;

	virtual ~UINodeDrawable();

	virtual Sizef getSize();

	virtual Sizef getPixelsSize();

	virtual void setSize( const Sizef& size );

	virtual void draw();

	virtual void draw( const Vector2f& position );

	virtual void draw( const Vector2f& position, const Sizef& size );

	void draw( const Vector2f& position, const Sizef& size, const Uint32& alpha );

	virtual bool isStateful() { return false; }

	void clearDrawables();

	void setBorderRadius( const Uint32& radius );

	Uint32 getBorderRadius() const;

	bool layerExists( int index );

	/** Removes the layers at index and above. Returns true if any layer was removed. */
	bool removeLayersFrom( int index );

	LayerDrawable* getLayer( int index );

	void setDrawable( int index, DrawablePtr drawable );

	void setDrawable( int index, const std::string& drawable );

	void setDrawablePositionX( int index, const std::string& positionX );

	void setDrawablePositionY( int index, const std::string& positionY );

	void setDrawableRepeat( int index, const std::string& repeatRule );

	void setDrawableSize( int index, const std::string& sizeEq );

	void setDrawableOrigin( int index, const std::string& origin );

	void setDrawableClip( int index, const std::string& clip );

	void setDrawableAttachment( int index, const std::string& attachment );

	void setDrawableColor( int index, const Color& color );

	void setBackgroundColor( const Color& color );

	Color getBackgroundColor() const;

	bool getClipEnabled() const;

	void setClipEnabled( bool clipEnabled );

	void invalidate();

	UINode* getOwner() const;

	UIBackgroundDrawable& getBackgroundDrawable();

	bool hasDrawableLayers() const;

	bool isSmooth() const;

	void setSmooth( bool smooth );

	void setBackgroundMode( BackgroundMode mode );

	BackgroundMode getBackgroundMode() const;

  protected:
	friend class UIStyle;
	friend class UIWidget;

	/** The value a layer property has on a layer nothing declares it for: an untinted layer draws
	 * in white, and an HTML element's image repeats. */
	std::string getLayerInitialValue( const CSS::PropertyDefinition* definition ) const;

	/** Redraws the owner. Only for style changes: drawing also updates this drawable. */
	void invalidateOwner();

	UINode* mOwner;
	UIBackgroundDrawable mBackgroundColor;
	//! Rounded shape the clipped layers are composited through, created on first use.
	std::unique_ptr<Drawable> mClipShape;
	//! Top-left of the scene's layer buffer in this node's coordinates, while drawing into it.
	Vector2f mLayerOrigin;
	//! Clip planes suspended while drawing into the layer buffer; kept to reuse its capacity.
	std::vector<Rectf> mLayerClipPlanes;
	using LayerDrawablePtr = std::unique_ptr<LayerDrawable, ResourceDeleter<LayerDrawable>>;
	std::map<int, LayerDrawablePtr> mGroup;
	Sizef mSize;
	bool mLayerScissorsClipped : 1 { false };
	bool mNeedsUpdate : 1 { true };
	bool mClipEnabled : 1 { false };
	bool mSmooth : 1 { false };
	BackgroundMode mBackgroundMode{ BackgroundMode::Native };

	virtual void onPositionChange();

	virtual void onSizeChange();

	void update();

	/** @return True when every background layer provably draws inside the rounded background
	 * shape, so clipping it to the shape would change nothing. Conservative: repeated or fixed
	 * layers return false. */
	bool layersInsideBackgroundShape( const Vector2f& position, const Sizef& size );

	/** Redirects drawing into the scene's layer buffer, so the layers can be composited through
	 * the rounded background shape by endLayerBuffer(). @return False when the buffer is
	 * unavailable: the layers then draw unclipped. */
	bool beginLayerBuffer( const Vector2f& position, const Sizef& size );

	/** Restores drawing to the previous target and composites the layers drawn since
	 * beginLayerBuffer() through the rounded background shape. */
	void endLayerBuffer( const Vector2f& position, const Sizef& size );
};

}} // namespace EE::UI

#endif
