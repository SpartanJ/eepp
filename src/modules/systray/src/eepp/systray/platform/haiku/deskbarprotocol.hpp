#ifndef EE_SYSTRAY_DESKBARPROTOCOL_HPP
#define EE_SYSTRAY_DESKBARPROTOCOL_HPP

#include <FindDirectory.h>
#include <Message.h>
#include <Messenger.h>
#include <Path.h>
#include <cstring>
#include <unistd.h>

namespace EE::System::SystemTray::Private::Deskbar {

inline constexpr auto Signature = "application/x-vnd.Be-TSKB";
inline constexpr auto AddOn = "libeepp-systray-deskbar.so";
inline constexpr auto DebugAddOn = "libeepp-systray-deskbar-debug.so";
inline constexpr auto EndpointFile = "endpoint";
inline constexpr char AliasPrefix[] = "eepp-tray-";
inline constexpr int32 MaxIconSize = 64;
inline constexpr bigtime_t MessengerTimeout = 250000;

constexpr uint32 code( char a, char b, char c, char d ) {
	return uint32( a ) << 24 | uint32( b ) << 16 | uint32( c ) << 8 | uint32( d );
}

// BDeskbar uses these requests with unbounded waits. We send the same requests
// with finite timeouts and check for the replicant's own attachment separately.
inline constexpr uint32 AddItem = code( 'a', 'd', 'o', 'n' );
inline constexpr uint32 HasItem = code( 'e', 'x', 's', 't' );
inline constexpr uint32 RemoveItem = code( 'r', 'e', 'm', 'v' );

inline constexpr uint32 Tick = code( 'e', 't', 'i', 'k' );
inline constexpr uint32 Update = code( 'e', 'u', 'p', 'd' );
inline constexpr uint32 Attached = code( 'e', 'a', 't', 't' );
inline constexpr uint32 Detached = code( 'e', 'd', 'e', 't' );
inline constexpr uint32 Presentation = code( 'e', 'p', 'r', 's' );
inline constexpr uint32 BitmapStatus = code( 'e', 'b', 'm', 'p' );
inline constexpr uint32 Click = code( 'e', 'c', 'l', 'k' );
inline constexpr uint32 Action = code( 'e', 'a', 'c', 't' );

enum class Item : uint8 { Action, Separator, CheckBox, Radio, SubMenu };
enum class Button : int32 { Primary, Secondary, Context, Double };

inline status_t remove( const BMessenger& deskbar, const char* name, bigtime_t timeout ) {
	BMessage request( RemoveItem );
	request.AddString( "name", name );
	return deskbar.SendMessage( &request, static_cast<BHandler*>( nullptr ), timeout );
}

inline void cleanAlias( const BPath& alias ) {
	BPath directory, parent, temporary;
	if ( alias.InitCheck() != B_OK || alias.GetParent( &directory ) != B_OK ||
		 directory.GetParent( &parent ) != B_OK ||
		 find_directory( B_SYSTEM_TEMP_DIRECTORY, &temporary ) != B_OK || parent != temporary ||
		 std::strcmp( directory.Leaf(), alias.Leaf() ) != 0 ||
		 std::strncmp( alias.Leaf(), AliasPrefix, sizeof( AliasPrefix ) - 1 ) != 0 )
		return;
	BPath endpoint( directory.Path(), EndpointFile );
	if ( endpoint.InitCheck() != B_OK )
		return;
	unlink( alias.Path() );
	unlink( endpoint.Path() );
	rmdir( directory.Path() );
}

} // namespace EE::System::SystemTray::Private::Deskbar

#endif
