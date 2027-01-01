#!/usr/bin/env python3
"""Repair templates of an exported library whose rows can't be used as they are.

usage: repair.py old_library.txt new_library.txt

One family of templates has nine effects in one file and picks one of them by
the name in the actor field. Their sizes are the ones of a picture of 640 x 480
pixels, they are made again for every syllable, and their colour is the text of
the line, which was a colour in the original file. With lyrics the brackets of
the tags broke, and every line had thousands of layers of text.

A few other rows fail for lines with one character or with a blank at the start.
"""
import re
import sys

W, H = 'meta.res_x/640', 'meta.res_y/480'
NOTE = '原来 9 种效果混在一起，现在各自独立；按画面大小铺开，背景半透明，能看到视频'
# A circle, as the letter which was used is missing in most fonts. Its size is 20, and the first one is for the drops
DOT = 'm 10 0 b 4 0 0 4 0 10 b 0 16 4 20 10 20 b 16 20 20 16 20 10 b 20 4 16 0 10 0'
SPARKLE = 'm 25 0 b 23 20 20 23 0 25 b 20 27 23 30 25 50 b 27 30 30 27 50 25 b 30 23 27 20 25 0 '
# Rows of every effect, as they are numbered in most of the files, with the code which they need
GROUPS = {
    'fade': ([23], []), 'time': ([24, 25], []), 'droplet': ([26, 27, 28], [14, 21, 22]),
    'splash': ([29, 30], [3, 15, 16]), 'splash2': ([31], [3, 15, 16]), 'splash3': ([32, 33, 34, 35], [3, 15, 16]),
    'wind': ([36], [1, 19, 20]), 'sky': ([37], [4, 17]), 'back': ([38], []), 'bubble': ([39], [2, 18, 19]),
}
TAGS = {
    'fade': ('shape', '渐变,淡入淡出'), 'time': ('shape', '旋转,模糊,渐变,发光,淡入淡出'), 'droplet': ('particle', '缩放,模糊,变色,移动'),
    'splash': ('particle', '移动,旋转,模糊,缩放,淡入淡出'), 'wind': ('particle', '移动,旋转,模糊,淡入淡出'), 'sky': ('shape', '变色,渐变,淡入淡出'),
    'back': ('shape', '渐变,淡入淡出'), 'bubble': ('particle', '移动,缩放,淡入淡出'),
}
MOD = ('fade', 'time', 'droplet', 'sky', 'back')
FILL = '+n80+n81+n82'
# Pieces which draw nothing at all
EMPTY = ('13.21', '76.3')


def px(value, scale):
    return f'!math.floor(({value})*{scale})!'


def swap(text, *pairs):
    for a, b in pairs:
        if a not in text:
            raise SystemExit(f'{a!r} is not in {text!r}')
        text = text.replace(a, b)
    return text


def dot(size):
    """A drop, as large as the dot in a letter of that size"""
    return re.sub(r'\d+', lambda m: f'!math.floor({m[0]}*({size})*.012*{H}+.5)!' if m[0] != '0' else '0', DOT)


BACK = (r'\p1}m -1 -1', rf'\fscx!{W}*100!\fscy!{H}*100!\p1}}m -1 -1')


def row_text(n, t):
    """New text of a row, n is its number in most of the files"""
    if n == 18:
        return re.sub(r',x1,(y1\w*),(x2\w*),(y2\w*)\)', lambda m: f',x1*{W},{m[1]}*{H},{m[2]}*{W},{m[3]}*{H})', t)
    if n == 23:
        return swap(t, (r'!$ldur-2000!', '!math.floor(math.max($ldur*.7,$ldur-2000))!'), (r'\t(500,', r'\1va(&H80&,&H80&,&HA0&,&HA0&)\t(500,'), BACK)
    if n == 24:
        return swap(t, (r'\t(0,', r'\1va(&H80&,&H80&,&HA0&,&HA0&)\t(0,'), (r'&HFFF9CE&)\t(', r'&HFFF9CE&))\t('), BACK)
    if n == 25:
        return swap(t, (r'\org(320,520)\pos(320,140)', rf'\org({px(320, W)},{px(520, H)})\pos({px(320, W)},{px(140, H)})\fscx{px(100, H)}\fscy{px(100, H)}'))
    if n == 26:
        return swap(t, ('pos(320,!math.floor((-5-30/j)/2)!)', f'pos($scenter,!math.floor((-5-30/j)/2*{H})!)'), (r'\fscy30000', r'\fscy!$smiddle*100!'),
                    (r'\fs!5+30/j!', ''), (r'\fnMS Mincho', ''), ('{\\bord2', '{\\p1\\bord2'), ('}・', '}' + dot('5+30/j')))
    if n == 27:
        y = f'!$smiddle+math.floor((5+18/j)/2*{H})!'
        return swap(t, ('!300+math.floor((5+18/j)/2)!', y), ('move(320,', 'move($scenter,'), ('!320+math.random(-15,15)!', f'!$scenter+math.floor(math.random(-15,15)*{H})!'),
 (r'\fs!5+18/j!', r'\p1'), (r'\fnMS Mincho', ''), ('}・', '}' + dot('5+18/j') + r'{\p0}'),
                    ('!5000+math.random(-1000,1000)!', f'!math.floor((5000+math.random(-1000,1000))*{H})!'),
                    (r'1.5\fscy100', r'1.5,\fscy100'))
    if n == 28:
        return swap(t, (r'\pos(320,300)\fs20\fscy15', rf'\pos($scenter,$smiddle)\p1\fscx{px(18, H)}\fscy{px(3, H)}'),
                    (r'\t(\fscx1700\fscy280\fs200)', rf'\t(\fscx{px(900, H)}\fscy{px(150, H)})'), (r'\fnMS Mincho', ''), ('・', DOT))
    if 29 <= n <= 35:
        density = re.search(r'spiral_splash\w*\(.*?,(\d+)\)!', t)[1]
        t = re.sub(r'(spiral_splash\w*\(math\.random\(\d+,\d+\)),(\d+),(\d+),(\d+),', lambda m: f'{m[1]},math.floor({m[2]}*{W}),math.floor({m[3]}*{H}),math.floor({m[4]}*{H}),', t)
        # Every spiral has a colour of its own
        return swap(t, (r'\3c!line.text!', rf'\3c!_G.ass_color(_G.HSV_to_RGB(math.floor((j-1)/{density})*47%360,.7,1))!'),
                    (r'\t(\bord1\fscx50\fscy50)', rf'\fscx{px(100, H)}\fscy{px(100, H)}\t(\bord1\fscx{px(50, H)}\fscy{px(50, H)})'))
    if n == 36:
        y = '!math.random(20,460)!'
        t = swap(t, (y, f'!math.floor(math.random(20,460)*{H})!'), ('!640+math.random(-200,200)!', f'!math.floor((640+math.random(-200,200))*{W})!'),
                 (',!math.random(-200,200)!', f',!math.floor(math.random(-200,200)*{W})!'), ('!420+math.random(-100,100)!', f'!math.floor((420+math.random(-100,100))*{W})!'))
        # White was for lines without lyrics, which is what it was used for
        t = re.sub(r'\\1c!\(string\.len\(line\.text\)<1\) and "&HFFFFFF&" or "&H1617E7&"!', r'\\1c&HFFFFFF&', t)
        return re.sub(r'(randsize\w*)\(80,120\)', rf'\1(math.floor(80*{H}),math.floor(120*{H}))', t)
    if n == 37:
        return swap(t, ('&H33&', '&HA0&'), ('&H00&', '&H80&'), (r'&HFF&)\fad', r'&HFF&))\fad'), BACK)
    if n == 38:
        return swap(t, ('&H00&', '&H80&'), (r'&HFF&)\fad', r'&HFF&))\fad'), BACK)
    if n == 39:
        return re.sub(r'(randsize\w*)\(50,150\)', rf'\1(math.floor(50*{H}),math.floor(150*{H}))', t)
    return t


def main(source, target):
    blocks, head = [], []
    for line in open(source, encoding='utf-8', newline='').read().split('\n'):
        f = line.split('\t')
        if f[0] == 'T':
            blocks.append([f])
        elif blocks and line:
            blocks[-1].append(f)
        elif line:
            head.append(line)
    changed = []
    for block in blocks:
        title = block[0]
        for p in block:
            if p[0] == 'P' and p[1] in EMPTY:
                p[11] = '-0'
            elif p[0] == 'P' and len(p) > 12:
                p[12] = '+'.join(x for x in p[12].split('+') if x not in EMPTY)
        rows = {int(f[1]): f for f in block if f[0] == 'R'}
        for f in rows.values():
            effect, text = f[4], f[5]
            # The first character or syllable can be the only one
            text = re.sub(r'%\((cn_\w+)-(ci_\w+)\[2\]\)', r'%math.max(1,\1-\2[2])', text)
            text = re.sub(r'/\((cn_\w+)-1\)\)!', r'/math.max(1,\1-1))!', text)
            # There is no time left for the first ones of many syllables
            text = text.replace('math.random(line.duration)', 'math.random(math.max(1,line.duration))')
            text = text.replace('math.random((line.duration-delay_do)/10)', 'math.random(math.max(1,(line.duration-delay_do)/10))')
            # A syllable which is so short that it's made only once
            text = text.replace('/(maxj-1)', '/math.max(1,maxj-1)')
            # It counted the blanks to know how many words there are
            text = re.sub(r' (word_\w+)\.width = \{\} ', r' \1.n = #\1.text \1.width = {} ', text)
            # A tag without its backslash
            text = re.sub(r'\{an(\d\\)', r'{\\an\1', text)
            # The first syllable can be blank, and the function is needed for it as well
            if f[2] == 'code' and text.startswith('function '):
                effect = effect.replace(' noblank', '')
            # A blank syllable has no particles
            if effect == 'template notext' and re.match(r'!maxloop\(loop_num_\w+\)!!retime\("postline",', text):
                effect += ' noblank'
            if (effect, text) != (f[4], f[5]):
                f[4], f[5] = effect, text
                changed += [p[1] for p in block if p[0] == 'P' and f[1] in p[10].split(',')]
        if not any('spiral_splash' in f[5] and 'line.text' in f[5] for f in rows.values()):
            continue
        # One of the files has no shape for the sparks and all later rows one number lower
        first = 3 not in rows or 'sparkle' not in rows[3][5]
        suffix = re.search(r'feather(_\w+)=', rows[1][5])[1]

        def real(n):
            return n if not first else {3: 4, 4: 3}.get(n, n if n < 6 else n - 1)
        if first:
            rows[4] = ['R', '4', 'code', '0', 'code once all', f'sparkle{suffix}="{SPARKLE}"']
        rows[5] = ['R', '5', 'code', '0', 'code syl all', f'fxgroup.once{suffix}=(syl.i==1)']
        for n in range(16, 40):
            f = rows[real(n)]
            f[5] = row_text(n, f[5])
            if first:
                f[5] = f[5].replace('!sparkle!', f'!sparkle{suffix}!')
            if f[2] == 'template' and not 26 <= n <= 28:
                f[4] = f'template notext fxgroup once{suffix}'

        def needs(group):
            own, code = GROUPS[group]
            return sorted(real(n) for n in own + code + ([5] if group != 'droplet' else []))
        number = title[2].startswith('hajimete') and re.search(r'FX1(?:（(\w+)）)?$', title[2])
        t = next(p[1] for p in block if p[0] == 'P' and p[2] == 'whole')
        num = t[1:]
        if number:
            kind = number[1] or 'splash'
        else:
            kind = 'droplet'
        names = {'fade': '黄昏渐隐', 'time': '昼夜与太阳', 'droplet': '水滴落下', 'splash': '星光飞溅·两边', 'splash2': '星光飞溅·中间', 'splash3': '星光飞溅·四角',
                 'wind': '羽毛飘过', 'sky': '天空变幻', 'bubble': '泡泡上升'}
        title[1] = names[kind] if number and number[1] else '大片烟花星星' if number else '水滴·星光飞溅'
        title[3] = NOTE
        pieces = {'38': ['fade', 'time', 'droplet', 'wind', 'sky', 'back'], '418': ['droplet', 'wind', 'splash'], '419': ['bubble', 'back'], '420': ['droplet'],
                  '421': ['fade'], '422': ['sky'], '423': ['splash2'], '424': ['splash3'], '426': ['time'], '427': ['wind']}.get(num, [])
        ids = {'droplet': 26, 'wind': 36, 'splash': 29, 'splash2': 31, 'splash3': 32, 'fade': 23, 'time': 24, 'sky': 37, 'back': 38, 'bubble': 36}
        old = {p[1]: p for p in block if p[0] == 'P'}
        out = []
        for g in pieces:
            pid = f'{num}.{ids[g] - first}'
            look, tags = TAGS[g.rstrip('23')]
            before = old.get(pid)
            # The pieces which are shown are the ones in the file with their name
            home = {'droplet': '420.26', 'wind': '427.36', 'fade': '421.23', 'time': '426.24', 'sky': '422.37', 'back': '419.38'}.get(g, pid)
            like = home if home != pid else ''
            out.append(['P', pid, 'in' if g == 'droplet' else 'line', look, tags, 'm' * (g in MOD) + 'r' * (g not in ('fade', 'time', 'back')), like,
                        before[7] if before else '1', before[8] if before else '1', before[9] if before else '1', ','.join(map(str, needs(g))), '-2'])
        recipe = {'38': '420.26+423.31', '418': '418.29', '419': '419.38+419.36', '420': '420.26', '421': '421.23', '422': '422.37', '423': '423.31',
                  '424': '424.32', '425': '418.29', '426': '426.24', '427': '427.36'}[num]
        whole = ['splash2', 'droplet'] if num == '38' else ['back', 'bubble'] if kind == 'bubble' else [kind]
        tags = list(dict.fromkeys(x for g in whole for x in TAGS[g.rstrip('23')][1].split(',')))
        out.append(['P', t, 'whole', 'particle' if any(TAGS[g.rstrip('23')][0] == 'particle' for g in whole) else 'shape', ','.join(tags),
                    'm' * any(g in MOD for g in whole) + 'r' * (kind not in ('fade', 'time')), 'T418' if num == '425' else '', '1', '1', '1',
                    ','.join(map(str, sorted({n for g in whole for n in needs(g)}))), '', recipe + FILL])
        block[:] = [title] + [rows[n] for n in sorted(rows)] + out
        changed += [p[1] for p in out]
    open(target, 'w', encoding='utf-8', newline='').write('\n'.join(head + ['\t'.join(f) for b in blocks for f in b]) + '\n')
    print(' '.join(dict.fromkeys(changed)))


main(*sys.argv[1:])
