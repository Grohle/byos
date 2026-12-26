#!/usr/bin/env python3
"""Pictures from tests/ui_sim.sh's recordings (needs Pillow and numpy).
  python tests/ui_sim_view.py OUT_DIR                 every NAME.raw as NAME.png
  python tests/ui_sim_view.py OUT_DIR/NAME.rec sheet [step] [from] [to] [cols] [x y w h]   frames as a contact sheet
  python tests/ui_sim_view.py OUT_DIR/NAME.rec webp [scale] [slow] [from] [to] [x y w h]   animated WebP
Times in ms from the start of the recording."""
import glob, os, struct, sys
import numpy as np
from PIL import Image, ImageDraw

def rgb(b, w, h):
    a = np.frombuffer(b, '<u2').reshape(h, w).astype(np.uint32)
    r, g, bl = a >> 11, (a >> 5) & 63, a & 31
    return Image.fromarray(np.dstack([r * 255 // 31, g * 255 // 63, bl * 255 // 31]).astype(np.uint8))

def frames(path):
    d = open(path, 'rb').read(); w, h = struct.unpack_from('<ii', d, 0); p = 8; n = w * h * 2; t0 = None
    while p + 16 + n <= len(d):
        t, busy = struct.unpack_from('<dd', d, p); p += 16
        if t0 is None: t0 = t
        yield t - t0, busy, d[p:p + n], w, h; p += n

def raw(path):
    b = open(path, 'rb').read(); w = 320; return rgb(b, w, len(b) // 2 // w)

def sheet(path, step=50, a=0, z=1e9, cols=8, box=None, scale=1.0):
    out = []; nxt = a
    fr = list(frames(path))
    for i, (t, busy, b, w, h) in enumerate(fr):
        end = fr[i + 1][0] if i + 1 < len(fr) else t + 1
        while nxt < end and nxt <= z:
            if nxt >= t:
                im = rgb(b, w, h)
                if box: im = im.crop((box[0], box[1], box[0] + box[2], box[1] + box[3]))
                if scale != 1: im = im.resize((int(im.width * scale), int(im.height * scale)), Image.LANCZOS)
                ImageDraw.Draw(im).text((4, im.height - 12), '%d' % nxt, fill=(255, 255, 0)); out.append(im)
            nxt += step
    if not out: return None
    w, h = out[0].size; rows = (len(out) + cols - 1) // cols
    s = Image.new('RGB', (cols * (w + 4), rows * (h + 4)), (90, 90, 90))
    for i, im in enumerate(out): s.paste(im, ((i % cols) * (w + 4), (i // cols) * (h + 4)))
    return s

def webp(path, dst, scale=1.0, slow=1.0, a=0, z=1e9, box=None, quality=80, fps=60):
    """the frames at the times they were presented (repeats dropped)"""
    ims, dur, last = [], [], None
    for t, busy, b, w, h in frames(path):
        if t < a or t > z: continue
        if last is not None and b == last[1]: continue
        if last is not None: dur.append(t - last[0])
        im = rgb(b, w, h)
        if box: im = im.crop((box[0], box[1], box[0] + box[2], box[1] + box[3]))
        if scale != 1: im = im.resize((int(im.width * scale), int(im.height * scale)), Image.LANCZOS)
        ims.append(im); last = (t, b)
    dur.append(700)
    # whole milliseconds, without losing the fractions
    d2, acc = [], 0.0
    for x in dur: acc += x * slow; k = max(1, int(round(acc))); d2.append(k); acc -= k
    ims[0].save(dst, save_all=True, append_images=ims[1:], duration=d2, loop=0, quality=quality, method=4)
    return len(ims), sum(d2), os.path.getsize(dst)

if __name__ == '__main__':
    p = sys.argv[1]
    if os.path.isdir(p):
        for f in sorted(glob.glob(p + '/*.raw')): raw(f).save(f[:-4] + '.png'); print(f[:-4] + '.png')
    elif sys.argv[2] == 'sheet':
        v = [float(x) for x in sys.argv[3:]]; v += [50, 0, 1e9, 8][len(v):]
        s = sheet(p, v[0], v[1], v[2], int(v[3]), [int(x) for x in v[4:8]] if len(v) >= 8 else None); s.save(p[:-4] + '_sheet.png'); print(p[:-4] + '_sheet.png', s.size)
    elif sys.argv[2] == 'webp':
        v = [float(x) for x in sys.argv[3:]]; v += [1, 1, 0, 1e9][len(v):]
        print(webp(p, p[:-4] + '.webp', v[0], v[1], v[2], v[3], [int(x) for x in v[4:8]] if len(v) >= 8 else None))
