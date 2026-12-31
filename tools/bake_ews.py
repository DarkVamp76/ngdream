#!/usr/bin/env python3
"""Bakes the Terratec EWS64 model of ngPlayer (src/card3d_data.h) into src/ews_data.h for the DOS player:
mesh as it is, both board pictures cut down to 256x128 RGB565 (the Voodoo1 takes 256 texels at most)."""
import re, sys
import numpy as np
from PIL import Image
src = sys.argv[1]; out = sys.argv[2]
t = open(src).read()
def arr(name):
    m = re.search(r'static const (\w+) c3_EWS_%s\[\d+\] = \{(.*?)\};' % name, t, re.S)
    return [int(x) for x in m.group(2).replace('\n', '').split(',') if x.strip()]
def rgb565(a): return ((a[..., 0] >> 3) << 11 | (a[..., 1] >> 2) << 5 | (a[..., 2] >> 3)).astype('<u2')
tex = np.array(arr('tex'), dtype=np.uint16).reshape(294, 640)
r = ((tex >> 11) & 31) * 255 // 31; g = ((tex >> 5) & 63) * 255 // 63; b = (tex & 31) * 255 // 31
im = Image.fromarray(np.stack([r, g, b], -1).astype(np.uint8)).resize((256, 128), Image.BOX)
front = rgb565(np.array(im).astype(np.uint16))
pal = np.array(arr('bpal'), dtype=np.uint8).reshape(-1, 3); px = np.array(arr('bpix'), dtype=np.uint8)
idx = np.stack([px >> 4, px & 15], -1).reshape(-1)[:480 * 224].reshape(224, 480)
imb = Image.fromarray(pal[idx]).resize((256, 128), Image.BOX)
back = rgb565(np.array(imb).astype(np.uint16))
def emit(f, ty, name, a, per=16):
    f.write('static const %s ews_%s[%d] = {\n' % (ty, name, len(a)))
    for i in range(0, len(a), per): f.write(','.join(str(int(x)) for x in a[i:i + per]) + ',\n')
    f.write('};\n')
with open(out, 'w') as f:
    f.write('/* the Terratec EWS64 of ngPlayer (baked by tools/bake_ews.py from src/card3d_data.h), GPL-3.0-or-later. Coordinates / 20000. */\n#include <stdint.h>\n')
    f.write('#define EWS_NV %d\n#define EWS_NT %d\n' % (len(arr('v')) // 3, len(arr('i')) // 3))
    for n, ty in (('v', 'int16_t'), ('vc', 'uint8_t'), ('i', 'uint16_t'), ('pal', 'uint8_t'), ('tv', 'int16_t'), ('tuv', 'uint16_t'), ('ti', 'uint16_t'), ('bv', 'int16_t'), ('buv', 'uint16_t'), ('bi', 'uint16_t')): emit(f, ty, n, arr(n))
    emit(f, 'uint16_t', 'front', front.reshape(-1), 16); emit(f, 'uint16_t', 'back', back.reshape(-1), 16)
print('ok', len(arr('v')) // 3, len(arr('i')) // 3)
