# eemix

eemix controls outputs, inputs, per-application playback and recording, device routing, and card profiles. It works with PulseAudio or a running PipeWire session that provides `pipewire-pulse`.

## Build and run

Build eemix with the normal eepp SDL3 configuration. Linux and FreeBSD builds use the bundled PulseAudio client headers. Builds for other platforms show an unsupported-platform message and are not packaged.

```sh
premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 ninja
ninja -C make/linux eemix_release_x86_64
bin/eemix
```

On FreeBSD, run `premake4 --disable-static-build --with-backend=SDL3 gmake` followed by `gmake -C make/bsd config=release eemix`. Pass `--without-systemaudio` to omit eemix and SystemAudio from the build.

The runtime dependency is **libpulse.so.0** (`libpulse0` on Debian and Ubuntu, `pulseaudio-libs` on Fedora, `libpulse` on Arch, `libpulse0` on openSUSE, and `audio/pulseaudio` on FreeBSD). The user session must supply a compatible server. Linux and FreeBSD release archives use the existing `projects/<platform>/build.app.sh eemix` packager. The archive's `eemix` launcher sets its local eepp and SDL library paths. Linux AppImages use the same staging directory. Both use the system libpulse.

Enable **Start in the system tray** under **Preferences → Desktop** to keep the main window hidden on normal launches when a tray host is available. **Keep mixer in the system tray when closed** controls what happens when you close the window. Use `eemix --show` or **Open Mixer** from the tray to open the main window explicitly.

Use `eemix --tray` for a tray launch, `eemix --preferences` to open preferences, or `eemix --quit` to exit the current session's instance. To start with your session, add `eemix --tray` to your desktop's startup settings. Preferences persist geometry, the selected view, display options, and keys. The audio server owns the mixer settings.

Open **Preferences → Interface Settings** to configure the theme, color scheme, fonts, scaling, renderer, and desktop launcher.

**Preferences → Volume** lets you choose and preview a synthesized feedback sound. Pop is enabled by default. Feedback plays after an accepted volume change from a mixer slider, the tray wheel, or a volume shortcut. Choose **None** to turn it off.

## Desktop behavior

The XEmbed tray opens a compact mixer beside its activation point. **Preferences → Desktop → Maximum tray popup width** defaults to 460 dp. The popup fits within the monitor's work area. StatusNotifierItem hosts can supply an activation token and a menu, but their coordinates are not reliably a window anchor. eemix opens the main mixer when activated through StatusNotifierItem. A future shared tray API could report the coordinate space and whether a backend supplies a reliable anchor. The volume overlay uses a non-focusable utility window. Wayland leaves its placement to the compositor.

Volume Up, Volume Down, and Mute request their XF86 bindings. Microphone mute defaults to Ctrl+Shift+F12. Preferences show registration errors and let you change or disable the bindings. Enable or disable boosting, choose a volume step, and configure mute preservation there. The peak meters subscribe only for onscreen rows on the active mixer tab or open tray popup. Recording-specific peak meters are unavailable. Enable monitor sources to see them as inputs and display recording streams routed through them.

## Tests

Run `bin/unit_tests/eepp-unit_tests --filter='SystemAudio.*'` and `bin/unit_tests/eepp-unit_tests --filter='MixerController.*'` on any backend. The PulseAudio integration harness uses a disposable server with two null sinks, a private Unix socket and no physical devices. It requires `pulseaudio`, `pactl` and `pacat`.

```sh
ninja -C make/linux eepp-systemaudio-integration_release_x86_64
projects/scripts/eemix-pulse-integration.py
```

See the [SystemAudio module contract](../../modules/systemaudio/README.md) for the public API lifecycle and native backend behavior.

## Validation

- Linux x86-64 release build with Premake 5, Premake 4 gmake generation and a dry run, the backend-independent unit build, and the ordinary eepp, ecode, eefm, eproc, and eterm targets with SystemAudio disabled. A Linux AppImage and tar archive were generated, and the packaged launcher ran.
- The release unit suite passed 3,155 tests. The isolated PulseAudio 17 test passed under normal execution and Valgrind. It covers stereo scaling and zero-volume recovery, input and output mute, defaults, routing, notifications, reconnect, missing-server and missing-symbol diagnostics, and 100 immediate meter releases during stream creation. The mock suite exercises 100 start/stop cycles.
- Openbox and stalonetray under Xvfb verified keyboard volume control, OSD dismissal, horizontal tray sliders, hide/reopen/quit, and 100 popup open/close cycles with stable window count and zero peak streams after dismissal. The hidden tray recorded zero process CPU ticks over three seconds and about 245 MiB RSS after an overlay had been shown, measured through procfs with the software renderer. GPU VRAM and a hardware-rendered resource baseline remain unmeasured.
- Headless Weston verified native Wayland launch, the main-window fallback when a tray host is absent, and IPC quit. The standalone X11 shortcut suite timed out on a keyboard-layout change in both the modified library and an unmodified baseline. The mixer shortcut activation check passed on the private Openbox session.
- FreeBSD project generation was checked. Native FreeBSD builds, PipeWire compatibility, Wayland portal shortcut grants, and physical-device profile and port changes remain to be tested. MPRIS is deferred.
