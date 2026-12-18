# OpenKogama Launcher

Desktop launcher for playing classic KoGaMa versions, hosting and joining servers, browsing the community archive (maps, avatars, models, items), participating in events, and managing local worlds.

On Linux, the launcher supports **both UI backends** in a single repository so every desktop environment feels native:
- **Qt6** (`-DLAUNCHER_UI=qt6`, `src/`) — ideal for KDE Plasma / Qt desktops (and Windows).
- **GTK3** (`-DLAUNCHER_UI=gtk3`, `src/gtk3/`) — lightweight native C++20 + GTK3 build for GNOME, XFCE, Cinnamon, MATE, and other GTK desktops with zero Qt dependencies.

Both backends share the same `v1.10.4` features, configuration files (`settings.ini`, `account.token`, `instance.json`, `server.json`, `profile/`), translations (`i18n/launcher_*.ts`), resources (`resources/`), and X11 + Wayland `openkogama://` web link handling.

## Building on Linux

By default (`-DLAUNCHER_UI=auto`), CMake picks **Qt6** if Qt 6.5+ is installed, otherwise falls back to **GTK3**. You can explicitly select either backend with `-DLAUNCHER_UI=qt6` or `-DLAUNCHER_UI=gtk3`.

### GTK3 Build (GNOME / XFCE / GTK desktops)

Install dependencies (Ubuntu / Debian):
```bash
sudo apt update && sudo apt install -y \
  build-essential cmake ninja-build pkg-config \
  libgtk-3-dev libcurl4-openssl-dev libzip-dev zlib1g-dev \
  nlohmann-json3-dev
```

Configure, build, and test:
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLAUNCHER_UI=gtk3 -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Run:
```bash
./build/openkogama-launcher
```

### Qt6 Build (KDE Plasma / Qt desktops)

Install Qt 6.5+ (`Core`, `Widgets`, `Network`, `Concurrent`, `LinguistTools`, `Test`) and `ninja-build`, then:
```bash
cmake -S . -B build-qt6 -G Ninja -DCMAKE_BUILD_TYPE=Release -DLAUNCHER_UI=qt6 -DBUILD_TESTING=ON
cmake --build build-qt6
ctest --test-dir build-qt6 --output-on-failure
```

Run:
```bash
./build-qt6/openkogama-launcher
```

## Web Links (`openkogama://`) on X11 & Wayland

On startup, both the Qt6 and GTK3 builds automatically register `openkogama-launcher.desktop` and `x-scheme-handler/openkogama` (via GLib/GIO, `mimeapps.list`, `xdg-mime`, and `update-desktop-database`) for native binaries as well as AppImages. Sign-in, join, and import links from native and sandboxed (Snap/Flatpak) browsers forward directly to the running launcher instance on both X11 and Wayland.

## Running Games on Linux

Windows KoGaMa clients run through **GE-Proton** (downloaded automatically by the launcher) or **System Wine** (selectable under *Settings -> Runtime*).
