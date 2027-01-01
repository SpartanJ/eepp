# eepp articles

Use this page to find the guide for the task you are doing. The articles explain eepp's
supported behavior; class headers and current source code remain the reference for API details.

| Task | Start here | Follow up with |
| --- | --- | --- |
| Build a first UI with XML and CSS | [UI introduction](ui_introduction.md) | [Application UI authoring](ui_authoring.md) |
| Create or change an application screen | [Application UI authoring](ui_authoring.md) | [Native layout reference](ui_layout_reference.md), [CSS for application UI](ui_css_for_applications.md) |
| Look up a CSS property, selector, or value | [CSS specification](css_specification.md) | [CSS for application UI](ui_css_for_applications.md) when styling native widgets |
| Render HTML or Markdown content | [HTML compatibility layer](ui_html_compatibility.md) | [CSS specification](css_specification.md) for supported properties and values |
| Preview and edit native XML/CSS layouts | [UI editor](ui_editor.md) | [Application UI authoring](ui_authoring.md), [Runtime UI inspector](ui_inspector.md) |
| Translate application text and format localized numbers | [Localization with Locale and Translator](localization.md) | [Date and time controls](ui_date_time_pickers.md), [UI direction and RTL](ui_rtl.md) |
| Support right-to-left languages or logical `start`/`end` layouts | [UI direction and RTL](ui_rtl.md) | [CSS specification](css_specification.md#direction) for `direction` and flow-relative properties |
| Embed a native XML/CSS design preview | [Design preview component](ui_design_preview.md) | [Application UI authoring](ui_authoring.md), [Runtime UI inspector](ui_inspector.md) |
| Inspect or automate a running UI | [Runtime UI inspector](ui_inspector.md) | [Application UI authoring](ui_authoring.md) for a layout debugging workflow |
| Look up environment variables, defaults, or runtime overrides | [Environment variables](environment_variables.md) | [Runtime UI inspector](ui_inspector.md) for automation, [UI introduction](ui_introduction.md) for rendering preferences |
| Bind application data or commands to widgets | [UI data binding](ui_databinding.md) | [Application UI authoring](ui_authoring.md) for screen structure |
| Write code that creates, changes or removes widgets at runtime (handlers, hooks, threads, density changes) | [UI runtime rules](ui_runtime_rules.md) | [Application UI authoring](ui_authoring.md) |
| Make native widgets accessible | [UI accessibility](ui_accessibility.md) | [Application UI authoring](ui_authoring.md) for screen structure |
| Work on the accessibility implementation | [UI accessibility architecture](ui_accessibility_architecture.md) | [UI accessibility](ui_accessibility.md) for the application-facing behavior |
| Add an interactive chart | [UI charts](ui_charts.md) | [Application UI authoring](ui_authoring.md) for placement and sizing |
| Run async work: tasks, results, executors, cancellation | [Async core](async_core.md) | `include/eepp/core/task.hpp` and the other headers it lists |
| Read or write files through URIs (local, packs, SFTP), watch directories | [Virtual file system](vfs.md) | [Async core](async_core.md), the `src/modules/vfs/include/eepp/vfs/` headers |
| Show a system tray icon with a menu, or run in the background without windows | [System tray icons](system_tray.md) | [Async core](async_core.md) for executors, `src/examples/systray` |
| Register file or folder handlers and expose association settings | [File and folder associations](file_associations.md) | `include/eepp/system/fileassociation.hpp`, `include/eepp/ui/tools/fileassociationssettings.hpp` |
| Work on `eterm` Kitty support | [Keyboard protocol](eterm_kitty_keyboard.md), [graphics protocol](eterm_kitty_graphics.md) | The corresponding `src/modules/eterm/` implementation and tests |

Native application widgets and HTML documents have different layout behavior. Start with
[application UI authoring](ui_authoring.md) for toolbars, dialogs, forms, and editor windows;
start with [HTML compatibility](ui_html_compatibility.md) for `UIWebView` and `UIMarkdownView`.
