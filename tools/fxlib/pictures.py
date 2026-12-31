"""The file with the preview pictures of the effects, see FxLibrary::LoadStrips"""
import os
import struct


def write(path, folder, ids):
    """Put <id>.jpg of all ids into one file"""
    blobs = []
    for i in ids:
        name = os.path.join(folder, i + '.jpg')
        if os.path.exists(name) and os.path.getsize(name):
            blobs.append((i.encode(), open(name, 'rb').read()))
    offset = 8 + sum(9 + len(i) for i, _ in blobs)
    with open(path, 'wb') as f:
        f.write(b'FXST' + struct.pack('<I', len(blobs)))
        for i, b in blobs:
            f.write(bytes([len(i)]) + i + struct.pack('<II', offset, len(b)))
            offset += len(b)
        for _, b in blobs:
            f.write(b)
    print(len(blobs), 'pictures', offset // 1024, 'KB')
