#!/bin/bash
# YaSimsim for Mac - double-click to uninstall.
LABEL="io.github.dzizozi.yasimsim"
launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
rm -f "$HOME/Library/LaunchAgents/$LABEL.plist"
rm -rf /Applications/YaSimsim.app "$HOME/Library/Application Support/YaSimsim"
security delete-generic-password -s YaSimsim >/dev/null 2>&1; while security delete-generic-password -s YaSimsim >/dev/null 2>&1; do :; done
echo "UNINSTALL-OK"
