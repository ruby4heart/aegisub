#!/usr/bin/env python3
# Make the song and the picture for the tutorial of the simple mode.
#
# The melody is the folk song known as "Ah! vous dirai-je, maman" (18th
# century), the sounds and the picture are computed here.
#
# Usage: practice.py automation/fxstudio   (needs numpy, Pillow and ffmpeg)
import math, os, subprocess, sys, tempfile, wave
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

RATE = 44100
BEAT = .5
START = 2.0
NOTES = {'C': 60, 'D': 62, 'E': 64, 'F': 65, 'G': 67, 'A': 69}
MELODY = ['CCGGAAG', 'FFEEDDC', 'GGFFEED', 'GGFFEED', 'CCGGAAG', 'FFEEDDC']
CHORDS = [('C', 'C', 'F', 'C'), ('F', 'C', 'G', 'C'), ('C', 'F', 'C', 'G'), ('C', 'F', 'C', 'G'), ('C', 'C', 'F', 'C'), ('F', 'C', 'G', 'C')]
TRIADS = {'C': (48, 52, 55), 'F': (41, 45, 48), 'G': (43, 47, 50)}


def frequency(note):
    return 440 * 2 ** ((note - 69) / 12)


def music_box(note, length):
    t = np.arange(int(length * RATE)) / RATE
    f = frequency(note)
    out = sum(a * np.sin(2 * math.pi * f * k * t) * np.exp(-t * d) for k, a, d in ((1, 1, 2.6), (2, .35, 4), (3.01, .18, 7), (5.4, .07, 12)))
    return out * np.minimum(1, t / .004)


def pad(note, length):
    t = np.arange(int(length * RATE)) / RATE
    f = frequency(note)
    out = sum(np.sin(2 * math.pi * f * (1 + d) * k * t) / k ** 1.8 for d in (-.0015, .0015) for k in (1, 2, 3))
    return out * np.minimum(1, t / .12) * np.minimum(1, (length - t) / .25)


def add(out, sound, at, volume, pan=0.):
    i = int(at * RATE)
    sound = sound[:max(0, out.shape[0] - i)]
    out[i:i + len(sound), 0] += sound * volume * math.cos((pan + 1) * math.pi / 4)
    out[i:i + len(sound), 1] += sound * volume * math.sin((pan + 1) * math.pi / 4)


def song():
    length = START + len(MELODY) * 8 * BEAT + 3
    out = np.zeros((int(length * RATE), 2))
    for i, note in enumerate((72, 76, 79, 84)):
        add(out, music_box(note, 1.5), .4 + i * .2, .12, i / 3 - .5)
    for n, (line, chords) in enumerate(zip(MELODY, CHORDS)):
        at = START + n * 8 * BEAT
        for i, name in enumerate(line):
            add(out, music_box(NOTES[name] + 12, 2.2 if i == 6 else 1.3), at + i * BEAT, .5)
            add(out, music_box(NOTES[name], 1.2), at + i * BEAT, .16)
        for i, chord in enumerate(chords):
            for k, note in enumerate(TRIADS[chord]):
                add(out, pad(note + 12, 2 * BEAT + .2), at + 2 * i * BEAT, .035, k - 1)
                add(out, music_box(note + 12, 1), at + (2 * i + k % 2) * BEAT, .09, .5)
    add(out, music_box(72, 3), START + len(MELODY) * 8 * BEAT, .3)
    # A little room
    wet = np.zeros_like(out)
    for delay, volume in ((.031, .3), (.047, .24), (.071, .2), (.113, .15), (.173, .1), (.241, .07)):
        k = int(delay * RATE)
        wet[k:, 0] += out[:-k, 1] * volume
        wet[k:, 1] += out[:-k, 0] * volume
    out += wet
    return out / np.abs(out).max() * .82


def picture(width=1920, height=1080):
    random = np.random.default_rng(7)
    y = np.linspace(0, 1, height)[:, None]
    stops = [(0, (18, 22, 58)), (.45, (48, 52, 118)), (.75, (122, 94, 160)), (1, (222, 146, 150))]
    rows = np.stack([np.interp(y[:, 0], [s[0] for s in stops], [s[1][c] for s in stops]) for c in range(3)], 1)
    image = np.repeat(rows[:, None, :], width, 1)
    yy, xx = np.mgrid[0:height, 0:width]
    distance = np.hypot(xx - width * .78, yy - height * .22)
    image += (np.exp(-(distance / 260) ** 2) * 60)[:, :, None] * np.array([1, .95, .8])
    image = Image.fromarray(np.uint8(np.clip(image + random.random(image.shape) - .5, 0, 255)))
    # Everything with hard edges is drawn larger first
    scale = 2
    layer = Image.new('RGBA', (width * scale, height * scale))
    draw = ImageDraw.Draw(layer)
    for _ in range(230):
        x, h = random.random() * width, random.random() ** 1.4 * height * .62
        r = random.choice([.8, 1.1, 1.6, 2.4], p=[.4, .35, .18, .07])
        draw.ellipse([(x - r) * scale, (h - r) * scale, (x + r) * scale, (h + r) * scale], fill=(255, 250, 230, int(110 + random.random() * 140)))
    cx, cy, r = width * .78, height * .22, 62
    moon = Image.new('L', layer.size)
    d = ImageDraw.Draw(moon)
    d.ellipse([(cx - r) * scale, (cy - r) * scale, (cx + r) * scale, (cy + r) * scale], fill=255)
    d.ellipse([(cx - r + 34) * scale, (cy - r - 16) * scale, (cx + r + 34) * scale, (cy + r - 16) * scale], fill=0)
    layer.paste((255, 244, 206, 255), mask=moon)
    image.paste(layer.resize((width, height), Image.LANCZOS), mask=layer.resize((width, height), Image.LANCZOS))
    for base, size, colour, seed in ((.74, 70, (74, 66, 128), 1.3), (.82, 90, (48, 44, 96), 4.1), (.91, 60, (26, 26, 64), 8.2)):
        x = np.arange(width * scale) / scale
        line = height * base + size * (np.sin(x / 310 + seed) * .6 + np.sin(x / 127 + seed * 2) * .28 + np.sin(x / 53 + seed * 3) * .08)
        hills = Image.new('L', layer.size)
        points = list(zip(range(width * scale), (line * scale).tolist()))
        ImageDraw.Draw(hills).polygon(points + [(width * scale, height * scale), (0, height * scale)], fill=255)
        image.paste(Image.new('RGB', image.size, colour), mask=hills.resize((width, height), Image.LANCZOS))
    return image


if __name__ == '__main__':
    target = sys.argv[1]
    picture().save(os.path.join(target, 'practice.jpg'), quality=90)
    with tempfile.TemporaryDirectory() as temp:
        name = os.path.join(temp, 'practice.wav')
        with wave.open(name, 'wb') as out:
            out.setnchannels(2)
            out.setsampwidth(2)
            out.setframerate(RATE)
            out.writeframes((song() * 32767).astype('<i2').tobytes())
        subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', name, '-c:a', 'libvorbis', '-q:a', '4', os.path.join(target, 'practice.ogg')], check=True)
