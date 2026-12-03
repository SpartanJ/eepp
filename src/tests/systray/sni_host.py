"""StatusNotifierItem and D-Bus Menu protocol checks against a mock watcher and host.

Usage: dbus-run-session -- python3 src/tests/systray/sni_host.py bin/eepp-systray-tests
Requires PyGObject with Gio, and a fresh dbus-run-session bus. The checks use Gio as an
independent D-Bus implementation, so the exporter and the test cannot share an encoding bug.
"""

import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

from gi.repository import Gio, GLib

WATCHER = "org.kde.StatusNotifierWatcher"
WATCHER_PATH = "/StatusNotifierWatcher"
ITEM = "org.kde.StatusNotifierItem"
ITEM_PATH = "/StatusNotifierItem"
MENU = "com.canonical.dbusmenu"
MENU_PATH = "/MenuBar"
TIMEOUT = 5.0

WATCHER_XML = f"""
<node><interface name='{WATCHER}'>
  <method name='RegisterStatusNotifierItem'><arg type='s' direction='in'/></method>
  <method name='RegisterStatusNotifierHost'><arg type='s' direction='in'/></method>
  <property name='RegisteredStatusNotifierItems' type='as' access='read'/>
  <property name='IsStatusNotifierHostRegistered' type='b' access='read'/>
  <property name='ProtocolVersion' type='i' access='read'/>
  <signal name='StatusNotifierItemRegistered'><arg type='s'/></signal>
  <signal name='StatusNotifierItemUnregistered'><arg type='s'/></signal>
  <signal name='StatusNotifierHostRegistered'/>
  <signal name='StatusNotifierHostUnregistered'/>
</interface></node>
"""


class Failure(Exception):
    pass


def check(condition, message):
    if not condition:
        raise Failure(message)


def pump(predicate, message, timeout=TIMEOUT):
    context = GLib.MainContext.default()
    deadline = time.monotonic() + timeout
    while not predicate():
        check(time.monotonic() < deadline, "Timed out: " + message)
        context.iteration(False)
        time.sleep(0.002)


def connect():
    address = Gio.dbus_address_get_for_bus_sync(Gio.BusType.SESSION, None)
    return Gio.DBusConnection.new_for_address_sync(
        address,
        Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT
        | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION,
        None, None)


class Watcher:
    """A watcher that is also a registered host, on its own connection."""

    def __init__(self, host=True, flags=4):
        self.bus = connect()
        self.host = host
        self.items = []
        self.registrations = []
        info = Gio.DBusNodeInfo.new_for_xml(WATCHER_XML).interfaces[0]
        self.object = self.bus.register_object(
            WATCHER_PATH, info, self.method, self.property, None)
        self.watch = self.bus.signal_subscribe(
            "org.freedesktop.DBus", "org.freedesktop.DBus", "NameOwnerChanged",
            "/org/freedesktop/DBus", None, Gio.DBusSignalFlags.NONE, self.owner_changed)
        reply = self.bus.call_sync(
            "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
            "RequestName", GLib.Variant("(su)", (WATCHER, flags)), None,
            Gio.DBusCallFlags.NONE, -1, None)
        check(reply.unpack()[0] == 1, "Could not own the watcher name")

    def method(self, connection, sender, path, interface, method, args, invocation):
        if method == "RegisterStatusNotifierItem":
            service = args[0]
            self.registrations.append((sender, service))
            if sender not in self.items:
                self.items.append(sender)
                self.emit("StatusNotifierItemRegistered", GLib.Variant("(s)", (sender,)))
            invocation.return_value(None)
        else:
            invocation.return_value(None)

    def property(self, connection, sender, path, interface, name):
        if name == "IsStatusNotifierHostRegistered":
            return GLib.Variant("b", self.host)
        if name == "ProtocolVersion":
            return GLib.Variant("i", 0)
        return GLib.Variant("as", self.items)

    def owner_changed(self, connection, sender, path, interface, signal, args):
        name, old, new = args
        if not new and name in self.items:
            self.items.remove(name)
            self.emit("StatusNotifierItemUnregistered", GLib.Variant("(s)", (name,)))

    def emit(self, signal, args=None):
        self.bus.emit_signal(None, WATCHER_PATH, WATCHER, signal, args)

    def set_host(self, host):
        self.host = host
        self.emit("StatusNotifierHostRegistered" if host else "StatusNotifierHostUnregistered")

    def set_host_property(self, host):
        """Announces a host change only as a property change, as some watchers do."""
        self.host = host
        self.bus.emit_signal(
            None, WATCHER_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged",
            GLib.Variant("(sa{sv}as)",
                         (WATCHER, {"IsStatusNotifierHostRegistered": GLib.Variant("b", host)},
                          [])))

    def close(self):
        self.bus.signal_unsubscribe(self.watch)
        self.bus.unregister_object(self.object)
        self.bus.close_sync(None)


class App:
    """The C++ driver, reporting one event per stdout line."""

    def __init__(self, binary):
        self.process = subprocess.Popen(
            [binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.lines = []
        self.pending = ""
        channel = GLib.IOChannel.unix_new(self.process.stdout.fileno())
        self.source = GLib.io_add_watch(
            channel, GLib.PRIORITY_DEFAULT, GLib.IOCondition.IN | GLib.IOCondition.HUP,
            self.read)

    def read(self, channel, condition):
        # Read the descriptor directly: a buffered readline() would keep later lines in
        # Python's buffer, where the descriptor watch cannot see them.
        data = os.read(self.process.stdout.fileno(), 65536)
        if not data:
            return False
        self.pending += data.decode()
        *lines, self.pending = self.pending.split("\n")
        self.lines.extend(lines)
        return True

    def expect(self, prefix, message=None, timeout=TIMEOUT):
        pump(lambda: any(line.startswith(prefix) for line in self.lines),
             message or f"expected '{prefix}' in {self.lines}", timeout)
        index = next(i for i, line in enumerate(self.lines) if line.startswith(prefix))
        line = self.lines[index]
        del self.lines[:index + 1]
        return line

    def send(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()

    def finish(self):
        self.process.stdin.close()
        check(self.process.wait(TIMEOUT) == 0, "The driver did not exit cleanly")


class Client:
    """A host talking to the item, as a panel would."""

    def __init__(self, service):
        self.bus = Gio.bus_get_sync(Gio.BusType.SESSION)
        self.service = service
        self.signals = []
        self.subscription = self.bus.signal_subscribe(
            service, None, None, None, None, Gio.DBusSignalFlags.NONE,
            lambda c, s, p, i, name, args: self.signals.append((i, name, args.unpack())))

    def call(self, path, interface, method, args=None, reply=None):
        return self.bus.call_sync(self.service, path, interface, method, args,
                                  GLib.VariantType(reply) if reply else None,
                                  Gio.DBusCallFlags.NONE, int(TIMEOUT * 1000), None).unpack()

    def error(self, path, interface, method, args=None):
        try:
            self.call(path, interface, method, args)
        except GLib.Error as error:
            return Gio.DBusError.get_remote_error(error)
        raise Failure(f"{method} did not fail")

    def properties(self):
        return self.call(ITEM_PATH, "org.freedesktop.DBus.Properties", "GetAll",
                         GLib.Variant("(s)", (ITEM,)), "(a{sv})")[0]

    def layout(self):
        return self.call(MENU_PATH, MENU, "GetLayout",
                         GLib.Variant("(iias)", (0, -1, [])), "(u(ia{sv}av))")

    def click(self, item):
        self.call(MENU_PATH, MENU, "Event",
                  GLib.Variant("(isvu)", (item, "clicked", GLib.Variant("i", 0), 0)))

    def signal(self, name, message=None):
        pump(lambda: any(s[1] == name for s in self.signals), message or f"no {name} signal")
        index = next(i for i, s in enumerate(self.signals) if s[1] == name)
        signal = self.signals[index]
        del self.signals[:index + 1]
        return signal

    def close(self):
        self.bus.signal_unsubscribe(self.subscription)


def items_by_label(layout):
    result = {}

    def visit(node):
        identifier, properties, children = node
        if "label" in properties:
            result[properties["label"]] = (identifier, properties)
        for child in children:
            visit(child)
    visit(layout)
    return result


def owner_gone(bus, name):
    return not bus.call_sync(
        "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner",
        GLib.Variant("(s)", (name,)), None, Gio.DBusCallFlags.NONE, -1, None).unpack()[0]


def test_protocol(binary):
    watcher = Watcher()
    app = App(binary)
    app.expect("STATE Registered")
    check(len(watcher.registrations) == 1, "Expected one registration")
    sender, service = watcher.registrations[0]
    check(sender == service and sender.startswith(":"),
          "The item must register its own unique name")
    client = Client(sender)

    properties = client.properties()
    check(properties["Id"] == "org.eepp.SniTest", "Id")
    check(properties["Title"] == "eepp tray test", "Title")
    check(properties["Status"] == "Active", "Status")
    check(properties["Category"] == "ApplicationStatus", "Category")
    check(properties["IconName"] == "eepp-test", "IconName")
    check(properties["Menu"] == MENU_PATH, "Menu path")
    check(properties["ItemIsMenu"] is False, "ItemIsMenu")
    check(properties["WindowId"] == 0, "WindowId")
    check(properties["ToolTip"] == ("", [], "Tool_tip", ""), "ToolTip")
    pixmaps = properties["IconPixmap"]
    check(len(pixmaps) == 1 and pixmaps[0][0] == 2 and pixmaps[0][1] == 1, "Pixmap size")
    check(bytes(pixmaps[0][2]) == bytes([255, 255, 0, 0, 128, 0, 0, 255]),
          "Pixmap must be ARGB32 in network byte order")
    title = client.call(ITEM_PATH, "org.freedesktop.DBus.Properties", "Get",
                        GLib.Variant("(ss)", (ITEM, "Title")), "(v)")[0]
    check(title == "eepp tray test", "Properties.Get")
    check(client.error(ITEM_PATH, "org.freedesktop.DBus.Properties", "Get",
                       GLib.Variant("(ss)", (ITEM, "Bogus")))
          == "org.freedesktop.DBus.Error.UnknownProperty", "Unknown property error")
    check(client.error(ITEM_PATH, "org.freedesktop.DBus.Properties", "Set",
                       GLib.Variant("(ssv)", (ITEM, "Title", GLib.Variant("s", "x"))))
          == "org.freedesktop.DBus.Error.PropertyReadOnly", "Read-only error")
    xml = client.call(ITEM_PATH, "org.freedesktop.DBus.Introspectable", "Introspect",
                      None, "(s)")[0]
    node = Gio.DBusNodeInfo.new_for_xml(xml)
    check(node.lookup_interface(ITEM) is not None, "Item introspection")

    # Interactions, with the KDE activation token extension.
    client.call(ITEM_PATH, ITEM, "ProvideXdgActivationToken", GLib.Variant("(s)", ("tok",)))
    client.call(ITEM_PATH, ITEM, "Activate", GLib.Variant("(ii)", (10, 20)))
    check(app.expect("EVENT Activate") == "EVENT Activate 10 20 0 tok", "Activate event")
    client.call(ITEM_PATH, ITEM, "SecondaryActivate", GLib.Variant("(ii)", (1, 2)))
    check(app.expect("EVENT SecondaryActivate") == "EVENT SecondaryActivate 1 2 0 -",
          "Token must be consumed once")
    client.call(ITEM_PATH, ITEM, "Scroll", GLib.Variant("(is)", (-3, "vertical")))
    check(app.expect("EVENT Scroll") == "EVENT Scroll 0 0 -3 -", "Scroll event")
    check(client.error(ITEM_PATH, ITEM, "Scroll", GLib.Variant("(i)", (1,)))
          == "org.freedesktop.DBus.Error.InvalidArgs", "Malformed Scroll")

    # The menu.
    menu_props = client.call(MENU_PATH, "org.freedesktop.DBus.Properties", "GetAll",
                             GLib.Variant("(s)", (MENU,)), "(a{sv})")[0]
    check(menu_props["Version"] == 3 and menu_props["TextDirection"] == "ltr", "Menu props")
    xml = client.call(MENU_PATH, "org.freedesktop.DBus.Introspectable", "Introspect",
                      None, "(s)")[0]
    check(Gio.DBusNodeInfo.new_for_xml(xml).lookup_interface(MENU) is not None,
          "Menu introspection")
    revision, root = client.layout()
    check(root[0] == 0 and root[1].get("children-display") == "submenu", "Menu root")
    labels = items_by_label(root)
    check("__Open" in labels, "Mnemonic markers must be escaped")
    check(labels["Check"][1].get("toggle-type") == "checkmark"
          and labels["Check"][1].get("toggle-state") == 0, "Check box properties")
    check(labels["First"][1].get("toggle-type") == "radio"
          and labels["First"][1].get("toggle-state") == 1, "Radio properties")
    check(labels["More"][1].get("children-display") == "submenu", "Submenu properties")
    check(labels["Disabled"][1].get("enabled") is False, "Disabled property")
    check("enabled" not in labels["Check"][1], "Default properties are omitted")
    separators = [child for child in root[2] if child[1].get("type") == "separator"]
    check(len(separators) == 1, "Separator")
    shallow = client.call(MENU_PATH, MENU, "GetLayout",
                          GLib.Variant("(iias)", (labels["More"][0], 0, ["label"])),
                          "(u(ia{sv}av))")[1]
    check(shallow[2] == [] and list(shallow[1].keys()) == ["label"], "Depth and filter")
    group = client.call(MENU_PATH, MENU, "GetGroupProperties",
                        GLib.Variant("(aias)", ([labels["Check"][0], 999999], ["toggle-state"])),
                        "(a(ia{sv}))")[0]
    check(group == [(labels["Check"][0], {"toggle-state": 0})], "GetGroupProperties")
    value = client.call(MENU_PATH, MENU, "GetProperty",
                        GLib.Variant("(is)", (labels["Check"][0], "enabled")), "(v)")[0]
    check(value is True, "GetProperty answers defaults")
    check(client.call(MENU_PATH, MENU, "AboutToShow", GLib.Variant("(i)", (0,)), "(b)")
          == (False,), "AboutToShow")
    check(client.error(MENU_PATH, MENU, "GetLayout", GLib.Variant("(iias)", (424242, -1, [])))
          == "org.freedesktop.DBus.Error.InvalidArgs", "Unknown parent")
    check(client.error(MENU_PATH, MENU, "GetLayout", GLib.Variant("(i)", (0,)))
          == "org.freedesktop.DBus.Error.InvalidArgs", "Malformed GetLayout")
    check(client.error(MENU_PATH, MENU, "Event",
                       GLib.Variant("(isvu)", (424242, "clicked", GLib.Variant("i", 0), 0)))
          == "org.freedesktop.DBus.Error.InvalidArgs", "Unknown item event")

    # Clicks run callbacks on the application's main thread and update the menu.
    client.click(labels["Check"][0])
    check(app.expect("ACTION") == "ACTION Check 1", "Check box click")
    updated = client.signal("ItemsPropertiesUpdated")[2]
    check((labels["Check"][0], {"label": "Check", "toggle-type": "checkmark",
                                "toggle-state": 1}) in updated[0], "Property update")
    client.click(labels["Second"][0])
    check(app.expect("ACTION") == "ACTION Second", "Radio click")
    updated = dict(client.signal("ItemsPropertiesUpdated")[2][0])
    check(updated[labels["First"][0]]["toggle-state"] == 0
          and updated[labels["Second"][0]]["toggle-state"] == 1, "Radio update")
    # Disabled items, opened events and submenus never act.
    client.click(labels["Disabled"][0])
    client.click(labels["More"][0])
    client.call(MENU_PATH, MENU, "Event",
                GLib.Variant("(isvu)", (labels["__Open"][0], "opened", GLib.Variant("i", 0), 0)))
    errors = client.call(MENU_PATH, MENU, "EventGroup", GLib.Variant(
        "(a(isvu))", ([(labels["__Open"][0], "clicked", GLib.Variant("i", 0), 0),
                       (424242, "clicked", GLib.Variant("i", 0), 0)],)), "(ai)")[0]
    check(errors == [424242], "EventGroup errors")
    check(app.expect("ACTION") == "ACTION Open", "Only the Open click acts")

    client.click(labels["Rename"][0])
    check(app.expect("ACTION") == "ACTION Rename", "Rename click")
    client.signal("NewTitle")
    check(client.properties()["Title"] == "Renamed", "Title update")

    client.click(labels["Grow"][0])
    check(app.expect("ACTION") == "ACTION Grow", "Grow click")
    new_revision, parent = client.signal("LayoutUpdated")[2]
    check(new_revision > revision and parent == 0, "Layout revision")
    revision, root = client.layout()
    grown = items_by_label(root)
    check(revision == new_revision and "Added" in grown, "Grown layout")
    check(grown["Added"][0] not in [item[0] for item in labels.values()],
          "A new item gets a new ID")

    # A restarted watcher gets the item again; a host-less watcher makes it unavailable. The
    # registration ends with the old watcher: its connection closes, since that watcher may
    # live on and keep listing it.
    watcher.close()
    app.expect("STATE Unavailable")
    pump(lambda: owner_gone(client.bus, sender), "The item kept the old watcher's connection")
    client.close()
    watcher = Watcher(host=False)
    # Without a host, the item does not register: an XEmbed tray may present the icon meanwhile.
    deadline = time.monotonic() + 0.5
    pump(lambda: time.monotonic() > deadline, "")
    check(not watcher.registrations, "Registered with a watcher without host")
    watcher.set_host(True)
    pump(lambda: watcher.registrations, "No registration once a host exists")
    sender = watcher.registrations[0][0]
    app.expect("STATE Registered")
    client = Client(sender)
    revision, root = client.layout()
    grown = items_by_label(root)

    # Hiding closes the item's connection, which every watcher observes.
    client.click(grown["Hide"][0])
    app.expect("STATE Hidden")
    pump(lambda: not watcher.items, "Hidden item still registered")
    check(owner_gone(client.bus, sender), "Hidden item kept its connection")
    app.send("show")
    app.expect("STATE Registered")
    check(len(watcher.items) == 1 and watcher.items[0] != sender,
          "Shown item registers a new connection")
    client.close()

    # A host loss announced only as a property change withdraws the registration, which a
    # returning host would otherwise show next to another protocol's icon.
    watcher.set_host_property(False)
    app.expect("STATE Unavailable", "A host loss announced as a property change")
    pump(lambda: not watcher.items, "An item stayed registered without a host")
    watcher.set_host_property(True)
    app.expect("STATE Registered")
    check(len(watcher.items) == 1, "Registered again once the host returned")

    app.send("quit")
    app.expect("EXIT")
    app.finish()
    pump(lambda: not watcher.items, "Exited item still registered")
    watcher.close()


def test_late_watcher(binary):
    app = App(binary)
    line = app.expect("STATE Unavailable")
    check("watcher" in line, "Expected a missing-watcher diagnostic: " + line)
    watcher = Watcher()
    app.expect("STATE Registered")
    check(len(watcher.items) == 1, "Late watcher registration")
    app.send("quit")
    app.expect("EXIT")
    app.finish()
    watcher.close()


class Bus:
    """A session bus of this test's own, at a fixed address, so it can restart."""

    def __init__(self, directory):
        self.address = "unix:path=" + os.path.join(directory, "bus")
        self.process = None

    def start(self):
        self.process = subprocess.Popen(
            ["dbus-daemon", "--session", "--nofork", "--nopidfile", "--address=" + self.address,
             "--print-address"], stdout=subprocess.PIPE, text=True)
        self.process.stdout.readline()

    def stop(self):
        self.process.terminate()
        self.process.wait(TIMEOUT)


def test_bus_restart(binary):
    directory = tempfile.mkdtemp()
    previous = os.environ["DBUS_SESSION_BUS_ADDRESS"]
    bus = Bus(directory)
    try:
        bus.start()
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = bus.address
        watcher = Watcher()
        app = App(binary)
        app.expect("STATE Registered")
        # The session bus goes away and comes back: the item connects and registers again.
        bus.stop()
        app.expect("STATE Unavailable", "A lost bus makes the icon unavailable")
        bus.start()
        watcher = Watcher()
        app.expect("STATE Registered", "The item reconnects to a restarted bus")
        check(len(watcher.items) == 1, "Registration after the restart")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
        watcher.close()
    finally:
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = previous
        if bus.process and bus.process.poll() is None:
            bus.stop()
        shutil.rmtree(directory, ignore_errors=True)


def threads(app):
    return len(os.listdir(f"/proc/{app.process.pid}/task"))


def test_late_bus(binary):
    """The session bus starts after the icon is shown."""
    directory = tempfile.mkdtemp()
    previous = os.environ["DBUS_SESSION_BUS_ADDRESS"]
    bus = Bus(directory)
    try:
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = bus.address
        app = App(binary)
        app.expect("STATE Unavailable", "No bus yet")
        bus.start()
        watcher = Watcher()
        app.expect("STATE Registered", "The item connects to a bus that started later")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
        watcher.close()
    finally:
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = previous
        if bus.process and bus.process.poll() is None:
            bus.stop()
        shutil.rmtree(directory, ignore_errors=True)


def test_stalled_bus(binary):
    """Hiding never waits for a bus that stopped answering during the connection handshake."""
    directory = tempfile.mkdtemp()
    previous = os.environ["DBUS_SESSION_BUS_ADDRESS"]
    bus = Bus(directory)
    try:
        bus.start()
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = bus.address
        app = App(binary)
        app.expect("STATE Unavailable", "No watcher")
        app.send("hide")
        app.expect("STATE Hidden")
        bus.process.send_signal(signal.SIGSTOP)
        baseline = threads(app)
        for cycle in range(3):
            app.send("show")
            app.expect("STATE Registering")
            started = time.monotonic()
            app.send("hide")
            app.expect("STATE Hidden", f"Hiding waited for a stalled bus (cycle {cycle})", 3.0)
            check(time.monotonic() - started < 2.5, "Hiding took too long")
        # One worker at most stays behind in the handshake; the others ended.
        check(threads(app) <= baseline + 1,
              f"Workers piled up: {threads(app)} threads, {baseline} before")
        bus.process.send_signal(signal.SIGCONT)
        watcher = Watcher()
        app.send("show")
        app.expect("STATE Registered", "Registered once the bus answers again")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
        watcher.close()
    finally:
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = previous
        if bus.process and bus.process.poll() is None:
            bus.process.send_signal(signal.SIGCONT)
            bus.stop()
        shutil.rmtree(directory, ignore_errors=True)


def main():
    binary = sys.argv[1]
    test_protocol(binary)
    test_late_watcher(binary)
    test_bus_restart(binary)
    test_late_bus(binary)
    test_stalled_bus(binary)
    print("StatusNotifierItem checks passed")


if __name__ == "__main__":
    try:
        main()
    except Failure as failure:
        print(failure, file=sys.stderr)
        sys.exit(1)
