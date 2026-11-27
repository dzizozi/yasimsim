#!/bin/bash
# YaSimsim for Mac - double-click to install (copies the app to /Applications and starts it at every login).
cd "$(dirname "$0")"
APP="YaSimsim.app"; DEST="/Applications/$APP"; LABEL="io.github.dzizozi.yasimsim"; PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
echo "== YaSimsim for Mac =="
launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
rm -rf "$DEST" && cp -R "$APP" "$DEST" || { echo "Copy failed"; exit 1; }
xattr -dr com.apple.quarantine "$DEST" 2>/dev/null
mkdir -p "$HOME/Library/LaunchAgents"
cat > "$PLIST" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
 <key>Label</key><string>$LABEL</string>
 <key>ProgramArguments</key><array><string>$DEST/Contents/MacOS/YaSimsim</string></array>
 <key>RunAtLoad</key><true/><key>KeepAlive</key><true/>
 <key>ProcessType</key><string>Interactive</string><key>LimitLoadToSessionType</key><string>Aqua</string>
</dict></plist>
EOF
launchctl bootstrap "gui/$(id -u)" "$PLIST"
echo "INSTALL-OK : YaSimsim is in the menu bar (lock icon)."
