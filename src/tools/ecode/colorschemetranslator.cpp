#include "colorschemetranslator.hpp"

#include <algorithm>
#include <cmath>

using namespace EE;
using namespace EE::UI;

namespace ecode {

static const auto BASE_UI_THEME = R"css(

:root {
	--inherit-base-theme: true;

	/* Main Colors */
	--primary: ui_accent;
	--back: ui_background;
	--font: ui_font;
	--font-highlight: ui_accent;
	--font-hint: ui_hint;
	--font-selected-pressed: ui_selected_font;

	/* Button styling */
	--button-back: ui_line_highlight;
	--button-border: ui_line_number;

	/* List & Separators */
	--list-back: ui_widget_background;
	--list-back-alt: ui_list_back_alt;
	--separator: ui_line_highlight;
	--item-hover: ui_item_hover;

	/* Sliders */
	--slider-back: ui_line_number;
	--slider-button: ui_line_highlight;
	--slider-border: ui_line_number2;

	/* Scrollbars */
	--scrollbar-border: ui_line_highlight;
	--scrollbar-button: ui_suggestion_scrollbar;
	--scrollbar-hback-hover: ui_selection_region;

	/* Tabs */
	--tab-back: ui_line_highlight;
	--tab-line: ui_line_number;
	--tab-active: ui_background;
	--tab-hover: ui_tab_hover;
	--tab-close: ui_secondary_font;
	--tab-close-hover: ui_error;
	--tab-font-active: ui_accent;
	--tab-font-inactive: ui_secondary_font;

	/* Icons */
	--icon: ui_icon;
	--icon-active: ui_accent;
	--icon-back-hover: ui_selection;
	--icon-line: ui_line_number2;
	--icon-line-hover: ui_font;
	--icon-back-alert: ui_error;

	/* Menus */
	--menu-back: ui_widget_background;
	--menu-font: ui_font;
	--menu-border: ui_line_number;
	--menu-font-active: ui_selected_font;
	--menu-font-disabled: ui_line_number2;

	/* Floating & Terminal */
	--floating-icon: ui_secondary_font;
	--term-back-color: ui_background;
	--term-font-color: ui_font;

	/* Highlights & Status */
	--highlight-primary: ui_minimap_selection;
	--disabled-color: ui_line_number2;
	--disabled-border: ui_line_break_column;

	--theme-error: ui_error;
	--theme-warning: ui_warning;
	--theme-success: ui_success;
}

)css";

std::string ColorSchemeTranslator::fromSyntaxColorScheme( const SyntaxColorScheme& colorScheme ) {
	std::string output( BASE_UI_THEME );

	const Color background( colorScheme.getEditorColor( SyntaxStyleTypes::Background ), 255 );
	// Editor highlights are overlays, not opaque UI surfaces. In particular, Catppuccin
	// uses a translucent version of its foreground as the current-line highlight.
	Color widgetBackground = Color::blend(
		colorScheme.getEditorColor( SyntaxStyleTypes::WidgetBackground ), background );
	Color lineHighlight =
		Color::blend( colorScheme.getEditorColor( SyntaxStyleTypes::LineHighlight ), background );
	const Color selection = colorScheme.getEditorColor( SyntaxStyleTypes::Selection );
	Color itemHover = Color::blend( selection, widgetBackground );
	Color tabHover = Color::blend( selection, background );
	Color listBackAlt = Color::blend( Color( background, 128 ), widgetBackground );

	// One text color is inherited by many Breeze widgets. If a custom scheme mixes
	// very light and dark surfaces, no shared foreground may be readable on all of
	// them. In that case only, bring the incompatible UI surfaces into range.
	const auto surfaces = { &widgetBackground, &lineHighlight, &itemHover, &tabHover,
							&listBackAlt };
	const Color neutral =
		contrastRatio( Color::White, background ) > contrastRatio( Color::Black, background )
			? Color::White
			: Color::Black;
	const auto minBlack = minContrast( Color::Black, { background, widgetBackground, lineHighlight,
													   itemHover, tabHover, listBackAlt } );
	const auto minWhite = minContrast( Color::White, { background, widgetBackground, lineHighlight,
													   itemHover, tabHover, listBackAlt } );
	if ( std::max( minBlack, minWhite ) < 4.5 ) {
		for ( auto* surface : surfaces )
			*surface = ensureTextContrast( *surface, { neutral } );
	}
	const auto backgrounds = { background, widgetBackground, lineHighlight,
							   itemHover,  tabHover,		 listBackAlt };
	const Color foreground = ensureTextContrast(
		Color::blend( colorScheme.getEditorColor( SyntaxStyleTypes::Text ), background ),
		backgrounds );
	// Keep the palette's accent and secondary colors where they are already readable.
	// The accent is also used as text (links, hovered tabs), not just a selection fill.
	const Color accent = ensureTextContrast(
		Color::blend( colorScheme.getSyntaxStyle( SyntaxStyleTypes::Type ).color, background ),
		backgrounds );
	// The accent already contrasts with the main background; reuse that palette
	// color as text for selected rows, menu items and pressed buttons.
	const Color selectedForeground = background;
	const Color secondary = ensureTextContrast(
		Color::blend( colorScheme.getEditorColor( SyntaxStyleTypes::LineNumber2 ), background ),
		backgrounds );
	const Color hint =
		ensureTextContrast( Color::blend( Color( foreground, 166 ), background ), backgrounds );
	const Color icon = ensureTextContrast(
		Color::blend( colorScheme.getSyntaxStyle( SyntaxStyleTypes::Normal ).color, background ),
		backgrounds );
	String::replaceAll( output, "ui_font", foreground.toHexString( true ) );
	String::replaceAll( output, "ui_hint", hint.toHexString( true ) );
	String::replaceAll( output, "ui_accent", accent.toHexString( true ) );
	String::replaceAll( output, "ui_selected_font", selectedForeground.toHexString( true ) );
	String::replaceAll( output, "ui_secondary_font", secondary.toHexString( true ) );
	String::replaceAll( output, "ui_icon", icon.toHexString( true ) );
	String::replaceAll( output, "ui_list_back_alt", listBackAlt.toHexString( true ) );
	String::replaceAll( output, "ui_item_hover", itemHover.toHexString( true ) );
	String::replaceAll( output, "ui_tab_hover", tabHover.toHexString( true ) );
	String::replaceAll( output, "ui_background", background.toHexString( true ) );
	String::replaceAll( output, "ui_widget_background", widgetBackground.toHexString( true ) );
	String::replaceAll( output, "ui_line_highlight", lineHighlight.toHexString( true ) );
	String::replaceAll(
		output, "ui_error",
		ensureTextContrast(
			Color::blend( colorScheme.getEditorColor( SyntaxStyleTypes::Error ), background ),
			backgrounds )
			.toHexString( true ) );
	String::replaceAll(
		output, "ui_warning",
		ensureTextContrast(
			Color::blend( colorScheme.getEditorColor( SyntaxStyleTypes::Warning ), background ),
			backgrounds )
			.toHexString( true ) );
	String::replaceAll(
		output, "ui_success",
		ensureTextContrast(
			Color::blend( colorScheme.getSyntaxStyle( SyntaxStyleTypes::Function ).color,
						  background ),
			backgrounds )
			.toHexString( true ) );

	// Non-text decoration colors may retain the transparency of the editor palette.
	String::replaceAll(
		output, "ui_line_number2",
		colorScheme.getEditorColor( SyntaxStyleTypes::LineNumber2 ).toHexString( true ) );
	String::replaceAll(
		output, "ui_line_number",
		colorScheme.getEditorColor( SyntaxStyleTypes::LineNumber ).toHexString( true ) );
	String::replaceAll(
		output, "ui_suggestion_scrollbar",
		colorScheme.getEditorColor( SyntaxStyleTypes::SuggestionScrollbar ).toHexString( true ) );
	String::replaceAll(
		output, "ui_selection_region",
		colorScheme.getEditorColor( SyntaxStyleTypes::SelectionRegion ).toHexString( true ) );
	String::replaceAll(
		output, "ui_minimap_selection",
		colorScheme.getEditorColor( SyntaxStyleTypes::MinimapSelection ).toHexString( true ) );
	String::replaceAll( output, "ui_selection", selection.toHexString( true ) );
	String::replaceAll(
		output, "ui_line_break_column",
		colorScheme.getEditorColor( SyntaxStyleTypes::LineBreakColumn ).toHexString( true ) );

	return output;
}

ColorSchemePreference
ColorSchemeTranslator::getColorSchemePreference( const SyntaxColorScheme& colorScheme ) {
	return colorScheme.getEditorColor( SyntaxStyleTypes::Background ).perceivedLuminance() > 128
			   ? ColorSchemePreference::Light
			   : ColorSchemePreference::Dark;
}

double ColorSchemeTranslator::contrastRatio( const Color& foreground, const Color& background ) {
	const auto luminance = []( const Color& color ) {
		const auto linear = []( Uint8 channel ) {
			const double value = channel / 255.0;
			return value <= 0.04045 ? value / 12.92 : std::pow( ( value + 0.055 ) / 1.055, 2.4 );
		};
		return 0.2126 * linear( color.r ) + 0.7152 * linear( color.g ) + 0.0722 * linear( color.b );
	};
	const double foregroundLuminance = luminance( foreground );
	const double backgroundLuminance = luminance( background );
	return ( std::max( foregroundLuminance, backgroundLuminance ) + 0.05 ) /
		   ( std::min( foregroundLuminance, backgroundLuminance ) + 0.05 );
}

double ColorSchemeTranslator::minContrast( const Color& foreground,
										   std::initializer_list<Color> backgrounds ) {
	double ratio = 21.;
	for ( const auto& background : backgrounds )
		ratio = std::min( ratio, contrastRatio( foreground, background ) );
	return ratio;
}

Color ColorSchemeTranslator::ensureTextContrast( Color foreground,
												 std::initializer_list<Color> backgrounds ) {
	if ( minContrast( foreground, backgrounds ) >= 4.5 )
		return foreground;
	const Color target =
		minContrast( Color::White, backgrounds ) > minContrast( Color::Black, backgrounds )
			? Color::White
			: Color::Black;

	// Find the smallest correction toward a contrasting neutral, keeping the original hue.
	// Check all opaque surfaces on each iteration, rather than fixing them sequentially
	// (a later correction could otherwise invalidate the contrast on an earlier surface).
	int low = 0;
	int high = 255;
	while ( low < high ) {
		const int alpha = ( low + high ) / 2;
		const Color corrected =
			Color::blend( Color( target, static_cast<Uint8>( alpha ) ), foreground );
		if ( minContrast( corrected, backgrounds ) >= 4.5 )
			high = alpha;
		else
			low = alpha + 1;
	}
	return Color::blend( Color( target, static_cast<Uint8>( low ) ), foreground );
}

} // namespace ecode
