# Copyright (c) 2026 Venix.
# Reads a recording of F11's "Save FSR picture": is the motion FSR gets right, and does its picture hold still?
#   python shot_check.py <fsr_n.raw>      or  python shot_check.py -test
# "off by": how far a spot really is from where the motion says it was, found by comparing blocks of the two pictures. Render pixels.
import sys, numpy as np
HEAD = np.dtype([('is','S4'),('frame','<u4'),('w','<u4',4),('h','<u4',4),('jitter','<f4',2),('cams','<i4'),
                 ('cam',[('dist','<f4'),('wide','<f4'),('uses','<u4')],8),('camera','<f8',(4,4))], align=True)
FAR = [0, 5, 15, 30, 60, 120, 300, 1000, 1e9]

def grey(raw): return raw[..., :3].astype(np.float32) @ np.float32([.299, .587, .114])

def read(path):
    out = []
    with open(path, 'rb') as f:
        while True:
            b = f.read(HEAD.itemsize)
            if len(b) < HEAD.itemsize: return out
            h = np.frombuffer(b, HEAD)[0]
            assert h['is'] == b'PACE', 'not a recording'
            pics = [f.read(int(w) * int(t) * 4) for w, t in zip(h['w'], h['h'])]
            s = [(int(t), int(w)) for w, t in zip(h['w'], h['h'])]
            out.append((h, grey(np.frombuffer(pics[0], np.uint8).reshape(*s[0], 4)), np.frombuffer(pics[1], '<f4').reshape(s[1]),
                        np.frombuffer(pics[2], '<f2').reshape(*s[2], 2).astype(np.float32), grey(np.frombuffer(pics[3], np.uint8).reshape(*s[3], 4))))

def sample(img, x, y):   # bilinear; nan outside
    h, w = img.shape
    bad = (x < 0) | (y < 0) | (x > w - 1.001) | (y > h - 1.001) | ~np.isfinite(x) | ~np.isfinite(y)
    x = np.where(bad, 0, x); y = np.where(bad, 0, y)
    i, j = x.astype(int), y.astype(int); u, v = x - i, y - j
    r = (img[j, i] * (1 - u) + img[j, i + 1] * u) * (1 - v) + (img[j + 1, i] * (1 - u) + img[j + 1, i + 1] * u) * v
    return np.where(bad, np.nan, r)

def smooth(a): return (a + np.roll(a, 1, 0) + np.roll(a, -1, 0) + np.roll(a, 1, 1) + np.roll(a, -1, 1)) / 5

def off_by(now, was, mv, shift, B=24):   # per block: the offset that still has to be added to the motion
    h, w = now.shape; now, was = smooth(now), smooth(was)
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    dx, dy = np.zeros((h // B, w // B)), np.zeros((h // B, w // B))
    up = lambda a: np.pad(np.kron(a, np.ones((B, B))), ((0, h - h // B * B), (0, w - w // B * B)), mode='edge')
    total = lambda a: np.nansum(a[:h // B * B, :w // B * B].reshape(h // B, B, w // B, B), (1, 3))
    for _ in range(6):
        p = sample(was, x + mv[..., 0] + shift[0] + up(dx), y + mv[..., 1] + shift[1] + up(dy))
        gx, gy = np.gradient(p, axis=1), np.gradient(p, axis=0); e = now - p
        ok = np.isfinite(gx) & np.isfinite(gy) & np.isfinite(e)
        gx, gy, e = np.where(ok, gx, 0), np.where(ok, gy, 0), np.where(ok, e, 0)
        a, b, c, d, f = total(gx * gx), total(gx * gy), total(gy * gy), total(gx * e), total(gy * e)
        det = a * c - b * b; least = (a + c) / 2 - np.sqrt(((a - c) / 2) ** 2 + b * b)
        good = least > 30 * B    # enough to see in both directions
        q = np.where(good, det, 1)
        dx += np.where(good, np.clip((c * d - b * f) / q, -1, 1), 0); dy += np.where(good, np.clip((a * f - b * d) / q, -1, 1), 0)
    return np.where(good, np.hypot(dx, dy), np.nan), dx, dy

def distance(h, depth):   # from the camera's own matrix
    r = h['camera']; f10 = np.linalg.norm(r[2, :3]) / np.linalg.norm(r[3, :3]); f14 = r[2, 3] - f10 * r[3, 3]
    with np.errstate(divide='ignore'): z = f14 / (depth.astype(np.float64) - f10)
    return np.where((depth >= 1) | (z < 0), 1e8, z)

def main(frames, B=24):
    res = []
    for k in range(1, len(frames)):
        (h0, s0, d0, m0, o0), (h1, s1, d1, m1, o1) = frames[k - 1], frames[k]
        cams = ', '.join(f"{c['dist']:.3f} m x{c['uses']}" for c in h1['cam'][:h1['cams']])
        print(f"frame {h1['frame']} after {h0['frame']}: projections {cams}; jitter {h1['jitter'][0]:+.2f} {h1['jitter'][1]:+.2f}")
        off, dx, dy = off_by(s1, s0, m1, h0['jitter'] - h1['jitter'], B)
        z = distance(h1, d1)[B // 2::B, B // 2::B][:off.shape[0], :off.shape[1]]
        mv = np.hypot(m1[..., 0], m1[..., 1])[B // 2::B, B // 2::B][:off.shape[0], :off.shape[1]]
        for lo, hi in zip(FAR, FAR[1:]):
            i = (z >= lo) & (z < hi) & np.isfinite(off)
            if i.sum() < 8: continue
            print(f"  {lo:5.0f} - {hi if hi < 1e8 else 'sky':>5} m: {i.sum():5d} blocks, moved {np.median(mv[i]):6.2f} px | off by {np.median(off[i]):.2f} (90 %: {np.percentile(off[i], 90):.2f}), mostly {np.median(dx[i]):+.2f} {np.median(dy[i]):+.2f}")
            res.append((lo, np.median(off[i])))
    return res

if sys.argv[1] == '-test':
    rng = np.random.default_rng(1); H, W = 480, 720
    big = rng.normal(0, 1, (H + 80, W + 80)); 
    for _ in range(6): big = smooth(big)
    big = ((big / big.std() * 40) + 128).astype(np.float32)
    y, x = np.mgrid[0:H, 0:W].astype(np.float32); vp = np.zeros((4, 4)); vp[2] = [0, 0, 1, -.08]; vp[3] = [0, 0, 1, 0]
    fr = []
    for k, (jx, jy) in enumerate([(.3, -.2), (-.4, .1)]):
        h = np.zeros(1, HEAD)[0]; h['jitter'], h['camera'], h['frame'] = (jx, jy), vp, k
        s = sample(big, x + 40 + 3.3 * k - jx, y + 40 - 1.2 * k - jy)      # the picture moved by (-3.3, +1.2)
        m = np.zeros((H, W, 2), np.float32); m[..., 0], m[..., 1] = 3.3, -1.2
        m[:, W // 2:, 0] += .5                                              # the right half, far away, has it wrong by half a pixel
        z = np.where(x < W // 2, 10., 200.); fr.append((h, s, (1 - .08 / z).astype(np.float32), m, s))
    r = dict(main(fr)); assert abs(r[5]) < .06 and abs(r[120] - .5) < .06, r; print('passed')
else: main(read(sys.argv[1]))
