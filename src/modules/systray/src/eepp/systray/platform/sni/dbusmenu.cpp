#include <eepp/config.hpp>

#ifdef EE_SYSTRAY_SNI

#include "dbusmenu.hpp"
#include <algorithm>
#include <string>

namespace EE::System::SystemTray::Private {

using namespace EE::System::Dbus;

namespace {

constexpr char Interface[] = "com.canonical.dbusmenu";
/** More names than the protocol defines cannot be meaningful. */
constexpr size_t MaxRequestedNames = 32;

constexpr char Introspection[] = DBUS_INTROSPECT_1_0_XML_DOCTYPE_DECL_NODE
	"<node>"
	"<interface name='com.canonical.dbusmenu'>"
	"<property name='Version' type='u' access='read'/>"
	"<property name='TextDirection' type='s' access='read'/>"
	"<property name='Status' type='s' access='read'/>"
	"<property name='IconThemePath' type='as' access='read'/>"
	"<method name='GetLayout'><arg type='i' direction='in'/><arg type='i' direction='in'/>"
	"<arg type='as' direction='in'/><arg type='u' direction='out'/>"
	"<arg type='(ia{sv}av)' direction='out'/></method>"
	"<method name='GetGroupProperties'><arg type='ai' direction='in'/>"
	"<arg type='as' direction='in'/><arg type='a(ia{sv})' direction='out'/></method>"
	"<method name='GetProperty'><arg type='i' direction='in'/><arg type='s' direction='in'/>"
	"<arg type='v' direction='out'/></method>"
	"<method name='Event'><arg type='i' direction='in'/><arg type='s' direction='in'/>"
	"<arg type='v' direction='in'/><arg type='u' direction='in'/></method>"
	"<method name='EventGroup'><arg type='a(isvu)' direction='in'/>"
	"<arg type='ai' direction='out'/></method>"
	"<method name='AboutToShow'><arg type='i' direction='in'/>"
	"<arg type='b' direction='out'/></method>"
	"<method name='AboutToShowGroup'><arg type='ai' direction='in'/>"
	"<arg type='ai' direction='out'/><arg type='ai' direction='out'/></method>"
	"<signal name='ItemsPropertiesUpdated'><arg type='a(ia{sv})'/><arg type='a(ias)'/></signal>"
	"<signal name='LayoutUpdated'><arg type='u'/><arg type='i'/></signal>"
	"<signal name='ItemActivationRequested'><arg type='i'/><arg type='u'/></signal>"
	"</interface>" EE_SYSTRAY_DBUS_STANDARD_INTERFACES "</node>";

/** dbusmenu labels use '_' as the mnemonic marker; TrayMenu labels are plain text. */
std::string escapeMnemonics( const std::string& label ) {
	std::string result;
	result.reserve( label.size() );
	for ( char c : label ) {
		if ( c == '_' )
			result += '_';
		result += c;
	}
	return result;
}

bool isCheckable( TrayMenuItemType type ) {
	return type == TrayMenuItemType::CheckBox || type == TrayMenuItemType::Radio;
}

bool readNames( DbusReader array, SmallVector<std::string_view, 8>& names ) {
	if ( array.elementType() != DBUS_TYPE_STRING )
		return false;
	for ( auto it = array.child( DBUS_TYPE_ARRAY ); it.type() == DBUS_TYPE_STRING; it.next() ) {
		if ( names.size() == MaxRequestedNames )
			return false;
		names.push_back( it.string() );
	}
	return true;
}

bool writeMenuProperty( DbusWriter& writer, std::string_view name ) {
	if ( name == "Version" )
		return writer.variant( "u", []( DbusWriter& v ) { return v.write( Uint32{ 3 } ); } );
	if ( name == "TextDirection" )
		return writer.variant( "s", []( DbusWriter& v ) { return v.string( "ltr" ); } );
	if ( name == "Status" )
		return writer.variant( "s", []( DbusWriter& v ) { return v.string( "normal" ); } );
	if ( name == "IconThemePath" ) {
		return writer.variant( "as", []( DbusWriter& v ) {
			return v.container( DBUS_TYPE_ARRAY, "s", []( DbusWriter& ) { return true; } );
		} );
	}
	return false;
}

} // namespace

DbusMenu::DbusMenu( DbusConnection& bus, const char* path ) : mBus( bus ), mPath( path ) {}

void DbusMenu::setMenu( std::shared_ptr<const MenuSnapshot> menu ) {
	if ( menu == mMenu )
		return;
	auto old = std::exchange( mMenu, std::move( menu ) );
	if ( old && mMenu && old->sameStructure( *mMenu ) ) {
		propertiesChanged( *old );
		return;
	}
	// Revision 0 is never used, so a host's initial cache is always outdated after a wrap.
	if ( ++mRevision == 0 )
		mRevision = 1;
	auto signal = mBus.signal( mPath, Interface, "LayoutUpdated" );
	if ( !signal )
		return;
	auto writer = signal.write();
	if ( writer.write( mRevision ) && writer.write( Int32{ TrayMenu::Root } ) )
		mBus.send( std::move( signal ) );
}

void DbusMenu::propertiesChanged( const MenuSnapshot& old ) {
	const auto& items = mMenu->items;
	auto differs = [&]( size_t i ) {
		const auto& a = old.items[i];
		const auto& b = items[i];
		return a.label != b.label || a.enabled != b.enabled || a.visible != b.visible ||
			   a.checked != b.checked;
	};
	if ( std::none_of( items.begin(), items.end(),
					   [&]( const auto& item ) { return differs( &item - items.data() ); } ) )
		return;
	auto signal = mBus.signal( mPath, Interface, "ItemsPropertiesUpdated" );
	if ( !signal )
		return;
	auto writer = signal.write();
	const Names all;
	const bool written = writer.container( DBUS_TYPE_ARRAY, "(ia{sv})", [&]( Writer& updated ) {
		for ( size_t i = 0; i < items.size(); ++i ) {
			if ( differs( i ) &&
				 !updated.container( DBUS_TYPE_STRUCT, nullptr, [&]( Writer& entry ) {
					 return entry.write( Int32( items[i].id ) ) &&
							writeProperties( entry, items[i].id, all );
				 } ) )
				return false;
		}
		return true;
	} ) && writer.container( DBUS_TYPE_ARRAY, "(ias)", [&]( Writer& removed ) {
		// Properties back at their defaults are omitted above, so name them here.
		for ( size_t i = 0; i < items.size(); ++i ) {
			const auto& a = old.items[i];
			const auto& b = items[i];
			SmallVector<const char*, 3> names;
			if ( b.label.empty() && !a.label.empty() )
				names.push_back( "label" );
			if ( b.enabled && !a.enabled )
				names.push_back( "enabled" );
			if ( b.visible && !a.visible )
				names.push_back( "visible" );
			if ( names.empty() )
				continue;
			if ( !removed.container( DBUS_TYPE_STRUCT, nullptr, [&]( Writer& entry ) {
					 return entry.write( Int32( b.id ) ) &&
							entry.container( DBUS_TYPE_ARRAY, "s", [&]( Writer& list ) {
								for ( const char* name : names ) {
									if ( !list.string( name ) )
										return false;
								}
								return true;
							} );
				 } ) )
				return false;
		}
		return true;
	} );
	if ( written )
		mBus.send( std::move( signal ) );
}

bool DbusMenu::writeProperties( Writer& writer, TrayMenuItemId id, const Names& names ) const {
	auto wants = [&]( std::string_view name ) {
		return names.empty() || std::find( names.begin(), names.end(), name ) != names.end();
	};
	return writer.container( DBUS_TYPE_ARRAY, "{sv}", [&]( Writer& dict ) {
		auto text = [&]( const char* key, const char* value ) {
			return !wants( key ) ||
				   dict.entry( key, "s", [&]( Writer& v ) { return v.string( value ); } );
		};
		auto hidden = [&]( const char* key ) {
			return !wants( key ) ||
				   dict.entry( key, "b", []( Writer& v ) { return v.write( false ); } );
		};
		if ( id == TrayMenu::Root )
			return text( "children-display", "submenu" );
		const auto* item = mMenu ? mMenu->find( id ) : nullptr;
		if ( !item )
			return true;
		// Default values (standard type, enabled, visible, no toggle) are omitted.
		if ( !item->visible && !hidden( "visible" ) )
			return false;
		if ( item->type == TrayMenuItemType::Separator )
			return text( "type", "separator" );
		if ( !item->label.empty() && !text( "label", escapeMnemonics( item->label ).c_str() ) )
			return false;
		if ( !item->enabled && !hidden( "enabled" ) )
			return false;
		if ( item->type == TrayMenuItemType::SubMenu )
			return text( "children-display", "submenu" );
		if ( !isCheckable( item->type ) )
			return true;
		return text( "toggle-type",
					 item->type == TrayMenuItemType::CheckBox ? "checkmark" : "radio" ) &&
			   ( !wants( "toggle-state" ) || dict.entry( "toggle-state", "i", [&]( Writer& v ) {
				   return v.write( Int32( item->checked ? 1 : 0 ) );
			   } ) );
	} );
}

bool DbusMenu::writeProperty( Writer& writer, TrayMenuItemId id, std::string_view name ) const {
	const auto* item = mMenu ? mMenu->find( id ) : nullptr;
	if ( id != TrayMenu::Root && !item )
		return false;
	auto text = [&]( const std::string& value ) {
		return writer.variant( "s", [&]( Writer& v ) { return v.string( value.c_str() ); } );
	};
	auto flag = [&]( bool value ) {
		return writer.variant( "b", [&]( Writer& v ) { return v.write( value ); } );
	};
	const auto type = item ? item->type : TrayMenuItemType::SubMenu;
	if ( name == "type" )
		return text( type == TrayMenuItemType::Separator ? "separator" : "standard" );
	if ( name == "label" ) {
		return text( item && type != TrayMenuItemType::Separator ? escapeMnemonics( item->label )
																 : "" );
	}
	if ( name == "enabled" )
		return flag( !item || item->enabled );
	if ( name == "visible" )
		return flag( !item || item->visible );
	if ( name == "toggle-type" ) {
		return text( type == TrayMenuItemType::CheckBox ? "checkmark"
					 : type == TrayMenuItemType::Radio	? "radio"
														: "" );
	}
	if ( name == "toggle-state" ) {
		return writer.variant( "i", [&]( Writer& v ) {
			return v.write( Int32( !isCheckable( type ) ? -1 : item->checked ? 1 : 0 ) );
		} );
	}
	if ( name == "children-display" )
		return text( type == TrayMenuItemType::SubMenu ? "submenu" : "" );
	return false;
}

bool DbusMenu::writeLayout( Writer& writer, TrayMenuItemId id, Int32 depth,
							const Names& names ) const {
	return writer.container( DBUS_TYPE_STRUCT, nullptr, [&]( Writer& item ) {
		return item.write( Int32( id ) ) && writeProperties( item, id, names ) &&
			   item.container( DBUS_TYPE_ARRAY, "v", [&]( Writer& children ) {
				   if ( depth == 0 || !mMenu )
					   return true;
				   bool written = true;
				   mMenu->forEachChild( id, [&]( const MenuItemSnapshot& child ) {
					   written = written && children.variant( "(ia{sv}av)", [&]( Writer& v ) {
						   return writeLayout( v, child.id, depth < 0 ? -1 : depth - 1, names );
					   } );
				   } );
				   return written;
			   } );
	} );
}

void DbusMenu::reply( const DbusMessage& call, auto append ) {
	if ( call.noReply() )
		return;
	auto message = mBus.reply( call );
	if ( !message )
		return;
	auto writer = message.write();
	if ( append( writer ) )
		mBus.send( std::move( message ) );
	else
		fail( call, DBUS_ERROR_FAILED, "Could not encode the menu reply" );
}

void DbusMenu::fail( const DbusMessage& call, const char* name, const char* message ) {
	if ( !call.noReply() )
		mBus.send( mBus.error( call, name, message ) );
}

void DbusMenu::handle( const DbusMessage& call, Clicks& clicks ) {
	auto exists = [&]( Int32 id ) {
		return id == TrayMenu::Root ||
			   ( id > 0 && mMenu && mMenu->find( static_cast<TrayMenuItemId>( id ) ) );
	};
	auto invalid = [&]( const char* message ) { fail( call, DBUS_ERROR_INVALID_ARGS, message ); };
	auto reader = call.read();

	if ( call.isMethodCall( DBUS_INTERFACE_INTROSPECTABLE, "Introspect" ) ) {
		reply( call, []( Writer& w ) { return w.string( Introspection ); } );
	} else if ( call.isMethodCall( DBUS_INTERFACE_PROPERTIES, "Get" ) ) {
		const char* interface = call.hasSignature( "ss" ) ? reader.string() : nullptr;
		const char* name = interface && reader.next() ? reader.string() : nullptr;
		if ( !name || std::string_view( interface ) != Interface ) {
			fail( call, DBUS_ERROR_UNKNOWN_INTERFACE, "Unknown interface" );
			return;
		}
		auto message = mBus.reply( call );
		auto writer = message.write();
		if ( !writeMenuProperty( writer, name ) )
			fail( call, DBUS_ERROR_UNKNOWN_PROPERTY, "Unknown property" );
		else if ( !call.noReply() )
			mBus.send( std::move( message ) );
	} else if ( call.isMethodCall( DBUS_INTERFACE_PROPERTIES, "GetAll" ) ) {
		const char* interface = call.hasSignature( "s" ) ? reader.string() : nullptr;
		if ( !interface || std::string_view( interface ) != Interface ) {
			fail( call, DBUS_ERROR_UNKNOWN_INTERFACE, "Unknown interface" );
			return;
		}
		reply( call, []( Writer& w ) {
			return w.container( DBUS_TYPE_ARRAY, "{sv}", []( Writer& dict ) {
				for ( const char* name :
					  { "Version", "TextDirection", "Status", "IconThemePath" } ) {
					if ( !dict.container( DBUS_TYPE_DICT_ENTRY, nullptr, [&]( Writer& entry ) {
							 return entry.string( name ) && writeMenuProperty( entry, name );
						 } ) )
						return false;
				}
				return true;
			} );
		} );
	} else if ( call.isMethodCall( DBUS_INTERFACE_PROPERTIES, "Set" ) ) {
		fail( call, DBUS_ERROR_PROPERTY_READ_ONLY, "Menu properties are read-only" );
	} else if ( call.isMethodCall( Interface, "GetLayout" ) ) {
		Int32 parent = -1;
		Int32 depth = -1;
		Names names;
		if ( !call.hasSignature( "iias" ) || !reader.read( parent ) || !reader.next() ||
			 !reader.read( depth ) || !reader.next() || !readNames( reader, names ) ) {
			invalid( "Expected (iias)" );
		} else if ( !exists( parent ) ) {
			invalid( "Unknown menu item" );
		} else {
			reply( call, [&]( Writer& w ) {
				return w.write( mRevision ) &&
					   writeLayout( w, static_cast<TrayMenuItemId>( parent ), depth, names );
			} );
		}
	} else if ( call.isMethodCall( Interface, "GetGroupProperties" ) ) {
		Names names;
		if ( !call.hasSignature( "aias" ) || reader.elementType() != DBUS_TYPE_INT32 ) {
			invalid( "Expected (aias)" );
			return;
		}
		auto ids = reader.child( DBUS_TYPE_ARRAY );
		if ( !reader.next() || !readNames( reader, names ) ) {
			invalid( "Too many property names" );
			return;
		}
		reply( call, [&]( Writer& w ) {
			return w.container( DBUS_TYPE_ARRAY, "(ia{sv})", [&]( Writer& list ) {
				auto add = [&]( TrayMenuItemId id ) {
					return list.container( DBUS_TYPE_STRUCT, nullptr, [&]( Writer& entry ) {
						return entry.write( Int32( id ) ) && writeProperties( entry, id, names );
					} );
				};
				// An empty ID list requests every item.
				if ( ids.type() == DBUS_TYPE_INVALID ) {
					if ( !add( TrayMenu::Root ) )
						return false;
					for ( const auto& item :
						  mMenu ? mMenu->items : std::vector<MenuItemSnapshot>{} ) {
						if ( !add( item.id ) )
							return false;
					}
					return true;
				}
				for ( ; ids.type() == DBUS_TYPE_INT32; ids.next() ) {
					Int32 id = -1;
					ids.read( id );
					if ( exists( id ) && !add( static_cast<TrayMenuItemId>( id ) ) )
						return false;
				}
				return true;
			} );
		} );
	} else if ( call.isMethodCall( Interface, "GetProperty" ) ) {
		Int32 id = -1;
		const char* name = nullptr;
		if ( !call.hasSignature( "is" ) || !reader.read( id ) || !reader.next() ||
			 !( name = reader.string() ) ) {
			invalid( "Expected (is)" );
		} else if ( !exists( id ) ) {
			invalid( "Unknown menu item" );
		} else {
			// Unlike GetLayout, answer default values too.
			auto message = mBus.reply( call );
			auto writer = message.write();
			if ( !writeProperty( writer, static_cast<TrayMenuItemId>( id ), name ) )
				invalid( "Unknown menu item property" );
			else if ( !call.noReply() )
				mBus.send( std::move( message ) );
		}
	} else if ( call.isMethodCall( Interface, "Event" ) ) {
		Int32 id = -1;
		const char* event = nullptr;
		if ( !call.hasSignature( "isvu" ) || !reader.read( id ) || !reader.next() ||
			 !( event = reader.string() ) ) {
			invalid( "Expected (isvu)" );
		} else if ( !exists( id ) ) {
			invalid( "Unknown menu item" );
		} else {
			if ( std::string_view( event ) == "clicked" && id != TrayMenu::Root )
				clicks.push_back( static_cast<TrayMenuItemId>( id ) );
			reply( call, []( Writer& ) { return true; } );
		}
	} else if ( call.isMethodCall( Interface, "EventGroup" ) ) {
		if ( !call.hasSignature( "a(isvu)" ) ) {
			invalid( "Expected (a(isvu))" );
			return;
		}
		SmallVector<Int32, 4> errors;
		for ( auto events = reader.child( DBUS_TYPE_ARRAY ); events.type() == DBUS_TYPE_STRUCT;
			  events.next() ) {
			auto event = events.child( DBUS_TYPE_STRUCT );
			Int32 id = -1;
			event.read( id );
			const char* name = event.next() ? event.string() : nullptr;
			if ( !exists( id ) ) {
				if ( errors.size() < TrayMenu::MaxItems )
					errors.push_back( id );
			} else if ( name && std::string_view( name ) == "clicked" && id != TrayMenu::Root &&
						clicks.size() < TrayMenu::MaxItems ) {
				clicks.push_back( static_cast<TrayMenuItemId>( id ) );
			}
		}
		reply( call, [&]( Writer& w ) {
			return w.container( DBUS_TYPE_ARRAY, "i", [&]( Writer& list ) {
				for ( Int32 id : errors ) {
					if ( !list.write( id ) )
						return false;
				}
				return true;
			} );
		} );
	} else if ( call.isMethodCall( Interface, "AboutToShow" ) ) {
		Int32 id = -1;
		if ( !call.hasSignature( "i" ) || !reader.read( id ) || !exists( id ) )
			invalid( "Unknown menu item" );
		else
			// The exported menu is always current: nothing to refresh before showing it.
			reply( call, []( Writer& w ) { return w.write( false ); } );
	} else if ( call.isMethodCall( Interface, "AboutToShowGroup" ) ) {
		if ( !call.hasSignature( "ai" ) ) {
			invalid( "Expected (ai)" );
			return;
		}
		SmallVector<Int32, 4> errors;
		for ( auto ids = reader.child( DBUS_TYPE_ARRAY ); ids.type() == DBUS_TYPE_INT32;
			  ids.next() ) {
			Int32 id = -1;
			ids.read( id );
			if ( !exists( id ) && errors.size() < TrayMenu::MaxItems )
				errors.push_back( id );
		}
		reply( call, [&]( Writer& w ) {
			auto empty = []( Writer& ) { return true; };
			return w.container( DBUS_TYPE_ARRAY, "i", empty ) &&
				   w.container( DBUS_TYPE_ARRAY, "i", [&]( Writer& list ) {
					   for ( Int32 id : errors ) {
						   if ( !list.write( id ) )
							   return false;
					   }
					   return true;
				   } );
		} );
	} else {
		fail( call, DBUS_ERROR_UNKNOWN_METHOD, "Unknown method" );
	}
}

} // namespace EE::System::SystemTray::Private

#endif
