# SumatraPDF for Linux (Native Wayland Fork)

This repository is an unofficial, **Linux-only native Wayland fork** of [SumatraPDF](https://github.com/sumatrapdfreader/sumatrapdf), created and maintained for native execution on **Omarchy Linux / Arch Linux (Hyprland / Wayland)**.

> **Upstream attribution**: SumatraPDF is created and maintained by Krzysztof Kowalczyk and the [SumatraPDF contributors](AUTHORS). All original copyright notices and licenses ([COPYING](COPYING) — GPLv3, [COPYING.BSD](COPYING.BSD)) are preserved intact.

## What is different from upstream SumatraPDF

- **Linux-only codebase**: All Windows, macOS, WebAssembly, Visual Studio (`vs2022`), Premake, WebView2, and non-Linux code/assets have been removed so the tree contains only what is needed to build and test on Linux.
- **Native Wayland backend (`src/ng/wayland/gpui_wayland.inc`)**:
  - Uses `wl_shm` triple-buffered Cairo rendering, `xdg-shell`, `xdg-decoration-unstable-v1`, `cursor-shape-v1`, `xkbcommon` keyboard input (with non-Latin layout shortcut fallback), and `wl_data_device` clipboard/drag-and-drop.
  - No X11 or XWayland required.
- **OS-native file picker (`org.freedesktop.portal.FileChooser`)**:
  - Uses the Freedesktop Portal over session D-Bus (routing to your system's default file chooser such as Strata, Folio, or GTK), falling back to `zenity`/`kdialog` and then SumatraPDF's built-in file browser only if the OS picker cannot be opened.
- **Windows-compatible zoom & navigation shortcuts**:
  - `Ctrl + Mouse Scroll` zoom, `Ctrl + +` / `Ctrl + =` / `Ctrl + -` / `Ctrl + Numpad+/-` / bare `+` & `-` zoom, `Ctrl + 0/1/2/3`, etc.
- **Zero-Bun Node.js build runner**:
  - Includes `cmd/ng-node.mjs` so the project builds directly with stock Node.js (`v22+`/`v26+`) without requiring Bun.

## Quick install (prebuilt `.tar.gz` release)

Download the latest `sumatrapdf-linux-x86_64.tar.gz` from the [Releases](../../releases) page, extract it, and run:

```bash
tar -xzf sumatrapdf-linux-x86_64.tar.gz
cd sumatrapdf-linux
./sumatrapdf
```

To install the binary, desktop launcher entry, icons, and MIME associations into `~/.local`:

```bash
./install.sh
```

## Building from source (Arch / Omarchy Linux)

### Dependencies

```bash
sudo pacman -S --needed \
  base-devel nodejs pkgconf \
  wayland wayland-protocols libxkbcommon \
  cairo pango gdk-pixbuf2 glib2 fontconfig openssl curl
```

### Build & test

```bash
# Run unit tests
node cmd/ng-node.mjs cmd/ng-build.ts -dbg test_util -run -- -for-ai

# Build debug binary (out/linux/dbg/SumatraPDF)
node cmd/ng-node.mjs cmd/ng-build.ts -dbg SumatraPDF

# Build optimized release binary (out/linux/rel/SumatraPDF)
node cmd/ng-node.mjs cmd/ng-build.ts -rel SumatraPDF
```

### Run

```bash
./out/linux/rel/SumatraPDF
```

## License

SumatraPDF is licensed under the GNU General Public License v3.0. See [COPYING](COPYING) and [COPYING.BSD](COPYING.BSD) for details.
