#!/bin/bash

# Packages the eepp SDK for Linux, macOS, FreeBSD, Haiku and MinGW (cross).
#
# Usage: ./package_sdk.sh <platform> <arch> [--strip] [--version <version>]
# Examples:
#   ./package_sdk.sh linux x86_64 --strip
#   ./package_sdk.sh macos arm64
#   ./package_sdk.sh windows x86_64 --strip    (MinGW cross build)
#
# --version accepts "nightly" (default) or a stable release tag of the form
# eepp-%d.%d.%d (the tag prefix is stripped from the package names).
#
# Expects the release build to be present in bin/ and libs/ (see the CI workflows).
# Produces projects/<platform>/sdk/eepp-sdk-<platform>-<arch>-nightly.tar.gz
# (or eepp-sdk-windows-<arch>-mingw-nightly.zip for MinGW builds).
#
# Package layout mirrors the repository root:
#   bin/assets + binaries, bin/ runtime libraries, libs/<platform>/<arch>/,
#   include/ and docs/articles/.

set -euo pipefail

if [ $# -lt 2 ]; then
	echo "Usage: $0 <platform> <arch> [--strip] [--version <version>]"
	exit 1
fi

PLATFORM="$1"
ARCH="$2"
STRIP_BINARIES=false
SDK_VERSION="nightly"
while [ $# -gt 2 ]; do
	case "$3" in
		--strip)
			STRIP_BINARIES=true
			;;
		--version)
			SDK_VERSION="${4:-}"
			if [ -z "$SDK_VERSION" ]; then
				echo "Error: --version requires a value" >&2
				exit 1
			fi
			shift
			;;
		-*)
			echo "Unknown option: $3"
			exit 1
			;;
	esac
	shift
done

CANONPATH=$(readlink -f "$0")
DIRPATH="$(dirname "$CANONPATH")"
cd "$DIRPATH/../.." || exit 1
ROOT="$PWD"

SDK_DIRNAME="eepp-sdk"
STAGING="projects/$PLATFORM/sdk/$SDK_DIRNAME"

# Repository layout name used for libs/<platform>/<arch>/ (premake's os.target()).
LIBS_PLATFORM="$PLATFORM"
if [ "$PLATFORM" == "macos" ]; then
	LIBS_PLATFORM="macosx"
elif [ "$PLATFORM" == "freebsd" ]; then
	LIBS_PLATFORM="bsd"
fi

# Stable release tags use the eepp-%d.%d.%d format; strip the tag prefix for
# the package names. Anything else must be "nightly".
case "$SDK_VERSION" in
	nightly)
		ARCHIVE_SUFFIX="nightly"
		;;
	eepp-*.*)
		if ! [[ "$SDK_VERSION" =~ ^eepp-[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
			echo "Error: invalid version '$SDK_VERSION' (expected nightly or eepp-%d.%d.%d)" >&2
			exit 1
		fi
		ARCHIVE_SUFFIX="${SDK_VERSION#eepp-}"
		;;
	*)
		echo "Error: invalid version '$SDK_VERSION' (expected nightly or eepp-%d.%d.%d)" >&2
		exit 1
		;;
esac

# Strip tool: the MinGW cross build needs the binutils of the target
# toolchain; a native strip cannot handle PE binaries.
if [ "$PLATFORM" == "windows" ]; then
	STRIP_CMD="x86_64-w64-mingw32-strip"
	if ! command -v "$STRIP_CMD" > /dev/null 2>&1; then
		echo "Warning: $STRIP_CMD not found, binaries will not be stripped" >&2
		STRIP_CMD=""
	fi
else
	STRIP_CMD="strip"
fi

rm -rf "projects/$PLATFORM/sdk"
mkdir -p "$STAGING/bin" "$STAGING/libs/$LIBS_PLATFORM/$ARCH" "$STAGING/docs"

# ---------------------------------------------------------------------------
# Assets: everything except the unit-test / benchmark-only asset directories.
# ---------------------------------------------------------------------------

mkdir -p "$STAGING/bin/assets"

# Directories only consumed by unit tests or benchmarks.
TEST_ONLY_ASSET_DIRS=(
	html
	logo
	textfiles
	textformat
)

# Individual files only consumed by unit tests or benchmarks.
TEST_ONLY_ASSET_FILES=(
	test.zip
)

is_test_only() {
	local rel="$1"
	local entry
	for entry in "${TEST_ONLY_ASSET_DIRS[@]}"; do
		if [ "$rel" == "$entry" ]; then
			return 0
		fi
	done
	for entry in "${TEST_ONLY_ASSET_FILES[@]}"; do
		if [ "$rel" == "$entry" ]; then
			return 0
		fi
	done
	return 1
}

for entry in bin/assets/*; do
	rel="${entry#bin/assets/}"
	if is_test_only "$rel"; then
		continue
	fi
	cp -r "$entry" "$STAGING/bin/assets/"
done

# ---------------------------------------------------------------------------
# Binaries: release eepp-* executables and applications registered by asset manifests.
# Unit tests and benchmarks live outside bin/ and are never matched.
# ---------------------------------------------------------------------------

# Only accept the executable format of the target platform: prevents stale
# cross-compile artifacts (for example MinGW .exe files lying around in bin/
# of a Linux checkout) from leaking into the wrong package.
is_executable() {
	case "$PLATFORM" in
		macos)
			case "$(file -b "$1")" in
				Mach-O*) return 0 ;;
			esac
			;;
		windows)
			case "$(file -b "$1")" in
				*PE32*) return 0 ;;
			esac
			;;
		*)
			case "$(file -b "$1")" in
				ELF*) return 0 ;;
			esac
			;;
	esac
	return 1
}

copy_binary() {
	local src="$1"

	if [ ! -f "$src" ]; then
		echo "Warning: binary not found, skipping: $src" >&2
		return 0
	fi

	if ! is_executable "$src"; then
		return 0
	fi

	cp "$src" "$STAGING/bin/"
	if [ "$STRIP_BINARIES" = true ] && [ -n "$STRIP_CMD" ]; then
		"$STRIP_CMD" "$STAGING/bin/$(basename "$src")"
	fi
}

for entry in bin/eepp-*; do
	[ -e "$entry" ] || continue
	case "${entry##*/}" in
		*-debug | *-debug.exe | eepp-native-dnd-tests* | eepp-globalshortcuts-*-tests* | eepp-systray-tests* | eepp-dbus-tests* | *.dll | *.so | *.dylib | *.a | *.data | *.html | *.js | *.wasm)
			continue
			;;
	esac
	copy_binary "$entry"
done

# Manifests define the distributable tool set; new tools need no SDK script edits.
for manifest in src/tools/*/assets.list; do
	app=$(basename "$(dirname "$manifest")")
	suffix=
	[ "$PLATFORM" != windows ] || suffix=.exe
	if [ "$PLATFORM" = macos ] && [ ! -f "bin/$app" ] && [ -f "bin/$app.app/Contents/MacOS/$app" ]; then
		copy_binary "bin/$app.app/Contents/MacOS/$app"
	else
		copy_binary "bin/$app$suffix"
	fi
done

# ---------------------------------------------------------------------------
# Libraries: shared libraries required at runtime plus the static libraries
# useful for linking. Release configurations only ("*-debug*" is skipped).
# ---------------------------------------------------------------------------

LIBS_SRC="libs/$LIBS_PLATFORM/$ARCH"
if [ ! -d "$LIBS_SRC" ]; then
	LIBS_SRC="libs/$LIBS_PLATFORM"
fi

if [ "$PLATFORM" == "macos" ]; then
	SHARED_LIBS=(libeepp.dylib libeepp-eterm.dylib libeepp-vfs.dylib libeepp-maps.dylib libeepp-physics.dylib libeepp-globalshortcuts.dylib libeepp-systray.dylib)
	STATIC_LIBS=(
		libeepp-maps-static.a
		libeepp-physics-static.a
		libeepp-globalshortcuts-static.a
		libeepp-systray-static.a
		libeterm.a
		liblanguages-syntax-highlighting.a
	)
elif [ "$PLATFORM" == "windows" ]; then
	SHARED_LIBS=(eepp.dll eepp-eterm.dll eepp-vfs.dll eepp-maps.dll eepp-physics.dll eepp-globalshortcuts.dll eepp-systray.dll)
	# Premake 5 names MinGW import/static archives *.lib on Windows, like MSVC, plus
	# the statically linked modules and tools.
	STATIC_LIBS=(
		eepp.lib
		eepp-eterm.lib
		eepp-vfs.lib
		eepp-maps.lib
		eepp-physics.lib
		eepp-maps-static.lib
		eepp-physics-static.lib
		eepp-globalshortcuts.lib
		eepp-globalshortcuts-static.lib
		eepp-systray.lib
		eepp-systray-static.lib
		eterm.lib
		languages-syntax-highlighting.lib
	)
	# Premake 4 uses GNU-style names. Choose the matching archive family together.
	if [ ! -f "$LIBS_SRC/eepp.lib" ] && [ -f "$LIBS_SRC/libeepp.a" ]; then
		for index in "${!STATIC_LIBS[@]}"; do
			STATIC_LIBS[index]="lib${STATIC_LIBS[index]%.lib}.a"
		done
	fi
else
	SHARED_LIBS=(libeepp.so libeepp-eterm.so libeepp-vfs.so libeepp-maps.so libeepp-physics.so libeepp-globalshortcuts.so libeepp-systray.so)
	STATIC_LIBS=(
		libeepp-maps-static.a
		libeepp-physics-static.a
		libeepp-globalshortcuts-static.a
		libeepp-systray-static.a
		libeterm.a
		liblanguages-syntax-highlighting.a
	)
fi

if [ "$PLATFORM" = linux ] || [ "$PLATFORM" = freebsd ]; then
	STATIC_LIBS+=(libeepp-dbus-static.a)
fi
if [ "$PLATFORM" = haiku ]; then
	SHARED_LIBS+=(libeepp-systray-deskbar.so)
fi

copy_lib() {
	local src="$1"
	local dest_dir="$2"
	local name
	name="$(basename "$src")"

	if [ ! -f "$src" ]; then
		echo "Warning: library not found, skipping: $src" >&2
		return 0
	fi

	cp -L "$src" "$dest_dir/"
	if [ "$STRIP_BINARIES" = true ]; then
		case "$name" in
			*.a | *.lib)
				# Static archives only tolerate debug-symbol stripping: a full
				# strip corrupts the archive's object members.
				case "$PLATFORM" in
					macos)
						strip -S "$dest_dir/$name" 2>/dev/null || true
						;;
					windows)
						[ -n "$STRIP_CMD" ] && "$STRIP_CMD" -g "$dest_dir/$name" 2>/dev/null || true
						;;
					*)
						"$STRIP_CMD" --strip-debug "$dest_dir/$name" 2>/dev/null || true
						;;
				esac
				;;
			*)
				case "$PLATFORM" in
					macos)
						# cctools strip has no --strip-unneeded; -x keeps local
						# symbols (needed for linking) and drops debug info.
						strip -x "$dest_dir/$name" 2>/dev/null || true
						;;
					*)
						# Shared libraries stay runnable and linkable after
						# removing the unneeded symbols.
						"$STRIP_CMD" --strip-unneeded "$dest_dir/$name" 2>/dev/null || true
						;;
				esac
				;;
		esac
	fi
}

for target in "$STAGING/bin" "$STAGING/libs/$LIBS_PLATFORM/$ARCH"; do
	for lib in "${SHARED_LIBS[@]}"; do
		copy_lib "$LIBS_SRC/$lib" "$target"
	done
done

for lib in "${STATIC_LIBS[@]}"; do
	copy_lib "$LIBS_SRC/$lib" "$STAGING/libs/$LIBS_PLATFORM/$ARCH"
done

# ---------------------------------------------------------------------------
# Headers, documentation and package README.
# ---------------------------------------------------------------------------

cp -r include "$STAGING/include"
for module in eterm maps physics vfs globalshortcuts systray; do
	cp -r "src/modules/$module/include/." "$STAGING/include/"
done
cp -r docs/articles "$STAGING/docs/articles"
sed "s/@SDK_VERSION@/$SDK_VERSION/g" projects/scripts/eepp-sdk-README.md > "$STAGING/README.md"

# ---------------------------------------------------------------------------
# Bundle SDL3 next to the binaries. The SDK build workflows select this backend
# explicitly; a missing runtime must not produce an unusable release archive.
# ---------------------------------------------------------------------------

bundle_sdl3() {
	local sdl_path
	case "$PLATFORM" in
		windows)
			sdl_path=bin/SDL3.dll
			;;
		macos)
			sdl_path="$(pkg-config --variable=libdir sdl3)/libSDL3.0.dylib"
			;;
		haiku)
			# Haiku has no ldd; query its installed library locations instead.
			sdl_path="$(findpaths -e B_FIND_PATH_LIB_DIRECTORY libSDL3.so.0 | sed -n '1p')"
			;;
		*)
			# Consume all ldd output to avoid SIGPIPE under pipefail.
			sdl_path="$(ldd "$STAGING/bin/libeepp.so" | awk '$1 == "libSDL3.so.0" && $2 == "=>" && !found {print $3; found=1}')"
			;;
	esac
	if [ -z "$sdl_path" ] || [ ! -f "$sdl_path" ]; then
		echo "Error: SDL3 runtime not found; build the SDK with --with-backend=SDL3 first" >&2
		exit 1
	fi
	case "$PLATFORM" in
		windows) cp -L "$sdl_path" "$STAGING/bin/SDL3.dll" ;;
		macos) cp -L "$sdl_path" "$STAGING/bin/libSDL3.0.dylib" ;;
		*)
			# ldd resolves the versioned file; the loader needs its SONAME, not that filename.
			cp -L "$sdl_path" "$STAGING/bin/libSDL3.so.0"
			# Shared libraries are linked with $ORIGIN. Keep one runtime copy and expose
			# it beside the link libraries as well as the runnable demos.
			ln -s ../../../bin/libSDL3.so.0 "$STAGING/libs/$LIBS_PLATFORM/$ARCH/libSDL3.so.0"
			;;
	esac
}

# ---------------------------------------------------------------------------
# macOS: rewrite Homebrew/checkout paths for both runnable tools and link libraries.
# Keep the SDK relocatable and re-sign after modifying Mach-O load commands.
# ---------------------------------------------------------------------------

fix_macos_ids() {
	if [ "$PLATFORM" != "macos" ]; then
		return 0
	fi
	local directory binary dep sdl_dependency lib
	chmod +w "$STAGING/bin/libSDL3.0.dylib"
	install_name_tool -id "@loader_path/libSDL3.0.dylib" "$STAGING/bin/libSDL3.0.dylib"
	codesign --force --sign - "$STAGING/bin/libSDL3.0.dylib"

	for directory in "$STAGING/bin" "$STAGING/libs/$LIBS_PLATFORM/$ARCH"; do
		sdl_dependency="@loader_path/libSDL3.0.dylib"
		if [ "$directory" != "$STAGING/bin" ]; then
			sdl_dependency="@loader_path/../../../bin/libSDL3.0.dylib"
		fi
		for binary in "$directory"/*; do
			if [ ! -f "$binary" ] || ! is_executable "$binary"; then
				continue
			fi
			while read -r dep; do
				case "$(basename "$dep")" in
					libeepp.dylib | libeepp-eterm.dylib | libeepp-vfs.dylib | libeepp-maps.dylib | libeepp-physics.dylib | libeepp-globalshortcuts.dylib | libeepp-systray.dylib)
						install_name_tool -change "$dep" "@loader_path/$(basename "$dep")" "$binary"
						;;
					libSDL3*.dylib)
						install_name_tool -change "$dep" "$sdl_dependency" "$binary"
						;;
				esac
			done < <(otool -arch "$ARCH" -L "$binary" | tail -n +2 | sed -E 's/^[[:space:]]*//; s/ \(compatibility version.*$//')
			for lib in "${SHARED_LIBS[@]}"; do
				if [ "$(basename "$binary")" == "$lib" ]; then
					install_name_tool -id "@loader_path/$lib" "$binary"
					break
				fi
			done
			codesign --force --sign - "$binary"
		done
	done
}

bundle_sdl3
fix_macos_ids

# Build standalone app/DMG packages from the already relocated SDK binaries.
# Use the release label for artifact names, and each app's header for bundle versions.
if [ "$PLATFORM" = macos ]; then
	mkdir -p "$STAGING/Applications"
	APPS=()
	for manifest in src/tools/*/assets.list; do
		app=$(basename "$(dirname "$manifest")")
		[ -f "$STAGING/bin/$app" ] || continue
		APPS+=("$app")
	done
	if [ ${#APPS[@]} -gt 0 ]; then
		bash projects/macos/build.and.create.dmg.sh "${APPS[@]}" --skip-build --arch "$ARCH" \
			--source-dir "$ROOT/$STAGING/bin" --output-dir "$ROOT/projects/macos/sdk" \
			--version "$ARCHIVE_SUFFIX"
		for app in "${APPS[@]}"; do
			mv "projects/macos/sdk/$app.app" "$STAGING/Applications/"
		done
	fi
fi

# ---------------------------------------------------------------------------
# Package archive: zip for Windows (keeps the +x bits intact in tar.gz for
# Unix platforms).
# ---------------------------------------------------------------------------

ARCHIVE_BASE="eepp-sdk-$PLATFORM-$ARCH"
if [ "$PLATFORM" == "windows" ]; then
	ARCHIVE_NAME="$ARCHIVE_BASE-mingw-$ARCHIVE_SUFFIX.zip"
	cd "projects/$PLATFORM/sdk"
	zip -qr "$ARCHIVE_NAME" "$SDK_DIRNAME"
	cd "$ROOT"
else
	ARCHIVE_NAME="$ARCHIVE_BASE-$ARCHIVE_SUFFIX.tar.gz"
	cd "projects/$PLATFORM/sdk"
	tar -czf "$ARCHIVE_NAME" "$SDK_DIRNAME"
	cd "$ROOT"
fi

echo "Generated projects/$PLATFORM/sdk/$ARCHIVE_NAME"
