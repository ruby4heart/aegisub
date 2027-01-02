Aegisub FX is made of the following programs and libraries. The licences are in
this folder. The program as a whole may be passed on under the terms of the GNU
General Public License version 3 (see "ffmpeg COPYING.GPLv3.txt").

Aegisub             BSD                 https://github.com/ruby4heart/aegisub (branch fx-studio)
VSFilterMod         GPL 3               https://github.com/Masaiki/VSFilterMod
FFmpeg 8.1          LGPL 2.1 / GPL 3    https://ffmpeg.org  (ffmpeg.exe is a GPL build, see tools/build-ffmpeg.sh)
x264 stable         GPL 2 or later      https://code.videolan.org/videolan/x264
nv-codec-headers 11 MIT                 https://github.com/FFmpeg/nv-codec-headers  (in ffmpeg.exe, for NVIDIA cards)
AMF headers 1.4.36  MIT                 https://github.com/GPUOpen-LibrariesAndSDKs/AMF  (in ffmpeg.exe, for AMD cards)
FFMS2               MIT / GPL           https://github.com/FFMS/ffms2
libass 0.17.5       ISC                 https://github.com/libass/libass
wxWidgets 3.3.4     wxWindows Licence   https://www.wxwidgets.org
FreeType 2.14.3     FTL                 https://freetype.org
HarfBuzz 14.5.1     MIT                 https://github.com/harfbuzz/harfbuzz
FriBidi 1.0.17      LGPL 2.1            https://github.com/fribidi/fribidi
ICU 67              ICU                 https://icu.unicode.org
Boost 1.83          Boost               https://www.boost.org
LuaJIT              MIT                 https://luajit.org
Hunspell 1.7.2      MPL / GPL / LGPL    https://github.com/hunspell/hunspell
uchardet 0.0.8      MPL / GPL / LGPL    https://www.freedesktop.org/wiki/Software/uchardet
libiconv            LGPL 2.1            https://www.gnu.org/software/libiconv
zlib, dav1d, luabins, CSRI              see their licences
Tabler Icons        MIT                 https://tabler.io/icons
ONNX Runtime 1.17.1 MIT                 https://github.com/microsoft/onnxruntime
Spleeter            MIT                 https://github.com/deezer/spleeter  (voice.onnx and music.onnx)
SenseVoice Small    FunASR licence      https://github.com/FunAudioLLM/SenseVoice  (tokens.txt; the model is downloaded when somebody wants it)
pinyin-data         MIT                 https://github.com/mozillazg/pinyin-data

The versions and addresses of the exact sources are in the *.wrap files in
subprojects/ of the Aegisub repository, the changes made to Aegisub are in its
history. The karaoke templates in fxlib/ belong to their authors, their names
are kept in the source of each effect.
