# Genera los archivos de prueba de packages/engine/qoa.duna con una implementación de QOA en Python
# (escrita a partir de qoa.h). Uso: python3 generar.py gen tests/engine/qoa
import sys, struct, wave
import numpy as np

SF = [1, 7, 21, 45, 84, 138, 211, 304, 421, 562, 731, 928, 1157, 1419, 1715, 2048]
RECIP = [65536, 9363, 3121, 1457, 781, 475, 311, 216, 156, 117, 90, 71, 57, 47, 39, 32]
QUANT = [7, 7, 7, 5, 5, 3, 3, 1, 0, 0, 2, 2, 4, 4, 6, 6, 6]
DQT = [0.75, -0.75, 2.5, -2.5, 4.5, -4.5, 7, -7]
def away(x):
    import math
    return -int(math.floor(-x + 0.5)) if x < 0 else int(math.floor(x + 0.5))
DEQ = [[away(SF[s] * DQT[q]) for q in range(8)] for s in range(16)]
FL, SL = 5120, 20

def i32(x):  # aritmética de int de C
    x &= 0xffffffff
    return x - (1 << 32) if x >= 1 << 31 else x

def predict(h, w): return i32(sum(i32(w[i] * h[i]) for i in range(4))) >> 13
def update(h, w, s, r):
    d = r >> 4
    w = [w[i] + (-d if h[i] < 0 else d) for i in range(4)]
    return h[1:] + [s], w
def div(v, sf):
    n = (v * RECIP[sf] + (1 << 15)) >> 16
    return n + ((v > 0) - (v < 0)) - ((n > 0) - (n < 0))
def c16(v): return max(-32768, min(32767, v))

def encode(samples, ch, rate):
    n = len(samples) // ch
    out = bytearray(b'qoaf' + struct.pack('>I', n))
    lms = [([0, 0, 0, 0], [0, 0, -(1 << 13), 1 << 14]) for _ in range(ch)]
    for f0 in range(0, n, FL):
        flen = min(FL, n - f0)
        slices = (flen + SL - 1) // SL
        fsize = 8 + 16 * ch + slices * 8 * ch
        out += bytes([ch]) + rate.to_bytes(3, 'big') + struct.pack('>HH', flen, fsize)
        for c in range(ch):
            h, w = lms[c]
            out += b''.join(struct.pack('>H', x & 0xffff) for x in h) + b''.join(struct.pack('>H', x & 0xffff) for x in w)
        prev = [0] * ch
        for si in range(0, flen, SL):
            for c in range(ch):
                slen = min(SL, flen - si)
                best = None
                for sfi in range(16):
                    sf = (sfi + prev[c]) & 15
                    h, w = lms[c]
                    sl, rank = sf, 0
                    broke = False
                    for k in range(slen):
                        s = samples[(f0 + si + k) * ch + c]
                        p = predict(h, w)
                        q = QUANT[max(-8, min(8, div(s - p, sf))) + 8]
                        d = DEQ[sf][q]
                        r = c16(p + d)
                        pen = max(0, (i32(sum(x * x for x in w)) >> 18) - 0x8ff)
                        rank += (s - r) ** 2 + pen * pen
                        if best is not None and rank > best[0]:
                            broke = True
                            break
                        h, w = update(h, w, r, d)
                        sl = (sl << 3) | q
                    if best is None or rank < best[0]:
                        best = (rank, sl, (h, w), sf)
                prev[c] = best[3]
                lms[c] = best[2]
                out += struct.pack('>Q', (best[1] << ((SL - slen) * 3)) & 0xffffffffffffffff)
    return bytes(out)

def decode(b):
    n = struct.unpack('>I', b[4:8])[0]
    ch = b[8]
    p, res = 8, []
    while p + 8 <= len(b):
        fs, fsize = struct.unpack('>HH', b[p + 4:p + 8])
        lms = []
        for c in range(ch):
            q = p + 8 + 16 * c
            v = struct.unpack('>8h', b[q:q + 16])
            lms.append((list(v[:4]), list(v[4:])))
        frame = [0] * (fs * ch)
        sp = p + 8 + 16 * ch
        for si in range(0, fs, SL):
            for c in range(ch):
                sl = struct.unpack('>Q', b[sp:sp + 8])[0]; sp += 8
                sf = sl >> 60
                h, w = lms[c]
                for k in range(si, min(si + SL, fs)):
                    q = (sl >> (57 - 3 * (k - si))) & 7
                    d = DEQ[sf][q]
                    r = c16(predict(h, w) + d)
                    frame[k * ch + c] = r
                    h, w = update(h, w, r, d)
                lms[c] = (h, w)
        res += frame
        p += fsize
    return res[:n * ch]

def señal(ch, rate, n, seed):
    rng = np.random.default_rng(seed)
    t = np.arange(n) / rate
    sig = []
    for c in range(ch):
        x = 0.3 * np.sin(2 * np.pi * (220 + 110 * c) * t) + 0.2 * np.sin(2 * np.pi * (1000 + 3000 * t / max(t[-1], 1e-9)) * t) + 0.05 * rng.standard_normal(n)
        x[n // 3:n // 3 + 50] = 0.95
        sig.append(np.clip(x, -1, 1))
    return (np.stack(sig, 1) * 32767).astype('<i2')

if sys.argv[1] == 'gen':
    d = sys.argv[2]
    for name, ch, rate, n, seed in [('estereo', 2, 44100, 12000, 1), ('mono', 1, 48000, 5120 * 2 + 77, 2), ('corto', 1, 22050, 13, 3)]:
        a = señal(ch, rate, n, seed)
        f = wave.open(f'{d}/{name}.wav', 'wb'); f.setnchannels(ch); f.setsampwidth(2); f.setframerate(rate); f.writeframes(a.tobytes()); f.close()
        q = encode([int(x) for x in a.reshape(-1)], ch, rate)
        open(f'{d}/{name}.qoa', 'wb').write(q)
        open(f'{d}/{name}.ref.txt', 'w').write('\n'.join(map(str, decode(q))))
elif sys.argv[1] == 'dec':
    open(sys.argv[3], 'w').write('\n'.join(map(str, decode(open(sys.argv[2], 'rb').read()))))
