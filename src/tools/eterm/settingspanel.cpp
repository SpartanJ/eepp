#include "settingspanel.hpp"
#include "eterm.hpp"
#include "quakewindow.hpp"

#include <eepp/ui/tools/fileassociationssettings.hpp>
#include <eepp/ui/tools/uisettingspanel.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uipushbutton.hpp>
#include <eepp/ui/uiscenenode.hpp>
#include <eepp/ui/uitextinput.hpp>
#include <eepp/ui/uiwindow.hpp>
#include <eterm/ui/terminalsettings.hpp>

#include <string>

using namespace EE::UI::Tools;

namespace eterm {

namespace {

using Slot = QuakeWindow::ShortcutSlot;
constexpr const char* PrimaryShortcutSetting = "quakeShortcut";
constexpr const char* SecondaryShortcutSetting = "quakeSecondaryShortcut";

} // namespace

void SettingsPanel::refreshQuakeShortcutLabels( UISettingsPanel& panel,
												const QuakeWindow& dropDown ) {
	auto labels = dropDown.shortcutLabels();
	panel.setSettingDescription( PrimaryShortcutSetting, std::move( labels[0] ) );
	panel.setSettingDescription( SecondaryShortcutSetting, std::move( labels[1] ) );
}

UIWindow* SettingsPanel::create( App& app ) {
	auto* settingsWindow = UISettingsPanel::NewWindow( app.i18n( "settings", "Settings" ) );
	auto* panel = UISettingsPanel::New( settingsWindow->getContainer() );
	panel->setId( "settings_panel_content" );
	panel->setSearchResultsText( app.i18n( "search_results", "Search Results" ) );
	panel->addCategory( "general.keybindings", app.i18n( "general", "General" ),
						app.i18n( "kb_title", "Keyboard Shortcuts" ) );
	panel->addCustomWidget(
		{ "keybindingsEditor",
		  "general.keybindings",
		  app.i18n( "kb_title", "Keyboard Shortcuts" ),
		  {} },
		[&app]( UIWidget* parent ) { return app.createKeybindingsEditor( parent ); }, true );

	if ( app.dropDown ) {
		panel->addCategory( "general.global_shortcuts", app.i18n( "general", "General" ),
							app.i18n( "global_shortcuts", "Global Shortcuts" ) );
		for ( const auto slot : { Slot::Primary, Slot::Secondary } ) {
			const bool secondary = slot == Slot::Secondary;
			const auto title =
				secondary ? app.i18n( "quake_secondary_shortcut", "Secondary Quake Shortcut" )
						  : app.i18n( "quake_toggle_shortcut", "Show or Hide Quake Terminal" );
			panel->addAction(
				{ secondary ? SecondaryShortcutSetting : PrimaryShortcutSetting,
				  "general.global_shortcuts",
				  title,
				  {} },
				app.i18n( "quake_edit_shortcut", "Change Shortcut..." ), [&app, slot, title] {
					if ( app.dropDown->handleShortcutSettings( slot ) )
						return;
					const bool secondary = slot == Slot::Secondary;
					auto* dialog = UIMessageBox::New(
						UIMessageBox::INPUT,
						secondary ? app.i18n( "quake_secondary_shortcut_prompt",
											  "Enter a shortcut or leave it blank to disable it." )
								  : app.i18n( "quake_shortcut_prompt",
											  "Enter a shortcut such as Mod+Shift+F11." ) );
					dialog->setTitle( title );
					dialog->setCloseShortcut( { KEY_ESCAPE } );
					auto* input = dialog->getTextInput();
					input->setId( secondary ? "quake_secondary_shortcut_input"
											: "quake_shortcut_input" );
					input->setText( String( app.dropDown->shortcut( slot ) ) );
					auto validate = [&app, dialog, input, slot]( const Event* ) {
						dialog->getButtonOK()->setEnabled( QuakeWindow::isShortcutSyntaxValid(
							*app.appWindow->getInput(),
							String::trim( input->getText().toUtf8(), " \t" ), slot ) );
					};
					input->on( Event::OnTextChanged, validate );
					validate( nullptr );
					dialog->on( Event::OnConfirm, [&app, dialog, input, slot]( const Event* ) {
						if ( !dialog->getButtonOK()->isEnabled() )
							return;
						app.dropDown->changeShortcut(
							slot, String::trim( input->getText().toUtf8(), " \t" ) );
						dialog->close();
					} );
					dialog->center();
					dialog->showWhenReady();
				} );
		}
		refreshQuakeShortcutLabels( *panel, *app.dropDown );
	}

	FileAssociationsSettings::addLauncherTo( panel, "eterm" );

	panel->addCategory( "appearance.theme", app.i18n( "appearance", "Appearance" ),
						app.i18n( "theme_and_language", "Theme & Language" ) );
	panel->addChoice(
		{ "uiColorScheme", "appearance.theme",
		  app.i18n( "ui_prefes_color_scheme", "UI Prefers Color Scheme" ),
		  app.i18n(
			  "ui_prefers_color_scheme_desc",
			  "Choose whether the interface follows the system, light, or dark appearance." ) },
		{ app.i18n( "system", "System" ), app.i18n( "light", "Light" ),
		  app.i18n( "dark", "Dark" ) },
		[&app] {
			return app.config->theme.uiColorScheme == ColorSchemeExtPreference::System ? size_t{ 0 }
				   : app.config->theme.uiColorScheme == ColorSchemeExtPreference::Light
					   ? size_t{ 1 }
					   : size_t{ 2 };
		},
		[&app]( size_t selected ) {
			static constexpr ColorSchemeExtPreference values[] = { ColorSchemeExtPreference::System,
																   ColorSchemeExtPreference::Light,
																   ColorSchemeExtPreference::Dark };
			app.config->theme.uiColorScheme = values[std::min( selected, size_t{ 2 } )];
			app.scene->setColorSchemePreference( app.config->theme.uiColorScheme );
			app.scene->updateWindowTitleBarColor();
			app.savePreferences();
		} );
	panel->addCategory( "appearance.fonts", app.i18n( "appearance", "Appearance" ),
						app.i18n( "fonts_and_scale", "Fonts & Scale" ) );
	panel->addAction(
		{ "uiFont", "appearance.fonts",
		  app.i18n( "ui_font_and_size_ellipsis", "UI Font & Size..." ),
		  app.i18n( "ui_font_desc", "Choose the proportional font used by the interface." ) },
		app.i18n( "choose_font", "Choose Font..." ),
		[&app] { app.settingsActions->openFontPicker( true ); } );
	panel->addAction(
		{ "terminalFont", "appearance.fonts",
		  app.i18n( "terminal_font_and_size_ellipsis", "Terminal Font & Size..." ),
		  app.i18n( "terminal_font_desc", "Choose the monospace font used by terminals." ) },
		app.i18n( "choose_font", "Choose Font..." ),
		[&app] { app.settingsActions->openFontPicker( false ); } );
	panel->addAction(
		{ "fallbackFont", "appearance.fonts",
		  app.i18n( "fallback_font_ellipsis", "Fallback Font..." ),
		  app.i18n( "fallback_font_desc", "Choose the font used for missing glyphs." ) },
		app.i18n( "choose_font", "Choose Font..." ),
		[&app] { app.settingsActions->openFontPicker( false, true ); } );
	panel->addFloat(
		{ "uiFontSize", "appearance.fonts", app.i18n( "ui_font_size", "UI Font Size" ),
		  app.i18n( "ui_font_size_desc", "Set the font size used by the application UI." ) },
		6, 72, 0.5,
		[&app] {
			if ( app.config->font.uiSize > 0 )
				return app.config->font.uiSize;
			auto* theme = app.scene->getUIThemeManager()->getDefaultTheme();
			return theme ? PixelDensity::pxToDp( theme->getDefaultFontSize() ) : Float( 11 );
		},
		[&app]( double value ) { app.settingsActions->setUIFontSize( value ); } );
	panel->addFloat(
		{ "terminalFontSize", "appearance.fonts",
		  app.i18n( "terminal_font_size", "Terminal Font Size" ),
		  app.i18n( "terminal_font_size_desc", "Set the default terminal font size." ) },
		6, 72, 0.5, [&app] { return app.config->font.size; },
		[&app]( double value ) { app.settingsActions->setTerminalFontSize( value ); } );
	panel->addUIScaleSettings(
		"appearance.fonts", app.appWindow, app.config->window.pixelDensity,
		app.config->window.pixelDensityMode, [&app] { app.savePreferences(); },
		&app.config->window.displayDensityOverrides );
	panel->addChoice(
		{ "fontHinting", "appearance.fonts", app.i18n( "ui_font_hint", "Font Hinting" ),
		  app.i18n( "ui_font_hint_desc", "Control glyph alignment to the pixel grid." ) },
		{ app.i18n( "none", "None" ), app.i18n( "slight", "Slight" ), app.i18n( "full", "Full" ) },
		[&app] { return static_cast<size_t>( app.config->font.hinting ); },
		[&app]( size_t selected ) {
			static constexpr FontHinting values[] = { FontHinting::None, FontHinting::Slight,
													  FontHinting::Full };
			app.config->font.hinting = values[std::min( selected, size_t{ 2 } )];
			app.settingsActions->applyFontRendering();
			app.savePreferences();
		} );
	panel->addChoice(
		{ "fontAntialiasing", "appearance.fonts",
		  app.i18n( "ui_font_antialiasing", "Font Anti-Aliasing" ),
		  app.i18n( "ui_font_antialiasing_desc", "Choose how glyph edges are smoothed." ) },
		{ app.i18n( "none", "None" ), app.i18n( "grayscale", "Grayscale" ),
		  app.i18n( "subpixel", "Subpixel" ) },
		[&app] { return static_cast<size_t>( app.config->font.antialiasing ); },
		[&app]( size_t selected ) {
			static constexpr FontAntialiasing values[] = {
				FontAntialiasing::None, FontAntialiasing::Grayscale, FontAntialiasing::Subpixel };
			app.config->font.antialiasing = values[std::min( selected, size_t{ 2 } )];
			app.settingsActions->applyFontRendering();
			app.savePreferences();
		} );

	panel->addCategory( "window.behavior", app.i18n( "window", "Window" ),
						app.i18n( "behavior", "Behavior" ) );
	panel->addBool(
		{ "exitOnClose", "window.behavior", app.i18n( "exit_on_close", "Exit on Close" ),
		  app.i18n( "exit_on_close_desc", "Exit when closing the window. Disable to keep the "
										  "application and its workspace open." ) },
		&app.config->window.exitOnClose, [&app]( bool value ) {
			app.application->setExitOnClose( value );
			app.savePreferences();
		} );
	if ( app.dropDown ) {
		panel->addCategory( "window.quake", app.i18n( "window", "Window" ),
							app.i18n( "quake_mode", "Quake Mode" ) );
		panel->addInteger(
			{ "quakeWidthPercent", "window.quake", app.i18n( "quake_width", "Window Width (%)" ),
			  app.i18n( "quake_width_desc", "Percentage of the display's usable width." ) },
			QuakeConfig::MinSizePercent, QuakeConfig::MaxSizePercent,
			[&app] { return app.config->quake.widthPercent; },
			[&app]( int value ) {
				app.config->quake.widthPercent = value;
				app.dropDown->geometryChanged( QuakeWindow::GeometrySetting::Width );
				app.savePreferences();
			} );
		panel->addInteger(
			{ "quakeHeightPercent", "window.quake", app.i18n( "quake_height", "Window Height (%)" ),
			  app.i18n( "quake_height_desc", "Percentage of the display's usable height." ) },
			QuakeConfig::MinSizePercent, QuakeConfig::MaxSizePercent,
			[&app] { return app.config->quake.heightPercent; },
			[&app]( int value ) {
				app.config->quake.heightPercent = value;
				app.dropDown->geometryChanged( QuakeWindow::GeometrySetting::Height );
				app.savePreferences();
			} );
		panel->addChoice(
			{ "quakeHorizontalAlignment", "window.quake",
			  app.i18n( "quake_horizontal_alignment", "Horizontal Alignment" ),
			  app.i18n( "quake_horizontal_alignment_desc",
						"Choose where the window sits along the top edge." ) },
			{ app.i18n( "left", "Left" ), app.i18n( "center", "Center" ),
			  app.i18n( "right", "Right" ) },
			[&app] { return static_cast<size_t>( app.config->quake.horizontalAlignment ); },
			[&app]( size_t selected ) {
				app.config->quake.horizontalAlignment =
					static_cast<UIHorizontalAlignment>( selected );
				app.dropDown->geometryChanged( QuakeWindow::GeometrySetting::Alignment );
				app.savePreferences();
			} );
		panel->addInteger(
			{ "quakeAnimationMs", "window.quake",
			  app.i18n( "quake_animation_ms", "Slide Animation (ms)" ),
			  app.i18n( "quake_animation_ms_desc",
						"Set the slide duration. Use 0 to disable animation." ) },
			0, QuakeConfig::MaxAnimationMs, [&app] { return app.config->quake.animationMs; },
			[&app]( int value ) {
				app.config->quake.animationMs = value;
				app.savePreferences();
			} );
		panel->addBool( { "quakeLaunchHidden", "window.quake",
						  app.i18n( "quake_launch_hidden", "Launch Hidden" ),
						  app.i18n( "quake_launch_hidden_desc",
									"Wait for a show request after the next launch." ) },
						&app.config->quake.launchHidden,
						[&app]( bool ) { app.savePreferences(); } );
		panel->addBool( { "quakeHideOnFocusLoss", "window.quake",
						  app.i18n( "quake_hide_on_focus_loss", "Hide on Focus Loss" ),
						  app.i18n( "quake_hide_on_focus_loss_desc",
									"Hide when you switch away from the terminal." ) },
						&app.config->quake.hideOnFocusLoss,
						[&app]( bool ) { app.savePreferences(); } );
	}
	panel->addCategory( "window.renderer", app.i18n( "window", "Window" ),
						app.i18n( "renderer", "Renderer" ) );
	panel->addBool(
		{ "vsync", "window.renderer", app.i18n( "vsync", "VSync" ),
		  app.i18n( "vsync_desc", "Synchronize rendering with the display. Restart required." ) },
		&app.config->window.vsync, [&app]( bool ) { app.savePreferences(); } );
	const String monitorRefreshRate = app.i18n( "monitor_refresh_rate", "Monitor Refresh Rate" );
	const String unlimitedFrameRate = app.i18n( "unlimited", "Unlimited" );
	panel->addEditableChoice(
		{ "frameRateLimit", "window.renderer", app.i18n( "frame_rate_limit", "Frame Rate Limit" ),
		  app.i18n( "frame_rate_limit_desc", "Limit rendered frames per second, follow the monitor "
											 "refresh rate, or disable the limit." ) },
		{ monitorRefreshRate, unlimitedFrameRate, "30", "60", "75", "120", "144", "165", "240" },
		[&app, monitorRefreshRate, unlimitedFrameRate] {
			return app.config->window.maxFPS ==
						   static_cast<Uint32>( ContextSettings::FrameRateLimitScreenRefreshRate )
					   ? monitorRefreshRate
				   : app.config->window.maxFPS == 0
					   ? unlimitedFrameRate
					   : String( String::toString( app.config->window.maxFPS ) );
		},
		[&app, monitorRefreshRate, unlimitedFrameRate]( const String& selection ) {
			Uint32 value;
			if ( selection == monitorRefreshRate )
				value = ContextSettings::FrameRateLimitScreenRefreshRate;
			else if ( selection == unlimitedFrameRate )
				value = 0;
			else if ( !String::fromString( value, selection ) || value > 1000 )
				return false;
			app.config->window.maxFPS = value;
			app.appWindow->setFrameRateLimit( value );
			app.savePreferences();
			return true;
		} );
	auto rendererVersions = Renderer::getAvailableGraphicsLibraryVersions();
	std::vector<String> rendererNames;
	for ( auto version : rendererVersions )
		rendererNames.emplace_back( Renderer::graphicsLibraryVersionToString( version ) );
	if ( !rendererVersions.empty() )
		panel->addChoice(
			{ "rendererVersion", "window.renderer",
			  app.i18n( "ui_renderer_version", "Renderer Version" ),
			  app.i18n( "ui_renderer_version_desc",
						"Select the graphics API. Restart required." ) },
			rendererNames,
			[&app, rendererVersions] {
				auto found = std::find( rendererVersions.begin(), rendererVersions.end(),
										app.config->window.rendererVersion );
				return found == rendererVersions.end()
						   ? size_t{ 0 }
						   : static_cast<size_t>( found - rendererVersions.begin() );
			},
			[&app, rendererVersions]( size_t selected ) {
				app.config->window.rendererVersion =
					rendererVersions[std::min( selected, rendererVersions.size() - 1 )];
				app.savePreferences();
			} );
	panel->addChoice(
		{ "multisamples", "window.renderer",
		  app.i18n( "ui_multisamples_level", "Multisample Anti-Aliasing Level" ),
		  app.i18n( "ui_multisamples_level_desc",
					"Set renderer multisampling. Restart required." ) },
		{ "0", "2", "4", "8", "16" },
		[&app] {
			static constexpr Uint32 values[] = { 0, 2, 4, 8, 16 };
			auto found = std::find( std::begin( values ), std::end( values ),
									app.config->window.multisamples );
			return found == std::end( values )
					   ? size_t{ 0 }
					   : static_cast<size_t>( found - std::begin( values ) );
		},
		[&app]( size_t selected ) {
			static constexpr Uint32 values[] = { 0, 2, 4, 8, 16 };
			app.config->window.multisamples = values[std::min( selected, size_t{ 4 } )];
			app.savePreferences();
		} );
	panel->addBool(
		{ "benchmarkMode", "window.renderer", app.i18n( "benchmark_mode", "Benchmark Mode" ),
		  app.i18n( "benchmark_mode_desc", "Render continuously to measure performance." ) },
		&app.config->window.benchmarkMode, [&app]( bool value ) {
			app.benchmarkMode = value;
			app.savePreferences();
		} );

	panel->addCategory( "terminal.behavior", app.i18n( "terminal", "Terminal" ),
						app.i18n( "behavior", "Behavior" ) );
	TerminalSettings terminalSettings(
		panel, [&app]( const auto& visit ) { app.forEachTerminal( visit ); },
		[&app] { app.savePreferences(); } );
	auto& terminal = app.config->terminal;
	terminalSettings.addShell(
		terminal.shell, terminal.shellArguments,
		[&app] { app.terminalConfig.program = app.config->terminal.shell; },
		[&app] {
			app.terminalConfig.arguments = String::split( app.config->terminal.shellArguments );
		} );
	TerminalSettings::WorkingDirectoryOptions directoryOptions;
	directoryOptions.path = terminal.defaultWorkingDirectory;
	directoryOptions.selected = terminal.useCustomWorkingDirectory ? 1 : 0;
	directoryOptions.commitPathOnFocusLoss = true;
	terminalSettings.addWorkingDirectory(
		std::move( directoryOptions ), [&app, &terminal]( size_t selected, std::string value ) {
			const bool custom = selected == 1;
			if ( custom ) {
				auto directory = FileSystem::expandTilde( value );
				if ( !directory.empty() ) {
					if ( !FileSystem::isDirectory( directory ) )
						return false;
					directory = FileSystem::getRealPath( directory );
				}
				if ( terminal.useCustomWorkingDirectory &&
					 terminal.defaultWorkingDirectory == directory )
					return true;
				terminal.defaultWorkingDirectory = std::move( directory );
			} else if ( !terminal.useCustomWorkingDirectory ) {
				return true;
			}
			terminal.useCustomWorkingDirectory = custom;
			if ( !app.terminalConfig.explicitWorkingDirectory ) {
				app.terminalConfig.workingDirectory =
					custom && !terminal.defaultWorkingDirectory.empty()
						? terminal.defaultWorkingDirectory
						: Sys::getUserDirectory();
			}
			app.savePreferences();
			return true;
		} );
	terminalSettings.addBehavior( terminal );
	terminalSettings.addProgramStatus( app.config->terminal.programStatus, app.programStatus );
	panel->addBool(
		{ "restoreLastSession", "terminal.behavior",
		  app.i18n( "restore_last_session", "Restore Last Session" ),
		  app.i18n( "restore_last_session_desc", "Reopen the tabs, splits and working directories "
												 "of the previous session at startup." ) },
		&app.config->terminal.restoreLastSession, [&app]( bool ) { app.savePreferences(); } );
	terminalSettings.addProgramResume( app.config->terminal.programResume );
	panel->addBool(
		{ "recoverHarnessSessions", "terminal.behavior",
		  app.i18n( "recover_harness_sessions", "Try to Recover Agent Sessions (Experimental)" ),
		  app.i18n(
			  "recover_harness_sessions_desc",
			  "Best-effort Codex and Claude recovery for new local fish/Bash/zsh/PowerShell panes. "
			  "Standalone sessions require hooks; see the eterm integration guide. Recovery is not "
			  "guaranteed." ) },
		&app.config->terminal.recoverHarnessSessions, [&app]( bool ) { app.savePreferences(); } );
	panel->addBool(
		{ "inheritWorkingDirectory", "terminal.behavior",
		  app.i18n( "inherit_working_directory", "Inherit Working Directory" ),
		  app.i18n(
			  "inherit_working_directory_desc",
			  "Start new tabs and splits in the source terminal's reported local directory." ) },
		&app.config->terminal.inheritWorkingDirectory, [&app]( bool ) { app.savePreferences(); } );
	panel->addChoice(
		{ "newTerminalBehavior", "terminal.behavior",
		  app.i18n( "new_terminal_behavior", "New Terminal Behavior" ),
		  app.i18n( "new_terminal_behavior_desc",
					"Choose where new terminal sessions are opened." ) },
		{ app.i18n( "open_in_same_tabbar", "Open in Current Tab Bar" ),
		  app.i18n( "open_in_vertical_split", "Open in New Vertical Split" ),
		  app.i18n( "open_in_horizontal_split", "Open in New Horizontal Split" ) },
		[&app] { return static_cast<size_t>( app.config->terminal.newTerminalBehavior ); },
		[&app]( size_t selected ) {
			app.config->terminal.newTerminalBehavior =
				static_cast<NewTerminalBehavior>( std::min( selected, size_t{ 2 } ) );
			app.savePreferences();
		} );
	terminalSettings.addExclusiveMode( app.config->terminal.exclusiveMode );
	panel->addBool(
		{ "smoothScroll", "terminal.behavior", app.i18n( "smooth_scroll", "Smooth Scrolling" ),
		  app.i18n( "smooth_scroll_desc", "Animate scrolling from mouse wheels and trackpads." ) },
		&app.config->ui.smoothScroll, [&app]( bool value ) {
			app.scene->setSmoothScrollEnabled( value, true );
			app.savePreferences();
		} );
	panel->addBool(
		{ "closeTerminalTabOnExit", "terminal.behavior",
		  app.i18n( "close_terminal_tab_on_exit", "Close Terminal Tab on Exit" ),
		  app.i18n( "close_terminal_tab_on_exit_tooltip", "Close a tab when its process exits." ) },
		&app.config->terminal.closeOnExit, [&app]( bool value ) {
			app.terminalConfig.closeOnExit = value;
			app.forEachTerminal(
				[value]( UITerminal* terminal ) { terminal->getTerm()->setKeepAlive( !value ); } );
			app.savePreferences();
		} );
	panel->addBool( { "warnBeforeClosingTerminal", "terminal.behavior",
					  app.i18n( "warn_before_closing_tab", "Warn Before Closing Tab" ),
					  app.i18n( "warn_before_closing_tab_tooltip",
								"Ask before closing a terminal while a program is running." ) },
					&app.config->window.warnBeforeClose, [&app]( bool value ) {
						app.warnBeforeClose = value;
						app.savePreferences();
					} );
	terminalSettings.addFrameBuffer( app.config->terminal.useFrameBuffer );

	panel->addCategory( "terminal.appearance", app.i18n( "terminal", "Terminal" ),
						app.i18n( "appearance", "Appearance" ) );
	terminalSettings.addColorScheme(
		app.terminalColorSchemes,
		[&app]() -> const std::string& { return app.config->theme.colorScheme; },
		[&app]( const std::string& name ) {
			app.config->theme.colorScheme = name;
			const auto found = app.terminalColorSchemes.find( name );
			app.selectedColorScheme =
				found == app.terminalColorSchemes.end() ? nullptr : &found->second;
			if ( app.selectedColorScheme ) {
				app.forEachTerminal( [&app]( UITerminal* terminal ) {
					terminal->setColorScheme( *app.selectedColorScheme );
				} );
			} else {
				const auto defaultScheme = TerminalColorScheme::getDefault();
				app.forEachTerminal( [&defaultScheme]( UITerminal* terminal ) {
					terminal->setColorScheme( defaultScheme );
				} );
			}
		},
		true );
	terminalSettings.addAppearance( app.config->terminal );
	panel->addBool( { "alwaysShowTabBar", "terminal.appearance",
					  app.i18n( "always_show_tab_bar", "Always Show Tab Bar" ),
					  app.i18n( "always_show_tab_bar_desc",
								"Show the tab bar even when it contains one tab." ) },
					&app.config->window.alwaysShowTabBar, [&app]( bool value ) {
						app.tabSplitter->setHideTabBarOnSingleTab( !value );
						app.savePreferences();
					} );

	panel->addChoice(
		{ "tabPosition", "terminal.appearance", app.i18n( "tab_position", "Tab Bar Position" ),
		  app.i18n( "tab_position_desc", "Choose the edge of the terminal that holds the tabs." ) },
		{ app.i18n( "tab_position_top", "Top" ), app.i18n( "tab_position_bottom", "Bottom" ),
		  app.i18n( "tab_position_left", "Left" ), app.i18n( "tab_position_right", "Right" ) },
		[&app] { return static_cast<size_t>( app.config->window.tabPosition ); },
		[&app]( size_t selected ) {
			const auto position =
				static_cast<UITabWidget::TabPosition>( std::min( selected, size_t{ 3 } ) );
			app.config->window.tabPosition = position;
			app.tabSplitter->forEachTabWidget(
				[position]( UITabWidget* tabs ) { tabs->setTabPosition( position ); } );
			app.savePreferences();
		} );

	panel->addBool(
		{ "showTabBarWhenSplit", "terminal.appearance",
		  app.i18n( "show_tab_bar_when_split", "Show Tab Bar When Split" ),
		  app.i18n( "show_tab_bar_when_split_desc",
					"Show single-tab bars when the terminal is split into multiple panes." ) },
		&app.config->window.showTabBarWhenSplit, [&app]( bool value ) {
			app.tabSplitter->setShowTabBarWhenSplit( value );
			app.savePreferences();
		} );

	panel->build();
	settingsWindow->on( Event::OnWindowReady, [panel]( const Event* ) {
		panel->runOnMainThread( [panel] { panel->focusSearch(); } );
	} );
	settingsWindow->setKeyBindingCommand( "closeWindow",
										  [settingsWindow] { settingsWindow->closeWindow(); } );
	settingsWindow->getKeyBindings().addKeybind( { KEY_ESCAPE }, "closeWindow" );
	settingsWindow->on( Event::OnWindowClose, [&app]( const Event* ) {
		app.savePreferences();
		if ( app.tabSplitter && app.tabSplitter->getCurWidget() )
			app.tabSplitter->getCurWidget()->setFocus();
	} );
	settingsWindow->center();
	settingsWindow->showWhenReady();
	panel->focusSearch();
	return settingsWindow;
}

} // namespace eterm
