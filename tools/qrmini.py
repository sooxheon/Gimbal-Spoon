# Used by tools/generate_qr.py so no pip install is needed.
"""Minimal QR Code encoder (byte mode, error correction M, versions 1-6). No dependencies except Pillow for PNG."""
EC_M = {1: (10, [(1, 16)]), 2: (16, [(1, 28)]), 3: (26, [(1, 44)]), 4: (18, [(2, 32)]), 5: (24, [(2, 43)]), 6: (16, [(4, 27)])}
ALIGN = {1: [], 2: [6, 18], 3: [6, 22], 4: [6, 26], 5: [6, 30], 6: [6, 34]}
EXP = [0] * 512; LOG = [0] * 256
x = 1
for i in range(255):
    EXP[i] = x; LOG[x] = i; x <<= 1
    if x & 0x100: x ^= 0x11D
for i in range(255, 512): EXP[i] = EXP[i - 255]
def gmul(a, b): return 0 if a == 0 or b == 0 else EXP[LOG[a] + LOG[b]]
def rs_ec(data, n):
    gen = [1]
    for i in range(n):
        gen = [a ^ gmul(b, EXP[i]) for a, b in zip(gen + [0], [0] + gen)]
    rem = list(data) + [0] * n
    for i in range(len(data)):
        c = rem[i]
        if c:
            for j in range(len(gen)): rem[i + j] ^= gmul(gen[j], c)
    return rem[len(data):]
def encode(text):
    data = text.encode('utf-8')
    for v in range(1, 7):
        ec, groups = EC_M[v]
        cap = sum(n * k for n, k in groups)
        if 4 + 8 + 8 * len(data) <= cap * 8: break
    else: raise ValueError('too long')
    bits = '0100' + format(len(data), '08b') + ''.join(format(b, '08b') for b in data)
    bits += '0' * min(4, cap * 8 - len(bits)); bits += '0' * (-len(bits) % 8)
    cw = [int(bits[i:i + 8], 2) for i in range(0, len(bits), 8)]
    pad = [0xEC, 0x11]; i = 0
    while len(cw) < cap: cw.append(pad[i % 2]); i += 1
    blocks, p = [], 0
    for n, k in groups:
        for _ in range(n): blocks.append(cw[p:p + k]); p += k
    ecs = [rs_ec(b, ec) for b in blocks]
    out = []
    for i in range(max(len(b) for b in blocks)):
        for b in blocks:
            if i < len(b): out.append(b[i])
    for i in range(ec):
        for e in ecs: out.append(e[i])
    stream = ''.join(format(c, '08b') for c in out) + ('0' * 7 if v > 1 else '')
    size = 17 + 4 * v
    M = [[None] * size for _ in range(size)]
    def finder(r, c):
        for i in range(-1, 8):
            for j in range(-1, 8):
                rr, cc = r + i, c + j
                if 0 <= rr < size and 0 <= cc < size:
                    M[rr][cc] = (0 <= i <= 6 and 0 <= j <= 6 and (i in (0, 6) or j in (0, 6) or (2 <= i <= 4 and 2 <= j <= 4)))
    finder(0, 0); finder(0, size - 7); finder(size - 7, 0)
    for i in range(8, size - 8): M[6][i] = M[i][6] = (i % 2 == 0)
    for r in ALIGN[v]:
        for c in ALIGN[v]:
            if M[r][c] is not None: continue
            for i in range(-2, 3):
                for j in range(-2, 3): M[r + i][c + j] = max(abs(i), abs(j)) != 1
    M[4 * v + 9][8] = True
    fmt_cells = [(8, i) for i in range(9) if i != 6] + [(i, 8) for i in range(8) if i != 6] + [(8, size - 1 - i) for i in range(8)] + [(size - 1 - i, 8) for i in range(7)]
    for r, c in fmt_cells:
        if M[r][c] is None: M[r][c] = False
    reserved = [[M[r][c] is not None for c in range(size)] for r in range(size)]
    k = 0; up = True; c = size - 1
    while c > 0:
        if c == 6: c -= 1
        rows = range(size - 1, -1, -1) if up else range(size)
        for r in rows:
            for cc in (c, c - 1):
                if not reserved[r][cc]:
                    M[r][cc] = k < len(stream) and stream[k] == '1'; k += 1
        up = not up; c -= 2
    masks = [lambda r, c: (r + c) % 2 == 0, lambda r, c: r % 2 == 0, lambda r, c: c % 3 == 0, lambda r, c: (r + c) % 3 == 0,
             lambda r, c: (r // 2 + c // 3) % 2 == 0, lambda r, c: (r * c) % 2 + (r * c) % 3 == 0,
             lambda r, c: ((r * c) % 2 + (r * c) % 3) % 2 == 0, lambda r, c: ((r + c) % 2 + (r * c) % 3) % 2 == 0]
    def fmt_bits(mask):
        d = (0b00 << 3) | mask; b = d << 10
        for i in range(14, 9, -1):
            if b >> i & 1: b ^= 0x537 << (i - 10)
        return ((d << 10) | b) ^ 0x5412
    def build(m):
        G = [[(not reserved[r][c]) and masks[m](r, c) != M[r][c] or (reserved[r][c] and M[r][c]) for c in range(size)] for r in range(size)]
        f = fmt_bits(m)
        bitsf = [(f >> i) & 1 for i in range(15)]
        # copy 1 (around top-left)
        pos1 = [(8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8), (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8)]
        pos2 = [(size - 1, 8), (size - 2, 8), (size - 3, 8), (size - 4, 8), (size - 5, 8), (size - 6, 8), (size - 7, 8),
                (8, size - 8), (8, size - 7), (8, size - 6), (8, size - 5), (8, size - 4), (8, size - 3), (8, size - 2), (8, size - 1)]
        for i in range(15):
            r, c = pos1[i]; G[r][c] = bool(bitsf[14 - i])
            r, c = pos2[i]; G[r][c] = bool(bitsf[14 - i])
        G[4 * v + 9][8] = True
        return G
    def penalty(G):
        n = size; s = 0
        for lines in (G, list(map(list, zip(*G)))):
            for row in lines:
                run = 1
                for i in range(1, n):
                    if row[i] == row[i - 1]: run += 1
                    else:
                        if run >= 5: s += run - 2
                        run = 1
                if run >= 5: s += run - 2
                t = ''.join('1' if x else '0' for x in row)
                s += 40 * (t.count('10111010000') + t.count('00001011101'))
        for r in range(n - 1):
            for c in range(n - 1):
                if G[r][c] == G[r + 1][c] == G[r][c + 1] == G[r + 1][c + 1]: s += 3
        dark = sum(map(sum, G)); s += 10 * (abs(dark * 100 // (n * n) - 50) // 5)
        return s
    best = min(range(8), key=lambda m: penalty(build(m)))
    return build(best)
def save_png(text, path, box=14, border=4):
    from PIL import Image
    G = encode(text); n = len(G)
    img = Image.new('1', ((n + 2 * border) * box,) * 2, 1)
    px = img.load()
    for r in range(n):
        for c in range(n):
            if G[r][c]:
                for y in range(box):
                    for x in range(box): px[(c + border) * box + x, (r + border) * box + y] = 0
    img.save(path)
