#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EXE="$ROOT/out/linux/rel/SumatraPDF"
OUT_TAR="${1:-$ROOT/out/sumatrapdf-linux-x86_64.tar.gz}"

if [ ! -x "$EXE" ]; then
  echo "Release binary not found at $EXE. Build it first:" >&2
  echo "  node cmd/ng-node.mjs cmd/ng-build.ts -rel SumatraPDF" >&2
  exit 1
fi

STAGE_ROOT="$(mktemp -d)"
trap 'rm -rf "$STAGE_ROOT"' EXIT
PKG="$STAGE_ROOT/sumatrapdf-linux"

mkdir -p "$PKG/share/applications" "$PKG/share/mime/packages"
cp "$EXE" "$PKG/sumatrapdf"
strip --strip-unneeded "$PKG/sumatrapdf"
chmod 755 "$PKG/sumatrapdf"

cp "$ROOT/src/ng/linux/sumatrapdf.desktop" "$PKG/share/applications/sumatrapdf.desktop"
cp "$ROOT/src/ng/linux/sumatrapdf.xml" "$PKG/share/mime/packages/sumatrapdf.xml"
for sz in 16 24 32 48 64 128 256; do
  icon="$ROOT/src/ng/linux/icons/sumatrapdf-${sz}.png"
  if [ -f "$icon" ]; then
    mkdir -p "$PKG/share/icons/hicolor/${sz}x${sz}/apps"
    cp "$icon" "$PKG/share/icons/hicolor/${sz}x${sz}/apps/sumatrapdf.png"
  fi
done

cp "$ROOT/README.md" "$ROOT/COPYING" "$ROOT/COPYING.BSD" "$ROOT/AUTHORS" "$PKG/"

cat > "$PKG/install.sh" << 'EOF'
#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PREFIX="${PREFIX:-$HOME/.local}"

install -Dm755 "$DIR/sumatrapdf" "$PREFIX/bin/sumatrapdf"
install -Dm644 "$DIR/share/applications/sumatrapdf.desktop" "$PREFIX/share/applications/sumatrapdf.desktop"
install -Dm644 "$DIR/share/mime/packages/sumatrapdf.xml" "$PREFIX/share/mime/packages/sumatrapdf.xml"
for sz in 16 24 32 48 64 128 256; do
  src="$DIR/share/icons/hicolor/${sz}x${sz}/apps/sumatrapdf.png"
  if [ -f "$src" ]; then
    install -Dm644 "$src" "$PREFIX/share/icons/hicolor/${sz}x${sz}/apps/sumatrapdf.png"
  fi
done

command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$PREFIX/share/applications" || true
command -v update-mime-database >/dev/null 2>&1 && update-mime-database "$PREFIX/share/mime" || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -f -t "$PREFIX/share/icons/hicolor" || true

echo "Installed sumatrapdf to $PREFIX/bin/sumatrapdf"
EOF
chmod 755 "$PKG/install.sh"

cat > "$PKG/uninstall.sh" << 'EOF'
#!/usr/bin/env bash
set -euo pipefail

PREFIX="${PREFIX:-$HOME/.local}"
rm -f "$PREFIX/bin/sumatrapdf"
rm -f "$PREFIX/share/applications/sumatrapdf.desktop"
rm -f "$PREFIX/share/mime/packages/sumatrapdf.xml"
for sz in 16 24 32 48 64 128 256; do
  rm -f "$PREFIX/share/icons/hicolor/${sz}x${sz}/apps/sumatrapdf.png"
done

command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$PREFIX/share/applications" || true
command -v update-mime-database >/dev/null 2>&1 && update-mime-database "$PREFIX/share/mime" || true
echo "Uninstalled sumatrapdf from $PREFIX"
EOF
chmod 755 "$PKG/uninstall.sh"

mkdir -p "$(dirname "$OUT_TAR")"
tar -czf "$OUT_TAR" --owner=0 --group=0 -C "$STAGE_ROOT" sumatrapdf-linux
ls -lh "$PKG/sumatrapdf" "$OUT_TAR"
