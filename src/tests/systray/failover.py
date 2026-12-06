"""Failover between the StatusNotifierItem and XEmbed protocols: never two icons at once.

Usage: dbus-run-session -- python3 src/tests/systray/failover.py bin/eepp-systray-tests
Requires Xvfb, python-xlib and PyGObject. A mock X11 tray manager answers dock requests only
when told to, and the mock StatusNotifierItem watcher from sni_host.py can withhold its replies,
so each check can hold one protocol halfway while the other one may start.
"""

import os
import subprocess
import sys
import time

# Importing sni_host must not leave a __pycache__ in the source tree, where tests that scan the
# repository would find it.
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from gi.repository import Gio, GLib  # noqa: E402
from Xlib import X, display as xdisplay  # noqa: E402
from Xlib.protocol import event as xevent  # noqa: E402

from sni_host import App, Failure, Watcher, check, pump  # noqa: E402

REQUEST_DOCK = 0


class Xvfb:
    def __init__(self, number):
        self.name = f":{number}"
        socket = f"/tmp/.X11-unix/X{number}"
        self.process = subprocess.Popen(
            ["Xvfb", self.name, "-screen", "0", "320x240x24", "-nolisten", "tcp"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        deadline = time.monotonic() + 5
        while not os.path.exists(socket):
            check(time.monotonic() < deadline, "Xvfb did not start")
            time.sleep(0.02)
        os.environ["DISPLAY"] = self.name
        os.environ.pop("WAYLAND_DISPLAY", None)

    def stop(self):
        self.process.terminate()
        self.process.wait()


class Manager:
    """A tray manager that docks icons only when dock() is called. watcher, when given, is
    looked at whenever a dock request arrives."""

    def __init__(self, watcher=None, automatic=False):
        self.display = xdisplay.Display()
        self.watcher = watcher
        self.automatic = automatic
        self.requests = []
        self.request_times = []
        # Called when a dock request arrives; what it returns goes to observed.
        self.on_request = None
        self.observed = []
        self.items_at_request = []
        screen = self.display.screen()
        self.root = screen.root
        self.window = self.root.create_window(0, 0, 64, 64, 0, screen.root_depth)
        self.window.map()
        selection = self.display.intern_atom("_NET_SYSTEM_TRAY_S0")
        self.opcode = self.display.intern_atom("_NET_SYSTEM_TRAY_OPCODE")
        self.window.set_selection_owner(selection, X.CurrentTime)
        self.display.sync()
        check(self.display.get_selection_owner(selection) == self.window,
              "Could not own the tray selection")
        self.source = GLib.timeout_add(5, self.process)

    def process(self):
        while self.display.pending_events():
            event = self.display.next_event()
            if (event.type == X.ClientMessage and event.client_type == self.opcode
                    and event.data[1][1] == REQUEST_DOCK):
                self.requests.append(event.data[1][2])
                self.request_times.append(time.monotonic())
                if self.on_request:
                    self.observed.append(self.on_request())
                self.items_at_request.append(
                    list(self.watcher.items) if self.watcher else [])
                if self.automatic:
                    self.dock()
        return True

    def dock(self):
        """Returns whether the requested window still existed."""
        errors = []
        previous = self.display.set_error_handler(lambda *args: errors.append(args))
        try:
            icon = self.display.create_resource_object("window", self.requests[-1])
            icon.reparent(self.window, 0, 0)
            icon.map()
            self.display.sync()
        finally:
            self.display.set_error_handler(previous)
        return not errors

    def undock(self):
        """Gives the icon back to the root window, as a tray that drops an icon does."""
        icon = self.display.create_resource_object("window", self.requests[-1])
        icon.unmap()
        icon.reparent(self.root, 0, 0)
        self.display.sync()

    def exists(self, window):
        errors = []
        previous = self.display.set_error_handler(lambda *args: errors.append(args))
        try:
            self.display.create_resource_object("window", window).get_geometry()
        except Exception:
            errors.append(None)
        finally:
            self.display.set_error_handler(previous)
        return not errors

    def docked(self):
        """Mapped icons inside the tray."""
        return [child for child in self.window.query_tree().children
                if child.get_attributes().map_state != X.IsUnmapped]

    def close(self):
        GLib.source_remove(self.source)
        # Destroying the window gives up the selection: the icon learns the manager is gone.
        self.window.destroy()
        self.display.sync()
        self.display.close()


def wait(predicate, message):
    pump(predicate, message)


def idle(seconds):
    deadline = time.monotonic() + seconds
    pump(lambda: time.monotonic() > deadline, "")


def test_dock_holds_presentation(binary):
    """A pending dock request keeps a StatusNotifierItem host from showing the icon too."""
    watcher = Watcher(host=False)
    manager = Manager(watcher)
    app = App(binary)
    try:
        # No StatusNotifierItem host: XEmbed asks the manager to dock, which waits.
        wait(lambda: manager.requests, "No dock request")
        watcher.set_host(True)
        idle(1.0)
        check(not watcher.registrations,
              "Registered as a StatusNotifierItem while a dock request was pending")
        check(manager.dock(), "The icon window was gone before the deadline")
        app.expect("STATE Registered", "Docking did not register the icon")
        check(manager.docked(), "The docked icon is not mapped")
        idle(0.5)
        check(not watcher.registrations, "Registered with both protocols")

        # The manager goes away: the StatusNotifierItem host takes over.
        manager.close()
        manager = None
        wait(lambda: watcher.items, "No StatusNotifierItem registration after the tray left")
        app.expect("STATE Registered", "The StatusNotifierItem did not take over")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        if manager:
            manager.close()
        watcher.close()


class SilentWatcher(Watcher):
    """Records the first registration, publishes it, but never answers it."""

    def __init__(self):
        super().__init__(host=True)
        self.withheld = []
        self.removed = None

    def owner_changed(self, connection, sender, path, interface, signal, args):
        listed = bool(self.items)
        super().owner_changed(connection, sender, path, interface, signal, args)
        if listed and not self.items and self.removed is None:
            self.removed = time.monotonic()

    def method(self, connection, sender, path, interface, method, args, invocation):
        if method == "RegisterStatusNotifierItem" and not self.withheld:
            self.withheld.append(invocation)
            self.registrations.append((sender, args[0]))
            self.items.append(sender)
            self.emit("StatusNotifierItemRegistered", GLib.Variant("(s)", (sender,)))
            return
        super().method(connection, sender, path, interface, method, args, invocation)


def test_registration_timeout(binary):
    """A registration left unanswered is withdrawn before XEmbed may dock."""
    watcher = SilentWatcher()
    manager = Manager(watcher, automatic=True)
    app = App(binary)
    try:
        wait(lambda: watcher.items, "No StatusNotifierItem registration")
        item = watcher.items[0]
        manager.on_request = lambda: connected(watcher.bus, item)
        check(not manager.requests, "Docked while registering as a StatusNotifierItem")
        # The driver's call times out after 5 seconds.
        app.expect("STATE Registering")
        pump(lambda: manager.requests, "No XEmbed fallback after the registration timed out", 10)
        check(manager.observed == [False],
              "Docked while the unanswered StatusNotifierItem's connection remained")
        wait(lambda: watcher.removed is not None,
             "The unanswered StatusNotifierItem stayed listed next to the docked icon")
        app.expect("STATE Registered", "The XEmbed fallback did not register")
        idle(1.5)
        check(len(watcher.items) == 0, "Listed as a StatusNotifierItem next to the docked icon")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        manager.close()
        watcher.close()


class ObservedWatcher(Watcher):
    """Calls observe() whenever an item registers, before answering."""

    def __init__(self, observe, host=False):
        super().__init__(host=host)
        self.observe = observe
        self.observed = []

    def method(self, connection, sender, path, interface, method, args, invocation):
        if method == "RegisterStatusNotifierItem":
            self.observed.append(self.observe())
        super().method(connection, sender, path, interface, method, args, invocation)


def connected(bus, name):
    """Whether the bus still has a connection with this unique name."""
    reply = bus.call_sync(
        "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "NameHasOwner", GLib.Variant("(s)", (name,)), None, Gio.DBusCallFlags.NONE, -1, None)
    return reply.unpack()[0]


def test_dock_timeout(binary):
    """A tray that never docks gives the icon up to a StatusNotifierItem host after 5 seconds,
    and cannot dock the abandoned icon later."""
    manager = None
    watcher = ObservedWatcher(lambda: manager.exists(manager.requests[0]))
    manager = Manager(watcher)
    app = App(binary)
    try:
        wait(lambda: manager.requests, "No dock request")
        watcher.set_host(True)
        requested = manager.request_times[0]
        pump(lambda: watcher.registrations, "The StatusNotifierItem never took over", 10)
        waited = time.monotonic() - requested
        check(4.5 <= waited <= 7, f"Took over after {waited:.1f} s instead of 5")
        check(watcher.observed == [False],
              "The StatusNotifierItem registered while the undocked window still existed")
        app.expect("STATE Registered", "The StatusNotifierItem did not register")
        # The silent tray docks at last: the abandoned window is gone.
        check(not manager.dock(), "The abandoned icon window still exists")
        idle(1.0)
        check(not manager.docked(), "A late dock showed the abandoned icon")
        check(len(manager.requests) == 1, "Asked the silent tray to dock again")
        check(len(watcher.items) == 1, "The StatusNotifierItem went away")
        check(not any(line.startswith("STATE") for line in app.lines),
              f"The late dock changed the icon: {app.lines}")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        manager.close()
        watcher.close()


def test_undock(binary):
    """A tray that drops the icon cannot map that window again once StatusNotifierItem shows
    the icon."""
    manager = None
    watcher = ObservedWatcher(lambda: manager.exists(manager.requests[0]))
    manager = Manager(watcher, automatic=True)
    app = App(binary)
    try:
        app.expect("STATE Registered", "The tray did not dock the icon")
        check(manager.docked(), "The docked icon is not mapped")
        # A host appearing later leaves the working tray in charge.
        watcher.set_host(True)
        idle(0.5)
        check(not watcher.registrations, "Registered with both protocols")
        manager.undock()
        pump(lambda: watcher.registrations, "The StatusNotifierItem did not take over", 10)
        check(watcher.observed == [False],
              "The StatusNotifierItem registered while the released window still existed")
        app.expect("STATE Registered", "The StatusNotifierItem did not register")
        check(not manager.dock(), "The released icon window can be docked again")
        idle(0.5)
        check(not manager.docked(), "The released icon is mapped again")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        manager.close()
        watcher.close()


class RemovalWatcher(Watcher):
    """Records when its last item went away."""

    def __init__(self, host, flags):
        super().__init__(host=host, flags=flags)
        self.removed = None

    def owner_changed(self, connection, sender, path, interface, signal, args):
        listed = bool(self.items)
        super().owner_changed(connection, sender, path, interface, signal, args)
        if listed and not self.items and self.removed is None:
            self.removed = time.monotonic()


def test_watcher_released(binary):
    """A watcher that gives up its name but stays connected stops listing the item before
    XEmbed docks it."""
    watcher = RemovalWatcher(True, 4)
    manager = None
    app = App(binary)
    try:
        app.expect("STATE Registered", "No StatusNotifierItem registration")
        manager = Manager(automatic=True)
        item = watcher.items[0]
        manager.on_request = lambda: connected(watcher.bus, item)
        watcher.bus.call_sync(
            "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
            "ReleaseName", GLib.Variant("(s)", ("org.kde.StatusNotifierWatcher",)), None,
            Gio.DBusCallFlags.NONE, -1, None)
        pump(lambda: manager.requests, "No dock request after the watcher left", 10)
        check(manager.observed == [False],
              "Docked while the item's connection, listed by the old watcher, remained")
        wait(lambda: watcher.removed is not None, "The released watcher still lists the item")
        app.expect("STATE Registered", "XEmbed did not take over")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        if manager:
            manager.close()
        watcher.close()


def test_grabbed_withdrawal(binary):
    """A tray grabbing the X server when the dock request expires cannot map the icon after
    StatusNotifierItem shows it: the icon is handed over only once X destroyed the window."""
    manager = None
    watcher = ObservedWatcher(lambda: manager.exists(manager.requests[0]))
    manager = Manager(watcher)
    app = App(binary)
    try:
        wait(lambda: manager.requests, "No dock request")
        watcher.set_host(True)
        requested = manager.request_times[0]
        pump(lambda: time.monotonic() >= requested + 4, "")
        manager.display.grab_server()
        manager.display.sync()
        try:
            # Past the deadline, the worker's destroy request waits behind the grab.
            pump(lambda: time.monotonic() >= requested + 7, "")
            check(not watcher.registrations,
                  "Handed over while the X server had not destroyed the window")
            # The tray maps the expired window while it still can.
            check(manager.dock(), "The window was destroyed during the grab")
        finally:
            manager.display.ungrab_server()
            manager.display.sync()
        pump(lambda: watcher.registrations, "The StatusNotifierItem never took over", 10)
        check(watcher.observed == [False],
              "The StatusNotifierItem registered while the expired window still existed")
        app.expect("STATE Registered", "The StatusNotifierItem did not register")
        check(not manager.docked(), "The expired icon stayed mapped")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        manager.close()
        watcher.close()


def test_watcher_replaced(binary):
    """A watcher without host replacing the one that listed the item: the old one stops listing
    it, and XEmbed takes over."""
    # DO_NOT_QUEUE | ALLOW_REPLACEMENT, then DO_NOT_QUEUE | REPLACE_EXISTING.
    old = RemovalWatcher(True, 5)
    manager = None
    app = App(binary)
    new = None
    try:
        app.expect("STATE Registered", "No StatusNotifierItem registration")
        check(len(old.items) == 1, "The watcher does not list the item")
        manager = Manager(automatic=True)
        item = old.items[0]
        manager.on_request = lambda: connected(old.bus, item)
        new = Watcher(host=False, flags=6)
        pump(lambda: manager.requests, "No dock request after the watcher was replaced", 10)
        check(manager.observed == [False],
              "Docked while the item's connection, listed by the old watcher, remained")
        wait(lambda: old.removed is not None, "The replaced watcher still lists the item")
        app.expect("STATE Registered", "XEmbed did not take over")
        check(manager.docked(), "The docked icon is not mapped")
        check(not new.registrations, "Registered with a watcher without host")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app.process.poll() is None:
            app.process.kill()
        if manager:
            manager.close()
        if new:
            new.close()
        old.close()


def main():
    binary = sys.argv[1]
    server = Xvfb(184)
    try:
        test_dock_holds_presentation(binary)
        test_registration_timeout(binary)
        test_dock_timeout(binary)
        test_undock(binary)
        test_watcher_replaced(binary)
        test_watcher_released(binary)
        test_grabbed_withdrawal(binary)
    finally:
        server.stop()
    print("Failover checks passed")


if __name__ == "__main__":
    try:
        main()
    except Failure as failure:
        print(failure, file=sys.stderr)
        sys.exit(1)
