#!/usr/bin/env python3
"""Writes our own test mesh and textures from scratch. Usage: make_test_mesh.py <data dir>
Sizes must match src/core/TubeMesh.h."""
import math, os, struct, sys

KINDS = [(24, 65, 10), (132, 17, 8)]  # tubes, rings, sides: long, then short
STREAKS = (240, 34, 5)  # streaks, rings, points across: the second shape
FILM = (32000, 65000)  # spots and triangles of one piece of the layer on skin. See src/core/Film.h
PIECES = 8  # of the layer: the third shape and those after it. One shape can't hold more than 65,535 triangles


def pack(v):
    return max(0, min(255, int((v * 0.5 + 0.5) * 255 + 0.5)))


def mesh():
    """Every tube starts folded up into one point: the DLL fills in the ones it uses."""
    verts, tris = bytearray(), bytearray()
    first = 0
    for tubes, rings, sides in KINDS:
        rv = sides + 1
        for n in range(tubes):
            for i in range(rings):
                for k in range(rv):
                    verts += struct.pack('<4f2e4B4B4B', 0, 0, 0, 0, 0, 0, 128, 128, 255, 128, 255, 128, 128, 128, 255, 255, 255, 255)
            for i in range(rings - 1):
                for k in range(sides):
                    a = first + i * rv + k
                    b, c, d = a + 1, a + rv, a + rv + 1
                    tris += struct.pack('<6H', a, b, c, b, d, c)
            first += rings * rv
    return bytes(verts), bytes(tris)


def streaks():
    verts, tris = bytearray(), bytearray()
    count, rings, across = STREAKS
    for n in range(count):
        for i in range(rings * across):
            verts += struct.pack('<4f2e4B4B4B', 0, 0, 0, 0, 0, 0, 128, 128, 255, 128, 255, 128, 128, 128, 255, 255, 255, 255)
        for i in range(rings - 1):
            for k in range(across - 1):
                a = n * rings * across + i * across + k
                b, c, d = a + 1, a + across, a + across + 1
                tris += struct.pack('<6H', a, c, b, b, c, d)
    return bytes(verts), bytes(tris)


def film():
    """Only room: the DLL fills in both the spots and the triangles."""
    spots, count = FILM
    return struct.pack('<4f2e4B4B4B', 0, 0, 0, 0, 0, 0, 128, 128, 255, 128, 255, 128, 128, 128, 255, 255, 255, 255) * spots, bytes(6 * count)


def nif(path):
    strings = ['ViscousTestTube', 'ViscousTube', 'ViscousStreaks', 'ViscousLayer'] + ['ViscousLayer%d' % n for n in range(2, PIECES + 1)]
    ident = struct.pack('<12f', 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1) + struct.pack('<f', 1)
    av = lambda name: struct.pack('<iIiI', name, 0, -1, 0x8000E) + ident + struct.pack('<i', -1)
    more = [13 + 4 * n for n in range(PIECES - 1)]  # the layer's other pieces: shape, shader, textures, blending each
    root = av(0) + struct.pack('<I%diI' % (3 + len(more)), 3 + len(more), 1, 4, 8, *more, 0)
    # 32 bytes a point: place, texture, normal, tangent, and a colour (the liquid's: the pictures are those of a white one)
    desc = 8 | (4 << 8) | (5 << 16) | (6 << 20) | (7 << 24) | (0x3B << 44)

    def shape(name, made, prop, alpha):
        verts, tris = made
        b = av(name) + struct.pack('<4f', 0, 0, 64, 260.0) + struct.pack('<iii', -1, prop, alpha)
        return b + struct.pack('<QHHI', desc, len(tris) // 6, len(verts) // 32, len(verts) + len(tris)) + verts + tris + struct.pack('<I', 0)

    # (+ 0x8: the colour of each point says how see-through it is there as well: a clear liquid beside a solid one)
    # type 1 (reflections), specular + reflections + shadows + own emit + remappable + z test / z write + envmap light fade
    # The streaks lie on the skin: they cast no shadow, and leave the depth to the skin (no z write).
    def light(flags1, flags2, textures):
        b = struct.pack('<IiIi', 1, -1, 0, -1) + struct.pack('<II4f', flags1, flags2, 0, 0, 1, 1)
        return b + struct.pack('<i4fI', textures, 0, 0, 0, 1, 3) + struct.pack('<4f4f', 1, 0, 120, 1, 1, 1, 3, 0.3) + struct.pack('<ff', 2, 1.0)

    def textures(diffuse, normal=r'textures\Viscous\Skin_n.dds'):
        tex = [diffuse, normal, '', '',
               r'textures\cubemaps\ShinyBright_e.dds'] + [''] * 4  # the game's own reflection, not shipped
        return struct.pack('<I', 9) + b''.join(struct.pack('<I', len(x)) + x.encode() for x in tex)

    blend = struct.pack('<iIiHB', -1, 0, -1, 0x10ED, 0)  # ordinary see-through
    blocks = [('BSFadeNode', root), ('BSTriShape', shape(1, mesh(), 2, 12)), ('BSLightingShaderProperty', light(0x82400389, 0x00008021, 3)),
              ('BSShaderTextureSet', textures(r'textures\Viscous\TestTube.dds')),
              ('BSTriShape', shape(2, streaks(), 5, 7)), ('BSLightingShaderProperty', light(0x82400189, 0x00008020, 6)),
              ('BSShaderTextureSet', textures(r'textures\Viscous\Streak.dds')), ('NiAlphaProperty', blend),
              ('BSTriShape', shape(3, film(), 9, 10)), ('BSLightingShaderProperty', light(0x82400189, 0x00008020, 11)), ('NiAlphaProperty', blend),
              ('BSShaderTextureSet', textures(r'textures\Viscous\Layer.dds')), ('NiAlphaProperty', blend)]
    for n, at in enumerate(more):
        blocks += [('BSTriShape', shape(4 + n, film(), at + 1, at + 3)), ('BSLightingShaderProperty', light(0x82400189, 0x00008020, at + 2)),
                   ('BSShaderTextureSet', textures(r'textures\Viscous\Layer.dds')), ('NiAlphaProperty', blend)]
    h = b'Gamebryo File Format, Version 20.2.0.7\n' + struct.pack('<IBIII', 0x14020007, 1, 12, len(blocks), 100)
    for s in ('Viscous', '', ''):
        h += struct.pack('<B', len(s) + 1) + s.encode() + b'\0'
    kinds = sorted({t for t, _ in blocks})
    h += struct.pack('<H', len(kinds)) + b''.join(struct.pack('<I', len(t)) + t.encode() for t in kinds)
    h += b''.join(struct.pack('<H', kinds.index(t)) for t, _ in blocks) + b''.join(struct.pack('<I', len(d)) for _, d in blocks)
    h += struct.pack('<II', len(strings), max(map(len, strings))) + b''.join(struct.pack('<I', len(s)) + s.encode() for s in strings)
    h += struct.pack('<I', 0)
    with open(path, 'wb') as f:
        f.write(h + b''.join(d for _, d in blocks) + struct.pack('<Ii', 1, 0))


def layer(path, bgra_of, wide, high=16):
    """A picture worked out from (across, down), both 0..1. No smaller copies: they would mix it up."""
    head = struct.pack('<4s7I44x', b'DDS ', 124, 0x100F, high, wide, wide * 4, 0, 0)
    head += struct.pack('<8I', 32, 0x41, 0, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000) + struct.pack('<5I', 0x1000, 0, 0, 0, 0)
    assert len(head) == 128
    pix = lambda x, y: bytes(max(0, min(255, round(c))) for c in bgra_of(x / (wide - 1), y / (high - 1)))
    with open(path, 'wb') as f:
        f.write(head + b''.join(pix(x, y) for y in range(high) for x in range(wide)))


def soft(x, a, b):
    x = max(0.0, min(1.0, (x - a) / (b - a)))
    return x * x * (3 - 2 * x)


FRESH, DRY = (255, 255, 255), (255, 255, 255)  # white: the colour comes from each point of the mesh (see src/core/Hue.h)


def look(alpha):
    """Across: how much there is. Down: fresh to dry, when it turns duller, yellower and see-through."""
    return lambda x, y: tuple(a + (b - a) * y for a, b in zip(FRESH, DRY)) + (255 * alpha(x) * (1 - 0.15 * y),)


SHEEN = (48, 56, 66)


def body(x):
    """x: 0..1, how covered the skin is there (see Film::Prepare). How solid it looks."""
    return 0.85 * soft(x, 0.32, 0.62) + 0.15 * soft(x, 0.6, 0.95)


def layer_look(x, y):
    """The layer on the skin. Barely covered: only a wet sheen, clear and a little darker than dry skin.
    More: the liquid itself, fading in with no line at its edge. Dry (y): the sheen goes, and what is
    left is paler, thinner and dull."""
    b = body(x)
    sheen = 0.22 * soft(x, 0.03, 0.2) * (1 - 0.85 * y)
    mark = 0.25 * y * soft(x, 0.05, 0.3) * (1 - b)
    alpha = (max(sheen, b) + mark) * (1 - 0.3 * y)
    t = max(soft(x, 0.3, 0.55), y * soft(x, 0.05, 0.3))
    liquid = tuple(a + (c - a) * y for a, c in zip(FRESH, DRY))
    return tuple(s + (l - s) * t for s, l in zip(SHEEN, liquid)) + (255 * alpha,)


def depth(x):
    """x: 0..1 mm of liquid. A crisp edge, pale where it is thin, solid where it is thick."""
    return 0.55 * soft(x, 0.045, 0.11) + 0.3 * soft(x, 0.1, 0.35) + 0.15 * soft(x, 0.3, 0.8)


def string(x):
    """x: 0..1.5 mm from its middle. Fine strings are like glass, fat ones and drops solid."""
    return 0.3 + 0.7 * soft(x, 0.1, 0.8)


if __name__ == '__main__':
    d = sys.argv[1]
    m, t = os.path.join(d, 'meshes', 'Viscous'), os.path.join(d, 'textures', 'Viscous')
    os.makedirs(m, exist_ok=True)
    os.makedirs(t, exist_ok=True)
    nif(os.path.join(m, 'TestTube.nif'))
    nif(os.path.join(m, 'TestTubeArms.nif'))  # the same again for his first-person arms: two copies of one file share their buffers
    layer(os.path.join(t, 'TestTube.dds'), look(string), 64)
    layer(os.path.join(t, 'Streak.dds'), look(lambda x: x), 64)
    layer(os.path.join(t, 'Layer.dds'), layer_look, 512)
    layer(os.path.join(t, 'Skin_n.dds'), lambda x, y: (255, 128, 128, 255 - 215 * soft(y, 0.1, 1)), 4)  # the drier, the less it shines
