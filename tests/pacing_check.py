"""What tests/pacing_test.c recorded: python tests/pacing_check.py <folder> [another folder to compare]
 fps     real frames a second
 step    by how much the time between two pictures changes from one to the next, ms (average, and the worst in a hundred)
 error   by how much the time between two pictures differs from the game's time between what they show: seen as judder (same)
 start   by how much the time between two starts of a game frame changes
 delay   from the start of a frame (its input) to its picture, ms
A generated picture shows the middle between its two real ones. The first 1.5 s are left out."""
import sys, glob, os
import numpy as np
def look(path):
    F, P, name = [], {}, '?'
    for l in open(path):
        w = l.split()
        if w[0] == 'F': F.append([float(x) for x in w[1:]])
        elif w[0] == 'P': P.setdefault(int(w[1]), float(w[2]))
        elif w[0] == 'N': name = l.split(None, 2)[2].strip()
    F = np.array(F); F = F[F[:, 2] > F[0, 2] + 1500]
    when, what, delay = [], [], []
    for a, b in zip(F, F[1:]):
        last = int(b[1])
        if b[0] != a[0] + 1 or not b[5]: continue
        if last - 1 in P and last in P:
            when += [P[last - 1], P[last]]; what += [(a[2] + b[2]) / 2, b[2]]; delay.append(P[last] - b[2])
    T, C = np.diff(when), np.diff(what); ok = (T < 100) & (T > 0)
    T, C = T[ok], C[ok]; st = np.abs(np.diff(T)); er = np.abs(T - C); g = np.abs(np.diff(np.diff(F[:, 2])))
    fps = 1000 * (len(F) - 1) / (F[-1, 2] - F[0, 2])
    return name, [fps, st.mean(), np.percentile(st, 99), er.mean(), np.percentile(er, 99), g.mean(), np.mean(delay), len(when) / 2 / (len(F) - 1) * 100]
print(f"{'':36}   fps  step   99%  error   99%  start  delay  seen %")
for f in sorted(glob.glob(os.path.join(sys.argv[1], '[0-9]*.txt'))):
    for d in sys.argv[1:]:
        p = os.path.join(d, os.path.basename(f))
        if os.path.exists(p):
            name, v = look(p); print(f"{name if d == sys.argv[1] else '   ' + os.path.basename(d.rstrip('/')):36} " + ' '.join(f'{x:6.2f}' for x in v))
