# Native per-pixel window transparency (SDL3 proof of concept)

This experimental API is intended for transparent terminal backgrounds, native utility
popups and desktop widgets. It is not a compositor, a window manager, a layer-shell
implementation, a blur effect or an input-shaping API.

## Use

```cpp
WindowSettings settings( 420, 280, "Transparent",
						 WindowStyle::Borderless | WindowStyle::Resize | WindowStyle::Transparent,
						 WindowBackend::SDL3 );
auto* win = Engine::instance()->createWindow( settings, ContextSettings::desktop2D( true ) );
if ( !win || !win->isOpen() )
	return EXIT_FAILURE;

// A transparent window initially clears to transparent black.
win->setClearColor( Color( 28, 32, 40, 160 ) );
win->clear();
// Draw existing straight-alpha textures, text and primitives using BlendMode::Alpha().
win->display();
```

`setClearColor()` takes a straight color and multiplies its RGB by alpha for the GL clear.
`getClearColor()` returns the original straight value. An `RGB` converts to an opaque
`Color`, and windows that are not transparent ignore the alpha and stay opaque. Call it with
the intended window context current.

The default blend mode accumulates straight-alpha sources into a **premultiplied**
destination. A texture that already contains accumulated premultiplied pixels must be
drawn with:

```cpp
const BlendMode premultiplied( BlendMode::Factor::One,
							  BlendMode::Factor::OneMinusSrcAlpha );
fbo->getTexture()->drawFast( 0, 0, 0, Vector2f::One, Color::White, premultiplied );
```

The existing generic FBO draw contract is unchanged. Texture-backed SceneNode and
UIWindow caches use premultiplied compositing only when drawing to an explicitly
transparent native window; the separate raw color-buffer blit is still a copy.
RGBA framebuffer readback is raw premultiplied data, not straight-alpha PNG data.
LCD subpixel text uses grayscale coverage on transparent windows.

`UIApplication` creates an opaque window when a transparent one is not available. eterm asks
for a transparent window only when its "Background Opacity" setting (`background_opacity` in
the `terminal` section of config.cfg, or in `quake` for Quake mode, which has its own value)
is below 100 at startup. Only the default background of
the terminals is translucent: it replaces the interface behind it, while the tab bar, menus
and dialogs stay opaque. `TerminalDisplay::setBackgroundOpacity()` provides the same to other
applications. Without an X11 compositor a translucent background looks darker, not transparent.

On SDL3/X11 the backend attempts to verify the native visual using XRender, asks the
compositor not to bypass this window, and warns if the compositor selection has no
owner. No mandatory X11 link dependency is added. Do not equate a successful SDL flag
or a positive GL_ALPHA_SIZE with working desktop composition. If actual alpha support
is missing, creation fails; if platform verification is unavailable, a warning is
logged. SDL2 is not a supported transparent-window backend in this experiment.

## Build the example

The SDL3 desktop example is registered in both Premake 4 and Premake 5 as
`eepp-window-transparency` for Linux, FreeBSD, Windows and macOS. On Linux, from
the repository root, with SDL3 installed:

```sh
premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 gmake
make -C make/linux -j4 -e config=release_x86_64 eepp-window-transparency

cd bin
SDL_VIDEO_DRIVER=x11 ./eepp-window-transparency --gl3core
```

The example uses eepp's public API and does not link SDL separately. The SDL3
backend verifies the actual native transparency flag when creating the window;
the example reports the requested style and the actual framebuffer format.

Use an existing running compositor; do not start a second one over the same display.
The example displays an opaque checkerboard reference behind a separate transparent
native surface. Press Escape to close. Options: `--gl2`, `--gl3`, `--gl3core`,
`--gles2`, `--msaa` (4 samples), `--decorated`, `--transparent-first`, `--fbo`
(explicit premultiplied FBO composition), `--single`, and
`--single --no-worker` (unshared contexts are not a supported multi-window mode).

Run the native framebuffer math independently of the desktop:

```sh
EEPP_RUNTIME=native SDL_VIDEO_DRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 \
	./eepp-window-transparency --check --gl3core
```

`--check` uses hidden windows and exits with a nonzero code on a mismatch.
`--dump pixels.pam` exports top-down raw premultiplied RGBA. Do not interpret it as
straight alpha without conversion. SDL 3.4.22's offscreen EGL pbuffer cannot grow when
SDL reports a larger window, so the numeric test shrinks the logical viewport.
The real desktop must additionally test growth, decorated and borderless windows,
compositor off/on, fullscreen and high DPI. On this experimental branch, these
native-desktop checks and Windows/macOS/Wayland testing remain outstanding.

With X11, inspect the window named "eepp transparent proof of concept":

```sh
xwininfo -name 'eepp transparent proof of concept'
xprop -name 'eepp transparent proof of concept' _NET_WM_BYPASS_COMPOSITOR
```

The expected bypass value is 2 for a build with the optional X11 helper; ordinary
window values are unchanged. Use xwininfo and XRender visual information to establish
the actual alpha visual; visual depth alone is not proof. A live composite over
black/white/saturated backgrounds is the final gate.
