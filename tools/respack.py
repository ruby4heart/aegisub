#!/usr/bin/env python3

import sys, os
from collections import defaultdict

manifestfile, cppfile, hfile, sourcepath = sys.argv[1:]

with open(manifestfile, 'r') as manifest:
    files = dict(x.strip().split('|') if '|' in x else (x.strip(), None) for x in manifest.readlines() if x.strip() != '')    # type: ignore

buildpath = os.path.split(cppfile)[0]

for k in files:
    if files[k] == '':
        files[k] = None

    if files[k] != None:
        if not os.path.isfile(files[k]):
            print("{}: Failed to open '{}'".format(manifestfile, k))
            sys.exit(1)
        continue

    sf = os.path.join(sourcepath, k)
    bf = os.path.join(buildpath, k)

    if os.path.isfile(sf):
        files[k] = sf
    elif os.path.isfile(bf):
        files[k] = bf
    else:
        print("{}: Failed to open '{}'".format(manifestfile, k))
        sys.exit(1)

with open(cppfile, 'w') as cpp:
    cpp.write('#include "libresrc.h"\n')
    with open(hfile, 'w') as h:
        groups = defaultdict(list)
        modern = []

        for k in files:
            with open(files[k], 'rb') as f:
                data = [str(int(x)) for x in f.read()]

            datastr = ','.join(data)
            name = os.path.splitext(os.path.basename(k))[0]
            if os.path.dirname(k) == 'button_modern':
                # Line icon which either replaces a classic one or stands on its own
                classic = name
                if 'button/' + os.path.basename(k) in files:
                    name = 'modern_' + name
                modern.append((classic, name))
            cpp.write('const unsigned char {}[] = {{{}}};\n'.format(name, datastr))
            h.write('extern const unsigned char {}[{}];\n'.format(name, len(data)))

            if name.split('_')[-1].isnumeric() and not name.startswith('modern_'):
                groups['_'.join(name.split('_')[:-1])].append(name)

        if modern:
            cpp.write('const LibresrcModernIcon modern_icons[] = {{{}}};\n'.format(
                ', '.join('{{{}, {}, sizeof({})}}'.format(c, n, n) for c, n in modern)))
            h.write('extern const LibresrcModernIcon modern_icons[{}];\n'.format(len(modern)))

        if groups:
            h.write('\n')

        for group in sorted(groups):
            h.write('const LibresrcBlob {}[] = {{{}}};\n'.format(group, ', '.join('{{{}, sizeof({}), {}}}'.format(file, file, file.split('_')[-1]) for file in groups[group])))
