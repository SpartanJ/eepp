#include <eepp/config.hpp>

#if EE_PLATFORM == EE_PLATFORM_WIN

#include "win32session.hpp"

#include "../../trayimage.hpp"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// After windows.h, which they depend on.
#include <shellapi.h>
#include <windowsx.h>

namespace EE::System::SystemTray::Private {

namespace {

constexpr UINT WM_TRAY_CALLBACK = WM_APP + 1;
constexpr UINT WM_TRAY_COMMANDS = WM_APP + 2;
constexpr UINT_PTR RetryTimer = 1;
constexpr UINT RetryInterval = 2000;
constexpr int MaxRetries = 30;
constexpr wchar_t WindowClass[] = L"eeppSystemTrayWindow";

constexpr TrayCapabilities Capabilities = TrayCapability::Activation | TrayCapability::DoubleClick |
										  TrayCapability::SecondaryActivation |
										  TrayCapability::ToolTip | TrayCapability::ContextMenu;

std::wstring wide( const std::string& text ) {
	if ( text.empty() )
		return {};
	const int length =
		MultiByteToWideChar( CP_UTF8, 0, text.data(), static_cast<int>( text.size() ), nullptr, 0 );
	std::wstring result( length, L'\0' );
	MultiByteToWideChar( CP_UTF8, 0, text.data(), static_cast<int>( text.size() ), result.data(),
						 length );
	return result;
}

/** Copies text into a fixed native buffer without splitting a surrogate pair. */
template <size_t N> void copyTruncated( wchar_t ( &target )[N], const std::wstring& text ) {
	size_t length = std::min( text.size(), N - 1 );
	if ( length < text.size() && length > 0 && IS_HIGH_SURROGATE( text[length - 1] ) )
		--length;
	std::copy_n( text.data(), length, target );
	target[length] = L'\0';
}

/** Menu labels mark mnemonics with '&'; TrayMenu labels are plain text. */
std::wstring menuLabel( const std::string& label ) {
	std::wstring result;
	for ( wchar_t c : wide( label ) ) {
		if ( c == L'&' )
			result += L'&';
		result += c;
	}
	return result;
}

HICON createIcon( const ImageData& image ) {
	if ( image.rgba.empty() )
		return nullptr;
	BITMAPV5HEADER header{};
	header.bV5Size = sizeof( header );
	header.bV5Width = static_cast<LONG>( image.width );
	header.bV5Height = -static_cast<LONG>( image.height );
	header.bV5Planes = 1;
	header.bV5BitCount = 32;
	header.bV5Compression = BI_BITFIELDS;
	header.bV5RedMask = 0x00FF0000;
	header.bV5GreenMask = 0x0000FF00;
	header.bV5BlueMask = 0x000000FF;
	header.bV5AlphaMask = 0xFF000000;
	void* bits = nullptr;
	HDC screen = GetDC( nullptr );
	HBITMAP color = CreateDIBSection( screen, reinterpret_cast<BITMAPINFO*>( &header ),
									  DIB_RGB_COLORS, &bits, nullptr, 0 );
	ReleaseDC( nullptr, screen );
	if ( !color )
		return nullptr;
	// Icon color bitmaps carry straight (not premultiplied) alpha, in BGRA order.
	auto* bgra = static_cast<Uint8*>( bits );
	for ( size_t i = 0; i < image.rgba.size(); i += 4 ) {
		bgra[i] = image.rgba[i + 2];
		bgra[i + 1] = image.rgba[i + 1];
		bgra[i + 2] = image.rgba[i];
		bgra[i + 3] = image.rgba[i + 3];
	}
	HBITMAP mask = CreateBitmap( image.width, image.height, 1, 1, nullptr );
	ICONINFO info{ TRUE, 0, 0, mask, color };
	HICON icon = mask ? CreateIconIndirect( &info ) : nullptr;
	DeleteObject( color );
	if ( mask )
		DeleteObject( mask );
	return icon;
}

} // namespace

/** The message thread shared by every Win32Session. */
class Win32TrayThread {
  public:
	static std::shared_ptr<Win32TrayThread> acquire() {
		static std::mutex mutex;
		static std::weak_ptr<Win32TrayThread> instance;
		std::lock_guard lock( mutex );
		auto thread = instance.lock();
		if ( !thread ) {
			thread = std::make_shared<Win32TrayThread>();
			instance = thread;
		}
		return thread;
	}

	Win32TrayThread() {
		mThread = std::thread( [this] { run(); } );
		std::unique_lock lock( mMutex );
		mReady.wait( lock, [this] { return mStarted; } );
	}

	~Win32TrayThread() {
		post( { Command::Quit } );
		mThread.join();
	}

	Uint32 add( std::shared_ptr<IconLink> link, Uint64 epoch,
				std::shared_ptr<const IconSnapshot> snapshot ) {
		Uint32 key;
		{
			std::lock_guard lock( mMutex );
			// Native icon IDs are 16-bit in version 4 callbacks; wrap without reusing a live one.
			do {
				mNextKey = mNextKey >= 0xFFFF ? 1 : mNextKey + 1;
			} while ( std::find( mKeys.begin(), mKeys.end(), mNextKey ) != mKeys.end() );
			key = mNextKey;
			mKeys.push_back( key );
		}
		post( { Command::Add, key, epoch, std::move( link ), std::move( snapshot ) } );
		return key;
	}

	void update( Uint32 key, std::shared_ptr<const IconSnapshot> snapshot ) {
		post( { Command::Update, key, 0, nullptr, std::move( snapshot ) } );
	}

	void remove( Uint32 key ) {
		{
			std::lock_guard lock( mMutex );
			std::erase( mKeys, key );
		}
		post( { Command::Remove, key } );
	}

  private:
	struct Command {
		enum Kind : Uint8 { Add, Update, Remove, Quit } kind;
		Uint32 key{ 0 };
		Uint64 epoch{ 0 };
		std::shared_ptr<IconLink> link;
		std::shared_ptr<const IconSnapshot> snapshot;
	};

	struct Icon {
		std::shared_ptr<IconLink> link;
		std::shared_ptr<const IconSnapshot> snapshot;
		Uint64 epoch{ 0 };
		HICON handle{ nullptr };
		/** Image set the handle was created from, to recreate it only when it changes. */
		const void* source{ nullptr };
		Uint32 key{ 0 };
		bool added{ false };
	};

	void post( Command command ) {
		{
			std::lock_guard lock( mMutex );
			mCommands.push_back( std::move( command ) );
			if ( mWindow )
				PostMessageW( mWindow, WM_TRAY_COMMANDS, 0, 0 );
		}
		// Without a window, the thread waits for commands on the condition instead.
		mReady.notify_all();
	}

	void run();

	static LRESULT CALLBACK windowProc( HWND window, UINT message, WPARAM wParam, LPARAM lParam );

	LRESULT handle( UINT message, WPARAM wParam, LPARAM lParam );

	void processCommands();

	Icon* find( Uint32 key );

	NOTIFYICONDATAW data( Icon& icon, UINT flags );

	void refreshHandle( Icon& icon, bool force = false );

	void addIcon( Icon& icon );

	void removeIcon( Icon& icon );

	void report( const Icon& icon, TrayState state, TrayDiagnostic diagnostic = {} );

	void callback( Icon& icon, UINT event, int x, int y );

	void showMenu( const Icon& icon, int x, int y );

	std::mutex mMutex;
	std::condition_variable mReady;
	std::deque<Command> mCommands;
	std::vector<Uint32> mKeys;
	std::vector<Icon> mIcons;
	std::thread mThread;
	HWND mWindow{ nullptr };
	UINT mTaskbarCreated{ 0 };
	Uint32 mNextKey{ 0 };
	int mRetries{ 0 };
	bool mStarted{ false };
	bool mTracking{ false };
	/** The icon whose menu is tracked. */
	Uint32 mTrackedKey{ 0 };
};

void Win32TrayThread::run() {
	HINSTANCE instance = GetModuleHandleW( nullptr );
	WNDCLASSEXW windowClass{};
	windowClass.cbSize = sizeof( windowClass );
	windowClass.lpfnWndProc = windowProc;
	windowClass.hInstance = instance;
	windowClass.lpszClassName = WindowClass;
	// Registration fails harmlessly when a previous thread already registered the class.
	RegisterClassExW( &windowClass );
	mTaskbarCreated = RegisterWindowMessageW( L"TaskbarCreated" );
	// A hidden top-level window: message-only windows miss the TaskbarCreated broadcast.
	HWND window = CreateWindowExW( 0, WindowClass, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
								   instance, this );
	if ( window )
		ChangeWindowMessageFilterEx( window, mTaskbarCreated, MSGFLT_ALLOW, nullptr );
	{
		std::lock_guard lock( mMutex );
		mWindow = window;
		mStarted = true;
		// Commands posted before the window existed.
		if ( window && !mCommands.empty() )
			PostMessageW( window, WM_TRAY_COMMANDS, 0, 0 );
	}
	mReady.notify_all();
	if ( !window ) {
		// Report every icon as failed until the sessions end.
		for ( ;; ) {
			std::unique_lock lock( mMutex );
			mReady.wait( lock, [this] { return !mCommands.empty(); } );
			auto command = std::move( mCommands.front() );
			mCommands.pop_front();
			lock.unlock();
			if ( command.kind == Command::Quit )
				return;
			if ( command.kind == Command::Add ) {
				command.link->status( command.epoch, TrayBackend::Win32, TrayState::Error, 0,
									  { TrayErrorCode::RegistrationFailed,
										"Could not create the notification area window" } );
			}
		}
	}
	MSG message;
	while ( GetMessageW( &message, nullptr, 0, 0 ) > 0 ) {
		TranslateMessage( &message );
		DispatchMessageW( &message );
	}
	for ( auto& icon : mIcons )
		removeIcon( icon );
	mIcons.clear();
	DestroyWindow( window );
}

LRESULT CALLBACK Win32TrayThread::windowProc( HWND window, UINT message, WPARAM wParam,
											  LPARAM lParam ) {
	if ( message == WM_NCCREATE ) {
		auto* create = reinterpret_cast<CREATESTRUCTW*>( lParam );
		SetWindowLongPtrW( window, GWLP_USERDATA,
						   reinterpret_cast<LONG_PTR>( create->lpCreateParams ) );
	}
	auto* self = reinterpret_cast<Win32TrayThread*>( GetWindowLongPtrW( window, GWLP_USERDATA ) );
	if ( self && self->mWindow == window )
		return self->handle( message, wParam, lParam );
	return DefWindowProcW( window, message, wParam, lParam );
}

LRESULT Win32TrayThread::handle( UINT message, WPARAM wParam, LPARAM lParam ) {
	if ( message == WM_TRAY_COMMANDS ) {
		processCommands();
		return 0;
	}
	if ( message == WM_TRAY_CALLBACK ) {
		// Version 4: the event and icon ID are in lParam, the anchor coordinates in wParam.
		if ( auto* icon = find( HIWORD( lParam ) ) )
			callback( *icon, LOWORD( lParam ), GET_X_LPARAM( wParam ), GET_Y_LPARAM( wParam ) );
		return 0;
	}
	if ( message == mTaskbarCreated && mTaskbarCreated ) {
		// Explorer restarted and forgot every icon.
		for ( auto& icon : mIcons ) {
			icon.added = false;
			addIcon( icon );
		}
		return 0;
	}
	switch ( message ) {
		case WM_TIMER: {
			if ( wParam != RetryTimer )
				break;
			bool pending = false;
			for ( auto& icon : mIcons ) {
				if ( !icon.added ) {
					addIcon( icon );
					pending = pending || !icon.added;
				}
			}
			if ( !pending || ++mRetries >= MaxRetries ) {
				// TaskbarCreated still re-adds them when Explorer starts later.
				KillTimer( mWindow, RetryTimer );
				mRetries = 0;
			}
			return 0;
		}
		case WM_DISPLAYCHANGE:
		case WM_DPICHANGED:
		case WM_SETTINGCHANGE:
			// The small icon size can change with the display scale.
			for ( auto& icon : mIcons ) {
				refreshHandle( icon, true );
				if ( icon.added ) {
					auto notify = data( icon, NIF_ICON );
					Shell_NotifyIconW( NIM_MODIFY, &notify );
				}
			}
			break;
		default:
			break;
	}
	return DefWindowProcW( mWindow, message, wParam, lParam );
}

void Win32TrayThread::processCommands() {
	for ( ;; ) {
		Command command;
		{
			std::lock_guard lock( mMutex );
			if ( mCommands.empty() )
				return;
			command = std::move( mCommands.front() );
			mCommands.pop_front();
		}
		switch ( command.kind ) {
			case Command::Add: {
				auto& icon = mIcons.emplace_back();
				icon.link = std::move( command.link );
				icon.snapshot = std::move( command.snapshot );
				icon.epoch = command.epoch;
				icon.key = command.key;
				addIcon( icon );
				break;
			}
			case Command::Update: {
				auto* icon = find( command.key );
				if ( !icon )
					break;
				const bool imagesChanged = icon->snapshot->images != command.snapshot->images;
				icon->snapshot = std::move( command.snapshot );
				refreshHandle( *icon, imagesChanged );
				if ( !icon->added ) {
					addIcon( *icon );
				} else {
					auto notify = data( *icon, NIF_ICON | NIF_TIP | NIF_SHOWTIP );
					if ( !Shell_NotifyIconW( NIM_MODIFY, &notify ) ) {
						report( *icon, TrayState::Registered,
								{ TrayErrorCode::RegistrationFailed,
								  "Could not update the notification area icon" } );
					}
				}
				break;
			}
			case Command::Remove: {
				auto it = std::find_if( mIcons.begin(), mIcons.end(), [&]( const Icon& icon ) {
					return icon.key == command.key;
				} );
				if ( it != mIcons.end() ) {
					// Its open menu goes with it; another icon's stays.
					if ( mTracking && mTrackedKey == command.key )
						EndMenu();
					removeIcon( *it );
					mIcons.erase( it );
				}
				break;
			}
			case Command::Quit:
				// A tracked menu runs a modal loop: dismiss it so the quit message ends the loop.
				if ( mTracking )
					EndMenu();
				PostQuitMessage( 0 );
				return;
		}
	}
}

Win32TrayThread::Icon* Win32TrayThread::find( Uint32 key ) {
	for ( auto& icon : mIcons ) {
		if ( icon.key == key )
			return &icon;
	}
	return nullptr;
}

NOTIFYICONDATAW Win32TrayThread::data( Icon& icon, UINT flags ) {
	NOTIFYICONDATAW notify{};
	notify.cbSize = sizeof( notify );
	notify.hWnd = mWindow;
	notify.uID = icon.key;
	notify.uFlags = flags;
	notify.uCallbackMessage = WM_TRAY_CALLBACK;
	notify.hIcon = icon.handle;
	const auto& snapshot = *icon.snapshot;
	const auto& tip = !snapshot.toolTip.empty() ? snapshot.toolTip
					  : !snapshot.title.empty() ? snapshot.title
												: snapshot.id;
	copyTruncated( notify.szTip, wide( tip ) );
	return notify;
}

void Win32TrayThread::refreshHandle( Icon& icon, bool force ) {
	const void* source = icon.snapshot->images.get();
	if ( !force && icon.handle && source == icon.source )
		return;
	if ( icon.handle )
		DestroyIcon( icon.handle );
	const int width = GetSystemMetrics( SM_CXSMICON );
	const int height = GetSystemMetrics( SM_CYSMICON );
	icon.handle = createIcon( TrayImage::fit( *icon.snapshot, width, height ) );
	icon.source = source;
}

void Win32TrayThread::addIcon( Icon& icon ) {
	refreshHandle( icon );
	if ( !icon.handle ) {
		report( icon, TrayState::Error,
				{ TrayErrorCode::InvalidIcon, "The icon has no image for the notification area" } );
		return;
	}
	auto notify = data( icon, NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP );
	// A previous registration can survive a lost TaskbarCreated race: replace it.
	Shell_NotifyIconW( NIM_DELETE, &notify );
	if ( !Shell_NotifyIconW( NIM_ADD, &notify ) ) {
		report( icon, TrayState::Unavailable,
				{ TrayErrorCode::NoHost, "The Windows notification area is not available" } );
		if ( !mRetries )
			SetTimer( mWindow, RetryTimer, RetryInterval, nullptr );
		return;
	}
	notify.uVersion = NOTIFYICON_VERSION_4;
	if ( !Shell_NotifyIconW( NIM_SETVERSION, &notify ) ) {
		// The callback decoding requires version 4; never fall back to legacy messages.
		Shell_NotifyIconW( NIM_DELETE, &notify );
		report( icon, TrayState::Error,
				{ TrayErrorCode::RegistrationFailed,
				  "The notification area does not support version 4 icons" } );
		return;
	}
	icon.added = true;
	report( icon, TrayState::Registered );
}

void Win32TrayThread::removeIcon( Icon& icon ) {
	if ( icon.added ) {
		auto notify = data( icon, 0 );
		Shell_NotifyIconW( NIM_DELETE, &notify );
		icon.added = false;
	}
	if ( icon.handle ) {
		DestroyIcon( icon.handle );
		icon.handle = nullptr;
	}
}

void Win32TrayThread::report( const Icon& icon, TrayState state, TrayDiagnostic diagnostic ) {
	icon.link->status( icon.epoch, TrayBackend::Win32, state,
					   state == TrayState::Registered ? Capabilities : 0, std::move( diagnostic ) );
}

void Win32TrayThread::callback( Icon& icon, UINT event, int x, int y ) {
	TrayEvent trayEvent;
	trayEvent.position = { x, y };
	trayEvent.hasPosition = true;
	const bool hasMenu = icon.snapshot->menu != nullptr;
	switch ( event ) {
		case NIN_SELECT:
		case NIN_KEYSELECT:
			if ( icon.snapshot->interaction == TrayInteraction::Menu && hasMenu ) {
				showMenu( icon, x, y );
				return;
			}
			trayEvent.type = TrayEventType::Activate;
			break;
		case WM_LBUTTONDBLCLK:
			trayEvent.type = TrayEventType::DoubleClick;
			break;
		case WM_MBUTTONUP:
			trayEvent.type = TrayEventType::SecondaryActivate;
			break;
		case WM_CONTEXTMENU:
			if ( hasMenu ) {
				showMenu( icon, x, y );
				return;
			}
			trayEvent.type = TrayEventType::ContextMenu;
			break;
		default:
			return;
	}
	icon.link->event( icon.epoch, std::move( trayEvent ) );
}

void Win32TrayThread::showMenu( const Icon& icon, int x, int y ) {
	if ( mTracking )
		return;
	// Copies: commands processed by the modal menu loop can remove this icon.
	const auto menu = icon.snapshot->menu;
	const auto link = icon.link;
	const auto epoch = icon.epoch;
	std::vector<TrayMenuItemId> commands;
	auto build = [&]( auto& self, TrayMenuItemId parent ) -> HMENU {
		HMENU handle = CreatePopupMenu();
		if ( !handle )
			return nullptr;
		UINT position = 0;
		menu->forEachChild( parent, [&]( const MenuItemSnapshot& item ) {
			if ( !item.visible )
				return;
			MENUITEMINFOW info{};
			info.cbSize = sizeof( info );
			info.fMask = MIIM_FTYPE | MIIM_STATE;
			std::wstring label;
			if ( item.type == TrayMenuItemType::Separator ) {
				info.fType = MFT_SEPARATOR;
			} else {
				label = menuLabel( item.label );
				info.fMask |= MIIM_STRING;
				info.dwTypeData = label.data();
				info.fState = ( item.enabled ? MFS_ENABLED : MFS_DISABLED ) |
							  ( item.checked ? MFS_CHECKED : MFS_UNCHECKED );
				if ( item.type == TrayMenuItemType::Radio )
					info.fType = MFT_RADIOCHECK;
				if ( item.type == TrayMenuItemType::SubMenu ) {
					info.fMask |= MIIM_SUBMENU;
					info.hSubMenu = self( self, item.id );
				} else {
					commands.push_back( item.id );
					info.fMask |= MIIM_ID;
					info.wID = static_cast<UINT>( commands.size() );
				}
			}
			InsertMenuItemW( handle, position++, TRUE, &info );
		} );
		return handle;
	};
	HMENU handle = build( build, TrayMenu::Root );
	if ( !handle )
		return;
	// The notification area guidelines: foreground first, so the menu dismisses when the user
	// clicks elsewhere, and a WM_NULL afterwards.
	SetForegroundWindow( mWindow );
	const UINT alignment =
		GetSystemMetrics( SM_MENUDROPALIGNMENT ) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
	mTracking = true;
	mTrackedKey = icon.key;
	const int command = TrackPopupMenuEx(
		handle, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | alignment, x, y,
		mWindow, nullptr );
	mTracking = false;
	PostMessageW( mWindow, WM_NULL, 0, 0 );
	DestroyMenu( handle );
	if ( command > 0 && static_cast<size_t>( command ) <= commands.size() )
		link->menuAction( epoch, commands[command - 1] );
}

Win32Session::Win32Session( std::shared_ptr<IconLink> link, Uint64 epoch,
							std::shared_ptr<const IconSnapshot> snapshot ) :
	mThread( Win32TrayThread::acquire() ),
	mKey( mThread->add( std::move( link ), epoch, std::move( snapshot ) ) ) {}

Win32Session::~Win32Session() {
	mThread->remove( mKey );
}

void Win32Session::update( std::shared_ptr<const IconSnapshot> snapshot ) {
	mThread->update( mKey, std::move( snapshot ) );
}

} // namespace EE::System::SystemTray::Private

#endif
