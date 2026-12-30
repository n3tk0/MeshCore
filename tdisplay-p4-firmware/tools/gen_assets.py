#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fonts (Golos Text, OFL) and icons -> core/assets.h, 4-bit alpha. Icons are the 24x24 stroke paths of the mock-ups,
drawn by Chromium through Playwright (node). Run again only when a size, a letter or an icon changes."""
import json, os, subprocess, tempfile
from PIL import Image, ImageDraw, ImageFont
here = os.path.dirname(os.path.abspath(__file__))
PX = 2   # pixels of the panel in a point of the screens (T-Display P4): letters and icons are drawn for the pixels, the sizes below are points
FONTS = [('F13', 600, 13), ('F14', 500, 14), ('F14B', 700, 14), ('F15', 500, 15), ('F16B', 700, 16), ('F17B', 700, 17),
         ('F18', 400, 18), ('F19B', 700, 19), ('F20', 600, 20), ('F22', 600, 22), ('F30B', 700, 30), ('F64B', 700, 64),
         ('F16', 500, 16), ('F20M', 500, 20), ('F22M', 500, 22), ('F24M', 500, 24), ('F24B', 700, 24)]     # only for the larger text sizes
# what stands for each font when the text is larger: Settings::text 1, 2, 3
UP = dict(F13='F14B F16B F17B', F14='F16 F18 F20M', F14B='F16B F17B F19B', F15='F16 F18 F20M', F16B='F17B F19B F22', F17B='F19B F22 F24B',
          F18='F20M F22M F24M', F19B='F22 F24B F24B', F20='F22 F24B F24B', F22='F24B F24B F24B')
CHARS = [chr(c) for c in range(32, 127)] + [chr(c) for c in range(0x410, 0x450)] + list('ЀЁЂЃЄЅІЇЈЉЊЋЌЍЎЏѐёђѓєѕіїјљњћќѝўџҐґ«»„“”‘’–—…•×€№°±−→←·©↑↓')
ICONS = dict(back='M15 5l-7 7 7 7', chat='M4 5h16v11H10l-5 4v-4H4z', people='M9 11a3.5 3.5 0 100-7 3.5 3.5 0 000 7zM2.5 20c0-4 3-6 6.5-6s6.5 2 6.5 6M16 4.5a3.5 3.5 0 010 6.5M18 14.5c2.2.8 3.5 2.7 3.5 5.5',
 map='M9 4L3 6.5V20l6-2.5 6 2.5 6-2.5V4l-6 2.5zM9 4v13.5M15 6.5V20', more='M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h6v6h-6z', plus='M12 5v14M5 12h14',
 mic='M12 3a3 3 0 013 3v5a3 3 0 01-6 0V6a3 3 0 013-3zM5.5 11a6.5 6.5 0 0013 0M12 17.5V21',
 tower='M12 10v11M8 21h8M8.5 12.5a5 5 0 010-7M15.5 12.5a5 5 0 000-7M5.700 15a9 9 0 010-12M18.300 15a9 9 0 000-12',
 gear='M9.7 5.2L9.8 2.3L14.2 2.3L14.3 5.2L16.7 6.6L19.3 5.2L21.6 9.1L19.1 10.6L19.1 13.4L21.6 14.9L19.3 18.8L16.7 17.4L14.3 18.8L14.2 21.7L9.8 21.7L9.7 18.8L7.3 17.4L4.7 18.8L2.4 14.9L4.9 13.4L4.9 10.6L2.4 9.1L4.7 5.2L7.3 6.6zM12 9.2a2.800 2.800 0 100 5.600 2.800 2.800 0 000-5.600z',
 bksp='M8 5h13v14H8l-6-7zM12 9l5 6M17 9l-5 6', shift='M12 4l8 9h-4v6H8v-6H4z', home='M4 11l8-7 8 7v9h-5v-6H9v6H4z',
 gps='M12 21s7-6.5 7-11.5a7 7 0 00-14 0C5 14.5 12 21 12 21zM12 7a2.5 2.5 0 100 5 2.5 2.5 0 000-5', vol='M4 9v6h4l5 4V5L8 9zM16.5 9a4 4 0 010 6M19 6.5a8 8 0 010 11',
 sun='M12 8a4 4 0 100 8 4 4 0 000-8zM12 2v2.5M12 19.5V22M2 12h2.5M19.5 12H22M5 5l1.700 1.700M17.300 17.300L19 19M19 5l-1.700 1.700M6.700 17.300L5 19',
 lock='M6 11h12v10H6zM8.5 11V7.5a3.5 3.5 0 017 0V11', user='M12 11.5a4 4 0 100-8 4 4 0 000 8zM4.5 21c0-4.5 3.300-7 7.5-7s7.5 2.5 7.5 7',
 hash='M9 4L7 20M17 4l-2 16M4 9h17M3 15h17', cell='M3 8h15v8H3zM21 11v2M6 11v2M9 11v2', list='M4 6h16M4 12h16M4 18h10', phone='M7 2.5h10v19H7zM11 18.5h2',
 rot='M4 12a8 8 0 0114-5.300L20 9M20 4v5h-5M20 12a8 8 0 01-14 5.300L4 15M4 20v-5h5', moon='M20 14.5A8.5 8.5 0 119.5 4a7 7 0 0010.5 10.5z',
 range='M12 13v8M12 13a2 2 0 100-4 2 2 0 000 4zM7.5 15.5a6.5 6.5 0 010-9M16.5 15.5a6.5 6.5 0 000-9', check='M4 12.5l5 5L20 6.5',
 minus='M5 12h14', close='M6 6l12 12M18 6L6 18', find='M10.5 17a6.5 6.5 0 100-13 6.5 6.5 0 000 13zM15.5 15.5L21 21', me='M12 7a5 5 0 100 10 5 5 0 000-10zM12 2v3M12 19v3M2 12h3M19 12h3',
 foot='M13.5 3a1.5 1.5 0 100 3 1.5 1.5 0 000-3zM9 21l2.500-6 3 2.500V21M11.500 15l1-6-4 2-1 3M13 9.500l2.500 2.500H19', bike='M6 20a4 4 0 100-8 4 4 0 000 8zM18 20a4 4 0 100-8 4 4 0 000 8zM6 16l4-7h6l2 7M10 9l4 7M14 5.5h2.5',
 car='M4 17v-5l2-5h12l2 5v5zM4 12h16M7 17v2M17 17v2', fwd='M12 21V4M6 10l6-6 6 6', tleft='M19 20v-6a4 4 0 00-4-4H5M10 5l-5 5 5 5', tright='M5 20v-6a4 4 0 014-4h10M14 5l5 5-5 5',
 sleft='M14 21v-8L6 5M6 11V5h6', sright='M10 21v-8l8-8M18 11V5h-6', uturn='M17 20V9a5 5 0 00-10 0v6M3 11l4 4 4-4', flag='M6 21V4h12l-3 4 3 4H6',
 drop='M12 3s6 7 6 11a6 6 0 01-12 0c0-4 6-11 6-11z', hut='M3 12l9-8 9 8M6 10v10h12V10M10 20v-5h4v5', peak='M2 20l7-13 4 7 2-3 7 9z', eye='M2 12s4-6.5 10-6.5S22 12 22 12s-4 6.5-10 6.5S2 12 2 12zM12 10a2 2 0 100 4 2 2 0 000-4z',
 tent='M12 4L3 20h18zM12 13l-3 7M12 13l3 7', cave='M3 20v-7a9 9 0 0118 0v7M9 20v-5a3 3 0 016 0v5', fall='M6 3v13M12 3v13M18 3v13M4 21c3-2 5 2 8 0s5 2 8 0', church='M12 2v7M9.5 4.5h5M6 21v-8l6-4 6 4v8zM12 21v-4',
 parking='M8 20V4h5a4.5 4.5 0 010 9H8', bus='M5 4h14v13H5zM5 11h14M8 17v3M16 17v3', fuel='M4 21V4h9v17zM4 10h9M13 12h3v6a2 2 0 004 0V9l-3-3', med='M9 3h6v6h6v6h-6v6H9v-6H3V9h6z',
 cart='M3 4h3l2.5 11h10L21 7H7M10 20v.1M17 20v.1', food='M7 3v18M4 3v5a3 3 0 006 0V3M17 21V3c-3 2-3 7-3 10h3', bed='M3 6v13M3 16h18v3M21 16v-3a3 3 0 00-3-3H9v6', shield='M12 3l8 3v6c0 5-4 8-8 9-4-1-8-4-8-9V6z',
 star='M12 3l2.700 6 6.300.600-4.800 4.300 1.500 6.300L12 16.800l-5.700 3.400 1.500-6.300L3 9.600 9.300 9z', info='M12 10v9M12 5v.1', trail='M6 21c8 0 2-8 8-9s4-9 4-9', layers='M12 3l9 5-9 5-9-5zM3 12.500l9 5 9-5M3 17l9 5 9-5',
 mute='M4 9v6h4l5 4V5L8 9zM16.500 9.500l5 5M21.500 9.500l-5 5', auto='M12 3a9 9 0 100 18 9 9 0 000-18zM12 3v18M14.200 4v16M16.400 5v14M18.600 7v10', pylon='M12 3L7.500 21M12 3l4.500 18M5 8.500h14M5 8.500v2.500M19 8.500v2.500M9 15h6',
 warn='M12 3a9 9 0 100 18 9 9 0 000-18zM12 7.500v5M12 16.300v.1',
             bt='M7 7l10 10-5 4.5v-19L17 7 7 17', wifi='M2.5 9.5a14 14 0 0119 0M5.8 13a9 9 0 0112.4 0M9.1 16.4a4.3 4.3 0 015.8 0M12 19.8h.01',
             torch='M8 2.500h8v4l-2.500 3.500v11h-3v-11L8 6.500zM8 6.500h8M12 12.500v2', qr='M4 4h6v6H4zM14 4h6v6h-6zM4 14h6v6H4zM14 14h2.500v2.500M20 14v.1M14 20v.1M17.500 20H20v-2.500',
             usb='M12 21V4M9 7l3-4 3 4M12 17l-5-3v-3M12 14l5-3V8.500M7 10.500v-.5', down='M12 5v14M6 13l6 6 6-6', reply='M9 6L4 11l5 5M4 11h10a6 6 0 016 6v1',
             tools='M20.500 7.500a5.200 5.200 0 01-7 5L6.500 19.500a2.100 2.100 0 01-3-3L10.500 9.500a5.200 5.200 0 016.500-6.800L13.800 6l.7 2.800 2.800.7 3.200-3.200z', air='M4 20v-5M9.300 20V9M14.700 20v-8M20 20V4',
             cover='M12 2.500l4.300 2.500v5L12 12.500 7.700 10V5zM7.700 11.500l4.300 2.500v5l-4.300 2.500L3.400 19v-5zM16.300 11.500l4.300 2.500v5l-4.300 2.500L12 19v-5z', ready='M3.500 4h17v12.500H11L6 21v-4.500H3.500zM13 6.500l-3 3.700h4l-3 3.700', diag='M2 12.500h4L9.500 4l5 16 3-7.500H22')
SIZES = (16, 18, 22, 26)
blob = bytearray(); out = []
def pack(im):
    """All pixels in one row, as half bytes: 1..13 = that strong, 15 = full, 14 n = n + 3 full ones, 0 n = n + 1 empty ones.
    What is there already (A and А) is not put twice."""
    w, h = im.size; px = im.load(); a = [(px[x, y] + 8) // 17 for y in range(h) for x in range(w)]; a = [15 if v == 14 else v for v in a]
    half = []; i = 0
    while i < len(a):
        n = 1
        while n < 18 and i + n < len(a) and a[i + n] == a[i]: n += 1
        if a[i] == 0: n = min(n, 16); half += [0, n - 1]
        elif a[i] == 15 and n >= 3: half += [14, n - 3]
        else: n = 1; half.append(a[i])
        i += n
    if len(half) & 1: half.append(0)
    new = bytes(half[k] << 4 | half[k + 1] for k in range(0, len(half), 2))
    o = blob.find(new)
    if o < 0:
        k = next(k for k in range(min(len(new), len(blob)), -1, -1) if blob.endswith(new[:k]))
        o = len(blob) - k; blob.extend(new[k:])
    return o
for name, wt, sz in FONTS:
    f = ImageFont.truetype(f'{here}/fonts/g{wt}.ttf', sz * PX); asc, desc = f.getmetrics(); gl = []
    chars = CHARS if sz < 60 else list('0123456789:-')
    for ch in sorted(set(chars)):
        l, t, r, b = f.getbbox(ch)
        adv = round(f.getlength(ch) * (20 if ch == ' ' else 16) / PX)   # in points x 16; wider gaps between the words: at these sizes the font's own run them together
        if r > l and b > t:
            im = Image.new('L', (r - l, b - t)); ImageDraw.Draw(im).text((-l, -t), ch, 255, font=f); o = pack(im)
        else: l = t = r = b = 0; o = 0
        gl.append(f'{{{ord(ch)},{adv},{o},{r-l},{b-t},{l},{t}}}')
    out.append(f'static const Glyph {name}_g[] = {{{",".join(gl)}}};\nconst Font {name} = {{{name}_g, {len(gl)}, {round(asc / PX)}, {round((asc+desc) / PX)}, {{{", ".join("&" + u for u in UP[name].split()) if name in UP else ""}}}}};')
html = '<body style="margin:0;background:#000">' + ''.join(f'<svg style="position:absolute;left:{i*32*PX}px;top:{j*32*PX}px" width="{s*PX}" height="{s*PX}" viewBox="0 0 24 24" fill="none" stroke="#fff" stroke-width="2.200" stroke-linecap="round" stroke-linejoin="round"><path d="{d}"/></svg>' for i, d in enumerate(ICONS.values()) for j, s in enumerate(SIZES))
with tempfile.TemporaryDirectory() as td:
    open(td + '/i.html', 'w').write(html)
    subprocess.run(['node', '-e', f"const{{chromium}}=require('playwright');(async()=>{{const b=await chromium.launch();const p=await b.newPage({{viewport:{{width:{len(ICONS)*32*PX},height:{128*PX}}}}});await p.goto('file://{td}/i.html');await p.screenshot({{path:'{td}/i.png'}});await b.close()}})()"], check=True)
    sheet = Image.open(td + '/i.png').convert('L')
rows = []
for i in range(len(ICONS)):
    rows.append('{' + ','.join(str(pack(sheet.crop((i * 32 * PX, j * 32 * PX, (i * 32 + s) * PX, (j * 32 + s) * PX)))) for j, s in enumerate(SIZES)) + '}')
data = ','.join(map(str, blob))
open(f'{here}/../core/assets.h', 'w').write('// SPDX-License-Identifier: GPL-3.0-only  (the glyphs: SIL OFL 1.1, see THIRD-PARTY.md)\n// Generated by tools/gen_assets.py. Golos Text is under the SIL Open Font License (tools/fonts/OFL.txt).\n// Include from Canvas.cpp only.\n#pragma once\n#include "Canvas.h"\nnamespace l2 {\n'
  + 'static const uint8_t ALPHA[] = {' + data + '};\n' + '\n'.join(out) + f'\nstatic const uint32_t ICON_OFS[][4] = {{{",".join(rows)}}};\n}}\n')
open(f'{here}/../core/icons.h', 'w').write('// SPDX-License-Identifier: GPL-3.0-only\n// Generated by tools/gen_assets.py\n#pragma once\nnamespace l2 {\nconstexpr int PX = ' + str(PX) + ';   // pixels of the panel in a point of the screens\nenum Icon : int { ' + ', '.join('IC_' + k.upper() for k in ICONS) + ' };\n}\n')
print(len(blob), 'bytes of alpha')
