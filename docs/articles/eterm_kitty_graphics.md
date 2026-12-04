# eterm Kitty graphics protocol

eterm implements the terminal-receiver side of the Kitty graphics protocol. Protocol parsing,
decoding, image storage, placement state, animation, and terminal lifecycle integration run on the
terminal worker. The UI thread consumes immutable placement metadata and an ordered pixel-update
stream, and exclusively owns the OpenGL texture cache.

## Supported features

- direct RGB and RGBA transmission, including chunking and zlib compression;
- POSIX shared-memory transmission, including byte offsets and explicit sizes;
- PNG transmission;
- image IDs, image numbers, placement IDs, source cropping, cell geometry, and pixel offsets;
- root-image rectangle updates, animation frames, frame composition, and animation control;
- deletion selectors, quiet modes, capability queries, storage quotas, usage hints, and eviction;
- primary/alternate-screen state, reset, clear, scrolling, margins, scrollback, and resize;
- Unicode placeholder placements (U+10EEEE and Kitty's combining-diacritic encoding);
- relative placements, including parent validation, cycle detection, and descendant movement;
- terminal pixel-size queries and SGR pixel mouse coordinates.

Local file and temporary-file transfer media are intentionally not enabled. POSIX shared-memory
objects are opened read-only and immediately unlinked as required by the protocol. Direct
transmission remains the portable path and works through SSH.

## UI scale for terminal applications

An eepp application running in terminal mode can query eterm for the scale of the scene displaying
it. On Linux and BSD, automatic terminal fallback uses the same probe to confirm graphics support
and read the scale before entering the alternate screen. The probe is a standard Kitty direct RGB query
with a reserved ID and a version marker. It leaves no image on screen or in the graphics cache.
Eterm includes `eepp-scale` in the reply as an integer in millionths of the effective UI scale.
The terminal font size is independent.

This also works through SSH when the session forwards graphics queries and replies. An explicit
application scale, including `EEPP_PIXEL_DENSITY`, takes precedence. When the terminal provides no
scale, Auto uses 1×. With explicit terminal mode, a valid reply after the 150 ms startup wait can
still update the application. Automatic fallback requires a successful reply within the deadline.
The application requests the scale once per launch.

The application draws into an OpenGL framebuffer and sends its pixels over the terminal
connection. The remote host creates the OpenGL context. With access to a macOS graphical
session, explicit terminal mode uses a hidden Cocoa window for that context, including when
the SSH client is on Linux or BSD. Automatic fallback needs a renderer that can start without
a graphical session.

## Resource and threading behavior

Decoded root images are stored as premultiplied-independent RGBA8 CPU buffers on the worker. GPU
textures exist only on the UI/GL thread. Incremental updates carry monotonically increasing sequence
numbers. A queue overflow triggers a replay of the worker's current state. The replay shares pixel
buffers and uploads them in bounded batches, with an exception for a single large frame. The last
displayed images stay visible until the replacement uploads successfully. Image count, placement
count, APC size, decoded transfer size, and total image storage are bounded. Unreferenced images are
evicted oldest-first when storage is needed.

Graphics follow the same presentation cadence and DEC synchronized-update boundary as text. A
placement anchored in normal-screen history moves with terminal scrolling and is projected into the
current scrollback viewport. Margin scrolling clips or removes only placements wholly participating
in the scrolled region. Resize preserves screen-coordinate placements and reflows Unicode placeholder
metadata with its text cells.

## Compatibility testing

The eterm unit suite covers fragmented APC input, malformed/fuzzed commands, raw/zlib/PNG transfer,
independent image namespaces, replacement, partial updates, placement geometry, scrolling and
scrollback, screen lifecycle, animation, Unicode placeholders, relative placement graphs, ordered
worker/UI delivery, queue overflow, and resynchronization.
