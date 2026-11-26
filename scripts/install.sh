#!/usr/bin/env bash
# Builds Rinse and installs it for you: the app, its icon, and a launcher entry.
set -euo pipefail
cd "$(dirname "$0")/.."
cargo build --release
install -Dm755 target/release/rinse "$HOME/.local/bin/rinse"
install -Dm644 ui/rinse.svg "$HOME/.local/share/icons/hicolor/scalable/apps/local.kirk.Rinse.svg"
cat > "$HOME/.local/share/applications/local.kirk.Rinse.desktop" <<DESK
[Desktop Entry]
Type=Application
Name=Rinse
GenericName=Text Cleaner
Comment=Paste anything, strip hidden junk, fix spacing, quotes and case, copy it back
Exec=$HOME/.local/bin/rinse
Icon=local.kirk.Rinse
Terminal=false
Categories=Utility;TextTools;
StartupNotify=true
StartupWMClass=local.kirk.Rinse
Keywords=clean;text;clipboard;paste;format;whitespace;quotes;case;invisible;
Actions=RinseClipboard;

[Desktop Action RinseClipboard]
Name=Rinse the clipboard
Exec=$HOME/.local/bin/rinse clip
DESK
update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
gtk-update-icon-cache -q "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
echo "Installed Rinse. Open it from your app launcher, or run: rinse"
echo "Tip: bind 'rinse clip' to a key in ~/.config/hypr/bindings.lua to clean the clipboard from anywhere."
