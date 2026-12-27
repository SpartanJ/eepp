#include <eterm/terminal/programresume.hpp>

#include <algorithm>
#include <array>
#include <ctime>
#include <eepp/core/string.hpp>
#include <eepp/system/base64.hpp>
#include <eepp/system/fileinfo.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/sha256.hpp>
#include <eepp/system/uuid.hpp>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>

#if EE_PLATFORM == EE_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <eepp/system/process.hpp>
#include <windows.h>
#elif defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
#include <unistd.h>
#endif

using namespace EE;
using namespace EE::System;

namespace eterm::Terminal {

namespace {

template <typename T> T positiveDecimal( std::string_view text ) {
	if ( text.empty() || text.front() < '1' || text.front() > '9' )
		return 0;
	T value{};
	return String::fromString( value, text ) ? value : 0;
}

bool belongsTo( ProcessID pid, ProcessID ancestor ) {
	for ( unsigned depth = 0; pid > 1 && depth < 64; ++depth ) {
		const auto info = Sys::getProcessInfo( pid );
		if ( info.name.empty() )
			return false;
		if ( pid == ancestor )
			return true;
		if ( info.parentID == pid )
			break;
		pid = info.parentID;
	}
	return false;
}

bool decode( std::string_view encoded, std::string& text ) {
	return encoded.empty() ||
		   ( Base64::decode( encoded, text, Base64::DecodeMode::NoWhitespaceStrict ) !=
				 std::string::npos &&
			 ProgramResume::validText( text ) );
}

const std::string& executablePath() {
	static const auto path = Sys::getProcessFilePath();
	return path;
}

#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
// Strict lookup. On Windows only native executables, plus the npm cmd shim when allowed, are
// accepted: never other PATHEXT types such as .bat or .js.
std::string resolveExecutable( const std::string& name, bool allowCmd ) {
	auto path = Sys::which( name, {}, true );
#if EE_PLATFORM == EE_PLATFORM_WIN
	const auto extension = FileSystem::fileExtension( path );
	if ( extension != "exe" && !( allowCmd && extension == "cmd" ) )
		return {};
#else
	(void)allowCmd;
#endif
	return path;
}

struct TrustedProgram {
	std::string_view name;
	std::array<std::string_view, 2> options;
	bool ( *matches )( const std::vector<std::string>& ){ nullptr };
};

bool matchesOctoberSessionDirectory( const std::vector<std::string>& argv ) {
	return argv.size() == 5 && argv[1] == "--session-dir" &&
		   FileSystem::isAbsoluteLocalPath( argv[2] ) && argv[3] == "--session" &&
		   EE::System::UUID::isValidString( argv[4] );
}

bool matchesDockerAgentResume( const std::vector<std::string>& argv ) {
	size_t run = 1;
	if ( argv.size() == 6 && argv[1] == "--data-dir" && FileSystem::isAbsoluteLocalPath( argv[2] ) )
		run = 3;
	const auto& id = argv.back();
	return argv.size() == run + 3 && argv[run] == "run" && argv[run + 1] == "--resume-instance" &&
		   id.size() == 32 && id.find_first_not_of( "0123456789abcdef" ) == std::string::npos;
}

// Trusted commands identify an exact session or instance and use the application's PATH.
constexpr std::array<TrustedProgram, 7> TrustedPrograms{ {
	{ "pi", { "--session" } },
	{ "omp", { "--resume", "-r" } },
	{ "claude", { "--resume", "-r" } },
	{ "codex", { "resume" } },
	{ "agy", { "--conversation" } },
	{ "october", { "--session" }, matchesOctoberSessionDirectory },
	{ "docker-agent", {}, matchesDockerAgentResume },
} };

#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS
constexpr std::string_view DshResumeWrapper = "/usr/bin/env";

// DSH reports the Node entry point behind its npm launcher and exactly two environment settings.
std::string trustedDshResume( const std::vector<std::string>& argv ) {
	if ( argv.size() != 9 || !std::string_view( argv[1] ).starts_with( "DSH_HOME=" ) ||
		 ( argv[2] != "DSH_PI_TUI_BACKEND=daemon" && argv[2] != "DSH_PI_TUI_BACKEND=direct" ) ||
		 argv[5] != "--profile" || argv[7] != "--session" )
		return {};
	const auto& profile = argv[6];
	if ( profile.empty() || profile.front() == '-' || profile == "." || profile == ".." ||
		 profile.find_first_not_of(
			 "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_." ) !=
			 std::string::npos )
		return {};
	const auto id = std::string_view( argv[8] );
	const auto prefix = String::toLower( std::string( id.substr( 0, 8 ) ) );
	if ( prefix != "session-" && prefix != "session_" )
		return {};
	const auto digits = id.substr( 8 );
	if ( !EE::System::UUID::isValidString( digits ) &&
		 ( digits.size() != 32 ||
		   digits.find_first_not_of( "0123456789abcdefABCDEF" ) != std::string::npos ) )
		return {};
	const auto home = argv[1].substr( std::string_view( "DSH_HOME=" ).size() );
	auto configuredHome = Sys::getEnv( "DSH_HOME" );
	if ( configuredHome.empty() ) {
		configuredHome = Sys::getUserDirectory();
		if ( configuredHome.empty() )
			return {};
		FileSystem::dirAddSlashAtEnd( configuredHome );
		configuredHome += ".dsh";
	}
	// A report cannot select a different plug-in installation by changing DSH_HOME.
	if ( !FileSystem::isAbsoluteLocalPath( home ) || !FileSystem::isDirectory( home ) ||
		 FileSystem::getRealPath( home, true ) != FileSystem::getRealPath( configuredHome, true ) )
		return {};
	for ( const auto& [index, name] : { std::pair{ 3, "node" }, std::pair{ 4, "dsh" } } ) {
		const auto executable = resolveExecutable( name, false );
		if ( executable.empty() || argv[index] != FileSystem::getRealPath( executable, true ) )
			return {};
	}
	const auto wrapper = resolveExecutable( std::string( DshResumeWrapper ), false );
	return wrapper.empty() ? wrapper : FileSystem::getRealPath( wrapper, true );
}
#endif

// Returns the resolved executable when the report matches a built-in rule.
std::string trustedExecutable( const std::vector<std::string>& arguments ) {
	if ( arguments.empty() )
		return {};
	const auto& command = arguments[0];
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS
	if ( command == DshResumeWrapper )
		return trustedDshResume( arguments );
#endif
	const bool standalone = arguments.size() == 4 && arguments.back() == "--no-daemon" &&
							EE_PLATFORM != EE_PLATFORM_WIN;
	const bool uuidCommand = ( arguments.size() == 3 || standalone ) && !arguments[1].empty() &&
							 EE::System::UUID::isValidString( arguments[2] );
	const bool absolute = FileSystem::isAbsoluteLocalPath( command );
#if EE_PLATFORM == EE_PLATFORM_WIN
	const auto name = String::toLower( command );
#else
	const auto& name = command;
#endif
	for ( const auto& program : TrustedPrograms ) {
		const bool matchesOption = uuidCommand && ( !standalone || program.name == "codex" ) &&
								   std::find( program.options.begin(), program.options.end(),
											  arguments[1] ) != program.options.end();
		if ( !matchesOption && ( !program.matches || !program.matches( arguments ) ) )
			continue;
		std::string_view extension;
		if ( !absolute ) {
			if ( !std::string_view( name ).starts_with( program.name ) )
				continue;
			extension = std::string_view( name ).substr( program.name.size() );
#if EE_PLATFORM == EE_PLATFORM_WIN
			if ( !extension.empty() && extension != ".exe" && extension != ".cmd" )
				continue;
#else
			if ( !extension.empty() )
				continue;
#endif
		}
		const auto executable = resolveExecutable( std::string( program.name ), true );
		if ( executable.empty() )
			continue;
#if EE_PLATFORM == EE_PLATFORM_WIN
		if ( arguments.size() != 3 && FileSystem::fileExtension( executable ) == "cmd" )
			continue;
#endif
		const auto path = FileSystem::getRealPath( executable, true );
		if ( absolute && FileSystem::getRealPath( command, true ) != path )
			continue;
		if ( !extension.empty() && "." + FileSystem::fileExtension( path ) != extension )
			continue;
		return path;
	}
	return {};
}
#endif

void resumeProgram( nlohmann::json& value ) {
#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
	if ( !ProgramResume::validDescriptor( value ) ) {
		std::cerr << "Program resume: saved program resume is unavailable; opening a shell.\n";
		return;
	}
	const auto& cwd = value["cwd"].get_ref<const std::string&>();
#if EE_PLATFORM != EE_PLATFORM_WIN
	if ( !cwd.empty() && !FileSystem::changeWorkingDirectory( cwd ) ) {
		std::cerr
			<< "Program resume: could not enter the saved program directory; opening a shell.\n";
		return;
	}
#endif
	auto& arguments = value["argv"];
	const auto& command = arguments.front().get_ref<const std::string&>();
	std::string executable;
	if ( const auto trusted = value.find( "trusted_executable" ); trusted != value.end() ) {
		// The application's PATH selected this executable before any shell startup files ran.
		if ( !trusted->is_string() )
			return;
#if EE_PLATFORM == EE_PLATFORM_LINUX || EE_PLATFORM == EE_PLATFORM_MACOS
		if ( command == DshResumeWrapper ) {
			if ( arguments.size() != 9 )
				return;
			for ( const auto index : { 3, 4 } ) {
				const auto& path = arguments[index].get_ref<const std::string&>();
				if ( resolveExecutable( path, false ) != path ||
					 FileSystem::getRealPath( path, true ) != path )
					return;
			}
		}
#endif
		const auto& path = trusted->get_ref<const std::string&>();
		const auto resolved = resolveExecutable( path, true );
		if ( !resolved.empty() && FileSystem::isAbsoluteLocalPath( resolved ) &&
			 FileSystem::getRealPath( resolved, true ) == path )
			executable = path;
	} else {
		executable = resolveExecutable( command, false );
	}
	if ( !executable.empty() ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
		// The helper runs from the shell: the program must share the shell's console.
		if ( !GetConsoleCP() )
			AttachConsole( ATTACH_PARENT_PROCESS );
		if ( FileSystem::fileExtension( executable ) == "cmd" ) {
			// cmd syntax is used only for the npm shims of the built-in rules: a fixed option and a
			// UUID.
			if ( trustedExecutable( arguments.get<std::vector<std::string>>() ) != executable ||
				 executable.find_first_of( "%!\"\r\n" ) != std::string::npos )
				return;
			std::array<wchar_t, MAX_PATH> system;
			const auto length = GetSystemDirectoryW( system.data(), system.size() );
			if ( !length || length >= system.size() )
				return;
			const auto shell = String( system.data() ).toUtf8() + "\\cmd.exe";
			const auto commandLine = "cmd.exe /d /v:off /s /c \"\"" + executable + "\" " +
									 arguments[1].get_ref<const std::string&>() + ' ' +
									 arguments[2].get_ref<const std::string&>() + '"';
			std::string searchPath;
			String::splitCb(
				[&]( std::string_view directory ) {
					if ( directory.size() >= 2 && directory.front() == '"' &&
						 directory.back() == '"' )
						directory = directory.substr( 1, directory.size() - 2 );
					if ( FileSystem::isAbsoluteLocalPath( directory ) ) {
						if ( !searchPath.empty() )
							searchPath.push_back( ';' );
						searchPath.append( directory );
					}
					return true;
				},
				Sys::getEnv( "PATH" ), ";", "", "" );
			if ( !Sys::setEnv( "NoDefaultCurrentDirectoryInExePath", "1" ) ||
				 !Sys::setEnv( "PATH", searchPath.c_str() ) )
				return;
			if ( Process::Windows::runForeground( shell, String( commandLine ).toWideString(),
												  cwd ) )
				return;
		} else {
			std::array<std::string_view, ProgramResume::MaxArguments> argv;
			for ( size_t i = 0; i < arguments.size(); ++i )
				argv[i] = arguments[i].get_ref<const std::string&>();
			auto commandLine =
				Process::Windows::commandLine( std::span( argv.data(), arguments.size() ) );
			if ( Process::Windows::runForeground( executable, std::move( commandLine ), cwd ) )
				return;
		}
#else
		std::array<char*, ProgramResume::MaxArguments + 1> argv{};
		for ( size_t i = 0; i < arguments.size(); ++i )
			argv[i] = arguments[i].get_ref<std::string&>().data();
		// Replace the helper in the shell's foreground job and preserve argv[0] as reported.
		// execv does not run non-executable text through a shell or search the current directory.
		execv( executable.c_str(), argv.data() );
#endif
	}
	std::cerr << "Program resume: could not launch the saved program; opening a shell.\n";
#else
	(void)value;
#endif
}

} // namespace

void ProgramResumePreferences::load( const IniFile& ini, std::string_view section ) {
	bool trustedByDefault = false;
#if EE_PLATFORM == EE_PLATFORM_WIN
	trustedByDefault = !Sys::Windows::identity().elevated;
#elif defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	trustedByDefault = geteuid() != 0;
#endif
	trusted = ini.getValueB( section, "recover_trusted_programs", trustedByDefault );
	other = ini.getValueB( section, "recover_other_programs", false );
}

void ProgramResumePreferences::save( IniFile& ini, std::string_view section ) const {
	ini.setValueB( section, "recover_trusted_programs", trusted );
	ini.setValueB( section, "recover_other_programs", other );
}

std::string ProgramResume::createToken() {
	std::array<char, 32> bytes;
	std::string token;
	if ( !Sys::getRandomBytes( bytes.data(), bytes.size() ) ||
		 !Base64::encode( { bytes.data(), bytes.size() }, token ) )
		return {};
	token.pop_back(); // One padding byte for a 32-byte input.
	std::replace( token.begin(), token.end(), '+', '-' );
	std::replace( token.begin(), token.end(), '/', '_' );
	return token;
}

bool ProgramResume::validText( std::string_view text ) {
	if ( text.empty() )
		return true;
	if ( text.size() > MaxBodySize )
		return false;
	String::StringBaseType codepoints[MaxBodySize];
	const auto count = String::tryToUtf32( text, codepoints, MaxBodySize );
	return count && std::none_of( codepoints, codepoints + count,
								  []( auto c ) { return c < 0x20 || ( c >= 0x7f && c <= 0x9f ); } );
}

bool ProgramResume::validCommand( const std::string& command ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( command.find( '"' ) != std::string::npos || command.find( ':', 2 ) != std::string::npos )
		return false;
#endif
	return !command.empty() &&
		   ( FileSystem::isAbsoluteLocalPath( command ) ||
			 ( command.front() != '-' &&
			   command.find_first_of( EE_PLATFORM == EE_PLATFORM_WIN ? "/\\:" : "/\\" ) ==
				   std::string::npos ) );
}

ProgramResume::ProgramResume( std::string token ) : mToken( std::move( token ) ) {}

bool ProgramResume::report( std::string_view body, ProcessID shell ) {
	if ( mToken.empty() || body.size() > MaxBodySize )
		return false;
	const auto mac = body.rfind( ":mac=" );
	if ( mac == std::string_view::npos || body.size() - mac != 69 )
		return false;
	SHA256::Context hash;
	SHA256::init( hash );
	SHA256::update( hash, body.data(), mac + 1 );
	SHA256::update( hash, mToken.data(), mToken.size() );
	const auto digest = SHA256::result( hash ).toHexString();
	if ( !String::constantTimeEquals( digest.data(), body.substr( mac + 5 ) ) )
		return false;

	SmallVector<std::pair<std::string_view, std::string_view>, 8> fields;
	bool valid = true;
	std::string_view remaining = body.substr( 0, mac );
	do {
		const auto colon = remaining.find( ':' );
		const auto pair = remaining.substr( 0, colon );
		const auto equals = pair.find( '=' );
		const auto key = pair.substr( 0, equals );
		const auto value =
			equals == std::string_view::npos ? std::string_view{} : pair.substr( equals + 1 );
		valid &=
			equals != std::string_view::npos && !key.empty() && key != "mac" &&
			std::all_of( key.begin(), key.end(), []( char c ) { return c >= 'a' && c <= 'z'; } ) &&
			value.find_first_not_of(
				"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.,+/=-" ) ==
				std::string_view::npos &&
			std::none_of( fields.begin(), fields.end(),
						  [key]( const auto& field ) { return field.first == key; } );
		fields.emplace_back( key, value );
		if ( colon == std::string_view::npos )
			break;
		remaining.remove_prefix( colon + 1 );
	} while ( true );
	const auto find = [&fields]( std::string_view key ) -> std::optional<std::string_view> {
		for ( const auto& [name, value] : fields ) {
			if ( key == name )
				return value;
		}
		return {};
	};
	const Int64 now = std::time( nullptr );
	const auto time = positiveDecimal<Int64>( find( "time" ).value_or( "" ) );
	const auto pid = positiveDecimal<ProcessID>( find( "pid" ).value_or( "" ) );
	if ( !time || time < now - 60 || time > now + 60 || !pid ||
		 pid > std::numeric_limits<int>::max() || !shell )
		return false;
	const auto remove = [this, pid] {
		if ( mOwner != pid || !mRecord )
			return false;
		mRecord.reset();
		mOwner = 0;
		return true;
	};
	auto previous = std::find_if( mReports.begin(), mReports.end(),
								  [pid]( const ReportTime& entry ) { return entry.pid == pid; } );
	if ( previous != mReports.end() && time < previous->time )
		return false;
	if ( !belongsTo( pid, shell ) )
		return remove();
	if ( previous != mReports.end() ) {
		previous->time = time;
	} else {
		if ( mReports.size() == 64 ) {
			previous = std::min_element(
				mReports.begin(), mReports.end(),
				[]( const ReportTime& a, const ReportTime& b ) { return a.time < b.time; } );
			if ( previous->time >= now - 60 )
				return remove();
			*previous = { pid, time };
		} else {
			mReports.push_back( { pid, time } );
		}
	}
	const auto argv = find( "argv" );
	const auto clear = find( "clear" );
	if ( !valid || argv.has_value() == clear.has_value() )
		return remove();
	if ( const auto required = find( "need" ) ) {
		auto keys = *required;
		while ( true ) {
			const auto comma = keys.find( ',' );
			const auto key = keys.substr( 0, comma );
			if ( key != "pid" && key != "time" && key != "mac" && key != "argv" && key != "cwd" &&
				 key != "clear" && key != "need" )
				return remove();
			if ( comma == std::string_view::npos )
				break;
			keys.remove_prefix( comma + 1 );
		}
	}
	if ( clear )
		return remove(); // An invalid clear also rejects this owner's record.
	ProgramResumeRecord next;
	if ( const auto cwd = find( "cwd" );
		 cwd && ( !decode( *cwd, next.cwd ) || !FileSystem::isAbsoluteLocalPath( next.cwd ) ) )
		return remove();
	const size_t count = 1 + std::count( argv->begin(), argv->end(), ',' );
	if ( count > MaxArguments )
		return remove();
	next.argv.reserve( count );
	remaining = *argv;
	while ( true ) {
		const auto comma = remaining.find( ',' );
		if ( !decode( remaining.substr( 0, comma ), next.argv.emplace_back() ) )
			return remove();
		if ( comma == std::string_view::npos )
			break;
		remaining.remove_prefix( comma + 1 );
	}
	if ( !validCommand( next.argv.front() ) )
		return remove();
	if ( mOwner && mOwner != pid && belongsTo( pid, mOwner ) )
		return false;
	if ( next.cwd.empty() ) {
		auto cwd = Sys::getProcessWorkingDirectory( pid );
		if ( FileSystem::isAbsoluteLocalPath( cwd ) && validText( cwd ) &&
			 FileSystem::isDirectory( cwd ) )
			next.cwd = std::move( cwd );
	}
	mOwner = pid;
	mRecord = std::make_shared<const ProgramResumeRecord>( std::move( next ) );
	return true;
}

nlohmann::json ProgramResume::descriptor( const ProgramResumeRecord& record ) {
#if EE_PLATFORM == EE_PLATFORM_WIN
	return { { "version", 1 },
			 { "sid", Sys::Windows::identity().sid },
			 { "elevated", Sys::Windows::identity().elevated },
			 { "argv", record.argv },
			 { "cwd", record.cwd } };
#elif defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	return {
		{ "version", 1 }, { "uid", getuid() }, { "argv", record.argv }, { "cwd", record.cwd } };
#else
	(void)record;
	return {};
#endif
}

bool ProgramResume::validDescriptor( const nlohmann::json& value ) {
#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
	if ( !value.is_object() || !value.contains( "version" ) || value["version"] != 1 ||
		 !value.contains( "cwd" ) || !value["cwd"].is_string() || !value.contains( "argv" ) ||
		 !value["argv"].is_array() || value["argv"].empty() ||
		 value["argv"].size() > ProgramResume::MaxArguments )
		return false;
#if EE_PLATFORM == EE_PLATFORM_WIN
	if ( Sys::Windows::identity().sid.empty() || !value.contains( "sid" ) ||
		 value["sid"] != Sys::Windows::identity().sid || !value.contains( "elevated" ) ||
		 value["elevated"] != Sys::Windows::identity().elevated )
		return false;
#else
	if ( getuid() != geteuid() || getgid() != getegid() || !value.contains( "uid" ) ||
		 !value["uid"].is_number_unsigned() || value["uid"] != getuid() )
		return false;
#endif
	const auto& cwd = value["cwd"].get_ref<const std::string&>();
	if ( !ProgramResume::validText( cwd ) ||
		 ( !cwd.empty() &&
		   ( !FileSystem::isAbsoluteLocalPath( cwd ) || !FileSystem::isDirectory( cwd ) ) ) )
		return false;
	size_t size = cwd.size();
	for ( const auto& arg : value["argv"] ) {
		if ( !arg.is_string() )
			return false;
		const auto& text = arg.get_ref<const std::string&>();
		if ( text.size() > ProgramResume::MaxBodySize - size || !ProgramResume::validText( text ) )
			return false;
		size += text.size();
	}
	return ProgramResume::validCommand( value["argv"].front().get_ref<const std::string&>() );
#else
	(void)value;
	return false;
#endif
}

bool ProgramResume::canSave( const ProgramResumeRecord& record,
							 ProgramResumePreferences preferences ) {
#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
	return preferences.other ||
		   ( preferences.trusted && !trustedExecutable( record.argv ).empty() );
#else
	(void)record;
	(void)preferences;
	return false;
#endif
}

bool ProgramResume::prepareLaunch( std::unordered_map<std::string, std::string>& env,
								   const nlohmann::json& value,
								   ProgramResumePreferences preferences ) {
#if EE_PLATFORM == EE_PLATFORM_WIN || \
	( defined( EE_PLATFORM_POSIX ) && EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN )
	if ( !preferences.enabled() || !validDescriptor( value ) )
		return false;
	const auto& argv = value["argv"];
	std::string executable;
	if ( preferences.trusted || EE_PLATFORM == EE_PLATFORM_WIN )
		executable = trustedExecutable( argv.get<std::vector<std::string>>() );
	if ( ( executable.empty() && !preferences.other ) || !validText( executable ) )
		return false;
	auto launch = nlohmann::json{
		{ "version", value["version"] }, { "argv", argv }, { "cwd", value["cwd"] } };
#if EE_PLATFORM == EE_PLATFORM_WIN
	launch["sid"] = value["sid"];
	launch["elevated"] = value["elevated"];
#else
	launch["uid"] = value["uid"];
#endif
	if ( !executable.empty() )
		launch["trusted_executable"] = std::move( executable );
	auto request = launch.dump();
	if ( request.size() > 16384 )
		return false;
	const auto& helper = executablePath();
	if ( helper.empty() || !FileSystem::fileExists( helper ) )
		return false;
	env["ETERM_PROGRAM_RESUME"] = std::move( request );
	env["ETERM_PROGRAM_RESUME_HELPER"] = helper;
	env["ETERM_PROGRAM_RESUME_PARENT"] = std::to_string( Sys::getProcessID() );
	return true;
#else
	(void)env;
	(void)value;
	(void)preferences;
	return false;
#endif
}

void ProgramResume::clearLaunch( std::unordered_map<std::string, std::string>& env ) {
	for ( const auto* key :
		  { "ETERM_PROGRAM_RESUME", "ETERM_PROGRAM_RESUME_HELPER", "ETERM_PROGRAM_RESUME_PARENT" } )
		env.erase( key );
}

std::optional<int> ProgramResume::dispatch( int argc, char* argv[] ) {
	if ( argc != 2 || std::string_view( argv[1] ) != "--program-resume" ) {
		executablePath(); // Cache before a rebuild can replace the running executable.
		return {};
	}
	auto request = Sys::getEnv( "ETERM_PROGRAM_RESUME" );
	const auto app = positiveDecimal<ProcessID>( Sys::getEnv( "ETERM_PROGRAM_RESUME_PARENT" ) );
	Sys::unsetEnv( "ETERM_PROGRAM_RESUME" );
	Sys::unsetEnv( "ETERM_PROGRAM_RESUME_HELPER" );
	Sys::unsetEnv( "ETERM_PROGRAM_RESUME_PARENT" );
	const auto shell = Sys::getProcessInfo( Sys::getProcessID() ).parentID;
	if ( !app || !shell || request.empty() || request.size() > 16384 ||
		 Sys::getProcessInfo( shell ).parentID != app )
		return 1;
	auto value = nlohmann::json::parse( request, nullptr, false );
	resumeProgram( value );
	return 1;
}

} // namespace eterm::Terminal
