#ifndef EE_SYSTRAY_PLATFORM_SNI_DBUSMENU_HPP
#define EE_SYSTRAY_PLATFORM_SNI_DBUSMENU_HPP

#include "../../traysnapshot.hpp"
#include <eepp/core/small_vector.hpp>
#include <eepp/system/dbus/dbus.hpp>
#include <memory>
#include <string_view>

namespace EE::System::SystemTray::Private {

/** Introspection XML for the standard interfaces libdbus implements for exported objects. */
#define EE_SYSTRAY_DBUS_STANDARD_INTERFACES                                           \
	"<interface name='org.freedesktop.DBus.Introspectable'>"                          \
	"<method name='Introspect'><arg type='s' direction='out'/></method>"              \
	"</interface>"                                                                    \
	"<interface name='org.freedesktop.DBus.Peer'>"                                    \
	"<method name='Ping'/>"                                                           \
	"<method name='GetMachineId'><arg type='s' direction='out'/></method>"            \
	"</interface>"                                                                    \
	"<interface name='org.freedesktop.DBus.Properties'>"                              \
	"<method name='Get'><arg type='s' direction='in'/><arg type='s' direction='in'/>" \
	"<arg type='v' direction='out'/></method>"                                        \
	"<method name='GetAll'><arg type='s' direction='in'/>"                            \
	"<arg type='a{sv}' direction='out'/></method>"                                    \
	"<method name='Set'><arg type='s' direction='in'/><arg type='s' direction='in'/>" \
	"<arg type='v' direction='in'/></method>"                                         \
	"</interface>"

/** Exports a menu snapshot as com.canonical.dbusmenu at one object path.
 *
 * Item IDs are TrayMenu IDs: they are never reused, so a host's cached layout cannot select a
 * different item after the menu changes. Every request is answered from the current snapshot,
 * without waiting for the application.
 */
class DbusMenu {
  public:
	using Clicks = SmallVector<TrayMenuItemId, 4>;

	DbusMenu( System::Dbus::DbusConnection& bus, const char* path );

	/** Replaces the exported menu and signals the change: a property update when only labels
	 * or states changed, otherwise a new layout revision. */
	void setMenu( std::shared_ptr<const MenuSnapshot> menu );

	/** Answers a method call addressed to the menu path. Items the host reports as clicked are
	 * appended to clicks; they still need validation against the canonical menu. */
	void handle( const System::Dbus::DbusMessage& call, Clicks& clicks );

  private:
	using Writer = System::Dbus::DbusWriter;
	/** Requested property names; empty requests all of them. */
	using Names = SmallVector<std::string_view, 8>;

	bool writeLayout( Writer& writer, TrayMenuItemId id, Int32 depth, const Names& names ) const;

	/** Writes the non-default properties of an item as an "a{sv}" array. */
	bool writeProperties( Writer& writer, TrayMenuItemId id, const Names& names ) const;

	/** Writes one property as a variant, default values included. */
	bool writeProperty( Writer& writer, TrayMenuItemId id, std::string_view name ) const;

	void propertiesChanged( const MenuSnapshot& old );

	void reply( const System::Dbus::DbusMessage& call, auto append );

	void fail( const System::Dbus::DbusMessage& call, const char* name, const char* message );

	System::Dbus::DbusConnection& mBus;
	const char* mPath;
	std::shared_ptr<const MenuSnapshot> mMenu;
	Uint32 mRevision{ 1 };
};

} // namespace EE::System::SystemTray::Private

#endif
