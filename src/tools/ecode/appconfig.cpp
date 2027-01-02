#include "appconfig.hpp"
#include "customwidgets.hpp"
#include "ecode.hpp"
#include "plugins/plugin.hpp"
#include "plugins/pluginmanager.hpp"
#include "uidesignpreviewtab.hpp"
#include "uifilenotdisplayed.hpp"
#include "uimarkdownpreview.hpp"
#include "version.hpp"
#include <eepp/graphics/fonttruetype.hpp>
#include <eepp/graphics/renderer/renderer.hpp>
#include <eepp/network/uri.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/iostreamfile.hpp>
#include <eepp/system/iostreamstring.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/sha256.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/doc/syntaxdefinitionmanager.hpp>
#include <eepp/ui/tools/uiaudioplayer.hpp>
#include <eepp/ui/tools/uiimageviewer.hpp>
#include <eepp/ui/uinodelink.hpp>
#include <eepp/window/platformhelper.hpp>
#include <eepp/window/runtime.hpp>
#include <eterm/ui/uiterminal.hpp>

#include <charconv>
#include <nlohmann/json.hpp>

using namespace EE::Network;
using namespace eterm::UI;
using eterm::Terminal::ProgramResume;
using json = nlohmann::json;
using namespace std::literals;

namespace ecode {

std::optional<std::vector<Uint32>> CodeEditorConfig::parseColumnRulers( std::string_view text ) {
	std::vector<Uint32> columns;
	text = String::trim( text, " \t"sv );
	if ( text.empty() )
		return columns;
	for ( ;; ) {
		const auto comma = text.find( ',' );
		const auto token = String::trim( text.substr( 0, comma ), " \t"sv );
		if ( token.empty() )
			return std::nullopt;
		Uint32 column = 0;
		const auto* end = token.data() + token.size();
		const auto result = std::from_chars( token.data(), end, column );
		if ( result.ec != std::errc{} || result.ptr != end || column < 1 || column > 1000 )
			return std::nullopt;
		columns.push_back( column );
		if ( comma == std::string_view::npos )
			break;
		text.remove_prefix( comma + 1 );
	}
	std::sort( columns.begin(), columns.end() );
	columns.erase( std::unique( columns.begin(), columns.end() ), columns.end() );
	return columns;
}

std::string CodeEditorConfig::columnRulersToString() const {
	std::string result;
	for ( const auto column : columnRulers ) {
		if ( !result.empty() )
			result += ", ";
		result += std::to_string( column );
	}
	return result;
}

void CodeEditorConfig::applyDiffImagePreviewMaxHeight( UIDiffView& diffView ) const {
	if ( diffView.isImageDiff() && diffView.getLayoutHeightPolicy() == SizePolicy::WrapContent )
		diffView.setMaxHeightEq( std::to_string( diffImagePreviewMaxHeight ) + "dp" );
}

std::string characterAlignmentToString( CharacterAlignment alignment ) {
	switch ( alignment ) {
		case CharacterAlignment::Left:
			return "left";
			break;
		case CharacterAlignment::Center:
			return "center";
			break;
		case CharacterAlignment::Right:
			return "right";
			break;
	}
	return "left";
}

CharacterAlignment characterAlignmentFromString( const std::string_view& str ) {
	if ( str == "center" )
		return CharacterAlignment::Center;
	if ( str == "right" )
		return CharacterAlignment::Right;
	return CharacterAlignment::Left;
}

static EE::UI::Doc::TextDocument::AutoIndentConfig autoIndentFromString( const std::string& str ) {
	if ( str == "none" )
		return EE::UI::Doc::TextDocument::AutoIndentConfig::None;
	if ( str == "preserve" )
		return EE::UI::Doc::TextDocument::AutoIndentConfig::Preserve;
	return EE::UI::Doc::TextDocument::AutoIndentConfig::Smart;
}

static std::string
autoIndentToString( const EE::UI::Doc::TextDocument::AutoIndentConfig& autoIndent ) {
	if ( autoIndent == EE::UI::Doc::TextDocument::AutoIndentConfig::None )
		return "none";
	if ( autoIndent == EE::UI::Doc::TextDocument::AutoIndentConfig::Preserve )
		return "preserve";
	return "smart";
}

static PanelPosition panelPositionFromString( const std::string& str ) {
	if ( String::toLower( str ) == "right" )
		return PanelPosition::Right;
	return PanelPosition::Left;
}

static std::string panelPositionToString( const PanelPosition& pos ) {
	if ( pos == PanelPosition::Right )
		return "right";
	return "left";
}

static BuildErrorDisplay buildErrorDisplayFromString( std::string_view mode ) {
	if ( mode == "line_marker" )
		return BuildErrorDisplay::LineMarker;
	if ( mode == "inline_message" )
		return BuildErrorDisplay::InlineMessage;
	return BuildErrorDisplay::Off;
}

static std::string_view buildErrorDisplayToString( BuildErrorDisplay mode ) {
	if ( mode == BuildErrorDisplay::LineMarker )
		return "line_marker";
	if ( mode == BuildErrorDisplay::InlineMessage )
		return "inline_message";
	return "off";
}

static std::vector<std::string> urlEncode( const std::vector<std::string>& vec ) {
	std::vector<std::string> encoded;
	for ( const auto& item : vec )
		encoded.emplace_back( URI::encode( item ) );
	return encoded;
}

static std::vector<std::string> urlDecode( const std::vector<std::string>& vec ) {
	std::vector<std::string> decoded;
	for ( const auto& item : vec )
		decoded.emplace_back( URI::decode( item ) );
	return decoded;
}

void AppConfig::loadLoggingConfig( const std::string& confPath ) {
	// A pathless INI parser reads the early policy without logging before the sink is ready.
	IOStreamFile stream( confPath + "config.cfg" );
	logging.load( IniFile( stream ) );
}

void AppConfig::load( const std::string& confPath, std::string& keybindingsPath,
					  std::string& initColorScheme, std::vector<std::string>& recentFiles,
					  std::vector<std::string>& recentFolders, const std::string& resPath,
					  PluginManager* pluginManager, const Sizei& displaySize, bool sync ) {
	keybindingsPath = confPath + "keybindings.cfg";
	const auto configPath = confPath + "config.cfg";
	const auto statePath = confPath + "state.cfg";
	const bool newProfile =
		!FileSystem::fileExists( configPath ) && !FileSystem::fileExists( statePath );
	ini.loadFromFile( configPath );
	logging.load( ini );
	iniState.loadFromFile( statePath );
	std::string recent = iniState.getValue( "files", "recentfiles", "" );
	recentFiles = urlDecode( String::split( recent, ';' ) );
	std::string recentFol = iniState.getValue( "folders", "recentfolders", "" );
	recentFolders = urlDecode( String::split( recentFol, ';' ) );
	initColorScheme = editor.colorScheme = ini.getValue( "editor", "colorscheme", "eepp" );
	editor.fontSize = ini.getValue( "editor", "font_size", "11dp" );
	const Sizei desiredRes( 1280, 720 );
	Sizei defWinSize( desiredRes.getWidth(), desiredRes.getHeight() );
	if ( displaySize.getWidth() > desiredRes.getWidth() &&
		 displaySize.getWidth() - desiredRes.getWidth() > 60 ) {
		defWinSize.setWidth( desiredRes.getWidth() );
	} else {
		defWinSize.setWidth( displaySize.getWidth() - 60 );
	}
	if ( displaySize.getHeight() > desiredRes.getHeight() &&
		 displaySize.getHeight() - desiredRes.getHeight() > 60 ) {
		defWinSize.setHeight( desiredRes.getHeight() );
	} else {
		defWinSize.setHeight( displaySize.getHeight() - 60 );
	}
	windowState.size.setWidth( iniState.getValueI( "window", "width", defWinSize.getWidth() ) );
	windowState.size.setHeight( iniState.getValueI( "window", "height", defWinSize.getHeight() ) );
	windowState.maximized = iniState.getValueB( "window", "maximized", false );
	windowState.pixelDensity = iniState.getValueF( "window", "pixeldensity" );
	windowState.useLegacyPixelDensity =
		windowState.pixelDensity > 0.f && !iniState.keyValueExists( "window", "pixeldensitymode" );
	windowState.pixelDensityMode = newProfile
									   ? EE::Window::Window::getNewProfilePixelDensityMode()
									   : EE::Window::Window::pixelDensityModeFromString(
											 iniState.getValue( "window", "pixeldensitymode" ) );
	if ( newProfile && windowState.pixelDensityMode == PixelDensityMode::BestFit ) {
		// Other startup code can write profile files before the first full config save.
		iniState.setValue(
			"window", "pixeldensitymode",
			EE::Window::Window::pixelDensityModeToString( windowState.pixelDensityMode ) );
		if ( !iniState.writeFileAtomic() )
			Log::warning( "Could not save the initial UI scale mode to %s", statePath.c_str() );
	}
	windowState.displayDensityOverrides =
		EE::Window::Window::loadDisplayDensityOverrides( iniState );
	windowState.pixelDensityReferencePPI =
		iniState.getValueF( "window", "pixeldensityreferenceppi", 0.f );
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const char* windowIcon = "icon/ecode-macos.png";
#else
	const char* windowIcon = "icon/ecode.png";
#endif
	windowState.winIcon = ini.getValue( "window", "winicon", resPath + windowIcon );
	windowState.panelPartition = iniState.getValue( "window", "panel_partition", "15%" );
	windowState.statusBarPartition = iniState.getValue( "window", "status_bar_partition", "85%" );
	windowState.rightPanelPartition = iniState.getValue( "window", "right_panel_partition", "75%" );
	windowState.displayIndex = iniState.getValueI( "window", "display_index", 0 );
	windowState.position.x = iniState.getValueI( "window", "x", -1 );
	windowState.position.y = iniState.getValueI( "window", "y", -1 );
	windowState.lastRunVersion = iniState.getValueU( "editor", "last_run_version", 0 );
	windowState.sidePanelTabsOrder =
		String::split( iniState.getValue( "ui", "side_panel_tabs_order", "" ), ',' );
	screenshot.savePath = ini.getValue( "screenshots", "save_path", "" );
	screenshot.filenamePattern =
		ini.getValue( "screenshots", "filename_pattern", "ecode-%Y-%m-%d-%H-%M-%S.png" );
	screenshot.saveFormat = ini.getValue( "screenshots", "save_format", "png" );
	if ( Image::extensionToSaveType( screenshot.saveFormat ) == Image::SaveType::Unknown )
		screenshot.saveFormat = "png";
	editor.showLineNumbers = ini.getValueB( "editor", "show_line_numbers", true );
	editor.showWhiteSpaces = ini.getValueB( "editor", "show_white_spaces", true );
	editor.showLineEndings = ini.getValueB( "editor", "show_line_endings", false );
	editor.showIndentationGuides = ini.getValueB( "editor", "show_indentation_guides", false );
	editor.highlightMatchingBracket =
		ini.getValueB( "editor", "highlight_matching_brackets", true );
	editor.highlightCurrentLine = ini.getValueB( "editor", "highlight_current_line", true );
	editor.verticalScrollbar = ini.getValueB( "editor", "vertical_scrollbar", true );
	editor.horizontalScrollbar = ini.getValueB( "editor", "horizontal_scrollbar", true );
	editor.openDocumentsInMainSplit =
		ini.getValueB( "editor", "open_documents_in_main_split", false );
	editor.fontFeatures =
		Graphics::Text::fontFeaturesFromString( ini.getValue( "editor", "font_features" ) );
	std::string defaultUIFontSize = "11dp";
	if ( !ini.keyValueExists( "ui", "font_size" ) ||
		 !ini.keyValueExists( "ui", "panel_font_size" ) )
		defaultUIFontSize = String::fromFloat( PlatformHelper::getSystemUIFontSize( 11.f ), "dp" );
	ui.fontSize = ini.getValue( "ui", "font_size", defaultUIFontSize );
	ui.panelFontSize = ini.getValue( "ui", "panel_font_size", defaultUIFontSize );
	ui.showSidePanel = ini.getValueB( "ui", "show_side_panel", true );
	ui.showStatusBar = ini.getValueB( "ui", "show_status_bar", true );
	ui.showMenuBar = ini.getValueB( "ui", "show_menu_bar", false );
	ui.welcomeScreen = ini.getValueB( "ui", "welcome_screen", true );
	ui.exitOnClose = ini.getValueB( "window", "exit_on_close", ui.exitOnClose );
	ui.openFilesInNewWindow = ini.getValueB( "ui", "open_files_in_new_window", false );
	ui.openProjectInNewWindow = ini.getValueB( "ui", "open_project_in_new_window", false );
	ui.nativeFileDialogs = ini.getValueB( "ui", "native_file_dialogs", false );
	ui.imagesQuickPreview = ini.getValueB( "ui", "images_quick_preview", false );
	ui.openSvgAsImage = ini.getValueB( "ui", "open_svg_as_image", false );
	ui.smoothScroll =
		ini.getValueB( "ui", "smooth_scroll",
					   ini.getValueB( "editor", "smooth_scroll",
									  ini.getValueB( "terminal", "smooth_scroll", false ) ) );
	ui.panelPosition = panelPositionFromString( ini.getValue( "ui", "panel_position", "left" ) );
	ui.sansSerifFont = ini.getValue( "ui", "serif_font", "fonts/NotoSans-Regular.ttf" );
	ui.monospaceFont = ini.getValue( "ui", "monospace_font", "fonts/DejaVuSansMono.ttf" );
	ui.terminalFont =
		ini.getValue( "ui", "terminal_font", "fonts/DejaVuSansMonoNerdFontComplete.ttf" );
	ui.fallbackFont = ini.getValue( "ui", "fallback_font", "fonts/DroidSansFallbackFull.ttf" );
	ui.theme = ini.getValue( "ui", "theme" );
	ui.language = ini.getValue( "ui", "language" );
	ui.colorScheme =
		ColorSchemePreferences::fromStringExt( ini.getValue( "ui", "ui_color_scheme", "system" ) );
	ui.fontHinting =
		FontTrueType::fontHintingFromString( ini.getValue( "ui", "font_hinting", "full" ) );
	ui.fontAntialiasing = FontTrueType::fontAntialiasingFromString(
		ini.getValue( "ui", "font_antialiasing", "grayscale" ) );
	ui.fontFeatures =
		Graphics::Text::fontFeaturesFromString( ini.getValue( "ui", "font_features" ) );
	ui.editorFontInInputFields = ini.getValueB( "ui", "editor_font_in_input_fields", true );

	doc.trimTrailingWhitespaces = ini.getValueB( "document", "trim_trailing_whitespaces", false );
	doc.forceNewLineAtEndOfFile =
		ini.getValueB( "document", "force_new_line_at_end_of_file", false );
	doc.autoDetectIndentType = ini.getValueB( "document", "auto_detect_indent_type", true );
	doc.autoIndent = autoIndentFromString( ini.getValue( "document", "auto_indent", "smart" ) );
	doc.writeUnicodeBOM = ini.getValueB( "document", "write_bom", false );
	doc.indentWidth = ini.getValueI( "document", "indent_width", 4 );
	doc.indentSpaces = ini.getValueB( "document", "indent_spaces", false );
	doc.tabStops = ini.getValueB( "document", "tab_stops", true );
	doc.tabOutEnabled = ini.getValueB( "document", "tab_out_enabled", false );
	doc.tabOutChars = ini.getValue( "document", "tab_out_chars", ")]}'\":;>," );
	doc.lineEndings =
		TextFormat::stringToLineEnding( ini.getValue( "document", "line_endings", "LF" ) );
	editor.newTabPosition =
		NewTabPosition::fromString( ini.getValue( "editor", "new_tab_position", "last" ) );
	editor.customDateFormat = ini.getValue( "editor", "custom_date_format", "%d.%m.%Y %H:%M:%S" );
	// Migrate old data
	if ( ini.keyValueExists( "document", "windows_line_endings" ) &&
		 !ini.keyValueExists( "document", "line_endings" ) &&
		 ini.getValueB( "document", "windows_line_endings" ) == true ) {
		doc.lineEndings = TextFormat::LineEnding::CRLF;
	}

	doc.tabWidth = eemax( 2, ini.getValueI( "document", "tab_width", 4 ) );
	doc.lineBreakingColumn = eemax( 0, ini.getValueI( "document", "line_breaking_column", 100 ) );
	editor.autoCloseBrackets = ini.getValue( "editor", "auto_close_brackets", "" );
	editor.highlightSelectionMatch = ini.getValueB( "editor", "highlight_selection_match", true );
	editor.colorPickerSelection = ini.getValueB( "editor", "color_picker_selection", true );
	editor.colorPreview = ini.getValueB( "editor", "color_preview", true );
	editor.inlineColorBoxes = ini.getValueB( "editor", "inline_color_boxes", false );
	editor.minimap = ini.getValueB( "editor", "minimap", true );
	editor.showDocInfo = ini.getValueB( "editor", "show_doc_info", true );
	editor.hideTabBarOnSingleTab = ini.getValueB( "editor", "hide_tab_bar_on_single_tab", false );
	editor.hideTabBar = ini.getValueB( "editor", "hide_tab_bar", false );
	editor.tabSwitcher = ini.getValueB( "editor", "tab_switcher", false );
	editor.restoreEditorSelectionOnFocus =
		ini.getValueB( "editor", "restore_editor_selection_on_focus", true );
	editor.tabJumpMode =
		UITabWidget::tabJumpModefromString( ini.getValue( "editor", "tab_jump_mode", "linear" ) );
	editor.diffViewMode = ini.getValue( "editor", "diff_view_mode", "unified" ) == "side_by_side"
							  ? UIDiffView::ViewMode::SideBySide
							  : UIDiffView::ViewMode::Unified;
	editor.diffImagePreviewMaxHeight = ini.getValueI( "editor", "diff_image_preview_max_height",
													  UIDiffView::DefaultImagePreviewMaxHeight );
	if ( editor.diffImagePreviewMaxHeight <= 0 )
		editor.diffImagePreviewMaxHeight = UIDiffView::DefaultImagePreviewMaxHeight;

	editor.singleClickNavigation = ini.getValueB( "editor", "single_click_tree_navigation", false );
	editor.previewTabs = ini.getValueB( "editor", "preview_tabs", false );
	editor.syncProjectTreeWithEditor =
		ini.getValueB( "editor", "sync_project_tree_with_editor", true );
	editor.autoCloseXMLTags = ini.getValueB( "editor", "auto_close_xml_tags", true );
	editor.lineSpacing = ini.getValue( "editor", "line_spacing", "0dp" );
	editor.cursorBlinkingTime =
		Time::fromString( ini.getValue( "editor", "cursor_blinking_time", "0.5s" ) );
	const auto cursorShape = ini.getValue( "editor", "cursor_shape", "bar" );
	if ( cursorShape == "block" )
		editor.cursorShape = UICodeEditor::CursorShape::Block;
	else if ( cursorShape == "underline" )
		editor.cursorShape = UICodeEditor::CursorShape::Underline;
	else
		editor.cursorShape = UICodeEditor::CursorShape::Bar;
	editor.linesRelativePosition = ini.getValueB( "editor", "lines_relative_position", false );
	editor.autoReloadOnDiskChange = ini.getValueB( "editor", "auto_reload_on_disk_change", false );

	editor.wrapMode = LineWrap::toLineWrapMode( ini.getValue( "editor", "wrap_mode", "word" ) );
	editor.wrapType = LineWrap::toLineWrapType( ini.getValue( "editor", "wrap_type", "viewport" ) );
	editor.wrapKeepIndentation = ini.getValueB( "editor", "wrap_keep_indentation", true );
	editor.columnRulers =
		CodeEditorConfig::parseColumnRulers( ini.getValue( "editor", "column_rulers", "" ) )
			.value_or( std::vector<Uint32>{} );

	editor.codeFoldingEnabled = ini.getValueB( "editor", "code_folding_enabled", true );
	editor.codeFoldingAlwaysVisible =
		ini.getValueB( "editor", "code_folding_always_visible", false );
	editor.codeFoldingRefreshFreq =
		Time::fromString( ini.getValue( "editor", "code_folding_refresh_frequency", "2s" ) );
	editor.tabIndentCharacter = ini.getValue( "editor", "tab_indent_character" );
	editor.tabIndentAlignment = characterAlignmentFromString(
		ini.getValue( "editor", "tab_indent_alignment",
					  characterAlignmentToString( CharacterAlignment::Center ) ) );

	searchBarConfig.caseSensitive = ini.getValueB( "search_bar", "case_sensitive", false );
	searchBarConfig.luaPattern = ini.getValueB( "search_bar", "lua_pattern", false );
	searchBarConfig.regex = ini.getValueB( "search_bar", "regex", false );
	searchBarConfig.wholeWord = ini.getValueB( "search_bar", "whole_word", false );
	searchBarConfig.escapeSequence = ini.getValueB( "search_bar", "escape_sequence", false );

	globalSearchBarConfig.caseSensitive =
		ini.getValueB( "global_search_bar", "case_sensitive", false );
	globalSearchBarConfig.luaPattern = ini.getValueB( "global_search_bar", "lua_pattern", false );
	globalSearchBarConfig.regex = ini.getValueB( "global_search_bar", "regex", false );
	globalSearchBarConfig.wholeWord = ini.getValueB( "global_search_bar", "whole_word", false );
	globalSearchBarConfig.escapeSequence =
		ini.getValueB( "global_search_bar", "escape_sequence", false );
	globalSearchBarConfig.bufferOnlyMode =
		ini.getValueB( "global_search_bar", "buffer_only_mode", false );

	term.shell = ini.getValue( "terminal", "shell" );
	term.shellArgs = ini.getValue( "terminal", "shell_args",
								   Sys::getPlatformType() == Sys::PlatformType::Haiku ? "-l" : "" );
	term.fontSize = ini.getValue( "terminal", "font_size", "11dp" );
	term.colorScheme = ini.getValue( "terminal", "colorscheme", "eterm" );
	term.newTerminalOrientation = NewTerminalOrientation::fromString(
		ini.getValue( "terminal", "new_terminal_orientation", "vertical" ) );
	term.workingDir =
		TerminalWorkingDir::fromString( ini.getValue( "terminal", "working_dir", "project" ) );
	term.workingDirOther = ini.getValue( "terminal", "working_dir_other", "" );
	term.load( ini );
	term.unsupportedOSWarnDisabled =
		ini.getValueB( "terminal", "unsupported_os_warn_disabled", false );
	term.closeTerminalTabOnExit = ini.getValueB( "terminal", "close_terminal_tab_on_exit", false );
	term.warnBeforeClosingTab = ini.getValueB( "terminal", "warn_before_closing_tab", true );
	term.exclusiveMode = ini.getValueB( "terminal", "exclusive_mode", false );
	term.inheritWorkingDirectory = ini.getValueB( "terminal", "inherit_working_directory", true );
	term.programResume.load( ini, "terminal" );
	term.useFrameBuffer = ini.getValueB( "terminal", "framebuffer", term.useFrameBuffer );
	term.programStatus.load( ini );

	workspace.restoreLastSession = ini.getValueB( "workspace", "restore_last_session", false );
	workspace.checkForUpdatesAtStartup =
		ini.getValueB( "workspace", "check_for_updates_at_startup", true );
	workspace.sessionSnapshot = ini.getValueB( "workspace", "session_snapshot", true );

	build.openIssuesOnFailure = ini.getValueB( "build", "open_issues_on_failure", false );
	build.errorDisplay = buildErrorDisplayFromString( ini.getValue( "build", "error_display" ) );
	build.showSelectedErrorOnly = ini.getValueB( "build", "show_selected_error_only", false );

	std::map<std::string, bool> pluginsEnabled;
	const auto& creators = pluginManager->getDefinitions();
	for ( const auto& creator : creators ) {
		pluginsEnabled[creator.first] =
			ini.getValueB( "plugins", creator.first,
						   "autocomplete" == creator.first || "linter" == creator.first ||
							   "autoformatter" == creator.first || "lspclient" == creator.first ||
							   "git" == creator.first || "debugger" == creator.first ||
							   "aiassistant" == creator.first || "spellchecker" == creator.first );
	}

	languagesExtensions.priorities = ini.getKeyMap( "languages_extensions" );

	iniInfo = FileInfo( ini.path() );

	if ( !pluginManager->pluginsDisabled() )
		pluginManager->setPluginsEnabled( pluginsEnabled, sync );
}

void AppConfig::save( const std::vector<std::string>& recentFiles,
					  const std::vector<std::string>& recentFolders,
					  const std::string& panelPartition, const std::string& statusBarPartition,
					  EE::Window::Window* win, const std::string& colorSchemeName,
					  const SearchBarConfig& searchBarConfig,
					  const GlobalSearchBarConfig& globalSearchBarConfig,
					  PluginManager* pluginManager, bool terminalMode ) {

	FileInfo configInfo( ini.path() );
	if ( iniInfo.getModificationTime() != 0 &&
		 iniInfo.getModificationTime() != configInfo.getModificationTime() ) {
		ini.loadFromFile( ini.path() );
	}

	editor.colorScheme = colorSchemeName;
	if ( Runtime::mode() != RuntimeMode::Terminal ) {
		windowState.size = Sys::getPlatformType() == Sys::PlatformType::macOS
							   ? win->getSizeInScreenCoordinates()
							   : win->getLastWindowedSizeInScreenCoordinates();
		windowState.maximized = win->isMaximized();
		windowState.displayIndex = win->getCurrentDisplayIndex();
		windowState.position = win->getPosition();
		windowState.position.x = eemax( 0, windowState.position.x );
		windowState.position.y = eemax( 0, windowState.position.y );
		iniState.setValueI( "window", "width", windowState.size.getWidth() );
		iniState.setValueI( "window", "height", windowState.size.getHeight() );
		iniState.setValueB( "window", "maximized", windowState.maximized );
		iniState.setValueI( "window", "display_index", windowState.displayIndex );
		iniState.setValueI( "window", "x", windowState.position.x );
		iniState.setValueI( "window", "y", windowState.position.y );
	}
	logging.save( ini );
	ini.setValue( "editor", "colorscheme", editor.colorScheme );
	iniState.setValueF( "window", "pixeldensity", windowState.pixelDensity );
	// Keep the legacy startup behavior on later launches until the user changes the scale.
	if ( !windowState.useLegacyPixelDensity ) {
		iniState.setValue(
			"window", "pixeldensitymode",
			EE::Window::Window::pixelDensityModeToString( windowState.pixelDensityMode ) );
		iniState.setValueF( "window", "pixeldensityreferenceppi",
							windowState.pixelDensityReferencePPI );
	}
	EE::Window::Window::saveDisplayDensityOverrides( iniState,
													 windowState.displayDensityOverrides );
	iniState.setValue( "window", "panel_partition", panelPartition );
	iniState.setValue( "window", "status_bar_partition", statusBarPartition );
	iniState.setValue( "window", "right_panel_partition", windowState.rightPanelPartition );
	iniState.setValue( "files", "recentfiles", String::join( urlEncode( recentFiles ), ';' ) );
	iniState.setValue( "folders", "recentfolders",
					   String::join( urlEncode( recentFolders ), ';' ) );

	iniState.setValueU( "editor", "last_run_version", ecode::Version::getVersionNum() );
	ini.setValueB( "editor", "show_line_numbers", editor.showLineNumbers );
	ini.setValueB( "editor", "show_white_spaces", editor.showWhiteSpaces );
	ini.setValueB( "editor", "show_indentation_guides", editor.showIndentationGuides );
	ini.setValueB( "editor", "show_line_endings", editor.showLineEndings );
	ini.setValueB( "editor", "highlight_matching_brackets", editor.highlightMatchingBracket );
	ini.setValueB( "editor", "highlight_current_line", editor.highlightCurrentLine );
	ini.setValueB( "editor", "vertical_scrollbar", editor.verticalScrollbar );
	ini.setValueB( "editor", "horizontal_scrollbar", editor.horizontalScrollbar );
	ini.setValueB( "editor", "open_documents_in_main_split", editor.openDocumentsInMainSplit );
	ini.setValue( "editor", "font_features",
				  Graphics::Text::fontFeaturesToString( editor.fontFeatures ) );
	ini.setValue( "editor", "font_size", editor.fontSize.toString() );

	ini.setValue( "ui", "font_size", ui.fontSize.toString() );
	ini.setValue( "ui", "panel_font_size", ui.panelFontSize.toString() );
	if ( !terminalMode )
		ini.setValueB( "ui", "show_side_panel", ui.showSidePanel );
	ini.setValueB( "ui", "show_status_bar", ui.showStatusBar );
	ini.setValueB( "ui", "show_menu_bar", ui.showMenuBar );
	ini.setValueB( "ui", "welcome_screen", ui.welcomeScreen );
	ini.setValueB( "window", "exit_on_close", ui.exitOnClose );
	ini.setValueB( "ui", "open_files_in_new_window", ui.openFilesInNewWindow );
	ini.setValueB( "ui", "open_project_in_new_window", ui.openProjectInNewWindow );
	ini.setValueB( "ui", "native_file_dialogs", ui.nativeFileDialogs );
	ini.setValueB( "ui", "images_quick_preview", ui.imagesQuickPreview );
	ini.setValueB( "ui", "open_svg_as_image", ui.openSvgAsImage );
	ini.setValueB( "ui", "smooth_scroll", ui.smoothScroll );
	ini.deleteValue( "editor", "smooth_scroll" );
	ini.deleteValue( "terminal", "smooth_scroll" );
	ini.setValue( "ui", "panel_position", panelPositionToString( ui.panelPosition ) );
	ini.setValue( "ui", "serif_font", ui.sansSerifFont );
	ini.setValue( "ui", "monospace_font", ui.monospaceFont );
	ini.setValue( "ui", "terminal_font", ui.terminalFont );
	ini.setValue( "ui", "theme", ui.theme );
	ini.setValue( "ui", "language", ui.language );
	ini.setValue( "ui", "fallback_font", ui.fallbackFont );
	ini.setValue( "ui", "ui_color_scheme", ColorSchemePreferences::toString( ui.colorScheme ) );
	ini.setValue( "ui", "font_hinting", FontTrueType::fontHintingToString( ui.fontHinting ) );
	ini.setValue( "ui", "font_antialiasing",
				  FontTrueType::fontAntialiasingToString( ui.fontAntialiasing ) );
	ini.setValue( "ui", "font_features", Graphics::Text::fontFeaturesToString( ui.fontFeatures ) );
	ini.setValue( "screenshots", "save_path", screenshot.savePath );
	ini.setValue( "screenshots", "filename_pattern", screenshot.filenamePattern );
	ini.setValue( "screenshots", "save_format", screenshot.saveFormat );
	ini.setValueB( "ui", "editor_font_in_input_fields", ui.editorFontInInputFields );
	iniState.setValue( "ui", "side_panel_tabs_order",
					   String::join( windowState.sidePanelTabsOrder, ',' ) );

	ini.setValueB( "document", "trim_trailing_whitespaces", doc.trimTrailingWhitespaces );
	ini.setValueB( "document", "force_new_line_at_end_of_file", doc.forceNewLineAtEndOfFile );
	ini.setValueB( "document", "auto_detect_indent_type", doc.autoDetectIndentType );
	ini.setValue( "document", "auto_indent", autoIndentToString( doc.autoIndent ) );
	ini.setValueB( "document", "write_bom", doc.writeUnicodeBOM );
	ini.setValueI( "document", "indent_width", doc.indentWidth );
	ini.setValueB( "document", "tab_stops", doc.tabStops );
	ini.setValueB( "document", "tab_out_enabled", doc.tabOutEnabled );
	ini.setValue( "document", "tab_out_chars", doc.tabOutChars );
	ini.setValueB( "document", "indent_spaces", doc.indentSpaces );
	ini.setValue( "document", "line_endings", TextFormat::lineEndingToString( doc.lineEndings ) );
	ini.setValueI( "document", "tab_width", doc.tabWidth );
	ini.setValueI( "document", "line_breaking_column", doc.lineBreakingColumn );
	ini.setValue( "editor", "auto_close_brackets", editor.autoCloseBrackets );
	ini.setValueB( "editor", "highlight_selection_match", editor.highlightSelectionMatch );
	ini.setValueB( "editor", "color_picker_selection", editor.colorPickerSelection );
	ini.setValueB( "editor", "color_preview", editor.colorPreview );
	ini.setValueB( "editor", "inline_color_boxes", editor.inlineColorBoxes );
	ini.setValueB( "editor", "minimap", editor.minimap );
	ini.setValueB( "editor", "show_doc_info", editor.showDocInfo );
	ini.setValueB( "editor", "hide_tab_bar_on_single_tab", editor.hideTabBarOnSingleTab );
	ini.setValueB( "editor", "hide_tab_bar", editor.hideTabBar );
	ini.setValueB( "editor", "tab_switcher", editor.tabSwitcher );
	ini.setValueB( "editor", "restore_editor_selection_on_focus",
				   editor.restoreEditorSelectionOnFocus );
	ini.setValue( "editor", "tab_jump_mode",
				  UITabWidget::tabJumpModeToString( editor.tabJumpMode ) );
	ini.setValue( "editor", "new_tab_position", NewTabPosition::toString( editor.newTabPosition ) );
	ini.setValue( "editor", "custom_date_format", editor.customDateFormat );
	ini.setValue( "editor", "diff_view_mode",
				  editor.diffViewMode == UIDiffView::ViewMode::SideBySide ? "side_by_side"
																		  : "unified" );
	ini.setValueI( "editor", "diff_image_preview_max_height", editor.diffImagePreviewMaxHeight );
	ini.setValueB( "editor", "single_click_tree_navigation", editor.singleClickNavigation );
	ini.setValueB( "editor", "preview_tabs", editor.previewTabs );
	ini.setValueB( "editor", "sync_project_tree_with_editor", editor.syncProjectTreeWithEditor );
	ini.setValueB( "editor", "auto_close_xml_tags", editor.autoCloseXMLTags );
	ini.setValue( "editor", "line_spacing", editor.lineSpacing.toString() );
	ini.setValue( "editor", "cursor_blinking_time", editor.cursorBlinkingTime.toString() );
	switch ( editor.cursorShape ) {
		case UICodeEditor::CursorShape::Bar:
			ini.setValue( "editor", "cursor_shape", "bar" );
			break;
		case UICodeEditor::CursorShape::Block:
			ini.setValue( "editor", "cursor_shape", "block" );
			break;
		case UICodeEditor::CursorShape::Underline:
			ini.setValue( "editor", "cursor_shape", "underline" );
			break;
	}
	ini.setValueB( "editor", "lines_relative_position", editor.linesRelativePosition );
	ini.setValueB( "editor", "auto_reload_on_disk_change", editor.autoReloadOnDiskChange );

	ini.setValue( "editor", "wrap_mode", LineWrap::fromLineWrapMode( editor.wrapMode ) );
	ini.setValue( "editor", "wrap_type", LineWrap::fromLineWrapType( editor.wrapType ) );
	ini.setValueB( "editor", "wrap_keep_indentation", editor.wrapKeepIndentation );
	ini.setValue( "editor", "column_rulers", editor.columnRulersToString() );

	ini.setValueB( "editor", "code_folding_enabled", editor.codeFoldingEnabled );
	ini.setValueB( "editor", "code_folding_always_visible", editor.codeFoldingAlwaysVisible );
	ini.setValue( "editor", "code_folding_refresh_frequency",
				  editor.codeFoldingRefreshFreq.toString() );
	ini.setValue( "editor", "tab_indent_character", editor.tabIndentCharacter );
	ini.setValue( "editor", "tab_indent_alignment",
				  characterAlignmentToString( editor.tabIndentAlignment ) );

	ini.setValueB( "search_bar", "case_sensitive", searchBarConfig.caseSensitive );
	ini.setValueB( "search_bar", "lua_pattern", searchBarConfig.luaPattern );
	ini.setValueB( "search_bar", "regex", searchBarConfig.regex );
	ini.setValueB( "search_bar", "whole_word", searchBarConfig.wholeWord );
	ini.setValueB( "search_bar", "escape_sequence", searchBarConfig.escapeSequence );

	ini.setValueB( "global_search_bar", "case_sensitive", globalSearchBarConfig.caseSensitive );
	ini.setValueB( "global_search_bar", "lua_pattern", globalSearchBarConfig.luaPattern );
	ini.setValueB( "global_search_bar", "regex", globalSearchBarConfig.regex );
	ini.setValueB( "global_search_bar", "whole_word", globalSearchBarConfig.wholeWord );
	ini.setValueB( "global_search_bar", "escape_sequence", globalSearchBarConfig.escapeSequence );
	ini.setValueB( "global_search_bar", "buffer_only_mode", globalSearchBarConfig.bufferOnlyMode );

	ini.setValue( "terminal", "shell", term.shell );
	ini.setValue( "terminal", "shell_args", term.shellArgs );
	ini.setValue( "terminal", "font_size", term.fontSize.toString() );
	ini.setValue( "terminal", "colorscheme", term.colorScheme );
	ini.setValue( "terminal", "new_terminal_orientation",
				  NewTerminalOrientation::toString( term.newTerminalOrientation ) );
	ini.setValue( "terminal", "working_dir", TerminalWorkingDir::toString( term.workingDir ) );
	ini.setValue( "terminal", "working_dir_other", term.workingDirOther );
	term.save( ini, true );
	ini.setValueB( "terminal", "unsupported_os_warn_disabled", term.unsupportedOSWarnDisabled );
	ini.setValueB( "terminal", "close_terminal_tab_on_exit", term.closeTerminalTabOnExit );
	ini.setValueB( "terminal", "warn_before_closing_tab", term.warnBeforeClosingTab );
	ini.setValueB( "terminal", "exclusive_mode", term.exclusiveMode );
	ini.setValueB( "terminal", "inherit_working_directory", term.inheritWorkingDirectory );
	term.programResume.save( ini, "terminal" );
	ini.setValueB( "terminal", "framebuffer", term.useFrameBuffer );
	term.programStatus.save( ini );
	ini.setValueB( "window", "vsync", context.VSync );
	ini.setValue( "window", "glversion",
				  Renderer::graphicsLibraryVersionToString( context.Version ) );
	ini.setValueI( "window", "multisamples", context.Multisamples );
	ini.setValueI( "window", "frameratelimit", context.FrameRateLimit );

	ini.setValueB( "workspace", "restore_last_session", workspace.restoreLastSession );
	ini.setValueB( "workspace", "check_for_updates_at_startup",
				   workspace.checkForUpdatesAtStartup );
	ini.setValueB( "workspace", "session_snapshot", workspace.sessionSnapshot );

	ini.setValueB( "build", "open_issues_on_failure", build.openIssuesOnFailure );
	ini.setValue( "build", "error_display", buildErrorDisplayToString( build.errorDisplay ) );
	ini.setValueB( "build", "show_selected_error_only", build.showSelectedErrorOnly );

	if ( !pluginManager->pluginsDisabled() ) {
		const auto& pluginsEnabled = pluginManager->getPluginsEnabled();
		for ( const auto& plugin : pluginsEnabled )
			ini.setValueB( "plugins", plugin.first, plugin.second );
	}

	for ( const auto& langExt : languagesExtensions.priorities )
		ini.setValue( "languages_extensions", langExt.first, langExt.second );

	pluginManager->forEachPlugin( [this]( Plugin* plugin ) { plugin->onSaveState( &iniState ); } );

	ini.writeFile();
	iniState.writeFile();
}

struct ProjectPath {
	std::string path;
	TextRange selection{ { 0, 0 }, { 0, 0 } };
	ProjectPath() {}
	ProjectPath( const std::string& path, const TextRange& selection ) :
		path( path ), selection( selection ) {}

	std::string toString() { return URI::encode( path ) + ";" + selection.toString(); }

	static ProjectPath fromString( const std::string& str ) {
		auto split = String::split( str, ';' );
		if ( !split.empty() ) {
			ProjectPath pp;
			pp.path = URI::decode( split[0] );
			pp.selection = split.size() >= 2
							   ? TextRange::fromString( split[1] )
							   : TextRange( TextPosition( 0, 0 ), TextPosition( 0, 0 ) );
			return pp;
		}
		return {};
	}
};

json AppConfig::saveNode( Node* node, json* programRecords ) {
	// Saved only for the preview tabs: the rest of the tabs keep the format they always had.
	const auto savePreview = []( json& file, const UITab* tab ) {
		if ( tab->hasClass( UICodeEditorSplitter::PreviewTabClass ) )
			file["preview"] = true;
	};
	json res;
	if ( node->isType( UI_TYPE_SPLITTER ) ) {
		UISplitter* splitter = node->asType<UISplitter>();
		res["type"] = "splitter";
		res["split"] = splitter->getSplitPartition().toString();
		res["orientation"] =
			splitter->getOrientation() == UIOrientation::Horizontal ? "horizontal" : "vertical";
		res["first"] = saveNode( splitter->getFirstWidget(), programRecords );
		res["last"] = saveNode( splitter->getLastWidget(), programRecords );
	} else if ( node->isType( UI_TYPE_NODELINK ) && node->asType<UINodeLink>()->getNodeLink() ) {
		return saveNode( node->asType<UINodeLink>()->getNodeLink(), programRecords );
	} else if ( node->isType( UI_TYPE_TABWIDGET ) ) {
		UITabWidget* tabWidget = node->asType<UITabWidget>();
		std::vector<json> files;
		for ( size_t i = 0; i < tabWidget->getTabCount(); ++i ) {
			Node* ownedWidget = tabWidget->getTab( i )->getOwnedWidget();
			if ( !ownedWidget )
				continue;
			if ( ownedWidget->isType( UI_TYPE_CODEEDITOR ) ) {
				UICodeEditor* editor = ownedWidget->asType<UICodeEditor>();
				if ( !editor->getDocument().getFilePath().empty() ||
					 !editor->getDocument().getLoadingFilePath().empty() ) {
					json f;
					f["type"] = "editor";
					f["path"] = editor->getDocument().isLoading()
									? editor->getDocument().getLoadingFilePath()
									: editor->getDocument().getFilePath();
					f["selection"] = editor->getDocument().getSelections().toString();
					savePreview( f, tabWidget->getTab( i ) );
					files.emplace_back( f );
				}
			} else if ( ownedWidget->isType( UI_TYPE_TERMINAL ) ) {
				auto* terminal = ownedWidget->asType<UITerminal>();
				json f;
				f["type"] = "terminal";
				if ( terminal->isUsingCustomTitle() )
					f["title"] = terminal->getTitle();
				if ( programRecords ) {
					const auto& session = terminal->getTerm()->getSession();
					const auto program = session ? session->programResume() : nullptr;
					if ( program && ProgramResume::canSave( *program, term.programResume ) ) {
						f["program_resume_index"] = programRecords->size();
						programRecords->push_back( ProgramResume::descriptor( *program ) );
					}
				}
				files.emplace_back( std::move( f ) );
			} else if ( ownedWidget->isType( UI_TYPE_IMAGE_VIEWER ) ) {
				UIImageViewer* iv = ownedWidget->asType<UIImageViewer>();
				if ( iv->getImagePath().empty() )
					continue;
				json f;
				f["type"] = "image_viewer";
				f["path"] = iv->getImagePath();
				savePreview( f, tabWidget->getTab( i ) );
				files.emplace_back( f );
			} else if ( ownedWidget->isType( UI_TYPE_AUDIO_PLAYER ) ) {
				UIAudioPlayer* ap = ownedWidget->asType<UIAudioPlayer>();
				if ( ap->getFilePath().empty() )
					continue;
				json f;
				f["type"] = "audio_player";
				f["path"] = ap->getFilePath();
				savePreview( f, tabWidget->getTab( i ) );
				files.emplace_back( f );
			} else if ( ownedWidget->isType(
							static_cast<Uint32>( CustomWidgets::UI_TYPE_FILE_NOT_DISPLAYED ) ) ) {
				json f;
				f["type"] = "file_not_displayed";
				f["path"] = static_cast<UIFileNotDisplayed*>( ownedWidget )->getFilePath();
				savePreview( f, tabWidget->getTab( i ) );
				files.emplace_back( std::move( f ) );
			} else if ( ownedWidget->isWidget() &&
						ownedWidget->asType<UIWidget>()->hasClass( "markdown-preview" ) ) {
				auto* preview = ownedWidget->asType<UIMarkdownPreview>();
				if ( preview->getMarkdownView()->getDocumentPath().empty() )
					continue;
				json f;
				f["type"] = "markdown_preview";
				f["path"] = preview->getMarkdownView()->getDocumentPath();
				f["source_path"] = preview->getSourcePath();
				files.emplace_back( std::move( f ) );
			} else if ( ownedWidget->isWidget() && ownedWidget->asType<UIWidget>()->hasClass(
													   UIDesignPreviewTab::ClassName ) ) {
				auto* preview = static_cast<UIDesignPreviewTab*>( ownedWidget );
				auto path = preview->getLayoutPath();
				if ( path.empty() )
					continue;
				json f;
				f["type"] = "design_preview";
				f["path"] = std::move( path );
				f["stylesheets"] = preview->getStyleSheetPaths();
				files.emplace_back( std::move( f ) );
			} else if ( node->isWidget() ) {
				UIWidget* widget = ownedWidget->asType<UIWidget>();
				if ( widget->getClasses().size() == 1 ) {
					auto found = tabWidgetTypes.find( widget->getClasses()[0] );
					if ( found != tabWidgetTypes.end() ) {
						auto f = found->second.onSave( widget );
						f["type"] = found->first;
						if ( !f.contains( "title" ) || !f["title"].is_string() )
							f["title"] = tabWidget->getTab( i )->getText();
						files.emplace_back( f );
					}
				}
			}
		}
		res["type"] = "tabwidget";
		res["files"] = files;
		res["current_page"] = tabWidget->getTabSelectedIndex();
	}
	return res;
}

void AppConfig::saveProject( std::string projectFolder, UICodeEditorSplitter* editorSplitter,
							 const std::string& configPath, const ProjectConfig& docConfig,
							 const ProjectBuildConfiguration& buildConfig, bool onlyIfNeeded,
							 bool sessionSnapshot, bool showHiddenFiles,
							 PluginManager* pluginManager ) {
	FileSystem::dirAddSlashAtEnd( projectFolder );
	std::string projectsPath( configPath + "projects" + FileSystem::getOSSlash() );
	if ( !FileSystem::fileExists( projectsPath ) )
		FileSystem::makeDir( projectsPath );
	MD5::Result hash = MD5::fromString( projectFolder );
	std::string projectCfgPath( projectsPath + hash.toHexString() + ".cfg" );
	const auto programPath = projectCfgPath + ".resume.json";
	auto programRecords = json::array();
	const bool savePrograms =
		term.programResume.enabled() && FileSystem::isPrivateFile( programPath, true );
	IniFile cfg( projectCfgPath, false );
	cfg.setValue( "path", "folder_path", projectFolder );
	cfg.setValueB( "project_tree", "show_hidden_files", showHiddenFiles );
	cfg.setValueB( "document", "use_global_settings", docConfig.useGlobalSettings );
	cfg.setValue( "document", "h_ext_language_type",
				  HExtLanguageTypeHelper::toString( docConfig.hExtLanguageType ) );
	cfg.setValueB( "document", "trim_trailing_whitespaces", docConfig.doc.trimTrailingWhitespaces );
	cfg.setValueB( "document", "force_new_line_at_end_of_file",
				   docConfig.doc.forceNewLineAtEndOfFile );
	cfg.setValueB( "document", "auto_detect_indent_type", docConfig.doc.autoDetectIndentType );
	cfg.setValue( "document", "auto_indent", autoIndentToString( docConfig.doc.autoIndent ) );
	cfg.setValueB( "document", "write_bom", docConfig.doc.writeUnicodeBOM );
	cfg.setValueI( "document", "indent_width", docConfig.doc.indentWidth );
	cfg.setValueB( "document", "indent_spaces", docConfig.doc.indentSpaces );
	cfg.setValue( "document", "line_endings",
				  TextFormat::lineEndingToString( docConfig.doc.lineEndings ) );
	cfg.setValueI( "document", "tab_width", docConfig.doc.tabWidth );
	cfg.setValueI( "document", "line_breaking_column", docConfig.doc.lineBreakingColumn );
	cfg.setValue( "build", "build_name", buildConfig.buildName );
	cfg.setValue( "build", "build_type", buildConfig.buildType );
	cfg.setValue( "build", "run_name", buildConfig.runName );
	const auto layout = saveNode( editorSplitter->getBaseLayout()->getFirstChild(),
								  savePrograms ? &programRecords : nullptr )
							.dump();
	cfg.setValue( "nodes", "documents", layout );
	for ( const auto& langExt : docConfig.languagesExtensions.priorities )
		cfg.setValue( "languages_extensions", langExt.first, langExt.second );
	cfg.deleteKey( "files" );
	bool savedLayout = true;
	if ( onlyIfNeeded ) {
		IOStreamString stringFile;
		cfg.writeStream( stringFile );
		if ( !FileSystem::fileExists( cfg.path() ) ||
			 MD5::fromString( stringFile.getStream() ) != MD5::fromFile( cfg.path() ) ) {
			savedLayout = FileSystem::fileWrite( cfg.path(), stringFile.getStream() );
		}
	} else {
		savedLayout = cfg.writeFile();
	}
	// Commands may contain secrets. Keep them out of project preferences and bind them to
	// the matching layout so an interrupted save cannot put a command in a different pane.
	const auto layoutHash = savedLayout && !programRecords.empty()
								? SHA256::fromString( layout ).toHexString()
								: SHA256::HexDigest{};
	if ( layoutHash.front() ) {
		const json resume{ { "layout", layoutHash.data() },
						   { "records", std::move( programRecords ) } };
		const auto data = resume.dump();
		std::string previous;
		const bool unchanged =
			onlyIfNeeded &&
			FileSystem::fileGetPrivate( programPath, previous, ProgramResume::MaxSnapshotSize ) &&
			previous == data;
		if ( !unchanged && !FileSystem::fileWriteAtomicPrivate( programPath, data ) )
			FileSystem::fileRemove( programPath );
	} else if ( FileSystem::fileExists( programPath ) ) {
		FileSystem::fileRemove( programPath );
	}

	if ( pluginManager ) {
		std::string pluginsStatePath( projectsPath + "plugins_state" );
		if ( !FileSystem::fileExists( pluginsStatePath ) &&
			 !FileSystem::makeDir( pluginsStatePath ) )
			return;
		std::string projectPluginsStatePath( pluginsStatePath + FileSystem::getOSSlash() +
											 hash.toHexString() );
		if ( !FileSystem::fileExists( projectPluginsStatePath ) &&
			 !FileSystem::makeDir( projectPluginsStatePath ) )
			return;
		FileSystem::dirAddSlashAtEnd( projectPluginsStatePath );
		pluginManager->forEachPlugin(
			[&projectFolder, &projectPluginsStatePath, onlyIfNeeded]( Plugin* plugin ) {
				plugin->onSaveProject( projectFolder, projectPluginsStatePath, onlyIfNeeded );
			} );
	}

	if ( !sessionSnapshot )
		return;

	std::string statePath( projectsPath + "state" );
	if ( !FileSystem::fileExists( statePath ) && !FileSystem::makeDir( statePath ) )
		return;
	std::string projectStatePath( statePath + FileSystem::getOSSlash() + hash.toHexString() );
	if ( !FileSystem::fileExists( projectStatePath ) && !FileSystem::makeDir( projectStatePath ) )
		return;
	FileSystem::dirAddSlashAtEnd( projectStatePath );

	nlohmann::json j = nlohmann::json::array();
	std::vector<std::string> fileNames;
	editorSplitter->forEachDocSharedPtr(
		[&j, &projectStatePath, &fileNames]( std::shared_ptr<TextDocument> doc ) {
			if ( !doc->isDirty() )
				return;
			nlohmann::json fj;
			IOStreamString stream;
			doc->save( stream, true );
			std::string hash = MD5::fromString( stream.getStream() ).toHexString();
			std::string cacheFileName = hash + "." + doc->getFilename();
			std::string cachePath = projectStatePath + cacheFileName;
			fj["cachepath"] = cachePath;
			if ( doc->hasFilepath() ) {
				fj["fspath"] = doc->getFilePath();
				fj["fsmtime"] = FileInfo( doc->getFilePath() ).getModificationTime();
				fj["fshash"] = doc->getHashHexString();
			} else {
				fj["name"] = doc->getFilename();
				fj["selection"] = doc->getSelections().toString();
			}
			j.push_back( std::move( fj ) );
			fileNames.push_back( cacheFileName );
			if ( !FileSystem::fileExists( cachePath ) ||
				 MD5::fromFile( cachePath ) != MD5::fromString( stream.getStream() ) ) {
				FileSystem::fileWrite( cachePath, stream.getStream() );
			}
		} );
	std::string stateFileName( "state.json" );
	fileNames.push_back( stateFileName );
	std::string projectStateFilePath( projectStatePath + stateFileName );
	if ( j.size() != 0 ) {
		std::string stateString( j.dump( 2 ) );
		if ( MD5::fromFile( projectStateFilePath ) != MD5::fromString( stateString ) )
			FileSystem::fileWrite( projectStateFilePath, stateString );
	} else if ( FileSystem::fileExists( projectStateFilePath ) ) {
		FileSystem::fileRemove( projectStateFilePath );
	}
	auto curFiles = FileSystem::filesGetInPath( projectStatePath );
	for ( const auto& file : curFiles )
		if ( std::find( fileNames.begin(), fileNames.end(), file ) == fileNames.end() )
			FileSystem::fileRemove( projectStatePath + file );
}

static void countTotalEditors( json j, size_t& curTotal ) {
	if ( j["type"] == "tabwidget" ) {
		for ( const auto& file : j["files"] )
			if ( !file.contains( "type" ) || file["type"] == "editor" )
				curTotal++;
	} else if ( j["type"] == "splitter" ) {
		countTotalEditors( j["first"], curTotal );
		countTotalEditors( j["last"], curTotal );
	}
}

static int countTotalEditors( json j ) {
	size_t total = 0;
	countTotalEditors( j, total );
	return total;
}

void AppConfig::editorLoadedCounter( ecode::App* app ) {
	editorsToLoad--;
	if ( editorsToLoad <= 0 ) {
		app->getUISceneNode()->runOnMainThread( [app] {
			app->bindMarkdownPreviewSources();
			if ( !app->getFileToOpen().empty() ) {
				app->loadFileDelayed();
			} else {
				app->getSplitter()->addCurrentPositionToNavigationHistory();
			}
		} );
	}
}

void AppConfig::loadDocuments( UICodeEditorSplitter* editorSplitter, json j,
							   UITabWidget* curTabWidget, ecode::App* app,
							   const std::vector<SessionSnapshotFile>& sessionSnapshotFiles,
							   json& programRecords ) {
	if ( j["type"] == "tabwidget" ) {
		Int64 currentPage = j["current_page"];
		size_t totalToLoad = j["files"].size();
		const auto restorePreview = [this, editorSplitter]( const json& file, UITab* tab ) {
			const auto preview = file.find( "preview" );
			if ( editor.previewTabs && preview != file.end() && preview->is_boolean() &&
				 preview->get<bool>() )
				editorSplitter->setPreviewTab( tab );
		};
		for ( const auto& file : j["files"] ) {
			if ( !file.contains( "type" ) || file["type"] == "editor" ) {
				std::string path( file["path"] );
				auto snapshotSaveIt = std::find_if(
					sessionSnapshotFiles.begin(), sessionSnapshotFiles.end(),
					[&path]( const SessionSnapshotFile& file ) { return file.fspath == path; } );

				SessionSnapshotFile snapshotFile;
				if ( snapshotSaveIt != sessionSnapshotFiles.end() )
					snapshotFile = *snapshotSaveIt;

				if ( !FileSystem::fileExists( path ) && snapshotFile.cachePath.empty() ) {
					editorLoadedCounter( app );
					continue;
				}

				TextRanges selection( TextRanges::fromString( file["selection"] ) );
				UITab* tab = nullptr;
				if ( ( tab = editorSplitter->isDocumentOpen( path, false, true ) ) != nullptr ) {
					auto tabAndEditor = editorSplitter->createCodeEditorInTabWidget( curTabWidget );
					UICodeEditor* teditor = tabAndEditor.second;
					teditor->setDocument(
						tab->getOwnedWidget()->asType<UICodeEditor>()->getDocumentRef() );
					editorSplitter->removeUnusedTab( curTabWidget );
					restorePreview( file, tabAndEditor.first );
					if ( !teditor->getDocument().getSelection().isValid() ||
						 teditor->getDocument().getSelection() ==
							 TextRange( { 0, 0 }, { 0, 0 } ) ) {
						teditor->getDocument().setSelection( selection );
						teditor->scrollToCursor();
					}
					if ( curTabWidget->getTabCount() == totalToLoad )
						curTabWidget->setTabSelected(
							eeclamp<Int32>( currentPage, 0, curTabWidget->getTabCount() - 1 ) );

					editorLoadedCounter( app );
				} else {
					auto isSnapshotFile =
						std::find_if( sessionSnapshotFiles.begin(), sessionSnapshotFiles.end(),
									  [&path]( const SessionSnapshotFile& file ) {
										  return file.cachePath == path;
									  } );

					if ( isSnapshotFile != sessionSnapshotFiles.end() )
						return; // snapshot files are loaded later

					editorSplitter->loadAsyncFileFromPathInNewTab(
						path,
						[this, curTabWidget, selection, totalToLoad, currentPage, app, path,
						 snapshotFile]( UICodeEditor* editor, const std::string& ) {
							if ( !editor->getDocument().getSelection().isValid() ||
								 editor->getDocument().getSelection() ==
									 TextRange( { 0, 0 }, { 0, 0 } ) ) {
								editor->getDocument().setSelection( selection );
								editor->scrollToCursor();
							}

							if ( curTabWidget->getTabCount() == totalToLoad )
								curTabWidget->setTabSelected( eeclamp<Int32>(
									currentPage, 0, curTabWidget->getTabCount() - 1 ) );

							if ( !snapshotFile.cachePath.empty() ) {
								TextDocument& doc = editor->getDocument();
								auto diskFileInfo = doc.getFileInfo();
								TextDocument cachedDoc;
								cachedDoc.loadFromFile( snapshotFile.cachePath );
								doc.selectAll();
								doc.textInput( cachedDoc.getText() );
								doc.setSelection( selection );
								doc.resetUndoRedo();
								doc.setDirtyUntilSave();
								editor->scrollToCursor();
								if ( !FileSystem::fileExists( path ) ) {
									app->createDocDoesNotExistsInFSAlert( editor );
								} else if ( diskFileInfo.getModificationTime() >
											snapshotFile.fsmtime ) {
									app->createDocDirtyAlert( editor, false );
								}
							}

							editorLoadedCounter( app );
						},
						curTabWidget );
					restorePreview( file, app->findTabFromPath( path ) );
				}
			} else if ( file["type"] == "terminal" ) {
				std::unordered_map<std::string, std::string> environment;
				const auto index = file.find( "program_resume_index" );
				if ( index != file.end() && index->is_number_unsigned() &&
					 index->get<Uint64>() < programRecords.size() ) {
					json resume = std::move( programRecords[index->get<size_t>()] );
					ProgramResume::prepareLaunch( environment, resume, term.programResume );
				}
				app->getTerminalManager()->createNewTerminal(
					file.contains( "title" ) ? file["title"] : "", curTabWidget, "", "", {},
					environment );

				if ( curTabWidget->getTabCount() == totalToLoad )
					curTabWidget->setTabSelected(
						eeclamp<Int32>( currentPage, 0, curTabWidget->getTabCount() - 1 ) );
			} else if ( file["type"] == "image_viewer" ) {
				if ( file.contains( "path" ) && file["path"].is_string() ) {
					const auto path = file["path"].get<std::string>();
					app->loadImageFromMedium( path, false, false, true );
					restorePreview( file, app->findTabFromPath( path ) );
				}
			} else if ( file["type"] == "audio_player" ) {
				if ( file.contains( "path" ) && file["path"].is_string() ) {
					const auto path = file["path"].get<std::string>();
					app->loadAudioFromPath( path, false );
					restorePreview( file, app->findTabFromPath( path ) );
				}
			} else if ( file["type"] == "file_not_displayed" ) {
				if ( !file.contains( "path" ) || !file["path"].is_string() )
					continue;
				const auto path = file["path"].get<std::string>();
				if ( !FileSystem::fileExists( path ) )
					continue;
				restorePreview( file, app->createFileNotDisplayedTab( path, curTabWidget ) );
				if ( curTabWidget->getTabCount() == totalToLoad )
					curTabWidget->setTabSelected(
						eeclamp<Int32>( currentPage, 0, curTabWidget->getTabCount() - 1 ) );
			} else if ( file["type"] == "markdown_preview" ) {
				if ( !file.contains( "path" ) || !file["path"].is_string() ||
					 file["path"].get_ref<const std::string&>().empty() )
					continue;
				const auto& path = file["path"].get_ref<const std::string&>();
				const auto& sourcePath =
					file.contains( "source_path" ) && file["source_path"].is_string()
						? file["source_path"].get_ref<const std::string&>()
						: path;
				app->createMarkdownPreview( curTabWidget, path, sourcePath,
											editorSplitter->findEditorFromPath( sourcePath ),
											false );
				editorSplitter->removeUnusedTab( curTabWidget, true, false );
				if ( curTabWidget->getTabCount() == totalToLoad ) {
					curTabWidget->setTabSelected(
						eeclamp<Int32>( currentPage, 0, curTabWidget->getTabCount() - 1 ) );
				}
			} else if ( file["type"] == "design_preview" ) {
				const auto path = file.value( "path", "" );
				if ( path.empty() || !FileSystem::fileExists( path ) )
					continue;
				app->createDesignPreview(
					curTabWidget,
					eeNew(
						UIDesignPreviewTab,
						( *app, path, file.value( "stylesheets", std::vector<std::string>{} ) ) ),
					FileSystem::fileNameFromPath( path ), false );
				editorSplitter->removeUnusedTab( curTabWidget, true, false );
				if ( curTabWidget->getTabCount() == totalToLoad )
					curTabWidget->setTabSelected(
						eeclamp<Int32>( currentPage, 0, curTabWidget->getTabCount() - 1 ) );
			} else {
				auto found = tabWidgetTypes.find( file["type"] );
				if ( found != tabWidgetTypes.end() ) {
					auto [widget, icon, title] = found->second.onLoad( file );

					auto [tab, _] = editorSplitter->createWidgetInTabWidget(
						curTabWidget, widget, !title.empty() ? title : file.value( "title", "" ) );
					editorSplitter->removeUnusedTab( curTabWidget, true, false );

					if ( icon )
						tab->setIcon( std::move( icon ) );

					if ( curTabWidget->getTabCount() == totalToLoad )
						curTabWidget->setTabSelected(
							eeclamp<Int32>( currentPage, 0, curTabWidget->getTabCount() - 1 ) );
				}
			}
		}
	} else if ( j["type"] == "splitter" ) {
		UISplitter* splitter = editorSplitter->split(
			j["orientation"] == "horizontal" ? SplitDirection::Right : SplitDirection::Bottom,
			curTabWidget->getTabSelected()->getOwnedWidget()->asType<UICodeEditor>(), false );

		if ( nullptr == splitter )
			return;

		loadDocuments( editorSplitter, j["first"], curTabWidget, app, sessionSnapshotFiles,
					   programRecords );
		UITabWidget* tabWidget = splitter->getLastWidget()->asType<UITabWidget>();
		loadDocuments( editorSplitter, j["last"], tabWidget, app, sessionSnapshotFiles,
					   programRecords );

		splitter->setSplitPartition( StyleSheetLength( j["split"].get<std::string>() ) );
	}
}

void AppConfig::loadProject( std::string projectFolder, UICodeEditorSplitter* editorSplitter,
							 const std::string& configPath, ProjectConfig& docConfig,
							 ecode::App* app, bool sessionSnapshot, bool& showHiddenFiles,
							 PluginManager* pluginManager ) {
	FileSystem::dirAddSlashAtEnd( projectFolder );
	std::string projectsPath( configPath + "projects" + FileSystem::getOSSlash() );
	MD5::Result hash = MD5::fromString( projectFolder );
	std::string projectCfgPath( projectsPath + hash.toHexString() + ".cfg" );
	showHiddenFiles = false;
	if ( !FileSystem::fileExists( projectCfgPath ) )
		return;
	IniFile cfg( projectCfgPath );
	showHiddenFiles = cfg.getValueB( "project_tree", "show_hidden_files", false );

	docConfig.useGlobalSettings = cfg.getValueB( "document", "use_global_settings", true );

	if ( cfg.getValue( "document", "h_ext_language_type", "" ) == "" &&
		 cfg.getValueB( "document", "h_as_cpp", false ) == true ) {
		docConfig.hExtLanguageType = HExtLanguageType::CPP;
	} else {
		docConfig.hExtLanguageType = HExtLanguageTypeHelper::fromString(
			cfg.getValue( "document", "h_ext_language_type", "autodetect" ) );
	}
	docConfig.doc.trimTrailingWhitespaces =
		cfg.getValueB( "document", "trim_trailing_whitespaces", false );
	docConfig.doc.forceNewLineAtEndOfFile =
		cfg.getValueB( "document", "force_new_line_at_end_of_file", false );
	docConfig.doc.autoDetectIndentType =
		cfg.getValueB( "document", "auto_detect_indent_type", true );
	docConfig.doc.autoIndent =
		autoIndentFromString( cfg.getValue( "document", "auto_indent", "smart" ) );
	docConfig.doc.writeUnicodeBOM = cfg.getValueB( "document", "write_bom", false );
	docConfig.doc.indentWidth = cfg.getValueI( "document", "indent_width", 4 );
	docConfig.doc.indentSpaces = cfg.getValueB( "document", "indent_spaces", false );
	docConfig.doc.lineEndings =
		TextFormat::stringToLineEnding( cfg.getValue( "document", "line_endings", "LF" ) );

	docConfig.doc.tabWidth = eemax( 2, cfg.getValueI( "document", "tab_width", 4 ) );
	docConfig.doc.lineBreakingColumn =
		eemax( 0, cfg.getValueI( "document", "line_breaking_column", 100 ) );

	if ( app->getProjectBuildManager() ) {
		ProjectBuildConfiguration prjCfg;
		prjCfg.buildName = cfg.getValue( "build", "build_name", "" );
		prjCfg.buildType = cfg.getValue( "build", "build_type", "" );
		prjCfg.runName = cfg.getValue( "build", "run_name", "" );
		app->getProjectBuildManager()->setConfig( prjCfg );
	}

	docConfig.languagesExtensions.priorities = cfg.getKeyMap( "languages_extensions" );

	std::vector<SessionSnapshotFile> sessionSnapshotFiles;
	if ( sessionSnapshot ) {
		std::string projectStatePath( projectsPath + "state" + FileSystem::getOSSlash() +
									  hash.toHexString() + FileSystem::getOSSlash() );

		std::string projectStateFilePath( projectStatePath + "state.json" );
		if ( FileSystem::fileExists( projectStateFilePath ) ) {
			std::string stateStr;
			FileSystem::fileGet( projectStateFilePath, stateStr );
			json j;
			try {
				j = json::parse( stateStr );
				if ( !j.is_discarded() && j.is_array() ) {
					for ( const auto& jobj : j ) {
						SessionSnapshotFile snapshotFile;
						snapshotFile.cachePath = jobj.value( "cachepath", "" );
						if ( snapshotFile.cachePath.empty() )
							continue;
						snapshotFile.fspath = jobj.value( "fspath", "" );
						snapshotFile.fsmtime = jobj.value( "fsmtime", 0 );
						snapshotFile.fshash = jobj.value( "fshash", "" );
						snapshotFile.name = jobj.value( "name", "" );
						snapshotFile.selection = jobj.value( "selection", "" );
						sessionSnapshotFiles.emplace_back( std::move( snapshotFile ) );
					}
				}
			} catch ( const json::exception& e ) {
				Log::error( "AppConfig::loadProject: error loading project state: %s", e.what() );
			}
		}
	}

	UITabWidget* curTabWidget =
		editorSplitter->tabWidgetFromWidget( editorSplitter->getCurWidget() );
	// Closing the previous project's tabs can leave no current widget until a tab is selected.
	if ( !curTabWidget )
		curTabWidget = editorSplitter->getFirstTabWidget();

	if ( cfg.keyValueExists( "nodes", "documents" ) ) {
		const auto layout = cfg.getValue( "nodes", "documents" );
		const auto programPath = projectCfgPath + ".resume.json";
		std::string resumeData;
		const bool readPrograms =
			term.programResume.enabled() &&
			FileSystem::fileGetPrivate( programPath, resumeData, ProgramResume::MaxSnapshotSize );
		// Consume before invoking any command, including when the setting has since been disabled.
		const bool consumed = FileSystem::fileRemove( programPath );
		json programRecords;
		if ( readPrograms && consumed ) {
			auto resume = json::parse( resumeData, nullptr, false );
			if ( resume.is_object() && resume.contains( "layout" ) &&
				 resume.contains( "records" ) && resume["records"].is_array() ) {
				const auto layoutHash = SHA256::fromString( layout ).toHexString();
				if ( layoutHash.front() && resume["layout"] == layoutHash.data() )
					programRecords = std::move( resume["records"] );
			}
		}
		json j;
		try {
			j = json::parse( layout );
		} catch ( const json::exception& e ) {
			Log::error( "AppConfig::loadProject: error loading project: %s", e.what() );
		}
		if ( !j.is_discarded() ) {
			editorsToLoad = countTotalEditors( j );
			if ( editorsToLoad <= 0 ) {
				app->getUISceneNode()->runOnMainThread( [app] {
					app->bindMarkdownPreviewSources();
					if ( !app->getFileToOpen().empty() ) {
						app->loadFileDelayed();
					}
				} );
			}
			loadDocuments( editorSplitter, j, curTabWidget, app, sessionSnapshotFiles,
						   programRecords );
		}
	}

	for ( const auto& snapshotFile : sessionSnapshotFiles ) {
		if ( !snapshotFile.fspath.empty() || snapshotFile.name.empty() ||
			 snapshotFile.cachePath.empty() )
			continue;

		editorSplitter->loadAsyncFileFromPathInNewTab(
			snapshotFile.cachePath,
			[snapshotFile, editorSplitter]( UICodeEditor* editor, const std::string& ) {
				// Editor could have been closed right after load
				if ( !editorSplitter->editorExists( editor ) )
					return;
				TextDocument& doc = editor->getDocument();
				auto selection = TextRange::fromString( snapshotFile.selection );
				doc.setDefaultFileName( snapshotFile.name );
				doc.changeFilePath( snapshotFile.name );
				doc.setDirtyUntilSave();
				doc.setSelection( selection );
				doc.resetUndoRedo();
				doc.setDirtyUntilSave();
				editor->scrollToCursor();
			},
			curTabWidget );
	}

	if ( pluginManager ) {
		std::string projectPluginsStatePath( projectsPath + "plugins_state" +
											 FileSystem::getOSSlash() + hash.toHexString() +
											 FileSystem::getOSSlash() );

		pluginManager->forEachPlugin( [&projectFolder, &projectPluginsStatePath]( Plugin* plugin ) {
			plugin->onLoadProject( projectFolder, projectPluginsStatePath );
		} );
	}

	loadFileAssociations( projectFolder );
}

bool AppConfig::isNewVersion() const {
	return windowState.lastRunVersion != ecode::Version::getVersionNum();
}

void AppConfig::loadFileAssociations( const std::string& projectFolder ) {
	std::string faPath( projectFolder + ".ecode/settings.json" );

	if ( !FileSystem::fileExists( faPath ) ) {
		faPath = projectFolder + ".vscode/settings.json";
		if ( !FileSystem::fileExists( faPath ) )
			return;
	}

	std::string data;
	if ( !FileSystem::fileGet( faPath, data ) )
		return;

	json j;
	try {
		j = json::parse( data, nullptr, true, true );
	} catch ( const json::exception& e ) {
		Log::error( "AppConfig::loadFileAssociations - Error parsing config from "
					"path %s, error: %s, config file content:\n%s",
					faPath, e.what(), data );
		return;
	}

	if ( j.contains( "files.associations" ) && j["files.associations"].is_object() ) {
		const auto& associations = j["files.associations"];
		SyntaxDefinitionManager::FileAssociations fa;

		for ( const auto& item : associations.items() ) {
			const std::string& key = item.key();
			const json& val = item.value();

			if ( val.is_string() ) {
				fa[key] = val;
			} else {
				Log::warning( "AppConfig::loadFileAssociations - Skipping key '%s' because its "
							  "value is not a string.",
							  key );
			}
		}

		SyntaxDefinitionManager::instance()->setFileAssociations( std::move( fa ) );
	}
}

} // namespace ecode
