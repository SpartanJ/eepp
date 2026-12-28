#ifndef EECLIP_PREFERENCES_HPP
#define EECLIP_PREFERENCES_HPP

#include "../guipreferences.hpp"
#include <eepp/system/inifile.hpp>
#include <string>

namespace EEClip {

using namespace EE;

/** How the history is kept after quitting. */
enum class SaveHistory : Uint8 { No, Encrypted, Plain };

struct Preferences {
	/** Without useConfig the defaults apply and nothing is saved. */
	explicit Preferences( bool useConfig );

	void save();

	static constexpr int MinMenuEntries{ 5 };

	static constexpr int MaxMenuEntries{ 30 };

	/** The directory with the user's own interface themes. */
	std::string themesPath() const;

	GuiPreferences gui;
	std::string shortcut{ "Ctrl+Alt+V" };
	unsigned historySize{};
	/** Rows of the menu before it scrolls. */
	unsigned menuEntries{};
	SaveHistory saveHistory{ SaveHistory::No };
	/** Ask for the password of the saved history when the application starts. */
	bool unlockAtStart{};
	bool captureSelection{};
	bool captureImages{ true };
	bool captureFiles{ true };
	/** Keep the contents of the clipboard when the application that copied them quits. */
	bool keepContents{};
	bool tray{ true };
	bool useShortcut{ true };

  private:
	std::string mDirectory;
	System::IniFile mIni;
};

} // namespace EEClip

#endif
