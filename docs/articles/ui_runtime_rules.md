# UI runtime rules

These rules apply to application code that creates, changes or removes widgets while the UI is
running: event handlers, callbacks, and the virtual hooks of widget subclasses. eepp is built on
them. Code that breaks a rule is outside what the library supports, and its result is undefined:
it may work today, fail in a later version, or crash.

## Remove widgets with `close()`

`Node::close()` marks a widget for removal; the scene removes it on its next update. Use it to
remove a widget from anywhere: event handlers, callbacks, hooks, timers.

```cpp
okButton->on( Event::MouseClick, [dialog]( const Event* ) {
	dialog->close(); // Removed on the next update, after this event has finished.
} );
```

Do not delete a widget (`eeDelete`, `delete`) while an event, a hook, or a style, layout or
density pass of its scene is running. The code that dispatched the event or runs the pass may
still hold a pointer to that widget or to its siblings. A closing widget reports `isClosing()`
until the scene removes it.

## Work on the UI from the main thread

Widgets, scenes and their properties belong to the main thread. Code that runs on another thread
(a task, a network callback, a process reader) hands UI work to it:

```cpp
// Queued; runs on the main thread during a later update.
widget->runOnMainThread( [widget, text] { widget->setText( text ); } );

// Runs at once when already on the main thread, else queues it.
widget->ensureMainThread( [widget] { widget->invalidateDraw(); } );
```

## Keep widgets in their native window

A widget stays in the native window it was created in. Do not reparent it into a scene of another
window: its input, pixel density and other window resources belong to the first one. Debug builds
assert on it; release builds do not check. To show the same content in another window, create new
widgets there and share the data behind them (a document, a model).

Moving a widget within its scene, or between scenes of the same window, is supported.

```cpp
// With the other window's scene: new widgets, the same data.
auto context = otherScene->makeCurrent();
UITableView* view = UITableView::New();
view->setParent( otherScene->getRoot() );
view->setModel( model );
```

## Size and place widgets through the public API

In application code, size and place widgets with the public setters (`setSize()`,
`setPixelsSize()`, `setWidth()`, `setHeight()`, `setPosition()`), layout policies
(`match_parent`, `wrap_content`, `layout-weight`), anchors and CSS. A widget subclass can use
its protected setters (`setInternal…`) for geometry it computes itself.

## Runtime values and inline declarations

A direct setter such as `setBackgroundColor()` changes the widget's current value. That value
stays in effect until another operation changes it. A theme switch can replace it when the
new theme applies a declaration for the same property.

Use `setStyleSheetInlineProperty( "background-color", "#336699" )` to store a CSS declaration
on the widget. The declaration stays with the widget across theme switches. The CSS cascade
still determines the effective value, including `!important` precedence.

## During a pixel density change

A pixel density change (`UISceneNode::setPixelDensity()`, or the window moving to a display with
another density) rescales the whole scene: dp sizes, fonts, icons, styles and layouts. While it
runs, only animations and transitions are expected to go on. In particular:

- A widget's `onPixelDensityChange()` updates only what depends on the density inside that
  widget: fonts, icons, drawables, cached metrics, and the content size they give it. It does not
  move or resize widgets by choice, and does not change other widgets.
- Nothing starts another density change while one runs.
- No widget moves to another scene during a density change.

Subclasses that override `onPixelDensityChange()` call the base implementation first: it rescales
the widget's dp geometry, padding and margins.

State that must be carried across the change (a scroll position, a selected page, a position the
application chooses) is captured in `onBeforePixelDensityReflow()` and applied in a callback
registered with `UIDensityReflow::restoreAfterLayout()`. The callback runs after the scene's new
layout, when sizes are final; a widget moved there keeps its new position, and its anchors measure
from it.

```cpp
void MyPanel::onBeforePixelDensityReflow( UIDensityReflow& reflow ) {
	const Float offset = mScrollOffsetDp;
	reflow.restoreAfterLayout( [this, offset] { scrollTo( offset ); } );
}
```
