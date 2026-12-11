import numpy as np
def _565(c): return ((int(c[0]) >> 3) << 11) | ((int(c[1]) >> 2) << 5) | (int(c[2]) >> 3)
def _un565(v): return np.array([((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], float)
def block(px):  # px: 16x4 uint8 RGBA -> 16 bytes DXT5
    a = px[:, 3].astype(int); a0, a1 = int(a.max()), int(a.min())
    if a0 == a1:
        ab = bytes([a0, a1]) + bytes(6)  # every texel = a0
    else:
        pal = np.array([a0, a1] + [((6 - i) * a0 + (i + 1) * a1) // 7 for i in range(6)])
        aidx = np.abs(a[:, None] - pal[None, :]).argmin(1)
        bits = 0
        for i, v in enumerate(aidx): bits |= int(v) << (3 * i)
        ab = bytes([a0, a1]) + bits.to_bytes(6, 'little')
    rgb = px[:, :3].astype(float)
    w = px[:, 3] > 8
    pts = rgb[w] if w.any() else rgb
    mean = pts.mean(0); cov = np.cov((pts - mean).T) if len(pts) > 1 else np.eye(3)
    try: axis = np.linalg.eigh(cov)[1][:, -1]
    except Exception: axis = np.array([1.0, 1, 1])
    proj = (pts - mean) @ axis
    hi, lo = pts[proj.argmax()], pts[proj.argmin()]
    c0, c1 = _565(hi), _565(lo)
    if c0 < c1: c0, c1 = c1, c0
    if c0 == c1:
        cidx = np.zeros(16, int)
    else:
        e0, e1 = _un565(c0), _un565(c1)
        cp = np.array([e0, e1, (2 * e0 + e1) / 3, (e0 + 2 * e1) / 3])
        cidx = ((rgb[:, None, :] - cp[None]) ** 2).sum(2).argmin(1)
    cb = 0
    for i, v in enumerate(cidx): cb |= int(v) << (2 * i)
    return ab + c0.to_bytes(2, 'little') + c1.to_bytes(2, 'little') + cb.to_bytes(4, 'little')
def patch(data, rgba, w, region_blocks):
    """re-encode the given (bx,by) blocks of a DXT5 image from the RGBA array"""
    out = bytearray(data); bw = w // 4
    for bx, by in region_blocks:
        px = rgba[by * 4:by * 4 + 4, bx * 4:bx * 4 + 4].reshape(16, 4)
        o = (by * bw + bx) * 16; out[o:o + 16] = block(px)
    return bytes(out)
