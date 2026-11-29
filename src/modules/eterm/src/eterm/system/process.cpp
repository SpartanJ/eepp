// The MIT License (MIT)

// Copyright (c) 2020 Fredrik A. Kristiansen

//  Permission is hereby granted, free of charge, to any person obtaining a
//  copy of this software and associated documentation files (the "Software"),
//  to deal in the Software without restriction, including without limitation
//  the rights to use, copy, modify, merge, publish, distribute, sublicense,
//  and/or sell copies of the Software, and to permit persons to whom the
//  Software is furnished to do so, subject to the following conditions:
//
//  The above copyright notice and this permission notice shall be included in
//  all copies or substantial portions of the Software.
//
//  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
//  OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
//  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
//  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
//  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
//  FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
//  DEALINGS IN THE SOFTWARE.

#include "shellintegration.hpp"
#include <eepp/core/small_vector.hpp>
#include <eepp/system/process.hpp>
#include <eepp/system/sys.hpp>
#include <eterm/terminal/programresume.hpp>

#ifndef _WIN32
#include <eepp/system/log.hpp>
#include <eepp/version.hpp>
#include <eterm/system/process.hpp>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined( __linux )
#include <pty.h>
#elif defined( __OpenBSD__ ) || defined( __NetBSD__ ) || defined( __APPLE__ )
#include <sys/errno.h>
#include <util.h>
#elif defined( __FreeBSD__ ) || defined( __DragonFly__ )
#include <libutil.h>
#include <sys/errno.h>
#endif

using namespace EE::System;

namespace eterm { namespace System {

Process::~Process() {
	if ( mPID != -1 ) {
		kill( mPID, SIGHUP );
	}
}

void Process::checkExitStatus() {
	if ( mStatus == ProcessStatus::EXITED ) {
		return;
	}
	int status = 0;
	int p = waitpid( mPID, &status, WNOHANG );
	if ( p < 0 ) {
		perror( "Process::checkExitStatus(waitpid)" );
	}
	if ( p == 0 ) {
		return;
	}
	mStatus = ProcessStatus::EXITED;
	mExitCode = WEXITSTATUS( status );
}

void Process::terminate() {
	if ( mStatus == ProcessStatus::EXITED ) {
		return;
	}
	if ( mPID != -1 ) {
		kill( mPID, SIGHUP );
		mExitCode = 1;
		mStatus = ProcessStatus::EXITED;
	}
}

void Process::waitForExit() {
	if ( mStatus == ProcessStatus::EXITED ) {
		return;
	}
	int status = 0;
	int p = waitpid( mPID, &status, 0 );
	if ( p < 0 ) {
		perror( "Process::waitForExit(waitpid)" );
		return;
	}
	mStatus = ProcessStatus::EXITED;
	mExitCode = WEXITSTATUS( status );
}

int Process::pid() {
	return mPID;
}

bool Process::hasExited() const {
	return mStatus == ProcessStatus::EXITED;
}

int Process::getExitCode() const {
	return mStatus == ProcessStatus::EXITED ? mExitCode : 255;
}

Process::Process( int pid ) : mPID( pid ) {}

struct ProcessLaunchData {
	std::string executable;
	std::string workingDirectory;
	std::vector<std::string> shellArguments; // Owns rewritten arguments until exec.
	std::vector<char*> arguments;
	std::vector<std::string> environmentStorage;
	std::vector<char*> environment;
};

static bool prepareProcessLaunch( const std::string& program, const std::vector<std::string>& args,
								  const std::string& workingDirectory,
								  const std::unordered_map<std::string, std::string>& env,
								  ProcessLaunchData& launch ) {
	long passwordBufferSize = sysconf( _SC_GETPW_R_SIZE_MAX );
	if ( passwordBufferSize < 0 )
		passwordBufferSize = 16384;
	std::vector<char> passwordBuffer( static_cast<size_t>( passwordBufferSize ) );
	struct passwd passwordData;
	struct passwd* passwordResult = nullptr;
	const int passwordError = getpwuid_r( getuid(), &passwordData, passwordBuffer.data(),
										  passwordBuffer.size(), &passwordResult );
	if ( passwordError || !passwordResult ) {
		if ( passwordError )
			fprintf( stderr, "getpwuid_r: %s\n", strerror( passwordError ) );
		else
			fprintf( stderr, "who are you?\n" );
		return false;
	}
	const struct passwd* pw = passwordResult;

	launch.executable = Sys::which( program );
	if ( launch.executable.empty() )
		launch.executable = program;
	launch.workingDirectory = workingDirectory.empty() ? pw->pw_dir : workingDirectory;

	auto environment = Sys::getEnvironmentVariables();
	Terminal::ProgramResume::clearLaunch( environment );
	environment.erase( "COLUMNS" );
	environment.erase( "LINES" );
	environment.erase( "TERMCAP" );
	environment["LOGNAME"] = pw->pw_name;
	environment["USER"] = pw->pw_name;
	const char* shell = getenv( "SHELL" );
	environment["SHELL"] = shell ? shell : ( pw->pw_shell[0] ? pw->pw_shell : program );
	environment["HOME"] = pw->pw_dir;
	environment["TERM"] = "xterm-256color";
	environment["TERM_PROGRAM"] = "eterm";
	environment["TERM_PROGRAM_VERSION"] = EE::Version::getVersionName( false );
	environment["COLORTERM"] = "24bit";
	for ( const auto& entry : env )
		environment[entry.first] = entry.second;
	if ( const auto token = environment.find( "OSC7577_TOKEN" );
		 token != environment.end() && token->second.empty() )
		environment.erase( token );

	launch.shellArguments = ShellIntegration::prepare( launch.executable, args, environment );
	const auto& arguments = launch.shellArguments.empty() ? args : launch.shellArguments;
	launch.arguments.reserve( arguments.size() + 2 );
	launch.arguments.emplace_back( const_cast<char*>( program.c_str() ) );
	for ( const auto& argument : arguments )
		launch.arguments.emplace_back( const_cast<char*>( argument.c_str() ) );
	launch.arguments.emplace_back( nullptr );

	launch.environmentStorage.reserve( environment.size() );
	for ( const auto& entry : environment )
		launch.environmentStorage.emplace_back( entry.first + "=" + entry.second );
	launch.environment.reserve( launch.environmentStorage.size() + 1 );
	for ( auto& entry : launch.environmentStorage )
		launch.environment.emplace_back( entry.data() );
	launch.environment.emplace_back( nullptr );
	return true;
}

static void resetSignalHandlers() {
	struct sigaction action;
	memset( &action, 0, sizeof( action ) );
	action.sa_handler = SIG_DFL;
	sigemptyset( &action.sa_mask );
	sigaction( SIGCHLD, &action, nullptr );
	sigaction( SIGHUP, &action, nullptr );
	sigaction( SIGINT, &action, nullptr );
	sigaction( SIGQUIT, &action, nullptr );
	sigaction( SIGTERM, &action, nullptr );
	sigaction( SIGALRM, &action, nullptr );
}

std::unique_ptr<Process> Process::createWithPipe( const std::string& /*program*/,
												  const std::vector<std::string>& /*args*/,
												  const std::string& /*workingDirectory*/,
												  std::unique_ptr<IPipe>& outPipe,
												  bool /*withStderr*/ ) {
	outPipe = nullptr;
	return nullptr;
}

std::unique_ptr<Process>
Process::createWithPseudoTerminal( const std::string& program, const std::vector<std::string>& args,
								   const std::string& workingDirectory,
								   Terminal::PseudoTerminal& pseudoTerminal,
								   const std::unordered_map<std::string, std::string>& env ) {
	// The calling process may already contain other threads. Prepare every allocation and libc
	// lookup before fork: the child may safely call only async-signal-safe operations until exec
	// replaces the inherited multithreaded process image.
	ProcessLaunchData launch;
	if ( !prepareProcessLaunch( program, args, workingDirectory, env, launch ) )
		return nullptr;

	int pid = fork();
	if ( pid == -1 ) {
		fprintf( stderr, "Failed to fork process\n" );
		return nullptr;
	} else if ( pid == 0 ) {
		const int master = (int)pseudoTerminal.mMaster;
		const int slave = (int)pseudoTerminal.mSlave;
		if ( setsid() < 0 || dup2( slave, STDIN_FILENO ) < 0 || dup2( slave, STDOUT_FILENO ) < 0 ||
			 dup2( slave, STDERR_FILENO ) < 0 ) {
			_exit( 1 );
		}

		if ( ioctl( slave, TIOCSCTTY, NULL ) < 0 )
			_exit( 1 );

		if ( slave > STDERR_FILENO )
			close( slave );
		if ( master > STDERR_FILENO )
			close( master );
		if ( chdir( launch.workingDirectory.c_str() ) < 0 )
			_exit( 1 );

#ifdef __OpenBSD__
		if ( pledge( "stdio proc exec", NULL ) == -1 )
			_exit( 1 );
#endif
		resetSignalHandlers();
		execve( launch.executable.c_str(), launch.arguments.data(), launch.environment.data() );
		_exit( 1 );
	} else {
		pseudoTerminal.mSlave.release();
		return std::unique_ptr<Process>( new Process( pid ) );
	}
	return nullptr;
}

}} // namespace eterm::System

#else

#include <assert.h>
#include <eepp/version.hpp>
#include <eterm/system/pipe.hpp>
#include <eterm/system/process.hpp>
#include <eterm/terminal/windowserrors.hpp>
#include <sstream>
#define NTDDI_VERSION NTDDI_WIN10_RS5
#ifdef _WIN32_WINDOWS
#undef _WIN32_WINDOWS
#endif
#ifdef _WIN32_WINNT
#undef _WIN32_WINNT
#endif
#ifdef WINVER
#undef WINVER
#endif
#define _WIN32_WINDOWS 0x0602
#define _WIN32_WINNT 0x0602
#define WINVER 0x0602
#include <windows.h>

using namespace EE;
using namespace EE::System;

namespace eterm { namespace System {

#define HANDLE_WIN_ERR( err ) HRESULT_FROM_WIN32( err ), PrintWinApiError( err )

Process::Process( AutoHandle&& hProcess, void* lpAttributeList, int pid ) :
	mStatus( ProcessStatus::RUNNING ),
	mExitCode( 1 ),
	mLeaveRunning( false ),
	mProcessHandle( std::move( hProcess ) ),
	mLpAttributeList( lpAttributeList ),
	mPID( pid ) {}

Process::~Process() {
	if ( mLpAttributeList ) {
		DeleteProcThreadAttributeList( (LPPROC_THREAD_ATTRIBUTE_LIST)mLpAttributeList );
		HeapFree( GetProcessHeap(), 0, mLpAttributeList );
	}
	if ( !mLeaveRunning ) {
		terminate();
	}
}

std::intptr_t Process::getWaitHandle() const {
	return mProcessHandle.handle() ? reinterpret_cast<std::intptr_t>( mProcessHandle.handle() )
								   : -1;
}

void Process::checkExitStatus() {
	if ( mStatus == ProcessStatus::RUNNING ) {
		DWORD exitCode;
		if ( GetExitCodeProcess( (HANDLE)mProcessHandle, &exitCode ) && exitCode != STILL_ACTIVE ) {
			mStatus = ProcessStatus::EXITED;
			mExitCode = (int)exitCode;
		}
	}
}

bool Process::hasExited() const {
	return mStatus == ProcessStatus::EXITED;
}

int Process::getExitCode() const {
	return mStatus == ProcessStatus::EXITED ? mExitCode : STILL_ACTIVE;
}

void Process::terminate() {
	if ( mStatus == ProcessStatus::RUNNING ) {
		TerminateProcess( (HANDLE)mProcessHandle, EXIT_FAILURE );
		mExitCode = EXIT_FAILURE;
		mStatus = ProcessStatus::EXITED;
		mProcessHandle.release();
	}
}

void Process::waitForExit() {
	checkExitStatus();

	if ( mStatus == ProcessStatus::RUNNING ) {
		WaitForSingleObject( (HANDLE)mProcessHandle, INFINITE );
	}
}

std::unique_ptr<Process> Process::createWithPipe( const std::string& program,
												  const std::vector<std::string>& args,
												  const std::string& workingDirectory,
												  std::unique_ptr<IPipe>& outPipe,
												  bool withStderr ) {
	outPipe = nullptr;

	SECURITY_ATTRIBUTES saAttr;
	ZeroMemory( &saAttr, sizeof( saAttr ) );
	saAttr.nLength = sizeof( saAttr );
	saAttr.bInheritHandle = TRUE;
	saAttr.lpSecurityDescriptor = NULL;

	AutoHandle g_hChildStd_IN_Rd{};
	AutoHandle g_hChildStd_IN_Wr{};
	AutoHandle g_hChildStd_OUT_Rd{};
	AutoHandle g_hChildStd_OUT_Wr{};

	if ( !CreatePipe( g_hChildStd_OUT_Rd.get(), g_hChildStd_OUT_Wr.get(), &saAttr, 0 ) ) {
		fprintf( stderr, "Failed to create pipe (Stdout)\n" );
		return nullptr;
	}

	if ( !SetHandleInformation( (HANDLE)g_hChildStd_OUT_Rd, HANDLE_FLAG_INHERIT, 0 ) ) {
		fprintf( stderr, "Failed to set handle information (Stdout)\n" );
		return nullptr;
	}

	if ( !CreatePipe( g_hChildStd_IN_Rd.get(), g_hChildStd_IN_Wr.get(), &saAttr, 0 ) ) {
		fprintf( stderr, "Failed to create pipe (Stdin)\n" );
		return nullptr;
	}

	if ( !SetHandleInformation( (HANDLE)g_hChildStd_IN_Wr, HANDLE_FLAG_INHERIT, 0 ) ) {
		fprintf( stderr, "Failed to set handle information (Stdin)\n" );
		return nullptr;
	}

	PROCESS_INFORMATION piProcInfo;
	STARTUPINFOW siStartInfo;

	ZeroMemory( &piProcInfo, sizeof( PROCESS_INFORMATION ) );
	ZeroMemory( &siStartInfo, sizeof( STARTUPINFOW ) );

	siStartInfo.cb = sizeof( STARTUPINFOW );
	siStartInfo.hStdError = withStderr ? (HANDLE)g_hChildStd_OUT_Wr : INVALID_HANDLE_VALUE;
	siStartInfo.hStdOutput = (HANDLE)g_hChildStd_OUT_Wr;
	siStartInfo.hStdInput = (HANDLE)g_hChildStd_IN_Rd;
	siStartInfo.dwFlags |= STARTF_USESTDHANDLES;

	std::ostringstream oss;
	oss << '"' << program << '"';
	for ( auto& arg : args ) {
		oss << ' ' << arg;
	}
	std::wstring commandLine = String( oss.str() ).toWideString();

	std::vector<wchar_t> cmdLineMutable( commandLine.begin(), commandLine.end() );
	cmdLineMutable.push_back( 0 );

	std::wstring workingDir = String( workingDirectory ).toWideString();

	if ( CreateProcessW( NULL, (LPWSTR)cmdLineMutable.data(), NULL, NULL, TRUE, 0, NULL,
						 workingDir.empty() ? NULL : workingDir.c_str(), &siStartInfo,
						 &piProcInfo ) ) {
		std::unique_ptr<Pipe> pipe = std::unique_ptr<Pipe>(
			new Pipe( std::move( g_hChildStd_OUT_Rd ), std::move( g_hChildStd_IN_Wr ) ) );
		outPipe = std::move( pipe );

		AutoHandle hProcess{ piProcInfo.hProcess };
		AutoHandle hThread{ piProcInfo.hThread };

		return std::unique_ptr<Process>(
			new Process( std::move( hProcess ), NULL, piProcInfo.dwProcessId ) );
	}

	PrintWinApiError( GetLastError() );

	return nullptr;
}

std::unique_ptr<Process>
Process::createWithPseudoTerminal( const std::string& program, const std::vector<std::string>& args,
								   const std::string& workingDirectory,
								   Terminal::PseudoTerminal& pseudoTerminal,
								   const std::unordered_map<std::string, std::string>& env ) {
	HRESULT hr{ E_UNEXPECTED };

	AutoHandle hProcess{};
	AutoHandle hThread{};

	STARTUPINFOEXW startupInfo{};
	startupInfo.StartupInfo.cb = sizeof( STARTUPINFOEXW );
	startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	startupInfo.StartupInfo.hStdInput = INVALID_HANDLE_VALUE;
	startupInfo.StartupInfo.hStdOutput = INVALID_HANDLE_VALUE;
	startupInfo.StartupInfo.hStdError = INVALID_HANDLE_VALUE;

	PROCESS_INFORMATION piClient{};

	auto shellEnvironment = env;
	shellEnvironment.try_emplace( "WSLENV", "TERM/u" );
	shellEnvironment.try_emplace( "TERM", "xterm-256color" );
	shellEnvironment.try_emplace( "COLORTERM", "24bit" );
	shellEnvironment.try_emplace( "TERM_PROGRAM", "eterm" );
	shellEnvironment.try_emplace( "TERM_PROGRAM_VERSION", Version::getVersionName( false ) );
	const auto shellArguments = ShellIntegration::prepare( program, args, shellEnvironment );
	if ( const auto token = shellEnvironment.find( "OSC7577_TOKEN" );
		 token != shellEnvironment.end() && token->second.empty() )
		shellEnvironment.erase( token );
	constexpr std::string_view removed[]{ "ETERM_PROGRAM_RESUME", "ETERM_PROGRAM_RESUME_HELPER",
										  "ETERM_PROGRAM_RESUME_PARENT", "OSC7577_TOKEN" };
	auto environment = Sys::Windows::environment( shellEnvironment, true, removed );
	std::wstring commandLine;
	if ( shellArguments.empty() ) {
		std::ostringstream oss;
		oss << '"' << program << '"';
		for ( const auto& argument : args )
			oss << ' ' << argument;
		commandLine = String( oss.str() ).toWideString();
	} else {
		SmallVector<std::string_view, 8> argv;
		argv.emplace_back( program );
		for ( const auto& argument : shellArguments )
			argv.emplace_back( argument );
		commandLine =
			EE::System::Process::Windows::commandLine( std::span( argv.data(), argv.size() ) );
	}
	auto workingDir = String( workingDirectory ).toWideString();

	SIZE_T bytesRequired = 0;
	InitializeProcThreadAttributeList( NULL, 1, 0, &bytesRequired );

	startupInfo.lpAttributeList =
		(PPROC_THREAD_ATTRIBUTE_LIST)HeapAlloc( GetProcessHeap(), 0, bytesRequired );

	if ( !startupInfo.lpAttributeList ) {
		Log::error( "HeapAlloc failed for attribute list." );
		goto fail;
	}

	if ( !InitializeProcThreadAttributeList( startupInfo.lpAttributeList, 1, 0, &bytesRequired ) ) {
		Log::error( "InitializeProcThreadAttributeList failed." );
		goto fail;
	}

	if ( !UpdateProcThreadAttribute( startupInfo.lpAttributeList, 0,
									 PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE, pseudoTerminal.mPHPC,
									 sizeof( HPCON ), NULL, NULL ) ) {
		Log::error( "UpdateProcThreadAttribute failed." );
		goto fail;
	}

	hr = CreateProcessW(
			 NULL,				 // No module name - use Command Line
			 commandLine.data(), // Must be a mutable buffer to prevent ERROR_INSUFFICIENT_BUFFER
			 NULL,				 // Process handle not inheritable
			 NULL,				 // Thread handle not inheritable
			 FALSE,				 // Inherit handles
			 EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, environment.data(),
			 workingDir.empty() ? NULL : workingDir.c_str(), // Use parent's starting directory
			 &startupInfo.StartupInfo,						 // Pointer to STARTUPINFO
			 &piClient )									 // Pointer to PROCESS_INFORMATION
			 ? S_OK
			 : HANDLE_WIN_ERR( GetLastError() );

	if ( hr != S_OK ) {
		Log::error( "CreateProcessW failed\n" );
		goto fail;
	}

	hProcess = AutoHandle( piClient.hProcess );
	hThread = AutoHandle( piClient.hThread );

	pseudoTerminal.mAttached = true;

	return std::unique_ptr<Process>(
		new Process( std::move( hProcess ), startupInfo.lpAttributeList, piClient.dwProcessId ) );
fail:
	if ( startupInfo.lpAttributeList ) {
		DeleteProcThreadAttributeList( startupInfo.lpAttributeList );
		HeapFree( GetProcessHeap(), 0, startupInfo.lpAttributeList );
	}
	return std::unique_ptr<Process>();
}

int Process::pid() {
	return mPID;
}

}} // namespace eterm::System

#endif
