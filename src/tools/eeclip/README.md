# eeclip

eeclip keeps a searchable history of copied text and restores any entry to the clipboard. It works on Linux, in X11 sessions and with the Wayland compositors that let applications manage the clipboard.

## Build and run

```sh
premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 ninja
ninja -C make/linux eeclip_release_x86_64
bin/eeclip
```

eeclip is built by default with the SDL3 backend. It needs no extra development packages: it loads `libxcb` and `libxcb-xfixes`, or `libwayland-client`, at runtime. To leave it out, use `--without-clipboard`.

eeclip starts in the system tray. If the tray icon is turned off, or the desktop has no tray, it opens the menu in the center of the screen instead.

| Option | Action |
| --- | --- |
| `--show` | Open the menu in the center of the screen |
| `--tray` | Never open the menu at the start |
| `--toggle` | Open or close the menu at the pointer, for a shortcut configured in your window manager |
| `--preferences` | Open the preferences |
| `--quit` | Quit the running instance |

To start it with your desktop, turn on **Start with the session** in the preferences.

Each display runs one instance. Later launches pass their option to it, and a launch without options opens its menu.

## Use

Click the tray icon, or press **Ctrl+Alt+V** to open the menu at the pointer. It has the whole history, with pinned entries first. Scroll it with the wheel, the scroll bar or the keyboard, or type to search.

The menu grows up to 20 rows before it scrolls. Set from 5 to 30 in the preferences. It never takes more height than the display has, and its options stay in view.

| Key or button | Action |
| --- | --- |
| Up, Down, Page Up, Page Down | Move the selection |
| Enter, or click | Copy the entry and close the menu |
| Ctrl+P | Pin or unpin. Pinned entries stay first and never expire |
| Shift+Delete | Remove the entry |
| Escape | Empty the search, then close the menu |
| Right click | Show every action, including a copy to the selection that middle click pastes |

A right click on the tray icon shows only the options.

**Interface Settings…** in the preferences sets the theme, fonts, scale and renderer, with the same options as eemix. Your own themes go in `$XDG_CONFIG_HOME/eeclip/themes`.

eeclip serves the text it restores. Quitting eeclip empties the clipboard if it still holds a restored entry.

## Privacy

- Text that a password manager marks with `x-kde-passwordManagerHint` is not read. Applications that do not set the hint cannot be recognized.
- **Pause** stops the capture. What you copy while paused is not added later.
- The history stays in memory and is lost when eeclip quits, pinned entries included. Turn on **Keep the history after quitting** to save it, unencrypted, in `$XDG_DATA_HOME/eeclip/history.json` (`~/.local/share/eeclip/history.json`), which only your user can read. Turning it off again deletes the file.
- Selected text is captured only if you enable it in the preferences.

## Limits

- Only text is captured. Copying files or images is not supported, and restoring a copied path pastes text.
- A copy can take up to 1 MiB, and the history up to 16 MiB. The history keeps 100 entries by default, from 5 to 1,000, without counting the pinned ones.
- Wayland compositors need `ext-data-control-v1` or `zwlr-data-control-v1`. KDE Plasma and labwc have them. eeclip shows a message in the menu if the compositor has neither.
- On Wayland the compositor chooses where the windows open, so the menu does not follow the pointer or the tray icon.

Preferences are stored in `$XDG_CONFIG_HOME/eeclip/eeclip.ini`.
