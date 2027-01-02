#!/usr/bin/env python3
"""Render the modern toolbar icons from Tabler Icons (MIT licence).

usage: gen-modern-icons.py TABLER_PACKAGE_DIR src/bitmaps

The strokes are stored in pure red, green and blue: red parts are painted in
the text colour, green ones in the accent colour of the theme by theme.cpp.
"""
import io
import re
import sys
from pathlib import Path

import cairosvg
from PIL import Image

ACCENT = set('''button_audio_commit button_color_one button_color_two button_color_three button_color_four button_play
easy_video easy_music easy_open easy_learn easy_magic easy_tap easy_dice easy_import easy_export easy_photo easy_package easy_fix easy_recent easy_puzzle easy_save easy_listen easy_write easy_title easy_beat easy_gif easy_alpha easy_clip easy_history easy_end easy_start button_playline button_playsel save_toolbutton save_as_toolbutton automation_toolbutton kara_mode kara_split_accept fx_library
fx_variants fx_meeting fx_match fx_flicker fx_mask fx_render fx_apply fx_karaoke visual_standard styling_toolbutton style_toolbutton
video_to_substart video_to_subend substart_to_video subend_to_video'''.split())
SIZES = [16, 20, 24, 32, 48, 64]

src, dst = Path(sys.argv[1]), Path(sys.argv[2])
out = dst / 'button_modern'
out.mkdir(exist_ok=True)
names = []
for line in (dst / 'modern-icons.txt').read_text().splitlines():
    name, icon = line.split()
    icon, _, extra = icon.partition('#')
    svg = (src / 'icons/outline' / f'{icon}.svg').read_text()
    colour = '#00ff00' if name in ACCENT else '#ff0000'
    for size in SIZES:
        # Lines thinner than a pixel turn into a grey smudge
        width = max(2.0 if size > 24 else 1.9, 24 / size * 1.15)
        s = re.sub(r'stroke-width="[\d.]+"', f'stroke-width="{width:.2f}"', svg).replace('currentColor', colour)
        if extra:
            s = s.replace('</svg>', '<circle cx="19.5" cy="19.5" r="5" fill="#ff0000"/>'
                          f'<text x="19.5" y="22.6" font-size="8.5" font-weight="bold" font-family="DejaVu Sans" text-anchor="middle" '
                          f'fill="#0000ff" stroke="none">{extra}</text></svg>')
        png = cairosvg.svg2png(bytestring=s.encode(), output_width=size, output_height=size)
        Image.open(io.BytesIO(png)).convert('RGBA').save(out / f'{name}_{size}.png', optimize=True)
        names.append(f'button_modern/{name}_{size}.png')
print(len(names), 'images')
