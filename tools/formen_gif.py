# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Torsten Bülck und Claude
# formen_gif.py – Probebild FORMEN in Farbe als animiertes GIF (Formen/Abläufe wie src/formen.c)
# Aufruf: python3 tools/formen_gif.py ~/Videos/mondbuggy-gegner-entwurf.gif  (legt auch .png ab)
import re, sys, os
from PIL import Image, ImageDraw

W, H = 512, 256
COL = {'white': (255, 255, 255), 'yellow': (255, 255, 0), 'green': (0, 230, 0),
       'red': (255, 40, 40), 'cyan': (0, 255, 255), 'gray': (140, 140, 140),
       'ground': (150, 140, 0)}
ROLE = {'player': 'white', 'enemy': 'green', 'bomb': 'red', 'ground': 'ground',
        'hud': 'cyan', 'title': 'yellow', 'spinner': 'cyan', 'hunter': 'yellow',
        'mother': 'gray', 'rammer': 'red', 'rocket': 'white'}

src = open(os.path.expanduser('~/Developer/toolchains/68k-NKCEmu/ef9366charset.h')).read()
src = '\n'.join(l for l in src.splitlines() if not l.strip().startswith('//'))
glyphs = [[int(v, 16) for v in g.split(',')]
          for g in re.findall(r'\{\s*(0x[0-9A-Fa-f]{2}(?:\s*,\s*0x[0-9A-Fa-f]{2}){4})\s*\}', src)]

class Gdp:
    def __init__(self):
        self.im = Image.new('RGB', (W, H), (0, 0, 0))
        self.d = ImageDraw.Draw(self.im)
        self.c = COL['white']; self.px = self.py = 0
    def role(self, r): self.c = COL[ROLE[r]]
    def P(self, x, y): return (x, H - 1 - y)
    def move(self, x, y): self.px, self.py = x, y
    def to(self, x, y):
        self.d.line([self.P(self.px, self.py), self.P(x, y)], fill=self.c)
        self.px, self.py = x, y
    def dot(self, x, y):
        if 0 <= x < W and 0 <= y < H: self.im.putpixel(self.P(x, y), self.c)
    def char(self, x, y, ch):
        g = glyphs[ord(ch) - 0x20]
        for col in range(5):
            for row in range(8):
                if g[col] & (1 << (7 - row)): self.dot(x + col, y + row)
    def text(self, x, y, s):
        dots = []
        out = ''
        for ch in s:
            if ch in 'äöüÄÖÜ':
                base = {'ä': 'a', 'ö': 'o', 'ü': 'u', 'Ä': 'A', 'Ö': 'O', 'Ü': 'U'}[ch]
                dots.append((len(out), 8 if base.isupper() else 7)); out += base
            else:
                out += ch
        for i, ch in enumerate(out): self.char(x + 6 * i, y, ch)
        for i, row in dots:
            for c in (1, 3): self.dot(x + 6 * i + c, y + row)

def poly(g, x, y, p):
    g.move(x + p[0], y + p[1])
    for i in range(2, len(p), 2): g.to(x + p[i], y + p[i + 1])

SPIN = [[6, 0, 11, 5, -3, 3, -12, 4, -3, -3, 1, -9], [6, 1, 8, 7, -5, 3, -13, 1, -1, -4, 6, -8],
        [5, 3, 3, 9, -6, 1, -13, -2, 1, -4, 10, -6], [3, 3, -1, 9, -6, 0, -11, -5, 3, -3, 12, -4],
        [1, 4, -6, 8, -6, -1, -8, -7, 5, -3, 13, -1], [-1, 4, -10, 6, -5, -3, -3, -9, 6, -1, 13, 2]]

def spinner(g, cx, cy, st):
    s = SPIN[st]; g.role('spinner')
    for b in range(3):
        g.move(cx, cy); g.to(cx + s[4*b], cy + s[4*b+1]); g.to(cx + s[4*b+2], cy + s[4*b+3])
    for b in range(3): g.char(cx + s[4*b+2] - 2, cy + s[4*b+3] - 3, 'o')

def hunter(g, x, y, t, warn):
    g.role('hunter')
    poly(g, x, y, [0,4, 8,6, 12,8, 18,8, 20,6, 28,6, 31,10, 34,10, 33,6, 34,5, 34,3, 28,2, 8,2, 0,4])
    g.move(x + 7, y + 4); g.move(x + 34, y + 4); g.to(x + 34 + [3, 6, 4, 7][(t >> 1) & 3], y + 4)
    if ((t >> 1) & 1) if warn else ((t >> 4) & 1):
        g.move(x - 4, y + 4); g.to(x - 2, y + 4)

def mother(g, x, y, t, warn):
    g.role('mother')
    poly(g, x, y, [0,4, 6,0, 50,0, 56,4, 52,8, 40,8, 36,12, 20,12, 16,8, 4,8, 0,4])
    dark = (t >> 3) & 3
    for w in range(4):
        if w != dark: g.move(x + 11 + w*10, y + 4); g.to(x + 15 + w*10, y + 4)
    if not warn or ((t >> 1) & 1):
        g.move(x + 12, y); g.to(x + 14, y - 4); g.to(x + 16, y)
        g.move(x + 40, y); g.to(x + 42, y - 4); g.to(x + 44, y)

def wheel(g, cx, cy):
    px = [6, 4, 0, -4, -6, -4, 0, 4, 6]; py = [0, 3, 4, 3, 0, -3, -4, -3, 0]
    g.move(cx + px[0], cy + py[0])
    for k in range(1, 9): g.to(cx + px[k], cy + py[k])

def rammer(g, x, ground):
    wy = ground + 4; body = wy + 6; g.role('rammer')
    wheel(g, x + 4, wy); wheel(g, x + 24, wy)
    g.move(x + 4, wy + 4); g.to(x + 4, body); g.move(x + 24, wy + 4); g.to(x + 24, body)
    poly(g, x, body, [-2,0, 28,0, 36,3, 28,6, 20,6, 16,10, 6,10, 2,6, -2,6, -2,0])

def buggy(g, x, ground):
    wy = ground + 4; body = wy + 6; g.role('player')
    for wx in (6, 22, 38):
        wheel(g, x + wx, wy); g.move(x + wx, wy + 4); g.to(x + wx, body)
    poly(g, x, body, [-2,0, 46,0, 40,8, 28,8, 24,15, 12,15, 8,8, -2,8, -2,0])

def saucer(g, x, y, t):
    g.role('enemy')
    poly(g, x, y, [-12,0, -6,-3, 6,-3, 12,0, -12,0]); poly(g, x, y, [-5,0, -3,4, 3,4, 5,0])
    lx = x + ((t >> 2) & 3) * 4 - 6; g.move(lx - 1, y - 1); g.to(lx + 1, y - 1)

def rocket(g, x, y, r):
    g.role('rocket'); g.move(x, y); g.to(x + r[0], y + r[1]); g.to(x + r[2], y + r[3])
    g.move(x + r[0], y + r[1]); g.to(x + r[4], y + r[5])

def bomb(g, x, y):
    g.role('bomb'); poly(g, x, y, [0,3, 2,0, 0,-3, -2,0, 0,3])

def label(g, cx, y, s):
    g.role('hud'); n = len(s); g.text(cx - n * 3, y, s)

RK = [[10, 10, 15, 11, 11, 15], [6, 13, 10, 16, 5, 18], [13, 6, 18, 5, 16, 10]]

def frame(t):
    g = Gdp()
    g.role('title'); g.text(8, 240, 'MONDBUGGY - neue Gegner (Entwurf)')
    saucer(g, 40, 205, t); label(g, 40, 184, 'Untertasse')
    hunter(g, 100, 201, t, False); label(g, 117, 184, 'Jäger')
    mother(g, 190, 200, t, False); label(g, 218, 184, 'Mutterschiff')
    spinner(g, 320, 205, (t // 2) % 6); label(g, 320, 184, 'Kreisel')
    hunter(g, 40, 136, t, True); label(g, 57, 118, 'Jäger feuert')
    mother(g, 150, 135, t, True); label(g, 178, 118, 'Mutterschiff feuert')
    for k in range(6):
        spinner(g, 330 + k * 32, 140, k); label(g, 330 + k * 32, 118, str(k + 1))
    ground = 44
    g.role('ground'); g.move(0, ground); g.to(W - 1, ground)
    buggy(g, 20, ground); label(g, 42, 20, 'Buggy')
    rammer(g, 120, ground); label(g, 137, 20, 'Feind-Buggy')
    for k in range(3): rocket(g, 250 + k * 50, 80, RK[k])
    label(g, 305, 60, 'Raketen'); bomb(g, 430, 80); label(g, 430, 60, 'Bombe')
    return g.im.resize((1024, 768), Image.NEAREST)   # GDP-Punkt 2 breit, 3 hoch (4:3)

frames = [frame(t) for t in range(0, 96, 2)]        # 50-Hz-Takte, jedes 2. Bild
out = sys.argv[1]
frames[0].save(out, save_all=True, append_images=frames[1:], duration=40, loop=0, optimize=True)
frames[0].save(out.replace('.gif', '.png'))
print(out, len(frames), 'Bilder,', os.path.getsize(out) // 1024, 'KB')
