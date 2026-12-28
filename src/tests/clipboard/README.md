# SDL3 clipboard probe

Build from the repository root. The test programs are built by default on Linux and FreeBSD with the SDL3 backend. `--without-clipboard-probe` leaves them out. The Python runner requires Xvfb and Linux procfs for idle measurements.

```sh
premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 ninja
ninja -C make/linux release
python3 -u src/tests/clipboard/run-x11.py
```

The expected SDL results are those of SDL 3.4.22. The probe prints the SDL header and loaded library versions as integers, both expected to be 3004022. If multiple installations are present, point the compiler include path at the matching SDL3 headers and set the runtime library search path for the test. For example, a distribution install in `/usr/include/SDL3` and `/usr/lib64` alongside a different `/usr/local` build can be selected as follows.

```sh
probe_headers=$(mktemp -d)
ln -s /usr/include/SDL3 "$probe_headers/SDL3"
premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 ninja
CPATH="$probe_headers" ninja -C make/linux release
LD_LIBRARY_PATH=/usr/lib64 python3 -u src/tests/clipboard/run-x11.py
```

The runner allocates its own X display with TCP disabled. It prints expected SDL limitations alongside positive checks and exits on a missing expected observation. Use `--idle-seconds 0` to skip resource sampling. Use `--bin /path/to/bin` to select another build directory.

## Native observer tests

`--without-clipboard` leaves out the module, eeclip and every test program. `eepp-clipboard-driver` is built on every system, and the other test programs only on Linux and FreeBSD.

```sh
premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 ninja
ninja -C make/linux release
python3 -u src/tests/clipboard/run-x11.py --observer-only
```

The observer tests cover the windowless TrayLoop path, wake-up of a hidden SDL3 window through MainThreadExecutor, rapid reacquisitions, clear and owner loss, queued callback cancellation, missing XFixes, and X server disconnect. Tests use separate private displays for normal operation and for the missing-extension case.

The read suite uses the X11 fixture to exercise TARGETS inspection, privacy hint access, direct UTF-8 and STRING reads, and a 20 MiB INCR transfer. It checks byte and metadata limits, a successful zero-byte read, an invalid property format, a stalled INCR transfer, cancellation, and stale reads after the same window reacquires the selection. It verifies the fixture still owns the selection after each scenario.

The publication suite restores captured text after its publisher exits. The X11 fixture, a separate process, then requests TARGETS, TIMESTAMP, MULTIPLE and the text for each selection. An in-process requestor with its own X connection covers the remaining behavior:

- Targets and encodings for ASCII, ISO-8859-1 and other text, requests from before the acquisition, requestors that name no property or disappear, and MULTIPLE lists with failing or invalid entries.
- Attribution of the module's own writes, independent selections, 100 rapid replacements, and reading back published text.
- Several formats at once, files, and content over the size of a request, which goes in pieces with INCR, also to a requestor that stalls or disappears.
- Invalid UTF-8, oversized content and invalid selections, which must leave another owner or the previously published text in place.
- Replacement and clear by another client, a rival that acquires the selection continuously, publication during a stalled read, and release of both selections on stop.

Xvfb cannot disable BIG-REQUESTS, so the suite does not cover the smaller pieces of servers without it.

The manager suite hands content over to the observer with SAVE_TARGETS, with and without a list of formats, quits the owner, and reads the content again. It also covers a manager that already exists, and GTK and Qt applications that quit (`quittingapp.py`). It skips the toolkits that Python does not have.

## Wayland tests

```sh
python3 -u src/tests/clipboard/run-wayland.py
```

`waylandcompositor.py` is a small Wayland server that speaks the protocol itself. With it the tests cover both data control protocols and their versions, compositors without a protocol, a seat or a primary selection, seats that appear and disappear, devices that the compositor withdraws, owners and readers that stall or quit, refused publications, disconnection and idle use. The same exchange then runs with labwc and KWin and `wl-clipboard`, and Weston checks the unsupported case. Missing programs are skipped, and `--simulated-only` leaves these out. Everything runs in private directories without a session bus.

## Windows, macOS and Haiku tests

```sh
python3 src/tests/clipboard/run-native.py --eeclip
```

Two drivers exchange every kind of content, and a native program reads and writes it too. `--eeclip` also runs eeclip, hidden and with a profile of its own, and checks its history file. `--desktop` lets it show its tray icon and use its shortcut.

On macOS and Haiku the drivers and eeclip use a clipboard with the name in `EEPP_CLIPBOARD_NAME`, which only exists for tests. On Haiku, `--system-clipboard` adds the checks with the tool of the system, which only knows the system clipboard, and restores its content later. Windows has one clipboard per window station and the test replaces its content: run it in an SSH session, which has its own.

## Manual runs

Set `EEPP_CLIPBOARD_PROBE=isolated` only in a dedicated test session. Several modes replace the real clipboard of the desktop session they connect to. The probe never prints payloads. Supply a duration in seconds after the mode.

| Mode | Behavior |
| --- | --- |
| watch | Run the hidden eepp event wait. On external notifications, compare known synthetic formats and report match counts. |
| restore | Capture the known four-format test bundle and explicitly reoffer it once. |
| publish, burst, large | Publish the synthetic four-format bundle, write 32 variants quickly, or offer the 20 MiB test payload. |
| primary, read-primary | Publish or verify the synthetic PRIMARY text. |
| clear | Invoke the eepp CLIPBOARD clear operation. |
| video | Observe SDL clipboard events with video initialized and no SDL windows or renderer. |

For Wayland, run a private nested compositor with a separate XDG_RUNTIME_DIR and socket. Confirm its advertised clipboard protocols with wayland-info. Launch the probe in `watch` and `video` modes with SDL_VIDEO_DRIVER=wayland. Use an independent data-control client to publish a synthetic CLIPBOARD offer and another to read it. For the reference KWin run, the fixture was wl-clipboard 2.3.0. These commands assume the private compositor's socket is already selected by WAYLAND_DISPLAY.

```sh
EEPP_CLIPBOARD_PROBE=isolated SDL_VIDEO_DRIVER=wayland bin/eepp-clipboard-probe watch 10 &
wl-copy --foreground --type text/plain 'eepp wayland synthetic clipboard' &
fixture_pid=$!
for attempt in 1 2 3 4 5; do
    if test "$(timeout 1 wl-paste --no-newline --type text/plain 2>/dev/null)" = 'eepp wayland synthetic clipboard'; then
        echo 'Background CLIPBOARD bytes match'
        break
    fi
    sleep 0.2
done
kill "$fixture_pid"
wait
```

Repeat with `--primary` on both fixture commands for PRIMARY. Use WAYLAND_DEBUG=client on the synthetic fixture to confirm the protocol it binds. On the tested KWin virtual output the hidden window needed Mesa software EGL. The video-only mode needed no EGL surface. Clipboard utilities in these instructions are test fixtures.

## eeclip tests

The application test drives [eeclip](../../tools/eeclip/README.md) with keyboard input and independent X11 clients. It uses private displays, a temporary profile and synthetic text. It needs `Xvfb`, `xclip`, `xdotool`, `openbox`, `stalonetray` and `xev`, and the X11 fixture.

```sh
LD_LIBRARY_PATH=/usr/lib64 python3 -u src/tests/clipboard/run-eeclip.py
```

It covers capture, deduplication, search, restoration, pinning, the tray menu and its scrolling, the preferences window, the global shortcut, commands from later launches, images, styled text and files, their restoration, copies without format, secret and oversized copies, a stalled owner, applications that quit, persistence, the encrypted history with its password dialog, and a second display that shares the profile. Add `--idle-seconds 10` to sample the hidden application. The history has unit tests: `bin/unit_tests/eepp-unit_tests --filter='EEClipHistory.*'`.
