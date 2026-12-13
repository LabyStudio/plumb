<img src=".github/assets/header.png" alt="Plumb" width="215">

[![License](https://img.shields.io/badge/license-MIT-green)](LICENSE)
[![AUR](https://img.shields.io/aur/version/plumb)](https://aur.archlinux.org/packages/plumb)

**Plumb** is a KDE Plasma system tray applet that routes audio between apps and devices on
PipeWire, as a matrix: rows make sound, columns receive it. Click a crossing to connect.

![Plumb opened from the system tray: Synthesia routed into Discord, Counter-Strike 2 into the screen share](.github/assets/plumb-tray.png)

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

## License

MIT, see [LICENSE](LICENSE).
