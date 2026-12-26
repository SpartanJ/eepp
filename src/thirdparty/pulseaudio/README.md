# PulseAudio client headers

This directory contains the public client headers needed by the SystemAudio backend, including their transitive includes. They come from the PulseAudio 17.0 headers installed by openSUSE's `libpulse-devel` package. The header files retain their upstream license notices. [License](LGPL)

Premake gives only the PulseAudio backend's module access to these headers. SystemAudio loads the system's `libpulse.so.0` at runtime.
