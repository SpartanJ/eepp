#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <eepp/system/log.hpp>
#include <eepp/system/scopedop.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/terminal/private/kittyuiscale.hpp>
#include <eepp/window/terminal/terminalruntime.hpp>
#include <eepp/window/window.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#if defined( EE_PLATFORM_POSIX )
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#if EE_PLATFORM == EE_PLATFORM_MACOS
#include <sys/stat.h>
#include <sys/sysctl.h>
#endif
#elif EE_PLATFORM == EE_PLATFORM_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace EE { namespace Window {

using namespace EE::System;

using Private::KittyUIScale;

static constexpr auto DensityProbeTimeout = std::chrono::milliseconds( 150 );

struct TerminalRuntime::State {
	std::mutex densityMutex;
	std::condition_variable densityCondition;
	std::chrono::steady_clock::time_point densityDeadline;
	std::atomic<Float> density{ 1.f };
	bool densityProbeComplete{ false };
	bool densityQueryAnswered{ false };
	bool graphicsProbed{ false };
#if defined( EE_PLATFORM_POSIX )
	termios termiosState{};
	bool hasTermios{ false };
#elif EE_PLATFORM == EE_PLATFORM_WIN
	HANDLE input{ INVALID_HANDLE_VALUE };
	HANDLE output{ INVALID_HANDLE_VALUE };
	DWORD inputMode{ 0 };
	DWORD outputMode{ 0 };
	bool hasInputMode{ false };
	bool hasOutputMode{ false };
#endif
};

TerminalRuntime& TerminalRuntime::instance() {
	static TerminalRuntime runtime;
	return runtime;
}

TerminalRuntime::~TerminalRuntime() {
	shutdown();
}

#if EE_PLATFORM == EE_PLATFORM_MACOS
static int openControllingTerminalDevice() {
	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
	kinfo_proc info{};
	size_t size = sizeof( info );
	if ( sysctl( mib, 4, &info, &size, nullptr, 0 ) != 0 || info.kp_eproc.e_tdev == NODEV )
		return -1;
	const char* name = devname( info.kp_eproc.e_tdev, S_IFCHR );
	if ( !name )
		return -1;
	return ::open( ( std::string( "/dev/" ) + name ).c_str(), O_RDWR | O_CLOEXEC );
}
#endif

#if defined( EE_PLATFORM_POSIX )
bool TerminalRuntime::prepare() {
	if ( mState )
		return true;
	mFd = ::open( "/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY );
	if ( mFd < 0 ) {
		Log::error( "Terminal runtime could not open /dev/tty" );
		return false;
	}
#if EE_PLATFORM == EE_PLATFORM_MACOS
	// macOS poll() rejects /dev/tty (POLLNVAL) instead of waiting, which left readInput() spinning
	// without ever reading input, and ttyname() reports /dev/tty itself. Open the controlling
	// terminal's own device instead, as the kernel reports it; that one polls normally.
	if ( const int deviceFd = openControllingTerminalDevice(); deviceFd >= 0 ) {
		::close( mFd );
		mFd = deviceFd;
	}
#endif
	mState = new State;
	return true;
}
#endif

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
static std::optional<Float> readGraphicsProbeReply( int fd ) {
	constexpr std::string_view prefix = "\033_G";
	const auto deadline = std::chrono::steady_clock::now() + DensityProbeTimeout;
	char reply[128];
	size_t size = 0;
	while ( size < sizeof( reply ) ) {
		const auto remaining = deadline - std::chrono::steady_clock::now();
		if ( remaining <= std::chrono::steady_clock::duration::zero() )
			break;
		pollfd descriptor{ fd, POLLIN, 0 };
		const auto timeout = std::chrono::ceil<std::chrono::milliseconds>( remaining ).count();
		const int ready = ::poll( &descriptor, 1, static_cast<int>( timeout ) );
		if ( ready < 0 && errno == EINTR )
			continue;
		if ( ready <= 0 || !( descriptor.revents & POLLIN ) )
			break;
		const ssize_t count = ::read( fd, reply + size, 1 );
		if ( count < 0 && ( errno == EINTR || errno == EAGAIN ) )
			continue;
		if ( count != 1 )
			break;
		const std::string_view received( reply, ++size );
		if ( size <= prefix.size() && !prefix.starts_with( received ) )
			break;
		if ( received.ends_with( "\033\\" ) ) {
			const auto body = received.substr( 2, size - 4 );
			return body.ends_with( ";OK" ) ? KittyUIScale::parseReply( body ) : std::nullopt;
		}
	}
	return std::nullopt;
}

bool TerminalRuntime::canProbeGraphicsSupport() {
	const pid_t session = getsid( 0 );
	return session >= 0 && tcgetsid( STDIN_FILENO ) == session &&
		   tcgetsid( STDOUT_FILENO ) == session && tcgetpgrp( STDIN_FILENO ) == getpgrp();
}

bool TerminalRuntime::probeGraphicsSupport() {
	const int fd = ::open( "/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY | O_NONBLOCK );
	if ( fd < 0 )
		return false;
	ScopedOp closeTerminal( nullptr, [fd] { ::close( fd ); } );
	termios original{};
	if ( tcgetpgrp( fd ) != getpgrp() || tcgetattr( fd, &original ) != 0 )
		return false;

	std::optional<Float> density;
	{
		termios raw = original;
		cfmakeraw( &raw );
		if ( tcsetattr( fd, TCSANOW, &raw ) != 0 )
			return false;
		ScopedOp restoreTerminal( nullptr, [&] {
			while ( tcsetattr( fd, TCSANOW, &original ) != 0 && errno == EINTR ) {
			}
		} );
		// Leave any input already queued for the shell untouched. A single query also avoids
		// leaving a Device Attributes reply pending if we accept the graphics reply immediately.
		pollfd descriptor{ fd, POLLIN, 0 };
		const auto query = KittyUIScale::Query;
		if ( ::poll( &descriptor, 1, 0 ) == 0 &&
			 ::write( fd, query.data(), query.size() ) == static_cast<ssize_t>( query.size() ) )
			density = readGraphicsProbeReply( fd );
	}

	if ( !density || !prepare() )
		return false;
	mState->graphicsProbed = true;
	if ( *density > 0.f )
		mState->density.store( *density, std::memory_order_relaxed );
	return true;
}
#else
bool TerminalRuntime::canProbeGraphicsSupport() {
	return false;
}

bool TerminalRuntime::probeGraphicsSupport() {
	return false;
}
#endif

bool TerminalRuntime::initialize() {
#if defined( EE_PLATFORM_POSIX )
	if ( !prepare() )
		return false;
	if ( mState->hasTermios )
		return true;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_BSD
	// Window and GL setup can take long enough for the shell to reclaim the terminal.
	if ( mState->graphicsProbed && tcgetpgrp( mFd ) != getpgrp() ) {
		shutdown();
		return false;
	}
#endif
	if ( tcgetattr( mFd, &mState->termiosState ) != 0 ) {
		shutdown();
		return false;
	}
	termios raw = mState->termiosState;
	cfmakeraw( &raw );
	if ( tcsetattr( mFd, TCSAFLUSH, &raw ) != 0 ) {
		shutdown();
		return false;
	}
	mState->hasTermios = true;
	static constexpr char enter[] = "\033[?1049h\033[?25l\033[>31u\033[?1003h\033[?1006h"
									"\033[?1016h\033[?1004h\033[H";
	if ( write( enter, sizeof( enter ) - 1 ) )
		return true;
	shutdown();
	return false;
#elif EE_PLATFORM == EE_PLATFORM_WIN
	if ( mState )
		return true;
	mState = new State;
	mState->input = GetStdHandle( STD_INPUT_HANDLE );
	mState->output = GetStdHandle( STD_OUTPUT_HANDLE );
	if ( !mState->input || mState->input == INVALID_HANDLE_VALUE || !mState->output ||
		 mState->output == INVALID_HANDLE_VALUE ) {
		Log::error( "Terminal runtime could not open the Windows standard handles" );
		delete mState;
		mState = nullptr;
		return false;
	}
	mState->hasInputMode = GetConsoleMode( mState->input, &mState->inputMode );
	mState->hasOutputMode = GetConsoleMode( mState->output, &mState->outputMode );
	if ( mState->hasInputMode ) {
		const DWORD mode = ( mState->inputMode | ENABLE_VIRTUAL_TERMINAL_INPUT ) &
						   ~( ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT | ENABLE_PROCESSED_INPUT );
		SetConsoleMode( mState->input, mode );
	}
	if ( mState->hasOutputMode ) {
		const DWORD mode =
			mState->outputMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN;
		SetConsoleMode( mState->output, mode );
	}
	static constexpr char enter[] = "\033[?1049h\033[?25l\033[>31u\033[?1003h\033[?1006h"
									"\033[?1016h\033[?1004h\033[H";
	if ( write( enter, sizeof( enter ) - 1 ) )
		return true;
	if ( mState->hasInputMode )
		SetConsoleMode( mState->input, mState->inputMode );
	if ( mState->hasOutputMode )
		SetConsoleMode( mState->output, mState->outputMode );
	delete mState;
	mState = nullptr;
	return false;
#else
	Log::error( "Terminal runtime is not implemented on this platform" );
	return false;
#endif
}

void TerminalRuntime::shutdown() {
	detach();
#if defined( EE_PLATFORM_POSIX )
	if ( mFd < 0 )
		return;
	static constexpr char leave[] = "\033[?1004l\033[?1016l\033[?1006l\033[?1003l\033[<u"
									"\033[?25h\033[?1049l";
	if ( mState->hasTermios ) {
		write( leave, sizeof( leave ) - 1 );
		tcsetattr( mFd, TCSAFLUSH, &mState->termiosState );
	}
	::close( mFd );
	mFd = -1;
	delete mState;
	mState = nullptr;
#elif EE_PLATFORM == EE_PLATFORM_WIN
	if ( !mState )
		return;
	static constexpr char leave[] = "\033[?1004l\033[?1016l\033[?1006l\033[?1003l\033[<u"
									"\033[?25h\033[?1049l";
	write( leave, sizeof( leave ) - 1 );
	if ( mState->hasInputMode )
		SetConsoleMode( mState->input, mState->inputMode );
	if ( mState->hasOutputMode )
		SetConsoleMode( mState->output, mState->outputMode );
	delete mState;
	mState = nullptr;
#endif
}

bool TerminalRuntime::write( const char* data, size_t size ) {
#if defined( EE_PLATFORM_POSIX )
	std::lock_guard<std::mutex> lock( mWriteMutex );
	while ( size ) {
		const ssize_t written = ::write( mFd, data, size );
		if ( written < 0 && errno == EINTR )
			continue;
		if ( written <= 0 )
			return false;
		data += written;
		size -= static_cast<size_t>( written );
	}
	return true;
#elif EE_PLATFORM == EE_PLATFORM_WIN
	std::lock_guard<std::mutex> lock( mWriteMutex );
	while ( size ) {
		DWORD written = 0;
		const DWORD chunk = static_cast<DWORD>( eemin<size_t>( size, MAXDWORD ) );
		if ( !WriteFile( mState->output, data, chunk, &written, nullptr ) || written == 0 )
			return false;
		data += written;
		size -= written;
	}
	return true;
#else
	return false;
#endif
}

Math::Sizei TerminalRuntime::pixelSize() const {
#if defined( EE_PLATFORM_POSIX )
	winsize size{};
	if ( mFd >= 0 && 0 == ioctl( mFd, TIOCGWINSZ, &size ) && size.ws_xpixel && size.ws_ypixel )
		return { size.ws_xpixel, size.ws_ypixel };
#elif EE_PLATFORM == EE_PLATFORM_WIN
	if ( mState ) {
		CONSOLE_SCREEN_BUFFER_INFO info{};
		CONSOLE_FONT_INFO font{};
		if ( GetConsoleScreenBufferInfo( mState->output, &info ) &&
			 GetCurrentConsoleFont( mState->output, FALSE, &font ) ) {
			const Int32 columns = info.srWindow.Right - info.srWindow.Left + 1;
			const Int32 rows = info.srWindow.Bottom - info.srWindow.Top + 1;
			return { columns * font.dwFontSize.X, rows * font.dwFontSize.Y };
		}
	}
#endif
	return {};
}

void TerminalRuntime::attach( Window& window ) {
	if ( !mState || mReading.exchange( true ) )
		return;
	mWindow = &window;
	mState->densityQueryAnswered = std::exchange( mState->graphicsProbed, false );
	if ( !mState->densityQueryAnswered )
		mState->density.store( 1.f, std::memory_order_relaxed );
	mState->densityDeadline = std::chrono::steady_clock::now() + DensityProbeTimeout;
	const auto query = KittyUIScale::Query;
	constexpr std::string_view attributesQuery = "\033[c";
	mState->densityProbeComplete = mState->densityQueryAnswered ||
								   !write( query.data(), query.size() ) ||
								   !write( attributesQuery.data(), attributesQuery.size() );
	mInputThread = std::thread( &TerminalRuntime::readInput, this );
}

void TerminalRuntime::detach() {
	if ( !mReading.exchange( false ) )
		return;
	if ( mInputThread.joinable() )
		mInputThread.join();
	mWindow = nullptr;
}

void TerminalRuntime::waitForPixelDensity() {
	if ( !mState )
		return;
	std::unique_lock<std::mutex> lock( mState->densityMutex );
	mState->densityCondition.wait_until( lock, mState->densityDeadline,
										 [this] { return mState->densityProbeComplete; } );
}

Float TerminalRuntime::getPixelDensity() const {
	return mState ? mState->density.load( std::memory_order_relaxed ) : 1.f;
}

namespace {
Uint32 decodeModifiers( unsigned int value ) {
	const unsigned int bits = value ? value - 1 : 0;
	return ( bits & 1 ? KEYMOD_SHIFT : 0 ) | ( bits & 2 ? KEYMOD_LALT : 0 ) |
		   ( bits & 4 ? KEYMOD_CTRL : 0 ) | ( bits & 8 ? KEYMOD_META : 0 ) |
		   ( bits & 64 ? KEYMOD_CAPS : 0 ) | ( bits & 128 ? KEYMOD_NUM : 0 );
}

Scancode decodeScancode( Uint32 code, bool kittyBackspace ) {
	if ( kittyBackspace && code == 127 )
		return SCANCODE_BACKSPACE;
	if ( code >= 'a' && code <= 'z' )
		return static_cast<Scancode>( SCANCODE_A + code - 'a' );
	if ( code >= 'A' && code <= 'Z' )
		return static_cast<Scancode>( SCANCODE_A + code - 'A' );
	if ( code >= '1' && code <= '9' )
		return static_cast<Scancode>( SCANCODE_1 + code - '1' );
	if ( code == '0' )
		return SCANCODE_0;
	if ( code == static_cast<Uint32>( KEY_UP ) )
		return SCANCODE_UP;
	if ( code == static_cast<Uint32>( KEY_DOWN ) )
		return SCANCODE_DOWN;
	if ( code == static_cast<Uint32>( KEY_LEFT ) )
		return SCANCODE_LEFT;
	if ( code == static_cast<Uint32>( KEY_RIGHT ) )
		return SCANCODE_RIGHT;
	if ( code == static_cast<Uint32>( KEY_HOME ) )
		return SCANCODE_HOME;
	if ( code == static_cast<Uint32>( KEY_END ) )
		return SCANCODE_END;
	if ( code == static_cast<Uint32>( KEY_PAGEUP ) )
		return SCANCODE_PAGEUP;
	if ( code == static_cast<Uint32>( KEY_PAGEDOWN ) )
		return SCANCODE_PAGEDOWN;
	if ( code == static_cast<Uint32>( KEY_INSERT ) )
		return SCANCODE_INSERT;
	if ( code == static_cast<Uint32>( KEY_DELETE ) )
		return SCANCODE_DELETE;
	if ( code >= static_cast<Uint32>( KEY_F1 ) && code <= static_cast<Uint32>( KEY_F12 ) )
		return static_cast<Scancode>( SCANCODE_F1 + code - static_cast<Uint32>( KEY_F1 ) );
	if ( code >= 57376 && code <= 57387 )
		return static_cast<Scancode>( SCANCODE_F13 + code - 57376 );
	if ( code >= 57400 && code <= 57408 )
		return static_cast<Scancode>( SCANCODE_KP_1 + code - 57400 );
	switch ( code ) {
		case 9:
			return SCANCODE_TAB;
		case 13:
			return SCANCODE_RETURN;
		case 27:
			return SCANCODE_ESCAPE;
		case 32:
			return SCANCODE_SPACE;
		case '-':
			return SCANCODE_MINUS;
		case '=':
			return SCANCODE_EQUALS;
		case '[':
			return SCANCODE_LEFTBRACKET;
		case ']':
			return SCANCODE_RIGHTBRACKET;
		case '\\':
			return SCANCODE_BACKSLASH;
		case ';':
			return SCANCODE_SEMICOLON;
		case '\'':
			return SCANCODE_APOSTROPHE;
		case '`':
			return SCANCODE_GRAVE;
		case ',':
			return SCANCODE_COMMA;
		case '.':
			return SCANCODE_PERIOD;
		case '/':
			return SCANCODE_SLASH;
		case 57358:
			return SCANCODE_CAPSLOCK;
		case 57359:
			return SCANCODE_SCROLLLOCK;
		case 57360:
			return SCANCODE_NUMLOCKCLEAR;
		case 57361:
			return SCANCODE_PRINTSCREEN;
		case 57362:
			return SCANCODE_PAUSE;
		case 57363:
			return SCANCODE_MENU;
		case 57399:
			return SCANCODE_KP_0;
		case 57409:
			return SCANCODE_KP_PERIOD;
		case 57410:
			return SCANCODE_KP_DIVIDE;
		case 57411:
			return SCANCODE_KP_MULTIPLY;
		case 57412:
			return SCANCODE_KP_MINUS;
		case 57413:
			return SCANCODE_KP_PLUS;
		case 57414:
			return SCANCODE_KP_ENTER;
		case 57415:
			return SCANCODE_KP_EQUALS;
		case 57416:
			return SCANCODE_KP_COMMA;
		case 57441:
			return SCANCODE_LSHIFT;
		case 57442:
			return SCANCODE_LCTRL;
		case 57443:
			return SCANCODE_LALT;
		case 57444:
			return SCANCODE_LGUI;
		case 57447:
			return SCANCODE_RSHIFT;
		case 57448:
			return SCANCODE_RCTRL;
		case 57449:
			return SCANCODE_RALT;
		case 57450:
			return SCANCODE_RGUI;
		default:
			return SCANCODE_UNKNOWN;
	}
}

Keycode decodeKeycode( Uint32 code, Scancode scancode, bool kittyBackspace ) {
	// Kitty identifies Backspace with its terminal encoding (DEL), while eepp represents the
	// logical key as BS. Keep protocol encoding out of the neutral InputEvent keycode.
	if ( kittyBackspace && code == 127 )
		return KEY_BACKSPACE;
	return code >= 57344 && scancode != SCANCODE_UNKNOWN
			   ? static_cast<Keycode>( SCANCODE_TO_KEYCODE( scancode ) )
			   : static_cast<Keycode>( code );
}

void enqueueKey( Window& window, Uint32 code, Uint32 mods, Uint32 kind, Uint32 text,
				 bool kittyBackspace = false ) {
	const Scancode scancode = decodeScancode( code, kittyBackspace );
	InputEvent event( kind == 3 ? InputEvent::KeyUp : InputEvent::KeyDown );
	event.key = { 0,
				  static_cast<Uint8>( kind == 3 ? 0 : 1 ),
				  static_cast<Uint8>( kind == 2 ),
				  { scancode, decodeKeycode( code, scancode, kittyBackspace ), mods, text } };
	window.getInput()->enqueueEvent( event );
	if ( text && kind != 3 ) {
		InputEvent input( InputEvent::TextInput );
		input.text = { 0, static_cast<String::StringBaseType>( text ) };
		window.getInput()->enqueueEvent( input );
	}
}

Uint32 navigationCode( char final, unsigned int parameter ) {
	if ( parameter == 1 && final >= 'P' && final <= 'S' )
		return KEY_F1 + final - 'P';
	if ( final == 'A' )
		return KEY_UP;
	if ( final == 'B' )
		return KEY_DOWN;
	if ( final == 'C' )
		return KEY_RIGHT;
	if ( final == 'D' )
		return KEY_LEFT;
	if ( final == 'H' )
		return KEY_HOME;
	if ( final == 'F' )
		return KEY_END;
	if ( final == '~' ) {
		if ( parameter == 2 )
			return KEY_INSERT;
		if ( parameter == 3 )
			return KEY_DELETE;
		if ( parameter == 5 )
			return KEY_PAGEUP;
		if ( parameter == 6 )
			return KEY_PAGEDOWN;
		switch ( parameter ) {
			case 15:
				return KEY_F5;
			case 17:
				return KEY_F6;
			case 18:
				return KEY_F7;
			case 19:
				return KEY_F8;
			case 20:
				return KEY_F9;
			case 21:
				return KEY_F10;
			case 23:
				return KEY_F11;
			case 24:
				return KEY_F12;
		}
	}
	return KEY_UNKNOWN;
}
} // namespace

void TerminalRuntime::readInput() {
	std::string pending;
	pending.reserve( 256 );
	Math::Sizei lastSize = pixelSize();
	Vector2i lastMouse;
	const auto finishDensityProbe = [this]( std::optional<Float> reply ) {
		bool changed = false;
		{
			std::lock_guard<std::mutex> lock( mState->densityMutex );
			// A Device Attributes reply ends the startup wait. The scale can still arrive later.
			if ( reply && !mState->densityQueryAnswered ) {
				mState->densityQueryAnswered = true;
				if ( *reply > 0.f )
					changed =
						mState->density.exchange( *reply, std::memory_order_relaxed ) != *reply;
			}
			mState->densityProbeComplete = true;
		}
		mState->densityCondition.notify_one();
		if ( changed ) {
			InputEvent event( InputEvent::Window );
			event.window = { 0, InputEvent::WindowDisplayChanged };
			mWindow->getInput()->enqueueEvent( event );
		}
	};
	while ( mReading.load( std::memory_order_relaxed ) ) {
#if defined( EE_PLATFORM_POSIX )
		pollfd descriptor{ mFd, POLLIN, 0 };
		if ( ::poll( &descriptor, 1, 50 ) > 0 ) {
			if ( descriptor.revents & POLLIN ) {
				char data[256];
				const ssize_t count = ::read( mFd, data, sizeof( data ) );
				if ( count > 0 )
					pending.append( data, static_cast<size_t>( count ) );
			} else if ( descriptor.revents & ( POLLERR | POLLHUP | POLLNVAL ) ) {
				// The terminal is gone or cannot be polled; poll() would return at once forever.
				Log::warning( "Terminal runtime stopped reading input: poll() events 0x%x",
							  static_cast<unsigned>( descriptor.revents ) );
				break;
			}
		}
#elif EE_PLATFORM == EE_PLATFORM_WIN
		if ( WAIT_OBJECT_0 == WaitForSingleObject( mState->input, 50 ) ) {
			char data[256];
			DWORD count = 0;
			if ( ReadFile( mState->input, data, sizeof( data ), &count, nullptr ) && count > 0 )
				pending.append( data, count );
		}
#endif
		while ( pending.size() >= 2 && pending[0] == '\033' ) {
			if ( pending[1] == '_' ) {
				const size_t end = pending.find( "\033\\", 2 );
				if ( end == std::string::npos )
					break;
				if ( auto reply = KittyUIScale::parseReply(
						 std::string_view( pending ).substr( 2, end - 2 ) ) )
					finishDensityProbe( reply );
				pending.erase( 0, end + 2 );
				continue;
			}
			if ( pending[1] != '[' )
				break;
			size_t end = 2;
			while ( end < pending.size() && !( pending[end] >= '@' && pending[end] <= '~' ) )
				++end;
			if ( end == pending.size() )
				break;
			const char final = pending[end];
			const std::string params = pending.substr( 2, end - 2 );
			if ( final == 'c' && !params.empty() && params.front() == '?' ) {
				finishDensityProbe( std::nullopt );
			} else if ( params.empty() && ( final == 'I' || final == 'O' ) ) {
				mFocused.store( final == 'I', std::memory_order_relaxed );
				InputEvent event( InputEvent::Window );
				event.window = { static_cast<Uint8>( final == 'I' ),
								 static_cast<Uint8>( final == 'I'
														 ? InputEvent::WindowKeyboardFocusGain
														 : InputEvent::WindowKeyboardFocusLost ) };
				mWindow->getInput()->enqueueEvent( event );
			} else if ( !params.empty() && params[0] == '<' && ( final == 'M' || final == 'm' ) ) {
				unsigned int button, x, y;
				if ( 3 == std::sscanf( params.c_str(), "<%u;%u;%u", &button, &x, &y ) ) {
					InputEvent event;
					if ( button & 64 ) {
						const unsigned int wheelCode = button & 3;
						const Uint8 wheelButton = wheelCode == 0   ? EE_BUTTON_WHEELUP
												  : wheelCode == 1 ? EE_BUTTON_WHEELDOWN
												  : wheelCode == 2 ? EE_BUTTON_WHEELLEFT
																   : EE_BUTTON_WHEELRIGHT;
						event.Type = InputEvent::MouseButtonDown;
						event.button = { 0, wheelButton, 1, static_cast<Int16>( x - 1 ),
										 static_cast<Int16>( y - 1 ) };
						mWindow->getInput()->enqueueEvent( event );
						event.Type = InputEvent::MouseButtonUp;
						event.button.state = 0;
						mWindow->getInput()->enqueueEvent( event );
						event.Type = InputEvent::MouseWheel;
						event.wheel = { 0,
										wheelCode == 2	 ? -1.f
										: wheelCode == 3 ? 1.f
														 : 0.f,
										wheelCode == 0	 ? 1.f
										: wheelCode == 1 ? -1.f
														 : 0.f,
										InputEvent::WheelEvent::Normal };
					} else if ( button & 32 ) {
						event.Type = InputEvent::MouseMotion;
						event.motion = { 0,
										 0,
										 static_cast<Int16>( x - 1 ),
										 static_cast<Int16>( y - 1 ),
										 static_cast<Int16>( x - 1 - lastMouse.x ),
										 static_cast<Int16>( y - 1 - lastMouse.y ) };
						lastMouse = { static_cast<Int32>( x - 1 ), static_cast<Int32>( y - 1 ) };
					} else {
						event.Type =
							final == 'm' ? InputEvent::MouseButtonUp : InputEvent::MouseButtonDown;
						event.button = { 0, static_cast<Uint8>( ( button & 3 ) + 1 ),
										 static_cast<Uint8>( final != 'm' ),
										 static_cast<Int16>( x - 1 ), static_cast<Int16>( y - 1 ) };
					}
					mWindow->getInput()->enqueueEvent( event );
				}
			} else if ( final == 'u' ) {
				unsigned int code = 0, mods = 1, kind = 1, text = 0;
				const size_t separator = params.find( ';' );
				if ( separator != std::string::npos ) {
					code = static_cast<unsigned int>( std::strtoul( params.c_str(), nullptr, 10 ) );
					std::sscanf( params.c_str() + separator + 1, "%u:%u;%u", &mods, &kind, &text );
					enqueueKey( *mWindow, code, decodeModifiers( mods ), kind, text, code == 127 );
					const size_t textSeparator = params.find( ';', separator + 1 );
					if ( kind != 3 && textSeparator != std::string::npos ) {
						size_t next = params.find( ':', textSeparator + 1 );
						while ( next != std::string::npos ) {
							const Uint32 codepoint = static_cast<Uint32>(
								std::strtoul( params.c_str() + next + 1, nullptr, 10 ) );
							if ( codepoint ) {
								InputEvent input( InputEvent::TextInput );
								input.text = { 0,
											   static_cast<String::StringBaseType>( codepoint ) };
								mWindow->getInput()->enqueueEvent( input );
							}
							next = params.find( ':', next + 1 );
						}
					}
				}
			} else if ( final == 'A' || final == 'B' || final == 'C' || final == 'D' ||
						final == 'H' || final == 'F' || final == 'P' || final == 'Q' ||
						final == 'R' || final == 'S' || final == '~' ) {
				unsigned int parameter = 1, mods = 1, kind = 1;
				std::sscanf( params.c_str(), "%u;%u:%u", &parameter, &mods, &kind );
				const Uint32 code = navigationCode( final, parameter );
				if ( code != KEY_UNKNOWN )
					enqueueKey( *mWindow, code, decodeModifiers( mods ), kind, 0 );
			}
			pending.erase( 0, end + 1 );
		}
		if ( !pending.empty() && pending[0] != '\033' )
			pending.erase( 0, 1 );
		const Math::Sizei size = pixelSize();
		if ( size.x > 0 && size.y > 0 && size != lastSize ) {
			lastSize = size;
			InputEvent event( InputEvent::VideoResize );
			event.resize = { size.x, size.y };
			mWindow->getInput()->enqueueEvent( event );
		}
	}
}

}} // namespace EE::Window
