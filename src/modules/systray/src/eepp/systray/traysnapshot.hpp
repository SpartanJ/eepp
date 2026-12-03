#ifndef EE_SYSTRAY_TRAYSNAPSHOT_HPP
#define EE_SYSTRAY_TRAYSNAPSHOT_HPP

#include <eepp/systray/traymenu.hpp>
#include <eepp/systray/traytypes.hpp>
#include <memory>
#include <string>
#include <vector>

namespace EE::System::SystemTray::Private {

/** Straight-alpha RGBA8 pixels, rows top to bottom without padding. */
struct ImageData {
	std::vector<Uint8> rgba;
	Uint32 width{ 0 };
	Uint32 height{ 0 };
};

struct MenuItemSnapshot {
	std::string label;
	TrayMenuItemId id{ 0 };
	TrayMenuItemId parent{ TrayMenu::Root };
	Uint32 group{ 0 };
	TrayMenuItemType type{ TrayMenuItemType::Action };
	bool enabled{ true };
	bool visible{ true };
	bool checked{ false };
};

/** An immutable copy of a TrayMenu, shared with backends. Siblings keep their menu order. */
struct MenuSnapshot {
	std::vector<MenuItemSnapshot> items;
	Uint64 revision{ 0 };

	const MenuItemSnapshot* find( TrayMenuItemId id ) const {
		for ( const auto& item : items ) {
			if ( item.id == id )
				return &item;
		}
		return nullptr;
	}

	template <typename F> void forEachChild( TrayMenuItemId parent, F function ) const {
		for ( const auto& item : items ) {
			if ( item.parent == parent )
				function( item );
		}
	}

	/** Same items at the same tree positions; only labels or states may differ. */
	bool sameStructure( const MenuSnapshot& other ) const {
		if ( items.size() != other.items.size() )
			return false;
		for ( size_t i = 0; i < items.size(); ++i ) {
			if ( items[i].id != other.items[i].id || items[i].parent != other.items[i].parent ||
				 items[i].type != other.items[i].type )
				return false;
		}
		return true;
	}
};

/** An immutable copy of a TrayIcon's presentation, shared with backends. */
struct IconSnapshot {
	std::string id;
	std::string title;
	std::string toolTip;
	std::string iconName;
	std::shared_ptr<const std::vector<ImageData>> images;
	/** Null when the icon has no menu. */
	std::shared_ptr<const MenuSnapshot> menu;
	TrayInteraction interaction{ TrayInteraction::Activate };
	bool templateImage{ false };

	bool hasImages() const { return images && !images->empty(); }

	/** The smallest image at least size pixels high, or the largest one. */
	const ImageData* closestImage( Uint32 size ) const {
		if ( !hasImages() )
			return nullptr;
		const ImageData* best = nullptr;
		for ( const auto& image : *images ) {
			if ( !best ||
				 ( best->height < size ? image.height > best->height
									   : image.height >= size && image.height < best->height ) )
				best = &image;
		}
		return best;
	}
};

} // namespace EE::System::SystemTray::Private

#endif
