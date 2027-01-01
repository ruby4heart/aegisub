#!/bin/bash
# Puts everything the cross-compiled Windows version needs into one folder.
#
# package-windows.sh <build dir> <output dir> [extras dir]
#
# Everything in the extras dir is copied over the result. This is meant for
# the parts which aren't in the repository: csri/VSFilterMod.dll, ffmpeg.exe
# and the effect library in fxlib/.
set -e
src=$(cd "$(dirname "$0")/.." && pwd)
build=$1 out=$2 extras=$3
[ -f "$build/aegisub.exe" ] || { echo "usage: $0 <build dir> <output dir> [extras dir]"; exit 1; }

# Without this the system uses the controls of Windows 2000: black boxes around icons, no transparency
grep -aq 'Microsoft.Windows.Common-Controls' "$build/aegisub.exe" || { echo "aegisub.exe has no dependency on version 6 of the common controls in its manifest"; exit 1; }

mkdir -p "$out"/{automation,csri,locale,licenses}
${STRIP:-x86_64-w64-mingw32-strip} -o "$out/aegisub.exe" "$build/aegisub.exe"

for dir in autoload demos include fxstudio; do
	mkdir -p "$out/automation/$dir"
	cp -r "$src/automation/$dir/." "$out/automation/$dir/"
done
find "$out/automation" -name meson.build -delete

wx=$(grep -oP "^wx-config = '\K[^']+" "$(dirname "$build")/mingw64.ini" 2>/dev/null || true)
while read -r lang; do
	[[ -z $lang || $lang == \#* ]] && continue
	mkdir -p "$out/locale/$lang"
	msgfmt -o "$out/locale/$lang/aegisub.mo" "$src/po/$lang.po"
	for name in "$lang" "${lang%%_*}"; do
		if [ -n "$wx" ] && [ -f "$(dirname "$wx")/../share/locale/$name/LC_MESSAGES/wxstd-3.3.mo" ]; then
			cp "$(dirname "$wx")/../share/locale/$name/LC_MESSAGES/wxstd-3.3.mo" "$out/locale/$lang/"
			break
		fi
	done
done < <(tr ' ' '\n' < "$src/po/LINGUAS")

cp -r "$src/packages/manual/." "$out/"
cp "$src/LICENCE" "$out/licenses/Aegisub.txt"
cp "$src"/packages/licenses/* "$out/licenses/"
for dir in "$src"/subprojects/*/; do
	name=$(basename "$dir"); name=${name%%-[0-9]*}
	case $name in packagecache|packagefiles|googletest*|checkasm|boost_*) continue;; esac
	for file in "$dir"{LICENSE,LICENSE.TXT,LICENSE.md,COPYING,COPYING.GPLv3,COPYING.LESSER,COPYING.MPL,COPYRIGHT,license.hunspell,license.myspell}; do
		[ -f "$file" ] && cp "$file" "$out/licenses/${name%%-04*} $(basename "$file" | sed 's/\.\(TXT\|md\)$//').txt"
	done
done
cp "$src"/subprojects/boost_*/LICENSE_1_0.txt "$out/licenses/boost.txt" 2>/dev/null || true
[ -n "$extras" ] && cp -r "$extras/." "$out/"
echo "$(du -sh "$out" | cut -f1) $out"
