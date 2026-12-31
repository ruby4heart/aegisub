#!/usr/bin/env python3
"""Write fxlib/library.txt and, if the pictures exist already, fxlib/strips.bin.

usage: export.py items.json split.json outdir [folder with <id>.jpg files]
"""
import collections
import json
import os
import re
import struct
import sys


def clean(s):
    return ' '.join(s.replace('\t', ' ').splitlines())


# Templates which draw the letters from their own data have none for other characters
OWN_LETTERS = re.compile(r'\bfont_\w*\s*=\s*\{\s*\[\d+\]')
# Rows which only work for lines with some name in the actor field
ACTOR = re.compile(r'(fxgroup\.\w+\s*=\s*)\(line\.actor == "(\w+)"\)')


def notes_of(fixed, rows):
    text = ' '.join(r['new'][1] for r in rows.values())
    notes = [fixed] if fixed else []
    names = sorted({m[2] for m in ACTOR.finditer(text)})
    if names:
        notes.append('原来只对「说话人」为 %s 的行生效，现在对所有行生效' % '、'.join(names))
    if OWN_LETTERS.search(text):
        notes.append('只支持模板自带笔画数据的文字（多为英文字母），其他文字不会显示')
    return '；'.join(notes)


def styles_of(path):
    """Styles of a template by name"""
    text = open(path, encoding='utf-8-sig', errors='replace').read()
    return {l[6:].strip().split(',')[0]: l.strip() for l in text.splitlines() if l.startswith('Style:')}


def main(items_file, split_file, out, strips=None):
    data = json.load(open(items_file, encoding='utf-8'))
    split = sorted((json.loads(l) for l in open(split_file, encoding='utf-8')), key=lambda d: d['file'])
    items = data['items']
    by_file = collections.defaultdict(list)
    for it in items:
        by_file[it['file']].append(it)
    used = collections.Counter(it['dup'] or it['id'] for it in items)
    whole = {}
    heavy = set()
    if strips and os.path.exists(os.path.join(strips, 'heavy.txt')):
        heavy = {l.split('\t')[0] for l in open(os.path.join(strips, 'heavy.txt'))}
    ids, lines = [], ['# UTF-8, tabs between the fields. See src/fx_library.cpp']
    for t in data['templates']:
        num = t['num']
        rows, parts = {}, by_file[num]
        for it in parts:
            for r in it['rows']:
                rows[r['n']] = r
        # Rows which no part needs are still part of the whole template
        source = split[num - 1]['rows']
        styles = styles_of(split[num - 1]['file'])
        names = collections.Counter(r['style'] for r in source if r['kind'] == 'template')
        style = next((styles[n] for n, _ in names.most_common() if n in styles), styles.get('Default', ''))
        lines.append('\t'.join(['T', clean(t['title']), clean(t['file']), clean(notes_of(t['fixed'], rows)), clean(style)]))
        for n in sorted(rows):
            r = rows[n]
            lines.append('\t'.join(['R', str(n), r['kind'], str(r['layer']), clean(r['new'][0]), clean(ACTOR.sub(r'\1true', r['new'][1]))]))
        for it in parts:
            if it['dup']:
                continue
            flags = 'm' * it['mod'] + 'r' * it['random'] + 'c' * (it['unit'] == 'char') + 'h' * (it['id'] in heavy)
            lines.append('\t'.join(['P', it['id'], it['phase'], it['kind'], ','.join(it['tags']), flags, it['like'], str(it['n']), str(it['of']),
                                    str(used[it['id']]), ','.join(str(r['n']) for r in it['rows'])]))
            ids.append(it['id'])
        if not parts:
            continue
        # One whole template per style, as an effect is used for one style
        styles = collections.OrderedDict((s, 1) for it in parts for s in it['styles'])
        for k, s in enumerate(styles):
            mine = [it for it in parts if s in it['styles']]
            ns = sorted({r['n'] for it in mine for r in it['rows']})
            key = json.dumps([rows[n]['old'] for n in ns])
            wid = f'T{num}' + (f'-{k + 1}' if k else '')
            like = whole.setdefault(key, wid)
            tags = [x for x, _ in collections.Counter(x for it in mine for x in it['tags']).most_common()]
            flags = 'm' * any(it['mod'] for it in mine) + 'r' * any(it['random'] for it in mine) + 'c' * any(it['unit'] == 'char' for it in mine) + 'h' * (wid in heavy)
            kinds = {it['kind'] for it in mine}
            kind = 'image' if 'image' in kinds else 'particle' if 'particle' in kinds else 'shape' if 'shape' in kinds else 'text'
            lines.append('\t'.join(['P', wid, 'whole', kind, ','.join(tags), flags, like if like != wid else '', str(k + 1), str(len(styles)), '1', ','.join(map(str, ns))]))
            ids.append(wid)
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, 'library.txt'), 'w', encoding='utf-8', newline='\n').write('\n'.join(lines) + '\n')
    print(len(ids), 'effects')
    if strips:
        blobs = [(i, open(os.path.join(strips, i + '.jpg'), 'rb').read()) for i in ids if os.path.exists(os.path.join(strips, i + '.jpg'))]
        blobs = [b for b in blobs if b[1]]
        offset = 8 + sum(9 + len(i.encode()) for i, _ in blobs)
        with open(os.path.join(out, 'strips.bin'), 'wb') as f:
            f.write(b'FXST' + struct.pack('<I', len(blobs)))
            for i, b in blobs:
                f.write(bytes([len(i.encode())]) + i.encode() + struct.pack('<II', offset, len(b)))
                offset += len(b)
            for _, b in blobs:
                f.write(b)
        print(len(blobs), 'pictures', offset // 1024, 'KB')


main(*sys.argv[1:])
