# SPDX-License-Identifier: GPL-3.0-only
import glob, os, sys
from PIL import Image, ImageDraw
d = sys.argv[1]
for kind, cols in (("w", 4), ("t", 6), ("we", 4), ("te", 6)):
    fs = sorted(f for f in glob.glob(f"{d}/{kind}-*.ppm") if not f.endswith("-x.ppm"))
    ims = [(os.path.basename(f)[len(kind) + 1:-4], Image.open(f)) for f in fs]
    w, h = ims[0][1].size
    s = Image.new("RGB", (cols * (w + 12) + 12, -(-len(ims) // cols) * (h + 28) + 12), "#777")
    dr = ImageDraw.Draw(s)
    for i, (n, im) in enumerate(ims):
        x, y = 12 + i % cols * (w + 12), 6 + i // cols * (h + 28)
        dr.text((x, y), n, fill="white"); s.paste(im, (x, y + 14)); im.save(f"{d}/{kind}-{n}.png")
    s.save(f"{d}/sheet-{kind}.png")
for f in glob.glob(f"{d}/*.ppm"): os.remove(f)
