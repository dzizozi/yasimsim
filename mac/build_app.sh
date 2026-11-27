#!/bin/bash
# Build "YaSimsim.app" (menu bar) into /Applications and start it at login (LaunchAgent).
set -e
cd "$(dirname "$0")"
APP="YaSimsim.app"; DEST="/Applications/$APP"; LABEL="io.github.dzizozi.yasimsim"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
rm -rf "$APP"; mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
swiftc -O -o "$APP/Contents/MacOS/YaSimsim" YaSimsim.swift -framework AppKit -framework LocalAuthentication -framework Security
[ -f ../app/icons/icon.icns ] && cp ../app/icons/icon.icns "$APP/Contents/Resources/AppIcon.icns"
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
 <key>CFBundleIdentifier</key><string>io.github.dzizozi.yasimsim</string>
 <key>CFBundleName</key><string>YaSimsim</string>
 <key>CFBundleExecutable</key><string>YaSimsim</string>
 <key>CFBundleIconFile</key><string>AppIcon</string>
 <key>CFBundlePackageType</key><string>APPL</string>
 <key>CFBundleShortVersionString</key><string>0.1.0</string>
 <key>LSMinimumSystemVersion</key><string>13.0</string>
 <key>LSUIElement</key><true/>
 <key>NSHumanReadableCopyright</key><string>© 2026 Azzeddine EL KHALDI · MIT</string>
 <key>NSLocalNetworkUsageDescription</key><string>YaSimsim joins your PC on the local network or Tailscale to unlock it.</string>
 <key>NSAppTransportSecurity</key><dict><key>NSAllowsArbitraryLoads</key><true/></dict>
</dict></plist>
EOF
codesign --force --sign - "$APP"
launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null || true
rm -rf "$DEST"; cp -R "$APP" "$DEST"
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
sleep 2; launchctl print "gui/$(id -u)/$LABEL" | grep -E "state =" | head -1
echo BUILD-OK
