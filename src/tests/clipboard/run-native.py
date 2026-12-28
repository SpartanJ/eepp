#!/usr/bin/env python3
"""Test the Windows, macOS and Haiku clipboard backends with synthetic contents.

Two drivers share a clipboard, and a program of the system reads and writes it too. On macOS and
Haiku the drivers use a clipboard of their own. On Windows they use that of the session: run it where
nobody needs it, such as an SSH session, which has another one."""

import argparse
import ctypes
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unicodedata
import zlib

sys.dont_write_bytecode = True
TEXT = "text/plain;charset=utf-8"
STALE, TOO_LARGE, UNAVAILABLE = 5, 7, 0
WINDOWS, MACOS = sys.platform == "win32", sys.platform == "darwin"


def checksum(data):
    value = 1
    for byte in data:
        value = (value * 31 + byte) & 0xFFFFFFFF
    return value


def png(width, height, color):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    rows = (b"\0" + bytes(color) * width) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


class Driver:
    def __init__(self, program, env):
        self.process = subprocess.Popen([program], env=env, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.lines = []
        self.changed = threading.Condition()
        self.position = 0
        threading.Thread(target=self._read, daemon=True).start()
        self.expect(r"status=0 primary=0")
        self.expect(r"change clipboard generation=1 reason=0 .*")

    def _read(self):
        for line in self.process.stdout:
            with self.changed:
                self.lines.append(line.decode().strip())
                self.changed.notify_all()

    def send(self, command):
        self.process.stdin.write((command + "\n").encode())
        self.process.stdin.flush()

    def expect(self, pattern, timeout=8):
        """The next line that matches, after the previous one."""
        deadline = time.monotonic() + timeout
        with self.changed:
            while True:
                for index in range(self.position, len(self.lines)):
                    if match := re.fullmatch(pattern, self.lines[index]):
                        self.position = index + 1
                        return match
                if not self.changed.wait(deadline - time.monotonic()):
                    raise RuntimeError(f"Missing {pattern!r} in {self.lines[self.position:]}")

    def publish_formats(self, formats):
        pairs = " ".join(f"{name} {data.hex() or '-'}" for name, data in formats.items())
        self.send("publish-hex clipboard " + pairs)
        change = self.expect(r"change clipboard generation=(\d+) reason=1 owner=1 self=1")
        self.expect(f"publish generation={change[1]}")

    def expect_change(self, owner=1):
        self.expect(rf"change clipboard generation=\d+ reason={1 if owner else 2} owner={owner} self=0")

    def inspect(self):
        self.send("inspect clipboard")
        return self.expect(r"inspect formats=(.*)")[1].split(",")

    def read(self, name, expected=None):
        self.send(f"read {name} {32 * 1024 * 1024} 5000")
        match = self.expect(r"read bytes=(\d+) checksum=(\d+)")
        found = (int(match[1]), int(match[2]))
        if expected is not None and found != (len(expected), checksum(expected)):
            raise RuntimeError(f"{name}: read {found[0]} bytes instead of {len(expected)}")
        return found

    def stop(self):
        self.process.stdin.close()
        self.expect("stopped")
        assert self.process.wait(5) == 0


class WindowsClipboard:
    """Reads and writes the clipboard with Win32 calls."""

    def __init__(self, name):
        from ctypes import wintypes
        self.user, self.kernel = ctypes.WinDLL("user32"), ctypes.WinDLL("kernel32")
        self.user.GetClipboardData.restype = wintypes.HANDLE
        self.user.SetClipboardData.argtypes = [wintypes.UINT, wintypes.HANDLE]
        self.kernel.GlobalAlloc.restype = wintypes.HGLOBAL
        self.kernel.GlobalAlloc.argtypes = [wintypes.UINT, ctypes.c_size_t]
        self.kernel.GlobalLock.restype = ctypes.c_void_p
        for function in (self.kernel.GlobalLock, self.kernel.GlobalUnlock, self.kernel.GlobalSize):
            function.argtypes = [wintypes.HGLOBAL]
        self.kernel.GlobalSize.restype = ctypes.c_size_t

    def number(self, name):
        return name if isinstance(name, int) else self.user.RegisterClipboardFormatW(name)

    def open(self):
        while not self.user.OpenClipboard(None):
            time.sleep(0.01)

    def get(self, name):
        self.open()
        handle = self.user.GetClipboardData(self.number(name))
        data = b""
        if handle:
            data = ctypes.string_at(self.kernel.GlobalLock(handle), self.kernel.GlobalSize(handle))
            self.kernel.GlobalUnlock(handle)
        self.user.CloseClipboard()
        return data

    def set(self, formats):
        self.open()
        self.user.EmptyClipboard()
        for name, data in formats.items():
            handle = self.kernel.GlobalAlloc(2, len(data))
            ctypes.memmove(self.kernel.GlobalLock(handle), data, len(data))
            self.kernel.GlobalUnlock(handle)
            assert self.user.SetClipboardData(self.number(name), handle)
        self.user.CloseClipboard()

    def check(self, driver, directory):
        text, html = "línea\r\n漢字 📋", "<b>ñ</b>"
        driver.publish_formats({"text": text.encode(), "text/html": html.encode()})
        assert self.get(13).decode("utf-16-le").split("\0")[0] == text
        native = self.get("HTML Format")
        offsets = {key.decode(): int(value) for key, value in re.findall(rb"(\w+):(\d+)\r\n", native)
                   if key != b"Version"}
        assert native[offsets["StartFragment"]:offsets["EndFragment"]] == html.encode()
        assert native[offsets["StartHTML"]:offsets["EndHTML"]].startswith(b"<html>")
        print("ok: text and HTML for other applications", flush=True)

        image = png(3, 2, (10, 20, 30))
        driver.publish_formats({"image/png": image})
        assert self.get("PNG")[:len(image)] == image
        for number, size in ((17, 124), (8, 40)):  # CF_DIBV5, and CF_DIB made by the system.
            bitmap = self.get(number)
            assert struct.unpack("<Iii", bitmap[:12]) == (size, 3, 2), bitmap[:12]
            assert bitmap[-4 * 3 * 2:][:3] == bytes((30, 20, 10))
        print("ok: images for other applications", flush=True)

        files = [str(directory / name) for name in ("a b.txt", "ñ.txt")]
        uris = "".join(Path(file).as_uri() + "\r\n" for file in files).encode()
        driver.publish_formats({"text/uri-list": uris, "application/x-kde-cutselection": b"1"})
        native = self.get(15)
        assert native[struct.unpack("<I", native[:4])[0]:].decode("utf-16-le").split("\0")[:2] == files
        assert struct.unpack("<I", self.get("Preferred DropEffect")[:4])[0] == 2
        print("ok: files for other applications", flush=True)

        fragment = b"<i>x</i>"
        page = b"<html><body><!--StartFragment-->" + fragment + b"<!--EndFragment--></body></html>"
        header = ("Version:0.9\r\nStartHTML:%08d\r\nEndHTML:%08d\r\n"
                  "StartFragment:%08d\r\nEndFragment:%08d\r\n")
        start = len(header % (0, 0, 0, 0))
        begin = start + page.index(fragment)
        self.set({13: "x\r\ny\0".encode("utf-16-le"), "Rich Text Format": b"{\\rtf1 x}\0",
                  "HTML Format": (header % (start, start + len(page), begin, begin + len(fragment)))
                  .encode() + page + b"\0", "ExcludeClipboardContentFromMonitorProcessing": b"1"})
        driver.expect_change()
        formats = driver.inspect()
        assert set(formats) == {TEXT, "text/html", "text/rtf",
                                "ExcludeClipboardContentFromMonitorProcessing"}, formats
        driver.read(TEXT, b"x\r\ny")
        driver.read("text/html", page)
        driver.read("text/rtf", b"{\\rtf1 x}")
        print("ok: text, HTML and RTF of other applications", flush=True)

        pixels = bytes((30, 20, 10, 0)) * 6
        self.set({8: struct.pack("<IiiHHIIiiII", 40, 3, 2, 1, 32, 0, len(pixels), 0, 0, 0, 0) + pixels})
        driver.expect_change()
        assert driver.inspect() == ["image/png"]
        assert driver.read("image/png")[0] > 50
        print("ok: bitmaps of other applications", flush=True)

        names = "".join(file + "\0" for file in files) + "\0"
        self.set({15: struct.pack("<IiiII", 20, 0, 0, 0, 1) + names.encode("utf-16-le"),
                  "Preferred DropEffect": struct.pack("<I", 5)})
        driver.expect_change()
        driver.read("text/uri-list") if driver.inspect() else None
        driver.read("application/x-kde-cutselection", b"0")
        print("ok: files of other applications", flush=True)
        self.set({})
        driver.expect_change(owner=0)
        print("ok: an empty clipboard", flush=True)


class MacClipboard:
    """Reads and writes the pasteboard with JavaScript for Automation."""

    def __init__(self, name):
        self.name = name

    def run(self, script, *arguments):
        prelude = ("ObjC.import('AppKit'); function run(argv) { const board = "
                   "$.NSPasteboard.pasteboardWithName(argv[0]); ")
        return subprocess.run(["osascript", "-l", "JavaScript", "-e", prelude + script + " }",
                               self.name, *arguments], check=True, capture_output=True,
                              timeout=20).stdout.decode().rstrip("\n")

    def get(self, name):
        data = self.run("const data = board.dataForType(argv[1]); return data.isNil() ? '' : "
                        "data.base64EncodedStringWithOptions(0).js;", name)
        import base64
        return base64.b64decode(data)

    def set(self, formats):
        import base64
        self.run("board.clearContents; const all = JSON.parse(argv[1]); for (const name in all) { "
                 "board.addTypesOwner($([name]), $()); board.setDataForType($.NSData.alloc."
                 "initWithBase64EncodedStringOptions(all[name], 0), name); }",
                 json.dumps({name: base64.b64encode(data).decode() for name, data in formats.items()}))

    def check(self, driver, directory):
        text, html = "línea\n漢字 📋\0x", "<b>ñ</b>"
        driver.publish_formats({"text": text.encode(), "text/html": html.encode(),
                                "org.nspasteboard.source": b"eepp"})
        assert self.get("public.utf8-plain-text") == text.encode()
        assert self.get("public.html") == html.encode()
        assert self.get("org.nspasteboard.source") == b"eepp"
        print("ok: text and HTML for other applications", flush=True)
        image = png(3, 2, (10, 20, 30))
        driver.publish_formats({"image/png": image})
        assert self.get("public.png") == image
        tiff = self.get("public.tiff")
        assert tiff[:2] in (b"MM", b"II")
        print("ok: images for other applications", flush=True)
        files = [directory / name for name in ("a b.txt", "ñ.txt")]
        uris = "".join(file.as_uri() + "\r\n" for file in files).encode()
        driver.publish_formats({"text": b"files", "text/uri-list": uris})
        found = self.run("return board.readObjectsForClassesOptions($([$.NSURL]), $()).js"
                         ".map(url => url.path.js).join('\\n');")
        assert unicodedata.normalize("NFC", found).split("\n") == [str(file) for file in files], found
        print("ok: files for other applications", flush=True)

        self.set({"public.utf8-plain-text": "ñ".encode(), "public.rtf": b"{\\rtf1 x}",
                  "org.nspasteboard.ConcealedType": b""})
        driver.expect_change()
        formats = driver.inspect()
        assert {TEXT, "text/rtf", "org.nspasteboard.ConcealedType"} <= set(formats), formats
        driver.read(TEXT, "ñ".encode())
        driver.read("text/rtf", b"{\\rtf1 x}")
        self.set({"public.tiff": tiff})
        driver.expect_change()
        assert "image/png" in driver.inspect()
        assert driver.read("image/png")[0] > 50
        print("ok: text and images of other applications", flush=True)
        self.run("board.clearContents;")
        driver.expect_change(owner=0)
        print("ok: an empty clipboard", flush=True)


class HaikuClipboard:
    """Uses the tools of the system, which only work with the system clipboard."""

    def __init__(self, name):
        pass

    def tool(self, *arguments):
        return subprocess.run(["clipboard", *arguments], check=True, capture_output=True).stdout

    def check(self, driver, directory):
        saved = directory / "saved"
        self.tool("--save=" + str(saved))
        driver = Driver(driver.process.args[0], os.environ)
        try:
            self.exchange(driver, directory)
        finally:
            driver.stop()
            self.tool("--load=" + str(saved))

    def exchange(self, driver, directory):
        text = "línea\n漢字 📋"
        driver.publish_formats({"text": text.encode()})
        assert self.tool("--print").decode().rstrip("\n") == text
        self.tool("--copy=" + text)
        driver.expect_change()
        assert TEXT in driver.inspect()
        driver.read(TEXT, text.encode())
        print("ok: text of and for other applications", flush=True)
        self.tool("--clear")
        driver.expect_change(owner=0)
        print("ok: an empty clipboard", flush=True)


def exchange(first, second, directory):
    """The drivers see each other's contents."""
    # macOS decomposes the characters of file names.
    names = ("a b.txt", unicodedata.normalize("NFD" if MACOS else "NFC", "ñ.txt"))
    files = "".join((directory / name).as_uri() + "\r\n" for name in names).encode()
    if WINDOWS:
        # eepp writes the drive in lowercase.
        files = re.sub(rb"file:///[A-Z]:", lambda match: match[0].lower(), files)
    contents = [
        {"text": "línea\n漢字 📋".encode()},
        {"text": b""},
        {"text": b"styled", "text/html": b"<b>styled</b>", "text/rtf": b"{\\rtf1 styled}"},
        {"image/png": png(300, 200, (200, 100, 50))},
        {"text/uri-list": files},
        {"text": b"x" * 3_000_000, "application/x-synthetic": bytes(range(256))},
    ]
    if not WINDOWS and not MACOS:
        contents.pop(1)  # Haiku has no empty contents.
    if not MACOS:
        contents.append({"text/uri-list": files, "application/x-kde-cutselection": b"1"})
    for publisher, reader in ((first, second), (second, first)):
        for formats in contents:
            publisher.publish_formats(formats)
            reader.expect_change()
            offered = reader.inspect()
            for name, data in formats.items():
                name = TEXT if name == "text" else name
                assert name in offered, (name, offered)
                if name == "text/html" and WINDOWS:
                    assert reader.read(name)[0] > len(data)
                else:
                    reader.read(name, data)
    print("ok: both drivers exchange every kind of content", flush=True)

    first.send("publish clipboard old")
    first.expect(r"publish generation=\d+")
    second.expect_change()
    second.inspect()
    first.send("publish clipboard new")
    first.expect(r"publish generation=\d+")
    second.expect_change()
    second.send(f"read {TEXT}")
    second.expect(f"read error={STALE}")
    second.inspect()
    second.read(TEXT, b"new")
    second.send(f"read {TEXT} 2")
    second.expect(f"read error={TOO_LARGE}")
    first.send("publish primary text")
    first.expect(f"publish error={UNAVAILABLE}")
    print("ok: old offers, limits and the missing selection", flush=True)


def eeclip(program, driver_program, env, directory, desktop):
    """The application captures, stores and restores, with a profile of its own. Its window stays
    hidden."""
    profile = directory / "profile"
    env = dict(env, EEPP_WINDOW_HIDDEN="1", HOME=str(profile), APPDATA=str(profile),
               XDG_CONFIG_HOME=str(profile / "config"), XDG_DATA_HOME=str(profile / "data"))
    settings = (profile if WINDOWS else profile / "Library/Application Support" if MACOS
                else profile / "config/settings") / "eeclip"
    history = (settings if WINDOWS or MACOS else profile / "data/eeclip") / "history.json"
    settings.mkdir(parents=True)
    enabled = str(desktop).lower()
    (settings / "eeclip.ini").write_text(
        f"[history]\nsave=true\n[desktop]\ntray={enabled}\nuse_shortcut={enabled}\n")
    driver = Driver(driver_program, env)

    def entries():
        try:
            return json.loads(history.read_text(encoding="utf-8"))["entries"]
        except (OSError, ValueError):
            return []

    def wait(count):
        deadline = time.monotonic() + 15
        while len(entries()) != count:
            assert time.monotonic() < deadline, f"{len(entries())} entries instead of {count}"
            time.sleep(0.05)

    def start():
        return subprocess.Popen([program, "--tray"], env=env)

    def quit(process):
        assert process.poll() is None
        assert subprocess.run([program, "--quit"], env=env, timeout=20).returncode == 0
        assert process.wait(20) == 0

    process = start()
    try:
        contents = [
            {"text": b"styled", "text/html": b"<b>styled</b>"},
            {"image/png": png(300, 200, (200, 100, 50))},
            {"text/uri-list": ((directory / "a b.txt").as_uri() + "\r\n").encode()},
            {"text": "línea 漢字".encode()},
        ]
        # It also captures what the clipboard had when it started.
        wait(1)
        for number, formats in enumerate(contents):
            driver.publish_formats(formats)
            wait(number + 2)
        secret = {"text": b"concealed", "org.nspasteboard.ConcealedType": b"1",
                  "ExcludeClipboardContentFromMonitorProcessing": b"1"}
        driver.publish_formats(secret)
        time.sleep(1.5)
        wait(len(contents) + 1)
        assert "concealed" not in history.read_text(encoding="utf-8")
        quit(process)
        print("ok: eeclip captures and saves text, images and files, and ignores secrets", flush=True)
        saved = history.read_text(encoding="utf-8")
        process = start()
        driver.publish_formats({"text": b"another"})
        wait(len(contents) + 2)
        quit(process)
        assert all(entry in entries() for entry in json.loads(saved)["entries"])
        print("ok: eeclip loads its history", flush=True)
    finally:
        if process.poll() is None:
            process.kill()
        driver.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin-dir", type=Path, default=Path("bin"))
    parser.add_argument("--system-clipboard", action="store_true",
                        help="on Haiku, use the system clipboard too, and restore it later")
    parser.add_argument("--eeclip", action="store_true", help="test eeclip too")
    parser.add_argument("--desktop", action="store_true",
                        help="let eeclip show its tray icon and use its global shortcut")
    args = parser.parse_args()
    program = str((args.bin_dir / ("eepp-clipboard-driver" + (".exe" if WINDOWS else ""))).resolve())
    name = f"eepp-clipboard-test-{os.getpid()}"
    env = dict(os.environ, EEPP_CLIPBOARD_NAME=name)
    native = (WindowsClipboard if WINDOWS else MacClipboard if MACOS else HaikuClipboard)(name)
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary).resolve()
        for file in ("a b.txt", "ñ.txt"):
            (directory / file).touch()
        first, second = Driver(program, env), Driver(program, env)
        exchange(first, second, directory)
        second.stop()
        if WINDOWS or MACOS or args.system_clipboard:
            native.check(first, directory)
        first.publish_formats({"text": b"kept"})
        first.stop()
        third = Driver(program, env)
        third.inspect()
        third.read(TEXT, b"kept")
        third.stop()
        if args.eeclip:
            suffix = ".exe" if WINDOWS else ""
            eeclip(str((args.bin_dir / ("eeclip" + suffix)).resolve()), program, env, directory,
                   args.desktop)
        print("ok: the contents stay after the application quits", flush=True)
    print("native clipboard: all checks passed")


if __name__ == "__main__":
    main()
