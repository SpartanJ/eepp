#include "eefm.hpp"
#include "../appprofileoptions.hpp"
#include "arkdrop.hpp"
#include "config.hpp"
#include "dialogs.hpp"
#include "fileoperations.hpp"
#include "icons.hpp"
#include "location.hpp"
#include "mime.hpp"
#include "panemanager.hpp"
#include "places.hpp"
#include "placescontroller.hpp"
#include "previewpanel.hpp"
#include "settingsactions.hpp"
#include "sshprompts.hpp"
#include "terminalpanel.hpp"
#include "thumbnails.hpp"
#include <eepp/core/small_vector.hpp>
#include <eepp/system/applications.hpp>
#include <eepp/system/filesystem.hpp>
#include <eepp/system/md5.hpp>
#include <eepp/system/sys.hpp>
#include <eepp/ui/tools/keybindingsconfig.hpp>
#include <eepp/ui/tools/uikeybindingseditor.hpp>
#include <eepp/ui/tools/uiwidgetinspector.hpp>
#include <eepp/ui/uiimage.hpp>
#include <eepp/ui/uimenubar.hpp>
#include <eepp/ui/uimenuitem.hpp>
#include <eepp/ui/uimessagebox.hpp>
#include <eepp/ui/uisplitter.hpp>
#include <eepp/ui/uisystemicontheme.hpp>
#include <eepp/ui/uithememanager.hpp>
#include <eepp/vfs/providers/mtpprovider.hpp>
#include <eepp/window/input.hpp>
#include <eepp/window/inputevent.hpp>
#include <eepp/window/runtime.hpp>
#include <eepp/window/window.hpp>

#include <algorithm>
#include <args/args.hxx>
#include <iostream>
#ifdef EE_VFS_SFTP
#include <eepp/vfs/sftp/sftpprovider.hpp>
#endif

namespace eefm {

namespace {

// MSVC limits each string literal piece to 16380 bytes, so the stylesheet and the layout are
// separate pieces of one literal.
const char* Layout = R"xml(
<style>
<![CDATA[
/* These buttons are flat: they have no raised face to cast the shadow that a theme gives to others. */
PushButton.tool, SelectButton.tool,
.location_frame PushButton,
.pane_filter_bar PushButton, .pane_filter_bar SelectButton,
.filter_mode,
.new_tab {
	shadow-color: transparent;
}
/* The inactive pane's view is the theme's list background a little darker, by
   --pane-inactive-dim; a theme can set its own colors with --pane-inactive-back
   and, for the alternate rows, --pane-inactive-back-alt. */
:root {
	--pane-inactive-dim: 10%;
}
@media (prefers-color-scheme: light) {
	:root {
		--pane-inactive-dim: 3%;
	}
}
.message-box-text, #transfer_conflict flowlayout {
	max-width: min(640dp, 85vw);
}
.message-box-text {
	word-wrap: true;
}
#toolbar {
	padding: 3dp 4dp;
	background-color: var(--back);
}
/* Tools are icon-sized: a pill radius would make them ovals and a gradient would look muddy, so
   they are rounded squares with flat fills in every state. */
PushButton.tool, SelectButton.tool {
	padding: 4dp;
	margin-right: 1dp;
	background-color: transparent;
	background-image: none;
	border-color: transparent;
	border-radius: var(--field-radius, var(--button-radius));
	icon-size: 16dp;
}
PushButton.tool:hover, SelectButton.tool:hover {
	background-color: var(--item-hover);
}
/* A toggled tool sits on a darker background. Themes can tint it and its icon with --toggle-back
   and --toggle-icon. */
SelectButton.tool:selected,
SelectButton.tool:selected:hover {
	background-color: var(--toggle-back, var(--list-back));
	border-color: transparent;
	tint: var(--toggle-icon, var(--font));
}
.location {
	margin-left: 4dp;
	margin-right: 2dp;
}
.location_frame {
	border-width: 1dp;
	border-color: var(--button-border);
	border-radius: 2dp;
	background-color: var(--list-back);
	padding-left: 4dp;
}
/* The frame draws the hover and focus border; the input itself has none. */
.location_frame:hover,
.location_frame:focus-within {
	border-color: var(--primary);
}
.location_input, .location_input:focus {
	background-color: transparent;
	border-color: transparent;
	border-width: 0dp;
	padding: 3dp 2dp;
}
/* The active pane is marked on its current tab, like Dolphin, with a top border. A theme that
   already marks every selected tab with a foreground, as Nocturne does with its underline, sets
   --focused-tab-border-width to 0: its mark is then kept only in the active pane. */
.pane.active Tab:selected {
	border-top-color: var(--primary);
	border-top-width: var(--focused-tab-border-width, 2dp);
}
.pane:not(.active) Tab:selected,
.pane:not(.active) Tab:selected:hover {
	foreground-image: none;
}
.location_frame PushButton {
	background-color: transparent;
	border-color: transparent;
	padding: 2dp 4dp;
	icon-size: 14dp;
}
.location_icon {
	margin-right: 2dp;
	tint: var(--icon);
	min-width: 16dp;
	min-height: 16dp;
}
/* Menu glyphs are drawn at their tight bounds, so their sizes differ: each gets a fixed
   16dp box (menus included, with or without an icon) and the glyph is centered in it at its
   natural size (fitting would scale each glyph differently). */
PopUpMenu {
	min-icon-size: 16dp 16dp;
}
/* The check box is 12dp (theme): centered in the same 16dp column as the icons. */
PopUpMenu Menu::CheckBox::icon {
	margin-left: 2dp;
	margin-right: 2dp;
	margin-inline-end: 6dp;
}
Menu::Item::icon,
Menu::SubMenu::icon,
Menu::CheckBox::icon,
Menu::RadioButton::icon,
tab::icon,
.place_icon,
.location_icon {
	gravity: center;
	/* Images take text-align as their horizontal alignment, and cells set it (inherited). */
	text-align: center;
	scale-type: none;
}
/* File icons fit the theme's font-relative box, including native system images. */
tableview::cell::icon {
	gravity: center;
	text-align: center;
	scale-type: fit-inside;
}
#open_with_applications listview::cell {
	padding: 4dp 8dp;
	min-icon-size: 0dp 0dp;
}
#open_with_applications listview::cell::icon {
	min-size: 24dp 24dp;
	max-size: 24dp 24dp;
	gravity: center;
	text-align: center;
	scale-type: fit-inside;
	margin-right: 8dp;
}
tableview::cell::icon.image_thumbnail { tint: white; }
file_drag_label.image_thumbnail { tint: white; }
/* System and fallback images keep their colors; only monochrome glyphs use theme tints.
   The class follows the current drawable as cells are recycled and async icons arrive. */
tableview::cell.color_icon,
tableview::row:selected tableview::cell.color_icon,
.place_icon.color_icon,
file_drag_label.color_icon {
	tint: white;
}
/* The application logo keeps its colors in light, dark and selected menu states. */
#open-in-eefm > Menu::Item::icon {
	tint: white;
}
/* Application images retain their native colors, including hovered and selected rows. */
PopUpMenu Menu::Item > Menu::Item::icon.application_icon_loaded,
#open_with_applications listview::cell::icon.application_icon_loaded {
	tint: white;
}
#places_scroll {
	background-color: var(--back);
}
.places_header {
	color: var(--font-hint);
	padding: 8dp 6dp 2dp 6dp;
}
.place {
	padding: 3dp 6dp 3dp 6dp;
	opacity: 1;
	border-width: 0dp;
	border-color: transparent;
	/* Explicit: the hover/selected/drop backgrounds must be reverted when they stop matching. */
	background-color: transparent;
}
#place_dialog .place_hint {
	color: var(--font-hint);
	margin-top: 2dp;
}
#place_dialog .place_icon_choice {
	padding: 4dp;
	margin-right: 1dp;
	background-color: transparent;
	border-color: transparent;
	icon-size: 16dp;
}
#place_dialog .place_icon_choice:hover {
	background-color: var(--item-hover);
}
#place_dialog .place_icon_choice:selected {
	background-color: var(--primary);
}
.hidden_place, .place.dragged {
	opacity: 0.5;
}
/* Where a dragged place (or folder) would be inserted. */
.place.drop_before {
	border-top-width: 2dp;
	border-top-color: var(--primary);
}
.place.drop_after {
	border-bottom-width: 2dp;
	border-bottom-color: var(--primary);
}
/* The same tints as the file rows. */
.place:hover {
	background-color: rgba( var(--primary), 0.12 );
}
.place.selected {
	background-color: rgba( var(--primary), 0.3 );
}
.place:focus {
	border-width: 1dp;
	border-color: var(--primary);
}
.place_icon {
	margin-right: 6dp;
	tint: var(--icon);
	min-width: 16dp;
	min-height: 16dp;
}
.place_name {
	text-overflow: ellipsis;
}
PushButton.place_eject {
	padding: 1dp;
	margin-left: 4dp;
	margin-right: 0dp;
	icon-size: 14dp;
	tint: var(--icon);
}
.device_usage {
	min-height: 3dp;
	max-height: 3dp;
	margin: 3dp 0dp 1dp 22dp;
	border-width: 0dp;
	border-radius: 2dp;
	background-color: rgba( var(--font-hint), 0.2 );
}
/* Calm until the device is nearly full. */
.device_usage ProgressBar::filler {
	background-color: rgba( var(--primary), 0.6 );
	border-radius: 2dp;
}
.device_usage.full ProgressBar::filler {
	background-color: rgba( var(--theme-error), 0.8 );
}
.place.droppable-hovering, placerow:droppable-hovering {
	background-color: var(--primary);
}
.pane_status_bar {
	padding: 1dp 4dp;
	/* Same as the table above it, so the status pill sits inside the view (Dolphin). */
	background-color: var(--list-back);
}
.pane_status {
	border-width: 1dp;
	border-color: var(--tab-line);
	border-radius: 3dp;
	padding: 2dp 8dp;
	background-color: var(--back);
}
.pane_filter_bar {
	padding: 2dp 4dp 4dp 4dp;
	background-color: var(--back);
}
/* One field, as the location bar: the options sit inside it. */
.filter_frame {
	border-width: 1dp;
	border-color: var(--button-border);
	border-radius: 2dp;
	background-color: var(--list-back);
	margin-right: 2dp;
}
.filter_frame:hover,
.filter_frame:focus-within {
	border-color: var(--primary);
}
.filter_frame.invalid {
	border-color: var(--theme-error);
}
.pane_filter_bar PushButton, .pane_filter_bar SelectButton {
	background-color: transparent;
	border-color: transparent;
	padding: 2dp 4dp;
	icon-size: 14dp;
}
.pane_filter_bar SelectButton:selected {
	background-color: var(--item-hover);
}
.filter_input, .filter_input:focus {
	background-color: transparent;
	border-color: transparent;
	border-width: 0dp;
	padding: 3dp 2dp;
}
.filter_mode, .filter_mode:focus, .filter_mode:hover {
	background-color: transparent;
	border-color: transparent;
}
/* Room for the new tab button, when the theme expands the tabs to fill the bar. */
.pane_tabs > TabWidget::TabBar {
	padding-inline-end: 30dp;
}
.new_tab {
	background-color: transparent;
	border-color: transparent;
	padding: 2dp 6dp;
	icon-size: 14dp;
}
/* Unselected tabs keep their close button, dimmed (hiding it would resize the tab). */
Tab:not(:selected) Tab::close {
	foreground-tint: rgba( var(--tab-close), 0.35 );
}
Tab:hover Tab::close {
	foreground-tint: var(--tab-close);
}
/* As specific as the rules above, or they would hide the theme's hover color. */
Tab Tab::close:hover,
Tab:not(:selected) Tab::close:hover {
	foreground-tint: var(--tab-close-hover);
}
/* The focused pane uses the theme's thumb color; the others stay muted. */
ScrollBar::vbutton, ScrollBar::hbutton {
	background-color: rgba( var(--font-hint), 0.45 );
}
.pane:focus-within ScrollBar::vbutton,
.pane:focus-within ScrollBar::hbutton {
	background-color: var(--scrollbar-button);
}
/* Keep Breeze's hover color above the more specific focused-pane rule. */
.pane:focus-within ScrollBar::vslider:hover ScrollBar::vbutton,
.pane:focus-within ScrollBar::vbutton:hover,
.pane:focus-within ScrollBar::hslider:hover ScrollBar::hbutton,
.pane:focus-within ScrollBar::hbutton:hover {
	background-color: var(--primary);
}
PushButton.transfer_text {
	padding: 2dp 4dp!important;
	margin-right: 6dp;
}
.transfer_bar {
	margin-right: 4dp;
}
PushButton.transfer_cancel {
	padding: 2dp 4dp!important;
	margin-right: 0dp;
}
file_drag_label {
	background-color: var(--menu-back);
	border-width: 1dp;
	border-color: var(--menu-border);
	border-radius: 3dp;
	padding: 4dp 8dp 4dp 6dp;
	color: var(--font);
	/* The rows' tint, explicitly: a folder's tint would stay for the next drag otherwise. */
	tint: var(--font);
}
file_drag_label::icon {
	margin-right: 6dp;
}
/* Every cell and row gets explicit values for what the rules below change: a property no rule
   sets anymore keeps its last value (recycled cells change class, drags end, panes go
   inactive). */
tableview::cell {
	text-align: left;
	opacity: 1;
}
tableview::cell::text {
	text-overflow: ellipsis;
	font-style: normal;
}
tableview::cell::text.symlink {
	font-style: italic;
}
tableview::row {
	opacity: 1;
	border-width: 1dp;
	border-color: transparent;
	border-radius: 3dp;
}
/* Alternating rows, as eproc and Dolphin. */
tableview::row:nth-child(even) {
	background-color: var(--list-back-alt);
}
/* The inactive pane's view is a little dimmer; its text stays the same, both panes are read
   during operations. */
.pane:not(.active) .pane_status_bar,
.pane:not(.active) TableView,
.pane:not(.active) TableView > ScrollBar,
.pane:not(.active) tableview::row {
	background-color: var(--pane-inactive-back, color-mix(in srgb, var(--list-back), black var(--pane-inactive-dim)));
}
.pane:not(.active) tableview::row:nth-child(even) {
	background-color: var(--pane-inactive-back-alt, color-mix(in srgb, var(--list-back-alt), black var(--pane-inactive-dim)));
}
/* Hover and selection are soft tints of the accent with an outline, as Dolphin. */
tableview::row:hover,
tableview::row:nth-child(even):hover,
.pane:not(.active) tableview::row:hover,
.pane:not(.active) tableview::row:nth-child(even):hover {
	background-color: rgba( var(--primary), 0.12 );
}
tableview::row:selected,
tableview::row:nth-child(even):selected {
	background-color: rgba( var(--primary), 0.3 );
	border-color: var(--primary);
}
/* In the inactive pane the selection is grey: the keyboard goes to the other one. */
.pane:not(.active) tableview::row:selected,
.pane:not(.active) tableview::row:nth-child(even):selected {
	background-color: rgba( var(--font-hint), 0.22 );
	border-color: rgba( var(--font-hint), 0.5 );
}
/* The text is readable on the tint (the theme's selected color is meant for a solid fill). */
tableview::row:selected tableview::cell {
	color: var(--font);
	tint: var(--font);
}
/* Secondary columns are dimmed, like the places headers (selected rows keep the theme's
   selected text color: that rule is more specific). */
tableview::cell.vfs_size,
tableview::cell.vfs_modified,
tableview::cell.vfs_type,
tableview::cell.vfs_permissions,
tableview::cell.vfs_owner,
tableview::cell.vfs_group {
	color: var(--font-hint);
}
tableview::row:selected tableview::cell.vfs_size,
tableview::row:selected tableview::cell.vfs_modified,
tableview::row:selected tableview::cell.vfs_type,
tableview::row:selected tableview::cell.vfs_permissions,
tableview::row:selected tableview::cell.vfs_owner,
tableview::row:selected tableview::cell.vfs_group {
	color: var(--font-hint);
}
tableview::cell.vfs_size {
	text-align: right;
}
.glyph_icons tableview::cell.vfs_folder:not(.color_icon),
.glyph_icons file_drag_label.vfs_folder:not(.color_icon) {
	tint: var(--primary);
}
tableview::cell.dragged {
	opacity: 0.5;
}

.file_properties .properties_body {
	layout_width: match_parent;
	layout_height: match_parent;
	padding: 12dp;
}
.file_properties #properties_loading_overlay {
	background-color: rgba( var(--back), 0.82 );
}
.file_properties .properties_page {
	layout_width: match_parent;
	layout_height: wrap_content;
	padding: 18dp 16dp;
}
.file_properties .properties_row {
	layout_width: match_parent;
	layout_height: wrap_content;
	margin-bottom: 4dp;
}
.file_properties .properties_row > * {
	layout-gravity: center_vertical;
}
.file_properties .properties_label {
	layout_width: 112dp;
	layout_height: wrap_content;
	margin-right: 24dp;
	text-align: right;
	color: var(--font-hint);
}
.file_properties .properties_value {
	layout_width: 0;
	layout_weight: 1;
	layout_height: wrap_content;
	word-wrap: true;
	text-selection: true;
}
.file_properties .properties_heading {
	layout_width: match_parent;
	layout_height: wrap_content;
	font-style: bold;
	margin-bottom: 10dp;
}
.file_properties .properties_separator {
	layout_width: match_parent;
	layout_height: 1dp;
	background-color: var(--tab-line);
	margin: 8dp 0 12dp 0;
}
.file_properties .properties_hint {
	layout_width: match_parent;
	layout_height: wrap_content;
	word-wrap: true;
	color: var(--font-hint);
	margin-top: 10dp;
}
.file_properties .properties_actions {
	layout_width: match_parent;
	layout_height: wrap_content;
	margin-top: 12dp;
	gravity: right;
}
.file_properties .properties_actions pushbutton {
	min-width: 80dp;
	margin-left: 8dp;
}
.file_properties dropdownlist {
	layout_width: 0;
	layout_weight: 1;
	layout_height: wrap_content;
	popup-to-root: true;
}
.file_properties textinput {
	layout_width: 0;
	layout_weight: 1;
	layout_height: wrap_content;
}

.file_properties.compact .properties_body {
	padding: 6dp;
}
.file_properties.compact .properties_page {
	padding: 8dp;
}
.file_properties.compact .properties_label {
	layout_width: 88dp;
	margin-right: 12dp;
}
.file_properties.compact .properties_label image {
	margin-left: 40dp;
}
.file_properties.compact .properties_actions {
	margin-top: 6dp;
}
.file_properties.compact .properties_actions pushbutton {
	layout_width: 0;
	layout_weight: 1;
	min-width: 0;
	margin-left: 4dp;
}
.file_properties.narrow .properties_row {
	orientation: vertical;
}
.file_properties.narrow .properties_label {
	layout_width: match_parent;
	margin-right: 0;
	text-align: left;
}
.file_properties.narrow .properties_value,
.file_properties.narrow dropdownlist,
.file_properties.narrow textinput,
.file_properties.narrow #properties_execute {
	layout_width: match_parent;
	layout_weight: 0;
}
.file_properties.narrow .properties_row > * {
	layout-gravity: left;
}

]]>
</style>
)xml"
					 R"xml(<vbox id="root" layout_width="match_parent" layout_height="match_parent">
	<MenuBar id="main_menubar" lw="mp" lh="wc" visible="false" />
	<hbox id="toolbar" layout_width="match_parent" layout_height="wrap_content">
		<PushButton id="back" class="tool" icon="go-previous" />
		<PushButton id="forward" class="tool" icon="go-next" />
		<PushButton id="up" class="tool" icon="go-parent" />
		<PushButton id="refresh" class="tool" icon="view-refresh" />
		<SelectButton id="places_toggle" class="tool" icon="places-panel" />
		<SelectButton id="split" class="tool" icon="view-split" />
		<hbox id="location_0" class="location" layout_width="200dp" layout_height="wrap_content" />
		<hbox id="location_1" class="location" layout_width="200dp" layout_height="wrap_content" />
		<widget layout_width="0" layout_weight="1" layout_height="1dp" />
		<PushButton id="app_menu" class="tool" icon="app-menu" tooltip='@string(eefm_menu, "Menu")' />
	</hbox>
	<Splitter id="terminal_splitter" layout_width="match_parent" layout_height="0" layout_weight="1" orientation="vertical" splitter-partition="70%">
	<Splitter id="main_splitter" layout_width="match_parent" layout_height="match_parent" orientation="horizontal" splitter-partition="185dp">
		<ScrollView id="places_scroll" layout_width="0" layout_height="match_parent" min-width="120dp" />
		<Splitter id="preview_splitter" layout_width="0" layout_height="match_parent" orientation="horizontal" splitter-partition="72%">
			<Splitter id="pane_splitter" layout_width="0" layout_height="match_parent" orientation="horizontal" splitter-partition="50%" />
		</Splitter>
	</Splitter>
	</Splitter>
	<widget id="parking" layout_width="0" layout_height="0" visible="false" enabled="false" />
</vbox>
)xml";

const char* LocationLayout = R"xml(
<hbox class="location_frame" layout_width="0" layout_weight="1" layout_height="wrap_content">
	<Image class="location_icon" layout_gravity="center_vertical" />
	<TextInput class="location_input" layout_width="0" layout_weight="1" layout_height="wrap_content" hint='@string(eefm_location, "Location")' />
	<PushButton class="location_clear" icon="location-clear" tooltip='@string(eefm_clear, "Clear")' layout_gravity="center_vertical" />
	<PushButton class="location_history" icon="location-history" tooltip='@string(eefm_recent_locations, "Recent Locations")' layout_gravity="center_vertical" />
</hbox>
)xml";

} // namespace

// ---------------------------------------------------------------------------------------------
// Startup and shutdown
// ---------------------------------------------------------------------------------------------

App::App() = default;

App::~App() {
	mIPC.close();
}

int App::run( int argc, char* argv[] ) {
	const Translator translator;
	constexpr const char* ConfigEnvironment = "EEFM_CONFIG_PATH";
	args::ArgumentParser parser(
		translator.getString( "eefm_cli_description", "eefm - file manager" ).toUtf8(),
		AppProfileOptions::help( ConfigEnvironment ) );
	AppProfileOptions appProfile( parser, ConfigEnvironment, "config/eefm" );
	args::HelpFlag help( parser, "help",
						 translator.getString( "eefm_cli_help", "Display this help menu" ).toUtf8(),
						 { 'h', "help" } );
	args::Flag split(
		parser, "split",
		translator.getString( "eefm_cli_split", "Open the locations side by side" ).toUtf8(),
		{ 's', "split" } );
	args::PositionalList<std::string> locations(
		parser, "locations",
		translator
			.getString( "eefm_cli_locations",
						"Paths or URIs to open (one tab each, or one per side with --split)" )
			.toUtf8() );
	try {
		AppProfileOptions::parse( parser, argc, argv );
	} catch ( const args::Help& ) {
		std::cout << parser;
		return EXIT_SUCCESS;
	} catch ( const args::Error& error ) {
		std::cerr << error.what() << '\n' << parser;
		return EXIT_FAILURE;
	}
	mConfigDir = appProfile.configPath( "eefm" );
	if ( mConfigDir.empty() )
		return EXIT_FAILURE;
	mConfig = std::make_unique<AppConfig>( mConfigDir );
	mConfig->load();
	mIPCPrefix =
		"eefm." + MD5::fromString( FileSystem::getRealPath( mConfigDir ) ).toHexString() + ".";
	if ( redirectToRunningProcess( locations.Get(), split.Get() ) )
		return EXIT_SUCCESS;
	if ( !init( locations.Get(), split.Get() ) )
		return EXIT_FAILURE;
	int result = mApp->run();
	mIPC.close();
	// Producers stop before the executor they deliver to goes away: continuations hold it by
	// reference. Cancel active file jobs before destroying the VFS, which waits for them.
	mFileOperations->cancelOperations();
	mPreviewPanel->cancel();
	mQuickPreview->cancel();
	mThumbnails->shutdown();
	mPlacesController->shutdown();
	mPaneManager->clearTabs();
#ifdef EE_VFS_SFTP
	if ( mSSHPrompts )
		mSSHPrompts->shutdown();
#endif
	// The scene is still alive: quit() stops the application loop without destroying it.
	// Detach before waiting for producers, so late completions cannot schedule more UI work.
	mExecutor->shutdown();
#ifdef EE_VFS_SFTP
	if ( auto sftp = std::dynamic_pointer_cast<SFTPProvider>( mVFS->provider( "sftp" ) ) )
		sftp->disconnectAll();
#endif
	VirtualFileSystem::destroyInstance();
	mVFS = nullptr;
	// The UI thread pool belongs to the scene too: work finishing while it is joined finds the
	// executor detached (its functions are dropped), not destroyed.
	mSystemIcons.reset();
	mPool.reset();
	mApp.reset();
	// Widgets retain callbacks into these controllers, including OnWindowClose saving the
	// settings. Keep them alive until the scene and its producers have been destroyed.
	mPlacesController.reset();
	mSettingsActions.reset();
	mTerminalPanel.reset();
	mPreviewPanel.reset();
	mQuickPreview.reset();
	mThumbnails.reset();
	mFileOperations.reset();
	mPaneManager.reset();
	mExecutor.reset();
	return result;
}

bool App::init( const std::vector<std::string>& locations, bool forceSplit ) {
	mKeybindingsPath = mConfigDir + "keybindings.cfg";
	loadState();

	int width = 1400, height = 820;
	if ( mState.contains( "window" ) && mState["window"].is_object() ) {
		width = std::max( 640, mState["window"].value( "width", width ) );
		height = std::max( 400, mState["window"].value( "height", height ) );
	}
#if EE_PLATFORM == EE_PLATFORM_MACOS
	const char* windowIcon = "assets/icon/eefm-macos.png";
#else
	const char* windowIcon = "assets/icon/eefm.png";
#endif
	WindowSettings ws( width, height, "eefm", WindowStyle::Default, WindowBackend::Default, 32,
					   Sys::getResourcePath( "eefm" ) + windowIcon );
	ws.DensityMode = mConfig->window.pixelDensityMode;
	ws.DensityOverrides = mConfig->window.displayDensityOverrides;
	UIApplication::Settings appSettings;
	appSettings.exitOnClose = mConfig->window.exitOnClose;
	appSettings.basePath = Sys::getResourcePath( "eefm" );
	const Float environmentDensity = PixelDensity::getEnvironmentPixelDensity();
	if ( environmentDensity > 0.f )
		appSettings.pixelDensity = environmentDensity;
	else if ( mConfig->window.pixelDensity > 0.f )
		appSettings.pixelDensity = mConfig->window.pixelDensity;
	appSettings.fontHinting = mConfig->font.hinting;
	appSettings.fontAntialiasing = mConfig->font.antialiasing;
	// Shared with the scene: widgets such as the font picker load in the background with it.
	mPool = ThreadPool::createShared( 2 );
	appSettings.threadPool = mPool;
	FontTrueTypePtr uiFont;
	if ( !mConfig->font.uiPath.empty() && FileSystem::fileExists( mConfig->font.uiPath ) ) {
		uiFont = FontTrueType::New( "eefm-ui-font" );
		if ( uiFont->loadFromFile( mConfig->font.uiPath ) )
			appSettings.baseFont = uiFont.get();
	}
	mApp = std::make_unique<UIApplication>(
		ws, appSettings,
		ContextSettings::desktop2D(
			mConfig->window.vsync, static_cast<Int32>( mConfig->window.maxFPS ),
			mConfig->window.multisamples, mConfig->window.rendererVersion ) );
	mUI = mApp->getUI();
	if ( !mUI )
		return false;
	mExecutor = std::make_unique<MainThreadExecutor>( mUI );
	mThumbnails = std::make_unique<Thumbnails>( *this );
	mVFS = &VirtualFileSystem::instance();
#if EE_PLATFORM == EE_PLATFORM_LINUX
	mVFS->registerProvider( std::make_shared<MTPProvider>( mVFS->ioPool() ) );
#endif
	mPaneManager = std::make_unique<PaneManager>( *this );
	mPaneManager->loadState( mState );
	mFileOperations = std::make_unique<FileOperations>( *this );
	mSettingsActions = std::make_unique<SettingsActions>( *this );
	mApp->setUserThemesPath( mConfigDir + "themes" );
	mApp->setColorSchemePreference( mConfig->theme.uiColorScheme );
	mApp->setUITheme( mConfig->theme.uiTheme );
	if ( mConfig->font.uiSize > 0 )
		mSettingsActions->applyUIFont( appSettings.baseFont, mConfig->font.uiSize );
	mUI->setSmoothScrollEnabled( mConfig->files.smoothScroll );
	if ( !mConfig->font.fallbackPath.empty() ) {
		auto fallback = FontTrueType::New( "eefm-fallback-font", *mUI->getResourceScope() );
		if ( fallback->loadFromFile( mConfig->font.fallbackPath ) )
			mUI->getResourceScope()->getFontService().addFallbackFont( std::move( fallback ) );
	}
	if ( mState.contains( "window" ) && mState["window"].value( "maximized", false ) )
		mApp->getWindow()->maximize();
	Icons::load( mUI, Sys::getResourcePath( "eefm" ) + "assets/", ws.Icon );

	// Theme detection and icon loading run on the pool: startup does not wait for them.
	mSystemIcons = UISystemIconTheme::New( *mPool, *mExecutor );
	mSystemIcons->setTintSymbolicIcons( true );
	mSystemIcons->setOnIconsLoaded( [this] {
		if ( mPreviewPanel )
			mPreviewPanel->refreshIcon();
		if ( mQuickPreview )
			mQuickPreview->refreshIcon();
		for ( auto* image : mUI->getRoot()->findAllByClass( "application_icon" ) )
			updateApplicationIcon( image->asType<UIImage>() );
		for ( auto* list : mUI->getRoot()->findAllByClass( "application_list" ) )
			list->invalidateDraw();
		for ( int i = 0; i < PaneManager::Count; ++i ) {
			if ( auto* tab = mPaneManager->currentTab( mPaneManager->pane( i ) ) )
				tab->view->invalidateDraw();
		}
		if ( mPlacesController && mPlacesController->panel() )
			mPlacesController->panel()->refreshIcons();
	} );
#ifdef EE_VFS_SFTP
	mSSHPrompts = std::make_shared<SSHPrompts>( mUI, *mExecutor );
	if ( auto sftp = std::dynamic_pointer_cast<SFTPProvider>( mVFS->provider( "sftp" ) ) ) {
		sftp->setHostKeyVerifier( mSSHPrompts );
		sftp->setAuthenticationHandler( mSSHPrompts );
	}
#endif

	mUI->loadLayoutFromString( Layout );
	updateIconStyle();
	mToolbar = mUI->find<UIWidget>( "toolbar" );
	mMenuButton = mUI->find<UIWidget>( "app_menu" );
	mMainSplitter = mUI->find<UISplitter>( "main_splitter" );
	mTerminalPanel =
		std::make_unique<TerminalPanel>( *this, mUI->find<UISplitter>( "terminal_splitter" ) );
	if ( mState.contains( "terminal_partition" ) && mState["terminal_partition"].is_string() )
		mTerminalPanel->setPartition( mState["terminal_partition"].get<std::string>() );
	mPaneSplitter = mUI->find<UISplitter>( "pane_splitter" );
	mPlacesScroll = mUI->find<UIWidget>( "places_scroll" );
	mParking = mUI->find<UIWidget>( "parking" );
	mQuickPreview = std::make_unique<PreviewPanel>( *this, nullptr );
	mPreviewPanel =
		std::make_unique<PreviewPanel>( *this, mUI->find<UISplitter>( "preview_splitter" ) );
	if ( mState.contains( "preview_partition" ) && mState["preview_partition"].is_string() )
		mPreviewPanel->setPartition( mState["preview_partition"].get<std::string>() );

	mPlacesController = std::make_unique<PlacesController>( *this, mConfigDir + "places.json" );
	mPlacesController->createPanel( mPlacesScroll );

	registerShortcuts();
	createMenuBar();

	// Panes and their location bars
	for ( int i = 0; i < 2; ++i ) {
		auto* box = mUI->find<UIWidget>( "location_" + String::toString( i ) );
		mUI->loadLayoutFromString( LocationLayout, box );
		mPaneManager->createPane( i, mPaneSplitter );
	}
	updateShortcutLabels();
	if ( mState.contains( "split_partition" ) && mState["split_partition"].is_string() ) {
		mPaneSplitter->setSplitPartition(
			StyleSheetLength( mState["split_partition"].get<std::string>() ) );
	}
	if ( mState.contains( "places_width" ) && mState["places_width"].is_number() ) {
		mMainSplitter->setSplitPartition(
			StyleSheetLength( mState["places_width"].get<Float>(), StyleSheetLength::Dp ) );
	}

	auto onClick = [this]( const char* id, std::function<void()> fn,
						   MouseButton button = EE_BUTTON_LEFT ) {
		mToolbar->find<UIWidget>( id )->onClick(
			[fn = std::move( fn )]( const MouseEvent* ) { fn(); }, button );
	};
	onClick( "back", [this] { mPaneManager->goBack(); } );
	onClick( "back", [this] { mPaneManager->goBack( true ); }, EE_BUTTON_MIDDLE );
	onClick( "forward", [this] { mPaneManager->goForward(); } );
	onClick( "forward", [this] { mPaneManager->goForward( true ); }, EE_BUTTON_MIDDLE );
	onClick( "up", [this] { mPaneManager->goUp(); } );
	onClick(
		"up", [this] { mPaneManager->goUp( PaneManager::UpTarget::BackgroundTab ); },
		EE_BUTTON_MIDDLE );
	onClick( "refresh", [this] {
		if ( auto* tab = mPaneManager->currentTab() )
			tab->model->reload();
	} );
	onClick(
		"refresh",
		[this] {
			if ( auto* tab = mPaneManager->currentTab() )
				mPaneManager->openTab( *tab->pane, tab->model->uri(), false );
		},
		EE_BUTTON_MIDDLE );
	onClick( "split", [this] { setSplit( !mSplit ); } );
	onClick( "places_toggle", [this] { setPlacesVisible( !mPlacesVisible ); } );
	onClick( "app_menu", [this] { showAppMenu(); } );

	// Keep the location bars aligned with their panes.
	for ( auto& pane : mPaneManager->all() ) {
		pane->root->on( Event::OnSizeChange, [this]( const Event* ) { layoutLocationBars(); } );
		pane->root->on( Event::OnPositionChange, [this]( const Event* ) { layoutLocationBars(); } );
	}
	mToolbar->on( Event::OnSizeChange, [this]( const Event* ) { layoutLocationBars(); } );

	// Drags whose source creates the files where they are dropped. Most use XDS (Engrampa,
	// Xarchiver, browsers saving images); Ark names its own extraction service instead.
	auto dragAndDrop = DragAndDrop::forWindow( *mApp->getWindow() );
	dragAndDrop.setFileSaveDropHandler( [this]( const FileSaveDrop& drop ) {
		return mFileOperations->localDropFolder( drop.position );
	} );
	dragAndDrop.setDataDropHandler( ArkDrop::mimeTypes(), [this]( DataDrop drop ) {
		if ( ArkDrop::isArkDrop( drop ) )
			mFileOperations->dropArchiveEntries( std::move( drop ) );
	} );

	mApp->getWindow()->getInput()->pushCallback( [this]( InputEvent* event ) {
		// Discovery may still be running after a right click. Subsequent input dismisses
		// that request even when it leaves the selection and focused pane unchanged.
		if ( event->Type == InputEvent::MouseButtonDown || event->Type == InputEvent::MouseWheel ||
			 ( event->Type == InputEvent::KeyDown && event->key.keysym.sym == KEY_ESCAPE ) ||
			 ( event->Type == InputEvent::Window &&
			   event->window.type == InputEvent::WindowKeyboardFocusLost ) )
			mFileOperations->cancelContextMenu();
		if ( event->Type == InputEvent::FileDropped ) {
			mApp->reopen();
			// Files dropped from other applications: gathered, then copied in one transfer once
			// the events of this frame were delivered (a drop sends one event per file).
			std::string file( event->file.file );
			if ( FileSystem::fileExtension( file ) == "lnk" ) {
				std::string target = Sys::getShortcutTarget( file );
				if ( !target.empty() && FileSystem::fileExists( target ) )
					file = target;
			}
			std::optional<Vector2f> position;
			if ( event->file.hasPosition )
				position = Vector2f( event->file.x, event->file.y );
			mFileOperations->addDroppedFile( URI::fromFSPath( file ), position );
		} else if ( event->Type == InputEvent::EventsSent ) {
			if ( mFileOperations->hasDroppedFiles() )
				mFileOperations->dropExternalFiles();
		} else if ( event->Type == InputEvent::MouseButtonUp ) {
			if ( event->button.button == EE_BUTTON_LEFT ) {
				auto* dragging = mUI->getEventDispatcher()->getNodeDragging();
				if ( dragging && dragging->isType( FileTableView::CellType ) ) {
					FileTableView::currentDrag().releaseModifiers =
						mApp->getWindow()->getInput()->getModState() &
						( KEYMOD_SHIFT | KEYMOD_CTRL );
				}
			}
			// Side mouse buttons navigate the history.
			if ( event->button.button == EE_BUTTON_4 )
				mPaneManager->goBack();
			else if ( event->button.button == EE_BUTTON_5 )
				mPaneManager->goForward();
		}
	} );

	mApp->getWindow()->setCloseRequestCallback( [this]( EE::Window::Window* window ) {
		if ( !mApp->handleCloseRequest( window ) )
			return false;
		quit();
		// Keep the scene and its dispatcher alive until producers and the executor stop.
		return false;
	} );
	mApp->getWindow()->setQuitCallback( [this]( EE::Window::Window* ) { quit(); } );

	// Keyboard focus determines the active pane; scrolling and background operations do not.
	// The keyboard belongs to the files: a click on a pane's bars or empty areas focuses the
	// container under the pointer, which would swallow the keys (typing, arrows, Enter). Hand
	// it to that pane's files on the next frame. Buttons and text fields keep it.
	mUI->getEventDispatcher()->addFocusEventCallback( [this]( const Uint32&, Node* focus, Node* ) {
		// Focus falls back to the scene (or the UI root) when the focused dialog or menu closes:
		// the active pane's files take it back.
		if ( focus && ( !focus->isWidget() || focus == mUI->getRoot() ) ) {
			mUI->runOnMainThread( [this, focus] {
				if ( mUI->getEventDispatcher()->getFocusNode() == focus ) {
					if ( auto* tab = mPaneManager->currentTab() )
						tab->view->setFocus();
				}
			} );
			return;
		}
		if ( !focus || !focus->isWidget() )
			return;
		Pane* pane = mPaneManager->paneForNode( focus );
		if ( !pane )
			return;
		auto* tab = mPaneManager->currentTab( *pane );
		if ( !tab )
			return;
		// Row clicks focus a cell (a push button), not the view itself. Refresh the pane's
		// decorations without replacing the focused control that must receive the click.
		mPaneManager->onFocusChange();
		if ( focus->isType( UI_TYPE_TEXTINPUT ) || tab->view == focus ||
			 tab->view->inParentTreeOf( focus ) )
			return;
		// Buttons and their parts (a tab's close button): the click that follows goes to
		// the focused node, it must stay there.
		for ( Node* node = focus; node; node = node->getParent() ) {
			if ( node->isType( UI_TYPE_PUSHBUTTON ) )
				return;
		}
		mUI->runOnMainThread( [this, i = pane->index, focus] {
			auto* current = mPaneManager->currentTab( mPaneManager->pane( i ) );
			// Only if nothing else took the focus meanwhile (focus is not dereferenced).
			if ( current && mUI->getEventDispatcher()->getFocusNode() == focus )
				current->view->setFocus();
		} );
	} );

	mPaneManager->restoreTabs( mState, locations, forceSplit );
	mPreviewPanel->show( mState.value( "preview_visible", false ) );
	setPlacesVisible( mPlacesVisible );
	setFilterBarVisible( mFilterBarVisible );
	mPlacesController->refreshDeviceUsage();
	listenForOpenRequests();
	return true;
}

bool App::redirectToRunningProcess( const std::vector<std::string>& locations, bool forceSplit ) {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	// A plain launch intentionally starts a new window; only explicit locations are forwarded.
	if ( locations.empty() || mConfig->window.openFoldersInNewWindow )
		return false;
	const auto pids = Sys::pidof( FileSystem::fileNameFromPath( Sys::getProcessFilePath() ) );
	const auto ownPid = Sys::getProcessID();
	SmallVector<std::pair<Int64, ProcessID>, 4> candidates;
	candidates.reserve( pids.size() );
	for ( auto pid : pids ) {
		if ( pid != ownPid )
			candidates.emplace_back( Sys::getProcessCreationTime( pid ), pid );
	}
	if ( candidates.empty() )
		return false;
	// Like ecode, prefer the most recently started window when several instances exist.
	std::sort( candidates.begin(), candidates.end(),
			   []( const auto& left, const auto& right ) { return left.first > right.first; } );
	nlohmann::json paths = nlohmann::json::array();
	for ( const auto& location : locations ) {
		// Resolve relative paths here: the receiver may have a different working directory.
		paths.push_back( Location::parse( location ).toString() );
	}
	const std::string payload = nlohmann::json{
		{ "type", "open" },
		{ "locations", std::move( paths ) },
		{ "split", forceSplit } }.dump();
	for ( const auto& candidate : candidates ) {
		const auto status = IPC::send( mIPCPrefix + String::toString( candidate.second ), payload );
		if ( status == IPC::Status::Done )
			return true;
		if ( status != IPC::Status::NotFound ) {
			Log::warning( "Failed to send eefm open request to process %llu",
						  static_cast<unsigned long long>( candidate.second ) );
		}
	}
#endif
	return false;
}

void App::listenForOpenRequests() {
#if EE_PLATFORM != EE_PLATFORM_EMSCRIPTEN
	const auto status = mIPC.listen(
		mIPCPrefix + String::toString( Sys::getProcessID() ),
		[this]( const void* data, std::size_t size ) {
			auto message = nlohmann::json::parse(
				std::string_view( static_cast<const char*>( data ), size ), nullptr, false );
			if ( !message.is_object() )
				return;
			const auto type = message.find( "type" );
			const auto locations = message.find( "locations" );
			const auto split = message.find( "split" );
			if ( type == message.end() || *type != "open" || locations == message.end() ||
				 !locations->is_array() || split == message.end() || !split->is_boolean() )
				return;
			for ( const auto& location : *locations ) {
				if ( !location.is_string() )
					return;
			}
			// The executor owns the parsed request until the UI can open its tabs. Stop the IPC
			// worker before shutting down this executor or destroying its scene.
			mExecutor->execute( [this, message = std::move( message )] {
				if ( !mApp->reopen() )
					window()->activate();
				const int active = mPaneManager->activeIndex();
				const bool split = message["split"].get<bool>();
				if ( split )
					setSplit( true );
				const auto& locations = message["locations"];
				for ( size_t i = 0; i < locations.size(); ++i ) {
					auto& pane = mPaneManager->pane(
						split && locations.size() >= 2 ? ( i == 0 ? 0 : 1 ) : active );
					mPaneManager->openTab( pane,
										   URI( locations[i].get_ref<const std::string&>() ) );
				}
			} );
		} );
	if ( status != IPC::Status::Done )
		Log::warning( "Failed to initialize eefm IPC listener" );
#endif
}

// ---------------------------------------------------------------------------------------------
// Persistent state
// ---------------------------------------------------------------------------------------------

void App::loadState() {
	std::string data;
	if ( FileSystem::fileGet( mConfigDir + "state.json", data ) )
		mState = nlohmann::json::parse( data, nullptr, false );
	if ( !mState.is_object() )
		mState = nlohmann::json::object();
	mSplit = mState.value( "split", true );
	mPlacesVisible = mState.value( "places_visible", true );
	mFilterBarVisible = mState.value( "filter_bar", false );
	mShowHidden = mState.value( "show_hidden", false );
}

void App::saveState() {
	nlohmann::json state = nlohmann::json::object();
	if ( Runtime::mode() == RuntimeMode::Terminal ) {
		if ( mState.contains( "window" ) )
			state["window"] = mState["window"];
	} else {
		auto* window = mApp->getWindow();
		const bool maximized = window->isMaximized();
		state["window"] = { { "maximized", maximized } };
		if ( !maximized ) {
			// WindowSettings takes screen coordinates; drawable pixels would grow on each HiDPI
			// restore.
			const auto size = window->getSizeInScreenCoordinates();
			state["window"]["width"] = size.getWidth();
			state["window"]["height"] = size.getHeight();
		} else if ( mState.contains( "window" ) ) {
			state["window"]["width"] = mState["window"].value( "width", 1400 );
			state["window"]["height"] = mState["window"].value( "height", 820 );
		}
	}
	mTerminalPanel->rememberSize();
	state["terminal_partition"] = mTerminalPanel->partition();
	mPreviewPanel->rememberSize();
	state["preview_visible"] = mPreviewPanel->isVisible();
	state["preview_partition"] = mPreviewPanel->partition();
	state["split"] = mSplit;
	state["places_visible"] = mPlacesVisible;
	state["filter_bar"] = mFilterBarVisible;
	state["show_hidden"] = mShowHidden;
	if ( mPlacesVisible )
		state["places_width"] = PixelDensity::pxToDp( mPlacesScroll->getPixelsSize().getWidth() );
	else if ( mState.contains( "places_width" ) )
		state["places_width"] = mState["places_width"];
	if ( mSplit && mPaneSplitter->getPixelsSize().getWidth() > 0 ) {
		Float ratio = mPaneManager->pane( 0 ).root->getPixelsSize().getWidth() /
					  mPaneSplitter->getPixelsSize().getWidth() * 100.f;
		state["split_partition"] = String::format( "%.2f%%", ratio );
	} else if ( mState.contains( "split_partition" ) ) {
		state["split_partition"] = mState["split_partition"];
	}
	mPaneManager->saveState( state );
	FileSystem::makeDir( mConfigDir, true );
	FileSystem::fileWrite( mConfigDir + "state.json", std::string_view( state.dump( 2 ) ) );
	mPlacesController->saveConfig();
}

void App::quit() {
	if ( mQuitDialog ) {
		if ( !mQuitDialog->isClosing() ) {
			mQuitDialog->toFront();
			mQuitDialog->getButtonCancel()->setFocus();
		}
		return;
	}
	auto finish = [this] {
		saveState();
		// Keep the scene alive for teardown, but remove the window before joining device workers.
		mApp->getWindow()->hide();
		mApp->requestQuit();
	};
	if ( !mFileOperations->hasRunningOperations() && !mPlacesController->isEjecting() ) {
		finish();
		return;
	}
	// A native Quit can arrive while close-to-background has hidden the window.
	mApp->reopen();
	mQuitDialog = UIMessageBox::New(
		UIMessageBox::OK_CANCEL,
		mUI->i18n( "eefm_confirm_exit_operations",
				   "File operations are still running. Exiting now may interrupt them, leave "
				   "changes incomplete, or cause data loss.\n\n"
				   "Are you sure you want to exit?" ) );
	mQuitDialog->setId( "quit_confirmation" );
	mQuitDialog->setTitle( mUI->i18n( "eefm_operations_in_progress", "Operations in Progress" ) );
	mQuitDialog->getButtonOK()->setId( "quit_confirm" );
	mQuitDialog->getButtonOK()->setText( mUI->i18n( "eefm_exit_anyway", "Exit Anyway" ) );
	mQuitDialog->getButtonCancel()->setId( "quit_cancel" );
	mQuitDialog->getButtonCancel()->setText( mUI->i18n( "eefm_keep_running", "Keep Running" ) );
	mQuitDialog->setCloseShortcut( { KEY_ESCAPE, KEYMOD_NONE } );
	mQuitDialog->on( Event::OnConfirm, [finish]( const Event* ) { finish(); } );
	mQuitDialog->on( Event::OnWindowReady,
					 [this]( const Event* ) { mQuitDialog->getButtonCancel()->setFocus(); } );
	mQuitDialog->on( Event::OnWindowClose, [this]( const Event* ) { mQuitDialog = nullptr; } );
	mQuitDialog->showWhenReady();
}

// ---------------------------------------------------------------------------------------------
// Layout toggles
// ---------------------------------------------------------------------------------------------

void App::setSplit( bool split ) {
	mSplit = split;
	Pane& right = mPaneManager->pane( 1 );
	if ( split && right.root->getParent() != mPaneSplitter ) {
		right.root->setParent( mPaneSplitter );
		right.root->setVisible( true );
	} else if ( !split && right.root->getParent() == mPaneSplitter ) {
		right.root->setParent( mParking );
		if ( mPaneManager->activeIndex() == 1 )
			mPaneManager->focusPane( 0 );
	}
	right.location.box->setVisible( split );
	if ( auto* button = mUI->find<UISelectButton>( "split" ) )
		button->setSelected( split );
	layoutLocationBars();
}

bool App::placesFocused() const {
	auto* panel = mPlacesController->panel();
	return panel && panel->hasFocusWithin();
}

void App::setPlacesVisible( bool visible ) {
	if ( !visible && placesFocused() )
		mPaneManager->focusPane( mPaneManager->activeIndex() );
	mPlacesVisible = visible;
	if ( visible && mPlacesScroll->getParent() != mMainSplitter ) {
		// Places is appended after the content wrapper; put it back on the left.
		mPlacesScroll->setParent( mMainSplitter );
		mMainSplitter->swap();
	} else if ( !visible && mPlacesScroll->getParent() == mMainSplitter ) {
		mPlacesScroll->setParent( mParking );
	}
	if ( auto* button = mUI->find<UISelectButton>( "places_toggle" ) )
		button->setSelected( visible );
	layoutLocationBars();
}

void App::setFilterBarVisible( bool visible ) {
	mFilterBarVisible = visible;
	for ( auto& pane : mPaneManager->all() ) {
		pane->filterBar->setVisible( visible );
		if ( !visible ) {
			// Closing the bar clears the filter, like Dolphin.
			for ( auto& tab : pane->tabList ) {
				tab->filter.clear();
				mPaneManager->applyFilter( tab.get() );
			}
			pane->filterInput->setText( "" );
		}
	}
}

void App::setShowHidden( bool show ) {
	mShowHidden = show;
	for ( auto& pane : mPaneManager->all() ) {
		for ( auto& tab : pane->tabList )
			tab->model->setShowHidden( show );
		mPaneManager->updateStatus( *pane );
	}
}

void App::layoutLocationBars() {
	if ( !mPaneManager || !mPaneManager->ready() )
		return;
	// Deferred: positions are only final after the layout pass that triggered this.
	static bool pending = false;
	if ( pending )
		return;
	pending = true;
	mToolbar->runOnMainThread( [this] {
		pending = false;
		Float gap = PixelDensity::dpToPx( 6 );
		UIWidget* left = mPaneManager->pane( 0 ).location.box;
		UIWidget* right = mPaneManager->pane( 1 ).location.box;
		Float leftX = left->getScreenPos().x;
		// The location widths affect the menu's position. Reserve its space from the toolbar edge.
		Float endX = mToolbar->getScreenPos().x + mToolbar->getPixelsSize().getWidth() -
					 mToolbar->getPixelsPadding().Right;
		if ( mMenuButton->isVisible() )
			endX -= eeceil( mMenuButton->getPixelsSize().getWidth() +
							mMenuButton->getLayoutPixelsMargin().Right );
		endX = std::min( endX, mPaneSplitter->getScreenPos().x + mPaneSplitter->getPixelsSize().x );
		Float leftWidth;
		if ( mSplit ) {
			Float rightPaneX = mPaneManager->pane( 1 ).root->getScreenPos().x;
			leftWidth = std::max( 0.f, rightPaneX - leftX - gap );
			right->setPixelsWidth( std::max( 0.f, endX - gap - rightPaneX ) );
		} else {
			leftWidth = std::max( 0.f, endX - gap - leftX );
		}
		left->setLayoutWidthPolicy( SizePolicy::Fixed );
		right->setLayoutWidthPolicy( SizePolicy::Fixed );
		left->setPixelsWidth( leftWidth );
		// The toolbar must lay its children out again with the new widths.
		left->notifyLayoutAttrChangeParent();
	} );
}

// ---------------------------------------------------------------------------------------------
// Menus and shortcuts
// ---------------------------------------------------------------------------------------------

std::string App::getKeybind( const std::string& command ) const {
	return mUI->getKeyBindings().getCommandKeybindString( command );
}

String App::shortcutTooltip( String text, const std::string& command ) const {
	const auto shortcut = getKeybind( command );
	if ( !shortcut.empty() )
		text += " (" + shortcut + ")";
	return text;
}

void App::showAppMenu() {
	UIPopUpMenu* menu = UIPopUpMenu::New();
	menu->add( mUI->i18n( "eefm_new_tab", "New Tab" ), menuIcon( "action-new-tab" ),
			   getKeybind( "new-tab" ) )
		->setId( "new-tab" );
	menu->add( mUI->i18n( "eefm_reopen_closed_tab", "Reopen Closed Tab" ), nullptr,
			   getKeybind( "reopen-closed-tab" ) )
		->setId( "reopen-closed-tab" )
		->setEnabled( mPaneManager->hasClosedTabs() );
	auto* tab = mPaneManager->currentTab();
	menu->add( mUI->i18n( "eefm_duplicate_here", "Duplicate Here" ), menuIcon( "copy" ),
			   getKeybind( "duplicate" ) )
		->setId( "duplicate" )
		->setEnabled( tab && !tab->view->getSelection().isEmpty() );
	const bool canTransfer = mSplit && tab && !tab->view->getSelection().isEmpty();
	menu->add( mUI->i18n( "eefm_copy_to_other_view", "Copy to Other View" ), menuIcon( "copy" ),
			   getKeybind( "copy-to-other-view" ) )
		->setId( "copy-to-other-view" )
		->setEnabled( canTransfer );
	menu->add( mUI->i18n( "eefm_move_to_other_view", "Move to Other View" ), menuIcon( "cut" ),
			   getKeybind( "move-to-other-view" ) )
		->setId( "move-to-other-view" )
		->setEnabled( canTransfer );
	menu->add( mUI->i18n( "eefm_invert_selection", "Invert Selection" ), nullptr,
			   getKeybind( "invert-selection" ) )
		->setId( "invert-selection" )
		->setEnabled( tab && tab->model->rowCount() > 0 );
	menu->add( mUI->i18n( "eefm_show_target", "Show Target" ), menuIcon( "go-parent" ),
			   getKeybind( "show-target" ) )
		->setId( "show-target" )
		->setEnabled( mFileOperations->canShowTarget() );
	if ( tab && tab->model->uri().getScheme() == "file" ) {
		menu->add( mUI->i18n( "eefm_open_terminal", "Open Terminal" ),
				   menuIcon( "action-terminal" ), getKeybind( "terminal" ) )
			->setId( "open-terminal" );
	}
	menu->addSeparator();
	menu->addCheckBox( mUI->i18n( "eefm_show_hidden", "Show Hidden Files" ), mShowHidden,
					   getKeybind( "toggle-hidden" ) )
		->setId( "hidden" );
	menu->addCheckBox( mUI->i18n( "eefm_split_view", "Split View" ), mSplit,
					   getKeybind( "toggle-split" ) )
		->setId( "split" );
	// As Dolphin: the panels are in a submenu.
	UIPopUpMenu* panels = UIPopUpMenu::New();
	panels
		->addCheckBox( mUI->i18n( "eefm_panel_places", "Places" ), mPlacesVisible,
					   getKeybind( "toggle-places" ) )
		->setId( "places" );
	panels
		->addCheckBox( mUI->i18n( "eefm_panel_terminal", "Terminal" ), mTerminalPanel->isVisible(),
					   getKeybind( "toggle-terminal" ) )
		->setId( "terminal" );
	panels
		->addCheckBox( mUI->i18n( "eefm_quick_preview", "Quick Preview" ),
					   mPreviewPanel->isVisible(), getKeybind( "toggle-preview" ) )
		->setId( "preview" );
	panels->on( Event::OnItemClicked, [this]( const Event* event ) {
		std::string id( event->getNode()->getId() );
		if ( id == "places" )
			setPlacesVisible( !mPlacesVisible );
		else if ( id == "terminal" )
			mTerminalPanel->toggle();
		else if ( id == "preview" )
			mPreviewPanel->show( !mPreviewPanel->isVisible() );
	} );
	menu->addSubMenu( mUI->i18n( "eefm_show_panels", "Show Panels" ), menuIcon( "places-panel" ),
					  panels );
	menu->addCheckBox( mUI->i18n( "eefm_show_filter_bar", "Show Filter Bar" ), mFilterBarVisible,
					   getKeybind( "toggle-filter" ) )
		->setId( "filter" );
	menu->addSeparator();
	menu->add( mUI->i18n( "eefm_configure", "Configure eefm..." ), menuIcon( "settings" ),
			   getKeybind( "settings" ) )
		->setId( "settings" );
	menu->add( mUI->i18n( "eefm_quit", "Quit" ), menuIcon( "quit" ), getKeybind( "quit" ) )
		->setId( "quit" );
	menu->on( Event::OnItemClicked, [this]( const Event* event ) {
		std::string id( event->getNode()->getId() );
		if ( id == "new-tab" ) {
			auto* tab = mPaneManager->currentTab();
			mPaneManager->openTab( mPaneManager->activePane(),
								   tab ? tab->model->uri()
									   : URI::fromFSPath( Sys::getUserDirectory() ) );
		} else if ( id == "reopen-closed-tab" ) {
			mPaneManager->reopenClosedTab();
		} else if ( id == "duplicate" ) {
			mFileOperations->duplicateSelection();
		} else if ( id == "copy-to-other-view" || id == "move-to-other-view" ) {
			mFileOperations->transferSelectionToOtherPane( id == "move-to-other-view" );
		} else if ( id == "invert-selection" ) {
			if ( auto* tab = mPaneManager->currentTab() )
				tab->invertSelection();
		} else if ( id == "show-target" ) {
			mFileOperations->showTarget();
		} else if ( id == "hidden" ) {
			setShowHidden( !mShowHidden );
		} else if ( id == "split" ) {
			setSplit( !mSplit );
		} else if ( id == "places" ) {
			setPlacesVisible( !mPlacesVisible );
		} else if ( id == "filter" ) {
			setFilterBarVisible( !mFilterBarVisible );
		} else if ( id == "settings" ) {
			mSettingsActions->showSettings();
		} else if ( id == "open-terminal" ) {
			if ( auto* tab = mPaneManager->currentTab() )
				mFileOperations->openTerminalHere( tab );
		} else if ( id == "quit" ) {
			quit();
		}
	} );
	Vector2f pos = mMenuButton->getScreenPos();
	pos.y += mMenuButton->getPixelsSize().getHeight();
	menu->showAtScreenPosition( pos );
	// Keep it inside the window: right-align with the button.
	menu->runOnMainThread( [menu, this] {
		Vector2f p( mMenuButton->getScreenPos().x + mMenuButton->getPixelsSize().getWidth() -
						menu->getPixelsSize().getWidth(),
					mMenuButton->getScreenPos().y + mMenuButton->getPixelsSize().getHeight() );
		menu->setPixelsPosition( menu->getParent()->convertToNodeSpace( p ) );
	} );
}

void App::createMenuBar() {
	auto* bar = mUI->find<UIMenuBar>( "main_menubar" );
	auto menu = [this, bar]( const String& title ) {
		auto* result = UIPopUpMenu::New();
		result->on( Event::OnItemClicked, [this]( const Event* event ) {
			const auto& command = event->getNode()->getId();
			const auto shortcut = mUI->getKeyBindings().getShortcutFromCommand( command );
			if ( !shortcut.empty() ) {
				auto* dispatcher = mUI->getEventDispatcher();
				dispatcher->sendKeyDown( shortcut.key, SCANCODE_UNKNOWN, 0, shortcut.mod );
				dispatcher->sendKeyUp( shortcut.key, SCANCODE_UNKNOWN, 0, shortcut.mod );
			} else {
				mUI->executeKeyBindingCommand( command );
			}
		} );
		bar->addMenuButton( title, result );
		return result;
	};
	auto add = [this]( UIPopUpMenu* menu, const String& text, const char* command ) {
		auto* item = menu->add( text, nullptr, getKeybind( command ) );
		item->setId( command );
		return item;
	};
	auto* file = menu( mUI->i18n( "eefm_file_menu", "File" ) );
	add( file, mUI->i18n( "eefm_new_tab", "New Tab" ), "new-tab" );
	add( file, mUI->i18n( "eefm_close_tab", "Close Tab" ), "close-tab" );
	auto* reopen = add( file, mUI->i18n( "eefm_reopen_closed_tab", "Reopen Closed Tab" ),
						"reopen-closed-tab" );
	reopen->setEnabled( mPaneManager->hasClosedTabs() );
	file->on( Event::OnMenuShow, [this, file]( const Event* ) {
		file->find<UIWidget>( "reopen-closed-tab" )->setEnabled( mPaneManager->hasClosedTabs() );
		file->find<UIWidget>( "show-target" )->setEnabled( mFileOperations->canShowTarget() );
	} );
	file->addSeparator();
	add( file, mUI->i18n( "eefm_new_folder_title", "New Folder" ), "new-folder" );
	add( file, mUI->i18n( "eefm_show_target", "Show Target" ), "show-target" )->setEnabled( false );
	add( file, mUI->i18n( "eefm_properties", "Properties" ), "properties" );
	file->addSeparator();
	add( file, mUI->i18n( "eefm_quit", "Quit" ), "quit" )->setMenuRole( MenuRole::Quit );

	auto* edit = menu( mUI->i18n( "eefm_edit_menu", "Edit" ) );
	add( edit, mUI->i18n( "eefm_cut", "Cut" ), "cut" );
	add( edit, mUI->i18n( "eefm_copy", "Copy" ), "copy" );
	add( edit, mUI->i18n( "eefm_paste", "Paste" ), "paste" );
	add( edit, mUI->i18n( "eefm_duplicate_here", "Duplicate Here" ), "duplicate" );
	add( edit, mUI->i18n( "eefm_copy_to_other_view", "Copy to Other View" ), "copy-to-other-view" )
		->setEnabled( false );
	add( edit, mUI->i18n( "eefm_move_to_other_view", "Move to Other View" ), "move-to-other-view" )
		->setEnabled( false );
	edit->on( Event::OnMenuShow, [this, edit]( const Event* ) {
		auto* tab = mPaneManager->currentTab();
		const bool enabled = mSplit && tab && !tab->view->getSelection().isEmpty();
		edit->find<UIWidget>( "copy-to-other-view" )->setEnabled( enabled );
		edit->find<UIWidget>( "move-to-other-view" )->setEnabled( enabled );
	} );
	edit->addSeparator();
	add( edit, mUI->i18n( "eefm_select_all", "Select All" ), "select-all" );
	add( edit, mUI->i18n( "eefm_invert_selection", "Invert Selection" ), "invert-selection" );
	add( edit, mUI->i18n( "eefm_rename", "Rename..." ), "rename" );
	add( edit, mUI->i18n( "eefm_move_to_trash", "Move to Trash" ), "trash" );
	add( edit, mUI->i18n( "eefm_delete", "Delete" ), "delete" );

	auto* view = menu( mUI->i18n( "eefm_view_menu", "View" ) );
	add( view, mUI->i18n( "eefm_quick_look", "Quick Look" ), "quick-look" );
	add( view, mUI->i18n( "eefm_refresh", "Reload" ), "refresh" );
	add( view, mUI->i18n( "eefm_show_hidden", "Show Hidden Files" ), "toggle-hidden" );
	add( view, mUI->i18n( "eefm_split_view", "Split View" ), "toggle-split" );
	add( view, mUI->i18n( "eefm_panel_places", "Places" ), "toggle-places" );
	add( view, mUI->i18n( "eefm_panel_terminal", "Terminal" ), "toggle-terminal" );
	add( view, mUI->i18n( "eefm_quick_preview", "Quick Preview" ), "toggle-preview" );
	add( view, mUI->i18n( "eefm_show_filter_bar", "Show Filter Bar" ), "toggle-filter" );
	view->addSeparator();
	add( view, mUI->i18n( "eefm_configure", "Configure eefm..." ), "settings" )
		->setMenuRole( MenuRole::Preferences );

	auto* go = menu( mUI->i18n( "eefm_go_menu", "Go" ) );
	add( go, mUI->i18n( "eefm_back", "Back" ), "go-back" );
	add( go, mUI->i18n( "eefm_forward", "Forward" ), "go-forward" );
	add( go, mUI->i18n( "eefm_go_up", "Go Up" ), "go-up" );
	add( go, mUI->i18n( "eefm_home", "Home" ), "go-home" );
	add( go, mUI->i18n( "eefm_location", "Location" ), "focus-location" );
	add( go, mUI->i18n( "eefm_panel_places", "Places" ), "focus-places" );
	go->addSeparator();
	add( go, mUI->i18n( "eefm_open_terminal", "Open Terminal" ), "terminal" );

	// As in ecode, the native menu owns AppKit key equivalents. Its bridge lets the registered
	// eepp keybindings execute keyboard actions once, instead of also closing the native window.
	if ( bar->isGlobalMenuBarSupported() )
		bar->setGlobalMenuBarEnabled( true );
	setMenuBarVisible( mConfig->window.showMenuBar );
}

void App::setMenuBarVisible( bool visible ) {
	mConfig->window.showMenuBar = visible;
	auto* bar = mUI->find<UIMenuBar>( "main_menubar" );
	bar->setVisible( visible && !bar->isGlobalMenuBarEnabled() );
	mMenuButton->setVisible( !bar->isVisible() );
	layoutLocationBars();
}

void App::registerShortcuts() {
	// Commands that act on files must not steal keys from text inputs.
	auto fileCommand = [this]( std::function<void()> fn ) {
		return [this, fn = std::move( fn )] {
			Node* focus = mUI->getEventDispatcher()->getFocusNode();
			if ( !focus || ( !focus->isType( UI_TYPE_TEXTINPUT ) &&
							 !focus->isType( UI_TYPE_CODEEDITOR ) && !placesFocused() ) )
				fn();
		};
	};
	auto onTab = [this]( std::function<void( FileTab* )> fn ) {
		return [this, fn = std::move( fn )] {
			if ( auto* tab = mPaneManager->currentTab() )
				fn( tab );
		};
	};
	mUI->setKeyBindingCommand( "new-tab", [this] {
		auto* tab = mPaneManager->currentTab();
		mPaneManager->openTab( mPaneManager->activePane(),
							   tab ? tab->model->uri()
								   : URI::fromFSPath( Sys::getUserDirectory() ) );
	} );
	auto openSelection = fileCommand(
		onTab( [this]( FileTab* tab ) { mFileOperations->openSelectionInNewTabs( tab ); } ) );
	mUI->setKeyBindingCommand( "open-new-tab", [this, openSelection = std::move( openSelection )] {
		if ( placesFocused() )
			mPlacesController->panel()->activateFocused( true );
		else
			openSelection();
	} );
	mUI->setKeyBindingCommand( "close-tab",
							   onTab( [this]( FileTab* tab ) { mPaneManager->closeTab( tab ); } ) );
	mUI->setKeyBindingCommand( "reopen-closed-tab", [this] { mPaneManager->reopenClosedTab(); } );
	mUI->setKeyBindingCommand( "next-tab", [this] {
		Pane& p = mPaneManager->activePane();
		Uint32 count = p.tabs->getTabCount();
		if ( count > 1 )
			p.tabs->setTabSelected( ( p.tabs->getTabSelectedIndex() + 1 ) % count );
	} );
	mUI->setKeyBindingCommand( "previous-tab", [this] {
		Pane& p = mPaneManager->activePane();
		Uint32 count = p.tabs->getTabCount();
		if ( count > 1 )
			p.tabs->setTabSelected( ( p.tabs->getTabSelectedIndex() + count - 1 ) % count );
	} );
	// As in ecode: switch-to-tab-N selects the active pane's Nth tab.
	const auto switchToTab = [this]( Uint32 index ) {
		auto* tabs = mPaneManager->activePane().tabs;
		const Uint32 count = tabs->getTabCount();
		if ( count > 0 )
			tabs->setTabSelected( std::min( index, count - 1 ) );
	};
	for ( Uint32 tab = 1; tab <= 9; ++tab ) {
		mUI->setKeyBindingCommand( "switch-to-tab-" + std::to_string( tab ),
								   [switchToTab, tab] { switchToTab( tab - 1 ); } );
	}
	mUI->setKeyBindingCommand( "switch-to-last-tab", [switchToTab] { switchToTab( UINT32_MAX ); } );
	mUI->setKeyBindingCommand( "focus-location", [this] {
		auto* input = mPaneManager->activePane().location.input;
		input->setFocus();
		input->getDocument().selectAll();
	} );
	mUI->setKeyBindingCommand( "focus-places", [this] {
		setPlacesVisible( true );
		mPlacesController->panel()->focusCurrent();
	} );
	mUI->setKeyBindingCommand( "toggle-hidden", [this] { setShowHidden( !mShowHidden ); } );
	mUI->setKeyBindingCommand( "toggle-split", [this] { setSplit( !mSplit ); } );
	mUI->setKeyBindingCommand( "toggle-places", [this] { setPlacesVisible( !mPlacesVisible ); } );
	mUI->setKeyBindingCommand( "toggle-filter", [this] {
		if ( !mFilterBarVisible )
			setFilterBarVisible( true );
		mPaneManager->activePane().filterInput->setFocus();
	} );
	mUI->setKeyBindingCommand( "switch-pane", fileCommand( [this] {
								   if ( !mSplit )
									   return;
								   mPaneManager->focusPane( 1 - mPaneManager->activeIndex() );
							   } ) );
	mUI->setKeyBindingCommand( "refresh", onTab( []( FileTab* tab ) { tab->model->reload(); } ) );
	mUI->setKeyBindingCommand( "go-back", [this] { mPaneManager->goBack(); } );
	mUI->setKeyBindingCommand( "go-forward", [this] { mPaneManager->goForward(); } );
	mUI->setKeyBindingCommand( "go-up", [this] { mPaneManager->goUp(); } );
	mUI->setKeyBindingCommand( "go-home", [this] { mPaneManager->goHome(); } );
	mUI->setKeyBindingCommand( "go-up-file", fileCommand( [this] { mPaneManager->goUp(); } ) );
	mUI->setKeyBindingCommand( "go-up-new-tab", fileCommand( [this] {
								   mPaneManager->goUp( PaneManager::UpTarget::ForegroundTab );
							   } ) );
	mUI->setKeyBindingCommand(
		"new-folder", onTab( [this]( FileTab* tab ) { mFileOperations->newFolder( tab ); } ) );
	mUI->setKeyBindingCommand( "copy",
							   fileCommand( [this] { mFileOperations->copySelection( false ); } ) );
	mUI->setKeyBindingCommand( "cut",
							   fileCommand( [this] { mFileOperations->copySelection( true ); } ) );
	mUI->setKeyBindingCommand( "paste", fileCommand( [this] {
								   if ( auto* tab = mPaneManager->currentTab() )
									   mFileOperations->paste( tab );
							   } ) );
	mUI->setKeyBindingCommand( "duplicate",
							   fileCommand( [this] { mFileOperations->duplicateSelection(); } ) );
	mUI->setKeyBindingCommand( "copy-to-other-view", fileCommand( [this] {
								   mFileOperations->transferSelectionToOtherPane( false );
							   } ) );
	mUI->setKeyBindingCommand( "move-to-other-view", fileCommand( [this] {
								   mFileOperations->transferSelectionToOtherPane( true );
							   } ) );
	mUI->setKeyBindingCommand( "invert-selection", fileCommand( onTab( []( FileTab* tab ) {
								   tab->invertSelection();
							   } ) ) );
	mUI->setKeyBindingCommand( "select-all", fileCommand( [this] {
								   if ( auto* tab = mPaneManager->currentTab() ) {
									   std::vector<ModelIndex> all;
									   for ( size_t row = 0; row < tab->model->rowCount(); ++row )
										   all.push_back( tab->model->index( row ) );
									   tab->view->getSelection().set( all );
								   }
							   } ) );
	mUI->setKeyBindingCommand( "trash", fileCommand( [this] { mFileOperations->moveToTrash(); } ) );
	mUI->setKeyBindingCommand( "delete",
							   fileCommand( [this] { mFileOperations->deleteSelection(); } ) );
	mUI->setKeyBindingCommand( "rename",
							   fileCommand( [this] { mFileOperations->renameSelection(); } ) );
	mUI->setKeyBindingCommand( "show-target",
							   fileCommand( [this] { mFileOperations->showTarget(); } ) );
	mUI->setKeyBindingCommand( "properties", fileCommand( onTab( [this]( FileTab* tab ) {
								   mFileOperations->showProperties( tab );
							   } ) ) );
	mUI->setKeyBindingCommand(
		"terminal", onTab( [this]( FileTab* tab ) { mFileOperations->openTerminalHere( tab ); } ) );
	mUI->setKeyBindingCommand( "toggle-terminal", [this] { mTerminalPanel->toggle(); } );
	mUI->setKeyBindingCommand( "quick-look", fileCommand( [this] {
								   mQuickPreview->show( !mQuickPreview->isVisible() );
							   } ) );
	mUI->setKeyBindingCommand( "toggle-preview",
							   [this] { mPreviewPanel->show( !mPreviewPanel->isVisible() ); } );
	mUI->setKeyBindingCommand( "settings", [this] { mSettingsActions->showSettings(); } );
	mUI->setKeyBindingCommand( "quit", [this] { quit(); } );
	mUI->setKeyBindingCommand( "debug-widget-tree-view",
							   [this] { Tools::UIWidgetInspector::create( mUI ); } );
	// A broken keybindings.cfg must not disable the keyboard: fall back to the defaults.
	if ( !loadKeybindings() )
		loadKeybindings( true );
}

KeyBindings::ShortcutMap App::getDefaultKeybindings() const {
	KeyBindings bindings( mUI->getWindow()->getInput() );
	bindings.addKeybindsString( {
		{ "mod+t", "new-tab" },
		{ "mod+w", "close-tab" },
		{ "mod+shift+t", "reopen-closed-tab" },
		{ "mod+tab", "next-tab" },
		{ "mod+shift+tab", "previous-tab" },
		{ "mod+l", "focus-location" },
		{ "f6", "focus-location" },
		{ "mod+p", "focus-places" },
		{ "mod+h", "toggle-hidden" },
		{ "alt+.", "toggle-hidden" },
		{ "f3", "toggle-split" },
		{ "f9", "toggle-places" },
		{ "mod+i", "toggle-filter" },
		{ "tab", "switch-pane" },
		{ "f5", "refresh" },
		{ "alt+left", "go-back" },
		{ "alt+right", "go-forward" },
		{ "alt+up", "go-up" },
		{ "alt+home", "go-home" },
		{ "backspace", "go-up-file" },
		{ "mod+shift+n", "new-folder" },
		{ "f10", "new-folder" },
		{ "mod+c", "copy" },
		{ "mod+x", "cut" },
		{ "mod+v", "paste" },
		{ "mod+a", "select-all" },
		{ "mod+shift+a", "invert-selection" },
		{ "mod+d", "duplicate" },
		{ "shift+f5", "copy-to-other-view" },
		{ "shift+f6", "move-to-other-view" },
		{ "f2", "rename" },
		{ "alt+return", "properties" },
		{ "shift+f4", "terminal" },
		{ "f4", "toggle-terminal" },
		{ "f11", "toggle-preview" },
		{ "space", "quick-look" },
		{ "mod+shift+,", "settings" },
		{ "mod+q", "quit" },
		{ "mod+shift+f11", "debug-widget-tree-view" },
#if EE_PLATFORM == EE_PLATFORM_MACOS
		{ "mod+shift+backspace", "go-up-new-tab" },
		{ "mod+backspace", "trash" },
		{ "mod+alt+backspace", "delete" },
#else
		{ "mod+backspace", "go-up-new-tab" },
		{ "delete", "trash" },
		{ "shift+delete", "delete" },
#endif
	} );
	for ( int tab = 1; tab <= 9; ++tab ) {
		bindings.addKeybindString( "mod+" + std::to_string( tab ),
								   "switch-to-tab-" + std::to_string( tab ) );
	}
	bindings.addKeybindString( "mod+0", "switch-to-last-tab" );
	// Where the modifier is Alt (Haiku), mod+return would take Properties' alt+return.
	bindings.addKeybindString(
		KeyMod::getDefaultModifier() & KEYMOD_ALT ? "ctrl+return" : "mod+return", "open-new-tab" );
	return bindings.getShortcutMap();
}

bool App::loadKeybindings( bool defaultsOnly, std::string* error ) {
	KeybindingsConfig::Section bindings;
	std::string message;
	if ( !KeybindingsConfig::loadContext(
			 defaultsOnly ? "" : mKeybindingsPath, "eefm",
			 [this] { return getDefaultKeybindings(); }, mUI->getWindow()->getInput(), bindings,
			 message ) ) {
		Log::error( "%s", message.c_str() );
		if ( error )
			*error = message;
		return false;
	}
	mUI->getKeyBindings().reset();
	bindings.apply( mUI->getKeyBindings() );
	mTerminalPanel->applyKeybindings();
	updateShortcutLabels();
	return true;
}

void App::updateShortcutLabels() {
	mUI->find<UIMenuBar>( "main_menubar" )->updateShortcuts( mUI->getKeyBindings() );
	static constexpr struct {
		const char* selector;
		const char* key;
		const char* text;
		const char* command;
	} tooltips[] = { { "#back", "eefm_back", "Back", "go-back" },
					 { "#forward", "eefm_forward", "Forward", "go-forward" },
					 { "#up", "eefm_go_up", "Go Up", "go-up" },
					 { "#refresh", "eefm_refresh", "Reload", "refresh" },
					 { "#places_toggle", "eefm_show_places", "Show Places Panel", "toggle-places" },
					 { "#split", "eefm_split_view", "Split View", "toggle-split" },
					 { ".new_tab", "eefm_new_tab", "New Tab", "new-tab" } };
	for ( const auto& tooltip : tooltips ) {
		for ( auto* widget : mUI->getRoot()->querySelectorAll( tooltip.selector ) ) {
			widget->setTooltipText(
				shortcutTooltip( mUI->i18n( tooltip.key, tooltip.text ), tooltip.command ) );
		}
	}
}

UIWidget* App::createKeybindingsEditor( UIWidget* parent ) {
	static constexpr KeybindingsConfig::Context contexts[] = { { "eefm" } };
	return UIKeybindingsEditor::NewForFile(
		parent,
		{ .path = mKeybindingsPath,
		  .contexts = contexts,
		  .catalog =
			  [this]( KeybindingsConfig::Catalog& catalog ) {
				  catalog.add( "eefm", getDefaultKeybindings(), { "show-target" },
							   mUI->i18n( "eefm_file_manager", "File Manager" ) );
			  },
		  .apply =
			  [this] {
				  std::string error;
				  return loadKeybindings( false, &error ) ? String() : String( error );
			  },
		  .manualEdit =
			  [this] {
				  Engine::instance()->openURI( URI::fromFSPath( mKeybindingsPath ).toString() );
			  } } );
}

void App::updateIconStyle() {
	// eefm's glyph icons are tinted by the stylesheet (folders in the accent color); a system
	// theme's icons keep their own colors.
	bool glyphs = !mConfig->files.systemIcons;
	if ( glyphs )
		mUI->getRoot()->addClass( "glyph_icons" );
	else
		mUI->getRoot()->removeClass( "glyph_icons" );
}

UIIcon* App::fileIcon( const VFSFileInfo& info ) {
	// Runs on every cell update: the icon depends only on the type, so it is resolved once per
	// type (typeOf returns a reference: no allocation on the way).
	auto& mime = MimeDatabase::instance();
	const std::string& type = mime.typeOf( info );
	auto found = mFileIcons.find( type );
	if ( found == mFileIcons.end() ) {
		UIIcon* icon = mUI->findIcon( mime.iconName( info ) );
		if ( !icon )
			icon = mUI->findIcon( info.isDirectory() ? "folder" : "file" );
#if EE_PLATFORM != EE_PLATFORM_WIN && EE_PLATFORM != EE_PLATFORM_MACOS
		if ( mConfig->files.systemIcons ) {
			icon = mSystemIcons->getFileIcon( info.name, info.isDirectory(), mime.iconNames( info ),
											  icon );
		}
#endif
		found = mFileIcons.emplace( type, icon ).first;
	}
#if EE_PLATFORM == EE_PLATFORM_WIN || EE_PLATFORM == EE_PLATFORM_MACOS
	// The shell's icons go by extension, not by type: only the fallback is cached here (the
	// theme caches the shell's per extension).
	if ( mConfig->files.systemIcons ) {
		return mSystemIcons->getFileIcon( info.name, info.isDirectory(), mime.iconNames( info ),
										  found->second );
	}
#endif
	return found->second;
}

UIIcon* App::placeIcon( const Place& place ) {
	// eefm's place icons and the standard (freedesktop) names that show the same thing.
	static const std::unordered_map<std::string, std::vector<std::string>> names{
		{ "place-home", { "user-home" } },
		{ "place-desktop", { "user-desktop" } },
		{ "place-documents", { "folder-documents" } },
		{ "place-downloads", { "folder-download" } },
		{ "place-music", { "folder-music" } },
		{ "place-pictures", { "folder-pictures" } },
		{ "place-videos", { "folder-videos" } },
		{ "place-trash", { "user-trash" } },
		{ "place-folder", { "folder" } },
		{ "place-remote", { "folder-remote", "network-server" } },
		{ "place-network", { "network-workgroup", "folder-remote" } },
		{ "device-drive", { "drive-harddisk" } },
		{ "device-root", { "drive-harddisk-root", "drive-harddisk" } },
		{ "device-usb", { "drive-removable-media-usb", "drive-removable-media" } },
		{ "device-phone", { "phone", "smartphone" } },
		{ "action-add-place", { "starred", "bookmarks" } },
	};
	UIIcon* fallback = mUI->findIcon( place.icon );
	if ( !mConfig->files.systemIcons )
		return fallback;
	auto found = names.find( place.icon );
	if ( found == names.end() )
		return fallback;
	// Local places ask for their path: Windows and macOS show special folder and drive icons.
	if ( place.uri.getScheme() == "file" && !place.trash )
		return mSystemIcons->getPathIcon( place.uri.getFSPath(), found->second, fallback );
	return mSystemIcons->getIcon( found->second, fallback );
}

DrawablePtr App::icon( const std::string& name, int sizeDp ) const {
	UIIcon* found = mUI->findIcon( name );
	return found ? found->getSource( PixelDensity::dpToPxI( sizeDp ) ) : DrawablePtr();
}

DrawablePtr App::menuIcon( const std::string& name ) const {
	return mUI->findIconDrawable( name, menuIconSize() );
}

int App::menuIconSize() const {
	auto* manager = mUI->getUIThemeManager();
	auto* theme = manager->getDefaultTheme();
	return static_cast<Uint32>( theme ? theme->getDefaultFontSize()
									  : manager->getDefaultFontSize() );
}

UIIcon* App::applicationIcon( const Application& application ) {
	UIIcon* fallback = mUI->findIcon( "action-open-with" );
#if EE_PLATFORM == EE_PLATFORM_MACOS
	return mSystemIcons->getPathIcon( application.exec, {}, fallback );
#elif EE_PLATFORM == EE_PLATFORM_WIN
	return application.icon.empty() ? fallback
									: mSystemIcons->getIconResource( application.icon, fallback );
#else
	return application.icon.empty() ? fallback
									: mSystemIcons->getIcon( { application.icon }, fallback );
#endif
}

void App::setApplicationIcon( UIPushButton* item, const Application& application ) {
	UIIcon* icon = applicationIcon( application );
	auto* image = item->getIcon();
	image->addClass( "application_icon" );
	// The theme owns this icon until shutdown. Binding to the live widget avoids keeping
	// menu pointers in callbacks: closed menus simply disappear from the refresh query.
	image->setData( reinterpret_cast<UintPtr>( icon ) );
	updateApplicationIcon( image );
}

void App::updateApplicationIcon( UIImage* image ) {
	auto* icon = reinterpret_cast<UIIcon*>( image->getData() );
	// Bundle icons have internal padding and finer detail than action glyphs.
	const int size = menuIconSize() + PixelDensity::dpToPxI( 2 );
	const DrawablePtr source = icon ? icon->getSource( size ) : DrawablePtr{};
	image->getParent()->asType<UIPushButton>()->setIcon( source ? source->clone() : DrawablePtr{} );
	if ( source && source->getDrawableType() != Drawable::GLYPH )
		image->addClass( "application_icon_loaded" );
	else
		image->removeClass( "application_icon_loaded" );
}

} // namespace eefm

EE_MAIN_FUNC int main( int argc, char* argv[] ) {
	eefm::App app;
	return app.run( argc, argv );
}
