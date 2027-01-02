# Embedding a design preview

`EE::UI::Tools::UIDesignPreview` is a widget that previews native XML/CSS layouts. It owns the nested
scene, with its rendering, clipping and resources, and a `DesignPreviewController`: the session that
decides what is shown. Neither creates a native window, editor tabs or save dialogs.

Create the view with the host scene current, then configure its controller:

```cpp
#include <eepp/ui/tools/designpreviewcontroller.hpp>

using namespace EE::UI::Tools;

auto* view = UIDesignPreview::New();
view->setParent( container );
auto& controller = view->getController();
controller.setHostServices( hostServices );
controller.setBaseTheme( theme );
controller.openDocument( editor->getDocumentRef() );
```

The view owns the session. Closing the view, or the tab that contains it, ends the session, so do
not keep a reference to the controller longer than the view.

The controller pins the source document. Focusing a stylesheet or another editor does not switch
the preview. `openDocument()` also supports untitled buffers without creating temporary files;
its optional resource-base URI supplies relative URL resolution until Save As assigns a file URI.
`openLayout()` previews a URI without requiring an open buffer. Both preserve configured theme
and stylesheet inputs.

The view drives the controller's debounce from its scheduled update, then updates its nested scene
once. Do not register that scene with `SceneManager` or add a host refresh loop. Its stylesheet and
resource scope remain isolated; embedded WebViews retain their own document scenes.
`getPreviewScene()` provides borrowed access for inspection and interaction. Out of the process, the
[UI inspector](ui_inspector.md) exposes that scene as the `documentScene` of the widget.

## Host services and document discovery

`HostServices` is the small bridge to an application's existing document and filesystem services:

- `findDocument(uri)` returns an already-open document without opening an editor tab.
- `subscribeDocuments(changed)` reports changes in document availability. Return a disconnect
  callback; text changes, undo/redo, reloads and Save As are observed directly on `TextDocument`.
- `subscribeFiles(paths, changed)` establishes watch coverage for files or immediate directory
  children and returns a disconnect callback. Include coverage outside the workspace when needed.

Document lookup runs on the UI thread. Subscription notifications can run on
workers: the controller's callbacks capture weak mailboxes and never access widgets or documents.
Configuration, cancellation and destruction run on the UI thread. The host must keep its services
alive until their disconnect callbacks have run. Destroying the view cancels the session
subscriptions and removes auxiliary document clients. The session does not retain
source documents; a preview does not keep closed temporary buffers alive.

Every configured layout, theme stylesheet, project stylesheet and project manifest participates
in document discovery. Opening a relevant CSS buffer after starting a preview automatically
connects it. Closing that buffer switches back to its file; reopening binds the new document.

A bound document always supplies its buffer, including when it is clean. Hosts such as ecode
already reload clean buffers after external changes; their document notifications update the
preview automatically. A standalone editor can enable `reloadUnmodifiedDocuments`: the controller
reloads clean bound files whose hashes changed on a filesystem notification, preserving dirty
buffers. UIEditor uses this policy. Source URIs follow Save As and remain the base for relative
styles, fonts, images and embedded WebViews.

## Filesystem services

eepp does not watch files by itself. An application supplies `subscribeFiles` as an adapter of its own
filesystem service, and without it only changes in bound documents refresh the preview. UIEditor has a
small efsw adapter in `src/tools/uieditor/filewatcher.hpp`, where several sessions can share a service
without removing each other's directory watches:

```cpp
services.subscribeFiles = [watcher]( const auto& paths, auto changed ) {
    return watcher->subscribe( paths, std::move( changed ) );
};
```

The controller owns subscriptions, filtering and refresh decisions. Filesystem callbacks merely
record source changes; rebuilds happen on the UI thread. Project-declared image, font and atlas changes reload
project resources after retiring widgets that borrow them. Resource and layout folders observe
immediate children. CSS imports, resources referenced only from CSS/XML, and nested WebView
resources are not independently watched by this component.

## Projects, styles and controls

`openProject(uri)` reads the existing `<uiproject>` format, resolves its base path, discovers
layouts, and configures stylesheet, font, image, atlas, widget-replacement and viewport declarations.
The manifest itself can come from an open buffer and is observed for changes. While it is invalid,
the last valid project stays active and its layouts and styles are still refreshed. A project
can also be parsed without a preview, with `DesignProject::parse()`. `getLayouts()` supplies the host's selector; `selectLayout(uri)`
selects a discovered layout. If the selected layout is removed from the project, its first layout is
selected. A layout opened from outside of the project stays selected. The host decides which sources to open in tabs.

`setBaseTheme()` supplies the skins, fonts and stylesheet of a theme, including a theme generated in
memory or merged with its base theme. Set the new theme when the host changes its own. To preview
edits of the theme files, `setThemeSources()` replaces the theme's stylesheet with an ordered list
of observed sources, including declared base-theme dependencies when needed. `setUseBaseTheme()`
toggles the theme and is enabled by default. Do not copy the host scene's stylesheet: it also
contains host-specific rules.

`addStyleSheet()` attaches a stylesheet after the project ones, without duplicates, and
`setStyleSheetSources()` replaces the project ones. Both survive changes in the manifest, until
another project is opened or the session is closed. XML and external CSS buffers use the same
notification and refresh path.

Positive project dimensions automatically select a fixed logical viewport, scaled down and centered
within the view. `setUseProjectViewport(false)` uses the split's size without scaling. Absent or
invalid dimensions select that mode automatically. Window resizing remains a host action.
`addFonts()`, `addImages()` and `setWidgetReplacement()` attach resources to a session
without a project file. Fonts and image paths may refer to files or directories.

Source changes refresh the preview after the configured inactivity interval (350 ms by default), and
the widgets are only recreated if the sources or resources have changed. `invalidate()` requests a
rebuild after the same interval in any case, and `refresh()` rebuilds immediately. Invalid or
unreadable layout sources preserve the last valid view. `getLastError()` reports the problems of the
last refresh, including those that do not prevent rendering, such as a missing stylesheet.
`getRefreshCount()` counts the finished refreshes, failed ones included.
`setOnStateChanged()` is called once per operation and lets the host update selectors, controls
and diagnostics without duplicating session state. `close()` ends the layout/project session while
preserving base theme configuration and host services.
