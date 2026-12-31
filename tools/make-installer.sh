#!/bin/bash
# Makes an installer out of the folder written by package-windows.sh.
#
# make-installer.sh <package dir> <installer.exe> [version]
set -e
src=$(cd "$(dirname "$0")/.." && pwd)
dir=$(cd "$1" && pwd) out=$(realpath "$2") version=${3:-1.0}
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT

# The uninstaller only removes what was installed, not what the user added
(cd "$dir" && find . -type f ! -name config.json | cut -c3- | tr / '\\' | sed 's/\$/$$/g; s/.*/Delete "$INSTDIR\\&"/') > "$work/files.nsh"
(cd "$dir" && find . -mindepth 1 -type d | sort -r | cut -c3- | tr / '\\' | sed 's/\$/$$/g; s/.*/RMDir "$INSTDIR\\&"/') >> "$work/files.nsh"
size=$(du -sk "$dir" | cut -f1)

# makensis can only read names with Chinese characters in a UTF-8 locale
LC_ALL=C.UTF-8 makensis -V2 -INPUTCHARSET UTF8 -DSOURCE="$dir" -DOUTPUT="$out" -DVERSION="$version" -DSIZE="$size" -DFILES="$work/files.nsh" \
	-DICON="$src/src/bitmaps/windows/icon.ico" "$src/packages/win_installer/aegisub-fx.nsi"
ls -la "$out"
