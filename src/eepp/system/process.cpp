#include <eepp/system/process.hpp>

#include <bitset>
#include <cerrno>
#include <csignal>
#include <eepp/core/debug.hpp>
#include <eepp/core/memorymanager.hpp>
#include <eepp/core/small_vector.hpp>
#include <eepp/core/string.hpp>
#include <eepp/system/clock.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/lock.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/monotonicclock.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/system/time.hpp>
#include <mutex>

#if EE_PLATFORM == EE_PLATFORM_MACOS || EE_PLATFORM == EE_PLATFORM_IOS
#define SUBPROCESS_USE_POSIX_SPAWN
#elif defined( __GLIBC__ ) && ( __GLIBC__ > 2 || ( __GLIBC__ == 2 && __GLIBC_MINOR__ >= 29 ) )
#define SUBPROCESS_USE_POSIX_SPAWN
#endif
#include <thirdparty/subprocess/subprocess.h>
#include <vector>

#ifdef EE_PLATFORM_POSIX
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/wait.h>
#elif EE_PLATFORM == EE_PLATFORM_WIN
#include <windows.h>
// subprocess.h keeps winbase.h out (it declares the subset it uses), and with it ioapiset.h.
#ifndef _IO_APISET_H_
extern "C" __declspec( dllimport ) int __stdcall CancelIoEx( void* file, void* overlapped );
#endif
extern "C" __declspec( dllimport ) unsigned long __stdcall GetProcessId( void* process );
#endif

#define CHUNK_SIZE 4096

using namespace EE::System;

namespace EE { namespace System {

#if EE_PLATFORM == EE_PLATFORM_LINUX
static bool isFlatpakEnv() {
	static bool sChecked = false;
	static bool sIsFlatpak = false;
	if ( !sChecked ) {
		sIsFlatpak = getenv( "FLATPAK_ID" ) != NULL;
		sChecked = true;
	}
	return sIsFlatpak;
}
#endif

#ifdef EE_PLATFORM_POSIX
/** The child can close its input at any time: a write to it must fail instead of ending this
 * process with SIGPIPE. */
#ifdef F_SETNOSIGPIPE
/** macOS sends the signal to the process, where any thread can take it, so blocking it in this one
 * is not enough. The pipe has a setting instead, which it keeps. */
class IgnorePipeSignal {
  public:
	explicit IgnorePipeSignal( FILE* pipe ) { fcntl( fileno( pipe ), F_SETNOSIGPIPE, 1 ); }
};
#else
/** Only affects the calling thread, and leaves other signals pending. */
class IgnorePipeSignal {
  public:
	explicit IgnorePipeSignal( FILE* ) {
		sigemptyset( &mPipe );
		sigaddset( &mPipe, SIGPIPE );
		mWasPending = isPending();
		mBlocked = !mWasPending && pthread_sigmask( SIG_BLOCK, &mPipe, &mPrevious ) == 0;
	}

	~IgnorePipeSignal() {
		if ( !mBlocked )
			return;
		const int error = errno;
		// SIGPIPE is raised in the thread that wrote, so this never waits.
		int signal = 0;
		if ( isPending() )
			sigwait( &mPipe, &signal );
		pthread_sigmask( SIG_SETMASK, &mPrevious, nullptr );
		errno = error;
	}

  private:
	sigset_t mPipe;
	sigset_t mPrevious;
	bool mWasPending{ false };
	bool mBlocked{ false };

	static bool isPending() {
		sigset_t pending;
		sigemptyset( &pending );
		return sigpending( &pending ) == 0 && sigismember( &pending, SIGPIPE ) == 1;
	}
};
#endif
#endif

#define PROCESS_PTR ( static_cast<struct subprocess_s*>( mProcess ) )

std::vector<std::string> Process::parseArgs( const std::string& str ) {
	bool inquote = false;
	char quoteChar = 0;
	std::vector<std::string> res;
	std::string curstr;

	for ( size_t i = 0; i < str.size(); ++i ) {
		char c = str[i];
		if ( inquote ) {
			if ( c == quoteChar ) {
				inquote = false;
			} else if ( c == '\\' && i + 1 < str.size() && str[i + 1] == quoteChar ) {
				curstr += quoteChar;
				++i;
			} else {
				curstr += c;
			}
		} else if ( c == ' ' || c == '\t' ) {
			if ( !curstr.empty() ) {
				res.push_back( curstr );
				curstr.clear();
			}
		} else if ( c == '\'' || c == '"' ) {
			inquote = true;
			quoteChar = c;
		} else {
			curstr += c;
		}
	}

	if ( !curstr.empty() )
		res.push_back( curstr );

	return res;
}

#if EE_PLATFORM == EE_PLATFORM_WIN
std::wstring Process::Windows::commandLine( std::span<const std::string_view> argv ) {
	if ( argv.empty() )
		return {};
	std::string commandLine;
	// The executable name (argv[0]) uses different quoting rules from subsequent arguments.
	commandLine += '"';
	commandLine += argv.front();
	commandLine += '"';
	for ( const auto arg : argv.subspan( 1 ) ) {
		commandLine += ' ';
		if ( !arg.empty() && arg.find_first_of( " \t\v\r\n\"" ) == std::string_view::npos ) {
			commandLine += arg;
			continue;
		}
		commandLine += '"';
		size_t slashes = 0;
		for ( char c : arg ) {
			if ( c == '\\' ) {
				++slashes;
				continue;
			}
			commandLine.append( c == '"' ? slashes * 2 + 1 : slashes, '\\' );
			commandLine += c;
			slashes = 0;
		}
		commandLine.append( slashes * 2, '\\' );
		commandLine += '"';
	}
	return String( commandLine ).toWideString();
}
#endif

namespace {

#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
// Emscripten cannot run foreground processes.
std::mutex foregroundMutex;
std::atomic<int> foregroundSignal{ 0 };
static_assert( std::atomic<int>::is_always_lock_free );
#endif
#if EE_PLATFORM == EE_PLATFORM_WIN
std::atomic<bool> foregroundRunning{ false };
// The console delivers every event to all attached processes, the child included, so the runner
// only has to survive them: Ctrl-C stays with the child, and stop events start the grace timer.
BOOL WINAPI foregroundConsoleSignal( DWORD event ) {
	if ( event == CTRL_C_EVENT )
		return TRUE;
	if ( event != CTRL_BREAK_EVENT && event != CTRL_CLOSE_EVENT && event != CTRL_LOGOFF_EVENT &&
		 event != CTRL_SHUTDOWN_EVENT )
		return FALSE;
	foregroundSignal = SIGTERM;
	// Console close handlers must stay alive while the main thread gives the child time to flush.
	if ( event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT || event == CTRL_SHUTDOWN_EVENT ) {
		for ( unsigned i = 0; i < 400 && foregroundRunning.load(); ++i )
			Sys::sleep( Milliseconds( 10 ) );
	}
	return TRUE;
}
#elif defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
void foregroundStopSignal( int signal ) {
	if ( signal != SIGINT )
		foregroundSignal.store( signal, std::memory_order_relaxed );
}
#endif

} // namespace

bool Process::requestStop() {
	if ( !mProcess || !PROCESS_PTR->alive )
		return false;
#if EE_PLATFORM == EE_PLATFORM_WIN
	const auto pid = GetProcessId( PROCESS_PTR->hProcess );
	return pid != 0 && GenerateConsoleCtrlEvent( CTRL_BREAK_EVENT, pid ) != 0;
#elif defined( EE_PLATFORM_POSIX )
	const pid_t child = PROCESS_PTR->child;
	const bool tree = PROCESS_PTR->options & subprocess_option_kill_tree;
	return child > 0 && ::kill( tree ? -child : child, SIGTERM ) == 0;
#else
	return false;
#endif
}

int Process::runForeground( const std::string& executable,
							const std::vector<std::string>& arguments,
							const std::unordered_map<std::string, std::string>& environment,
							const std::string& workingDirectory, Time grace ) {
	if ( executable.empty() )
		return 127;
	return runForegroundImpl(
		[&]( Process& child ) {
			return child.create( executable, arguments,
								 InheritEnvironment | InheritStdio | SearchUserPath, environment,
								 workingDirectory );
		},
		grace );
}

#if EE_PLATFORM == EE_PLATFORM_WIN
bool Process::Windows::runForeground( const std::string& executable, std::wstring commandLine,
									  const std::string& workingDirectory, Time grace ) {
	if ( executable.empty() || commandLine.empty() )
		return false;
	const auto application = String( executable ).toWideString();
	bool started = false;
	runForegroundImpl(
		[&]( Process& child ) {
			started =
				child.createWindows( executable, application.c_str(), commandLine,
									 InheritEnvironment | InheritStdio, {}, workingDirectory );
			return started;
		},
		grace );
	return started;
}
#endif

template <typename Launch> int Process::runForegroundImpl( Launch launch, Time grace ) {
#if EE_PLATFORM == EE_PLATFORM_EMSCRIPTEN
	(void)launch;
	(void)grace;
	return 127;
#else
	std::unique_lock<std::mutex> lock( foregroundMutex, std::try_to_lock );
	if ( !lock.owns_lock() )
		return 127;
	foregroundSignal = 0;
	struct Handlers {
#if EE_PLATFORM == EE_PLATFORM_WIN
		Handlers() {
			foregroundRunning = true;
			SetConsoleCtrlHandler( foregroundConsoleSignal, TRUE );
		}
		~Handlers() {
			foregroundRunning = false;
			SetConsoleCtrlHandler( foregroundConsoleSignal, FALSE );
		}
#else
		struct sigaction previous[3]{};
		int signals[3]{ SIGINT, SIGTERM, SIGHUP };
		Handlers() {
			struct sigaction action{};
			action.sa_handler = foregroundStopSignal;
			sigemptyset( &action.sa_mask );
			for ( unsigned i = 0; i < 3; ++i )
				sigaction( signals[i], &action, &previous[i] );
		}
		~Handlers() {
			for ( unsigned i = 0; i < 3; ++i )
				sigaction( signals[i], &previous[i], nullptr );
		}
#endif
	} handlers;
	Process child;
	// No NewProcessGroup: on Windows it disables Ctrl-C in the child, which must receive the
	// console's events itself, like the terminal's foreground process group on POSIX.
	if ( !launch( child ) )
		return 127;
	Clock stopping;
	bool requested = false;
	while ( child.isAlive() ) {
		const int signal = foregroundSignal.load( std::memory_order_relaxed );
		if ( signal && !requested ) {
#if EE_PLATFORM != EE_PLATFORM_WIN
			// A signal sent to this runner alone does not reach the child: forward it. Windows
			// already delivered the same console event to the child.
			::kill( static_cast<subprocess_s*>( child.mProcess )->child, signal );
#endif
			stopping.restart();
			requested = true;
		}
		if ( requested && stopping.getElapsedTime() >= grace ) {
			child.kill();
			return 128 + signal;
		}
		Sys::sleep( Milliseconds( 10 ) );
	}
	int code = 1;
	return child.join( &code ) ? code : 1;
#endif
}

Process::Process() {}

Process::Process( const std::string& command, Uint32 options,
				  const std::unordered_map<std::string, std::string>& environment,
				  const std::string& workingDirectory, const size_t& bufferSize ) :
	mBufferSize( bufferSize ) {
	create( command, options, environment, workingDirectory );
}

Process::Process( const std::string& command, const std::vector<std::string>& args, Uint32 options,
				  const std::unordered_map<std::string, std::string>& environment,
				  const std::string& workingDirectory, const size_t& bufferSize ) :
	mBufferSize( bufferSize ) {
	create( command, args, options, environment, workingDirectory );
}

Process::~Process() {
	mShuttingDown = true;
	if ( isAlive() )
		kill();
	release();
}

bool Process::create( const std::string& command, Uint32 options,
					  const std::unordered_map<std::string, std::string>& environment,
					  const std::string& workingDirectory ) {
	std::vector<std::string> cmdArr = parseArgs( command );
	if ( cmdArr.empty() )
		return false;
	std::string cmd( cmdArr[0] );
	cmdArr.erase( cmdArr.begin() );
	return create( cmd, cmdArr, options, environment, workingDirectory );
}

bool Process::create( const std::string& command, const std::string& args, Uint32 options,
					  const std::unordered_map<std::string, std::string>& environment,
					  const std::string& workingDirectory ) {
	return create( command, parseArgs( args ), options, environment, workingDirectory );
}

bool Process::prepareCreate( Uint32 options ) {
	if ( ( options & InheritStdio ) && ( options & ( EnableAsync | CombinedStdoutStderr ) ) )
		return false;
	if ( mProcess ) {
		if ( !mKilled )
			return false;
		// A killed process keeps its pipes until its readers stopped.
		release();
	}
	// A reused Process starts over: a killed one would otherwise refuse to kill the new child
	// and stop its readers at once.
	mShuttingDown = false;
	mKilled = false;
	mKilling = false;
	mProcess = eeMalloc( sizeof( subprocess_s ) );
	memset( mProcess, 0, sizeof( subprocess_s ) );
	return true;
}

#if EE_PLATFORM == EE_PLATFORM_WIN
bool Process::createWindows( const std::string& command, const wchar_t* application,
							 std::wstring& commandLine, Uint32 options,
							 const std::unordered_map<std::string, std::string>& environment,
							 const std::string& workingDirectory ) {
	if ( !prepareCreate( options ) )
		return false;
	std::wstring block;
	if ( !environment.empty() )
		block = Sys::Windows::environment( environment, options & InheritEnvironment );
	const auto cwd = String( workingDirectory ).toWideString();
	if ( subprocess_create_native( commandLine.data(), options, application,
								   block.empty() ? nullptr : block.data(),
								   cwd.empty() ? nullptr : cwd.c_str(), PROCESS_PTR ) != 0 ) {
		release();
		return false;
	}
	mCmdLine = command;
	return true;
}
#endif

bool Process::create( const std::string& command, const std::vector<std::string>& cmdArr,
					  Uint32 options,
					  const std::unordered_map<std::string, std::string>& environment,
					  const std::string& workingDirectory ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	std::string resolved;
	if ( !environment.empty() && !FileSystem::fileExists( command ) ) {
		resolved = Sys::which( command );
		if ( resolved.empty() )
			return false;
	} else if ( ( options & UseAbsolutePath ) &&
				command.find_first_of( "\\/" ) == std::string::npos ) {
		resolved = Sys::which( command );
	}
	const auto& program = resolved.empty() ? command : resolved;
	SmallVector<std::string_view, 16> argv;
	argv.reserve( 1 + cmdArr.size() );
	argv.emplace_back( program );
	for ( const auto& arg : cmdArr )
		argv.emplace_back( arg );
	auto line = Windows::commandLine( std::span( argv.data(), argv.size() ) );
	return createWindows( program, nullptr, line, options, environment, workingDirectory );
#else
	if ( !prepareCreate( options ) )
		return false;
	std::vector<const char*> strings;
	std::string rcommand;
	if ( !environment.empty() ) {
		if ( FileSystem::fileExists( command ) ) {
			rcommand = command;
		} else {
			rcommand = Sys::which( command );
			if ( rcommand.empty() )
				return false;
		}
		std::vector<std::string> envArr;
		std::vector<const char*> envStrings;
		std::unordered_map<std::string, std::string> envVars;
		if ( options & Process::InheritEnvironment ) {
			envVars = Sys::getEnvironmentVariables();
			options &= ~Process::InheritEnvironment;
		}
		std::size_t deltaExtra = 0;
#if EE_PLATFORM == EE_PLATFORM_LINUX
		deltaExtra = isFlatpakEnv() ? 2 : 0;
#endif
		envArr.reserve( environment.size() + envVars.size() );
		strings.reserve( cmdArr.size() + 1 + deltaExtra );
		envStrings.reserve( envArr.size() + 1 );
#if EE_PLATFORM == EE_PLATFORM_LINUX
		if ( isFlatpakEnv() ) {
			strings.push_back( "/usr/bin/flatpak-spawn" );
			strings.push_back( "--host" );
		}
#endif
		strings.push_back( rcommand.c_str() );
		for ( size_t i = 0; i < cmdArr.size(); ++i )
			strings.push_back( cmdArr[i].c_str() );
		strings.push_back( NULL );

		// Set / Overwrite our envs
		for ( auto& pair : environment )
			envVars[pair.first] = std::move( pair.second );

		for ( const auto& pair : envVars ) {
			envArr.push_back( String::format( "%s=%s", pair.first.c_str(), pair.second.c_str() ) );
			envStrings.push_back( envArr[envArr.size() - 1].c_str() );
		}

		envStrings.push_back( NULL );
		mCmdLine = rcommand.empty() ? command : rcommand;

		auto ret = 0 == subprocess_create_ex( strings.data(), options, envStrings.data(),
											  !workingDirectory.empty() ? workingDirectory.c_str()
																		: nullptr,
											  PROCESS_PTR );
		return ret;
	}

#if EE_PLATFORM == EE_PLATFORM_LINUX
	if ( isFlatpakEnv() ) {
		strings.push_back( "/usr/bin/flatpak-spawn" );
		strings.push_back( "--host" );
	}
#endif

	if ( ( options & UseAbsolutePath ) && command.find_first_of( "\\/" ) == std::string::npos ) {
		rcommand = Sys::which( command );
		if ( !rcommand.empty() )
			strings.push_back( rcommand.c_str() );
		else
			strings.push_back( command.c_str() );
	} else {
		strings.push_back( command.c_str() );
	}

	for ( size_t i = 0; i < cmdArr.size(); ++i )
		strings.push_back( cmdArr[i].c_str() );
	strings.push_back( NULL );
	mCmdLine = rcommand.empty() ? command : rcommand;

	auto ret =
		0 == subprocess_create_ex( strings.data(), options, nullptr,
								   !workingDirectory.empty() ? workingDirectory.c_str() : nullptr,
								   PROCESS_PTR );
	return ret;
#endif
}

size_t Process::readAllStdOut( std::string& buffer, Time timeout ) {
	return readAll( buffer, false, timeout );
}

size_t Process::readStdOut( std::string& buffer ) {
	return readStdOut( (char* const)buffer.c_str(), buffer.size() );
}

size_t Process::readStdOut( char* const buffer, const size_t& size ) {
	eeASSERT( mProcess != nullptr );
	if ( !PROCESS_PTR->stdout_file )
		return 0;
	return subprocess_read_stdout( PROCESS_PTR, buffer, size );
}

size_t Process::readAllStdErr( std::string& buffer, Time timeout ) {
	return readAll( buffer, true, timeout );
}

size_t Process::readStdErr( std::string& buffer ) {
	return readStdErr( (char* const)buffer.c_str(), buffer.size() );
}

size_t Process::readStdErr( char* const buffer, const size_t& size ) {
	eeASSERT( mProcess != nullptr );
	if ( !PROCESS_PTR->stderr_file )
		return 0;
	return subprocess_read_stderr( PROCESS_PTR, buffer, size );
}

size_t Process::write( const char* buffer, const size_t& size ) {
	eeASSERT( mProcess != nullptr );
	eeASSERT( isAlive() );
	if ( mShuttingDown || !PROCESS_PTR->stdin_file )
		return 0;
	Lock l( mStdInMutex );
#ifdef EE_PLATFORM_POSIX
	const IgnorePipeSignal ignorePipeSignal( PROCESS_PTR->stdin_file );
#endif
	const unsigned written = subprocess_write_stdin( PROCESS_PTR, (char* const)buffer, size );
	return written == static_cast<unsigned>( -1 ) ? 0 : written;
}

size_t Process::write( const std::string& buffer ) {
	return write( buffer.c_str(), buffer.size() );
}

size_t Process::write( const std::string_view& buffer ) {
	return write( buffer.data(), buffer.size() );
}

bool Process::join( int* const returnCodeOut ) {
	if ( !mProcess )
		return false;
	int result = subprocess_join( PROCESS_PTR, returnCodeOut );
#ifdef EE_PLATFORM_POSIX
	// Signals (including debugger stops) can interrupt waitpid without the child exiting.
	// The subprocess implementation retains its child on EINTR, so the same join is retried.
	while ( result != 0 && errno == EINTR )
		result = subprocess_join( PROCESS_PTR, returnCodeOut );
#endif
	return result == 0;
}

bool Process::kill() {
	if ( mProcess == nullptr || mKilled || mKilling )
		return true;
	mKilling = true;
	mShuttingDown = true;
	subprocess_init_shutdown( PROCESS_PTR );
	if ( !PROCESS_PTR->alive )
		return false;
	const bool terminated = terminate();
	mKilled = true;
	// The readers may still be using the pipes. kill() never waits for them: a caller can hold
	// a lock that their callbacks take. They stop on their own (the child is gone and they
	// observe mShuttingDown), and release() frees the pipes once they did.
	if ( readersStopped() )
		release();
	return terminated;
}

#ifdef EE_PLATFORM_POSIX
static void reapChild( pid_t child ) {
	// SIGKILL is delivered asynchronously: wait for it briefly, then leave the wait to a thread
	// so that the caller never stalls on a child that is slow to exit.
	for ( int attempt = 0; attempt < 10; ++attempt ) {
		const pid_t result = waitpid( child, nullptr, WNOHANG );
		if ( result == child || ( result < 0 && errno != EINTR ) )
			return;
		if ( result == 0 )
			Sys::sleep( Milliseconds( 1 ) );
	}
	try {
		std::thread( [child] {
			while ( waitpid( child, nullptr, 0 ) < 0 && errno == EINTR ) {
			}
		} ).detach();
	} catch ( const std::system_error& ) {
		Log::error( "Process: could not start a thread to reap child %d", child );
	}
}
#endif

bool Process::terminate() {
#if EE_PLATFORM == EE_PLATFORM_WIN
	// subprocess_terminate() forgets the process handle without closing it, and destroy() only
	// closes the stdin handle along with it: hand it back for destroy().
	void* handle = PROCESS_PTR->hProcess;
	const int result = subprocess_terminate( PROCESS_PTR );
	PROCESS_PTR->hProcess = handle;
	return 0 == result;
#elif defined( EE_PLATFORM_POSIX )
	// subprocess_terminate() forgets the child without waiting for it, which would leave a
	// zombie until this process exits.
	const pid_t child = PROCESS_PTR->child;
	if ( child <= 0 )
		return false;
	const int result = subprocess_terminate( PROCESS_PTR );
	reapChild( child );
	return 0 == result;
#else
	return 0 == subprocess_terminate( PROCESS_PTR );
#endif
}

bool Process::readersStopped() const {
	return ( !mStdOutThread.joinable() || mStdOutDone ) &&
		   ( !mStdErrThread.joinable() || mStdErrDone );
}

void Process::stopReaders() {
	mShuttingDown = true;
#if EE_PLATFORM == EE_PLATFORM_WIN
	// A reader blocks in a pipe read until the pipe breaks, which a surviving grandchild holding
	// the pipe can postpone indefinitely. Cancel its read until it returns: a cancel that lands
	// before the reader issued its next read misses it, hence the retries.
	if ( mProcess ) {
		// _get_osfhandle() returns -1 (INVALID_HANDLE_VALUE) for a bad descriptor.
		auto handleOf = []( FILE* file ) -> void* {
			if ( !file )
				return nullptr;
			const intptr_t handle = _get_osfhandle( _fileno( file ) );
			return handle == -1 ? nullptr : reinterpret_cast<void*>( handle );
		};
		void* stdOut = handleOf( PROCESS_PTR->stdout_file );
		void* stdErr = handleOf( PROCESS_PTR->stderr_file );
		const auto readerIsRunning = []( const std::thread& thread,
										 const std::atomic<bool>& done ) {
			return thread.joinable() && !done && thread.get_id() != std::this_thread::get_id();
		};
		while ( readerIsRunning( mStdOutThread, mStdOutDone ) ||
				readerIsRunning( mStdErrThread, mStdErrDone ) ) {
			if ( stdOut )
				CancelIoEx( stdOut, nullptr );
			if ( stdErr && stdErr != stdOut )
				CancelIoEx( stdErr, nullptr );
			Sys::sleep( Milliseconds( 5 ) );
		}
	}
#endif
	// POSIX readers poll with a timeout and observe mShuttingDown.
	if ( mStdOutThread.joinable() )
		mStdOutThread.join();
	if ( mStdErrThread.joinable() )
		mStdErrThread.join();
}

void Process::release() {
	stopReaders();
	if ( mProcess ) {
		destroy();
		eeSAFE_FREE( mProcess );
	}
}

bool Process::destroy() {
	if ( mProcess == nullptr )
		return true;
	if ( mStdOutThread.joinable() || mStdErrThread.joinable() ) {
		// The readers use the pipes. Let them drain what an exited child wrote (they stop at the
		// end of the pipe), then stop them: a grandchild can keep the pipe open. Readers that
		// already ended are joined too, so that startAsyncRead() can start new ones.
		if ( !readersStopped() && !isAlive() ) {
			const auto until = MonotonicClock::now() + Seconds( 1 );
			while ( !readersStopped() && MonotonicClock::now() < until )
				Sys::sleep( Milliseconds( 1 ) );
		}
		stopReaders();
	}
	return 0 == subprocess_destroy( PROCESS_PTR );
}

bool Process::isAlive() {
	return mProcess && 0 != subprocess_alive( PROCESS_PTR );
}

FILE* Process::getStdIn() const {
	eeASSERT( mProcess != nullptr );
	return subprocess_stdin( PROCESS_PTR );
}

FILE* Process::getStdOut() const {
	eeASSERT( mProcess != nullptr );
	return subprocess_stdout( PROCESS_PTR );
}

FILE* Process::getStdErr() const {
	eeASSERT( mProcess != nullptr );
	return subprocess_stderr( PROCESS_PTR );
}

void Process::startShutdown() {
	mShuttingDown = true;
}

bool Process::isShuttingDown() const {
	return mShuttingDown;
}

bool Process::killed() const {
	return mKilled;
}

size_t Process::readAll( std::string& buffer, bool readErr, Time timeout ) {
	eeASSERT( mProcess != nullptr );
	if ( ( readErr && PROCESS_PTR->stderr_file == nullptr ) ||
		 ( !readErr && PROCESS_PTR->stdout_file == nullptr ) ) {
		return 0;
	}
	if ( buffer.empty() || buffer.size() < CHUNK_SIZE )
		buffer.resize( CHUNK_SIZE );
	size_t totalBytesRead = 0;
	Clock clock;
#if EE_PLATFORM == EE_PLATFORM_WIN
	while ( !mShuttingDown ) {
		unsigned n =
			readErr
				? subprocess_read_stderr( PROCESS_PTR, buffer.data() + totalBytesRead, CHUNK_SIZE )
				: subprocess_read_stdout( PROCESS_PTR, buffer.data() + totalBytesRead, CHUNK_SIZE );
		if ( n <= 0 ) {
			if ( !isAlive() || ( timeout != Time::Zero && clock.getElapsedTime() >= timeout ) )
				break;
			continue;
		}
		totalBytesRead += n;
		if ( totalBytesRead + CHUNK_SIZE > buffer.size() )
			buffer.resize( totalBytesRead + CHUNK_SIZE );
		clock.restart();
	}
#elif defined( EE_PLATFORM_POSIX )
	auto stdOutFd = fileno( readErr ? PROCESS_PTR->stderr_file : PROCESS_PTR->stdout_file );
	pollfd pollfd = {};
	pollfd.fd =
		fcntl( stdOutFd, F_SETFL, fcntl( stdOutFd, F_GETFL ) | O_NONBLOCK ) == 0 ? stdOutFd : -1;
	pollfd.events = POLLIN;
	buffer.resize( mBufferSize );
	bool anyOpen = pollfd.fd != -1;
	ssize_t n = 0;
	while ( anyOpen && !mShuttingDown ) {
		int res = poll( &pollfd, static_cast<nfds_t>( 1 ), 100 );
		if ( res <= 0 ) {
			if ( ( timeout != Time::Zero && clock.getElapsedTime() >= timeout ) ||
				 ( res < 0 && errno != EINTR ) || !isAlive() )
				break;
			continue;
		}
		anyOpen = false;
		clock.restart();
		if ( pollfd.revents & POLLIN ) {
			n = read( pollfd.fd, buffer.data() + totalBytesRead, CHUNK_SIZE );
			if ( n > 0 ) {
				totalBytesRead += n;
				if ( totalBytesRead + CHUNK_SIZE > buffer.size() )
					buffer.resize( totalBytesRead + CHUNK_SIZE );
			} else if ( n == 0 ||
						( n < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK ) ) {
				pollfd.fd = -1;
				continue;
			}
		}
		if ( pollfd.revents & ( POLLERR | POLLHUP | POLLNVAL ) ) {
			if ( pollfd.revents & POLLHUP ) {
				while ( ( n = read( pollfd.fd, buffer.data() + totalBytesRead, CHUNK_SIZE ) ) >
						0 ) {
					totalBytesRead += n;
					if ( totalBytesRead + CHUNK_SIZE > buffer.size() )
						buffer.resize( totalBytesRead + CHUNK_SIZE );
				}
			}
			pollfd.fd = -1;
			continue;
		}
		anyOpen = true;
	}
#endif
	buffer.resize( totalBytesRead );
	return totalBytesRead;
}

void Process::startAsyncRead( ReadFn readStdOut, ReadFn readStdErr ) {
	eeASSERT( mProcess != nullptr );
	if ( !PROCESS_PTR->stdout_file && !PROCESS_PTR->stderr_file )
		return;
	// The readers call both unconditionally: a missing one would throw std::bad_function_call
	// on the reader thread (terminating the program) as soon as the child wrote to that stream.
	auto ignore = []( const char*, size_t ) {};
	mReadStdOutFn = readStdOut ? std::move( readStdOut ) : ReadFn( ignore );
	mReadStdErrFn = readStdErr ? std::move( readStdErr ) : ReadFn( ignore );
	Log::info( "Process::startAsyncRead called for command: %s", mCmdLine );
#if EE_PLATFORM == EE_PLATFORM_WIN
	void* stdOutFd =
		SUBPROCESS_PTR_CAST( void*, _get_osfhandle( _fileno( PROCESS_PTR->stdout_file ) ) );
	void* stdErrFd =
		SUBPROCESS_PTR_CAST( void*, _get_osfhandle( _fileno( PROCESS_PTR->stderr_file ) ) );
	if ( stdOutFd ) {
		mStdOutDone = false;
		mStdOutThread = std::thread( [this]() {
			Log::info( "Process::startAsyncRead thread started for command: %s", mCmdLine );
			unsigned n;
			std::string buffer;
			buffer.resize( mBufferSize );
			while ( !mShuttingDown ) {
				n = subprocess_read_stdout( PROCESS_PTR, static_cast<char* const>( &buffer[0] ),
											mBufferSize );
				if ( n == 0 )
					break;
				if ( n < mBufferSize - 1 )
					buffer[n] = '\0';
				if ( !mShuttingDown )
					mReadStdOutFn( buffer.c_str(), static_cast<size_t>( n ) );
			}
			mStdOutDone = true;
		} );
	}
	if ( stdErrFd && stdErrFd != stdOutFd ) {
		mStdErrDone = false;
		mStdErrThread = std::thread( [this]() {
			unsigned n;
			std::string buffer;
			buffer.resize( mBufferSize );
			while ( !mShuttingDown ) {
				n = subprocess_read_stderr( PROCESS_PTR, static_cast<char* const>( &buffer[0] ),
											mBufferSize );
				if ( n <= 0 )
					break;
				if ( n < mBufferSize - 1 )
					buffer[n] = '\0';

				if ( !mShuttingDown )
					mReadStdErrFn( buffer.c_str(), static_cast<size_t>( n ) );
			}
			mStdErrDone = true;
		} );
	}
#elif defined( EE_PLATFORM_POSIX )
	// Read on the calling thread: the reader never touches the process state.
	const int stdOutFd = PROCESS_PTR->stdout_file ? fileno( PROCESS_PTR->stdout_file ) : 0;
	const int stdErrFd = PROCESS_PTR->stderr_file ? fileno( PROCESS_PTR->stderr_file ) : 0;
	mStdOutDone = false;
	mStdOutThread = std::thread( [this, stdOutFd, stdErrFd] {
		Log::info( "Process::startAsyncRead thread started for command: %s", mCmdLine );
		std::vector<pollfd> pollfds;
		std::bitset<2> fdIsStdOut;
		if ( stdOutFd ) {
			fdIsStdOut.set( pollfds.size() );
			pollfds.emplace_back(); // Get current flags
			int currentFlags = fcntl( stdOutFd, F_GETFL );
			if ( currentFlags == -1 ) {
				pollfds.back().fd = -1; // Invalid FD
				Log::error( "Process::startAsyncRead %s Failed to get flags for stdout fd",
							mCmdLine );
			} else {
				// Set non-blocking
				if ( fcntl( stdOutFd, F_SETFL, currentFlags | O_NONBLOCK ) == 0 ) {
					pollfds.back().fd = stdOutFd;
				} else {
					pollfds.back().fd = -1;
					Log::error( "Process::startAsyncRead %s Failed to set O_NONBLOCK on stdout",
								mCmdLine );
				}
			}
			pollfds.back().events = POLLIN;
		} else {
			Log::error( "Process::startAsyncRead %s has no stdout fd", mCmdLine );
		}

		if ( stdErrFd && stdOutFd != stdErrFd ) {
			pollfds.emplace_back();
			int currentFlags = fcntl( stdErrFd, F_GETFL );
			if ( currentFlags == -1 ) {
				pollfds.back().fd = -1; // Invalid FD
				Log::error( "Process::startAsyncRead %s Failed to get flags for stdout fd",
							mCmdLine );
			} else {
				// Set non-blocking
				if ( fcntl( stdErrFd, F_SETFL, currentFlags | O_NONBLOCK ) == 0 ) {
					pollfds.back().fd = stdErrFd;
				} else {
					pollfds.back().fd = -1;
					Log::error( "Process::startAsyncRead %s Failed to set O_NONBLOCK on stdout",
								mCmdLine );
				}
			}
			pollfds.back().events = POLLIN;
		} else if ( !stdErrFd ) {
			Log::error( "Process::startAsyncRead %s has no stderr fd", mCmdLine );
		}
		std::string buffer;
		buffer.resize( mBufferSize );
		bool anyOpen = !pollfds.empty();
		if ( !anyOpen ) {
			Log::error( "Process::startAsyncRead no fds open, aborting for command: %s", mCmdLine );
		} else {
			Log::info( "Process::startAsyncRead fds open, starting polling command: %s", mCmdLine );
		}

		while ( anyOpen && !mShuttingDown ) {
			int res = poll( pollfds.data(), static_cast<nfds_t>( pollfds.size() ), 100 );
			if ( res > 0 ) {
				anyOpen = false;
				for ( size_t i = 0; i < pollfds.size(); ++i ) {
					if ( pollfds[i].fd >= 0 ) {
						if ( pollfds[i].revents & POLLIN ) {
							const ssize_t n = read( pollfds[i].fd, &buffer[0], mBufferSize );
							if ( n > 0 ) {
								if ( n < static_cast<long>( mBufferSize - 1 ) )
									buffer[n] = '\0';
								if ( fdIsStdOut[i] )
									mReadStdOutFn( buffer.c_str(), static_cast<size_t>( n ) );
								else
									mReadStdErrFn( buffer.c_str(), static_cast<size_t>( n ) );
							} else if ( n == 0 || ( n < 0 && errno != EINTR && errno != EAGAIN &&
													errno != EWOULDBLOCK ) ) {
								Log::info(
									"Process::startAsyncRead %s read failed for fd: %d, read "
									"result was %d, errno is %d",
									mCmdLine, pollfds[i].fd, n, errno );
								pollfds[i].fd = -1;
								continue;
							}
						}
						if ( pollfds[i].revents & ( POLLERR | POLLHUP | POLLNVAL ) ) {
							if ( pollfds[i].revents & POLLHUP ) {
								ssize_t n = 0;
								while ( ( n = read( pollfds[i].fd, &buffer[0], mBufferSize ) ) >
										0 ) {
									if ( n < static_cast<long>( mBufferSize - 1 ) )
										buffer[n] = '\0';
									if ( fdIsStdOut[i] )
										mReadStdOutFn( buffer.c_str(), static_cast<size_t>( n ) );
									else
										mReadStdErrFn( buffer.c_str(), static_cast<size_t>( n ) );
								}
							}
							Log::info( "Process::startAsyncRead %s polling POLLHUP for fd: %d",
									   mCmdLine, pollfds[i].fd );
							pollfds[i].fd = -1;
							continue;
						}
						anyOpen = true;
					}
				}
			} else if ( res < 0 && errno != EINTR ) {
				Log::error( "Process::startAsyncRead polling interrupted for: %s", mCmdLine );
				break;
			}
		}

		Log::info( "Process::startAsyncRead polling ended for: %s, any open: %s, shutting down: %s",
				   mCmdLine, anyOpen ? "true" : "false", mShuttingDown ? "true" : "false" );
		mStdOutDone = true;
	} );
#endif
}

}} // namespace EE::System
