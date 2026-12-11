#!/bin/sh
# Baut "SportDesk Studio.app" in ~/Applications (oder im angegebenen Ordner).
# Die App ist nur ein Starter: sie prueft, ob SportDesk Link laeuft (startet ihn sonst ueber den LaunchAgent)
# und oeffnet den Editor in einem eigenen Fenster (Chrome/Edge/Brave im App-Modus, sonst Safari).
set -e
DEST="${1:-$HOME/Applications}"
APP="$DEST/SportDesk Studio.app"
HERE="$(cd "$(dirname "$0")" && pwd)"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cat > "$APP/Contents/Info.plist" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>SportDesk Studio</string>
  <key>CFBundleDisplayName</key><string>SportDesk Studio</string>
  <key>CFBundleIdentifier</key><string>local.sportdesk.studio</string>
  <key>CFBundleVersion</key><string>1.0</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleExecutable</key><string>studio</string>
  <key>CFBundleIconFile</key><string>studio</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>LSUIElement</key><false/>
</dict></plist>
PL
cat > "$APP/Contents/MacOS/studio" <<'SH'
#!/bin/sh
URL="http://127.0.0.1:47812/editor/"
ok() { curl -s -o /dev/null -m 2 -w "%{http_code}" "$URL" | grep -q 200; }
if ! ok; then
  # SportDesk Link (LaunchAgent) anstossen
  launchctl kickstart "gui/$(id -u)/local.sportdesk.pclink" >/dev/null 2>&1 || true
  i=0; while [ $i -lt 20 ] && ! ok; do sleep 0.5; i=$((i+1)); done
fi
if ! ok; then
  osascript -e 'display dialog "SportDesk Link läuft nicht.\n\nEinrichten im Terminal:\n  tools/pclink/autostart_mac.sh install" with title "SportDesk Studio" buttons {"OK"} default button 1 with icon caution' >/dev/null
  exit 1
fi
PROFILE="$HOME/Library/Application Support/SportDesk/studio-window"
for B in "Google Chrome" "Microsoft Edge" "Brave Browser" "Chromium"; do
  BIN="/Applications/$B.app/Contents/MacOS/$B"
  [ -x "$BIN" ] || BIN="$HOME/Applications/$B.app/Contents/MacOS/$B"
  if [ -x "$BIN" ]; then
    # eigenes Profil: eigenes Fenster/Dock-Symbol, unabhaengig von offenen Browserfenstern
    exec "$BIN" --app="$URL" --user-data-dir="$PROFILE" --window-size=1440,900 --no-first-run --no-default-browser-check
  fi
done
open -a Safari "$URL"
SH
chmod +x "$APP/Contents/MacOS/studio"
[ -f "$HERE/studio.icns" ] && cp "$HERE/studio.icns" "$APP/Contents/Resources/"
touch "$APP"
echo "Fertig: $APP"
