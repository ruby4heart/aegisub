#!/usr/bin/env python3
"""Writes src/pinyin_table.inc, which has the readings of Chinese characters for the search.

usage: pinyin.py pinyin_dict.json > src/pinyin_table.inc

The dictionary is the one of pypinyin (MIT licence, https://github.com/mozillazg/pypinyin),
which maps code points to readings with tone marks.
"""
import json
import sys
import unicodedata


def plain(reading):
    ret = ''.join(c for c in unicodedata.normalize('NFD', reading.replace('ü', 'v').replace('ǖ', 'v').replace('ǘ', 'v').replace('ǚ', 'v').replace('ǜ', 'v')) if not unicodedata.combining(c))
    return ret if ret.isascii() and ret.isalpha() else ''


def common(char):
    for name in ('gb2312', 'big5'):
        try:
            char.encode(name)
            return True
        except UnicodeEncodeError:
            pass
    return False


table = {}
for code, readings in json.load(open(sys.argv[1], encoding='utf-8')).items():
    char = chr(int(code))
    if not common(char):
        continue
    seen = []
    for reading in map(plain, readings.split(',')):
        if reading and reading not in seen:
            seen.append(reading)
    # The others are hardly ever meant
    for reading in seen[:2]:
        table.setdefault(reading, []).append(char)
print('// Made by tools/pinyin.py')
for reading in sorted(table):
    print('{"%s", "%s"},' % (reading, ''.join(sorted(table[reading]))))
