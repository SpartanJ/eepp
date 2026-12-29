#ifndef ECODE_TERMINALMANAGER_HPP
#define ECODE_TERMINALMANAGER_HPP

#include <eepp/ui/splitdirection.hpp>
#include <eepp/ui/uitabwidget.hpp>
#include <eterm/ui/programstatusui.hpp>
#include <eterm/ui/uiterminal.hpp>
#include <functional>

using namespace eterm::UI;
using namespace EE::UI;

namespace ecode {

class App;
class PluginContextProvider;

class TerminalManager {
  public:
	TerminalManager( App* app );

	UITerminal*
	createTerminalInSplitter( const std::string& workingDir = "", std::string program = "",
							  std::vector<std::string> args = {},
							  const std::unordered_map<std::string, std::string>& env = {},
							  bool fallback = true, bool keepAlive = true );

	UITerminal* createNewTerminal( const std::string& title = "",
								   UITabWidget* inTabWidget = nullptr,
								   const std::string& workingDir = "", std::string program = "",
								   std::vector<std::string> args = {},
								   const std::unordered_map<std::string, std::string>& env = {},
								   bool fallback = true, bool keepAlive = true );

	void applyTerminalColorScheme( const TerminalColorScheme& colorScheme );

	void forEachTerminal( const std::function<void( UITerminal* )>& fn ) const;

	UITerminal* getCurrentTerminal() const;

	void connectTerminal( UITerminal* terminal, const char* defaultIcon );

	/** Opens the links to text files in this ecode, at their line if they have one. Any other link
	 * goes to the system's default application. */
	static void openLinksInEditor( UITerminal* terminal, PluginContextProvider* context );

	ProgramStatusUI& programStatus() { return mProgramStatus; }

	std::string getWorkingDir( UITerminal* source ) const;

	UITerminal* createTerminalSplit( SplitDirection direction );

	void setTerminalColorScheme( const std::string& name );

	void loadTerminalColorSchemes();

	static KeyBindings::ShortcutMap getTerminalKeybindings();

	static KeyBindings::ShortcutMap getTerminalContextKeybindings();

	const std::string& getTerminalColorSchemesPath() const;

	void setTerminalColorSchemesPath( const std::string& terminalColorSchemesPath );

	UIMenu* createColorSchemeMenu( bool emptyMenu = false );

	void updateMenuColorScheme( UIMenuSubMenu* colorSchemeMenu );

	const std::map<std::string, TerminalColorScheme>& getTerminalColorSchemes() const {
		return mTerminalColorSchemes;
	}

	void updateColorSchemeMenu();

	bool getUseFrameBuffer() const;

	void setUseFrameBuffer( bool useFrameBuffer );

	void configureTerminalScrollback();

	std::string getSelectedWorkingDir() const;

	const std::string& getTerminalCurrentColorScheme() { return mTerminalCurrentColorScheme; }

	void setKeybindings( UITerminal* term );

	void displayError( const std::string& workingDir );

	int openInExternalTerminal( const std::string& cmd, const std::string& workingDir );

  protected:
	App* mApp;
	std::string mTerminalColorSchemesPath;
	std::map<std::string, TerminalColorScheme> mTerminalColorSchemes;
	std::string mTerminalCurrentColorScheme;

	Float mColorSchemeMenusCreatedWithHeight{ 0 };
	std::vector<UIPopUpMenu*> mColorSchemeMenus;
	ProgramStatusUI mProgramStatus{ "ecode" };
	bool mUseFrameBuffer{ false };
};

} // namespace ecode

#endif // ECODE_TERMINALMANAGER_HPP
