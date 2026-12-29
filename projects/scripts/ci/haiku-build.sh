#!/bin/bash
# Runs on the guest's native filesystem. Only the version, build variant and size limit are passed in.
set -euo pipefail
variant=$1
version=$2
export GITHUB_WORKSPACE="$PWD" CCACHE_DIR="$PWD/.ci-cache/ccache" CCACHE_BASEDIR="$PWD"
export CCACHE_MAXSIZE="$3" CCACHE_COMPILERCHECK=content

started=$SECONDS
tar -xzf source.tar.gz
rm source.tar.gz
mkdir -p .ci-metrics "$CCACHE_DIR"
printf 'VM source extraction\t%s\t0\n' "$((SECONDS - started))" >> .ci-metrics/timings.tsv
ci=projects/scripts/ci

# shellcheck source=projects/scripts/ci/setup-ccache.sh
source "$ci/setup-ccache.sh"
trap 'bash "$ci/ccache-stats.sh"' EXIT
sdl_prefix="$HOME/config/non-packaged"
# Reconfigure for the current guest packages. Reuse objects via ccache, with CMake's
# generated headers and compiler flags included in the normal cache keys.
bash "$ci/time.sh" "Build and install SDL3" bash projects/scripts/build-sdl3.sh /tmp/eepp-sdl3-build --install \
	-DCMAKE_INSTALL_PREFIX="$sdl_prefix" -DCMAKE_INSTALL_LIBDIR=lib
export PKG_CONFIG_PATH="$sdl_prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

case "$variant" in
	sdk)
		uname -a
		premake5 --disable-static-build --with-debug-symbols --with-backend=SDL3 gmake
		export EEPP_COMPILER_TIMINGS="$PWD/.ci-metrics/compiler-timings.tsv"
		timed_compiler="bash $PWD/$ci/time-compiler.sh"
		bash "$ci/time.sh" Build make -C make/haiku -j"$(nproc)" config=release_x86_64 all \
			"CC=$timed_compiler cc" "CXX=$timed_compiler g++" "AR=$timed_compiler ar"
		bash "$ci/time.sh" "Package SDK" bash projects/scripts/package_sdk.sh haiku x86_64 --strip --version "$version"

		# Exercise the archive outside the checkout, including its runtime libraries.
		sdk_check=$(mktemp -d)
		trap 'rm -rf "$sdk_check"; bash "$ci/ccache-stats.sh"' EXIT
		tar -xzf projects/haiku/sdk/eepp-sdk-haiku-x86_64-*.tar.gz -C "$sdk_check"
		source projects/scripts/app-package.sh
		for manifest in src/tools/*/assets.list; do
			app=$(basename "$(dirname "$manifest")")
			if package_supports_platform "$app" haiku; then
				test -x "$sdk_check/eepp-sdk/bin/$app"
			else
				test ! -e "$sdk_check/eepp-sdk/bin/$app"
			fi
		done
		test -f "$sdk_check/eepp-sdk/bin/libSDL3.so.0"
		test -f "$sdk_check/eepp-sdk/libs/haiku/x86_64/libeepp.so"
		(cd "$sdk_check" && EEPP_WINDOW_HIDDEN=1 ./eepp-sdk/bin/ecode --version)
		;;
	nightly)
		bash "$ci/time.sh" "Build and package ecode" bash projects/haiku/ecode/build.app.sh --version "$version"
		;;
	*) exit 2 ;;
esac
