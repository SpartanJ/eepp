#include "autostart.hpp"

#include <eepp/core/string.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/log.hpp>
#include <eepp/system/sys.hpp>

namespace EEClip::Autostart {

using namespace EE;
using namespace EE::System;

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
	if ( !done )
		Log::warning( "eeclip could not change its autostart entry" );
	return done;
}

} // namespace EEClip::Autostart
