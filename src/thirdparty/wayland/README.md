# Wayland client headers

This directory contains the headers of the core client API, without the generated protocol code. The Wayland backend of the Clipboard module uses them. They come from the Wayland 1.26.0 headers installed by openSUSE's `wayland-devel` package and are unmodified. [License](COPYING)

Premake gives only that module access to these headers. It loads the system's `libwayland-client.so.0` at runtime.
