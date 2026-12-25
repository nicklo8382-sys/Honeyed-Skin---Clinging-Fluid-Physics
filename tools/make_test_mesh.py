#!/usr/bin/env python3
"""Writes our own test mesh and textures from scratch. Usage: make_test_mesh.py <data dir>
Sizes must match src/core/TubeMesh.h."""
import math, os, struct, sys

STRANDS, RINGS, SIDES = 64, 33, 8
RV = SIDES + 1
LENGTH = 70.0


def pack(v):
    return max(0, min(255, int((v * 0.5 + 0.5) * 255 + 0.5)))


def mesh():
    verts, tris = bytearray(), bytearray()
    for n in range(STRANDS):
        for i in range(RINGS):
            t = i / (RINGS - 1)
            r = (1.4 + 1.2 * t * t) * math.sqrt(max(0.0, 1 - abs(2 * t - 1) ** 12)) * (1 if n == 0 else 0.15)
            for k in range(RV):
                a = 2 * math.pi * (k % SIDES) / SIDES
                # hanging straight down: u = +X, w = down x u = -Y
                o = (math.cos(a), -math.sin(a), 0.0)
                g = (-math.sin(a), -math.cos(a), 0.0)
                verts += struct.pack('<4f2e4B4B', o[0] * r, o[1] * r, -LENGTH * t, 0.0, k / SIDES, t,
                                     pack(o[0]), pack(o[1]), pack(o[2]), pack(0), pack(g[0]), pack(g[1]), pack(g[2]), pack(-1))
    for n in range(STRANDS):
        base = n * RINGS * RV
        for i in range(RINGS - 1):
            for k in range(SIDES):
                a = base + i * RV + k
                b, c, d = a + 1, a + RV, a + RV + 1
                tris += struct.pack('<6H', a, b, c, b, d, c)
    return bytes(verts), bytes(tris)


def nif(path):
    verts, tris = mesh()
    strings = ['HoneyedSkinTestTube', 'HoneyedSkinTube']
    ident = struct.pack('<12f', 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1) + struct.pack('<f', 1)
    av = lambda name: struct.pack('<iIiI', name, 0, -1, 0x8000E) + ident + struct.pack('<i', -1)
    root = av(0) + struct.pack('<IiI', 1, 1, 0)
    desc = 7 | (4 << 8) | (5 << 16) | (6 << 20) | (0x1B << 44)
    nv = STRANDS * RINGS * RV
    shape = av(1) + struct.pack('<4f', 0, 0, -LENGTH / 2, 55.0) + struct.pack('<iii', -1, 2, -1)
    shape += struct.pack('<QHHI', desc, len(tris) // 6, nv, len(verts) + len(tris)) + verts + tris + struct.pack('<I', 0)
    # type 0 (default), specular + shadows + own emit + remappable + z test / z write + envmap light fade
    prop = struct.pack('<IiIi', 0, -1, 0, -1) + struct.pack('<II4f', 0x82400301, 0x00008001, 0, 0, 1, 1)
    prop += struct.pack('<i4fI', 3, 0, 0, 0, 1, 3) + struct.pack('<4f4f', 1, 0, 80, 1, 1, 1, 2, 0.3) + struct.pack('<f', 2)
    tex = [r'textures\HoneyedSkin\TestTube.dds', r'textures\HoneyedSkin\TestTube_n.dds'] + [''] * 7
    texset = struct.pack('<I', 9) + b''.join(struct.pack('<I', len(x)) + x.encode() for x in tex)

    blocks = [('BSFadeNode', root), ('BSTriShape', shape), ('BSLightingShaderProperty', prop), ('BSShaderTextureSet', texset)]
    h = b'Gamebryo File Format, Version 20.2.0.7\n' + struct.pack('<IBIII', 0x14020007, 1, 12, len(blocks), 100)
    for s in ('Honeyed Skin', '', ''):
        h += struct.pack('<B', len(s) + 1) + s.encode() + b'\0'
    h += struct.pack('<H', len(blocks)) + b''.join(struct.pack('<I', len(t)) + t.encode() for t, _ in blocks)
    h += b''.join(struct.pack('<H', i) for i in range(len(blocks))) + b''.join(struct.pack('<I', len(d)) for _, d in blocks)
    h += struct.pack('<II', len(strings), max(map(len, strings))) + b''.join(struct.pack('<I', len(s)) + s.encode() for s in strings)
    h += struct.pack('<I', 0)
    with open(path, 'wb') as f:
        f.write(h + b''.join(d for _, d in blocks) + struct.pack('<Ii', 1, 0))


def dds(path, bgra, size=16):
    levels = int(math.log2(size)) + 1
    head = struct.pack('<4s7I44x', b'DDS ', 124, 0x2100F, size, size, size * 4, 0, levels)
    head += struct.pack('<8I', 32, 0x41, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000) + struct.pack('<5I', 0x401008, 0, 0, 0, 0)
    assert len(head) == 128
    with open(path, 'wb') as f:
        f.write(head + b''.join(bytes(bgra) * ((size >> m) ** 2) for m in range(levels)))


if __name__ == '__main__':
    d = sys.argv[1]
    m, t = os.path.join(d, 'meshes', 'HoneyedSkin'), os.path.join(d, 'textures', 'HoneyedSkin')
    os.makedirs(m, exist_ok=True)
    os.makedirs(t, exist_ok=True)
    nif(os.path.join(m, 'TestTube.nif'))
    dds(os.path.join(t, 'TestTube.dds'), (205, 226, 236, 255))    # pale honey
    dds(os.path.join(t, 'TestTube_n.dds'), (255, 128, 128, 255))  # flat, fully glossy
