#ifndef ECODE_KEYBINDINGSCONTROLLER_HPP
#define ECODE_KEYBINDINGSCONTROLLER_HPP

#include <eepp/ui/keyboardshortcut.hpp>
#include <eepp/ui/tools/keybindingsconfig.hpp>
#include <map>
#include <string>
#include <unordered_map>

using namespace EE;
using namespace EE::UI;
using namespace EE::UI::Tools;

namespace ecode {

class App;

/** Loads the keybindings file and holds the shortcuts of every context. */
class KeybindingsController {
  public:
	using Bindings = std::unordered_map<std::string, std::string>;

	explicit KeybindingsController( App* app ) : mApp( app ) {}

	/** @return False when the file can't be used: the active keybindings are kept. */
	bool load( bool defaultsOnly = false );

	/** Load the file again and update the open editors, terminals and search bars. */
	bool reload();

	void setPath( std::string path ) { mKeybindingsPath = std::move( path ); }

	const std::string& getPath() const { return mKeybindingsPath; }

	/** Last loading problem. It can happen before there is a UI to report it. */
	const std::string& getError() const { return mKeybindingsError; }

	std::string getKeybind( const std::string& command ) const;

	const KeyBindings::ShortcutMap& getRealDefaultKeybindings();

	KeyBindings::ShortcutMap getDefaultKeybindings();

	KeyBindings::ShortcutMap getLocalKeybindings();

	std::map<std::string, std::string> getMigrateKeybindings();

	Bindings getDefaultSearchKeybindings( const std::string& context );

	const KeyBindings::ShortcutMap& getRealLocalKeybindings() const {
		return mRealLocalKeybindings;
	}

	const KeyBindings::ShortcutMap& getRealSplitterKeybindings() const {
		return mRealSplitterKeybindings;
	}

	const KeyBindings::ShortcutMap& getRealTerminalKeybindings() const {
		return mRealTerminalKeybindings;
	}

	const KeybindingsConfig::Section& getTerminalKeybindings() const {
		return mTerminalKeybindings;
	}

	const Bindings& getEditorKeybindings() const { return mKeybindings; }

	const Bindings& getGlobalSearchKeybindings() const { return mGlobalSearchKeybindings; }

	const Bindings& getDocumentSearchKeybindings() const { return mDocumentSearchKeybindings; }

	const Bindings& getStatusBarKeybindings() const { return mStatusBarKeybindings; }

	const Bindings& getMousebindings() const { return mMousebindings; }

  private:
	App* mApp{ nullptr };
	std::string mKeybindingsPath;
	std::string mKeybindingsError;
	Bindings mKeybindings;
	Bindings mKeybindingsInvert;
	Bindings mGlobalSearchKeybindings;
	Bindings mDocumentSearchKeybindings;
	Bindings mStatusBarKeybindings;
	Bindings mMousebindings;
	Bindings mMousebindingsInvert;
	KeyBindings::ShortcutMap mRealLocalKeybindings;
	KeyBindings::ShortcutMap mRealSplitterKeybindings;
	KeyBindings::ShortcutMap mRealTerminalKeybindings;
	KeyBindings::ShortcutMap mRealDefaultKeybindings;
	KeybindingsConfig::Section mTerminalKeybindings;
};

} // namespace ecode

#endif
