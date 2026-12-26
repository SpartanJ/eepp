#!/usr/bin/env python3
"""Exercise the release SystemAudio client with a private PulseAudio server and pactl oracle."""

import argparse
from array import array
from contextlib import ExitStack
import json
import math
import os
from pathlib import Path
import queue
import shutil
import subprocess
import tempfile
import threading
import time


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=4)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def wait_for(predicate, label):
    end = time.monotonic() + 8
    while time.monotonic() < end:
        if predicate():
            return
        time.sleep(0.05)
    raise RuntimeError(label)


def lines_from(stream):
    result = queue.Queue()

    def drain():
        with stream:
            for line in stream:
                result.put(line.strip())
        result.put(None)

    threading.Thread(target=drain, daemon=True).start()
    return result


def run(args, directory, cleanup):
    socket = directory / "pulse.sock"
    cookie = directory / "cookie"
    cookie.write_bytes(os.urandom(256))
    environment = dict(os.environ, PULSE_SERVER=f"unix:{socket}",
                       PULSE_RUNTIME_PATH=str(directory), PULSE_STATE_PATH=str(directory),
                       PULSE_CONFIG_PATH=str(directory), PULSE_CLIENTCONFIG=str(directory / "client.conf"),
                       PULSE_COOKIE=str(cookie),
                       EEMIX_TEST_PRIVATE="1", LC_ALL="C")
    (directory / "client.conf").write_text("autospawn = no\n", encoding="utf-8")
    config = directory / "server.pa"
    config.write_text(
        f"load-module module-native-protocol-unix socket={socket} auth-cookie={cookie}\n"
        "load-module module-null-sink sink_name=eemix_first channels=2\n"
        "load-module module-null-sink sink_name=eemix_second channels=2\n"
        "set-default-sink eemix_first\n"
        "set-default-source eemix_first.monitor\n",
        encoding="utf-8",
    )
    log = cleanup.enter_context((directory / "server.log").open("w+"))

    def pactl(*arguments, check=True):
        return subprocess.run(["pactl", *arguments], env=environment, text=True,
                              capture_output=True, check=check, timeout=4)

    def start_server():
        process = subprocess.Popen(
            ["pulseaudio", "-nF", str(config), "--daemonize=no", "--use-pid-file=no",
             "--exit-idle-time=-1", "--log-target=stderr"],
            env=environment, stdout=log, stderr=log,
        )
        cleanup.callback(stop, process)
        wait_for(lambda: pactl("info", check=False).returncode == 0, "Private server did not start")
        return process

    subprocess.run([args.client, "--disconnected"], env=environment, check=True, timeout=15)
    if shutil.which("cc"):
        # An incomplete ABI in a private search path exercises essential-symbol rejection.
        stub = directory / "empty.c"
        stub.write_text("int eemix_test_placeholder;\n", encoding="utf-8")
        subprocess.run(["cc", "-shared", "-fPIC", str(stub), "-o", str(directory / "libpulse.so.0")],
                       check=True, timeout=10)
        subprocess.run([args.client, "--unavailable"], env=dict(environment, LD_LIBRARY_PATH=str(directory)),
                       check=True, timeout=15)
    else:
        print("SKIP missing-symbol test (cc unavailable)")

    server = start_server()
    player = subprocess.Popen(
        ["pacat", "--playback", "--raw", "--format=s16le", "--rate=48000", "--channels=2",
         "--client-name=eemix playback", "--device=eemix_first"],
        env=environment, stdin=subprocess.PIPE, stderr=log,
    )
    cleanup.callback(stop, player)

    def tone():
        chunk = array("h")
        for i in range(480):
            level = int(12000 * math.sin(2 * math.pi * 500 * i / 48000))
            chunk.extend((level, level))
        data = chunk.tobytes()
        if os.sys.byteorder == "big":
            chunk.byteswap()
            data = chunk.tobytes()
        try:
            with player.stdin:
                while True:
                    player.stdin.write(data)
        except BrokenPipeError:
            pass

    threading.Thread(target=tone, daemon=True).start()
    recording = subprocess.Popen(
        ["pacat", "--record", "--raw", "--client-name=eemix recording",
         "--device=eemix_first.monitor"], env=environment, stdout=subprocess.DEVNULL, stderr=log,
    )
    cleanup.callback(stop, recording)
    client = subprocess.Popen([args.client, "--isolated"], env=environment, text=True,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    cleanup.callback(stop, client)
    lines = lines_from(client.stdout)

    def phase(name):
        observed = lines.get(timeout=18)
        if observed != name:
            raise RuntimeError(f"Expected {name}, got {observed!r}, exit={client.poll()}")

    def state(kind):
        return json.loads(pactl("-f", "json", "list", kind).stdout)

    def meters():
        return [stream for stream in state("source-outputs")
                if stream["properties"].get("media.name") == "eepp SystemAudio peak meter"]

    phase("retired")
    wait_for(lambda: not meters(), "Peak streams leaked while being created")
    client.stdin.write("controls\n")
    client.stdin.flush()
    phase("scaled")
    sink = next(sink for sink in state("sinks") if sink["name"] == "eemix_first")
    values = [channel["value"] for channel in sink["volume"].values()]
    if abs(values[0] - 39322) > 1 or abs(values[1] - 19661) > 1:
        raise RuntimeError(f"Unexpected independently read stereo volumes {values}")
    client.stdin.write("balance\n")
    client.stdin.flush()
    phase("metering")
    wait_for(lambda: len(meters()) == 3, "Expected three native meters")
    client.stdin.write("release\n")
    client.stdin.flush()
    phase("released")
    wait_for(lambda: not meters(), "Peak streams leaked after last release")
    pactl("set-sink-mute", "eemix_first", "1")
    stop(player)
    stop(recording)
    phase("external")
    stop(server)
    phase("disconnected")
    start_server()
    phase("reconnected")
    client.stdin.close()
    if client.wait(timeout=8) != 0:
        raise RuntimeError("Integration client failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, default=Path("bin/unit_tests/eepp-systemaudio-integration"))
    args = parser.parse_args()
    args.client = args.client.resolve()
    missing = [name for name in ("pulseaudio", "pactl", "pacat") if not shutil.which(name)]
    if missing:
        print("SKIP private PulseAudio integration (missing " + ", ".join(missing) + ")")
        return 77
    with tempfile.TemporaryDirectory(prefix="eemix-pulse-") as temp:
        directory = Path(temp)
        try:
            with ExitStack() as cleanup:
                run(args, directory, cleanup)
        except Exception:
            log = directory / "server.log"
            if log.exists():
                print(log.read_text()[-6000:])
            raise
    print("PASS private PulseAudio integration")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
