#!/bin/bash
# KeeKee Resolver Film Look installer — double-click to install the
# KeeKeeResolverFilmLook.ofx.bundle sitting next to this script into
# /Library/OFX/Plugins. The release zip is not signed by Apple: clear its
# download quarantine first (README.md, "설치"), or macOS blocks this script.
DIR="$(cd "$(dirname "$0")" && pwd)"

if [ ! -d "$DIR/KeeKeeResolverFilmLook.ofx.bundle" ]; then
    echo "KeeKeeResolverFilmLook.ofx.bundle not found next to this script."
    echo "Keep this script in the same folder as KeeKeeResolverFilmLook.ofx.bundle and run it again."
    read -r -p "Press Return to close..."
    exit 1
fi

echo "Installing KeeKee Resolver Film Look into /Library/OFX/Plugins (you may be asked for your password)..."
osascript -e "do shell script \"mkdir -p '/Library/OFX/Plugins' && rm -rf '/Library/OFX/Plugins/KeeKeeResolverFilmLook.ofx.bundle' && cp -Rf '$DIR/KeeKeeResolverFilmLook.ofx.bundle' '/Library/OFX/Plugins/'\" with administrator privileges"

if [ -d "/Library/OFX/Plugins/KeeKeeResolverFilmLook.ofx.bundle" ]; then
    echo
    echo "Installed. Restart DaVinci Resolve, then find it under:"
    echo "  Color page  ->  Effects  ->  OpenFX  ->  KeeKee  ->  KeeKee Resolver Film Look"
    echo "  Edit page   ->  Effects Library  ->  OpenFX  ->  KeeKee"
else
    echo "Installation failed."
fi
read -r -p "Press Return to close..."
