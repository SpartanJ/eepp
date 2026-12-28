#!/usr/bin/env python3
"""Test the Wayland clipboard backend with a simulated compositor, and with the installed ones."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from functools import partial
import os
from pathlib import Path
import re
import select
import shutil
import subprocess
import sys
import tempfile
import time

# A unit test checks that src only has known kinds of files.
sys.dont_write_bytecode = True

from waylandcompositor import Compositor

READY, WAYLAND_UNSUPPORTED, SEAT_UNAVAILABLE, DISPLAY_UNAVAILABLE = 0, 2, 3, 4
DISCONNECTED = 7
INITIAL, OWNER_SET, CLEARED, OWNER_DISCONNECTED = 0, 1, 2, 4
READ_UNAVAILABLE, STALE, TIMEOUT, TOO_LARGE, CANCELLED = 0, 5, 6, 7, 8
PUBLISH_UNAVAILABLE, INVALID_TEXT, NOT_ACQUIRED = 0, 3, 5
UTF8 = "text/plain;charset=utf-8"
MAX_TEXT = 1024 * 1024


def checksum(data):
    value = 1
    for byte in data:
        value = (value * 31 + byte) & 0xFFFFFFFF
    return value


def wait_until(condition, message, timeout=10):
    deadline = time.monotonic() + timeout
    while not condition():
        if time.monotonic() > deadline:
            raise AssertionError(message)
        time.sleep(0.05)


class Client:
    def __init__(self, scope, program, directory, **environment):
        env = {
            name: value
            for name, value in os.environ.items()
            if name not in ("DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET")
        }
        env.update(
            XDG_RUNTIME_DIR=directory,
            XDG_SESSION_TYPE="wayland",
            WAYLAND_DISPLAY="wayland-test",
        )
        env.update(environment)
        self.log = scope.enter_context(tempfile.TemporaryFile())
        self.offset = 0
        self.proc = subprocess.Popen(
            [program], env=env, stdin=subprocess.PIPE, stdout=self.log, stderr=subprocess.STDOUT
        )
        scope.callback(self.kill)

    def kill(self):
        if self.proc.poll() is None:
            self.proc.kill()
        self.proc.wait()
        self.proc.stdin.close()

    def send(self, command):
        self.proc.stdin.write(command.encode() + b"\n")
        self.proc.stdin.flush()

    def output(self):
        size = os.fstat(self.log.fileno()).st_size
        return os.pread(self.log.fileno(), size, 0).decode(errors="replace")[self.offset :]

    def expect(self, line, timeout=5):
        """Waits for a line, and skips the output up to it."""
        deadline = time.monotonic() + timeout
        while True:
            output = self.output()
            match = re.search("^" + re.escape(line) + "$", output, re.MULTILINE)
            if match:
                self.offset += len(output[: match.end()].encode())
                return output[: match.start()]
            if self.proc.poll() is not None or time.monotonic() > deadline:
                raise AssertionError(f"Missing {line!r} in {output!r}")
            time.sleep(0.005)

    def expect_all(self, *lines):
        """Waits for lines that can come in any order."""
        for line in lines:
            pattern = "^" + re.escape(line) + "$"
            wait_until(
                lambda: re.search(pattern, self.output(), re.M), f"Missing {line!r}"
            )
        self.offset += len(self.output().encode())

    def expect_owner(self, kind, own=False):
        """A change to a selection with an owner, whatever its generation is."""
        pattern = rf"^change {kind} generation=\d+ reason=1 owner=1 self={int(own)}$"
        wait_until(lambda: re.search(pattern, self.output(), re.M), f"Missing {pattern!r}")
        self.expect(re.search(pattern, self.output(), re.M)[0])

    def ready(self, primary=True):
        self.expect(f"status={READY} primary={int(primary)}")

    def change(self, generation, reason, owner=True, own=False, kind="clipboard"):
        return self.expect(
            f"change {kind} generation={generation} reason={reason} owner={int(owner)} self={int(own)}"
        )

    def inspect(self, formats, kind="clipboard"):
        self.send(f"inspect {kind}")
        self.expect("inspect formats=" + ",".join(formats))

    def read(self, format, data, options=""):
        self.send(f"read {format} {options}")
        self.expect(f"read bytes={len(data)} checksum={checksum(data)}")

    def finish(self):
        started = time.monotonic()
        self.proc.stdin.close()
        assert self.proc.wait(5) == 0, self.output()
        assert time.monotonic() - started < 1, "The observer stopped late"
        self.expect("stopped")


def receive(fd):
    data = b""
    with os.fdopen(fd, "rb", 0) as pipe:
        while select.select([pipe], [], [], 5)[0]:
            chunk = pipe.read(65536)
            if not chunk:
                return data
            data += chunk
    raise AssertionError("The observer did not finish sending its text")


class Session:
    """An observer connected to a simulated compositor."""

    def __init__(self, program, **options):
        self.program = program
        self.options = options

    def __enter__(self):
        self.scope = ExitStack()
        directory = self.scope.enter_context(tempfile.TemporaryDirectory())
        self.compositor = Compositor(directory, **self.options)
        self.scope.callback(self.compositor.close)
        self.client = Client(self.scope, self.program, directory)
        return self.compositor, self.client

    def __exit__(self, *error):
        return self.scope.__exit__(*error)


def test_exchange(session, protocols, interface, primary):
    """Changes, formats, reads and publications, with each protocol."""
    with session(protocols=protocols, primary=primary) as (compositor, client):
        client.ready(primary)
        client.change(1, INITIAL, owner=False)
        assert interface in compositor.bound, compositor.bound
        if primary:
            client.change(1, INITIAL, owner=False, kind="primary")
        for kind in ("clipboard", "primary") if primary else ("clipboard",):
            text = f"synthetic {kind} \u00e9".encode()
            compositor.copy({UTF8: text, "x-hint": b"", "text/plain": text}, kind)
            client.change(2, OWNER_SET, kind=kind)
            client.inspect([UTF8, "x-hint", "text/plain"], kind)
            client.read(UTF8, text)
            client.read("x-hint", b"")

            client.send(f"publish {kind} caf\u00e9")
            client.change(3, OWNER_SET, own=True, kind=kind)
            client.expect("publish generation=3")
            formats = compositor.published(kind)
            assert formats[:4] == [UTF8, "text/plain", "UTF8_STRING", "STRING"], formats
            assert len(formats) == 5
            assert receive(compositor.request(UTF8, kind)) == "caf\u00e9".encode()
            assert receive(compositor.request("STRING", kind)) == b"caf\xe9"
            assert receive(compositor.request(formats[4], kind)) == b""
            # Its own text, without the format that identifies it.
            client.inspect(formats[:4], kind)
            client.read(UTF8, "caf\u00e9".encode())

            client.send(f"publish {kind} \u20ac")
            client.change(4, OWNER_SET, own=True, kind=kind)
            assert "STRING" not in compositor.published(kind)
            compositor.copy({UTF8: b"other"}, kind)
            client.change(5, OWNER_SET, kind=kind)
            compositor.copy(None, kind)
            client.change(6, CLEARED, owner=False, kind=kind)
        if not primary:
            client.send("publish primary text")
            client.expect(f"publish error={PUBLISH_UNAVAILABLE}")
        client.finish()


def test_preference(session):
    with session(protocols=(("wlr", 2), ("ext", 1))) as (compositor, client):
        client.ready()
        assert ("ext_data_control_manager_v1", 1) in compositor.bound
        client.finish()


def test_initial_owner(session):
    with session() as (compositor, client):
        client.ready()
        client.change(1, INITIAL, owner=False)
        client.finish()
    with session(seats=0) as (compositor, client):
        client.expect(f"status={SEAT_UNAVAILABLE} primary=1")
        client.send("publish clipboard text")
        client.expect(f"publish error={PUBLISH_UNAVAILABLE}")
        with compositor.lock:
            compositor.selections[compositor.next_global, "clipboard"] = (
                "external",
                {UTF8: b"early"},
            )
            compositor.add_seat()
        client.ready()
        client.change(1, INITIAL)
        client.inspect([UTF8])
        client.read(UTF8, b"early")
        client.finish()


def test_unsupported(session):
    with session(protocols=()) as (_, client):
        client.expect(f"status={WAYLAND_UNSUPPORTED} primary=1")
        client.finish()


def test_unavailable(session):
    with ExitStack() as scope, tempfile.TemporaryDirectory() as directory:
        client = Client(scope, session.args[0], directory)
        client.expect(f"status={DISPLAY_UNAVAILABLE} primary=1")
        client.finish()


def test_withdrawn(session):
    """The compositor ends the devices, and later gives access to a new seat."""
    with session() as (compositor, client):
        client.ready()
        compositor.copy({UTF8: b"text"})
        client.change(2, OWNER_SET)
        client.inspect([UTF8])
        compositor.hold_reads = True
        client.send(f"read {UTF8}")
        compositor.take_held()
        compositor.finish_devices()
        client.change(3, OWNER_DISCONNECTED, owner=False)
        client.expect_all(
            f"read error={READ_UNAVAILABLE}", f"status={SEAT_UNAVAILABLE} primary=1"
        )
        compositor.add_seat()
        client.ready()
        client.change(4, INITIAL, owner=False)
        client.finish()


def test_seats(session):
    with session(seats=2) as (compositor, client):
        client.ready()
        client.change(1, INITIAL, owner=False)
        compositor.copy({UTF8: b"first"}, seat=0)
        client.change(2, OWNER_SET)
        compositor.copy({UTF8: b"second"}, seat=1)
        client.change(3, OWNER_SET)
        client.inspect([UTF8])
        client.read(UTF8, b"second")
        # The other seat has no part in what was reported.
        compositor.copy(None, seat=0)
        client.send("publish clipboard third")
        assert "change" not in client.change(4, OWNER_SET, own=True)
        client.expect("publish generation=4")
        assert receive(compositor.request(UTF8, seat=1)) == b"third"
        compositor.copy({UTF8: b"fourth"}, seat=0)
        client.change(5, OWNER_SET)
        compositor.remove_seat(compositor.seats[1])
        compositor.remove_seat(compositor.seats[0])
        client.change(6, OWNER_DISCONNECTED, owner=False)
        client.expect(f"status={SEAT_UNAVAILABLE} primary=1")
        client.finish()


def test_reads(session):
    """Limits, and owners that stall or fail."""
    with session() as (compositor, client):
        client.ready()
        large = bytes(range(256)) * (MAX_TEXT // 256)
        compositor.copy({UTF8: large, "large": large + b"x"})
        client.change(2, OWNER_SET)
        client.inspect([UTF8, "large"])
        client.read(UTF8, large)
        client.send("read large")
        client.expect(f"read error={TOO_LARGE}")
        client.send(f"read {UTF8} 0")
        client.expect(f"read error={TOO_LARGE}")

        compositor.hold_reads = True
        client.send(f"read {UTF8} 100 200")
        started = time.monotonic()
        _, stalled = compositor.take_held()
        client.expect(f"read error={TIMEOUT}")
        assert 0.15 < time.monotonic() - started < 1
        # The reader is gone.
        try:
            os.write(stalled, b"late")
            raise AssertionError("The pipe of a read that timed out is still open")
        except BrokenPipeError:
            os.close(stalled)

        client.send(f"read {UTF8} 100 60000")
        _, held = compositor.take_held()
        client.send("cancel")
        client.expect(f"read error={CANCELLED}")
        os.close(held)

        client.send(f"read {UTF8} 100 60000")
        _, held = compositor.take_held()
        compositor.copy({UTF8: b"newer"})
        client.expect_all(
            "change clipboard generation=3 reason=1 owner=1 self=0", f"read error={STALE}"
        )
        os.close(held)
        client.inspect([UTF8])

        # An owner that quits leaves incomplete data.
        client.send(f"read {UTF8} 100 60000")
        _, held = compositor.take_held()
        os.write(held, b"new")
        with compositor.lock:
            os.close(held)
            time.sleep(0.05)
            compositor.copy(None)
        client.expect_all(
            "change clipboard generation=4 reason=2 owner=0 self=0", f"read error={STALE}"
        )

        # A stalled read does not hold up a publication, or its readers.
        compositor.copy({UTF8: b"stalled"})
        client.change(5, OWNER_SET)
        client.inspect([UTF8])
        client.send(f"read {UTF8} 100 60000")
        _, held = compositor.take_held()
        client.send("publish primary meanwhile")
        client.expect("publish generation=2")
        assert receive(compositor.request(UTF8, "primary")) == b"meanwhile"
        os.write(held, b"done")
        os.close(held)
        client.expect(f"read bytes=4 checksum={checksum(b'done')}")

        client.send(f"read {UTF8} 100 60000")
        _, held = compositor.take_held()
        client.finish()
        os.close(held)


def test_formats(session):
    with session() as (compositor, client):
        client.ready()
        for generation, formats in ((2, [str(i) for i in range(257)]), (3, ["x" * 256])):
            compositor.copy(dict.fromkeys(formats, b""))
            client.change(generation, OWNER_SET)
            client.send("inspect clipboard")
            client.expect(f"inspect error={TOO_LARGE}")
        compositor.copy(dict.fromkeys([str(i) for i in range(256)], b""))
        client.change(4, OWNER_SET)
        client.inspect([str(i) for i in range(256)])
        client.finish()


def test_publications(session):
    with session() as (compositor, client):
        client.ready()
        client.send(f"publish-size clipboard {MAX_TEXT}")
        client.expect("publish generation=2")
        stalled = compositor.request(UTF8)
        closed = compositor.request(UTF8)
        os.read(closed, 1)
        os.close(closed)
        assert receive(compositor.request(UTF8)) == b"x" * MAX_TEXT
        # A transfer that started continues after the text is replaced.
        client.send("publish clipboard next")
        client.expect("publish generation=3")
        assert receive(compositor.request(UTF8)) == b"next"
        assert receive(stalled) == b"x" * MAX_TEXT
        client.send("publish-formats clipboard label text/uri-list file:///synthetic text/html <b>")
        client.expect("publish generation=4")
        for name, data in (("text/uri-list", b"file:///synthetic"), ("text/html", b"<b>"),
                           (UTF8, b"label")):
            assert receive(compositor.request(name)) == data
        client.send("publish-formats clipboard - image/png pixels")
        client.expect("publish generation=5")
        assert receive(compositor.request("image/png")) == b"pixels"
        assert receive(compositor.request(UTF8)) == b""
        client.send("publish clipboard")
        client.expect("publish generation=6")
        assert receive(compositor.request(UTF8)) == b""

        compositor.cancel_selections = True
        client.send("publish clipboard cancelled")
        client.expect(f"publish error={NOT_ACQUIRED}")
        compositor.cancel_selections = False
        compositor.ignore_selections = True
        client.send("publish clipboard ignored")
        client.expect(f"publish error={NOT_ACQUIRED}")
        compositor.ignore_selections = False
        # A copy of an earlier publication by another client is not a publication.
        formats = compositor.published()
        compositor.copy(dict.fromkeys(formats, b"copy"))
        client.change(7, OWNER_SET)
        client.finish()


def test_disconnect(session):
    with session() as (compositor, client):
        client.ready()
        compositor.copy({UTF8: b"text"})
        client.change(2, OWNER_SET)
        client.inspect([UTF8])
        compositor.hold_reads = True
        client.send(f"read {UTF8} 100 60000")
        compositor.take_held()
        compositor.client.shutdown(2)
        client.expect_all(
            f"read error={READ_UNAVAILABLE}", f"status={DISCONNECTED} primary=1"
        )
        client.finish()


def test_silent(session):
    """It accepts the connection and never answers."""
    with session() as (compositor, client):
        compositor.answer = False
        time.sleep(0.2)
        client.finish()


def test_idle(session):
    with session() as (compositor, client):
        client.ready()
        client.send("publish clipboard text")
        client.expect("publish generation=2")
        time.sleep(0.2)

        def usage():
            stat = Path(f"/proc/{client.proc.pid}/stat").read_text().rsplit(")", 1)[1].split()
            switches = sum(
                int(re.search(r"^voluntary_ctxt_switches:\s+(\d+)", status, re.M)[1])
                for status in (
                    path.read_text()
                    for path in Path(f"/proc/{client.proc.pid}/task").glob("*/status")
                )
            )
            return int(stat[11]) + int(stat[12]), switches

        if Path("/proc/self/stat").exists():
            before = usage()
            time.sleep(1)
            assert usage() == before, "The observer works while idle"
        client.finish()


def test_real(session, name, command, supported):
    """The same exchange with a compositor and clients of others."""
    tools = [command[0]] + (["wl-copy", "wl-paste"] if supported else [])
    missing = [tool for tool in tools if not shutil.which(tool)]
    if missing:
        return "skipped, without " + ", ".join(missing)
    with ExitStack() as scope:
        directory = scope.enter_context(tempfile.TemporaryDirectory())
        env = {
            key: value
            for key, value in os.environ.items()
            if key not in ("DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET")
            and not key.startswith("DBUS_")
        }
        env.update(
            HOME=directory,
            XDG_RUNTIME_DIR=directory,
            XDG_CONFIG_HOME=directory,
            XDG_CACHE_HOME=directory,
            XDG_SESSION_TYPE="wayland",
            WLR_BACKENDS="headless",
            WLR_RENDERER="pixman",
            WLR_LIBINPUT_NO_DEVICES="1",
            LIBGL_ALWAYS_SOFTWARE="1",
            DBUS_SESSION_BUS_ADDRESS="disabled:",
        )
        log = scope.enter_context(tempfile.TemporaryFile())
        server = subprocess.Popen(command, env=env, stdout=log, stderr=subprocess.STDOUT)
        scope.callback(server.wait, 10)
        scope.callback(server.terminate)

        def sockets():
            assert server.poll() is None, os.pread(log.fileno(), 10000, 0).decode()
            return [path.name for path in Path(directory).glob("wayland-*") if path.is_socket()]

        wait_until(sockets, f"{name} did not start")
        env["WAYLAND_DISPLAY"] = sockets()[0]
        client = Client(scope, session.args[0], directory, WAYLAND_DISPLAY=sockets()[0])
        if not supported:
            client.expect(f"status={WAYLAND_UNSUPPORTED} primary=1", timeout=10)
            client.finish()
            return "unsupported, as expected"
        client.ready()

        def run(*arguments):
            return subprocess.run(
                arguments, env=env, check=True, capture_output=True, timeout=5
            ).stdout

        for kind, options in (("clipboard", []), ("primary", ["--primary"])):
            text = f"synthetic {kind} \u00e9"
            owner = subprocess.Popen(
                ["wl-copy", "--foreground", *options, "--type", UTF8, text], env=env
            )
            scope.callback(owner.wait, 5)
            scope.callback(owner.terminate)
            client.expect_owner(kind)
            client.send(f"inspect {kind}")  # wl-copy adds its own text formats.
            wait_until(lambda: "inspect formats=" + UTF8 in client.output(), "No formats")
            client.read(UTF8, text.encode())
            client.send(f"publish {kind} restored \u00e9")
            client.expect_owner(kind, own=True)
            assert owner.wait(5) == 0
            pasted = run("wl-paste", "--no-newline", *options)
            assert pasted == "restored \u00e9".encode(), pasted
            client.send(f"publish-size {kind} {MAX_TEXT}")
            client.expect_owner(kind, own=True)
            assert run("wl-paste", "--no-newline", *options) == b"x" * MAX_TEXT
        client.finish()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", type=Path, default=Path("bin"))
    parser.add_argument("--simulated-only", action="store_true")
    args = parser.parse_args()
    program = str((args.bin_dir / "eepp-clipboard-driver").resolve())
    session = partial(Session, program)
    ext, wlr = "ext_data_control_manager_v1", "zwlr_data_control_manager_v1"
    tests = {
        "ext v1": partial(test_exchange, session, (("ext", 1),), (ext, 1), True),
        "ext v2": partial(test_exchange, session, (("ext", 2),), (ext, 1), True),
        "ext without primary": partial(test_exchange, session, (("ext", 1),), (ext, 1), False),
        "wlr v2": partial(test_exchange, session, (("wlr", 2),), (wlr, 2), True),
        "wlr v1": partial(test_exchange, session, (("wlr", 1),), (wlr, 1), False),
    }
    for test in (
        test_preference,
        test_initial_owner,
        test_unsupported,
        test_unavailable,
        test_withdrawn,
        test_seats,
        test_reads,
        test_formats,
        test_publications,
        test_disconnect,
        test_silent,
        test_idle,
    ):
        tests[test.__name__[5:].replace("_", " ")] = partial(test, session)
    if not args.simulated_only:
        for name, command, supported in (
            ("labwc", ["labwc"], True),
            ("KWin", ["kwin_wayland", "--virtual", "--no-lockscreen"], True),
            ("Weston", ["weston", "--backend=headless"], False),
        ):
            tests[name] = partial(test_real, session, name, command, supported)

    failed = False
    with ThreadPoolExecutor(4) as pool:
        results = {name: pool.submit(test) for name, test in tests.items()}
        for name, result in results.items():
            try:
                print(f"{name}: {result.result() or 'ok'}", flush=True)
            except Exception as error:
                failed = True
                print(f"{name}: FAILED: {error!r}", flush=True)
    return failed


if __name__ == "__main__":
    sys.exit(main())
