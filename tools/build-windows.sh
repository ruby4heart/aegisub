#!/bin/bash
# Builds the aegisub.exe of the finished packages on Linux.
#
# build-windows.sh <work dir>
#
# The result is <work dir>/build/aegisub.exe. Use package-windows.sh to put
# it together with everything else it needs. Needs the packages
#     g++-mingw-w64-x86-64-posix nasm cmake ninja-build ccache wine64 gettext
# and meson. Wine runs the small programs which are a part of the build.
set -e
src=$(cd "$(dirname "$0")/.." && pwd)
work=$1; [ -n "$work" ] || { echo "usage: $0 <work dir>"; exit 1; }
mkdir -p "$work"; cd "$work"; work=$PWD
host=x86_64-w64-mingw32 defines="-DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00"

if [ ! -f "$work/wx/bin/wx-config" ]; then
	cat > toolchain.cmake <<-END
		set(CMAKE_SYSTEM_NAME Windows)
		set(CMAKE_SYSTEM_PROCESSOR x86_64)
		set(CMAKE_C_COMPILER $host-gcc-posix)
		set(CMAKE_CXX_COMPILER $host-g++-posix)
		set(CMAKE_RC_COMPILER $host-windres)
		set(CMAKE_C_COMPILER_LAUNCHER ccache)
		set(CMAKE_CXX_COMPILER_LAUNCHER ccache)
		set(CMAKE_FIND_ROOT_PATH /usr/$host)
		set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
		set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
		set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
	END
	version=$(sed -n 's/^revision *= *//p' "$src/subprojects/wxWidgets.wrap")
	[ -d wx-src ] || git -c advice.detachedHead=false clone -q --depth 1 --recurse-submodules --shallow-submodules -b "$version" https://github.com/wxWidgets/wxWidgets.git wx-src
	flags="$defines -DNTDDI_VERSION=0x0A000006"
	cmake -S wx-src -B wx-build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$work/toolchain.cmake" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$work/wx" \
		-DCMAKE_CXX_STANDARD=20 -DCMAKE_C_FLAGS="$flags" -DCMAKE_CXX_FLAGS="$flags" -DwxBUILD_SHARED=OFF -DwxBUILD_MONOLITHIC=ON \
		-DwxUSE_WEBVIEW=OFF -DwxUSE_MEDIACTRL=OFF -DwxUSE_LIBWEBP=OFF -DwxUSE_LIBTIFF=OFF -DwxUSE_ZLIB=builtin -DwxUSE_LIBPNG=builtin \
		-DwxBUILD_TESTS=OFF -DwxBUILD_SAMPLES=OFF -DwxBUILD_PRECOMP=ON
	ninja -C wx-build install > wx.log || { tail -50 wx.log; exit 1; }
	# wx-config doesn't know this part of the name
	for lib in wx/lib/*-Windows.a; do mv "$lib" "${lib%-Windows.a}.a"; done
fi

printf '#!/bin/sh\nexec env HOME="%s" WINEDEBUG=-all %s "$@"\n' "$work/wine" "$(command -v wine64 || echo /usr/lib/wine/wine64)" > wine.sh
chmod +x wine.sh; mkdir -p wine

quoted="'${defines// /\',\'}'"
cat > mingw64.ini <<END
[binaries]
c = ['ccache', '$host-gcc-posix']
cpp = ['ccache', '$host-g++-posix']
ar = '$host-gcc-ar-posix'
ranlib = '$host-gcc-ranlib-posix'
strip = '$host-strip'
windres = '$host-windres'
nasm = 'nasm'
cmake = 'cmake'
wx-config = '$work/wx/bin/wx-config'
exe_wrapper = '$work/wine.sh'
pkg-config = 'false'

[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'

[built-in options]
c_args = [$quoted]
cpp_args = [$quoted]
c_link_args = ['-static', '-static-libgcc']
cpp_link_args = ['-static', '-static-libgcc', '-static-libstdc++']

[properties]
needs_exe_wrapper = true
END

off() { for option; do echo "-D$option=disabled"; done; }
[ -f build/build.ninja ] || meson setup build "$src" --cross-file mingw64.ini -Dbuildtype=release -Ddefault_library=static -Dprefer_static=true \
	-Dwrap_mode=default --force-fallback-for=zlib,harfbuzz,freetype2,fribidi -Dfribidi:tests=false -Dfribidi:docs=false -Denable_update_checker=false -Db_pch=true \
	$(off freetype2:harfbuzz harfbuzz:freetype harfbuzz:cairo harfbuzz:glib harfbuzz:gobject harfbuzz:tests harfbuzz:docs libass:fontconfig \
		libpulse openal portaudio alsa fftw3 avisynth)
ninja -C build aegisub.exe
ls -la "$work/build/aegisub.exe"
