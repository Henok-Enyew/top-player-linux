# macOS build dependencies

Everything that was installed on this Mac to build Top Player, and what was
already there, so it can all be removed cleanly later.

Installed on 2026-12-06 with Homebrew 7.0.19 (prefix `/opt/homebrew`) on macOS
26.6, Apple silicon. Homebrew was the only installer used. No shell
configuration, dotfile or app setting was changed, and Homebrew is still not on
the shell's `PATH`: `scripts/build-mac.sh` adds `/opt/homebrew/bin` for its own
run only.

## Summary

| | Formulae | Download | On disk |
|---|---|---|---|
| Installed for Top Player | 79 | 290 MB | about 1.0 GB |
| Already installed, reused as they were | 7 | 0 | – |
| Already installed, unrelated | 13 + 1 cask | 0 | – |
| Not from Homebrew: yt-dlp's standalone build, in `build/helpers` | – | 54 MB | 176 MB |

Nothing that was already installed was upgraded, downgraded, relinked or
removed: the list of installed formulae and their versions was compared before
and after, and the 20 formulae and one cask that were there are unchanged.
No Homebrew service was started.

## Installed for Top Player (79)

These eight were asked for by name:

| Formula | Version | What it is for |
|---|---|---|
| `qtbase` | 6.12.1 | Qt 6: Core, Gui, Widgets, Network, OpenGL, Concurrent, Test, and `macdeployqt` |
| `qtimageformats` | 6.12.1 | WebP (and TIFF) cover art in Qt |
| `mpv` | 0.42.0_1 | `libmpv`, the player engine |
| `ffmpeg` | 9.1 | `ffmpeg`/`ffprobe`: cutting, thumbnails, test clips; libmpv's codecs |
| `yt-dlp` | 2026.11.23 | YouTube and other sites: streams, search, downloads |
| `cmake` | 4.5.1 | build system |
| `ninja` | 1.13.2 | build tool |
| `pkgconf` | 3.0.11 | `pkg-config`, finds libmpv for CMake |

The full `qt` meta-package (38 more Qt modules, among them QtWebEngine) was
not installed: the player links against nothing outside `qtbase`.

`node` was not installed. yt-dlp's JavaScript runtime came with it (`deno`,
one of its dependencies), and a `node` v26.14.0 that is not Homebrew's was
already at `/usr/local/bin/node`.

These 71 came with them as dependencies:

```
cairo 1.18.6            certifi 2026.11.20      cffi 2.1.1_1
curl-impersonate 2.3.3  dav1d 1.5.5             dbus 1.16.4
deno 2.9.8              double-conversion 3.4.0 flac 1.5.0
fontconfig 2.18.4       freetype 2.15.0         fribidi 1.0.18
gettext 1.0             giflib 6.1.3            glib 2.90.2
graphite2 1.3.15        harfbuzz 15.2.0         icu4c@79 79.1
jpeg-turbo 3.2.1        json-c 0.19             lame 4.0
libarchive 3.8.11       libass 0.17.5_1         libb2 0.98.1
libbluray 1.5.0         libogg 1.3.6            libplacebo 7.387.0
libpng 1.6.59           libsamplerate 0.2.2     libsndfile 1.2.2_1
libtiff 4.7.2           libudfread 1.2.0        libunibreak 8.0.1
libunistring 1.5        libvmaf 3.2.1           libvorbis 1.3.7
libvpx 1.17.0           libx11 1.8.14           libxau 1.0.12
libxcb 1.17.0           libxdmcp 1.1.5          libxext 1.3.7
libxrender 0.9.13       little-cms2 2.20        luajit 2.1.1795877850
lzo 2.10                md4c 0.6.0              molten-vk 1.4.2
mpdecimal 4.0.1         mpg123 1.34.1           mujs 1.3.11
openssl@4 4.1.1         opus 1.6.1              pcre2 10.49
pixman 0.46.4           pycparser 3.12          python@3.15 3.15.2
rubberband 4.0.0        sdl2-compat 2.32.74     sdl3 3.4.22
shaderc 2026.5          svt-av1 4.3.0           uchardet 0.0.8
vapoursynth 82          vulkan-headers 1.4.363.0 vulkan-loader 1.4.363.0
webp 1.6.0              x264 r3222              x265 4.3
xorgproto 2026.1        zimg 3.0.6
```

## Already installed: do not remove with the above

### Reused by Top Player's dependencies (7)

These were on the Mac before this install, at the versions the build needed,
and were left as they were. They belong to `node@22`, `docker` and `colima`,
which were being installed from another session at the same time. **Removing
them would break those.**

```
brotli 1.2.1    ca-certificates 2026-12-03    lz4 1.11.1    readline 8.3.6
sqlite 3.54.1   xz 5.8.5                      zstd 1.6.0
```

### Unrelated to Top Player (13 formulae, 1 cask)

```
gh 2.106.1        colima 0.10.3      docker 29.10.1     lima 2.3.0
node@22 22.23.5_3 c-ares 1.34.9      icu4c@78 78.3_1    libnghttp2 1.71.0
libnghttp3 1.19.0 libuv 1.53.0       openssl@3 3.5.10   simdjson 5.4.0
uvwasi 0.0.23
cask: iterm2 3.7.9
```

## Removing everything installed for Top Player

Nothing outside this list depends on anything in it (checked with
`brew deps --installed` for each formula that was already there), so one
command removes all 79 and nothing else:

```sh
/opt/homebrew/bin/brew uninstall --formula \
  qtbase qtimageformats mpv ffmpeg yt-dlp cmake ninja pkgconf \
  cairo certifi cffi curl-impersonate dav1d dbus deno double-conversion flac \
  fontconfig freetype fribidi gettext giflib glib graphite2 harfbuzz icu4c@79 \
  jpeg-turbo json-c lame libarchive libass libb2 libbluray libogg libplacebo \
  libpng libsamplerate libsndfile libtiff libudfread libunibreak libunistring \
  libvmaf libvorbis libvpx libx11 libxau libxcb libxdmcp libxext libxrender \
  little-cms2 luajit lzo md4c molten-vk mpdecimal mpg123 mujs openssl@4 opus \
  pcre2 pixman pycparser python@3.15 rubberband sdl2-compat sdl3 shaderc \
  svt-av1 uchardet vapoursynth vulkan-headers vulkan-loader webp x264 x265 \
  xorgproto zimg
```

If something installed later has come to depend on one of them, Homebrew
refuses and names it; take that formula out of the command and run it again.
Do not use `brew autoremove` for this: it decides for itself what is unused.

The downloaded packages (290 MB) are still in Homebrew's download cache,
`~/Library/Caches/Homebrew`, beside those of everything else Homebrew has
installed. Homebrew thins it out by itself over time. To empty it now:

```sh
/opt/homebrew/bin/brew cleanup --prune=all
```

That deletes every cached download, for all formulae, and as `brew cleanup`
always does, any superseded old version of a formula that has been upgraded
since. It does not touch the current install of anything; a package needed
again is downloaded again.

## Downloaded outside Homebrew: yt-dlp for the app

Homebrew's `yt-dlp` is a Python program that lives in Homebrew's own Python.
It cannot be moved into an app, so the self-contained app carries yt-dlp's
own standalone build instead. It is the one thing that did not come from
Homebrew, and it is inside the project folder only:

| | |
|---|---|
| What | `yt-dlp_macos.zip`, release 2026.11.23 (the version Homebrew installed) |
| From | `https://github.com/yt-dlp/yt-dlp/releases/download/2026.11.23/yt-dlp_macos.zip` |
| Size | 54,175,412 bytes; 124 MB unpacked |
| SHA-256 | `43fc87fc581f64b48c366ce20b9cacb9c2949cc1ac4b9eca56fe25ac52dbb63b`, as in the release's `SHA2-256SUMS` |
| Where | `build/helpers/yt-dlp_macos.zip`, unpacked into `build/helpers/yt-dlp_macos/` |

`scripts/package-mac.sh` copies the unpacked folder into the app. To remove
it, delete `build/helpers`.

YouTube changes often, and a yt-dlp that has grown old stops finding or
playing its videos. The app's copy does not update itself. To renew it, put
a newer `yt-dlp_macos.zip` from yt-dlp's releases page in `build/helpers`,
unpack it over `build/helpers/yt-dlp_macos`, and run
`scripts/package-mac.sh` again.

The release's single-file build (`yt-dlp_macos`, 37.5 MB) was downloaded
first, on 2026-12-06. It unpacks itself every time it starts, which took 21
seconds a start here, so it was deleted and replaced by the unpacked build
above, which starts in 0.2 seconds.

## What else is on the Mac because of this

- **The project folder.** All build output is in `build/` (ignored by git):
  the build tree in `build/mac`, test clips, logs, the settings of test
  runs, and yt-dlp's standalone build in `build/helpers`. The packaged app
  is in `dist/` (also ignored by git). Delete the folders and they are gone.
- **The app is known to macOS** once it has been opened: it is offered
  under Open With for video and audio files. It takes no file type over.
  macOS forgets it some time after `dist/Top Player.app` is deleted.
- **One test song in the Music library.** On 2026-12-06 a test command
  opened a silent 20-second test file in Music by mistake, and Music copied
  it into its library: "Test Song" by "Test Artist", album "Test Album"
  (`~/Music/Music/Media.localized/Music/Test Artist/Test Album/Test Song.mp3`).
  To remove it: in Music, search for "Test Song", right-click it, Delete
  from Library, Move to Trash.
- **Homebrew's cache**, as above.
- Nothing in `~/Library/Application Support`, `~/Library/Preferences` or
  `~/Library/Caches` yet: every run so far used settings inside `build/`.
  Once the player is used for real it keeps its settings in
  `~/Library/Application Support/top-player` and its cache in
  `~/Library/Caches/top-player`.

## Building

```sh
scripts/build-mac.sh            # configure and build into build/mac
scripts/build-mac.sh --tests    # also the integration tests and tests/playcheck
open "build/mac/Top Player.app"
```

The app in `build/mac` loads Qt, libmpv and FFmpeg from Homebrew. For one
that carries them itself:

```sh
scripts/package-mac.sh          # makes dist/Top Player.app
```

That app holds its own copies of Qt, libmpv, FFmpeg, `ffmpeg`, `ffprobe`,
`deno` (yt-dlp's JavaScript runtime) and yt-dlp, and loads nothing from
Homebrew: it keeps working after the 79 formulae above are removed. (They
are needed again to build or package.) It is not signed with a certificate
or notarized. If macOS ever refuses to open it:

```sh
xattr -dr com.apple.quarantine "dist/Top Player.app"
```

or right-click the app in Finder and choose Open.

## How the install was run

```sh
HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_INSTALL_UPGRADE=1 \
HOMEBREW_NO_INSTALLED_DEPENDENTS_CHECK=1 HOMEBREW_NO_INSTALL_CLEANUP=1 \
/opt/homebrew/bin/brew install --formula \
  cmake ninja pkgconf qtbase qtimageformats mpv ffmpeg yt-dlp
```

The four variables keep Homebrew from updating itself, upgrading anything
already installed, or cleaning up other packages along the way.

Homebrew's download server was slow from here (about 15 KB/s per connection),
so the 79 packages were first fetched over many connections at once from the
same official addresses, each checked against the SHA-256 Homebrew publishes
for it, and placed in Homebrew's cache; `brew install` then verified and
installed them itself.
