#ifndef EE_UI_UISCROLLABLEWIDGET_HPP
#define EE_UI_UISCROLLABLEWIDGET_HPP

#include <eepp/ui/uitouchdraggablewidget.hpp>

namespace EE { namespace UI {

class UIScrollBar;

class EE_API UIScrollableWidget : public UITouchDraggableWidget {
  public:
	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	void setScrollMode( const ScrollBarMode& verticalMode, const ScrollBarMode& horizontalMode );

	void setVerticalScrollMode( const ScrollBarMode& Mode );

	const ScrollBarMode& getVerticalScrollMode() const;

	void setHorizontalScrollMode( const ScrollBarMode& Mode );

	const ScrollBarMode& getHorizontalScrollMode() const;

	const ScrollViewType& getViewType() const;

	void setScrollViewType( const ScrollViewType& viewType );

	UIScrollBar* getVerticalScrollBar() const;

	UIScrollBar* getHorizontalScrollBar() const;

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	virtual Sizef getContentSize() const = 0;

	void scrollToTop();

	void scrollToBottom();

	void scrollToPosition( const Rectf& pos, const bool& scrollVertically = true,
						   const bool& scrollHorizontally = false );

	Sizef getScrollableArea() const;

	Sizef getVisibleArea() const;

	virtual Rectf getVisibleRect() const;

	bool shouldVerticalScrollBeVisible() const;

	bool isAutoSetClipStep() const;

	void setAutoSetClipStep( bool setClipStep );

	virtual bool isScrollable() const;

  protected:
	virtual void onBeforePixelDensityReflow( UIDensityReflow& reflow );

	ScrollViewType mScrollViewType;
	ScrollBarMode mVScrollMode;
	ScrollBarMode mHScrollMode;
	UIScrollBar* mVScroll;
	UIScrollBar* mHScroll;
	Uint32 mSizeChangeCb;
	Uint32 mPosChangeCb;
	// Double, to place content exactly in views that are millions of pixels tall.
	Vector2d mScrollOffset;
	// The position last set by the scroll controller and the area it was set for. The scroll bars
	// hold it as a 0 to 1 Float, too coarse for a tall view, so it is used while they still match.
	Vector2d mControllerOffset;
	Vector2f mControllerArea;
	bool mAutoSetClipStep{ true };

	UIScrollableWidget( const std::string& tag );

	virtual Uint32 onMessage( const NodeMessage* Msg );

	virtual void onSizeChange();

	virtual void onAlphaChange();

	virtual void onPaddingChange();

	void onValueChangeCb( const Event* Event );

	virtual void onContentSizeChange();

	virtual void updateScroll();

	virtual void onScrollChange();

	virtual Uint32 onMouseWheel( const Vector2f& offset, bool flipped );

	virtual bool supportsScrollController() const;

	virtual Vector2f getScrollControllerPosition() const;

	virtual Vector2f getScrollControllerMaxPosition() const;

	virtual void setScrollControllerPosition( const Vector2f& position );
};

}} // namespace EE::UI

#endif // EE_UI_UISCROLLABLEWIDGET_HPP
