#include "keybindingscontroller.hpp"
#include "ecode.hpp"
#include "keybindingshelper.hpp"
#include "version.hpp"
#include <algorithm>
#include <eepp/system/inifile.hpp>
#include <eepp/ui/tools/keybindingsconfig.hpp>
#include <eepp/ui/uicodeeditor.hpp>
#include <eepp/window/input.hpp>

namespace ecode {

std::string KeybindingsController::getKeybind( const std::string& command ) const {
	auto it = mKeybindingsInvert.find( command );
	if ( it != mKeybindingsInvert.end() )
		return KeyBindings::keybindFormat( it->second );
	return mApp->getMainLayout()->getKeyBindings().getCommandKeybindString( command );
}

bool KeybindingsController::load( bool defaultsOnly ) {
	KeyBindings bindings( mApp->getWindow()->getInput() );
	auto fail = [&]( const std::string& error ) {
		mKeybindingsError = error;
		Log::error( "%s", error.c_str() );
		if ( mApp->getNotificationCenter() )
			mApp->getNotificationCenter()->addNotification( String( error ) );
		return false;
	};
	KeybindingsConfig::LoadedFile file;
	std::string configurationError;
	if ( !KeybindingsConfig::loadFile( defaultsOnly ? "" : mKeybindingsPath,
									   KeybindingsHelper::contexts(), mApp->getWindow()->getInput(),
									   file, configurationError ) )
		return fail( configurationError );
	auto& ini = file.ini;
	// No failure beyond this point discards the currently active configuration. On reload,
	// keep every live map intact until reading and metadata validation succeed.
	mKeybindings.clear();
	mKeybindingsInvert.clear();
	mGlobalSearchKeybindings.clear();
	mDocumentSearchKeybindings.clear();
	mStatusBarKeybindings.clear();
	mRealLocalKeybindings.clear();
	mRealSplitterKeybindings.clear();
	mRealTerminalKeybindings.clear();
	mRealDefaultKeybindings.clear();
	mMousebindings.clear();
	mMousebindingsInvert.clear();

	bool forceRebind = false;
	auto version = ini.getValueU( "version", "version", 0 );
	if ( version != ecode::Version::getVersionNum() ) {
		ini.setValueU( "version", "version", ecode::Version::getVersionNum() );
		// Migrations are recorded as done, so they only run when the file can be saved.
		forceRebind = file.canSave();
	}

	std::optional<IniFile> previousState;
	if ( forceRebind )
		previousState = mApp->getConfig().iniState;
	KeybindingsHelper::updateKeybindings( ini, "editor", mApp->getWindow()->getInput(),
										  mKeybindings, mKeybindingsInvert, getDefaultKeybindings(),
										  forceRebind, getMigrateKeybindings(),
										  mApp->getConfig().iniState, false );

	KeybindingsHelper::updateKeybindings(
		ini, "global_search", mApp->getWindow()->getInput(), mGlobalSearchKeybindings,
		getDefaultSearchKeybindings( "global_search" ), forceRebind, getMigrateKeybindings(),
		mApp->getConfig().iniState, false );

	KeybindingsHelper::updateKeybindings(
		ini, "document_search", mApp->getWindow()->getInput(), mDocumentSearchKeybindings,
		getDefaultSearchKeybindings( "document_search" ), forceRebind, getMigrateKeybindings(),
		mApp->getConfig().iniState, false );

	// Resolve the search bar's own shortcuts and unbindings before inheriting editor shortcuts.
	KeybindingsConfig::Section documentSearch;
	KeybindingsConfig::readSection( ini, "document_search", documentSearch );
	UnorderedSet<KeyBindings::Shortcut> searchShortcuts;
	for ( const auto& entry : mDocumentSearchKeybindings ) {
		searchShortcuts.insert(
			KeyBindings::sanitizeShortcut( bindings.getShortcutFromString( entry.first ) ) );
	}
	for ( const auto& [expression, command] : mKeybindings ) {
		if ( ( command != "repeat-find" && command != "find-prev" ) ||
			 documentSearch.isUnbound( command ) )
			continue;
		const auto shortcut =
			KeyBindings::sanitizeShortcut( bindings.getShortcutFromString( expression ) );
		if ( searchShortcuts.insert( shortcut ).second )
			mDocumentSearchKeybindings.emplace( expression, command );
	}

	KeybindingsHelper::updateKeybindings(
		ini, "editor_mouse_bindings", mApp->getWindow()->getInput(), mMousebindings,
		mMousebindingsInvert, UICodeEditor::getDefaultMousebindings(), forceRebind,
		getMigrateKeybindings(), mApp->getConfig().iniState, false );

	KeybindingsHelper::updateKeybindings(
		ini, "statusbar", mApp->getWindow()->getInput(), mStatusBarKeybindings,
		UIStatusBar::getDefaultKeybindings(), forceRebind, getMigrateKeybindings(),
		mApp->getConfig().iniState, false );

	KeybindingsHelper::migrateTerminalKeybindings( ini, TerminalManager::getTerminalKeybindings() );
	std::unordered_map<std::string, std::string> terminalBindings, terminalInverted;
	KeybindingsHelper::updateKeybindings( ini, "terminal", mApp->getWindow()->getInput(),
										  terminalBindings, terminalInverted,
										  TerminalManager::getTerminalContextKeybindings(), false,
										  {}, mApp->getConfig().iniState, false );
	KeybindingsConfig::readSection( ini, "terminal", mTerminalKeybindings );

	auto route = [&]( const KeyBindings::ShortcutMap& defaults, KeyBindings::ShortcutMap& target ) {
		UnorderedSet<std::string_view> commands;
		commands.reserve( defaults.size() );
		for ( const auto& [shortcut, command] : defaults )
			commands.insert( command );
		// Route every configured alternative, not only the primary shortcut in the reverse map.
		for ( const auto& [expression, command] : mKeybindings ) {
			if ( commands.count( command ) )
				target[bindings.getShortcutFromString( expression )] = command;
		}
	};
	route( getLocalKeybindings(), mRealLocalKeybindings );
	route( UICodeEditorSplitter::getLocalDefaultKeybindings(), mRealSplitterKeybindings );
	route( TerminalManager::getTerminalKeybindings(), mRealTerminalKeybindings );
	// Save every context and the application version together. A failed write must not
	// mark old shortcuts as already migrated or leave half of the contexts updated.
	if ( !file.save() ) {
		if ( previousState )
			mApp->getConfig().iniState = std::move( *previousState );
		fail( "Could not save recovered keybindings: " + mKeybindingsPath );
	} else if ( file.canSave() ) {
		if ( forceRebind && !mApp->getConfig().iniState.writeFileAtomic() )
			Log::error( "Could not save keybinding version migration state" );
		mKeybindingsError.clear();
	}
	if ( !file.warnings.empty() ) {
		mKeybindingsError = String::join( file.warnings, '\n' );
		if ( mApp->getNotificationCenter() )
			mApp->getNotificationCenter()->addNotification( String( mKeybindingsError ) );
	}
	return true;
}

bool KeybindingsController::reload() {
	KeyBindings previous( mApp->getWindow()->getInput() );
	previous.addKeybindsStringUnordered( mKeybindings );
	auto previousMain = mRealDefaultKeybindings;
	auto previousStatus = mStatusBarKeybindings;
	if ( !load() )
		return false;
	KeyBindings next( mApp->getWindow()->getInput() );
	next.addKeybindsStringUnordered( mKeybindings );
	mApp->getSplitter()->forEachEditor( [this, &previous, &next]( UICodeEditor* ed ) {
		KeybindingsConfig::replaceBindings( ed->getKeyBindings(), previous.getShortcutMap(),
											next.getShortcutMap() );
		ed->getMouseBindings().reset();
		ed->getMouseBindings().addMousebindsString( mMousebindings );
	} );
	KeybindingsConfig::replaceBindings( mApp->getMainLayout()->getKeyBindings(), previousMain,
										getRealDefaultKeybindings() );
	mApp->getDocSearchController()->reloadKeybindings( mDocumentSearchKeybindings );
	mApp->getGlobalSearchController()->reloadKeybindings( mGlobalSearchKeybindings );
	mApp->getStatusBar()->reloadKeybindings( previousStatus );
	mApp->getTerminalManager()->forEachTerminal( [this]( UITerminal* terminal ) {
		mApp->getTerminalManager()->setKeybindings( terminal );
	} );
	return true;
}

const KeyBindings::ShortcutMap& KeybindingsController::getRealDefaultKeybindings() {
	if ( mRealDefaultKeybindings.empty() ) {
		// Commands without a default shortcut must become routable when assigned in settings.
		for ( const auto& [expression, command] : mKeybindings ) {
			if ( mApp->getMainLayout()->hasCommand( command ) )
				mRealDefaultKeybindings[KeyBindings::toShortcut( mApp->getWindow()->getInput(),
																 expression )] = command;
		}
		mRealDefaultKeybindings.insert( mRealLocalKeybindings.begin(),
										mRealLocalKeybindings.end() );
		mRealDefaultKeybindings.insert( mRealSplitterKeybindings.begin(),
										mRealSplitterKeybindings.end() );
		mRealDefaultKeybindings.insert( mRealTerminalKeybindings.begin(),
										mRealTerminalKeybindings.end() );
	}
	return mRealDefaultKeybindings;
}

KeyBindings::ShortcutMap KeybindingsController::getDefaultKeybindings() {
	auto bindings = UICodeEditorSplitter::getDefaultKeybindings();
	auto local = getLocalKeybindings();
	auto app = TerminalManager::getTerminalKeybindings();
	local.insert( bindings.begin(), bindings.end() );
	local.insert( app.begin(), app.end() );
	return local;
}

KeyBindings::ShortcutMap KeybindingsController::getLocalKeybindings() {
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const Uint32 defaultSwitchToStatusPanelModifier = KeyMod::getDefaultModifier();
#else
	const Uint32 defaultSwitchToStatusPanelModifier = KeyMod::getDefaultSecondaryModifier();
#endif
	return {
		{ { KEY_PRINTSCREEN, KEYMOD_NONE }, "take-screenshot" },
		{ { KEY_RETURN, KeyMod::getDefaultSecondaryModifier() | KeyMod::getDefaultModifier() },
		  "fullscreen-toggle" },
		{ { KEY_F3, KEYMOD_NONE }, "repeat-find" },
		{ { KEY_F3, KEYMOD_SHIFT }, "find-prev" },
		{ { KEY_F12, KEYMOD_NONE }, "console-toggle" },
		{ { KEY_Z, KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() },
		  "zen-mode" },
		{ { KEY_F, KeyMod::getDefaultModifier() }, "find-replace" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
		{ { KEY_Q, KeyMod::getDefaultModifier() }, "close-app" },
#else
		{ { KEY_Q, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "close-app" },
#endif
		{ { KEY_O, KeyMod::getDefaultModifier() }, "open-file" },
		{ { KEY_W, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "download-file-web" },
		{ { KEY_O, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-folder" },
		{ { KEY_F11, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "debug-widget-tree-view" },
		{ { KEY_K, KeyMod::getDefaultModifier() }, "open-locatebar" },
		{ { KEY_P, KeyMod::getDefaultModifier() }, "open-command-palette" },
		{ { KEY_COMMA, KeyMod::getDefaultModifier() }, "open-settings" },
		{ { KEY_COMMA, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-project-settings" },
		{ { KEY_F, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-global-search" },
		{ { KEY_L, KeyMod::getDefaultModifier() }, "go-to-line" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
		{ { KEY_M, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "menu-toggle" },
#else
		{ { KEY_M, KeyMod::getDefaultModifier() }, "menu-toggle" },
#endif
		{ { KEY_S, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "save-all" },
		{ { KEY_F9, KeyMod::getDefaultSecondaryModifier() }, "switch-side-panel" },
		{ { KEY_J,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-left" },
		{ { KEY_L,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-right" },
		{ { KEY_I,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-top" },
		{ { KEY_K,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-bottom" },
		{ { KEY_S,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "terminal-split-swap" },
		{ { KEY_T,
			KeyMod::getDefaultModifier() | KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT },
		  "reopen-closed-tab" },
		{ { KEY_1, defaultSwitchToStatusPanelModifier }, "toggle-status-locate-bar" },
		{ { KEY_2, defaultSwitchToStatusPanelModifier }, "toggle-status-global-search-bar" },
		{ { KEY_3, defaultSwitchToStatusPanelModifier }, "toggle-status-terminal" },
		{ { KEY_4, defaultSwitchToStatusPanelModifier }, "toggle-status-build-output" },
		{ { KEY_5, defaultSwitchToStatusPanelModifier }, "toggle-status-app-output" },
		{ { KEY_B, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "project-build-start-cancel" },
		{ { KEY_C, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "project-build-cancel" },
		{ { KEY_R, KeyMod::getDefaultModifier() }, "project-build-and-run" },
		{ { KEY_O, KeyMod::getDefaultSecondaryModifier() | KEYMOD_SHIFT }, "show-open-documents" },
		{ { KEY_K, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-workspace-symbol-search" },
		{ { KEY_P, KeyMod::getDefaultModifier() | KEYMOD_SHIFT }, "open-document-symbol-search" },
		{ { KEY_N, KEYMOD_SHIFT | KeyMod::getDefaultSecondaryModifier() }, "create-new-window" },
	};
}

// Old keybindings will be rebinded to the new keybindings when they are still set to the old
// keybindind
std::map<std::string, std::string> KeybindingsController::getMigrateKeybindings() {
	return { { "fullscreen-toggle", "alt+return" }, { "switch-to-tab-1", "alt+1" },
			 { "switch-to-tab-2", "alt+2" },		{ "switch-to-tab-3", "alt+3" },
			 { "switch-to-tab-4", "alt+4" },		{ "switch-to-tab-5", "alt+5" },
			 { "switch-to-tab-6", "alt+6" },		{ "switch-to-tab-7", "alt+7" },
			 { "switch-to-tab-8", "alt+8" },		{ "switch-to-tab-9", "alt+9" },
			 { "switch-to-last-tab", "alt+0" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
			 { "close-app", "mod+shift+q" },		{ "menu-toggle", "mod+shift+m" },
#endif
			 { "lock-toggle", "mod+shift+l" },		{ "debug-widget-tree-view", "f11" },
			 { "project-build-and-run", "f5" },		{ "project-build-start", "mod+shift+b" } };
}

std::unordered_map<std::string, std::string>
KeybindingsController::getDefaultSearchKeybindings( const std::string& context ) {
	auto result = context == "document_search" ? DocSearchController::getDefaultKeybindings()
											   : GlobalSearchController::getDefaultKeybindings();
	const std::vector<std::string> inherited =
		context == "document_search"
			? std::vector<std::string>{ "repeat-find", "find-prev", "open-global-search",
										"select-all-results" }
			: std::vector<std::string>{ "find-replace" };
	const auto defaults = getDefaultKeybindings();
	for ( const auto& shortcut : KeyBindings::getOrderedShortcuts( defaults ) ) {
		const auto& command = defaults.at( shortcut );
		if ( std::find( inherited.begin(), inherited.end(), command ) != inherited.end() )
			result.try_emplace(
				KeyBindings::fromShortcut( mApp->getWindow()->getInput(), shortcut ), command );
	}
	return result;
}

} // namespace ecode
