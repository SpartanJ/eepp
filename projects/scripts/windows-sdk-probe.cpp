#include <eepp/system/clock.hpp>
#include <eepp/system/sys.hpp>

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <windows.h>

int main( int argc, char* argv[] ) {
	using EE::System::Clock;
	using EE::System::Sys;
	const char* appData = std::getenv( "APPDATA" );
	if ( argc != 3 || !appData )
		return 1;

	Clock clock;
	std::string appName( "eepp-sdk-" );
	std::string expectedArgument( "eepp SDK ABI probe " );
	for ( int i = 0; i < 16; ++i ) {
		appName += "abcdefgh";
		expectedArgument += "abcdefgh";
	}
	const std::string expectedPath = std::string( appData ) + '\\' + appName;
	for ( int i = 0; i < 128; ++i ) {
		const std::string path = Sys::getConfigPath( appName );
		const auto arguments = Sys::parseArguments( argc, argv );
		if ( path != expectedPath || arguments.size() != 2 || arguments[0] != expectedArgument ||
			 arguments[1] != "second argument" ) {
			std::fprintf( stderr, "C++ ABI probe failed at iteration %d\n", i );
			return 2;
		}
	}
	std::printf( "128 C++ ABI iterations passed in %lld microseconds\n",
				 static_cast<long long>( clock.getElapsedTime().asMicroseconds() ) );

	if ( SDL_GetVersion() != SDL_VERSION ) {
		std::fputs( "SDL runtime and SDK headers have different versions\n", stderr );
		return 3;
	}
	if ( !SDL_Init( SDL_INIT_VIDEO ) ) {
		std::fprintf( stderr, "SDL_Init failed: %s\n", SDL_GetError() );
		return 3;
	}
	SDL_Window* window = SDL_CreateWindow( "eepp SDK probe", 64, 64, SDL_WINDOW_HIDDEN );
	if ( !window ) {
		std::fprintf( stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError() );
		SDL_Quit();
		return 4;
	}
	SDL_DestroyWindow( window );
	SDL_Quit();

	HMODULE module = LoadLibraryW( L"eepp-vfs.dll" );
	if ( !module ) {
		std::fprintf( stderr, "eepp-vfs.dll failed to load: %lu\n", GetLastError() );
		return 5;
	}
	FreeLibrary( module );
	std::puts( "SDL3 startup and eepp-vfs loading passed" );
	return 0;
}
