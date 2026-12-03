#ifndef EE_CUIMENUSUBMENU_HPP
#define EE_CUIMENUSUBMENU_HPP

#include <eepp/ui/uimenuitem.hpp>

namespace EE { namespace UI {

class UIMenu;

class EE_API UIMenuSubMenu : public UIMenuItem {
  public:
	static UIMenuSubMenu* New();

	virtual ~UIMenuSubMenu();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	void setSubMenu( UIMenu* subMenu );

	UIMenu* getSubMenu() const;

	UINode* getArrow() const;

	/** Sends Event::OnMenuShow, then shows the submenu next to this item. An item without a
	 * submenu only sends the event, for owners that present the submenu themselves, such as in
	 * a separate window. Hover, click and the arrow key request it the same way. */
	void showSubMenu();

	void notifySubMenuWillShow();

	const Time& getMouseOverTimeShowMenu() const;

	void setMouseOverTimeShowMenu( const Time& maxTime );

	virtual UIWidget* getExtraInnerWidget() const;

  protected:
	UIMenu* mSubMenu{ nullptr };
	UIWidget* mArrow{ nullptr };
	Time mMaxTime;
	Action* mCurWait{ nullptr };
	EventConnection mSubMenuCloseConnection;

	UIMenuSubMenu();

	virtual Uint32 onMouseOver( const Vector2i& pos, const Uint32& flags );

	virtual Uint32 onMouseLeave( const Vector2i& pos, const Uint32& flags );

	virtual Uint32 onMouseClick( const Vector2i& pos, const Uint32& flags );

	virtual void onStateChange();

	virtual void onSizeChange();

	virtual void onLayoutUpdate();

	virtual void onAlphaChange();

	virtual void onClose();

	void onSubMenuFocusLoss( const Event* Event );
};

}} // namespace EE::UI

#endif
