#!/usr/bin/env python3
"""Drive eeclip on private Xvfb displays with a private profile and synthetic text."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import importlib.util
import json
import os
import random
import re
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import zlib

# The tests are part of the source tree: leave no bytecode in it.
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("x11", Path(__file__).with_name("run-x11.py"))
x11 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(x11)


# Owns CLIPBOARD with the formats of a file.
OWNER = """
import json, sys
import gi
gi.require_version("Gdk", "3.0")
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, Gtk
formats = {name: bytes.fromhex(data) for name, data in json.load(open(sys.argv[1])).items()}
window = Gtk.Invisible()
for name in formats:
    Gtk.selection_add_target(window, Gdk.SELECTION_CLIPBOARD, Gdk.Atom.intern(name, False), 0)
def serve(widget, selection, info, time):
    target = selection.get_target()
    selection.set(target, 8, formats[target.name()])
window.connect("selection-get", serve)
window.connect("selection-clear-event", lambda *_: Gtk.main_quit())
assert Gtk.selection_owner_set(window, Gdk.SELECTION_CLIPBOARD, 0)
print("ready", flush=True)
Gtk.main()
"""


def png(width, height, pixel):
    """An image with noise, so that it does not compress."""
    def chunk(name, data):
        return (struct.pack(">I", len(data)) + name + data +
                struct.pack(">I", zlib.crc32(name + data)))

    noise = random.Random(pixel)
    rows = b"".join(b"\0" + noise.randbytes(width * 3) for _ in range(height))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows, 1)) + chunk(b"IEND", b""))


class Session:
    """A display, a user profile and the processes that run in them."""

    def __init__(self, scope, binaries, profile, tray=True):
        self.scope = scope
        self.binaries = binaries
        self.config = profile / "config"
        self.history_file = profile / "data/eeclip/history.json"
        self.display, _ = x11.isolated_display(scope)
        self.env = dict(
            os.environ,
            DISPLAY=self.display,
            HOME=str(profile),
            XDG_CONFIG_HOME=str(profile / "config"),
            XDG_DATA_HOME=str(profile / "data"),
            XDG_RUNTIME_DIR=str(profile / "run"),
            EEPP_CLIPBOARD_PROBE="isolated",
            LC_ALL="C.UTF-8",  # The checks look for English window titles.
        )
        for name in ("LANGUAGE", "WAYLAND_DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "XDG_SESSION_ID"):
            self.env.pop(name, None)
        self.start("openbox")
        if tray:
            self.start("stalonetray")

    def start(self, *command):
        return x11.Process(self.scope, command, self.env)

    def run(self, *command, **options):
        return subprocess.run(command, env=self.env, timeout=10, **options)

    def eeclip(self, *options):
        return self.start(str(self.binaries / "eeclip"), *options)

    def command(self, option):
        return self.run(str(self.binaries / "eeclip"), option).returncode

    def fixture(self, mode):
        process = self.start(str(self.binaries / "eepp-clipboard-x11-fixture"), mode)
        process.expect("ready")
        return process

    def copy(self, text, selection="clipboard"):
        self.run("xclip", "-selection", selection, input=text.encode(), check=True,
                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def paste(self, selection="clipboard"):
        return self.run("xclip", "-o", "-selection", selection, stdout=subprocess.PIPE,
                        stderr=subprocess.DEVNULL).stdout.decode()

    def key(self, *keys):
        self.run("xdotool", "key", *keys, check=True)

    def windows(self, name):
        """The geometry of the visible windows with this name."""
        found = self.run("xdotool", "search", "--onlyvisible", "--name", f"^{name}$",
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout.split()
        geometries = []
        for window in found:
            lines = self.run("xdotool", "getwindowgeometry", "--shell", window,
                             stdout=subprocess.PIPE).stdout.decode().splitlines()
            if lines:
                geometries.append({key: int(value) for key, value in
                                   (line.split("=") for line in lines)})
        return geometries

    def visible(self):
        # The tray icon has the same name.
        return any(window["WIDTH"] > 100 for window in self.windows("eeclip"))

    def menu(self):
        return max(self.windows("eeclip"), key=lambda window: window["WIDTH"])

    def click(self, x, y):
        self.run("xdotool", "mousemove", str(x), str(y), "click", "1", check=True)

    def click_tray(self):
        tray = self.windows("stalonetray")[0]
        self.click(tray["X"] + 12, tray["Y"] + 12)

    def entries(self):
        try:
            data = json.loads(self.history_file.read_text(encoding="utf-8"))
        except FileNotFoundError:
            return None
        return [("*" if entry["pinned"] else "") +
                (entry["text"] if entry["kind"] == "text" else f'[{entry["kind"]}]' + entry["text"])
                for entry in data["entries"]]

    def saved_data(self):
        return sorted(path.stat().st_size for path in (self.history_file.parent / "history").glob("*"))

    def offer(self, formats):
        """Copies several formats at once."""
        file = self.config.parent / "formats.json"
        file.write_text(json.dumps({name: data.hex() for name, data in formats.items()}))
        process = self.start(sys.executable, "-c", OWNER, str(file))
        process.expect("ready")
        return process

    def paste_format(self, name):
        return self.run("xclip", "-o", "-selection", "clipboard", "-t", name,
                        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL).stdout

    def expect_entries(self, expected, label):
        wait_for(lambda: self.entries() == expected, label)


def wait_for(predicate, label, timeout=6):
    deadline = time.monotonic() + timeout
    while not predicate():
        if time.monotonic() >= deadline:
            raise RuntimeError(f"Failed: {label}")
        time.sleep(0.05)
    print(f"ok: {label}", flush=True)


def check(condition, label):
    if not condition:
        raise RuntimeError(f"Failed: {label}")
    print(f"ok: {label}", flush=True)


def quits(app, session, label="quit command"):
    check(session.command("--quit") == 0, label)
    wait_for(lambda: app.proc.poll() is not None, "process ends")
    check(app.proc.returncode == 0, "clean exit")


def capture_and_restore(session):
    session.copy("copied before the start")
    app = session.eeclip()
    session.expect_entries(["copied before the start"], "initial clipboard captured")
    time.sleep(2)
    check(not session.visible(), "with a tray, the start opens nothing")
    check(session.command("--show") == 0, "show command reaches the instance")
    wait_for(session.visible, "show command opens the menu")
    menu = session.menu()
    check(abs(2 * menu["X"] + menu["WIDTH"] - 800) <= 2 and menu["WIDTH"] > 500,
          "without a click the menu is centered and larger")
    # A copy that is replaced before it is read cannot be captured.
    session.copy("ñandú 漢字\nsecond line")
    session.expect_entries(["ñandú 漢字\nsecond line", "copied before the start"],
                           "multiline text captured")
    session.copy("three")
    session.expect_entries(["three", "ñandú 漢字\nsecond line", "copied before the start"],
                           "copies captured in order")
    check(session.history_file.stat().st_mode & 0o777 == 0o600, "history file is private")
    session.copy("copied before the start")
    session.expect_entries(["copied before the start", "three", "ñandú 漢字\nsecond line"],
                           "duplicate moves to the top")

    session.run("xdotool", "type", "THREE", check=True)
    time.sleep(0.3)
    session.key("Return")
    wait_for(lambda: session.paste() == "three", "search and Enter restore an entry")
    wait_for(lambda: not session.visible(), "menu closes after restoring")
    session.expect_entries(["three", "copied before the start", "ñandú 漢字\nsecond line"],
                           "restored entry is not captured twice")

    session.key("ctrl+alt+v")
    wait_for(session.visible, "global shortcut opens the menu")
    time.sleep(0.3)
    session.key("Down", "Down", "ctrl+p")
    session.expect_entries(["*ñandú 漢字\nsecond line", "three", "copied before the start"],
                           "entry pinned")
    session.key("Down", "shift+Delete")
    session.expect_entries(["*ñandú 漢字\nsecond line", "copied before the start"],
                           "entry removed")
    session.key("ctrl+alt+v")
    wait_for(lambda: not session.visible(), "global shortcut closes the menu")
    check(session.command("--toggle") == 0, "second launch reaches the first")
    wait_for(session.visible, "toggle command opens the menu")
    session.key("Escape")
    wait_for(lambda: not session.visible(), "Escape closes the menu")
    return app


def tray_menu(session):
    entries = session.entries()
    for number in range(30):
        session.copy(f"menu entry {number}")
        wait_for(lambda: len(session.entries()) and f"menu entry {number}" in session.entries(),
                 f"menu entry {number} captured")
    session.click_tray()
    wait_for(session.visible, "tray click opens the menu")
    time.sleep(0.5)
    menu = session.menu()
    check(menu["Y"] >= 0 and menu["Y"] + menu["HEIGHT"] <= 600, "the menu fits the display")
    # The first row is the pinned entry; the menu shows fewer rows than there are entries.
    session.key(*["Down"] * 28)
    session.key("Return")
    wait_for(lambda: session.paste() == "menu entry 2", "the menu scrolls to older entries")
    wait_for(lambda: not session.visible(), "menu closes")
    wait_for(lambda: session.entries()[:2] == [entries[0], "menu entry 2"],
             "restored entry moves below the pinned one")
    session.click_tray()
    wait_for(session.visible, "menu opens again")
    time.sleep(0.5)
    session.run("xdotool", "type", "ENTRY 17", check=True)
    time.sleep(0.3)
    session.key("Return")
    wait_for(lambda: session.paste() == "menu entry 17", "typing filters the menu")
    session.click_tray()
    wait_for(session.visible, "menu opens with an empty search")
    time.sleep(0.5)
    session.click_tray()
    wait_for(lambda: not session.visible(), "second tray click closes the menu")


def preferences(session):
    name = "eeclip Preferences"
    check(session.command("--preferences") == 0, "preferences command")
    wait_for(lambda: session.windows(name), "preferences open in their own window")
    time.sleep(0.5)
    window = session.windows(name)[0]
    check(not session.visible(), "the menu stays closed")
    check(window["WIDTH"] < 500 and 200 < window["HEIGHT"] < 560, "the window fits its form")
    check(window["Y"] > 0 and window["Y"] + window["HEIGHT"] <= 600, "the window is on screen")
    session.run("xdotool", "windowmove", str(window["WINDOW"]), "120", "90", check=True)
    time.sleep(0.3)
    moved = session.windows(name)[0]
    session.key("Escape")
    wait_for(lambda: not session.windows(name), "Escape closes the preferences")
    session.command("--preferences")
    wait_for(lambda: session.windows(name), "preferences open again")
    time.sleep(0.3)
    check(session.windows(name)[0] == moved, "the same window opens where it was left")


def interface_settings(session):
    """Runs with the preferences open, and closes both windows."""
    name = "Interface Settings"
    parent = session.windows("eeclip Preferences")[0]
    session.click(parent["X"] + 60, parent["Y"] + parent["HEIGHT"] - 24)
    wait_for(lambda: session.windows(name), "interface settings open in their own window")
    time.sleep(0.5)
    window = session.windows(name)[0]
    # The first choice of the theme page is the color scheme: System, Light, Dark.
    session.click(window["X"] + window["WIDTH"] - 120, window["Y"] + 95)
    time.sleep(0.3)
    session.key("Down", "Return")
    config = session.config / "eeclip/eeclip.ini"
    wait_for(lambda: "color_scheme=light" in config.read_text(), "the color scheme is saved")
    session.key("Escape")
    wait_for(lambda: not session.windows(name), "Escape closes the interface settings")
    session.run("xdotool", "windowactivate", "--sync", str(parent["WINDOW"]), check=True)
    session.key("Escape")
    wait_for(lambda: not session.windows("eeclip Preferences"), "the preferences close")


def stays_in_place(session):
    """No window moves once it is on screen."""
    events = session.start("stdbuf", "-oL", "xev", "-root", "-event", "substructure")
    time.sleep(0.5)
    for option, visible in (("--preferences", lambda: session.windows("eeclip Preferences")),
                            ("--show", session.visible)) * 2:
        session.command(option)
        wait_for(visible, f"{option} opens a window")
        time.sleep(0.3)
        session.key("Escape")
        wait_for(lambda: not visible(), f"{option} window closes")
    events.proc.terminate()
    events.proc.wait()
    position, mapped, shown = {}, set(), 0
    for event in re.split(r"\n\n", events.output()):
        kind = re.search(r"(\w+)Notify event", event)
        window = re.search(r"window (0x\w+)", event)
        if not kind or not window:
            continue
        window = window[1]
        if kind[1] == "Configure":
            place = re.search(r"\((-?\d+,-?\d+)\)", event)[1]
            if window in mapped and position.get(window, place) != place:
                raise RuntimeError(f"Failed: a visible window moved from {position[window]} to {place}")
            position[window] = place
        elif kind[1] == "Map":
            mapped.add(window)
            shown += 1
        elif kind[1] in ("Unmap", "Destroy"):
            mapped.discard(window)
    check(shown >= 4, "windows appear in their final position")


def privacy(session):
    before = session.entries()
    secret = session.fixture("text")
    session.fixture("primary-text")
    time.sleep(1)
    check("text request" not in secret.output(), "secret text is never requested")
    session.copy("x" * (4 * 1024 * 1024 + 1))
    time.sleep(1)
    check(session.entries() == before, "secret, selected and oversized text is not captured")
    stalled = session.fixture("stall")
    time.sleep(1.5)
    session.copy("after a stalled owner")
    session.expect_entries([before[0], "after a stalled owner", *before[1:]],
                           "capture continues after a stalled owner")
    check(stalled.proc.poll() in (None, 0), "stalled owner undisturbed")


def restore(session, *keys):
    """Opens the menu, with the first entry selected, and uses its keys."""
    session.command("--show")
    wait_for(session.visible, "menu opens")
    time.sleep(0.3)
    session.key(*keys)
    wait_for(lambda: not session.visible(), "menu closes")


def rich_content(session):
    session.copy("first")
    session.expect_entries(["first"], "text captured")
    # Larger than what a single request can carry.
    image = png(1400, 1000, 1)
    session.offer({"image/png": image, "text/html": b"<img src='x'>"})
    session.expect_entries(["[image]", "first"], "image captured")
    check(session.saved_data() == [len(image)], "image saved")
    session.copy("something else")
    session.expect_entries(["something else", "[image]", "first"], "text after the image")
    restore(session, "Down", "Return")
    wait_for(lambda: session.paste_format("image/png") == image, "image restored")
    session.expect_entries(["[image]", "something else", "first"], "image moves to the top")

    html = "<b>styled ñ</b>".encode()
    session.offer({"UTF8_STRING": "styled ñ".encode(), "text/html": html, "image/png": image})
    session.expect_entries(["styled ñ", "[image]", "something else", "first"],
                           "styled text captured as text")
    session.copy("something else")
    session.expect_entries(["something else", "styled ñ", "[image]", "first"],
                           "text after the style")
    restore(session, "Down", "Return")
    wait_for(lambda: session.paste_format("text/html") == html and session.paste() == "styled ñ",
             "style restored")
    restore(session, "shift+Return")
    wait_for(lambda: session.paste_format("text/html") == b"" and session.paste() == "styled ñ",
             "text restored without its style")

    uris = b"file:///tmp/eepp%20synthetic\r\nfile:///tmp/other\r\n"
    session.offer({"text/uri-list": uris, "UTF8_STRING": b"/tmp/eepp synthetic\n/tmp/other",
                   "x-special/gnome-copied-files": b"cut\nfile:///tmp/eepp%20synthetic",
                   "application/x-kde-cutselection": b"1"})
    files = "[files]/tmp/eepp synthetic\n/tmp/other"
    session.expect_entries([files, "styled ñ", "something else", "[image]", "first"],
                           "files captured")
    session.copy("something else")
    session.expect_entries(["something else", files, "styled ñ", "[image]", "first"],
                           "text after the files")
    restore(session, "Down", "Return")
    wait_for(lambda: session.paste_format("text/uri-list") == uris, "files restored")
    check(session.paste_format("x-special/gnome-copied-files") ==
          b"copy\nfile:///tmp/eepp%20synthetic\nfile:///tmp/other" and
          session.paste_format("application/x-kde-cutselection") == b"",
          "a cut is restored as a copy")

    session.offer({"image/png": b"not an image"})
    session.offer({"UTF8_STRING": b"token", "org.nspasteboard.ConcealedType": b""})
    session.offer({"image/png": image, "x-kde-passwordManagerHint": b"secret"})
    time.sleep(1.6)
    check(session.entries()[0] == files, "damaged and concealed content is not captured")
    restore(session, "shift+Delete", "Down", "Down", "shift+Delete", "Escape")
    session.expect_entries(["something else", "styled ñ", "first"], "entries removed")
    wait_for(lambda: session.saved_data() == [len(html)], "their data is deleted")


def keep_contents(session):
    """The clipboard survives the application that filled it."""
    script = str(Path(__file__).with_name("quittingapp.py"))
    env = dict(NO_AT_BRIDGE="1", GDK_BACKEND="x11")
    session.env.update(env)
    session.run(sys.executable, script, "gtk", check=True, stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL)
    check(session.paste() == "eepp synthetic clipboard", "a quitting application hands its copy over")


def persistence(session, app):
    entries = session.entries()
    session.copy("just before quitting")
    time.sleep(0.2)
    app.proc.send_signal(signal.SIGTERM)
    wait_for(lambda: app.proc.poll() is not None, "SIGTERM ends the process")
    session.expect_entries([entries[0], "just before quitting", *entries[1:]],
                           "last copy saved on exit")
    session.run("xclip", "-selection", "clipboard", "/dev/null")
    app = session.eeclip("--tray")
    time.sleep(2.5)
    check(not session.visible(), "--tray starts hidden")
    check(session.command("--show") == 0, "show command")
    wait_for(session.visible, "show command opens the menu again")
    time.sleep(0.3)
    session.key("Return")
    wait_for(lambda: session.paste() == entries[0].lstrip("*"), "saved entry restored")
    return app


def encrypted_history(args):
    """The password, from the preferences, the menu and the start."""
    with ExitStack() as scope:
        profile, session = saving_session(scope, args)
        directory = session.history_file.parent
        config = session.config / "eeclip/eeclip.ini"
        encrypted = directory / "history.encrypted"
        dialog, settings = "eeclip Password", "eeclip Preferences"

        def answer(*passwords):
            wait_for(lambda: session.windows(dialog), "the password dialog opens")
            time.sleep(0.5)
            for password in passwords:
                session.run("xdotool", "type", password, check=True)
                time.sleep(0.2)
                session.key("Return")

        def accepted(label):
            wait_for(lambda: not session.windows(dialog), label)

        def choose(option):
            """Moves the choice of the preferences with the keyboard."""
            session.command("--preferences")
            wait_for(lambda: session.windows(settings), "preferences open")
            time.sleep(0.5)
            window = session.windows(settings)[0]
            session.click(window["X"] + window["WIDTH"] - 60, window["Y"] + 22)
            time.sleep(0.3)
            session.key(option, "Return")

        def close_preferences():
            session.run("xdotool", "windowactivate", "--sync",
                        str(session.windows(settings)[0]["WINDOW"]), check=True)
            session.key("Escape")
            wait_for(lambda: not session.windows(settings), "preferences close")

        def files():
            return b"".join(path.read_bytes() for path in directory.rglob("*") if path.is_file())

        def restored(text, *keys):
            restore(session, *keys, "Return")
            wait_for(lambda: session.paste() == text, f"{text} restored")

        app = session.eeclip()
        session.copy("synthetic before")
        session.expect_entries(["synthetic before"], "saved without encryption")
        choose("Up")
        answer("first pass", "another pass")
        time.sleep(0.5)
        check(session.windows(dialog) and session.history_file.exists(),
              "different passwords are refused")
        session.key("Escape")
        accepted("Escape cancels the password")
        close_preferences()
        choose("Up")
        answer("first pass", "first pass")
        accepted("the password is accepted")
        check(encrypted.stat().st_mode & 0o777 == 0o600 and not session.history_file.exists(),
              "the encrypted history replaces the other one")
        close_preferences()
        before = encrypted.stat().st_mtime_ns
        session.copy("synthetic after")
        wait_for(lambda: encrypted.stat().st_mtime_ns != before, "new copies are saved")
        check(b"synthetic" not in files(), "no file has the text")
        quits(app, session)
        check("encrypt=1" in config.read_text() or "encrypt=true" in config.read_text(),
              "the choice is saved")

        # The menu unlocks it.
        saved = encrypted.read_bytes()
        session.copy("while locked")
        app = session.eeclip()
        time.sleep(2)
        check(not session.windows(dialog), "the start asks for nothing by default")
        session.command("--show")
        wait_for(session.visible, "menu opens")
        time.sleep(0.5)
        menu = session.menu()
        session.click(menu["X"] + menu["WIDTH"] // 2, menu["Y"] + menu["HEIGHT"] - 58)
        answer("not the pass")
        time.sleep(1.5)
        check(session.windows(dialog), "a wrong password is refused")
        check(encrypted.read_bytes() == saved, "nothing is saved while locked")
        answer("first pass")
        accepted("the right password is accepted")
        wait_for(lambda: encrypted.read_bytes() != saved, "both histories are saved")
        restored("synthetic after", "Down")
        quits(app, session)

        # The start asks for it.
        config.write_text(re.sub("unlock_at_start=.*", "unlock_at_start=1", config.read_text()))
        app = session.eeclip("--tray")
        answer("first pass")
        accepted("the password loads the history at the start")
        restored("while locked", "Down")

        choose("Down")
        wait_for(lambda: session.windows("Save Unencrypted"), "leaving the encryption is confirmed")
        time.sleep(0.4)
        session.key("Escape")
        wait_for(lambda: not session.windows("Save Unencrypted"), "Escape cancels")
        check(not session.history_file.exists(), "the history stays encrypted")
        close_preferences()
        choose("Down")
        wait_for(lambda: session.windows("Save Unencrypted"), "the question opens again")
        time.sleep(0.4)
        session.key("Return")
        session.expect_entries(["while locked", "synthetic after", "synthetic before"],
                               "the history is saved without encryption")
        check(not encrypted.exists(), "the encrypted file is deleted")
        close_preferences()
        choose("Up")
        answer("second pass", "second pass")
        accepted("a new password is accepted")
        close_preferences()
        quits(app, session)

        # A forgotten password.
        app = session.eeclip("--tray")
        wait_for(lambda: session.windows(dialog), "the start asks again")
        time.sleep(0.5)
        window = session.windows(dialog)[0]
        session.click(window["X"] + 40, window["Y"] + window["HEIGHT"] - 24)
        title = "Delete the Saved History"
        wait_for(lambda: session.windows(title), "deleting is confirmed")
        time.sleep(0.4)
        session.key("Return")
        wait_for(lambda: not encrypted.exists(), "the encrypted history is deleted")
        accepted("the password is not needed any more")
        check(not session.saved_data(), "its data is deleted")
        quits(app, session)
        check(not session.history_file.exists() and not encrypted.exists(), "nothing is saved")


def nothing_saved_by_default(args):
    with ExitStack() as scope:
        profile = Path(scope.enter_context(tempfile.TemporaryDirectory(prefix="eeclip-")))
        (profile / "run").mkdir(mode=0o700)
        session = Session(scope, args.bin.resolve(), profile, tray=False)
        app = session.eeclip()
        wait_for(session.visible, "a new profile opens the menu")
        session.copy("only in memory")
        time.sleep(1.6)
        quits(app, session)
        check((profile / "config/eeclip/eeclip.ini").exists(), "preferences written")
        check(not session.history_file.exists(), "the history is not saved by default")


def idle(pid, seconds):
    time.sleep(2)
    x11.sample_idle("eeclip hidden", pid, seconds)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    root = Path(__file__).resolve().parents[3]
    parser.add_argument("--bin", type=Path, default=root / "bin")
    parser.add_argument("--idle-seconds", type=int, default=0)
    args = parser.parse_args()
    missing = [tool for tool in ("Xvfb", "xclip", "xdotool", "openbox", "stalonetray", "xev")
               if not shutil.which(tool)]
    if missing:
        parser.error("missing tools: " + ", ".join(missing))

    parts = [text_history, encrypted_history, nothing_saved_by_default]
    if importlib.util.find_spec("gi"):
        parts.append(rich_history)
    else:
        print("skipped: rich content needs GTK 3 for Python")
    # Each part has its own display and profile.
    with ThreadPoolExecutor() as pool:
        for part in [pool.submit(part, args) for part in parts]:
            part.result()
    print("eeclip: all checks passed")


def saving_session(scope, args, options=""):
    """A session that saves the history, which is off by default, to read what is captured."""
    profile = Path(scope.enter_context(tempfile.TemporaryDirectory(prefix="eeclip-")))
    (profile / "run").mkdir(mode=0o700)
    (profile / "config/eeclip").mkdir(parents=True)
    (profile / "config/eeclip/eeclip.ini").write_text("[history]\nsave=1\n" + options)
    return profile, Session(scope, args.bin.resolve(), profile)


def rich_history(args):
    with ExitStack() as scope:
        _, session = saving_session(scope, args, "[desktop]\nkeep_contents=1\n")
        app = session.eeclip()
        rich_content(session)
        keep_contents(session)
        quits(app, session)


def text_history(args):
    with ExitStack() as scope:
        profile, session = saving_session(scope, args)
        app = capture_and_restore(session)
        tray_menu(session)
        preferences(session)
        interface_settings(session)
        stays_in_place(session)
        privacy(session)
        app = persistence(session, app)
        if args.idle_seconds:
            idle(app.proc.pid, args.idle_seconds)

        saved = session.entries()
        with ExitStack() as other_scope:
            other = Session(other_scope, args.bin.resolve(), profile, tray=False)
            second = other.eeclip()
            wait_for(other.visible, "without a tray, another instance opens the menu")
            other.copy("from the other display")
            time.sleep(1.6)
            check(session.entries() == saved, "it leaves the shared history file alone")
            quits(second, other)
        quits(app, session)
        check(session.command("--quit") == 1, "quit command without an instance")


if __name__ == "__main__":
    main()
