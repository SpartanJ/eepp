# Bundled UI color schemes

ecode lists these palettes in **Settings → Appearance → Theme & Language → UI Theme**,
alongside user themes. Select the matching syntax scheme under **Editor → Appearance**.
Choose the terminal scheme under **Terminal → Appearance**. UI, syntax, and terminal
schemes can be selected independently.

Each palette CSS file changes only `:root` variables and inherits Breeze's widget styles through
`--inherit-base-theme: true`. Nocturne, Haiku, Fluent, Win10 and Cupertino are complete themes
instead: they style every widget themselves and follow the light or dark appearance preference. The
optional `--color-scheme: light` or `dark` selects the appropriate UI media rules while the palette
is active. Returning to a theme without this variable restores the user's configured appearance
preference.

A file with the same name in the user's `themes` directory overrides a bundled palette.

Tokyo Night, Tokyo Night Storm, and Tokyo Night Light are adapted from
[Enkia's VS Code themes](https://github.com/tokyo-night/tokyo-night-vscode-theme).
The palettes preserve their workbench colors where eepp has an equivalent shared variable.
Shared text uses the upstream editor foreground for readability, and hint text retains a
minimum 4.5:1 contrast against the main background. The upstream translucent scrollbars
are intentionally subtle.

See [the upstream MIT license](../../colorschemes/tokyo-night.LICENSE.txt).

Catppuccin Latte, Frappé, Macchiato, and Mocha are adapted from
[Catppuccin for VS Code](https://github.com/catppuccin/vscode) and the
[official palette](https://github.com/catppuccin/palette), using the default mauve accent.
Matching editor and terminal schemes are included for all four flavors. The terminal schemes
use the official 16 ANSI colors, including distinct normal and bright colors.

The UI palettes map workbench colors onto Breeze's shared variables, retaining its widgets
and layout. Shared control backgrounds use the upstream dropdown surface. Hint text is
adjusted only where necessary to retain 4.5:1 contrast against the main and sidebar backgrounds;
Latte's selected text uses its base color to keep contrast against mauve. Syntax colors use
the closest shared token categories; language-specific TextMate and semantic distinctions
cannot all be represented by those categories.

See [Catppuccin's MIT license](../../colorschemes/catppuccin.LICENSE.txt). The source revisions
are recorded in the CSS and color scheme files.

Haiku reproduces the control look of the [Haiku operating system](https://github.com/haiku/haiku)
(MIT): its geometry and light colors follow `HaikuControlLook`, the default window decorator and
the default UI colors. The dark scheme draws the same geometry with the Night palette of the
[Sekka design system](https://sekka.computer/design/) (MIT OR Apache-2.0), which is Tokyo Night;
see the Tokyo Night license above. The Haiku sources the values come from are named in the CSS.

Fluent reproduces native Windows 11 applications. Its colors, geometry and states are adapted from
the control styles of [WinUI 3](https://github.com/microsoft/microsoft-ui-xaml) in Windows App SDK
2.7.2; the CSS names the WinUI resource behind each value. Mica and Acrylic use their solid
fallback colors, and no Microsoft font or icon is included. To change the accent, override the
variables of the "Accent" group: `--primary` sets the fills, `--accent-text` and `--font-highlight`
the links, and `--font-selected-pressed` the text on accent fills, which must stay readable on the
chosen color. The light scheme sets them again inside its media rule.

See [WinUI's MIT license](Fluent.LICENSE.txt).

Win10 reproduces the classic desktop controls of Windows 10 22H2 (ComCtl32 v6 with visual styles).
Its colors and geometry were measured on that system at 100% and 150% scale; the glyphs are drawn
for this theme, and no Microsoft font, icon or bitmap is included. The dark scheme keeps the same
geometry, with the colors of the native dark controls where Windows has them and a readable
treatment in the same style where it doesn't. To change the accent, override the variables of the
"Accent" group; the light scheme sets some of them again inside its media rule, next to the pale
blue tints of its hovered, pressed and selected parts.

Cupertino follows the standard controls of macOS 15.8.3 (AppKit), light and dark, with the default
blue accent. Its colors and sizes were measured on that system, where one point is `1dp` here. All
its surfaces are opaque, the glyphs are drawn for this theme, and no Apple font, symbol or artwork
is included: text uses the system font on macOS and the font of the application elsewhere. It
styles three optional classes: `primary` on a `PushButton` for the default button of a dialog,
`segmented` on a container of `SelectButton`s for a segmented control, and `search` on a `TextInput`
for a search field. Tabs that can be closed look like those of a Finder window and divide the whole
bar; the others are the segments of a tab view. Focus rings straddle the edge of their control
instead of surrounding it, because layouts clip what their children draw outside. To change the
accent, override the variables of the "Accent" and "Selected rows" groups in both schemes.
