#ifndef EE_UISCROLLVIEW_HPP
#define EE_UISCROLLVIEW_HPP

#include <eepp/ui/uitouchdraggablewidget.hpp>

namespace EE { namespace UI {

class UIScrollBar;

class EE_API UIScrollView : public UITouchDraggableWidget {
  public:
	static UIScrollView* New();

	virtual ~UIScrollView();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	void setVerticalScrollMode( const ScrollBarMode& Mode );

	const ScrollBarMode& getVerticalScrollMode() const;

	void setHorizontalScrollMode( const ScrollBarMode& Mode );

	const ScrollBarMode& getHorizontalScrollMode() const;

	const ScrollViewType& getViewType() const;

	void setViewType( const ScrollViewType& viewType );

	UIScrollBar* getVerticalScrollBar() const;

	UIScrollBar* getHorizontalScrollBar() const;

	UIWidget* getContainer() const;

	Node* getScrollView() const;

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	bool isAutoSetClipStep() const;

	void setAutoSetClipStep( bool setClipStep );

	bool isScrollAnchored() const;

	void setAnchorScroll( bool anchor );

	/** Enable default scrolling shortcuts. Enabled by default. */
	void setEnableDefaultKeybindings( bool enable );

	bool areDefaultKeybindingsEnabled() const { return mDefaultKeybindings; }

	/** Scrolls the least distance that makes a descendant of the content fully visible (or its
	 * top-left corner, when it is larger than the viewport). Returns false when the node is not
	 * part of this view's content. */
	bool scrollIntoView( const Node* node );

  protected:
	virtual void onBeforePixelDensityReflow( UIDensityReflow& reflow );

	virtual void onAfterPixelDensityLayout();

	ScrollViewType mViewType;
	ScrollBarMode mVScrollMode;
	ScrollBarMode mHScrollMode;
	UIScrollBar* mVScroll;
	UIScrollBar* mHScroll;
	UIWidget* mContainer;
	Node* mScrollView;
	Uint32 mSizeChangeCb;
	Uint32 mPosChangeCb;
	bool mAutoSetClipStep{ true };
	bool mAnchorScroll{ false };
	bool mDefaultKeybindings{ true };
	Sizef mLastScrollViewSize;
	Node* mParentRef{ nullptr };
	Uint32 mParentSizeChangeCb{ 0 };
	Uint32 mParentCloseCb{ 0 };

	UIScrollView( const std::string& tag );

	UIScrollView();

	virtual Uint32 onMessage( const NodeMessage* Msg );

	virtual void onSizeChange();

	virtual void onAlphaChange();

	virtual void onChildCountChange( Node* child, const bool& removed );

	virtual void onPaddingChange();

	virtual void onSizePolicyChange();

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual Uint32 onTextInput( const TextInputEvent& event );

	void scrollByViewport( Float direction );

	void onValueChangeCb( const Event* Event );

	virtual void onScrollViewSizeChange( const Event* Event );

	void onScrollViewPositionChange( const Event* Event );

	void containerUpdate();

	Sizef containerSize() const;

	void updateScroll();

	virtual void onTouchDragValueChange( Vector2f diff );

	virtual bool isTouchOverAllowedChildren();

	virtual Uint32 onMouseWheel( const Vector2f& offset, bool flipped );

	virtual bool supportsScrollController() const;

	virtual Vector2f getScrollControllerPosition() const;

	virtual Vector2f getScrollControllerMaxPosition() const;

	virtual void setScrollControllerPosition( const Vector2f& position );

	virtual void onParentChange();

	void listenParent();

	void clearListeners();

	void updateInternalSize();
};

}} // namespace EE::UI

#endif
