#include "payloads.hpp"

#include <eepp/system/clock.hpp>
#include <eepp/window/clipboard.hpp>
#include <eepp/window/engine.hpp>
#include <eepp/window/input.hpp>

#if defined( EE_SDL3_FROM_ROOTPATH ) || defined( EE_COMPILER_MSVC )
#include <SDL.h>
#else
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace EE;
using namespace EE::System;
using namespace EE::Window;

namespace {

using namespace ClipboardProbe;

constexpr int BurstSize = 32;

class Probe {
  public:
	explicit Probe( Clipboard& clipboard ) : mClipboard( clipboard ) {}

	bool publish( bool large = false, int variant = 0 ) {
		if ( large ) {
			return offer( { LargeType }, { Clipboard::Data( LargeSize, LargeByte ) } );
		}
		std::vector<std::string> types;
		std::vector<Clipboard::Data> data;
		for ( const auto& [type, bytes] : Formats ) {
			types.emplace_back( type );
			data.emplace_back( bytes.begin(), bytes.end() );
		}
		if ( variant )
			data.front().push_back( static_cast<Uint8>( variant ) );
		return offer( std::move( types ), std::move( data ) );
	}

	void inspect( bool restore ) {
		mPendingRead = false;
		const auto types = mClipboard.getMimeTypes();
		std::vector<std::string> capturedTypes;
		std::vector<Clipboard::Data> capturedData;
		for ( const auto& [type, bytes] : Formats ) {
			if ( std::find( types.begin(), types.end(), type ) == types.end() )
				continue;
			auto data = mClipboard.getData( type );
			if ( std::equal( data.begin(), data.end(), bytes.begin(), bytes.end() ) ) {
				capturedTypes.emplace_back( type );
				capturedData.emplace_back( std::move( data ) );
			}
		}
		const bool large = std::find( types.begin(), types.end(), LargeType ) != types.end();
		size_t largeBytes = 0;
		bool largeMatch = false;
		if ( large ) {
			Clock elapsed;
			SDL_ClearError();
			const auto data = mClipboard.getData( LargeType );
			largeBytes = data.size();
			largeMatch = data.size() == LargeSize &&
						 std::all_of( data.begin(), data.end(),
									  []( Uint8 byte ) { return byte == LargeByte; } );
			std::printf( "large bytes=%zu match=%d ms=%lld sdlError=%d\n", largeBytes, largeMatch,
						 static_cast<long long>( elapsed.getElapsedTime().asMilliseconds() ),
						 *SDL_GetError() != '\0' );
		}
		std::printf( "snapshot types=%zu matched=%zu\n", types.size(), capturedTypes.size() );
		if ( restore && !mRestored && capturedTypes.size() == std::size( Formats ) ) {
			mRestored = offer( std::move( capturedTypes ), std::move( capturedData ) );
			std::printf( "restored=%d\n", mRestored );
		}
	}

	void change( const InputEvent& event ) {
		if ( event.Type != InputEvent::ClipboardChanged )
			return;
		if ( event.clipboard.owner == InputEvent::ClipboardOwner::Self ) {
			++mSelf;
		} else if ( event.clipboard.owner == InputEvent::ClipboardOwner::External ) {
			++mExternal;
			mPendingRead = true;
		}
		std::printf( "change self=%u external=%u\n", mSelf, mExternal );
	}

	bool pendingRead() const { return mPendingRead; }

  private:
	bool offer( std::vector<std::string> types, std::vector<Clipboard::Data> data ) {
		// The native owner may keep asking for these bytes after the call returns.
		return mClipboard.setData(
			[types, data = std::move( data )]( const char* type, size_t* size ) -> const void* {
				for ( size_t i = 0; i < types.size(); ++i ) {
					if ( types[i] == type ) {
						*size = data[i].size();
						return data[i].data();
					}
				}
				*size = 0;
				return nullptr;
			},
			{}, types );
	}

	Clipboard& mClipboard;
	unsigned mSelf{};
	unsigned mExternal{};
	bool mPendingRead{};
	bool mRestored{};
};

int watchVideoOnly( int seconds ) {
	if ( !SDL_Init( SDL_INIT_VIDEO ) ) {
		std::fprintf( stderr, "SDL video initialization failed: %s\n", SDL_GetError() );
		return 1;
	}
	std::printf( "ready driver=%s sdl=%d/%d window=none\n", SDL_GetCurrentVideoDriver(),
				 SDL_VERSION, SDL_GetVersion() );
	Clock elapsed;
	unsigned external = 0;
	while ( elapsed.getElapsedTime() < Seconds( seconds ) ) {
		SDL_Event event;
		const auto remaining = Seconds( seconds ) - elapsed.getElapsedTime();
		if ( SDL_WaitEventTimeout(
				 &event, static_cast<int>( std::max( 1.0, remaining.asMilliseconds() ) ) ) &&
			 event.type == SDL_EVENT_CLIPBOARD_UPDATE && !event.clipboard.owner ) {
			std::printf( "video external=%u types=%u\n", ++external,
						 event.clipboard.num_mime_types );
		}
	}
	SDL_Quit();
	return 0;
}

/** Makes one of SDL's allocations on this thread fail. */
class FailingAllocator {
  public:
	/** Call it before anything allocates through SDL. */
	static bool install() {
		SDL_GetOriginalMemoryFunctions( &sMalloc, &sCalloc, &sRealloc, &sFree );
		return SDL_SetMemoryFunctions(
			[]( size_t size ) -> void* { return fails() ? nullptr : sMalloc( size ); },
			[]( size_t count, size_t size ) -> void* {
				return fails() ? nullptr : sCalloc( count, size );
			},
			[]( void* memory, size_t size ) -> void* {
				return fails() ? nullptr : sRealloc( memory, size );
			},
			sFree );
	}

	/** Fails the allocation number countdown from now, starting at 1. Zero fails none. */
	static void failAt( unsigned countdown ) { sCountdown = countdown; }

	/** @return Whether the allocation has not failed yet. */
	static bool pending() { return sCountdown != 0; }

  private:
	static bool fails() { return sCountdown && --sCountdown == 0; }

	static inline SDL_malloc_func sMalloc;
	static inline SDL_calloc_func sCalloc;
	static inline SDL_realloc_func sRealloc;
	static inline SDL_free_func sFree;
	static inline thread_local unsigned sCountdown{ 0 };
};

/** Offers that fail at every point of SDL_SetClipboardData() are cleaned up exactly once, before
 * setData() returns, and never asked for data again. */
bool testFailedOffers( Clipboard& clipboard ) {
	constexpr unsigned MaxAllocations = 256;
	struct Offer {
		unsigned cleanups{ 0 };
		bool alive{ true };
		bool askedLate{ false };
	};
	const auto offer = [&clipboard]( Offer& state ) {
		return clipboard.setData(
			[&state]( const char*, size_t* size ) -> const void* {
				state.askedLate |= !state.alive;
				*size = sizeof( PrimaryText ) - 1;
				return PrimaryText;
			},
			[&state] {
				++state.cleanups;
				state.alive = false;
			},
			{ "text/plain", "application/x-eepp-probe" } );
	};
	std::vector<Offer> offers( MaxAllocations );
	unsigned refused = 0;
	bool success = true;
	for ( unsigned i = 0; i < MaxAllocations; ++i ) {
		FailingAllocator::failAt( i + 1 );
		const bool accepted = offer( offers[i] );
		const bool exhausted = FailingAllocator::pending();
		FailingAllocator::failAt( 0 );
		if ( !accepted ) {
			++refused;
			clipboard.getData( "text/plain" );
			if ( offers[i].cleanups != 1 || offers[i].askedLate ) {
				std::printf( "allocation %u: cleanups=%u askedLate=%d\n", i + 1, offers[i].cleanups,
							 offers[i].askedLate );
				success = false;
			}
		} else if ( exhausted ) {
			break;
		}
	}
	clipboard.clearData();
	for ( const auto& state : offers )
		success = success && state.cleanups <= 1 && !state.askedLate;
	std::printf( "failed offers=%u correct=%d\n", refused, success );
	return success && refused > 0;
}

int run( std::string_view mode, int seconds ) {
	if ( mode == "refused" && !FailingAllocator::install() )
		return 1;

	auto* window = Engine::instance()->createWindow(
		WindowSettings( 128, 96, "eepp clipboard probe", WindowStyle::Hidden, WindowBackend::SDL3 ),
		ContextSettings( false ) );
	if ( !window || !window->isOpen() ) {
		std::fprintf( stderr, "eepp window creation failed: %s\n", SDL_GetError() );
		return 1;
	}
	auto& clipboard = *window->getClipboard();
	auto& input = *window->getInput();
	Probe probe( clipboard );
	const auto callback =
		input.pushCallback( [&]( InputEvent* event ) { probe.change( *event ); } );

	bool success = true;
	if ( mode == "refused" ) {
		success = testFailedOffers( clipboard );
		input.popCallback( callback );
		return success ? 0 : 1;
	}
	if ( mode == "publish" || mode == "large" ) {
		success = probe.publish( mode == "large" );
	} else if ( mode == "burst" ) {
		for ( int i = 1; i <= BurstSize && success; ++i )
			success = probe.publish( false, i );
	} else if ( mode == "primary" ) {
		clipboard.setPrimarySelectionText( PrimaryText );
	} else if ( mode == "clear" ) {
		success = clipboard.clearData();
	} else if ( mode == "read-primary" ) {
		success = clipboard.getPrimarySelectionText() == PrimaryText;
		std::printf( "primary match=%d\n", success );
	}

	if ( success ) {
		std::printf( "ready driver=%s sdl=%d/%d visible=%d focused=%d primary=%d\n",
					 SDL_GetCurrentVideoDriver(), SDL_VERSION, SDL_GetVersion(),
					 window->isVisible(), window->hasFocus(),
					 clipboard.supportsPrimarySelection() );
		const bool capture = mode == "watch" || mode == "restore";
		Clock elapsed;
		unsigned waits = 0;
		while ( elapsed.getElapsedTime() < Seconds( seconds ) ) {
			const auto remaining = Seconds( seconds ) - elapsed.getElapsedTime();
			input.waitEvent( std::max( Milliseconds( 1 ), remaining ) );
			++waits;
			input.update();
			if ( capture && probe.pendingRead() )
				probe.inspect( mode == "restore" );
		}
		std::printf( "waits=%u\n", waits );
	}
	input.popCallback( callback );
	return success ? 0 : 1;
}

} // namespace

int main( int argc, char* argv[] ) {
	std::setvbuf( stdout, nullptr, _IONBF, 0 );
	const char* isolated = std::getenv( "EEPP_CLIPBOARD_PROBE" );
	if ( !isolated || std::string_view( isolated ) != "isolated" ) {
		std::fputs( "Run in a disposable clipboard session with EEPP_CLIPBOARD_PROBE=isolated.\n",
					stderr );
		return 2;
	}
	constexpr std::array<std::string_view, 10> modes{ "watch",	 "restore",		 "publish", "burst",
													  "primary", "read-primary", "clear",	"large",
													  "video",	 "refused" };
	const std::string_view mode = argc >= 2 ? argv[1] : "watch";
	const int seconds = argc >= 3 ? std::atoi( argv[2] ) : 3;
	if ( std::find( modes.begin(), modes.end(), mode ) == modes.end() || seconds < 1 ||
		 seconds > 120 ) {
		std::fputs( "Usage: eepp-clipboard-probe [watch|restore|publish|burst|primary|read-primary|"
					"clear|large|video|refused] [seconds 1-120]\n",
					stderr );
		return 2;
	}
	if ( mode == "video" )
		return watchVideoOnly( seconds );
	const auto result = run( mode, seconds );
	Engine::destroySingleton();
	return result;
}
