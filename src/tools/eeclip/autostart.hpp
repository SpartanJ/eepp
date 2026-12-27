#ifndef EECLIP_AUTOSTART_HPP
#define EECLIP_AUTOSTART_HPP

#include <string>
#include <string_view>

namespace EEClip::Autostart {

/** The Exec line of a desktop entry that starts a program with an option. */
std::string execLine( std::string_view program, std::string_view option );

/** Whether the desktop starts eeclip with the session. */
bool isEnabled();

/** Adds or removes the user's autostart entry. Returns false if it could not be changed. */
bool setEnabled( bool enabled );

} // namespace EEClip::Autostart

#endif
