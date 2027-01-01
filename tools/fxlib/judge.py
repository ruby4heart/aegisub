#!/usr/bin/env python3
"""Decides from the measurements of fx_check.cpp how every piece can be used.

usage: judge.py folder,folder...  single.tsv  library.txt originals.txt ... [--write]  > pieces.tsv

The folders have the result*.tsv, single.tsv comes from pairs.lua. --write puts
the result into the libraries.

Writes: id, places, quality, note. Places are the parts of a line in which
the piece shows the text by itself: i (before a syllable is sung), s (while
it's sung) and o (until the line ends), or - for everything which is only
added to the text. The quality is 2 if it fits to everything else, 1 if the
text jumps or is hard to read for a moment, 0 if it can't be used.
"""
import glob
import os
import sys

START, END = 2000, 4400
SUNG = [(2000, 2600), (2600, 3200), (3200, 3800), (3800, 4400)]


def read(folder):
    jobs, job = {}, None
    for name in sorted(glob.glob(os.path.join(folder, 'result*.tsv'))):
        for line in open(name, encoding='utf-8', errors='replace'):
            f = line.rstrip('\n').split('\t')
            if f[0] == 'J':
                job = None
                if len(f) >= 4:
                    job = jobs[f[1]] = {'ok': f[2] == 'ok', 'lines': int(f[3]), 'error': f[4] if len(f) > 4 else '', 'frames': []}
            elif job is None:
                continue
            elif f[0] == 'T':
                job['time'] = float(f[1]), float(f[2])
            elif len(f) == 5:
                job['frames'].append((int(f[0]), [[float(x) for x in s.split()] for s in f[1:]]))
    return jobs


def readable(m):
    """The letters are there, and they aren't only a blurred spot"""
    return m[0] > .72 and m[0] - m[4] > .45


def there(m):
    return m[0] > .3


def contrast(m):
    return max(abs(m[i] - m[i + 4]) for i in (1, 2, 3))


def judge(job, kind, phase):
    if not job['ok']:
        return '-', 0, 'error: ' + job['error'][:120]
    if not job['lines']:
        return '-', 0, 'nothing'
    frames = job['frames']

    if kind != 'text':
        # The text is there as well, so that it can be seen whether it's hidden
        during = [sum(contrast(m) < .25 for m in ms) / 4 for t, ms in frames if START < t < END]
        hidden = sum(during) / max(1, (END - START) / 120)
        return '-', 1 if hidden > .3 else 2, 'hides the text %.0f%%' % (hidden * 100) if hidden > .3 else ''

    step = 60
    def at(syl, lo, hi, test):
        """How much of a time the text is there, None if that time is too short"""
        found = [test(ms[syl]) for t, ms in frames if lo < t < hi]
        n = max(len(found), int((hi - lo) / step))
        return sum(found) / n if n else None

    best = max((max((m[0] - m[4] for m in ms), default=0) for t, ms in frames), default=0)
    seen = [s for s in range(4) if any(readable(ms[s]) for t, ms in frames)]
    if len(seen) < 2:
        # A glow, a shadow or something like that
        return '-', 2 if best < .75 else 1, ''

    # Is the text there next to the moments at which one piece follows the other?
    before = [at(s, SUNG[s][0] - 130, SUNG[s][0], there) for s in (1, 2, 3)]
    early = [at(s, START - 130, START, there) for s in range(4)]
    start = [at(s, SUNG[s][0], SUNG[s][0] + 130, there) for s in range(4)]
    stop = [at(s, SUNG[s][1] - 130, SUNG[s][1], there) for s in range(4)]
    middle = [at(s, SUNG[s][0], SUNG[s][1], there) for s in range(4)]
    after = [at(s, SUNG[s][1], SUNG[s][1] + 130, there) for s in (0, 1, 2)]
    late = [at(s, END, END + 130, there) for s in range(4)]
    most = lambda x: sorted(x)[len(x) // 2 - (len(x) % 2 == 0)] >= .5
    i, s, o = most(before), most(middle) and most(start) and most(stop), most(after)
    # Overlapping a bit with what comes before and after is fine, so only what
    # stays for most of the time takes that place as well
    if phase != 'in': i = i and (at(3, START, SUNG[3][0], there) >= .5 or phase == 'line')
    if phase != 'out': o = o and (at(0, SUNG[0][1], END, there) >= .5 or phase == 'line')
    clean = lambda lo, hi, syls: all((at(k, lo(k), hi(k), readable) or 0) >= .5 for k in syls)
    places = ('i' if i else '') + ('s' if s else '') + ('o' if o else '')
    notes = []
    quality = 2
    if i and not s and not clean(lambda k: SUNG[k][0] - 100, lambda k: SUNG[k][0], (1, 2, 3)):
        quality = 1; notes.append('other look at the end of the entrance')
    if s and not o and not clean(lambda k: SUNG[k][1] - 100, lambda k: SUNG[k][1], range(4)):
        quality = 1; notes.append('other look when it was sung')
    if o and not s and not clean(lambda k: SUNG[k][1], lambda k: SUNG[k][1] + 100, (0, 1, 2)):
        quality = 1; notes.append('other look at the start of the end')
    if not places:
        if most(early): places = 'l'      # Ends when the line starts
        elif most(late): places = 'r'     # Starts when the line ends
        elif most(middle): places = 's'; quality = 1; notes.append('not there all the time')
        # A flash above the text
        else: return '-', 2, ''
    # Words which go away while they're sung need nothing that lets them go away
    if phase == 'sing' and places == 's' and quality == 1:
        begin = [at(k, SUNG[k][0], SUNG[k][0] + 190, readable) or 0 for k in range(4)]
        finish = [at(k, SUNG[k][1] - 70, SUNG[k][1] + 200, there) or 0 for k in range(4)]
        if sum(x >= .3 for x in begin) >= 3 and sum(x < .5 for x in finish) >= 3:
            places, quality, notes = 'so', 2, []
    # Gone for a moment and then there again
    for k in range(4):
        seen, since = False, None
        for t, ms in frames:
            if ms[k][0] >= .35:
                if seen and since and t - since >= 180 and quality == 2:
                    quality = 1
                    notes.append('vanishes for a moment')
                seen, since = True, None
            elif ms[k][0] < .25:
                since = since or t
    if i and o and not s:
        quality = 0; notes.append('not there while sung')
    return places, quality, '; '.join(notes)


def sentences(name):
    """Pieces which don't work with every kind of sentence, from pairs.lua single"""
    bad, large = {}, set()
    for line in open(name, encoding='utf-8', errors='replace'):
        f = line.rstrip('\n').split('\t')
        if f[2] != 'ok':
            bad.setdefault(f[0], []).append(f[1])
        elif int(f[4]) > 5000000:
            large.add(f[0])
    return bad, large


# Was looked at: what remains when it was sung is an echo of the text
FINE = {'n18'}
# Pieces which show nothing at all, so that the plain text isn't there either
HIDE = {'i': 'n80', 's': 'n81', 'o': 'n82'}


def write(name, found):
    """Put the places and the qualities into a library"""
    lines = []
    for line in open(name, encoding='utf-8', newline='\n'):
        f = line.rstrip('\n').split('\t')
        if f[0] == 'P' and f[2] != 'whole':
            del f[11:]
            if f[1] in HIDE.values():
                f.append(next(k for k, v in HIDE.items() if v == f[1]) + '2')
            elif f[1] in found:
                f.append(found[f[1]][0] + str(found[f[1]][1]))
        elif f[0] == 'P' and len(f) > 12 and f[12]:
            # A template which doesn't show the text all the time wants it like that
            parts = [x for x in f[12].split('+') if x not in HIDE.values()]
            shown = ''.join(found[x][0] for x in parts if x in found)
            f[12] = '+'.join(parts + [HIDE[k] for k in 'iso' if k not in shown])
        lines.append('\t'.join(f) + '\n')
    open(name, 'w', encoding='utf-8', newline='\n').writelines(lines)


def main(folders, tests, *libraries):
    store = '--write' in libraries
    libraries = [x for x in libraries if x != '--write']
    jobs, found = {}, {}
    for folder in folders.split(','):
        jobs.update(read(folder))
    bad, large = sentences(tests)
    for name in libraries:
        for line in open(name, encoding='utf-8'):
            f = line.rstrip('\n').split('\t')
            if f[0] != 'P' or f[2] == 'whole' or f[1] not in jobs:
                continue
            places, quality, note = judge(jobs[f[1]], f[3], f[2])
            if f[1] in bad:
                quality, note = 0, 'error with these sentences: ' + ' '.join(sorted(set(bad[f[1]])))
            elif f[1] in FINE:
                quality, note = 2, ''
            elif f[1] in large and quality == 2:
                quality, note = 1, 'too large for long lines'
            found[f[1]] = places, quality
            lead, tail = jobs[f[1]].get('time', (2, 4.4))
            print(f[1], f[2], f[3], places, quality, '%.2f' % (2 - lead), '%.2f' % (tail - 4.4), jobs[f[1]]['lines'], note, sep='\t')
    if store:
        for name in libraries:
            write(name, found)


if __name__ == '__main__':
    main(*sys.argv[1:])
