#ifndef EE_UICUITAB_HPP
#define EE_UICUITAB_HPP

#include <eepp/ui/uiselectbutton.hpp>

namespace EE { namespace UI {

class UITabWidget;

class EE_API UITab : public UISelectButton {
  public:
	static UITab* New();

	Node* getOwnedWidget() const;

	void setOwnedWidget( Node* ownedWidget );

	void setTabSelected();

	virtual ~UITab();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	virtual const String& getText() const;

	virtual UIPushButton* setText( const String& text );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual std::string getPropertyString( const PropertyDefinition* propertyDef,
										   const Uint32& propertyIndex = 0 ) const;

	virtual std::vector<PropertyId> getPropertiesImplemented() const;

	UITabWidget* getTabWidget() const;

	virtual UIWidget* getExtraInnerWidget() const;

	void removeTab( bool destroyOwnedNode = true, bool immediateClose = false );

	UIWidget* getCloseButton() const;

  protected:
	friend class UITabWidget;

	Node* mOwnedWidget{ nullptr };
	String mText;
	std::string mOwnedName;
	mutable UIWidget* mCloseButton{ nullptr };
	Float mDragTotalDiff{ 0.f };
	// The height to restore when the tab stops being a vertical row, which sizes it by tab-height.
	Float mHorizontalHeight{ 0.f };
	UITabWidget* mTabWidget{ nullptr };
	UIWidget* mCurDropWidget{ nullptr };
	bool mWasToolipEnabled{ true };
	bool mVerticalRow{ false };
	// The tab left the tab bar, and can be dropped on a split. It stays set until the next drag
	// starts, because the drop is delivered after onDragStop.
	bool mDragDetached{ false };

	UITab();

	Uint32 onDrag( const Vector2f& position, const Uint32& flags, const Sizef& dragDiff );

	Uint32 onDragStart( const Vector2i& position, const Uint32& flags );

	Uint32 onDragStop( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseUp( const Vector2i& position, const Uint32& flags );

	virtual Uint32 onMouseWheel( const Vector2f& offset, bool flipped );

	virtual Uint32 onMessage( const NodeMessage* message );

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual void onStateChange();

	virtual void onAutoSize();

	/** An expanded tab has its close button at its end, and its text centered in the whole tab. */
	virtual void onLayoutUpdate();

	bool isExpanded() const;

	virtual void onParentChange();

	virtual void onSizeChange();

	virtual bool onCreateContextMenu( const Vector2i& position, const Uint32& flags );

	void setOwnedNode();

	void updateTab();

	void setVerticalRow( bool verticalRow );
};

}} // namespace EE::UI

#endif
