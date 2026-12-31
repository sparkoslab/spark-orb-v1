"""Exploded assembly diagram from the exported STL files: python make_diagram.py OUT_DIR out.png"""
import os, sys, math
import numpy as np, trimesh
from PIL import Image, ImageFilter
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from softrender import render, view_basis
O, OUT = sys.argv[1], sys.argv[2]
TR = trimesh.transformations
T = TR.translation_matrix([0, 0, 1.4]) @ TR.rotation_matrix(math.radians(-90), [0, 0, 1])     # orb frame -> stand frame
AZ, EL = -58, 14; W, H = 1100, 2200
# file, orb frame?, lift mm, color, opacity, name, detail
P = [("dome.stl", 1, 92, (150, 200, 255), .55, "Glass dome", "60 x 28 mm (2.36 x 1.10 in) K9 half ball"),
     ("bezel.stl", 1, 76, (95, 100, 112), 1, "Bezel ring", "print 3 sizes, use the one that grips"),
     ("s3_board.stl", 1, 48, (40, 150, 90), 1, "Screen board", "Waveshare ESP32-S3-Touch-AMOLED-1.75"),
     ("base.stl", 1, 12, (150, 156, 168), 1, "Orb base", "3 bosses under the board's 3 standoffs"),
     ("screws.stl", 1, -4, (242, 193, 78), 1, "3 x M2 x 12 mm flat head", "up through the base into the board"),
     ("stand_asm.stl", 0, -38, (84, 89, 99), 1, "Stand", "84 x 84 x 65.6 mm (3.31 x 3.31 x 2.58 in)"),
     ("lock_screw_asm.stl", 0, -92, (242, 193, 78), 1, "1 x M2 x 12 mm lock screw", "up through the stand into the orb base"),
     ("qt_asm.stl", 0, -78, (170, 110, 230), 1, "Bluetooth bridge board", "Adafruit QT Py ESP32 Pico, on edge in the stand"),
     ("lid_asm.stl", 0, -104, (240, 140, 60), 1, "Stand lid", "closes the bridge bay, sits flush"),
     ("lid_screws_asm.stl", 0, -126, (242, 193, 78), 1, "2 x M2 x 12 mm flat head", "hold the lid")]
parts, mid = [], []
for f, orb, lift, col, a, n, d in P:
    m = trimesh.load(os.path.join(O, f))
    if orb: m.apply_transform(T)
    m.apply_translation([0, 0, lift]); parts.append((m, col, a)); mid.append(m.bounds.mean(axis=0))
img, (s, c) = render(parts, az=AZ, el=EL, size=(W, H), pad=.03)
img = np.array(Image.fromarray(img).filter(ImageFilter.MedianFilter(3)))                       # drops the odd missed sample
r, u, _ = view_basis(AZ, EL)
BG, FG, DIM = "#0e1116", "#e6e9ef", "#8b93a1"
fig = plt.figure(figsize=(18, 24), dpi=100, facecolor=BG); ax = fig.add_axes([0, 0, 1, 1]); ax.set_xlim(0, 1800); ax.set_ylim(2400, 0); ax.axis("off")
ax.imshow(img, extent=(30, 30 + W, 2330, 2330 - H), zorder=1); ax.set_xlim(0, 1800); ax.set_ylim(2400, 0)
ax.text(50, 70, "Spark Orb v1.1: how it goes together", color=FG, fontsize=34, weight="bold", va="center")
ax.text(50, 118, "Drawn from the exported CAD files. The screen board is the maker's own 3D model. Not printed yet.", color=DIM, fontsize=17, va="center")
last = 0
rows = []
for (m, col, a), (f, orb, lift, col0, a0, n, d) in zip(parts, P):
    q = m.vertices @ r, m.vertices @ u; k = np.argmax(q[0]); y = 2330 - H + H / 2 - (np.median(q[1][q[0] > q[0].max() - 1.5]) - c[1]) * s; x = 30 + (q[0][k] - c[0]) * s + W / 2
    rows.append([y, x, y, n, d, col])
rows.sort(key=lambda t: t[0])
for t in rows: t[0] = last = max(t[0], last + 104)
for ty, x, y, n, d, col in rows:
    cc = tuple(min(1, v / 255 * 1.15) for v in col); ax.plot([x + 8, 1130, 1165], [y, ty, ty], color=cc, lw=2, zorder=3); ax.plot([x + 8], [y], "o", color=cc, ms=7, zorder=3)
    ax.text(1180, ty - 14, n, color=FG, fontsize=22, weight="bold", va="center"); ax.text(1180, ty + 22, d, color=DIM, fontsize=15.5, va="center")
fig.savefig(OUT, facecolor=BG); print("ok", OUT)
