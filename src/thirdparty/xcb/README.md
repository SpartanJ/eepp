# XCB client headers

This directory contains the public client headers needed by the X11 backends of the Clipboard, Global Shortcuts and System Tray modules, including their transitive includes. They come from the libxcb 1.17.0 headers installed by openSUSE's `libxcb-devel` package and are unmodified. [License](COPYING)

Premake gives only those modules and their tests access to these headers. They load the system's `libxcb.so.1`, `libxcb-xfixes.so.0` and `libxcb-xkb.so.1` at runtime, through `src/modules/xcb/`.
