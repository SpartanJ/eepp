#ifndef EE_UI_UIMENUBAR_HPP
#define EE_UI_UIMENUBAR_HPP

#include <eepp/ui/base.hpp>
#include <eepp/ui/uipopupmenu.hpp>
#include <eepp/ui/uiselectbutton.hpp>
#include <eepp/ui/uiwidget.hpp>
#include <memory>

namespace EE { namespace UI {

class PlatformMenuBar;

class EE_API UIMenuBar : public UIWidget {
  public:
	static UIMenuBar* New();

	virtual ~UIMenuBar();

	virtual Uint32 getType() const;

	virtual bool isType( const Uint32& type ) const;

	void addMenuButton( const String& buttonText, UIPopUpMenu* Menu );

	void removeMenuButton( const String& buttonText );

	virtual void setTheme( UITheme* theme );

	UISelectButton* getButton( const String& buttonText ) const;

	/** @return The button at `index`, or nullptr if out of range. */
	UISelectButton* getButton( const Uint32& index ) const;

	UIPopUpMenu* getPopUpMenu( const String& buttonText ) const;

	/** @return The menu of the button at `index`, or nullptr if out of range. */
	UIPopUpMenu* getPopUpMenu( const Uint32& index ) const;

	/** Replaces the menu of the button at `index`. An out of range index is ignored. */
	UIMenuBar* setPopUpMenu( const Uint32& index, UIPopUpMenu* menu );

	size_t getButtonsCount() const;

	/** Set each menu item's shortcut text from `bindings`, for items whose id is a command.
	 * Call after loading or changing keybindings. */
	void updateShortcuts( const KeyBindings& bindings );

	UIPopUpMenu* getMenuFromButton( UISelectButton* Button );

	Uint32 getMenuHeight() const;

	void setMenuHeight( const Uint32& menuHeight );

	virtual bool applyProperty( const StyleSheetProperty& attribute );

	virtual void loadFromXmlNode( const pugi::xml_node& node );

	UIPopUpMenu* getCurrentMenu() const;

	void setCurrentMenu( UIPopUpMenu* currentMenu );

	void showMenu( const Uint32& index );

	void showNextMenu();

	void showPrevMenu();

	bool isGlobalMenuBarSupported() const;

	UIMenuBar* setGlobalMenuBarEnabled( bool enabled );

	bool isGlobalMenuBarEnabled() const;

  protected:
	void positionMenu( UISelectButton* button, UIPopUpMenu* menu );

	UIMenuBar();

	typedef std::vector<std::pair<UISelectButton*, UIPopUpMenu*>> MenuBarList;

	Uint32 mMenuHeight;
	UIPopUpMenu* mCurrentMenu;
	MenuBarList mButtons;
	UIPopUpMenu* mWaitingUp;
	std::unique_ptr<PlatformMenuBar> mPlatformMenuBar;

	Uint32 getMenuIndex( UIPopUpMenu* menu );

	void refreshButtons();

	virtual Uint32 onMessage( const NodeMessage* Msg );

	virtual Uint32 onKeyDown( const KeyEvent& event );

	virtual void onParentChange();

	virtual void onDirectionChanged();

	virtual void onSizeChange();

	virtual void onPaddingChange();

	bool isPopUpMenuChild( Node* node );

	void unselectButtons();

	void destroyMenus();

	void autoHeight();

	void syncGlobalMenuBar();
};

}} // namespace EE::UI

#endif
