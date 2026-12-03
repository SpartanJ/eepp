#include <eepp/systray/traymenu.hpp>

#include "traysnapshot.hpp"
#include <algorithm>
#include <atomic>
#include <eepp/systray/trayicon.hpp>
#include <limits>
#include <utf8cpp/utf8.h>

namespace EE::System::SystemTray {

namespace {

/** Process-wide, so IDs are unique across menus and never reused. D-Bus Menu carries them as
 * signed 32-bit integers. */
std::atomic<TrayMenuItemId> sNextItemId{ 1 };

TrayMenuItemId allocateId() {
	auto id = sNextItemId.load( std::memory_order_relaxed );
	do {
		if ( id >= static_cast<TrayMenuItemId>( std::numeric_limits<Int32>::max() ) )
			return 0;
	} while ( !sNextItemId.compare_exchange_weak( id, id + 1, std::memory_order_relaxed ) );
	return id;
}

bool validLabel( const std::string& label ) {
	return label.size() <= TrayMenu::MaxLabelLength && label.find( '\0' ) == std::string::npos &&
		   utf8::is_valid( label.begin(), label.end() );
}

bool isCheckable( TrayMenuItemType type ) {
	return type == TrayMenuItemType::CheckBox || type == TrayMenuItemType::Radio;
}

} // namespace

TrayMenu::TrayMenu() = default;

TrayMenu::~TrayMenu() = default;

TrayMenu::TrayMenu( TrayMenu&& other ) noexcept :
	mItems( std::move( other.mItems ) ), mRevision( other.mRevision + 1 ) {
	// The ownership link stays with the icon slot: moving a menu out of an icon empties it.
	other.mItems.clear();
	other.changed();
}

TrayMenu& TrayMenu::operator=( TrayMenu&& other ) noexcept {
	if ( this == &other )
		return *this;
	mItems = std::move( other.mItems );
	other.mItems.clear();
	other.changed();
	changed();
	return *this;
}

TrayMenuItemId TrayMenu::add( Item item ) {
	if ( mItems.size() >= MaxItems || !validLabel( item.label ) )
		return 0;
	if ( item.parent != Root ) {
		const auto* parent = find( item.parent );
		if ( !parent || parent->type != TrayMenuItemType::SubMenu ||
			 depth( item.parent ) >= MaxDepth )
			return 0;
	}
	item.id = allocateId();
	if ( !item.id )
		return 0;
	if ( item.type == TrayMenuItemType::Radio && item.checked )
		uncheckGroup( item );
	const auto id = item.id;
	mItems.push_back( std::move( item ) );
	changed();
	return id;
}

TrayMenuItemId TrayMenu::addItem( std::string label, ActionCallback onAction,
								  TrayMenuItemId parent ) {
	Item item;
	item.label = std::move( label );
	item.onAction = std::move( onAction );
	item.parent = parent;
	return add( std::move( item ) );
}

TrayMenuItemId TrayMenu::addSeparator( TrayMenuItemId parent ) {
	Item item;
	item.parent = parent;
	item.type = TrayMenuItemType::Separator;
	return add( std::move( item ) );
}

TrayMenuItemId TrayMenu::addCheckBox( std::string label, bool checked, CheckCallback onToggle,
									  TrayMenuItemId parent ) {
	Item item;
	item.label = std::move( label );
	item.onToggle = std::move( onToggle );
	item.parent = parent;
	item.type = TrayMenuItemType::CheckBox;
	item.checked = checked;
	return add( std::move( item ) );
}

TrayMenuItemId TrayMenu::addRadioButton( std::string label, Uint32 group, bool checked,
										 ActionCallback onSelect, TrayMenuItemId parent ) {
	Item item;
	item.label = std::move( label );
	item.onAction = std::move( onSelect );
	item.parent = parent;
	item.group = group;
	item.type = TrayMenuItemType::Radio;
	item.checked = checked;
	return add( std::move( item ) );
}

TrayMenuItemId TrayMenu::addSubMenu( std::string label, TrayMenuItemId parent ) {
	Item item;
	item.label = std::move( label );
	item.parent = parent;
	item.type = TrayMenuItemType::SubMenu;
	return add( std::move( item ) );
}

bool TrayMenu::removeItem( TrayMenuItemId id ) {
	if ( !find( id ) )
		return false;
	// Items follow their parents in insertion order, but moveItem() can reorder siblings only,
	// so a fixed-point pass over the vector collects every descendant.
	std::vector<TrayMenuItemId> removed{ id };
	for ( size_t scanned = 0; scanned < removed.size(); ++scanned ) {
		for ( const auto& item : mItems ) {
			if ( item.parent == removed[scanned] )
				removed.push_back( item.id );
		}
	}
	std::erase_if( mItems, [&]( const Item& item ) {
		return std::find( removed.begin(), removed.end(), item.id ) != removed.end();
	} );
	changed();
	return true;
}

bool TrayMenu::moveItem( TrayMenuItemId id, size_t index ) {
	auto it = std::find_if( mItems.begin(), mItems.end(),
							[id]( const Item& item ) { return item.id == id; } );
	if ( it == mItems.end() )
		return false;
	const auto parent = it->parent;
	Item item = std::move( *it );
	mItems.erase( it );
	// Insert before the sibling currently at index, or after the last sibling.
	auto position = mItems.end();
	size_t sibling = 0;
	for ( auto current = mItems.begin(); current != mItems.end(); ++current ) {
		if ( current->parent != parent )
			continue;
		if ( sibling++ == index ) {
			position = current;
			break;
		}
		position = std::next( current );
	}
	mItems.insert( position, std::move( item ) );
	changed();
	return true;
}

void TrayMenu::clear() {
	if ( mItems.empty() )
		return;
	mItems.clear();
	changed();
}

bool TrayMenu::setItemText( TrayMenuItemId id, std::string label ) {
	auto* item = find( id );
	if ( !item || item->type == TrayMenuItemType::Separator || !validLabel( label ) )
		return false;
	if ( item->label != label ) {
		item->label = std::move( label );
		changed();
	}
	return true;
}

bool TrayMenu::setItemEnabled( TrayMenuItemId id, bool enabled ) {
	auto* item = find( id );
	if ( !item )
		return false;
	if ( item->enabled != enabled ) {
		item->enabled = enabled;
		changed();
	}
	return true;
}

bool TrayMenu::setItemVisible( TrayMenuItemId id, bool visible ) {
	auto* item = find( id );
	if ( !item )
		return false;
	if ( item->visible != visible ) {
		item->visible = visible;
		changed();
	}
	return true;
}

bool TrayMenu::setItemChecked( TrayMenuItemId id, bool checked ) {
	auto* item = find( id );
	if ( !item || !isCheckable( item->type ) )
		return false;
	if ( item->checked != checked ) {
		item->checked = checked;
		if ( checked && item->type == TrayMenuItemType::Radio )
			uncheckGroup( *item );
		changed();
	}
	return true;
}

bool TrayMenu::hasItem( TrayMenuItemId id ) const {
	return find( id ) != nullptr;
}

TrayMenuItemType TrayMenu::getItemType( TrayMenuItemId id ) const {
	const auto* item = find( id );
	return item ? item->type : TrayMenuItemType::Action;
}

std::string TrayMenu::getItemText( TrayMenuItemId id ) const {
	const auto* item = find( id );
	return item ? item->label : std::string{};
}

bool TrayMenu::isItemEnabled( TrayMenuItemId id ) const {
	const auto* item = find( id );
	return item && item->enabled;
}

bool TrayMenu::isItemVisible( TrayMenuItemId id ) const {
	const auto* item = find( id );
	return item && item->visible;
}

bool TrayMenu::isItemChecked( TrayMenuItemId id ) const {
	const auto* item = find( id );
	return item && item->checked;
}

TrayMenuItemId TrayMenu::getItemParent( TrayMenuItemId id ) const {
	const auto* item = find( id );
	return item ? item->parent : Root;
}

std::vector<TrayMenuItemId> TrayMenu::getChildren( TrayMenuItemId parent ) const {
	std::vector<TrayMenuItemId> children;
	for ( const auto& item : mItems ) {
		if ( item.parent == parent )
			children.push_back( item.id );
	}
	return children;
}

TrayMenu::Item* TrayMenu::find( TrayMenuItemId id ) {
	if ( id == Root )
		return nullptr;
	for ( auto& item : mItems ) {
		if ( item.id == id )
			return &item;
	}
	return nullptr;
}

const TrayMenu::Item* TrayMenu::find( TrayMenuItemId id ) const {
	return const_cast<TrayMenu*>( this )->find( id );
}

size_t TrayMenu::depth( TrayMenuItemId id ) const {
	size_t result = 0;
	for ( const auto* item = find( id ); item; item = find( item->parent ) )
		++result;
	return result;
}

void TrayMenu::uncheckGroup( const Item& selected ) {
	for ( auto& item : mItems ) {
		if ( item.id != selected.id && item.type == TrayMenuItemType::Radio &&
			 item.parent == selected.parent && item.group == selected.group )
			item.checked = false;
	}
}

bool TrayMenu::isSelectable( const Item& item ) const {
	if ( item.type == TrayMenuItemType::Separator || item.type == TrayMenuItemType::SubMenu )
		return false;
	for ( const auto* current = &item; current; current = find( current->parent ) ) {
		if ( !current->enabled || !current->visible )
			return false;
	}
	return true;
}

void TrayMenu::changed() {
	++mRevision;
	mSnapshot.reset();
	if ( mOwner )
		mOwner->menuChanged();
}

std::shared_ptr<const Private::MenuSnapshot> TrayMenu::snapshot() const {
	if ( mSnapshot )
		return mSnapshot;
	auto snapshot = std::make_shared<Private::MenuSnapshot>();
	snapshot->revision = mRevision;
	snapshot->items.reserve( mItems.size() );
	for ( const auto& item : mItems ) {
		snapshot->items.push_back( { item.label, item.id, item.parent, item.group, item.type,
									 item.enabled, item.visible, item.checked } );
	}
	mSnapshot = std::move( snapshot );
	return mSnapshot;
}

} // namespace EE::System::SystemTray
