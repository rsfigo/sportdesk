#!/bin/sh
# SportDesk Link beim Anmelden am Mac automatisch starten (LaunchAgent, nur fuer deinen Benutzer).
#   ./autostart_mac.sh install   einrichten und sofort starten
#   ./autostart_mac.sh remove    wieder entfernen
#   ./autostart_mac.sh status    laeuft er?
# Startet nach einem Absturz von selbst neu. Log: ~/Library/Application Support/SportDesk/pclink/pclink.log
set -e
LABEL="local.sportdesk.pclink"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
SRC="$(cd "$(dirname "$0")" && pwd)"
# macOS laesst Hintergrunddienste nicht in den Schreibtisch-Ordner -> pclink wird hierhin kopiert.
# Nach Aenderungen an pclink einfach erneut "install" ausfuehren.
HERE="$HOME/Library/Application Support/SportDesk/pclink"
UV="$(command -v uv || true)"
DOMAIN="gui/$(id -u)"

case "$1" in
  install)
    if [ -z "$UV" ]; then echo "uv nicht gefunden (brew install uv)"; exit 1; fi
    mkdir -p "$HOME/Library/LaunchAgents" "$HERE"
    cp "$SRC"/*.py "$SRC"/*.html "$SRC/start_mac.sh" "$SRC/requirements-mac.txt" "$HERE/"
    cp "$SRC/../fonts/FontAwesome5.woff" "$HERE/"   # Symbole fuer die Shortcut-App
    # Editor (SportDesk Studio): Seite, Vorschau-Engine (WebAssembly), Schriften
    rm -rf "$HERE/editor"; mkdir -p "$HERE/editor/fonts"
    cp "$SRC/../editor/"*.html "$SRC/../editor/"*.js "$SRC/../editor/"*.css "$SRC/../editor/"*.wasm "$SRC/../editor/"*.woff "$SRC/../editor/"*.png "$HERE/editor/"
    cp "$SRC/../editor/fonts/"*.ttf "$SRC/../editor/fonts/"*.json "$SRC/../editor/fonts/OFL.txt" "$HERE/editor/fonts/"
    cat > "$PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>$LABEL</string>
  <key>ProgramArguments</key>
  <array>
    <string>$HERE/start_mac.sh</string>
  </array>
  <key>EnvironmentVariables</key>
  <dict>
    <key>PATH</key><string>$(dirname "$UV"):/usr/bin:/bin:/usr/sbin:/sbin</string>
  </dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ThrottleInterval</key><integer>10</integer>
  <key>ProcessType</key><string>Background</string>
  <key>StandardOutPath</key><string>$HOME/Library/Logs/sportdesk-pclink.log</string>
  <key>StandardErrorPath</key><string>$HOME/Library/Logs/sportdesk-pclink.log</string>
</dict>
</plist>
EOF
    launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null || true
    # bootout ist asynchron: warten, bis der alte Dienst wirklich weg ist
    i=0; while launchctl print "$DOMAIN/$LABEL" >/dev/null 2>&1 && [ $i -lt 20 ]; do sleep 0.5; i=$((i+1)); done
    launchctl bootstrap "$DOMAIN" "$PLIST"
    echo "Eingerichtet: $PLIST"
    ;;
  remove)
    launchctl bootout "$DOMAIN/$LABEL" 2>/dev/null || true
    rm -f "$PLIST"
    echo "Entfernt."
    ;;
  status)
    launchctl print "$DOMAIN/$LABEL" 2>/dev/null | grep -E "state =|pid =|last exit" || echo "nicht eingerichtet"
    ;;
  *)
    echo "Aufruf: $0 install | remove | status"; exit 1
    ;;
esac
