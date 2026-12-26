"""XEmbed backend checks against a real X11 tray on a private X server.

Usage: python3 src/tests/systray/xembed_host.py bin/eepp-systray-tests
Requires Xvfb, stalonetray and python-xlib. Run it on a private session bus without a
StatusNotifierItem watcher (dbus-run-session), so the icon docks through XEmbed. Each check runs
on a fresh X server, at 24 and 16 bits per pixel; python-xlib reads the pixels back
independently of the backend.
"""

import os
import signal
import subprocess
import sys
import threading
import time

from Xlib import X, Xatom, display as xdisplay
from Xlib.error import XError

TIMEOUT = 5.0
ICON_CLASS = b"org.eepp.SniTest"
BACKGROUND = (0, 255, 0)


class Failure(Exception):
    pass


def check(condition, message):
    if not condition:
        raise Failure(message)


def wait(predicate, message, timeout=TIMEOUT):
    deadline = time.monotonic() + timeout
    while True:
        result = predicate()
        if result:
            return result
        check(time.monotonic() < deadline, "Timed out: " + message)
        time.sleep(0.02)


class App:
    """The C++ driver, reporting one event per stdout line."""

    def __init__(self, binary, env):
        self.process = subprocess.Popen(
            [binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1,
            env=env)
        self.lines = []
        self.lock = threading.Lock()
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.process.stdout:
            with self.lock:
                self.lines.append(line.rstrip("\n"))

    def expect(self, prefix, message=None, timeout=TIMEOUT):
        def find():
            with self.lock:
                for index, line in enumerate(self.lines):
                    if line.startswith(prefix):
                        del self.lines[:index + 1]
                        return line
            return None
        return wait(find, message or f"expected '{prefix}' in {self.lines}", timeout)

    def send(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()

    def finish(self):
        self.process.stdin.close()
        check(self.process.wait(TIMEOUT) == 0, "The driver did not exit cleanly")

    def kill(self):
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()


class Server:
    """Xvfb with stalonetray, on a display of their own."""

    def __init__(self, number, depth):
        self.name = f":{number}"
        socket = f"/tmp/.X11-unix/X{number}"
        self.tray = None
        self.xvfb = subprocess.Popen(
            ["Xvfb", self.name, "-screen", "0", f"320x240x{depth}", "-nolisten", "tcp"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            wait(lambda: os.path.exists(socket), "Xvfb did not start")
            self.display = wait(self.open, "Could not open the display")
            self.tray = subprocess.Popen(
                ["stalonetray", "-display", self.name, "-bg", "#%02x%02x%02x" % BACKGROUND,
                 "--icon-size", "24", "--geometry", "1x1+0+0"],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            selection = self.display.intern_atom("_NET_SYSTEM_TRAY_S0")
            wait(lambda: self.display.get_selection_owner(selection) != X.NONE,
                 "stalonetray did not take the tray selection")
        except BaseException:
            self.stop()
            raise

    def open(self):
        try:
            return xdisplay.Display(self.name)
        except Exception:
            return None

    def icons(self):
        """Mapped icon windows of the driver, wherever the tray put them."""
        found = []

        def visit(window):
            try:
                wm_class = window.get_full_property(Xatom.WM_CLASS, Xatom.STRING)
                attributes = window.get_attributes()
                children = window.query_tree().children
            except XError:
                return
            if wm_class and wm_class.value.startswith(ICON_CLASS) and \
                    attributes.map_state == X.IsViewable:
                found.append(window)
            for child in children:
                visit(child)
        visit(self.display.screen().root)
        return found

    def pixels(self, window):
        """The window's pixels as (r, g, b) rows, decoded with the server's own format."""
        geometry = window.get_geometry()
        width, height = geometry.width, geometry.height
        image = window.get_image(0, 0, width, height, X.ZPixmap, 0xffffffff)
        info = self.display.display.info
        format = next(f for f in info.pixmap_formats if f.depth == image.depth)
        screen = self.display.screen()
        visual = next(v for d in screen.allowed_depths for v in d.visuals
                      if v.visual_id == screen.root_visual)
        masks = (visual.red_mask, visual.green_mask, visual.blue_mask)
        size = format.bits_per_pixel // 8
        stride = (width * format.bits_per_pixel + format.scanline_pad - 1) \
            // format.scanline_pad * format.scanline_pad // 8
        order = "little" if info.image_byte_order == X.LSBFirst else "big"
        rows = []
        for y in range(height):
            row = []
            for x in range(width):
                offset = y * stride + x * size
                value = int.from_bytes(image.data[offset:offset + size], order)
                color = []
                for mask in masks:
                    shift = (mask & -mask).bit_length() - 1
                    top = mask >> shift
                    color.append(((value & mask) >> shift) * 255 // top)
                row.append(tuple(color))
            rows.append(row)
        return rows

    def stop(self):
        for process in (self.tray, self.xvfb):
            if process and process.poll() is None:
                process.send_signal(signal.SIGCONT)
                process.terminate()
                process.wait(TIMEOUT)


def threads(app):
    return len(os.listdir(f"/proc/{app.process.pid}/task"))


def close(color, expected, tolerance=12):
    return all(abs(a - b) <= tolerance for a, b in zip(color, expected))


def drawn(server, left, right):
    """The icon shows left on its left half and right on its right half."""
    def probe():
        icons = server.icons()
        if len(icons) != 1:
            return False
        rows = server.pixels(icons[0])
        middle = rows[len(rows) // 2]
        quarter = len(middle) // 4
        return close(middle[quarter], left) and close(middle[-1 - quarter], right)
    return probe


def published_icon(server, app, pixels):
    pid_atom = server.display.intern_atom("_NET_WM_PID")
    icon_atom = server.display.intern_atom("_NET_WM_ICON")

    def probe():
        icons = server.icons()
        if len(icons) != 1:
            return False
        owner = icons[0].get_full_property(pid_atom, Xatom.CARDINAL)
        icon = icons[0].get_full_property(icon_atom, Xatom.CARDINAL)
        return (owner is not None and owner.format == 32 and
                list(owner.value) == [app.process.pid] and
                icon is not None and icon.format == 32 and
                list(icon.value) == [2, 1, *pixels])

    return probe


def environment(server):
    env = dict(os.environ)
    env["DISPLAY"] = server.name
    env.pop("WAYLAND_DISPLAY", None)
    return env


def test_drawing(binary, number, depth):
    server = Server(number, depth)
    app = None
    try:
        app = App(binary, environment(server))
        app.expect("STATE Registered")
        # Opaque red, then half-transparent blue blended over the tray's green background.
        blended = (0, 127, 128)
        wait(drawn(server, (255, 0, 0), blended), f"Icon pixels at {depth} bits per pixel")
        wait(published_icon(server, app, [0xffff0000, 0x800000ff]), "PID and straight-alpha icon")

        app.send("icon")
        wait(drawn(server, blended, (255, 0, 0)), "Updated icon pixels")
        wait(published_icon(server, app, [0x800000ff, 0xffff0000]), "Updated window icon")

        # Another client destroys the icon window: the icon docks a new one.
        old = server.icons()[0].id
        server.display.create_resource_object("window", old).destroy()
        server.display.sync()
        wait(lambda: [w for w in server.icons() if w.id != old], "No new icon window")
        app.expect("STATE Registered", "Registered again after the window was destroyed")
        wait(drawn(server, blended, (255, 0, 0)), "Pixels of the new window")
        wait(published_icon(server, app, [0x800000ff, 0xffff0000]), "PID and icon after redocking")

        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app:
            app.kill()
        server.stop()


def test_stalled_server(binary, number):
    server = Server(number, 24)
    app = None
    try:
        app = App(binary, environment(server))
        app.expect("STATE Registered")
        wait(lambda: server.icons(), "No icon window")
        server.display.close()

        # The worker waits for a reply when the server stops: hiding must not wait for it.
        server.xvfb.send_signal(signal.SIGSTOP)
        app.send("icon")
        time.sleep(0.3)
        started = time.monotonic()
        app.send("hide")
        app.expect("STATE Hidden", "Hiding waited for a stalled X server", timeout=3.0)
        check(time.monotonic() - started < 2.5, "Hiding took too long")

        # Nor for connections that cannot complete; repeated attempts leave one worker behind
        # at most.
        baseline = threads(app)
        for cycle in range(3):
            app.send("show")
            app.expect("STATE Registering")
            time.sleep(0.3)
            started = time.monotonic()
            app.send("hide")
            app.expect("STATE Hidden", f"Hiding waited for a stalled connection ({cycle})",
                       timeout=3.0)
            check(time.monotonic() - started < 2.5, "Hiding took too long")
        check(threads(app) <= baseline + 1,
              f"Workers piled up: {threads(app)} threads, {baseline} before")

        # The server resumes: nothing docks for the hidden icon.
        server.xvfb.send_signal(signal.SIGCONT)
        server.display = wait(server.open, "Could not reopen the display")
        time.sleep(1.0)
        check(not server.icons(), "A withdrawn session docked after the server resumed")
        app.send("show")
        app.expect("STATE Registered", "Registered again after the server resumed")
        app.send("quit")
        app.expect("EXIT")
        app.finish()
    finally:
        if app:
            app.kill()
        server.stop()


def main():
    binary = sys.argv[1]
    test_drawing(binary, 181, 24)
    test_drawing(binary, 182, 16)
    test_stalled_server(binary, 183)
    print("XEmbed checks passed")


if __name__ == "__main__":
    try:
        main()
    except Failure as failure:
        print(failure, file=sys.stderr)
        sys.exit(1)
