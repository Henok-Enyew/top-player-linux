#!/bin/sh
# Builds Top Player on macOS against Homebrew's Qt 6 and libmpv.
#
# Everything is written to build/mac inside the project. Homebrew's tools are
# put on PATH for this script only: no shell configuration is read or changed.
#
#   scripts/build-mac.sh            configure (first time) and build
#   scripts/build-mac.sh --tests    also build the integration tests (and
#                                   keep building them from then on)
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
brew_prefix=${HOMEBREW_PREFIX:-/opt/homebrew}
build_dir=$root/build/mac

if [ ! -x "$brew_prefix/bin/cmake" ]; then
    echo "build-mac.sh: no cmake under $brew_prefix (see MAC-DEPS.md for what to install)" >&2
    exit 1
fi
PATH=$brew_prefix/bin:$PATH
export PATH
# mpv's pkg-config file asks for libarchive, which Homebrew keeps out of its
# shared prefix (macOS has one of its own): without its folder here, mpv's
# link flags come back empty.
PKG_CONFIG_PATH=$brew_prefix/opt/libarchive/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}
export PKG_CONFIG_PATH

# Without --tests the build folder keeps what it was set up with: tests that
# were built once stay up to date with the player.
tests=
for arg in "$@"; do
    case $arg in
    --tests) tests=-DTOPPLAYER_BUILD_TESTS=ON ;;
    *)
        echo "build-mac.sh: unknown option $arg" >&2
        exit 2
        ;;
    esac
done

cmake -S "$root" -B "$build_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_PREFIX_PATH="$brew_prefix" \
    $tests
cmake --build "$build_dir"
echo "Built: $build_dir/Top Player.app"
