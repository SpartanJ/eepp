#include "autostart.hpp"

#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>

#if EE_PLATFORM == EE_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif EE_PLATFORM == EE_PLATFORM_HAIKU
#include <cerrno>
#include <unistd.h>
#endif

namespace EEClip::Autostart {

using namespace EE;
using namespace EE::System;

namespace {

bool reported( bool done ) {
	if ( !done )
		Log::warning( "eeclip could not change its autostart entry" );
	return done;
}

} // namespace

std::string execLine( std::string_view program, std::string_view option ) {
	// Exec is unescaped twice: as a string of the file, and then as a quoted argument.
	std::string line = "Exec=\"";
	for ( const char c : program ) {
		if ( c == '\\' )
			line += "\\\\\\\\";
		else if ( c == '"' || c == '`' || c == '$' )
			line.append( "\\\\" ) += c;
		else if ( c == '%' )
			line += "%%";
		else
			line += c;
	}
	return line.append( "\" " ).append( option );
}

#if EE_PLATFORM == EE_PLATFORM_WIN

namespace {

constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
/** Where the Task Manager and the Settings turn an entry off, instead of deleting it. */
constexpr wchar_t ApprovedKey[] =
	L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t ValueName[] = L"eeclip";

bool removeValue( const wchar_t* key ) {
	const auto status = RegDeleteKeyValueW( HKEY_CURRENT_USER, key, ValueName );
	return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
}

} // namespace

bool isEnabled() {
	if ( RegGetValueW( HKEY_CURRENT_USER, RunKey, ValueName, RRF_RT_REG_SZ, nullptr, nullptr,
					   nullptr ) != ERROR_SUCCESS )
		return false;
	BYTE state[12];
	DWORD size = sizeof( state );
	// The first byte is odd if the user turned it off.
	return RegGetValueW( HKEY_CURRENT_USER, ApprovedKey, ValueName, RRF_RT_REG_BINARY, nullptr,
						 state, &size ) != ERROR_SUCCESS ||
		   !( state[0] & 1 );
}

bool setEnabled( bool enabled ) {
	if ( !enabled )
		return reported( removeValue( RunKey ) );
	const auto program = String::fromUtf8( Sys::getProcessFilePath() ).toWideString();
	const auto command = L"\"" + program + L"\" --tray";
	return reported( !program.empty() && removeValue( ApprovedKey ) &&
					 RegSetKeyValueW( HKEY_CURRENT_USER, RunKey, ValueName, REG_SZ, command.c_str(),
									  static_cast<DWORD>( ( command.size() + 1 ) *
														  sizeof( wchar_t ) ) ) == ERROR_SUCCESS );
}

#elif EE_PLATFORM == EE_PLATFORM_MACOS

namespace {

constexpr std::string_view AgentName{ "dev.ensoft.eeclip" };

/** The directory of the agents that macOS starts when the user logs in. */
std::string directory() {
	auto path = Sys::getEnv( "HOME" );
	return path.empty() ? path : path + "/Library/LaunchAgents/";
}

std::string entryPath() {
	const auto path = directory();
	return path.empty() ? path : path + std::string( AgentName ) + ".plist";
}

std::string escapeXml( std::string text ) {
	String::replaceAll( text, "&", "&amp;" );
	String::replaceAll( text, "<", "&lt;" );
	String::replaceAll( text, ">", "&gt;" );
	return text;
}

} // namespace

bool isEnabled() {
	const auto path = entryPath();
	return !path.empty() && FileSystem::fileExists( path );
}

bool setEnabled( bool enabled ) {
	const auto path = entryPath();
	if ( path.empty() )
		return false;
	if ( !enabled )
		return reported( !FileSystem::fileExists( path ) || FileSystem::fileRemove( path ) );
	const auto program = Sys::getProcessFilePath();
	FileSystem::makeDir( directory(), true );
	return reported( !program.empty() &&
					 FileSystem::fileWriteAtomic(
						 path, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
							   "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
							   "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
							   "<plist version=\"1.0\">\n<dict>\n"
							   "\t<key>Label</key>\n\t<string>" +
								   std::string( AgentName ) +
								   "</string>\n"
								   "\t<key>ProgramArguments</key>\n\t<array>\n\t\t<string>" +
								   escapeXml( program ) +
								   "</string>\n\t\t<string>--tray</string>\n\t</array>\n"
								   "\t<key>RunAtLoad</key>\n\t<true/>\n"
								   "\t<key>ProcessType</key>\n\t<string>Interactive</string>\n"
								   "</dict>\n</plist>\n" ) );
}

#elif EE_PLATFORM == EE_PLATFORM_HAIKU

namespace {

/** Haiku opens what is in this directory when it starts, without options. */
std::string directory() {
	auto path = Sys::getConfigPath( "boot/launch" );
	if ( !path.empty() )
		FileSystem::dirAddSlashAtEnd( path );
	return path;
}

std::string entryPath() {
	const auto path = directory();
	return path.empty() ? path : path + "eeclip";
}

} // namespace

bool isEnabled() {
	// The link may point to a program that is gone.
	const auto path = entryPath();
	return !path.empty() && FileSystem::fileExists( path );
}

bool setEnabled( bool enabled ) {
	const auto path = entryPath();
	if ( path.empty() )
		return false;
	const bool removed = unlink( path.c_str() ) == 0 || errno == ENOENT;
	if ( !enabled )
		return reported( removed );
	const auto program = Sys::getProcessFilePath();
	FileSystem::makeDir( directory(), true );
	return reported( removed && !program.empty() && symlink( program.c_str(), path.c_str() ) == 0 );
}

#else

namespace {

std::string directory() {
	auto path = Sys::getConfigPath( "autostart" );
	if ( !path.empty() )
		FileSystem::dirAddSlashAtEnd( path );
	return path;
}

std::string entryPath() {
	const auto path = directory();
	return path.empty() ? path : path + "eeclip.desktop";
}

} // namespace

bool isEnabled() {
	const auto path = entryPath();
	std::string entry;
	if ( path.empty() || !FileSystem::fileExists( path ) || !FileSystem::fileGet( path, entry ) )
		return false;
	// Desktops turn an entry off with these keys instead of deleting it.
	for ( const auto& line : String::split( entry, '\n' ) ) {
		if ( line == "Hidden=true" || line == "X-GNOME-Autostart-enabled=false" )
			return false;
	}
	return true;
}

bool setEnabled( bool enabled ) {
	const auto path = entryPath();
	if ( path.empty() )
		return false;
	bool done;
	if ( enabled ) {
		// Inside an AppImage the process runs from a temporary mount.
		auto program = Sys::getEnv( "APPIMAGE" );
		if ( program.empty() )
			program = Sys::getProcessFilePath();
		FileSystem::makeDir( directory(), true );
		done = !program.empty() &&
			   FileSystem::fileWriteAtomic( path, "[Desktop Entry]\nType=Application\nName=eeclip\n"
												  "Icon=eeclip\nTerminal=false\n" +
													  execLine( program, "--tray" ) + '\n' );
	} else {
		done = !FileSystem::fileExists( path ) || FileSystem::fileRemove( path );
	}
	return reported( done );
}

#endif

} // namespace EEClip::Autostart
