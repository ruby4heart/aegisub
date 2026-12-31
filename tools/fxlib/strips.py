#!/usr/bin/env python3
"""Let Aegisub make the pictures of the effect library.

usage: strips.py app_dir outdir workers wine-command...

The app dir has to contain fxlib/library.txt and the renderer. Effects which
need too much memory or time are listed in outdir/heavy.txt.
"""
import os
import subprocess
import sys
import threading
import time

LIMIT_MB, LIMIT_SECONDS = 2200, 60


def rss(pid):
    try:
        with open(f'/proc/{pid}/statm') as f:
            return int(f.read().split()[1]) * 4096 / 1e6
    except OSError:
        return 0


def work(n, app, out, count, wine):
    report = os.path.join(out, f'report{n}.tsv')
    env = {'HOME': os.environ['WINEHOME'], 'PATH': '/usr/bin:/bin', 'USER': 'root', 'DISPLAY': os.environ.get('DISPLAY', ':0'), 'WINEDEBUG': '-all',
           'AEGISUB_FX_STRIPS': f'{n}/{count};Z:' + out.replace('/', '\\'), 'AEGISUB_USER_DIR': 'Z:' + os.path.join(out, f'user{n}').replace('/', '\\')}
    os.makedirs(os.path.join(out, f'user{n}'), exist_ok=True)
    while True:
        p = subprocess.Popen(wine + ['aegisub.exe'], cwd=app, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        size, since, reason = -1, time.time(), ''
        while p.poll() is None:
            time.sleep(.2)
            now = os.path.getsize(report) if os.path.exists(report) else 0
            if now != size:
                size, since = now, time.time()
            mb = rss(p.pid)
            reason = f'{mb:.0f} MB' if mb > LIMIT_MB else 'time' if time.time() - since > LIMIT_SECONDS else ''
            if reason:
                p.kill()
                p.wait()
        if p.returncode == 0 and not reason:
            return
        tail = open(report, encoding='utf-8').read().rsplit('\n', 1)[1]
        if not tail:
            continue
        name = tail.split('\t')[0]
        with open(report, 'a', encoding='utf-8') as f:
            f.write(f'heavy\t0\t0\t0\t0\t{reason or "crash"}\n')
        with open(os.path.join(out, 'heavy.txt'), 'a') as f:
            f.write(f'{name}\t{reason or "crash"}\n')
        # Skipped from now on
        open(os.path.join(out, name + '.jpg'), 'w').close()


app, out, count = sys.argv[1], os.path.abspath(sys.argv[2]), int(sys.argv[3])
os.makedirs(out, exist_ok=True)
threads = [threading.Thread(target=work, args=(n, app, out, count, sys.argv[4:])) for n in range(count)]
for t in threads:
    t.start()
for t in threads:
    t.join()
