# Repaint the game's Xbox button prompts (BmGame.upk, Substitution_I* atlases) with Quest-style icons.
# Usage: patch_prompts.py <original BmGame.upk> <out BmGame.upk> <rects.json> <preview.png>
#
# This makes two things: a patched BmGame.upk (only for looking at the icons - the game refuses a modified package) and,
# next to it, quest_prompts.bin, the file the mod really uses: it swaps those textures in memory while the game loads them.
# Put quest_prompts.bin at assets/quest_prompts.bin so the build and the release package find it.
#
# Use your own copy of the game's package:
#   <game>\SinglePlayer\BMGame\CookedPCConsole\BmGame.upk
# Needs Python 3 with numpy, pillow and python-lzo. rects.json (next to this file) gives the 32x32 cell of every icon in
# the four Substitution_I* atlases, so the icons land on the game's own pictures. Give an output folder of its own as
# <preview.png>'s folder: the raw and repainted atlases are written there too.
import sys, struct, json, os
import numpy as np, lzo
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import upk, tex, dxt5, quest_glyphs

src, dst, rects_path, preview = sys.argv[1:5]
raw = open(src, 'rb').read()
dec, h = upk.decompress(raw)
ns = upk.names(dec, h); im = upk.imports(dec, h, ns); ex = upk.exports(dec, h, ns)
rects = json.load(open(rects_path))

# locate the atlases (Texture2D, one 256x256 DXT5 mip stored inline at +242)
tex_off = {}
for e in ex:
    if e['name'].startswith('Substitution_I') and upk.objname(e['cls'], im, ex) == 'Texture2D':
        fl, c, s, o = struct.unpack_from('<Iiii', dec, e['off'] + 226)
        w, hh = struct.unpack_from('<ii', dec, e['off'] + 242 + c)
        assert fl == 0 and c == s == 65536 and o == e['off'] + 242 and (w, hh) == (256, 256), e['name']
        tex_off[e['name']] = e['off'] + 242

tmp = os.path.dirname(os.path.abspath(preview))
for n, o in tex_off.items():
    tex.dds(256, 256, dec[o:o + 65536], b'DXT5').convert('RGBA').save(f'{tmp}/{n}_raw.png')
icons = quest_glyphs.build(tmp, rects)

out = bytearray(dec)
per_atlas = {}
for name, icon in icons.items():
    per_atlas.setdefault(rects[name][0], []).append((name, icon))
for atlas, items in per_atlas.items():
    o = tex_off[atlas]
    rgba = np.array(tex.dds(256, 256, bytes(out[o:o + 65536]), b'DXT5').convert('RGBA'))
    blocks = set()
    for name, icon in items:
        _, x1, y1, x2, y2 = rects[name]
        assert (x2 - x1, y2 - y1) == (32, 32), name
        rgba[y1:y2, x1:x2] = np.asarray(icon)
        blocks |= {(bx, by) for bx in range(x1 // 4, (x2 + 3) // 4) for by in range(y1 // 4, (y2 + 3) // 4)}
    out[o:o + 65536] = dxt5.patch(bytes(out[o:o + 65536]), rgba, 256, sorted(blocks))
    Image.fromarray(np.asarray(tex.dds(256, 256, bytes(out[o:o + 65536]), b'DXT5').convert('RGBA'))).save(f'{tmp}/{atlas}_quest.png')
    print(f'{atlas}: {len(items)} icons, {len(blocks)} blocks re-encoded')

# re-compress only the chunks whose bytes changed; copy the rest verbatim
chunks = h['chunks']
table_at = h['afterChunks'] - 16 * len(chunks)
body = bytearray(); new_table = []
pos = chunks[0][2]
for i, (u, us, c, cs) in enumerate(chunks):
    if out[u:u + us] == dec[u:u + us]:
        blob = raw[c:c + cs]
    else:
        bs = struct.unpack_from('<I', raw, c + 4)[0]
        parts = [lzo.compress(bytes(out[k:min(k + bs, u + us)]), 1, False) for k in range(u, u + us, bs)]
        sizes = [min(bs, u + us - k) for k in range(u, u + us, bs)]
        blob = struct.pack('<IIII', 0x9E2A83C1, bs, sum(map(len, parts)), us)
        blob += b''.join(struct.pack('<II', len(p), s) for p, s in zip(parts, sizes)) + b''.join(parts)
        print(f'chunk {i}: recompressed {cs} -> {len(blob)} bytes')
    new_table.append((u, us, pos, len(blob)))
    body += blob; pos += len(blob)
head = bytearray(raw[:chunks[0][2]])
for i, t in enumerate(new_table):
    struct.pack_into('<4i', head, table_at + 16 * i, *t)
result = bytes(head + body)

# verify: the new file decompresses to exactly the patched bytes
check, h2 = upk.decompress(result)
u0 = chunks[0][0]
assert check[u0:] == bytes(out)[u0:], 'round-trip mismatch'   # [0:u0] is the file header itself (new chunk table)
assert check[:table_at] == bytes(out)[:table_at] and check[h['afterChunks']:u0] == bytes(out)[h['afterChunks']:u0]
assert h2['chunks'] == new_table
open(dst, 'wb').write(result)
print('written', dst, len(result), 'bytes (verified)')

# preview: old vs new for every Xbox icon
from PIL import ImageDraw
keys = sorted(icons); W = Image.new('RGB', (len(keys) * 36, 76), (60, 60, 60))
for i, k in enumerate(keys):
    a, x1, y1, x2, y2 = rects[k]
    old = Image.open(f'{tmp}/{a}_raw.png').crop((x1, y1, x2, y2)); new = Image.open(f'{tmp}/{a}_quest.png').crop((x1, y1, x2, y2))
    W.paste(old, (i * 36 + 2, 2), old); W.paste(new, (i * 36 + 2, 40), new)
W.resize((W.width * 2, W.height * 2), Image.NEAREST).save(preview)

# TEXSWAP data file for the mod (in-memory swap; the game refuses a modified BmGame.upk)
def fnv(b, h=1469598103934665603):
    for x in b: h = ((h ^ x) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h
swap = os.path.join(os.path.dirname(os.path.abspath(dst)), 'quest_prompts.bin')
with open(swap, 'wb') as f:
    changed = [n for n, o in tex_off.items() if out[o:o + 65536] != dec[o:o + 65536]]
    f.write(b'BVRTXSW1' + struct.pack('<I', len(changed)))
    for n in changed:
        o = tex_off[n]
        f.write(struct.pack('<IIIIQ', 256, 256, 77, 65536, fnv(dec[o:o + 65536])) + bytes(out[o:o + 65536]) + n.encode().ljust(32, b'\0'))
        print('swap entry', n, hex(fnv(dec[o:o + 65536])))
print('written', swap)
