#!/usr/bin/env python3
"""Turn the results of split.lua into the items of the effect library.

usage: build.py split.json names.txt fixes.json out.json

A part is one or more template rows plus the code rows which they need. The
globals of every source file get their own suffix, so that parts of different
files can be used together.
"""
import collections
import difflib
import json
import os
import re
import sys

LUA_TOKEN = re.compile(r'''
    (?P<str>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|\[\[.*?\]\])
  | (?P<com>--[^\n]*)
  | (?P<num>0[xX][0-9a-fA-F]+|\d+\.?\d*(?:[eE][+-]?\d+)?|\.\d+)
  | (?P<id>[A-Za-z_]\w*)
  | (?P<op>\.\.\.|\.\.|==|~=|<=|>=|[^\s])
  | (?P<ws>\s+)''', re.X | re.S)
BUILTIN = set('''meta string math _G tenv retime fxgroup relayer restyle maxloop maxloops loopctl recall remember remember_line
remember_syl remember_basesyl remember_if line syl basesyl orgline j maxj aegisub unicode'''.split())
KEYWORDS = set('''and break do else elseif end false for function goto if in local nil not or repeat return then true
until while'''.split())
FLAGS = {'all', 'noblank', 'notext', 'multi', 'keeptags', 'char', 'syl', 'furi', 'noblankall', 'repeat', 'loop', 'fx',
         'fxgroup', 'line', 'pre-line', 'once'}


def rename_lua(code, names):
    """Rename global variables in Lua code, names maps old to new ones"""
    toks = [(m.lastgroup, m.group()) for m in LUA_TOKEN.finditer(code)]
    out, brackets = [], []
    solid = [i for i, t in enumerate(toks) if t[0] not in ('ws', 'com')]
    at = {i: n for n, i in enumerate(solid)}

    def near(i, d):
        n = at[i] + d
        return toks[solid[n]][1] if 0 <= n < len(solid) else ''
    for i, (kind, text) in enumerate(toks):
        if kind == 'op' and text in '({[':
            brackets.append(text)
        elif kind == 'op' and text in ')}]' and brackets:
            brackets.pop()
        elif kind == 'id' and text in names and text not in KEYWORDS:
            before = near(i, -1)
            field = before in ('.', ':') and not (before == '.' and near(i, -2) in ('tenv', 'fxgroup', 'recall'))
            key = brackets and brackets[-1] == '{' and near(i, 1) == '=' and before in ('{', ',', ';')
            if not field and not key and before != '$':
                text = names[text]
        elif kind == 'str' and text[1:-1] in names and near(i, -1) == '(' and near(i, -2).startswith(('remember', 'recall')):
            text = text[0] + names[text[1:-1]] + text[-1]
        elif kind == 'str' and text[1:-1] in names and near(i, -1) == '[' and near(i, -2) in ('fxgroup', 'recall', 'tenv'):
            text = text[0] + names[text[1:-1]] + text[-1]
        out.append(text)
    return ''.join(out)


def rename_text(text, names):
    parts = re.split(r'(!.*?!)', text)
    return ''.join('!' + rename_lua(p[1:-1], names) + '!' if len(p) > 1 and p[0] == '!' == p[-1] else p for p in parts)


def words(effect):
    return effect.lower().split()


def rename_effect(effect, names):
    w = effect.split()
    for i, x in enumerate(w):
        if i and w[i - 1].lower() == 'fxgroup' and x in names:
            w[i] = names[x]
    # "template line name"
    low = [x.lower() for x in w]
    if low[0] == 'template' and len(w) > 2 and low[1] in ('line', 'pre-line') and w[2] in names:
        w[2] = names[w[2]]
    return ' '.join(w)


# Parts whose functions are called in a way which split.lua doesn't see
NEED_ALL_CODE = {(18, 19), (18, 20)}
# Only one more row, which fills a table
NEED_CODE = {(108, 13): {2}}

PHASE = {'start2syl': 'in', 'starl2syl': 'in', 'presyl': 'in', 'preline': 'in', 'syl': 'sing', 'sylpct': 'sing',
         'syl2end': 'out', 'postsyl': 'out', 'postline': 'out', 'line': 'line', None: 'line'}
TAGS = [
    ('移动', r'\\move|\\mover|\\moves[34]|\\jitter'), ('缩放', r'\\t\([^)]*\\fsc|\\fsc[xy]?\d'), ('旋转', r'\\fr[xyzs]?|\\org'),
    ('模糊', r'\\blur|\\be\d|\\be!'), ('变色', r'\\t\([^)]*\\[1-4]?c&?|ass_color|HSV_to_RGB|HSL'), ('渐变', r'\\[1-4]v[ca]'),
    ('变形', r'\\distort|\\fax|\\fay|\\rnd|\\ortho'), ('抖动', r'\\jitter|\\t\([^)]*\\fr[^)]*\).*\\t\([^)]*\\fr'),
    ('曲线', r'\\moves[34]|\\mover|bezier|math\.(sin|cos)|circle|Draw_pen'), ('裁剪', r'\\i?clip'),
    ('贴图', r'\\[1-4]img|\\p?1?img|\.png'), ('发光', r'\\blur(?:[5-9]|\d\d)|\\be\d\d'), ('频闪', r'\\t\([^)]*alpha.*\\t\([^)]*alpha.*\\t\([^)]*alpha'),
    ('淡入淡出', r'\\fad')]
MOD = re.compile(r'\\(?:fsvp|frs|rnd[xyzs]?|distort|z[-\d.!$]|ortho|jitter|mover|moves[34]|movevc|[1-4]v[ca]|[1-4]img|lua|fsc[-\d.!$])')


def info(row, code):
    text, w = row['text'], words(row['effect'])
    m = re.search(r'retime\(\s*"([^"]+)"', text)
    phase = PHASE.get(m.group(1) if m else None, 'line')
    if m and m.group(1) in ('line', 'preline', 'postline') and {'line', 'pre-line'} & set(w[1:3]):
        phase = 'line' if m.group(1) == 'line' else phase
    shape = 'notext' in w or re.search(r'\\p[1-9]', text) is not None
    loops = [int(x) for x in re.findall(r'maxloops?\((\d+)', text)] + \
            [int(w[i + 1]) for i, x in enumerate(w[:-1]) if x == 'loop' and w[i + 1].isdigit()]
    unit = 'char' if 'char' in w else 'furi' if 'furi' in w else 'line' if {'line', 'pre-line'} & set(w[1:3]) else 'syl'
    img = re.search(r'\\[1-4]img|\.png', text + code) is not None
    dots = re.search(r'\\p[1-9][^}]*\}m 0 0 l 1 0 1? ?(?:l )?1? ?1', text) is not None
    kind = 'image' if img else 'text' if not shape else \
        'particle' if max(loops + [1]) >= 6 or dots or re.search(r'maxloops?\([^\d)]', text) else 'shape'
    return phase, kind, unit


def plain(text):
    text = re.sub(r'm (?:-?[\d.]+ -?[\d.]+ ?|[mlbsc] ?)+', 'm # ', text)
    text = re.sub(r'&H[0-9A-Fa-f]*&?', 'C', text)
    return re.sub(r'-?\d+\.?\d*', '#', text)


DEFINES = re.compile(r'\bfunction\s+([A-Za-z_]\w*)\s*\(|\b([A-Za-z_]\w*)\s*=\s*\{')


def complete(rows, used):
    """Add code which a function only needs for some lines

    The rows a piece needs were found by running it, so the ones for other
    branches of a function can be missing.
    """
    where = {}
    for i, r in enumerate(rows, 1):
        if r['kind'] == 'code' and 'once' in r['effect'].split():
            for m in DEFINES.finditer(r['text']):
                where.setdefault(m[1] or m[2], []).append(i)
    used, todo = set(used), list(used)
    while todo:
        text = rows[todo.pop() - 1]
        if text['kind'] != 'code' or 'function' not in text['text']:
            continue
        for word in sorted(set(re.findall(r'[A-Za-z_]\w*', text['text']))):
            if word in where and not used & set(where[word]):
                used.add(where[word][0])
                todo.append(where[word][0])
    return used


def main(split, names_file, fixes_file, out_file):
    titles = {}
    for l in open(names_file, encoding='utf-8'):
        if '|' not in l:
            continue
        a, name = l.rstrip('\n').split('|', 1)
        a, _, b = a.partition('-')
        nums = range(int(a), int(b or a) + 1)
        for k, n in enumerate(nums):
            titles[n] = name + (f' {k + 1}' if len(nums) > 1 else '')
    fixes = json.load(open(fixes_file, encoding='utf-8'))
    files = [json.loads(l) for l in open(split, encoding='utf-8')]
    files.sort(key=lambda d: d['file'])
    items, templates = [], []
    for num, d in enumerate(files, 1):
        stem = os.path.basename(d['file'])[:-4]
        rows = d['rows']
        suffix = '_' + 'abcdefghijklmnopqrstuvwxyz'[num // 26] + 'abcdefghijklmnopqrstuvwxyz'[num % 26]
        names = {w for r in rows for w in r['writes'] if re.fullmatch(r'[A-Za-z_]\w*', w)} - BUILTIN
        for r in rows:
            w = r['effect'].split()
            low = [x.lower() for x in w]
            for i, x in enumerate(low[:-1]):
                if x == 'fxgroup':
                    names.add(w[i + 1])
            if low[0] == 'template' and len(w) > 2 and low[1] in ('line', 'pre-line') and low[2] not in FLAGS:
                names.add(w[2])
            names |= set(re.findall(r'(?:remember\w*|recall)\(\s*["\'](\w+)["\']', r['text']))
            names |= set(re.findall(r'(?:recall|fxgroup)\.(\w+)', r['text']))
        names = {n: n + suffix for n in names}
        parts = {p['row']: p for p in d['parts']}
        # Layers of the same thing belong together
        groups = []
        for i, r in enumerate(rows, 1):
            if r['kind'] != 'template' or i not in parts:
                continue
            p = parts[i]
            if p['status'] == 'broken' or not p['want'] or p['neg'] >= p['want']:
                continue
            code = ' '.join(rows[u - 1]['text'] for u in p['uses'])
            what = info(r, code)
            if groups:
                g = groups[-1]
                if g['what'] == what and len(g['rows']) < 8 and \
                        difflib.SequenceMatcher(None, plain(g['last'])[:400], plain(r['text'])[:400], autojunk=False).ratio() > .72:
                    g['rows'].append(i)
                    g['uses'] |= set(p['uses'])
                    g['last'] = r['text']
                    continue
            # Only prepares something for other rows
            if i in (fixes.get(stem) or {}).get('hide', []):
                continue
            groups.append({'what': what, 'rows': [i], 'uses': set(p['uses']), 'last': r['text']})
        ids = []
        count = collections.Counter(g['what'][:2] for g in groups)
        seen = collections.Counter()
        for g in groups:
            phase, kind, unit = g['what']
            if (num, g['rows'][0]) in NEED_ALL_CODE:
                g['uses'] |= {i for i, r in enumerate(rows, 1) if r['kind'] == 'code'}
            g['uses'] = complete(rows, g['uses'] | NEED_CODE.get((num, g['rows'][0]), set()))
            used = sorted(set(g['rows']) | g['uses'])
            text = ' '.join(rows[u - 1]['text'] for u in g['rows'])
            alltext = ' '.join(rows[u - 1]['text'] for u in used)
            seen[g['what'][:2]] += 1
            item = {
                'id': f'{num}.{g["rows"][0]}', 'file': num, 'n': seen[g['what'][:2]], 'of': count[g['what'][:2]],
                'title': titles[num], 'phase': phase, 'kind': kind, 'unit': unit,
                'tags': [t for t, rx in TAGS if re.search(rx, text)],
                'mod': bool(MOD.search(text)), 'image': '贴图' if kind == 'image' else '',
                'random': 'math.random' in alltext, 'layers': len(g['rows']),
                'first': min(parts[i].get('first', 0) for i in g['rows']), 'last': max(parts[i].get('last', 0) for i in g['rows']),
                'count': sum(parts[i]['want'] for i in g['rows']),
                'styles': sorted({rows[u - 1]['style'] for u in g['rows']}),
                'rows': [{'n': u, 'kind': rows[u - 1]['kind'], 'layer': rows[u - 1]['layer'], 'style': rows[u - 1]['style'],
                          'old': [rows[u - 1]['effect'], rows[u - 1]['text']],
                          'new': [rename_effect(rows[u - 1]['effect'], names),
                                  (rename_lua if rows[u - 1]['kind'] == 'code' else rename_text)(rows[u - 1]['text'], names)]}
                         for u in used],
                'key': json.dumps([[rows[u - 1]['effect'], rows[u - 1]['text']] for u in used], ensure_ascii=False),
                'similar': json.dumps([plain(rows[u - 1]['effect'] + rows[u - 1]['text']) for u in g['rows']], ensure_ascii=False),
            }
            items.append(item)
            ids.append(item['id'])
        templates.append({'num': num, 'title': titles[num], 'file': stem, 'parts': ids, 'fixed': (fixes.get(stem) or {}).get('note', '')})
    first, similar = {}, {}
    for it in items:
        key, sim = it.pop('key'), it.pop('similar')
        original = first.setdefault(key, it['id'])
        it['dup'] = original if original != it['id'] else ''
        if not it['dup']:
            s = similar.setdefault(sim, it['id'])
            it['like'] = s if s != it['id'] else ''
        else:
            it['like'] = ''
    json.dump({'items': items, 'templates': templates}, open(out_file, 'w', encoding='utf-8'), ensure_ascii=False)
    c = collections.Counter()
    for it in items:
        c['parts'] += 1
        c['duplicates'] += bool(it['dup'])
        c['similar'] += bool(it['like'])
        if not it['dup']:
            c[it['phase']] += 1
            c[it['kind']] += 1
            c['mod'] += it['mod']
            c['random'] += it['random']
    print(dict(c), 'templates', len(templates), 'empty', [t['num'] for t in templates if not t['parts']])


main(*sys.argv[1:])
