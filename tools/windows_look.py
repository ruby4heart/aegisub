"""Starts the program on Windows, clicks through it and takes pictures of it.

python windows_look.py <folder of the program> <folder for the pictures>

Needs Pillow. The build on GitHub uses it to see what people will see.
"""

import ctypes
import json
import os
import shutil
import subprocess
import sys
import time
from ctypes import wintypes

from PIL import ImageGrab

user32 = ctypes.windll.user32
user32.SetProcessDPIAware()


class Mode(ctypes.Structure):
    _fields_ = [
        ('name', wintypes.WCHAR * 32), ('spec', wintypes.WORD), ('driver', wintypes.WORD), ('size', wintypes.WORD), ('extra', wintypes.WORD),
        ('fields', wintypes.DWORD), ('x', wintypes.LONG), ('y', wintypes.LONG), ('orientation', wintypes.DWORD), ('fixed', wintypes.DWORD),
        ('color', wintypes.SHORT), ('duplex', wintypes.SHORT), ('yres', wintypes.SHORT), ('tt', wintypes.SHORT), ('collate', wintypes.SHORT),
        ('form', wintypes.WCHAR * 32), ('log', wintypes.WORD), ('bits', wintypes.DWORD), ('width', wintypes.DWORD), ('height', wintypes.DWORD),
        ('flags', wintypes.DWORD), ('frequency', wintypes.DWORD), ('icm', wintypes.DWORD * 8)]


def set_resolution(width, height):
    mode = Mode()
    mode.size = ctypes.sizeof(Mode)
    user32.EnumDisplaySettingsW(None, -1, ctypes.byref(mode))
    print('screen', mode.width, mode.height)
    mode.width, mode.height, mode.fields = width, height, 0x80000 | 0x100000
    print('change', user32.ChangeDisplaySettingsW(ctypes.byref(mode), 0))


def windows(pid):
    """Visible windows of the process, the one on top first"""
    ret = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def add(handle, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(handle, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(handle):
            text = ctypes.create_unicode_buffer(300)
            user32.GetWindowTextW(handle, text, 300)
            rect = wintypes.RECT()
            user32.GetWindowRect(handle, ctypes.byref(rect))
            if rect.right > rect.left:
                ret.append((handle, text.value, (rect.left, rect.top, rect.right, rect.bottom)))
        return True
    user32.EnumWindows(add, 0)
    return ret


def dialog(pid):
    """Does the program show a dialog of the system?"""
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    def look(handle, _):
        owner = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(ctypes.c_void_p(handle), ctypes.byref(owner))
        name = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(ctypes.c_void_p(handle), name, 64)
        if owner.value == pid and name.value == '#32770' and user32.IsWindowVisible(ctypes.c_void_p(handle)):
            found.append(handle)
        return True

    user32.EnumWindows(look, 0)
    return bool(found)


class Program:
    def __init__(self, folder, out, name, options, files=()):
        self.out, self.name = out, name
        self.user = os.path.join(out, 'user-' + name)
        shutil.rmtree(self.user, ignore_errors=True)
        os.makedirs(self.user)
        app = {'Language': 'zh_CN', 'First Start': False, 'Theme Chosen': True}
        app.update(options)
        with open(os.path.join(self.user, 'config.json'), 'w') as f:
            json.dump({'App': app}, f)
        self.process = subprocess.Popen([os.path.join(folder, 'aegisub.exe'), *files], cwd=folder, env={**os.environ, 'AEGISUB_USER_DIR': self.user})
        for _ in range(120):
            time.sleep(.5)
            if self.process.poll() is not None or any('Aegisub' in title for _, title, _ in windows(self.process.pid)):
                break
        time.sleep(4)
        if self.process.poll() is not None:
            print(name, 'ended with', self.process.returncode)
            return
        handle = next((h for h, title, _ in windows(self.process.pid) if 'Aegisub' in title), None)
        if handle:
            user32.ShowWindow(handle, 1)
            user32.MoveWindow(handle, 0, 0, 1600, 990, True)
            user32.SetForegroundWindow(handle)
        time.sleep(1.5)

    def click(self, x, y, wait=1.0):
        user32.SetCursorPos(x, y)
        time.sleep(.2)
        user32.mouse_event(2, 0, 0, 0, 0)
        time.sleep(.05)
        user32.mouse_event(4, 0, 0, 0, 0)
        time.sleep(wait)

    def move(self, x, y):
        user32.SetCursorPos(x, y)
        time.sleep(.4)

    def key(self, *codes, wait=.6):
        for code in codes:
            user32.keybd_event(code, 0, 0, 0)
        for code in reversed(codes):
            user32.keybd_event(code, 0, 2, 0)
        time.sleep(wait)

    def type(self, text):
        for c in text:
            code = user32.VkKeyScanW(ord(c))
            keys = ([0x10] if code & 0x100 else []) + [code & 0xFF]
            self.key(*keys, wait=.04)
        time.sleep(.6)

    def picture(self, name):
        alive = self.process.poll() is None
        print(self.name, name, 'running' if alive else f'ended with {self.process.returncode}', [(t, r) for _, t, r in windows(self.process.pid)][:4])
        ImageGrab.grab().save(os.path.join(self.out, f'{self.name}-{name}.png'))

    def calm(self, name):
        """Nothing happens, so that nothing should be calculated or drawn over and over again"""
        def used():
            times = [wintypes.FILETIME() for _ in range(4)]
            ctypes.windll.kernel32.GetProcessTimes(wintypes.HANDLE(int(self.process._handle)), *map(ctypes.byref, times))
            return sum((t.dwHighDateTime << 32) + t.dwLowDateTime for t in times[2:]) / 1e7
        before = used()
        time.sleep(3)
        busy = (used() - before) / 3
        print(self.name, name, f'busy {busy:.0%}')
        return self.process.poll() is None and busy < .25

    def save(self, target, name):
        """Answer the question for the name of a file and wait until it is there"""
        # The first one of the system takes its time, and loses what is typed before
        for _ in range(40):
            if dialog(self.process.pid):
                break
            time.sleep(.5)
        time.sleep(3)
        self.key(0x11, ord('A'))
        self.type(target)
        self.key(0x0D, wait=3)
        for _ in range(90):
            if self.process.poll() is not None or os.path.exists(target):
                break
            time.sleep(1)
        time.sleep(2)
        self.picture(name)
        size = os.path.exists(target) and os.path.getsize(target)
        print(os.path.basename(target), size)
        return bool(size)

    def close(self):
        alive = self.process.poll() is None
        self.process.kill()
        self.process.wait()
        for folder, _, files in os.walk(self.user):
            if 'crash' in folder or folder.endswith('log'):
                for file in files:
                    shutil.copy(os.path.join(folder, file), os.path.join(self.out, f'{self.name}-{file}'))
        return alive


def starts(folder, out, count):
    """Start and close the program many times, as some problems only happen now and then"""
    user = os.path.join(out, 'user-starts')
    os.makedirs(user, exist_ok=True)
    codes = {}
    for n in range(count):
        with open(os.path.join(user, 'config.json'), 'w') as f:
            json.dump({'App': {'Language': 'zh_CN', 'First Start': False, 'Theme Chosen': True, 'Simple': n % 4 != 3}}, f)
        files = [[], ['speech.wav', 'speech.lrc'], ['speech.txt'], ['demo.ass']][n % 4]
        p = subprocess.Popen([os.path.join(folder, 'aegisub.exe'), *(os.path.join(out, file) for file in files)], cwd=folder, env={**os.environ, 'AEGISUB_USER_DIR': user})
        handle = None
        for _ in range(100):
            time.sleep(.1)
            handle = next((h for h, title, _ in windows(p.pid) if 'Aegisub' in title), None)
            if handle or p.poll() is not None:
                break
        time.sleep(1)
        # Close it in the usual way
        if p.poll() is None and handle:
            user32.PostMessageW(handle, 0x10, 0, 0)
            try:
                p.wait(5)
            except subprocess.TimeoutExpired:
                pass
        code = p.poll()
        if code is None:
            # The one with new words asks whether to save them
            code = 'asks' if n % 4 in (1, 2) else 'hangs'
            p.kill()
            p.wait()
        codes[code] = codes.get(code, 0) + 1
    print('starts', codes)
    return not set(codes) - {0, 'asks'}


def quiet(folder, out, sound):
    """Words which go on after the end of the song, and how busy the program is while nobody does anything"""
    words = os.path.join(out, 'longer.lrc')
    with open(words, 'w', encoding='utf-8') as f:
        f.write(''.join(f'[00:{n * 3 + 1:02d}.00]\u661f\u661f\u6302\u5728\u591c\u7a7a\u4e0a\n' for n in range(5)))
    good = True
    p = Program(folder, out, 'longer', {'Theme': 'light'}, [sound, words])
    p.picture('open')
    for name, x in (('text', 525), ('time', 640), ('look', 785), ('finish', 885)):
        p.click(x, 57, 5)
        good = p.calm(name) and good
    p.picture('finish')
    good = p.close() and good
    p = Program(folder, out, 'longer-pro', {'Theme': 'light', 'Simple': False}, [os.path.join(out, 'demo.ass')])
    time.sleep(3)
    good = p.calm('pro') and good
    good = p.close() and good
    p = Program(folder, out, 'longer-start', {'Theme': 'light'})
    time.sleep(3)
    good = p.calm('start') and good
    return p.close() and good


def everything(folder, out, sound, effect):
    """Search for an effect, play it, and make all kinds of videos"""
    words = os.path.join(out, 'speech.lrc')
    with open(words, 'w', encoding='utf-8') as f:
        f.write('[00:00.70]\u5f00\u653e\u65f6\u95f4\n[00:01.90]\u65e9\u4e0a\u4e5d\u70b9\u81f3\u4e0b\u5348\u4e94\u70b9\n[00:05.00]\n')
    p = Program(folder, out, 'full', {'Theme': 'light'}, [sound, words])
    p.picture('open')
    p.key(0x11, ord('F'), wait=1)
    p.type(effect)
    p.picture('search')
    p.key(0x0D, wait=10)
    p.picture('effect')
    p.click(45, 833, 2)
    p.picture('playing')
    p.click(45, 833, 1)
    p.click(885, 57, 2)
    p.click(1340, 332, 3)
    good = p.save(os.path.join(out, 'effect.mp4'), 'video')
    p.key(0x1B, wait=2)
    p.click(1240, 500, 3)
    p.picture('transparent-question')
    p.key(0x0D, wait=3)
    good = p.save(os.path.join(out, 'transparent.mov'), 'transparent') and good
    p.key(0x1B, wait=2)
    p.click(1470, 500, 3)
    p.picture('clip-question')
    p.key(0x0D, wait=3)
    good = p.save(os.path.join(out, 'clip.gif'), 'clip') and good
    good = p.close() and good

    p = Program(folder, out, 'studio', {'Theme': 'light', 'Simple': False}, [os.path.join(out, 'demo.ass')])
    p.click(226, 70, 8)
    p.picture('effects')
    return p.close() and good


def main():
    folder, out = map(os.path.abspath, sys.argv[1:3])
    os.makedirs(out, exist_ok=True)
    set_resolution(1920, 1080)
    time.sleep(2)
    good = True
    with open(os.path.join(out, 'demo.ass'), 'w', encoding='utf-8-sig') as f:
        f.write('[Script Info]\nScriptType: v4.00+\nPlayResX: 1920\nPlayResY: 1080\n\n[V4+ Styles]\n'
                'Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n'
                'Style: Default,Microsoft YaHei,90,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,4,2,2,20,20,60,1\n\n[Events]\n'
                'Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n'
                + ''.join(f'Dialogue: 0,0:00:{i * 4 + 1:02d}.00,0:00:{i * 4 + 5:02d}.00,Default,,0,0,0,,{t}\n' for i, t in enumerate(('星星挂在夜空上', '轻轻眨着小眼睛', '微风吹过小山岗'))))

    for theme in ('light', 'dark'):
        p = Program(folder, out, theme, {'Theme': theme})
        p.picture('start')
        # The tutorial brings its own song and pictures
        p.click(800, 603, 6)
        p.picture('tutorial')
        # Fill in the text, go to the times, let the program do them, then an effect
        for name, x, y, wait in (('filled', 1110, 412, 1), ('times', 1380, 942, 2), ('timed', 1110, 423, 3), ('strip', 353, 825, 1), ('effects', 1380, 942, 3), ('chosen', 1275, 480, 5)):
            p.click(x, y, wait)
            p.picture('tour-' + name)
        p.close()
        p = Program(folder, out, theme + '-song', {'Theme': theme}, [os.path.join(out, 'speech.wav'), os.path.join(out, 'speech.txt')])
        for name, x in (('text', 525), ('time', 640), ('look', 785), ('finish', 885)):
            p.click(x, 57, 3)
            p.move(500, 470)
            p.picture(name)
        p.key(0x11, ord('F'), wait=1)
        p.type('yinghua')
        p.picture('search')
        p.key(0x0D, wait=6)
        p.move(500, 470)
        p.picture('effect')
        good = p.close() and good

        p = Program(folder, out, theme + '-pro', {'Theme': theme, 'Simple': False}, [os.path.join(out, 'demo.ass')])
        p.picture('main')
        good = p.close() and good

    # Everything from a sound and its text to a video, with the real download
    sound, text = os.path.join(out, 'speech.wav'), os.path.join(out, 'speech.txt')
    if os.path.exists(sound):
        for name, files in (('sound', [sound]), ('words', [text])):
            p = Program(folder, out, name, {'Theme': 'light'}, files)
            p.picture('open')
            good = p.close() and good
        p = Program(folder, out, 'listen', {'Theme': 'light'}, [sound, text])
        p.picture('open')
        p.click(640, 57, 2)
        p.click(1380, 210, 2)
        p.picture('question')
        p.key(0x0D, wait=8)
        p.picture('download')
        model = os.path.join(p.user, 'listen', 'model.int8.onnx')
        for n in range(300):
            if os.path.exists(model) or p.process.poll() is not None or n > 30 and not os.path.exists(os.path.dirname(model)):
                break
            time.sleep(1)
        print('model', os.path.exists(model) and os.path.getsize(model))
        time.sleep(25)
        p.picture('times')
        p.click(785, 57, 2)
        p.click(1275, 480, 6)
        p.picture('effect')
        p.click(885, 57, 2)
        p.click(1340, 332, 3)
        p.picture('save')
        good = p.save(os.path.join(out, 'result.mp4'), 'made') and good
        good = p.close() and good
        good = everything(folder, out, sound, 'yinghua' if os.path.exists(os.path.join(folder, 'fxlib')) else 'daziji') and good
        good = quiet(folder, out, sound) and good
        good = starts(folder, out, 100) and good
    sys.exit(0 if good else 1)


if __name__ == '__main__':
    main()
