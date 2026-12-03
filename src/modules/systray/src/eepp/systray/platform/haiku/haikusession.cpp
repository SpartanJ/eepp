#include <eepp/config.hpp>
#if EE_PLATFORM == EE_PLATFORM_HAIKU

#include "../../trayimage.hpp"
#include "deskbarprotocol.hpp"
#include "haikusession.hpp"
#include <Entry.h>
#include <File.h>
#include <FindDirectory.h>
#include <Looper.h>
#include <MessageRunner.h>
#include <Path.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace EE::System::SystemTray::Private {

struct HaikuSession::State {
	std::shared_ptr<IconLink> link;
	std::mutex mutex;
	std::shared_ptr<const IconSnapshot> snapshot;
	Uint64 epoch;
	std::atomic_bool stopped{ false };

	State( std::shared_ptr<IconLink> link, Uint64 epoch,
		   std::shared_ptr<const IconSnapshot> snapshot ) :
		link( std::move( link ) ), snapshot( std::move( snapshot ) ), epoch( epoch ) {}
};

class HaikuSession::Worker final : public BLooper {
  public:
	explicit Worker( std::shared_ptr<State> state );

	void MessageReceived( BMessage* message ) override;

  private:
	std::shared_ptr<State> mState;
	std::unique_ptr<BMessageRunner> mTimer;
	std::shared_ptr<const IconSnapshot> mPresented;
	BMessenger mDeskbar;
	BMessenger mView;
	BPath mAlias;
	entry_ref mRef;
	bigtime_t mRetryAt{ 0 };
	int32 mSize{ 0 };
	TrayErrorCode mDiagnostic{ TrayErrorCode::None };
	bool mRequested{ false };
	bool mBitmapReady{ false };

	bool createAlias();
	status_t hasItem( bool& exists ) const;
	void withdraw();
	void refresh();
	void present();
	void resetPresentation();
	void report( TrayState state, TrayErrorCode code = TrayErrorCode::None,
				 const char* reason = "" );
};

HaikuSession::Worker::Worker( std::shared_ptr<State> state ) :
	BLooper( "eepp Deskbar tray" ), mState( std::move( state ) ) {}

void HaikuSession::Worker::report( TrayState state, TrayErrorCode code, const char* reason ) {
	mDiagnostic = code;
	constexpr TrayCapabilities capabilities =
		TrayCapability::Activation | TrayCapability::DoubleClick |
		TrayCapability::SecondaryActivation | TrayCapability::ContextMenu | TrayCapability::ToolTip;
	mState->link->status( mState->epoch, TrayBackend::Haiku, state,
						  state == TrayState::Registered ? capabilities : 0, { code, reason } );
}

static bool findAddOn( const char* name, BPath& addOn ) {
	char path[B_PATH_NAME_LENGTH];
	// Shared builds put the add-on beside this module; static builds can ship it beside
	// the application. Also check Haiku's package library directories.
	if ( find_path( reinterpret_cast<const void*>( &findAddOn ), B_FIND_PATH_IMAGE_PATH, nullptr,
					path, sizeof( path ) ) == B_OK &&
		 BPath( path ).GetParent( &addOn ) == B_OK && addOn.Append( name ) == B_OK &&
		 access( addOn.Path(), R_OK ) == 0 )
		return true;
	char** paths;
	size_t count;
	if ( find_paths_etc( nullptr, B_FIND_PATH_LIB_DIRECTORY, name, B_FIND_PATH_EXISTING_ONLY,
						 &paths, &count ) != B_OK )
		return false;
	const bool found = count > 0 && addOn.SetTo( paths[0] ) == B_OK;
	free( paths );
	return found;
}

bool HaikuSession::Worker::createAlias() {
	BPath addOn;
#ifdef EE_DEBUG
	if ( !findAddOn( Deskbar::DebugAddOn, addOn ) )
#endif
		if ( !findAddOn( Deskbar::AddOn, addOn ) ) {
			if ( mDiagnostic != TrayErrorCode::RuntimeUnavailable )
				report( TrayState::Error, TrayErrorCode::RuntimeUnavailable,
						"The eepp Deskbar tray add-on was not found" );
			return false;
		}

	BPath temporary;
	if ( find_directory( B_SYSTEM_TEMP_DIRECTORY, &temporary ) == B_OK ) {
		char path[B_PATH_NAME_LENGTH];
		const int length =
			snprintf( path, sizeof( path ), "%s/%sXXXXXX", temporary.Path(), Deskbar::AliasPrefix );
		if ( length > 0 && size_t( length ) < sizeof( path ) && mkdtemp( path ) ) {
			// The alias leaf is the Deskbar item's identity. Each icon uses a distinct
			// alias of one add-on, so Deskbar never loads the application's executable.
			const char* name = strrchr( path, '/' ) + 1;
			BPath alias( path, name );
			BPath endpoint( path, Deskbar::EndpointFile );
			BMessage config;
			BFile file( endpoint.Path(), B_WRITE_ONLY | B_CREATE_FILE | B_FAIL_IF_EXISTS );
			if ( file.InitCheck() == B_OK &&
				 config.AddMessenger( "application", BMessenger( this ) ) == B_OK &&
				 config.Flatten( &file ) == B_OK && symlink( addOn.Path(), alias.Path() ) == 0 &&
				 BEntry( alias.Path() ).GetRef( &mRef ) == B_OK ) {
				mAlias = alias;
				return true;
			}
			Deskbar::cleanAlias( alias );
		}
	}
	if ( mDiagnostic != TrayErrorCode::RegistrationFailed )
		report( TrayState::Error, TrayErrorCode::RegistrationFailed,
				"Could not prepare the Deskbar tray add-on" );
	return false;
}

status_t HaikuSession::Worker::hasItem( bool& exists ) const {
	BMessage query( Deskbar::HasItem );
	query.AddString( "name", mRef.name );
	BMessage reply;
	const status_t status = mDeskbar.SendMessage( &query, &reply, Deskbar::MessengerTimeout,
												  Deskbar::MessengerTimeout );
	return status == B_OK ? reply.FindBool( "exists", &exists ) : status;
}

void HaikuSession::Worker::withdraw() {
	bool exists = false;
	if ( mRequested && mDeskbar.IsValid() ) {
		Deskbar::remove( mDeskbar, mRef.name, Deskbar::MessengerTimeout );
		// Deskbar needs the alias's containing directory to remove its saved entry.
		// Leave cleanup to the replicant if Deskbar is still handling the request.
		exists = true;
		hasItem( exists );
	}
	if ( !exists )
		Deskbar::cleanAlias( mAlias );
}

void HaikuSession::Worker::refresh() {
	if ( mView.IsValid() ) {
		present();
		return;
	}
	if ( mView.Team() >= 0 ) {
		mView = BMessenger();
		resetPresentation();
		mRequested = false;
		report( TrayState::Unavailable, TrayErrorCode::ConnectionFailed,
				"Lost the Deskbar tray item" );
	}
	if ( system_time() < mRetryAt )
		return;
	bool hasImages;
	{
		std::lock_guard lock( mState->mutex );
		hasImages = mState->snapshot->hasImages();
	}
	if ( !hasImages ) {
		if ( mDiagnostic != TrayErrorCode::InvalidIcon )
			report( TrayState::Unavailable, TrayErrorCode::InvalidIcon,
					"The Deskbar tray needs a raster icon" );
		return;
	}
	mRetryAt = system_time() + 1000000;

	mDeskbar = BMessenger( Deskbar::Signature );
	if ( !mDeskbar.IsValid() ) {
		if ( mDiagnostic != TrayErrorCode::NoHost )
			report( TrayState::Unavailable, TrayErrorCode::NoHost, "Deskbar is not running" );
		return;
	}
	if ( mAlias.InitCheck() != B_OK && !createAlias() )
		return;

	// Deskbar can restore the item itself during startup. Check for it before posting
	// another add request, including after an earlier add request timed out.
	bool exists;
	if ( hasItem( exists ) != B_OK ) {
		if ( mDiagnostic != TrayErrorCode::ConnectionFailed )
			report( TrayState::Unavailable, TrayErrorCode::ConnectionFailed,
					"Deskbar did not answer the tray item query" );
		return;
	}
	if ( exists ) {
		mRequested = true;
		return;
	}

	BMessage add( Deskbar::AddItem );
	add.AddRef( "addon", &mRef );
	BMessage reply;
	mRequested = true;
	if ( mDeskbar.SendMessage( &add, &reply, Deskbar::MessengerTimeout,
							   Deskbar::MessengerTimeout ) != B_OK ||
		 reply.HasInt32( "error" ) ) {
		if ( mDiagnostic != TrayErrorCode::RegistrationFailed )
			report( TrayState::Unavailable, TrayErrorCode::RegistrationFailed,
					"Deskbar could not add the tray item" );
	}
}

void HaikuSession::Worker::present() {
	std::shared_ptr<const IconSnapshot> snapshot;
	{
		std::lock_guard lock( mState->mutex );
		snapshot = mState->snapshot;
	}
	if ( snapshot == mPresented && mBitmapReady )
		return;
	BMessage presentation( Deskbar::Presentation );
	// Keep sending pixels until the view confirms that it has a usable bitmap.
	if ( !mBitmapReady || snapshot->images != mPresented->images ) {
		const auto image = TrayImage::fit( *snapshot, mSize, mSize );
		if ( presentation.AddData( "pixels", B_RAW_TYPE, image.rgba.data(), image.rgba.size(),
								   false ) != B_OK )
			return;
	}
	const auto& tooltip = snapshot->toolTip.empty() ? snapshot->title : snapshot->toolTip;
	presentation.AddString( "tooltip", tooltip.c_str() );
	presentation.AddBool( "primaryMenu", snapshot->interaction == TrayInteraction::Menu );
	if ( !mPresented || snapshot->menu != mPresented->menu ) {
		BMessage menu;
		using Deskbar::Item;
		const auto* menuSnapshot = snapshot->menu.get();
		const size_t count = menuSnapshot ? menuSnapshot->items.size() : 0;
		for ( size_t i = 0; i < count; ++i ) {
			const auto& item = menuSnapshot->items[i];
			if ( !item.visible )
				continue;
			Item type;
			switch ( item.type ) {
				case TrayMenuItemType::Separator:
					type = Item::Separator;
					break;
				case TrayMenuItemType::CheckBox:
					type = Item::CheckBox;
					break;
				case TrayMenuItemType::Radio:
					type = Item::Radio;
					break;
				case TrayMenuItemType::SubMenu:
					type = Item::SubMenu;
					break;
				default:
					type = Item::Action;
					break;
			}
			BMessage entry;
			entry.AddString( "label", item.label.c_str() );
			entry.AddUInt32( "id", item.id );
			entry.AddUInt32( "parent", item.parent );
			entry.AddInt32( "type", static_cast<int32>( type ) );
			entry.AddBool( "enabled", item.enabled );
			entry.AddBool( "checked", item.checked );
			menu.AddMessage( "item", &entry );
		}
		presentation.AddMessage( "menu", &menu );
	}
	if ( mView.SendMessage( &presentation, BMessenger( this ), 0 ) != B_OK )
		return;
	mPresented = std::move( snapshot );
}

void HaikuSession::Worker::resetPresentation() {
	mPresented.reset();
	mBitmapReady = false;
}

void HaikuSession::Worker::MessageReceived( BMessage* message ) {
	if ( mState->stopped ) {
		withdraw();
		Quit();
		return;
	}
	switch ( message->what ) {
		case Deskbar::Tick:
		case Deskbar::Update:
			if ( !mTimer ) {
				mTimer = std::make_unique<BMessageRunner>( BMessenger( this ),
														   BMessage( Deskbar::Tick ), 500000 );
				if ( mTimer->InitCheck() != B_OK ) {
					report( TrayState::Error, TrayErrorCode::RuntimeUnavailable,
							"Could not monitor the Deskbar tray item" );
					Quit();
					return;
				}
			}
			refresh();
			break;
		case Deskbar::Attached: {
			const auto view = message->ReturnAddress();
			if ( !mRequested || view.Team() != mDeskbar.Team() || !view.IsValid() || view == mView )
				break;
			mView = view;
			mSize = std::clamp( message->GetInt32( "size", 16 ), 1, Deskbar::MaxIconSize );
			resetPresentation();
			present();
			break;
		}
		case Deskbar::Detached:
			if ( message->ReturnAddress() == mView ) {
				mView = BMessenger();
				resetPresentation();
				mRequested = false;
				report( TrayState::Unavailable, TrayErrorCode::ConnectionFailed,
						"Deskbar removed the tray item" );
			}
			break;
		case Deskbar::BitmapStatus: {
			if ( !mPresented || message->ReturnAddress() != mView )
				break;
			const bool ready = message->GetBool( "ready", false );
			if ( ready && !mBitmapReady )
				report( TrayState::Registered );
			else if ( !ready && mDiagnostic != TrayErrorCode::RegistrationFailed )
				report( TrayState::Unavailable, TrayErrorCode::RegistrationFailed,
						"Deskbar could not initialize the tray bitmap" );
			mBitmapReady = ready;
			break;
		}
		case Deskbar::Click: {
			if ( !mBitmapReady || message->ReturnAddress() != mView )
				break;
			TrayEvent event;
			event.hasPosition = true;
			event.position = { message->GetInt32( "x", 0 ), message->GetInt32( "y", 0 ) };
			switch ( static_cast<Deskbar::Button>( message->GetInt32( "button", -1 ) ) ) {
				case Deskbar::Button::Primary:
					event.type = TrayEventType::Activate;
					break;
				case Deskbar::Button::Secondary:
					event.type = TrayEventType::SecondaryActivate;
					break;
				case Deskbar::Button::Context:
					event.type = TrayEventType::ContextMenu;
					break;
				case Deskbar::Button::Double:
					event.type = TrayEventType::DoubleClick;
					break;
				default:
					return;
			}
			mState->link->event( mState->epoch, std::move( event ) );
			break;
		}
		case Deskbar::Action:
			if ( mBitmapReady && message->ReturnAddress() == mView )
				mState->link->menuAction( mState->epoch, message->GetUInt32( "id", 0 ) );
			break;
		default:
			BLooper::MessageReceived( message );
			break;
	}
}

HaikuSession::HaikuSession( std::shared_ptr<IconLink> link, Uint64 epoch,
							std::shared_ptr<const IconSnapshot> snapshot ) :
	mState( std::make_shared<State>( std::move( link ), epoch, std::move( snapshot ) ) ) {
	auto* worker = new Worker( mState );
	mWorker = BMessenger( worker );
	if ( !mWorker.IsValid() || worker->Run() < B_OK ) {
		delete worker;
		mState->link->status(
			epoch, TrayBackend::Haiku, TrayState::Error, {},
			{ TrayErrorCode::RuntimeUnavailable, "Could not start the Deskbar tray worker" } );
		return;
	}
	wake();
}

HaikuSession::~HaikuSession() {
	mState->stopped = true;
	wake();
}

void HaikuSession::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	{
		std::lock_guard lock( mState->mutex );
		mState->snapshot = std::move( snapshot );
	}
	wake();
}

void HaikuSession::wake() {
	BMessage message( Deskbar::Update );
	mWorker.SendMessage( &message, static_cast<BHandler*>( nullptr ), 0 );
}

} // namespace EE::System::SystemTray::Private

#endif
