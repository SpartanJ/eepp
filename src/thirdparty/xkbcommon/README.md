# xkbcommon client headers

This directory contains the public client headers needed by the X11 backend of the Global Shortcuts module, including their transitive includes. They come from the libxkbcommon 1.13.2 headers installed by openSUSE's `libxkbcommon-devel` and `libxkbcommon-x11-devel` packages and are unmodified. [License](LICENSE)

Premake gives only that module and its tests access to these headers. The module loads the system's `libxkbcommon.so.0` and `libxkbcommon-x11.so.0` at runtime.
