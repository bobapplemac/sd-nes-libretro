"""Generate the original NROM used in the README screenshot."""
import math
import random
import sys
from pathlib import Path

WIDTH, HEIGHT = 256, 240
pixels = [[0] * WIDTH for _ in range(HEIGHT)]
stars = random.Random(617)

for _ in range(135):
    x, y = stars.randrange(17, 240), stars.randrange(17, 163)
    pixels[y][x] = stars.choice([1, 1, 1, 2, 3])

# A planet and a tilted ring over the original star field.
for y in range(28, 160):
    for x in range(52, 224):
        dx, dy = x - 141, y - 95
        across = 0.91 * dx - 0.41 * dy
        along = 0.41 * dx + 0.91 * dy
        ring = (across / 84) ** 2 + (along / 22) ** 2
        in_disc = dx * dx + dy * dy <= 47 ** 2
        if in_disc:
            light = dx * dx + dy * dy < 44 ** 2 and 0.86 * dx + 0.52 * dy < 18
            bands = (dy + int(dx * dx * 0.003)) % 17
            pixels[y][x] = 2 if light and bands < 13 else 1
        if 0.75 < ring < 1.05 and (not in_disc or along > 0):
            pixels[y][x] = 3 if 0.86 < ring < 0.96 else 2

glyphs = {
    'O': ['01110', '11011', '11011', '11011', '01110'],
    'R': ['11110', '11011', '11110', '11011', '11011'],
    'B': ['11110', '11011', '11110', '11011', '11110'],
    'I': ['111', '010', '010', '010', '111'],
    'T': ['11111', '00100', '00100', '00100', '00100'],
}
left, top, scale = 42, 175, 6
for letter in 'ORBIT':
    glyph = glyphs[letter]
    for gy, row in enumerate(glyph):
        for gx, bit in enumerate(row):
            if bit == '1':
                for y in range(top + gy * scale, top + (gy + 1) * scale):
                    for x in range(left + gx * scale, left + (gx + 1) * scale):
                        pixels[y][x] = 3 if gy < 4 else 2
    left += (len(glyph[0]) + 1) * scale
for x in range(18, 238):
    pixels[16][x] = pixels[222][x] = 1
for y in range(16, 223):
    pixels[y][17] = pixels[y][238] = 1

tiles = {}
nametable = bytearray()
for y in range(0, HEIGHT, 8):
    for x in range(0, WIDTH, 8):
        tile = bytes(sum(((pixels[y + row][x + col] >> bit) & 1) << (7 - col)
                         for col in range(8)) for bit in range(2) for row in range(8))
        nametable.append(tiles.setdefault(tile, len(tiles)))
nametable.extend(bytes(64))

# SEI, turn off PPU rendering, then wait for two vblanks.
code = bytearray.fromhex('78 a9 00 8d 00 20 8d 01 20 2c 02 20 10 fb 2c 02 20 10 fb')

def write(address, value):
    code.extend((0xa9, value, 0x8d, address & 0xff, address >> 8))

write(0x2006, 0x3f)
write(0x2006, 0)
for color in (0x0c, 0x1c, 0x2c, 0x30):
    write(0x2007, color)
write(0x2006, 0x20)
write(0x2006, 0)
for page in range(0x81, 0x85):
    # Copy one page of tiles and attributes to PPUDATA.
    code.extend((0xa2, 0, 0xbd, 0, page, 0x8d, 7, 0x20, 0xe8, 0xd0, 0xf7))
write(0x2005, 0)
write(0x2005, 0)
write(0x2001, 0x0a)
assert len(code) < 253
code.extend((0x4c, len(code), 0x80))  # Hold the scene after initialization.

program = bytearray(16384)
program[:len(code)] = code
program[0x100:0x500] = nametable
program[0x3ffc:0x3ffe] = bytes((0, 0x80))
patterns = b''.join(tiles).ljust(8192, b'\0')
Path(sys.argv[1]).write_bytes(b'NES\x1a\x01\x01' + bytes(10) + program + patterns)
