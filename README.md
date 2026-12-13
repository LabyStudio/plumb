<img src=".github/assets/header.png" alt="Plumb" width="215">

[![License](https://img.shields.io/badge/license-MIT-green)](LICENSE)
[![AUR](https://img.shields.io/aur/version/plumb)](https://aur.archlinux.org/packages/plumb)

**Plumb** is a KDE Plasma system tray applet that routes audio between apps and devices on
PipeWire, as a matrix: rows make sound, columns receive it. Click a crossing to connect.

![Plumb opened from the system tray: a music player routed into a voice chat as well as the headphones](.github/assets/plumb-tray.png)

- **Instrument → voice chat**: click the crossing of your music app and your voice chat app
  (Apps column), and the chat hears it like a microphone.
- **Game → screen share**: start the screen share in your chat app, then click the game × *Screen Share*.
- **Remembered**: every click is stored. When the game restarts or a new screen share starts,
  the connection is re-created automatically. A small pin under a crossing marks a remembered choice.
  Disconnecting a system default (e.g. Game → Headphones) is remembered too.
- **Clean**: notification sounds, peak meters, filter-chain internals etc. are hidden.
  Right-click any name to hide/show it or forget its connections; the eye button reveals hidden items.
- **Ordering**: apps first, then devices, each alphabetical, so rows never move when audio starts
  or gets routed. A green dot marks what's playing. Apps that appear while the popup is open are
  added at the end and sorted in the next time it opens.

## Requirements

- KDE Plasma 6 (the applet runs inside plasmashell), Qt 6.6 or newer.
- PipeWire with WirePlumber (or another session manager).
- Developed and tested on Arch Linux. The interface is English only.

## Build & install

Plasma loads applets and their QML plugins from the system prefix, so Plumb is installed
system-wide.

Arch Linux, from the AUR:

```bash
paru -S plumb   # or yay, or any AUR helper
```

Arch Linux, from this checkout:

```bash
cd dist && makepkg -si
```

Other distributions (development headers of Plasma, KF6, Qt 6 and PipeWire needed):

```bash
cmake -B build -G Ninja -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_BUILD_TYPE=Release
cmake --build build
sudo cmake --install build
```

Then restart Plasma to load the new version:

```bash
systemctl --user restart plasma-plasmashell
```

The system tray picks it up automatically ("Audio Routing" in the tray's Entries settings).
For quick UI iteration without touching the panel:
`QML_IMPORT_PATH=$PWD/build/bin plasmoidviewer -a $PWD/package`. Settings: `~/.config/plumb/config.json`.

## Design notes

- C++20 / Qt 6. The engine (`src/`) is a QML plugin (`de.labystudio.plumb.private`) with one
  process-wide router; the UI (`package/`) is a Plasma applet, so Plasma provides the popup,
  its placement, the highlighted tray icon and click-outside closing. It runs inside plasmashell,
  like Plasma's own volume applet with its audio backend.
- App names and icons come from Plasma's task manager library (the same data the taskbar uses):
  each audio stream's process, or its nearest parent, is matched to its window. Apps without a
  window fall back to their .desktop file. Pixmap-only icons are cached in ~/.cache/plumb/icons.
- The PipeWire loop is driven from the Qt event loop via its fd: no threads, no polling,
  0 CPU while idle. Graph updates are coalesced.
- Links are created with `object.linger`, so they survive Plumb quitting.
- Debug: `PLUMB_DEBUG=1` in plasmashell's environment logs endpoints and ghost rows
  (`journalctl --user -t plasmashell`).

## Tests

`tests/run.sh` checks Plumb against the running PipeWire. It builds small graphs the
way real apps do (players, recorders, effect chains, per-app captures, screen shares,
volumes) with throwaway `pt-*` nodes, asks Plumb what the matrix shows, and compares
that with what PipeWire actually carries. It never touches your own routing and runs
Plumb with an empty config. Build Plumb first (`cmake -B build -G Ninja && ninja -C build`).
It needs `pactl` (pipewire-pulse), `pw-cat`, `pw-record`, `pw-loopback`, `pw-cli`, `pw-dump`,
`python3` and `ninja`.

## Releasing

Raise the version in `CMakeLists.txt` (`project(plumb VERSION x.y.z)`) and in
`package/metadata.json` (`"Version"`, the build checks they match), then push to `main`. The
Release workflow tags `vx.y.z`, publishes a GitHub release with the source tarball and the Arch
package, and pushes the PKGBUILD to the AUR. It can also be started by hand (Actions → Release →
Run workflow). Every push and pull request runs the Build workflow, which builds the AUR package
in an Arch Linux container.

- `aur/PKGBUILD.template` is the AUR package; `dist/PKGBUILD` builds from a checkout. Both must
  list the same dependencies (the build checks this).
- The AUR push needs the repository secret `AUR_SSH_PRIVATE_KEY`: the private SSH key of an AUR
  account that maintains the `plumb` package.

## License

MIT, see [LICENSE](LICENSE).
