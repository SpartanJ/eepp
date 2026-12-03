# System tray icons

The `eepp-systray` module shows an icon with a menu in the desktop's system tray: the
notification area on Windows, the menu bar on macOS, and StatusNotifierItem or XEmbed trays on
Linux and FreeBSD. Applications include `<eepp/systray.hpp>`; the API is in
`EE::System::SystemTray`. It needs no window or renderer, and no GUI toolkit other than the
platform's own.

```cpp
#include <eepp/ee.hpp>
#include <eepp/scene/mainthreadexecutor.hpp>
#include <eepp/systray.hpp>

using namespace EE::System::SystemTray;

UIApplication app( { 640, 480, "My application" } );
Scene::MainThreadExecutor executor( app.getUI(), [] { Input::tryWakeUpEventLoop(); } );

auto tray = TrayIcon::create( executor, { "org.example.MyApp" } );
tray->setIcon( Image( "assets/icon/tray.png" ) );
tray->setTitle( "My application" );
tray->setToolTip( "My application is running" );
tray->setOnActivate( [&] { app.getWindow()->show(); } );

auto& menu = tray->getMenu();
menu.addItem( "Open", [&] { app.getWindow()->show(); } );
menu.addSeparator();
menu.addCheckBox( "Pause", false, []( bool paused ) { /* ... */ } );
menu.addItem( "Quit", [&] { app.requestQuit(); } );
tray->show();

const int result = app.run();
tray.reset(); // Before the executor and the UI its callbacks use.
executor.shutdown();
```

`src/examples/systray` is a complete example with close-to-tray behavior, and
`src/examples/systray_agent` an application without any window.

## The icon

`TrayIcon::create()` takes the executor that delivers callbacks and a stable ID: 1–255 ASCII
letters, digits, `.`, `_` or `-`, unique among the process's live icons. It returns `nullptr` for
an invalid or duplicate ID. Creating and configuring an icon allocates nothing native and needs no
tray host.

Setters work in any state. While the icon is visible, changes made during one executor turn are
published together on the next one.

| Setter | Notes |
| --- | --- |
| `setIcon( image )`, `setIcon( images )` | Copies the pixels of 1–4 channel images, up to 512×512. Give several sizes of the same icon to avoid scaling; each backend picks the closest. Returns `false` and keeps the current icon for an empty or oversized image. |
| `setIconName( name )` | A theme icon name. StatusNotifierItem hosts prefer it to the images when the theme has it; other backends use the images, so set both. |
| `setIconTemplate( bool )` | macOS: a monochrome image the system recolors for the menu bar appearance. |
| `setTitle()`, `setToolTip()` | Plain UTF-8. Windows truncates tooltips to 127 characters. |
| `setInteraction()` | `Activate` (default) or `Menu`: whether a primary click should open the menu, on hosts that support the hint. |

`show()` registers the icon and `hide()` withdraws it; both are idempotent, and `show()` after an
`Error` retries. Destroying the icon withdraws it.

## States and capabilities

`getState()` reports the registration, and `setOnStateChanged()` observes it:

| State | Meaning |
| --- | --- |
| `Hidden` | `show()` was not called, or `hide()` was. |
| `Registering` | Registration is in progress. |
| `Registered` | The desktop accepted the icon. It can still be in an overflow area: Windows hides new icons behind the notification area's arrow until the user promotes them, and macOS can hide crowded menu bar items. |
| `Unavailable` | No tray host or runtime exists. The icon stays requested and registers when a host appears. |
| `Error` | Registration failed. |

`getDiagnostic()` gives a reason code and a message for `Unavailable` and `Error`.
`getBackend()` names the backend and `getCapabilities()` the operations it supports
(`TrayCapability` bits). A backend that cannot report something never invents it: for example
only Windows and macOS report `DoubleClick`.

An application that hides its window to the tray must keep a way back. Hide the last window only
while the state is `Registered`, always offer an Open item in the menu (some hosts never report a
primary click), and show the window again if the state leaves `Registered`.

## Interactions

`setOnEvent()` receives every `TrayEvent`, and `setOnActivate()` the primary activation after it:

| Event | Source |
| --- | --- |
| `Activate` | Primary click or keyboard selection. |
| `DoubleClick` | Windows and macOS. It follows the `Activate` of the same click sequence. |
| `SecondaryActivate` | Usually a middle click. |
| `Scroll` | StatusNotifierItem and XEmbed. `scrollDelta` is in the host's units. |
| `ContextMenu` | A request for a menu when the icon has none, or on XEmbed without a menu presenter. |

`position` holds the host's coordinates when `hasPosition` is set. Hosts may report zero or
another output's coordinates, notably on Wayland, so do not place windows with them.

Wayland compositors give the focus only to a window that presents the activation token of the
user's action. KDE Plasma provides one with each click on the icon (`TrayEvent::activationToken`)
and when it opens the menu. While an event or menu callback runs, `getActivationToken()` returns
it; pass it to `Window::activate()` to bring a window back:

```cpp
tray->setOnEvent( [&]( const TrayEvent& event ) {
	if ( event.type == TrayEventType::Activate )
		window->activate( event.activationToken );
} );
tray->getMenu().addItem( "Open", [&] { window->activate( tray->getActivationToken() ); } );
```

Without a token, and on other platforms, `Window::activate()` activates as usual.

## Menus

`TrayMenu` is plain data with callbacks: actions, separators, check boxes, radio items and
submenus. Each backend presents it natively: a D-Bus menu rendered by the panel, an `HMENU` on
Windows and an `NSMenu` on macOS.

```cpp
auto& menu = tray->getMenu();
const auto speed = menu.addSubMenu( "Speed" );
for ( const char* name : { "Slow", "Normal", "Fast" } )
	menu.addRadioButton( name, 0, std::string( name ) == "Normal", [] { /* ... */ }, speed );
const auto status = menu.addItem( "Idle" );
menu.setItemEnabled( status, false );
// Later:
tray->getMenu().setItemText( status, "Syncing 3 files" );
```

- Each add method returns the new item's ID, or 0 for an invalid parent or label. IDs are never
  reused in the process, so a selection made in a menu that changed meanwhile never reaches
  another item.
- A check box toggles before its callback receives the new state. Selecting a radio item checks
  it and unchecks the other items with the same group number under the same parent;
  reselecting the checked item does nothing.
- Programmatic changes (`setItemChecked()`, ...) never run callbacks.
- Hidden or disabled items, and items under a hidden or disabled submenu, cannot be selected.
- Labels are plain text: backends escape `_` and `&` mnemonic markers.
- A callback may change or replace the menu, hide or destroy the icon, or quit.

`setMenu()` replaces the menu with another one, and `clearMenu()` removes it.

## Threads and event loops

Every `TrayIcon` and `TrayMenu` method must be called on the thread that created the icon, which
must be the thread its executor runs work on. All callbacks run there. Native work happens on
backend threads (StatusNotifierItem, XEmbed and Windows) or on the main thread through AppKit
(macOS); the application thread never waits for a desktop service.

- **UIApplication or another eepp window:** use `Scene::MainThreadExecutor` with
  `Input::tryWakeUpEventLoop()` as its wake callback, as above. Callbacks run while windows are
  hidden too.
- **No window:** use `TrayLoop`, an executor with its own main loop that also runs the AppKit
  event loop on macOS:

  ```cpp
  TrayLoop loop;
  auto tray = TrayIcon::create( loop, { "org.example.Agent" } );
  tray->getMenu().addItem( "Quit", [&] { loop.quit(); } );
  tray->show();
  loop.run();
  ```

  On macOS a background utility without windows usually also sets `LSUIElement` in its bundle so
  it has no Dock icon; the module never changes the activation policy itself.
- **Custom loop:** any `Executor` that defers submitted work to the main thread works. macOS
  status items additionally need the main thread to run the NSApplication event loop.

The module never hides or shows windows, changes close or quit behavior, or changes the Dock.

## Platforms

| Platform | Backend | Notes |
| --- | --- | --- |
| Linux, FreeBSD | StatusNotifierItem + D-Bus menu | KDE Plasma, GNOME with the AppIndicator extension, Xfce, Waybar and other hosts of the `org.kde.StatusNotifierWatcher` protocol, on X11 and Wayland. |
| Linux, FreeBSD | XEmbed | Legacy X11 trays (`stalonetray`, `trayer`, i3bar, tint2, ...). No native menu: see below. |
| Windows | `Shell_NotifyIconW` | Version 4 icons; re-added automatically when Explorer restarts. |
| macOS | `NSStatusItem` | Requires the main thread's NSApplication event loop. |
| Haiku | Deskbar replicant | Native popup menus and tooltips. Supports windowless applications and re-registers when Deskbar restarts. |
| Mobile, web | none | `show()` reports `Unavailable` with `Unsupported`. |

On Linux and FreeBSD, `TrayOptions::backend` selects the protocol. `Auto` starts with
StatusNotifierItem. While its host is missing, an XEmbed session also waits for a legacy tray. A
protocol reserves the icon before it sends a registration or a dock request, and gives it up only
once that request is withdrawn (a registration without answer goes with its connection); the other
protocol waits meanwhile, so the icon is not presented twice, even while the main thread is busy.
A legacy tray gets 5 seconds to dock the icon. After that, or when it releases the icon, the icon
window is destroyed, and StatusNotifierItem may take over once the X server confirms that; the icon
docks again only with a new tray manager. An X server that does not answer within another 5
seconds, such as one grabbed by another client, cannot keep a StatusNotifierItem host waiting:
StatusNotifierItem takes over, and the old XEmbed icon can stay visible next to it until the X
server processes the destruction. A
StatusNotifierItem registration ends with its connection, which closes and reconnects whenever the
watcher it registered with leaves or is replaced.
A working backend is kept when a host of the other protocol appears later, and a StatusNotifierItem
standby keeps waiting for a session bus that is missing. `StatusNotifierItem` and `XEmbed` force one protocol, which helps
diagnose a desktop.

Each StatusNotifierItem icon uses its own session-bus connection and registers with its unique
bus name, so it needs no well-known name. Under Flatpak, allow
`--talk-name=org.kde.StatusNotifierWatcher`. libdbus is loaded at run time: a system without it
reports `RuntimeUnavailable` instead of failing to start. The item registers with the watcher
only while a StatusNotifierItem host exists. Without a session bus, or after losing it (reported
as `Unavailable` with `ConnectionFailed`), an icon connects again with growing delays of up to 30
seconds. A stalled session bus or X server never blocks the application: hiding or destroying an
icon leaves a connection attempt that cannot complete behind, one per backend at most.

XEmbed trays draw no menu and no tooltip. `UITrayPresenter` presents both with eepp widgets:

```cpp
#include <eepp/systray/uitraypresenter.hpp>

UITrayPresenter::install( *tray, app );  // An application with a UIApplication.
UITrayPresenter::install( *tray, loop ); // A windowless application running a TrayLoop.
```

With a `TrayLoop`, the presenter creates its own `UIApplication`, with a hidden primary window,
the first time it has something to draw, and runs it inside the loop from then on; until then
nothing initializes graphics. Hovering the icon prepares the windows, so the menu is ready when
the click comes. With `TrayInteraction::Menu`, a primary click opens the presented menu too.

A right click then opens the menu at the pointer, each submenu level in a borderless utility
window of its own (`WindowStyle::Utility`), with mouse and keyboard navigation. It closes on a
selection, Escape, or when another application takes the focus. Resting the pointer on the icon
shows the tooltip, or the title without one, in a window that never takes the focus
(`WindowStyle::NoFocus`). The windows are created the first time they are needed and then reused.
The menu also closes when the registration it was opened for ends, such as on `hide()` or when the
tray goes away. Backends with native menus and tooltips ignore the presenter: their menu requests
reach the event callback. Other applications can install their own with
`TrayIcon::setMenuPresenter()`, which receives no position when it must close the menu, calling
`TrayIcon::selectMenuItem()` with the user's choice, and `TrayIcon::setToolTipPresenter()`.
Selections of a menu that closed this way are refused. Without presenters an XEmbed icon delivers
`ContextMenu` events and shows no tooltip.

## Building

The module builds with the other eepp modules. On Linux and FreeBSD the StatusNotifierItem
backend needs the `dbus-1` development package and the XEmbed backend the `xcb` one; premake
reports a backend it disables for lack of them. `--without-systray-sni` and
`--without-systray-xembed` disable them explicitly. Link `eepp-systray` (shared) or
`eepp-systray-static` with `EE_SYSTRAY_STATIC` defined.

On Haiku, ship `libeepp-systray-deskbar.so` alongside the shared tray module or a statically
linked executable. The debug build uses `libeepp-systray-deskbar-debug.so`. The Haiku SDK
includes the release add-on. Static consumers also link `libbe`. Deskbar loads the add-on in
its own process and exchanges native messages with the application. Each visible icon has
its own Deskbar item, and the add-on removes the item when the application exits.

## Tests

- `bin/unit_tests/eepp-unit_tests --filter="SystemTray.*"`: the menu model, state machine and
  backend switching against a mock backend.
- `dbus-run-session -- bin/eepp-dbus-tests`: the D-Bus transport.
- `dbus-run-session -- python3 src/tests/systray/sni_host.py bin/eepp-systray-tests`: the
  StatusNotifierItem and D-Bus menu protocols against a mock watcher and host written with Gio,
  including host changes and a session bus restart. It needs PyGObject and `dbus-daemon`.
- `dbus-run-session -- python3 src/tests/systray/xembed_host.py bin/eepp-systray-tests`: the
  XEmbed backend against `stalonetray` on private `Xvfb` servers, at 24 and 16 bits per pixel:
  icon pixels, recovery from a destroyed icon window, and hiding while the X server is stopped. It
  needs python-xlib.
- `dbus-run-session -- python3 src/tests/systray/failover.py bin/eepp-systray-tests`: both
  protocols at once, against a mock X11 tray that docks on demand and a watcher that can withhold
  its answer: a pending dock request, an unanswered registration, a tray that never docks, releases
  the icon or grabs the X server meanwhile, and a watcher that gives up its name or is replaced
  never show a second icon. It needs `Xvfb`, python-xlib and PyGObject.

Run the D-Bus checks on a private bus with a private `XDG_RUNTIME_DIR`, so services they start
cannot reach the desktop session. `bin/eepp-systray-tests` alone shows an icon with a test menu
on any platform and reports interactions on standard output.
