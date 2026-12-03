#include "deskbarprotocol.hpp"
#include <Bitmap.h>
#include <Entry.h>
#include <File.h>
#include <MessageRunner.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <SeparatorItem.h>
#include <View.h>
#include <Window.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace Deskbar = EE::System::SystemTray::Private::Deskbar;

namespace {

constexpr uint32 ClosePopup = Deskbar::code( 'e', 'c', 'p', 'p' );

struct PopupState {
	std::mutex mutex;
	BMessenger target;
	std::atomic_bool closing{ false };

	void close() {
		closing = true;
		std::lock_guard lock( mutex );
		BMessage message( ClosePopup );
		target.SendMessage( &message, static_cast<BHandler*>( nullptr ), 0 );
	}
};

class TrayPopup final : public BPopUpMenu {
  public:
	explicit TrayPopup( std::shared_ptr<PopupState> state ) :
		BPopUpMenu( "Tray menu", false, false ), mState( std::move( state ) ) {
		SetAsyncAutoDestruct( true );
		watch( *this );
	}

	void AttachedToWindow() override {
		BPopUpMenu::AttachedToWindow();
		std::lock_guard lock( mState->mutex );
		mState->target = BMessenger( this );
	}

	void MessageReceived( BMessage* message ) override {
		if ( message->what == ClosePopup && mState->closing ) {
			// Native tracking can wait for mouse or key input while the pointer is
			// still. Escape wakes it and closes its submenu windows as well.
			const char escape = B_ESCAPE;
			KeyDown( &escape, 1 );
		} else {
			BPopUpMenu::MessageReceived( message );
		}
	}

	void watch( BMenu& menu ) {
		menu.SetTrackingHook(
			[]( BMenu*, void* flag ) { return static_cast<std::atomic_bool*>( flag )->load(); },
			&mState->closing );
	}

  private:
	std::shared_ptr<PopupState> mState;
};

} // namespace

// Deskbar archives the freshly created view and instantiates it again through this exported
// class. Deskbar keeps earlier add-on images loaded, so the archive class changes with the
// IPC contract. Its archive carries only the endpoint address and the add-on alias.
class _EXPORT EEPPDeskbarTrayViewV2 final : public BView {
  public:
	EEPPDeskbarTrayViewV2( const entry_ref& ref, const BPath& alias, BMessenger endpoint,
						   int32 size );
	explicit EEPPDeskbarTrayViewV2( BMessage* archive );

	static BArchivable* Instantiate( BMessage* archive );
	status_t Archive( BMessage* archive, bool deep ) const override;

	void AttachedToWindow() override;
	void DetachedFromWindow() override;
	void Draw( BRect update ) override;
	void MouseDown( BPoint point ) override;
	void MessageReceived( BMessage* message ) override;

  private:
	struct MenuEntry {
		std::string label;
		uint32 id;
		Deskbar::Item type;
		bool enabled;
		bool checked;
	};

	BMessenger mApp;
	BPath mAlias;
	std::unique_ptr<BBitmap> mBitmap;
	std::unique_ptr<BMessageRunner> mTimer;
	std::shared_ptr<PopupState> mPopup;
	std::unordered_map<uint32, std::vector<MenuEntry>> mMenu;
	bool mPrimaryMenu{ false };

	void announce();
	void update( const BMessage& message );
	bool updateBitmap( const void* data, ssize_t length );
	void updateMenu( const BMessage& menu );
	void closeMenu();
	bool openMenu( BPoint point );
	void addMenuItems( TrayPopup& popup, BMenu& menu, uint32 parent, const BMessenger& self );
};

EEPPDeskbarTrayViewV2::EEPPDeskbarTrayViewV2( const entry_ref& ref, const BPath& alias,
											  BMessenger endpoint, int32 size ) :
	BView( BRect( 0, 0, size - 1, size - 1 ), ref.name, B_FOLLOW_NONE, B_WILL_DRAW ),
	mApp( endpoint ),
	mAlias( alias ) {}

EEPPDeskbarTrayViewV2::EEPPDeskbarTrayViewV2( BMessage* archive ) : BView( archive ) {
	archive->FindMessenger( "endpoint", &mApp );
	if ( const auto* alias = archive->GetString( "alias", nullptr ) )
		mAlias.SetTo( alias );
}

BArchivable* EEPPDeskbarTrayViewV2::Instantiate( BMessage* archive ) {
	if ( validate_instantiation( archive, "EEPPDeskbarTrayViewV2" ) )
		return new EEPPDeskbarTrayViewV2( archive );
	return nullptr;
}

status_t EEPPDeskbarTrayViewV2::Archive( BMessage* archive, bool deep ) const {
	status_t result = BView::Archive( archive, deep );
	if ( result == B_OK )
		result = archive->AddString( "class", "EEPPDeskbarTrayViewV2" );
	if ( result == B_OK )
		result = archive->AddMessenger( "endpoint", mApp );
	if ( result == B_OK )
		result = archive->AddString( "alias", mAlias.Path() );
	return result;
}

void EEPPDeskbarTrayViewV2::announce() {
	BMessage message( Deskbar::Attached );
	message.AddInt32( "size", Bounds().IntegerHeight() + 1 );
	mApp.SendMessage( &message, BMessenger( this ), 0 );
}

void EEPPDeskbarTrayViewV2::AttachedToWindow() {
	BView::AttachedToWindow();
	SetViewColor( B_TRANSPARENT_COLOR );
	SetDrawingMode( B_OP_ALPHA );
	SetBlendingMode( B_PIXEL_ALPHA, B_ALPHA_COMPOSITE );
	announce();
	mTimer =
		std::make_unique<BMessageRunner>( BMessenger( this ), BMessage( Deskbar::Tick ), 1000000 );
}

void EEPPDeskbarTrayViewV2::DetachedFromWindow() {
	closeMenu();
	mTimer.reset();
	if ( !mApp.IsValid() )
		Deskbar::cleanAlias( mAlias );
	BMessage message( Deskbar::Detached );
	mApp.SendMessage( &message, BMessenger( this ), 0 );
	BView::DetachedFromWindow();
}

void EEPPDeskbarTrayViewV2::Draw( BRect ) {
	if ( mBitmap )
		DrawBitmap( mBitmap.get(), Bounds().LeftTop() );
}

void EEPPDeskbarTrayViewV2::update( const BMessage& message ) {
	const void* data;
	ssize_t length;
	if ( message.FindData( "pixels", B_RAW_TYPE, &data, &length ) == B_OK ) {
		BMessage status( Deskbar::BitmapStatus );
		status.AddBool( "ready", updateBitmap( data, length ) );
		mApp.SendMessage( &status, BMessenger( this ), 0 );
	}
	const auto* tooltip = message.GetString( "tooltip", "" );
	SetToolTip( *tooltip ? tooltip : nullptr );
	mPrimaryMenu = message.GetBool( "primaryMenu", false );
	BMessage menu;
	// A missing menu is a partial update. An empty menu explicitly clears it.
	if ( message.FindMessage( "menu", &menu ) == B_OK )
		updateMenu( menu );
}

bool EEPPDeskbarTrayViewV2::updateBitmap( const void* data, ssize_t length ) {
	const int32 size = Bounds().IntegerHeight() + 1;
	if ( size <= 0 || size > Deskbar::MaxIconSize || length != size * size * 4 )
		return false;
	if ( !mBitmap ) {
		auto bitmap = std::make_unique<BBitmap>( Bounds(), B_RGBA32 );
		if ( bitmap->InitCheck() != B_OK )
			return false;
		mBitmap = std::move( bitmap );
	}
	const auto* rgba = static_cast<const uint8*>( data );
	for ( int32 y = 0; y < size; ++y ) {
		auto* bgra = static_cast<uint8*>( mBitmap->Bits() ) + y * mBitmap->BytesPerRow();
		for ( int32 x = 0; x < size; ++x, rgba += 4, bgra += 4 ) {
			bgra[0] = rgba[2];
			bgra[1] = rgba[1];
			bgra[2] = rgba[0];
			bgra[3] = rgba[3];
		}
	}
	Invalidate();
	return true;
}

void EEPPDeskbarTrayViewV2::updateMenu( const BMessage& menu ) {
	closeMenu();
	mMenu.clear();
	// Index the menu once so opening a submenu only visits its own children.
	BMessage entry;
	for ( int32 index = 0; menu.FindMessage( "item", index, &entry ) == B_OK; ++index ) {
		const uint32 id = entry.GetUInt32( "id", 0 );
		const int32 type = entry.GetInt32( "type", -1 );
		if ( id == 0 || type < 0 || type > static_cast<int32>( Deskbar::Item::SubMenu ) )
			continue;
		mMenu[entry.GetUInt32( "parent", 0 )].push_back(
			{ entry.GetString( "label", "" ), id, static_cast<Deskbar::Item>( type ),
			  entry.GetBool( "enabled", true ), entry.GetBool( "checked", false ) } );
	}
}

void EEPPDeskbarTrayViewV2::closeMenu() {
	if ( mPopup )
		mPopup->close();
	mPopup.reset();
}

void EEPPDeskbarTrayViewV2::addMenuItems( TrayPopup& popup, BMenu& menu, uint32 parent,
										  const BMessenger& self ) {
	const auto children = mMenu.find( parent );
	if ( children == mMenu.end() )
		return;
	using Deskbar::Item;
	for ( const auto& entry : children->second ) {
		if ( entry.type == Item::Separator ) {
			menu.AddSeparatorItem();
			continue;
		}
		if ( entry.type == Item::SubMenu ) {
			auto sub = std::make_unique<BMenu>( entry.label.c_str() );
			sub->SetEnabled( entry.enabled );
			popup.watch( *sub );
			addMenuItems( popup, *sub, entry.id, self );
			if ( menu.AddItem( sub.get() ) )
				sub.release();
			continue;
		}
		auto* action = new BMessage( Deskbar::Action );
		action->AddUInt32( "id", entry.id );
		auto item = std::make_unique<BMenuItem>( entry.label.c_str(), action );
		item->SetEnabled( entry.enabled );
		if ( entry.type == Item::CheckBox || entry.type == Item::Radio )
			item->SetMarked( entry.checked );
		item->SetTarget( self );
		item->SetTimeout( 0 );
		if ( menu.AddItem( item.get() ) )
			item.release();
	}
}

bool EEPPDeskbarTrayViewV2::openMenu( BPoint point ) {
	if ( mMenu.empty() )
		return false;
	closeMenu();
	auto state = std::make_shared<PopupState>();
	auto menu = std::make_unique<TrayPopup>( state );
	addMenuItems( *menu, *menu, 0, BMessenger( this ) );
	if ( menu->CountItems() == 0 )
		return false;
	mPopup = std::move( state );
	menu.release()->Go( point, true, false, true );
	return true;
}

void EEPPDeskbarTrayViewV2::MouseDown( BPoint point ) {
	if ( !mBitmap )
		return;
	const auto* mouse = Window()->CurrentMessage();
	const uint32 buttons = mouse->GetInt32( "buttons", 0 );
	const BPoint screen = ConvertToScreen( point );
	Deskbar::Button button;
	if ( buttons & B_SECONDARY_MOUSE_BUTTON ) {
		if ( openMenu( screen ) )
			return;
		button = Deskbar::Button::Context;
	} else if ( buttons & B_TERTIARY_MOUSE_BUTTON ) {
		button = Deskbar::Button::Secondary;
	} else if ( buttons & B_PRIMARY_MOUSE_BUTTON ) {
		if ( mPrimaryMenu && openMenu( screen ) )
			return;
		button = mouse->GetInt32( "clicks", 1 ) == 2 ? Deskbar::Button::Double
													 : Deskbar::Button::Primary;
	} else {
		return;
	}
	BMessage message( Deskbar::Click );
	message.AddInt32( "button", static_cast<int32>( button ) );
	message.AddInt32( "x", screen.x );
	message.AddInt32( "y", screen.y );
	mApp.SendMessage( &message, BMessenger( this ), 0 );
}

void EEPPDeskbarTrayViewV2::MessageReceived( BMessage* message ) {
	switch ( message->what ) {
		case Deskbar::Presentation:
			if ( message->ReturnAddress() == mApp )
				update( *message );
			break;
		case Deskbar::Action:
			if ( !message->IsSourceRemote() ) {
				BMessage action( Deskbar::Action );
				action.AddUInt32( "id", message->GetUInt32( "id", 0 ) );
				mApp.SendMessage( &action, BMessenger( this ), 0 );
			}
			break;
		case Deskbar::Tick:
			if ( !mApp.IsValid() ) {
				closeMenu();
				// Queue removal to Deskbar. Removing this view inside its own callback
				// would invalidate the current handler.
				Deskbar::remove( BMessenger( Deskbar::Signature ), Name(), 0 );
			} else if ( !mBitmap ) {
				announce();
			}
			break;
		default:
			BView::MessageReceived( message );
			break;
	}
}

extern "C" _EXPORT BView* instantiate_deskbar_entry( image_id, const entry_ref* ref, float maxWidth,
													 float maxHeight ) {
	BPath alias;
	BEntry entry( ref );
	BPath endpoint;
	if ( entry.GetPath( &alias ) != B_OK || alias.GetParent( &endpoint ) != B_OK ||
		 endpoint.Append( Deskbar::EndpointFile ) != B_OK )
		return nullptr;
	BFile file( endpoint.Path(), B_READ_ONLY );
	BMessage config;
	BMessenger app;
	if ( file.InitCheck() != B_OK || config.Unflatten( &file ) != B_OK ||
		 config.FindMessenger( "application", &app ) != B_OK )
		return nullptr;
	if ( !app.IsValid() ) {
		Deskbar::cleanAlias( alias );
		return nullptr;
	}

	const int32 size =
		std::clamp<int32>( std::floor( std::min( maxWidth, maxHeight ) ), 1, Deskbar::MaxIconSize );
	return new EEPPDeskbarTrayViewV2( *ref, alias, app, size );
}
