#!/usr/bin/env python3
"""Exercise the probe on its own Xvfb display. Output is synthetic metadata only."""

import argparse
from contextlib import ExitStack
import importlib.util
import os
from pathlib import Path
import re
import select
import subprocess
import sys
import tempfile
import time


class Process:
    def __init__(self, scope, command, env):
        self.log = scope.enter_context(tempfile.TemporaryFile())
        self.proc = subprocess.Popen(
            command, env=env, stdout=self.log, stderr=subprocess.STDOUT
        )
        scope.callback(self.stop)

    def stop(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()

    def output(self):
        return os.pread(
            self.log.fileno(), os.fstat(self.log.fileno()).st_size, 0
        ).decode(errors="replace")

    def expect(self, pattern, offset=0, timeout=5):
        deadline = time.monotonic() + timeout
        while True:
            output = self.output()[offset:]
            match = re.search(pattern, output, re.MULTILINE)
            if match:
                return match.group(0)
            if self.proc.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError(f"Missing {pattern!r} in {output!r}")
            time.sleep(0.02)


def isolated_display(scope, *options):
    server_log = scope.enter_context(tempfile.TemporaryFile())
    read_fd, write_fd = os.pipe()
    try:
        server = subprocess.Popen(
            [
                "Xvfb",
                "-displayfd",
                str(write_fd),
                "-nolisten",
                "tcp",
                "-screen",
                "0",
                "800x600x24",
                *options,
            ],
            pass_fds=(write_fd,),
            stderr=server_log,
        )
        scope.callback(server.wait, 5)
        scope.callback(server.terminate)
    finally:
        os.close(write_fd)
    try:
        if not select.select([read_fd], [], [], 5)[0]:
            raise RuntimeError("Xvfb did not allocate a display")
        display = os.read(read_fd, 64).strip()
        if not display.isdigit():
            server_log.seek(0)
            raise RuntimeError(
                f"Xvfb failed to allocate a display: {server_log.read().decode()}"
            )
        return ":" + display.decode(), server
    finally:
        os.close(read_fd)


def resources(pid):
    stat = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
    status = Path(f"/proc/{pid}/status").read_text()
    rss = int(re.search(r"^VmRSS:\s+(\d+)", status, re.MULTILINE).group(1))
    pss = re.search(
        r"^Pss:\s+(\d+)", Path(f"/proc/{pid}/smaps_rollup").read_text(), re.MULTILINE
    )
    return (
        (int(stat[11]) + int(stat[12])) / os.sysconf("SC_CLK_TCK"),
        rss,
        int(pss.group(1)),
    )


def sample_idle(mode, pid, seconds):
    time.sleep(1)
    cpu_before, rss_before, pss_before = resources(pid)
    time.sleep(seconds)
    cpu_after, rss_after, pss_after = resources(pid)
    print(
        f"Idle {mode}, {seconds}s: {cpu_after - cpu_before:.3f}s CPU, "
        f"RSS {rss_before}->{rss_after} KiB, PSS {pss_before}->{pss_after} KiB"
    )


def run(bin_dir, idle_seconds, observer_only):
    probe = str(bin_dir / "eepp-clipboard-probe")
    fixture = str(bin_dir / "eepp-clipboard-x11-fixture")
    with ExitStack() as scope:
        display, server = isolated_display(scope)
        env = dict(
            os.environ,
            DISPLAY=display,
            SDL_VIDEO_DRIVER="x11",
            SDL_AUDIODRIVER="dummy",
            EEPP_RUNTIME="native",
            EEPP_WINDOW_HIDDEN="1",
            EEPP_CLIPBOARD_PROBE="isolated",
            LP_NUM_THREADS="1",
        )

        def start(exe, *args):
            process = Process(scope, [exe, *args], env)
            return process, process.expect(r"^ready .*")

        def once(exe, *args, check=True):
            return subprocess.run(
                [exe, *args],
                env=env,
                timeout=7,
                check=check,
                capture_output=True,
                text=True,
            )

        if observer_only:
            run_observer(bin_dir, scope, env, server, idle_seconds)
            return

        monitor, _ = start(fixture, "watch")
        watch, ready = start(probe, "watch", "90")
        print(ready)
        assert "visible=0 focused=0" in ready
        print(once(fixture, "state").stdout.strip())

        primary_offset = len(monitor.output())
        primary, _ = start(probe, "primary", "20")
        print(monitor.expect(r"^PRIMARY reason=0 owner=0x[0-9a-f]+.*", primary_offset))
        assert "primary match=1" in once(probe, "read-primary", "1").stdout
        print("SDL PRIMARY match=1")
        assert "change " not in watch.output()
        primary.stop()

        offset = len(watch.output())
        publisher, _ = start(probe, "publish", "20")
        print(watch.expect(r"^snapshot types=\d+ matched=4$", offset))
        print(publisher.expect(r"^change self=1 external=0$"))
        destroy_offset = len(monitor.output())
        sdl_offset = len(watch.output())
        publisher.stop()
        # A disconnect can be reported as window destruction or client close, depending on teardown.
        print(monitor.expect(r"^CLIPBOARD reason=[12] owner=0 .*", destroy_offset))
        time.sleep(0.15)
        print(
            "SDL events after owner teardown:",
            watch.output()[sdl_offset:].count("change "),
        )

        publisher, _ = start(probe, "publish", "20")
        watch.expect(r"^snapshot types=\d+ matched=4$", sdl_offset)
        offset = len(monitor.output())
        sdl_offset = len(watch.output())
        once(fixture, "clear")
        print(monitor.expect(r"^CLIPBOARD reason=0 owner=0 .*", offset))
        time.sleep(0.15)
        print(
            "SDL events after native clear:",
            watch.output()[sdl_offset:].count("change "),
        )
        publisher.stop()

        offset = len(monitor.output())
        once(fixture, "destroy")
        print(monitor.expect(r"^CLIPBOARD reason=1 owner=0 .*", offset))

        offset = len(monitor.output())
        sdl_offset = len(watch.output())
        clear, _ = start(probe, "clear", "5")
        print(clear.expect(r"^change self=1 external=0$"))
        print(monitor.expect(r"^CLIPBOARD reason=0 owner=0x[0-9a-f]+.*", offset))
        print(watch.expect(r"^snapshot types=\d+ matched=0$", sdl_offset))
        clear.stop()

        offset = len(monitor.output())
        sdl_offset = len(watch.output())
        burst, _ = start(probe, "burst", "5")
        print(burst.expect(r"^change self=32 external=0$"))
        watch.expect(r"^change self=0 external=\d+$", sdl_offset)
        time.sleep(0.3)
        print(
            "Burst native changes:",
            monitor.output()[offset:].count("CLIPBOARD reason=0 "),
        )
        print(
            "Burst SDL external events:", watch.output()[sdl_offset:].count("change ")
        )
        burst.stop()

        restore, _ = start(probe, "restore", "8")
        publisher, _ = start(probe, "publish", "8")
        print(restore.expect(r"^restored=1$"))
        publisher.stop()
        print(once(fixture, "verify").stdout.strip())
        restore.stop()

        offset = len(watch.output())
        owner, _ = start(fixture, "incr")
        print(watch.expect(r"^large bytes=20971520 match=1 .*", offset))
        print(owner.expect(r"^incr complete bytes=20971520 chunks=320$"))
        owner.stop()

        offset = len(watch.output())
        owner, _ = start(probe, "large", "8")
        print(
            "SDL large owner:", watch.expect(r"^large bytes=\d+ match=[01] .*", offset)
        )
        owner.stop()

        offset = len(watch.output())
        stalled, ready = start(fixture, "stall")
        print(stalled.expect(r"^stalled request$"))
        print("SDL timeout:", watch.expect(r"^large .*", offset))
        print(
            "Owner after SDL timeout:",
            once(fixture, "state").stdout.strip(),
            "initial",
            ready,
        )
        stalled.stop()
        watch.stop()

        print(once(probe, "refused").stdout.strip())

        manager, _ = start(fixture, "manager")
        occupied = once(fixture, "manager", check=False)
        assert occupied.returncode == 3
        print(occupied.stdout.strip())
        video, _ = start(probe, "video", "5")
        publisher, _ = start(probe, "publish", "5")
        print(video.expect(r"^video external=1 types=\d+$"))
        assert "manager request" not in manager.output()
        publisher.stop()
        video.stop()
        manager.stop()

        if idle_seconds:
            for mode in ("watch", "video"):
                idle, _ = start(probe, mode, str(idle_seconds + 3))
                sample_idle(mode, idle.proc.pid, idle_seconds)
                if mode == "watch":
                    print(idle.expect(r"^waits=\d+$"))
                idle.stop()


def run_observer(bin_dir, scope, env, server, idle_seconds):
    observer = str(bin_dir / "eepp-clipboard-observer-tests")
    fixture = str(bin_dir / "eepp-clipboard-x11-fixture")
    xvfb_env = dict(env, XDG_SESSION_TYPE="x11")
    for name in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET"):
        xvfb_env.pop(name, None)

    def check(mode, test_env, *args):
        result = subprocess.run(
            [observer, mode, *args],
            env=test_env,
            timeout=10,
            capture_output=True,
            text=True,
        )
        if result.returncode != 0:
            raise RuntimeError(f"{mode}: {result.stdout}{result.stderr}")
        print(result.stdout, end="")

    check("observe", xvfb_env)
    check("hidden", xvfb_env)
    check("read", xvfb_env, "unowned")
    for mode in (
        "text",
        "primary-text",
        "latin1",
        "empty",
        "invalid",
        "targets-many",
        "incr",
        "incr-zero-hint",
        "incr-stall",
        "reacquire",
        "stall",
    ):
        source = Process(scope, [fixture, mode], xvfb_env)
        owner = source.expect(r"^ready owner=0x[0-9a-f]+$").split("=")[1]
        check("read", xvfb_env, mode)
        state = subprocess.check_output(
            [fixture, "state"], env=xvfb_env, timeout=5, text=True
        )
        selection = "primary" if mode == "primary-text" else "clipboard"
        if f"{selection}={owner} " not in state or source.proc.poll() is not None:
            raise RuntimeError(f"{mode}: reading displaced the original owner")
        if mode == "stall" and source.output().count("stalled request") < 2:
            raise RuntimeError(
                "Timeout and cancellation did not reach the stalled source"
            )
        if mode == "incr-stall":
            source.expect(r"^stalled after an INCR chunk$")
        source.stop()

    check("publish", xvfb_env)
    check("manager", xvfb_env)
    run_manager(bin_dir, scope, xvfb_env)
    check("publish-contended", xvfb_env)
    source = Process(scope, [fixture, "stall"], xvfb_env)
    source.expect(r"^ready owner=")
    check("publish-stalled", xvfb_env)
    source.stop()
    for mode in ("text", "primary-text"):
        source = Process(scope, [fixture, mode], xvfb_env)
        source.expect(r"^ready owner=")
        restore = Process(scope, [observer, "restore", mode], xvfb_env)
        restore.expect(r"^captured$")
        source.stop()
        restore.expect(r"^restored$")
        print(
            f"restored {mode} after its publisher exited:",
            subprocess.check_output(
                [fixture, f"verify-{mode}"], env=xvfb_env, timeout=5, text=True
            ).strip(),
        )
        replacement = Process(scope, [fixture, mode], xvfb_env)
        owner = replacement.expect(r"^ready owner=0x[0-9a-f]+$").split("=")[1]
        restore.expect(r"^replaced$")
        if restore.proc.wait(timeout=5) != 0:
            raise RuntimeError(restore.output())
        state = subprocess.check_output(
            [fixture, "state"], env=xvfb_env, timeout=5, text=True
        )
        selection = "primary" if mode == "primary-text" else "clipboard"
        if f"{selection}={owner} " not in state:
            raise RuntimeError(f"{mode}: the module displaced its replacement")
        replacement.stop()
    # A Wayland session does not fall back to the X11 display.
    runtime = scope.enter_context(tempfile.TemporaryDirectory())
    check(
        "no-display",
        dict(xvfb_env, XDG_SESSION_TYPE="wayland", XDG_RUNTIME_DIR=runtime),
    )
    check("no-display", dict(xvfb_env, DISPLAY="invalid-test-display"))
    no_xfixes, _ = isolated_display(scope, "-extension", "XFIXES")
    check("no-xfixes", dict(xvfb_env, DISPLAY=no_xfixes))

    process = Process(scope, [observer, "disconnect"], xvfb_env)
    process.expect(r"^ready disconnect$")
    if idle_seconds:
        sample_idle("native observer", process.proc.pid, idle_seconds)
    server.terminate()
    server.wait(timeout=5)
    process.proc.wait(timeout=5)
    if process.proc.returncode != 0:
        raise RuntimeError(process.output())
    print(process.output(), end="")


def run_manager(bin_dir, scope, env):
    observer = str(bin_dir / "eepp-clipboard-observer-tests")
    fixture = str(bin_dir / "eepp-clipboard-x11-fixture")
    other = Process(scope, [fixture, "manager"], env)
    other.expect(r"^ready owner=")
    waiting = Process(scope, [observer, "manager-occupied"], env)
    waiting.expect(r"^occupied$")
    other.stop()
    waiting.expect(r"^active$")
    waiting.stop()

    manager = Process(scope, [observer, "manager-apps"], env)
    manager.expect(r"^active$")
    script = Path(__file__).with_name("quittingapp.py")
    app_env = dict(env, NO_AT_BRIDGE="1", QT_QPA_PLATFORM="xcb", GDK_BACKEND="x11")
    for toolkit, modules in (("gtk", ("gi",)), ("qt", ("PyQt6", "PyQt5"))):
        if not any(importlib.util.find_spec(module) for module in modules):
            print(f"skipped {toolkit}: it is not installed")
            continue
        subprocess.run(
            [sys.executable, str(script), toolkit],
            env=app_env,
            timeout=10,
            check=True,
            capture_output=True,
        )
        verified = subprocess.run(
            [fixture, "verify-saved"], env=env, timeout=5, capture_output=True, text=True
        )
        if verified.returncode:
            raise RuntimeError(f"{toolkit}: {verified.stdout}")
        print(f"saved the clipboard of a {toolkit} application that quit")
        subprocess.run([fixture, "clear"], env=env, timeout=5, check=True)
    manager.stop()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, default=Path("bin"))
    parser.add_argument(
        "--idle-seconds", type=int, choices=range(0, 61), default=10, metavar="0..60"
    )
    parser.add_argument(
        "--observer-only",
        action="store_true",
        help="test the optional eepp-clipboard X11 observer and bounded transfers",
    )
    args = parser.parse_args()
    run(args.bin.resolve(), args.idle_seconds, args.observer_only)
