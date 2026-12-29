#include "application.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <eepp/system/ipc.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/threadpool.hpp>
#include <eepp/system/translator.hpp>
#include <eepp/ui/uiapplication.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/window/window.hpp>
#include <mutex>

namespace EEClip {

using namespace EE::System;

namespace {

#if EE_PLATFORM == EE_PLATFORM_MACOS
// The Dock shows it while the application runs: its margins match those of the bundle's icon.
constexpr auto WindowIcon = "assets/icon/eeclip-macos.png";
#else
constexpr auto WindowIcon = "assets/eeclip/eeclip.svg";
#endif

struct CommandName {
	std::string_view name;
	Command command;
};

constexpr std::array<CommandName, 5> Commands{ { { "show", Command::Show },
												 { "tray", Command::Tray },
												 { "toggle", Command::Toggle },
												 { "preferences", Command::Preferences },
												 { "quit", Command::Quit } } };

std::optional<Command> parseCommand( std::string_view name ) {
	const auto entry = std::ranges::find( Commands, name, &CommandName::name );
	return entry == Commands.end() ? std::nullopt : std::optional( entry->command );
}

/** Receives commands from later launches. Keeps the last one that arrives during startup. */
class Instance {
  public:
	IPC::Status listen( std::string_view endpoint ) {
		return mIPC.listen( endpoint, [this]( const void* data, size_t size ) {
			const auto command = parseCommand( { static_cast<const char*>( data ), size } );
			if ( !command )
				return;
			std::lock_guard lock( mMutex );
			if ( mApplication )
				mApplication->handle( *command );
			else if ( mPending != Command::Quit )
				mPending = command;
		} );
	}

	void attach( Application& application ) {
		std::lock_guard lock( mMutex );
		mApplication = &application;
		if ( mPending )
			application.handle( *mPending );
	}

	void close() { mIPC.close(); }

  private:
	std::mutex mMutex;
	Application* mApplication{};
	std::optional<Command> mPending;
	IPC mIPC;
};

/** One instance runs for each display, as each one has its own clipboard. */
std::string endpointName() {
	return "eeclip-" + std::to_string( String::hash( Sys::getEnv( "DISPLAY" ) + '\n' +
													 Sys::getEnv( "WAYLAND_DISPLAY" ) ) );
}

int run( Command command, bool listening, Instance& instance ) {
	Preferences preferences( listening );
	// Instances of other displays share the history file. Only the first one uses it.
	IPC historyLock;
	const auto directory = Sys::getDataPath( "eeclip" );
	const bool ownsHistory =
		listening &&
		historyLock.listen( "eeclip-history-" + std::to_string( String::hash( directory ) ),
							[]( const void*, size_t ) {} ) == IPC::Status::Done;
	HistoryStore store( ownsHistory ? directory : std::string() );

	// The menu, which sets its size when it opens.
	WindowSettings window{ 1,
						   1,
						   "eeclip",
						   WindowStyle::Borderless | WindowStyle::Utility | WindowStyle::Hidden,
						   WindowBackend::Default,
						   32,
						   Sys::getResourcePath() + WindowIcon };
	UI::UIApplication::Settings settings;
	settings.idle.idleGrace = Milliseconds( 250 );
	settings.idle.maxSleep = std::nullopt;
	settings.threadPool = ThreadPool::createShared( 1 );
	preferences.gui.configureWindow( window );
	const auto app = preferences.gui.createApplication( window, settings,
														[&preferences] { preferences.save(); } );
	auto& ui = *app;
	if ( !ui.getUI() )
		return 1;
	Translator strings;
	strings.setCurrentLanguage( std::string( LocaleId::systemUiLanguage().getTag() ) );
	strings.loadFromDirectory( Sys::getResourcePath() + "assets/eeclip/i18n" );
	ui.getUI()->setTranslator( strings );
	Application application( ui, preferences, store, command );
	instance.attach( application );
	const auto result = application.run();
	instance.close();
	return result;
}

} // namespace

} // namespace EEClip

EE_MAIN_FUNC int main( int argc, char** argv ) {
	using namespace EEClip;
	auto command = Command::Start;
	std::string_view name = "show";
	for ( int i = 1; i < argc; ++i ) {
		const std::string_view arg( argv[i] );
		if ( arg == "--help" || arg == "-h" ) {
			std::puts( "Usage: eeclip [--show | --tray | --toggle | --preferences | --quit]\n"
					   "Keeps a history of copied text. It starts in the system tray." );
			return 0;
		}
		const auto parsed =
			arg.starts_with( "--" ) ? parseCommand( arg.substr( 2 ) ) : std::nullopt;
		if ( !parsed ) {
			std::fprintf( stderr, "eeclip: unknown option %s\n", argv[i] );
			return 2;
		}
		command = *parsed;
		name = arg.substr( 2 );
	}

	const auto endpoint = endpointName();
	if ( command == Command::Quit )
		return IPC::send( endpoint, name, Milliseconds( 200 ) ) == IPC::Status::Done ? 0 : 1;
	Instance instance;
	const auto status = instance.listen( endpoint );
	if ( status == IPC::Status::AlreadyExists )
		return IPC::send( endpoint, name ) == IPC::Status::Done ? 0 : 1;
	if ( status != IPC::Status::Done )
		std::fputs( "eeclip: other launches cannot reach this instance\n", stderr );
	return run( command, status == IPC::Status::Done, instance );
}
