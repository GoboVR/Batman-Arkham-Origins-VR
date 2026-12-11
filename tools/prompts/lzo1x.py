# Pure-Python LZO1X decompressor (format per the Linux kernel's lzo.txt). Slow but dependency-free.
def decompress(src, out_len=None):
    out = bytearray()
    ip = 0

    def ext(base):
        nonlocal ip
        z = 0
        while src[ip] == 0:
            z += 255
            ip += 1
        v = base + z + src[ip]
        ip += 1
        return v

    def copy_match(dist, length):
        start = len(out) - dist
        if start < 0:
            raise ValueError('lzo: bad distance')
        for k in range(length):
            out.append(out[start + k])

    state = 0
    t = src[ip]
    if t > 17:
        ip += 1
        n = t - 17
        out += src[ip:ip + n]
        ip += n
        state = n if n < 4 else 4
    while True:
        t = src[ip]
        ip += 1
        if t >= 64:
            length = (t >> 5) + 1
            dist = ((t >> 2) & 7) + (src[ip] << 3) + 1
            ip += 1
            s = t & 3
            copy_match(dist, length)
        elif t >= 32:
            l = t & 31
            length = 2 + (l if l else ext(31))
            v = src[ip] | (src[ip + 1] << 8)
            ip += 2
            dist = (v >> 2) + 1
            s = v & 3
            copy_match(dist, length)
        elif t >= 16:
            l = t & 7
            length = 2 + (l if l else ext(7))
            v = src[ip] | (src[ip + 1] << 8)
            ip += 2
            dist = 16384 + ((t & 8) << 11) + (v >> 2)
            if dist == 16384:
                break
            s = v & 3
            copy_match(dist, length)
        else:
            if state == 0:
                length = 3 + (t if t else ext(15))
                out += src[ip:ip + length]
                ip += length
                state = 4
                continue
            elif state < 4:
                dist = (t >> 2) + (src[ip] << 2) + 1
                ip += 1
                copy_match(dist, 2)
            else:
                dist = (t >> 2) + (src[ip] << 2) + 2049
                ip += 1
                copy_match(dist, 3)
            s = t & 3
        out += src[ip:ip + s]
        ip += s
        state = s
    return bytes(out)
