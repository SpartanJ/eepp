#ifndef EE_UICUIPOPUPMENU
#define EE_UICUIPOPUPMENU

#include <eepp/ui/uimenu.hpp>

namespace EE { namespace UI {

class EE_API UIPopUpMenu : public UIMenu {
  public:
	static UIPopUpMenu* New();

	virtual ~UIPopUpMenu();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	virtual void setTheme( UITheme* Theme );

	virtual bool show();

	virtual bool hide();

	virtual void close();

	bool isHiding() const;

	/** Hides and closes the menu without waiting for the hide animation, because another context
	 * menu is going to replace it. */
	void dismiss();

	bool closeOnHide() const;

	void setCloseOnHide( bool closeOnHide );

	bool closeSubMenusOnClose() const;

	void setCloseSubMenusOnClose( bool closeSubMenusOnClose );

	/** Shows the menu at a world-pixel position, fitting it within the visible scene. */
	void showAtScreenPosition( Vector2f pos );

	void showOverMouseCursor();

  protected:
	Action* mHidingAction{ nullptr };
	bool mCloseOnHide{ false };
	bool mCloseSubMenusOnClose{ false };

	UIPopUpMenu();
};

class EE_API ContextMenuEvent : public MouseEvent {
  public:
	ContextMenuEvent( Node* node, UIPopUpMenu* menu, const Uint32& eventType, const Vector2i& pos,
					  const Uint32& flags, const Node* target = nullptr ) :
		MouseEvent( node, eventType, pos, flags ), menu( menu ), target( target ) {}

	UIPopUpMenu* getMenu() const { return menu; }

	/** The widget under the pointer, when the menu creator provides one. */
	const Node* getTarget() const { return target; }

  protected:
	UIPopUpMenu* menu;
	const Node* target;
};

}} // namespace EE::UI

#endif
