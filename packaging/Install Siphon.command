#!/bin/bash
# Installs Siphon into /Applications and clears the download quarantine flag.
cd "$(dirname "$0")"
set -e
rm -rf "/Applications/Siphon.app"
cp -R Siphon.app /Applications/
xattr -dr com.apple.quarantine "/Applications/Siphon.app" 2>/dev/null || true
echo ""
echo "  Siphon installed in Applications."
echo "  First time you press RECORD, macOS asks for Screen & System Audio Recording access."
echo "  Allow it in System Settings > Privacy & Security, then quit and reopen Siphon."
echo ""
open -a Siphon || true
