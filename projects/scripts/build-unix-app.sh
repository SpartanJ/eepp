#!/bin/bash
set -euo pipefail
# Called by the platform entry points with the platform as the first argument.
PLATFORM=$1
shift
source "$(cd "$(dirname "$0")" && pwd)/app-package.sh"
package_init "$@"
cd "$PACKAGE_ROOT"
HOST_ARCH=$(uname -m)
case "$HOST_ARCH" in aarch64) HOST_ARCH=arm64 ;; amd64) HOST_ARCH=x86_64 ;; i686) HOST_ARCH=x86 ;; esac
if command -v nproc >/dev/null 2>&1; then
	JOBS=$(nproc)
else
	JOBS=$(getconf NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu)
fi
if ! $SKIP_BUILD; then
	if [ "$PLATFORM" = linux ] && [ "$ARCH" != "$HOST_ARCH" ] &&
		[ -z "${PKG_CONFIG_LIBDIR:-}" ] && [ -n "${CXX:-${CC:-}}" ]; then
		# Premake's dependency checks must see the target's development packages.
		if target_multiarch=$("${CXX:-$CC}" -print-multiarch 2>/dev/null) &&
			[ -n "$target_multiarch" ]; then
			export PKG_CONFIG_LIBDIR="/usr/lib/$target_multiarch/pkgconfig:/usr/share/pkgconfig"
		fi
	fi
	package_premake
	"$PREMAKE" --disable-static-build "--with-backend=$BACKEND" ${DEBUG_SYMBOLS:+$DEBUG_SYMBOLS} ${STATIC_CPP:+$STATIC_CPP} gmake
	MAKE=make
	[ "$PLATFORM" != freebsd ] || MAKE=gmake
	"$MAKE" -C "make/$LIB_PLATFORM" -j"$JOBS" "config=$CONFIG_NAME" "$APP"
fi

STAGING="$OUTPUT_DIR/$APP.app"
ARCHIVE_STAGE=
EXTRACTED_TOOL=
trap 'rm -rf "$ARCHIVE_STAGE" "$EXTRACTED_TOOL"' EXIT
rm -rf "$STAGING"
mkdir -p "$STAGING"
package_copy_assets "$STAGING"
if [ "$APP" = eemix ]; then
	cp "$APP_DIR/README.md" "$PACKAGE_ROOT/LICENSE" "$STAGING/"
fi
LIB_DEST="$STAGING/libs"
[ "$PLATFORM" != haiku ] || LIB_DEST="$STAGING/lib"
mkdir -p "$LIB_DEST"
LIB_SOURCE="$SOURCE_DIR/libeepp.so"
[ -f "$LIB_SOURCE" ] || LIB_SOURCE="$LIB_DIR/libeepp.so"
cp -L "$LIB_SOURCE" "$LIB_DEST/"
SDL_NAME=libSDL2-2.0.so.0
[ "$BACKEND" != SDL3 ] || SDL_NAME=libSDL3.so.0
if [ "$PLATFORM" = haiku ]; then
	cp "$SOURCE_DIR/$APP" "$STAGING/$APP"
	# Deskbar loads the tray icon from an add-on, which the application, linked with the
	# static tray module, looks for beside its executable.
	TRAY_ADDON=libeepp-systray-deskbar.so
	if grep -qF "$TRAY_ADDON" "$SOURCE_DIR/$APP"; then
		TRAY_SOURCE="$SOURCE_DIR/$TRAY_ADDON"
		[ -f "$TRAY_SOURCE" ] || TRAY_SOURCE="$LIB_DIR/$TRAY_ADDON"
		[ -f "$TRAY_SOURCE" ] || package_error "Missing $TRAY_ADDON"
		cp -L "$TRAY_SOURCE" "$STAGING/"
	fi
	# Use the same installation as Premake when SDL3 comes from a custom prefix.
	SDL_LIBDIR=
	if [ "$BACKEND" = SDL3 ]; then
		SDL_LIBDIR=$(pkg-config --variable=libdir sdl3 2>/dev/null || true)
	fi
	if [ -n "$SDL_LIBDIR" ] && [ -f "$SDL_LIBDIR/$SDL_NAME" ]; then
		SDL_PATH="$SDL_LIBDIR/$SDL_NAME"
	else
		SDL_PATH=$(findpaths -e B_FIND_PATH_LIB_DIRECTORY "$SDL_NAME" | sed -n '1p')
	fi
else
	cp "$SOURCE_DIR/$APP" "$STAGING/$APP.bin"
	cat > "$STAGING/AppRun" <<RUNNER
#!/bin/sh
DIRPATH=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
export LD_LIBRARY_PATH="\$DIRPATH/libs\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}"
exec "\$DIRPATH/$APP.bin" "\$@"
RUNNER
	chmod +x "$STAGING/AppRun"
	if [ -f "$PACKAGE_ROOT/projects/$PLATFORM/$APP/$APP.desktop" ]; then
		cp "$PACKAGE_ROOT/projects/$PLATFORM/$APP/$APP.desktop" "$STAGING/"
	else
		cat > "$STAGING/$APP.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=$APP
Exec=$APP
Icon=$APP
Categories=Utility;
DESKTOP
	fi
	cp "$SOURCE_DIR/assets/icon/$APP.png" "$STAGING/$APP.png"
	# Native builds resolve SDL from eepp. Cross builds must use the target toolchain:
	# the host's ldd cannot inspect a foreign executable and may try to run its loader.
	if [ "$PLATFORM" = linux ] && [ "$ARCH" != "$HOST_ARCH" ]; then
		[ -n "${CXX:-${CC:-}}" ] || package_error "Cross packaging requires CXX or CC for target $ARCH"
		SDL_PATH=$("${CXX:-$CC}" "-print-file-name=$SDL_NAME")
	else
		# Drain ldd completely: an early awk exit can cause SIGPIPE on FreeBSD,
		# which pipefail would treat as a dependency lookup failure.
		SDL_PATH=$(ldd "$LIB_SOURCE" | awk -v name="$SDL_NAME" '$1 == name && $2 == "=>" && !found {print $3; found=1}')
	fi
fi
[ -f "$SDL_PATH" ] || package_error "Cannot resolve $SDL_NAME from libeepp.so"
cp -L "$SDL_PATH" "$LIB_DEST/$SDL_NAME"
[ "$PLATFORM" = haiku ] || "${STRIP:-strip}" "$LIB_DEST/$SDL_NAME"

if [ "$PLATFORM" = linux ]; then
	APPIMAGETOOL=${APPIMAGETOOL:-appimagetool}
	if ! command -v "$APPIMAGETOOL" >/dev/null 2>&1; then
		# Preserve the existing self-contained AppImage build workflow.
		cd "$OUTPUT_DIR"
		TOOL="appimagetool-$(uname -m).AppImage"
		[ -f "$TOOL" ] || curl -fL -o "$TOOL" "https://github.com/AppImage/appimagetool/releases/download/continuous/$TOOL"
		chmod +x "$TOOL"
		EXTRACTED_TOOL="$OUTPUT_DIR/squashfs-root"
		"./$TOOL" --appimage-extract
		APPIMAGETOOL="$EXTRACTED_TOOL/AppRun"
	fi
	if [ -n "$DEBUG_SYMBOLS" ]; then
		cp -R "$STAGING" "$OUTPUT_DIR/$APP"
		mv "$OUTPUT_DIR/$APP/AppRun" "$OUTPUT_DIR/$APP/$APP"
		(cd "$OUTPUT_DIR" && 7za a -t7z "$PACKAGE_NAME-with-debug-symbols.7z" "$APP" -mx9 -mmt"$JOBS")
		rm -rf "$OUTPUT_DIR/$APP"
		objcopy -S "$STAGING/$APP.bin" "$STAGING/$APP.bin"
		objcopy -S "$LIB_DEST/libeepp.so" "$LIB_DEST/libeepp.so"
	fi
	# The AppImage architecture environment is consumed by appimagetool.
	APPIMAGE_ARGS=("$STAGING" "$OUTPUT_DIR/$PACKAGE_NAME.AppImage")
	if [ -n "${UPINFO:-}" ]; then
		APPIMAGE_ARGS=(-u "$UPINFO" "${APPIMAGE_ARGS[@]}")
	fi
	# An earlier image's checksums must never accompany a regenerated image.
	rm -f "$OUTPUT_DIR/$PACKAGE_NAME.AppImage.zsync"
	ARCH="$ARCH" "$APPIMAGETOOL" "${APPIMAGE_ARGS[@]}"
	if [ -n "${UPINFO:-}" ] && [ ! -s "$OUTPUT_DIR/$PACKAGE_NAME.AppImage.zsync" ]; then
		package_error "appimagetool did not generate .zsync metadata; install zsyncmake"
	fi
fi

# Archive with an application-named launcher and top-level directory.
ARCHIVE_STAGE=$(mktemp -d "${TMPDIR:-/tmp}/eepp-archive.XXXXXX")
cp -R "$STAGING" "$ARCHIVE_STAGE/$APP"
if [ "$PLATFORM" != haiku ]; then
	rm -f "$ARCHIVE_STAGE/$APP/.DirIcon"
	mv "$ARCHIVE_STAGE/$APP/AppRun" "$ARCHIVE_STAGE/$APP/$APP"
fi
tar -czf "$OUTPUT_DIR/$PACKAGE_NAME.tar.gz" -C "$ARCHIVE_STAGE" "$APP"
echo "Generated $OUTPUT_DIR/$PACKAGE_NAME.tar.gz"
if $ANYLINUX; then
	bash "$PACKAGE_SCRIPTS/package-anylinux.sh" "$APP" "$STAGING" "$OUTPUT_DIR" "$VERSION" "$ARCH"
fi
