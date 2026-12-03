#ifndef EE_SYSTRAY_TRAYMENU_HPP
#define EE_SYSTRAY_TRAYMENU_HPP

#include <eepp/systray/traytypes.hpp>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace EE::System::SystemTray {

class TrayIcon;

namespace Private {

struct MenuSnapshot;

} // namespace Private

enum class TrayMenuItemType : Uint8 { Action, Separator, CheckBox, Radio, SubMenu };

/** A tray menu: a tree of plain UTF-8 actions, separators, check boxes, radio items and
 * submenus, presented natively by each backend.
 *
 * TrayIcon::setMenu() takes ownership of a menu; TrayIcon::getMenu() then returns the live menu,
 * and its changes reach the desktop on the next turn of the icon's executor, coalesced into one
 * update. Methods taking an ID reject unknown IDs and IDs of the wrong type, without changing
 * anything. Labels are plain text: backends escape mnemonic markers.
 *
 * User selections run the item's callback on the main thread. A check box toggles before its
 * callback receives the new state. Selecting a radio item checks it and unchecks the other items
 * of its group among its siblings, then runs its callback; reselecting the checked item does
 * nothing. Programmatic changes never run callbacks. Hidden or disabled items, and items under a
 * hidden or disabled submenu, cannot be selected. A callback may change or replace the menu,
 * hide or destroy its icon. Not thread-safe: use it on the main thread.
 */
class EE_SYSTRAY_API TrayMenu {
  public:
	using ActionCallback = std::function<void()>;

	using CheckCallback = std::function<void( bool checked )>;

	static constexpr TrayMenuItemId Root = 0;

	/** Maximum number of items, submenu nesting depth and label length in bytes. */
	static constexpr size_t MaxItems = 4096;

	static constexpr size_t MaxDepth = 16;

	static constexpr size_t MaxLabelLength = 1024;

	TrayMenu();

	~TrayMenu();

	TrayMenu( TrayMenu&& other ) noexcept;

	TrayMenu& operator=( TrayMenu&& other ) noexcept;

	TrayMenu( const TrayMenu& ) = delete;

	TrayMenu& operator=( const TrayMenu& ) = delete;

	/** Each add method appends to the parent submenu, or to the root, and returns the new ID.
	 * They return 0 for an invalid parent, an invalid UTF-8 label, or past the limits. */
	TrayMenuItemId addItem( std::string label, ActionCallback onAction = {},
							TrayMenuItemId parent = Root );

	TrayMenuItemId addSeparator( TrayMenuItemId parent = Root );

	TrayMenuItemId addCheckBox( std::string label, bool checked, CheckCallback onToggle = {},
								TrayMenuItemId parent = Root );

	/** Radio items with the same group among the same parent's children are exclusive. Adding a
	 * checked item unchecks the others in its group. */
	TrayMenuItemId addRadioButton( std::string label, Uint32 group, bool checked,
								   ActionCallback onSelect = {}, TrayMenuItemId parent = Root );

	TrayMenuItemId addSubMenu( std::string label, TrayMenuItemId parent = Root );

	/** Removes an item and, for a submenu, its descendants. */
	bool removeItem( TrayMenuItemId id );

	/** Moves an item to a position among its siblings, clamped to the last position. */
	bool moveItem( TrayMenuItemId id, size_t index );

	void clear();

	bool setItemText( TrayMenuItemId id, std::string label );

	bool setItemEnabled( TrayMenuItemId id, bool enabled );

	bool setItemVisible( TrayMenuItemId id, bool visible );

	/** Checks or unchecks a check box or radio item, without running callbacks. Checking a
	 * radio item unchecks the others in its group. */
	bool setItemChecked( TrayMenuItemId id, bool checked );

	bool hasItem( TrayMenuItemId id ) const;

	/** Item queries return empty or false values for an unknown ID. */
	TrayMenuItemType getItemType( TrayMenuItemId id ) const;

	std::string getItemText( TrayMenuItemId id ) const;

	bool isItemEnabled( TrayMenuItemId id ) const;

	bool isItemVisible( TrayMenuItemId id ) const;

	bool isItemChecked( TrayMenuItemId id ) const;

	TrayMenuItemId getItemParent( TrayMenuItemId id ) const;

	/** Children of a submenu or of the root, in order. */
	std::vector<TrayMenuItemId> getChildren( TrayMenuItemId parent = Root ) const;

	size_t getItemCount() const { return mItems.size(); }

	bool empty() const { return mItems.empty(); }

  private:
	friend class TrayIcon;

	struct Item {
		std::string label;
		ActionCallback onAction;
		CheckCallback onToggle;
		TrayMenuItemId id{ 0 };
		TrayMenuItemId parent{ Root };
		Uint32 group{ 0 };
		TrayMenuItemType type{ TrayMenuItemType::Action };
		bool enabled{ true };
		bool visible{ true };
		bool checked{ false };
	};

	TrayMenuItemId add( Item item );

	Item* find( TrayMenuItemId id );

	const Item* find( TrayMenuItemId id ) const;

	size_t depth( TrayMenuItemId id ) const;

	void uncheckGroup( const Item& selected );

	void changed();

	/** True when a user may select the item: an actionable type that is visible and enabled
	 * with every ancestor. */
	bool isSelectable( const Item& item ) const;

	std::shared_ptr<const Private::MenuSnapshot> snapshot() const;

	std::vector<Item> mItems;
	/** The icon owning this menu; notified of changes so it can publish them. */
	TrayIcon* mOwner{ nullptr };
	mutable std::shared_ptr<const Private::MenuSnapshot> mSnapshot;
	Uint64 mRevision{ 1 };
};

} // namespace EE::System::SystemTray

#endif
