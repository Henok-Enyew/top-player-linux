#!/bin/sh
# Makes a self-contained "Top Player.app" in dist/, for use on this Mac.
#
# The app that build-mac.sh builds still loads Qt, libmpv and FFmpeg from
# Homebrew. This copies it to dist/, puts everything it loads inside it
# (macdeployqt), adds the tools the player runs (ffmpeg, ffprobe, yt-dlp and
# yt-dlp's JavaScript runtime), and checks that nothing in it points outside
# the app any more: it keeps working after Homebrew's packages are removed.
#
# Nothing is signed with a certificate or notarized, and no disk image is
# made. (The tools put an "ad hoc" signature on what they change. It names
# nobody; a Mac with Apple silicon runs no program without one.)
#
#   scripts/package-mac.sh
#
# yt-dlp is taken from build/helpers/yt-dlp_macos, its own standalone build,
# unpacked (see MAC-DEPS.md for where it came from): Homebrew's is a Python
# program that cannot be moved into an app. Without that folder the app has
# no yt-dlp of its own, and uses Homebrew's for as long as it is installed.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
brew_prefix=${HOMEBREW_PREFIX:-/opt/homebrew}
built="$root/build/mac/Top Player.app"
app="$root/dist/Top Player.app"
helpers="$app/Contents/Helpers"

"$root/scripts/build-mac.sh"

# Only ever this script's own output.
rm -rf "$app"
mkdir -p "$root/dist"
ditto "$built" "$app"
mkdir -p "$helpers"

# The tools that are plain programs: copied in, and handed to macdeployqt so
# the libraries they load come along too.
set --
for tool in ffmpeg ffprobe deno; do
    if [ ! -x "$brew_prefix/bin/$tool" ]; then
        echo "package-mac.sh: no $tool under $brew_prefix: the app will be without it" >&2
        continue
    fi
    cp "$(realpath "$brew_prefix/bin/$tool")" "$helpers/$tool"
    chmod 755 "$helpers/$tool"
    set -- "$@" "-executable=$helpers/$tool"
done

echo "Copying Qt, libmpv and what they load into the app..."
# (It signs as it goes, and its check of that fails on a library it changed
# afterwards: everything is signed again below, and checked there.)
"$brew_prefix/bin/macdeployqt" "$app" "$@" -libpath="$brew_prefix/lib" -verbose=0 -no-codesign

# Qt looks for its plugins in the app, and nowhere else: Homebrew's, while
# they are installed, belong to another copy of Qt.
printf '[Paths]\nPlugins = PlugIns\n' > "$app/Contents/Resources/qt.conf"

# After macdeployqt, which must not touch it: yt-dlp's standalone build
# brings everything it needs, signed as it came. Its folder holds more than
# programs, so it goes with the app's resources; the tools folder gets a
# link to the program in it.
ytdlp=$root/build/helpers/yt-dlp_macos
if [ -x "$ytdlp/yt-dlp_macos" ]; then
    ditto "$ytdlp" "$app/Contents/Resources/yt-dlp"
    ln -s ../Resources/yt-dlp/yt-dlp_macos "$helpers/yt-dlp"
else
    echo "package-mac.sh: no build/helpers/yt-dlp_macos: the app will use Homebrew's yt-dlp while it is installed" >&2
fi

# Nothing in the app may still load from Homebrew (or anywhere else that is
# not macOS itself or the app). On the way, everything that was copied in
# gets its ad hoc signature again: changing where a library loads from
# breaks the one it had, and macOS would not run it.
outside=$(mktemp)
find "$app/Contents" -type f ! -path "$app/Contents/Resources/yt-dlp/*" | while IFS= read -r file; do
    case $(file -b "$file") in
    *Mach-O*)
        otool -L "$file" 2>/dev/null | tail -n +2 | awk '{print $1}' \
            | grep -vE '^(/usr/lib/|/System/|@executable_path/|@loader_path/|@rpath/)' \
            | sed "s|^|${file#"$app/"}: |" >> "$outside" || true
        # Nor may it be told to look for libraries there (the player itself
        # was linked with Homebrew's folder as a place to search).
        otool -l "$file" 2>/dev/null \
            | awk '$1 == "cmd" { rpath = ($2 == "LC_RPATH") } rpath && $1 == "path" { print $2 }' \
            | grep "^$brew_prefix/" | while IFS= read -r searched; do
            install_name_tool -delete_rpath "$searched" "$file" 2>/dev/null \
                || echo "${file#"$app/"}: searches $searched for libraries" >> "$outside"
        done
        codesign --force --sign - "$file" 2>/dev/null
        ;;
    esac
done
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
if [ -s "$outside" ]; then
    echo "package-mac.sh: these still load from outside the app:" >&2
    sort -u "$outside" >&2
    rm -f "$outside"
    exit 1
fi
rm -f "$outside"

# macOS looks a new program over the first time it runs, which takes yt-dlp's
# many files about twenty seconds: here, not at the first search in the app.
if [ -x "$helpers/yt-dlp" ]; then
    echo "Running the app's yt-dlp once (macOS checks it the first time)..."
    (cd "${TMPDIR:-/tmp}" && "$helpers/yt-dlp" --version > /dev/null 2>&1) || echo "package-mac.sh: the app's yt-dlp did not run" >&2
fi

echo
echo "Made: $app ($(du -sh "$app" | cut -f1))"
echo "It was built here, so macOS lets it open. If it ever refuses (\"damaged\", or"
echo "\"cannot be opened\"), clear the download mark:"
echo "    xattr -dr com.apple.quarantine \"$app\""
