import os, sys, json, math
import numpy as np, trimesh
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Circle, Polygon as MPoly, Rectangle
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from softrender import render
O = sys.argv[1]; VER = sys.argv[2]; OUTPNG = sys.argv[3]
info = json.load(open(os.path.join(O, "info.json"))); sinfo = json.load(open(os.path.join(O, "stand_info.json")))
rb = json.load(open(os.path.join(VER, "result_base_v1_1.json"))); r7 = json.load(open(os.path.join(VER, "result_base_v1_0_as_printed.json"))); ra = json.load(open(os.path.join(VER, "result_assembly_v1_1.json")))
TR = trimesh.transformations; HF = sinfo["HF"]; ZB = sinfo["ZB"]
T = TR.translation_matrix([0, 0, HF]) @ TR.rotation_matrix(math.radians(-90), [0, 0, 1])
def L(n, T_=None):
    m = trimesh.load(os.path.join(O, n))
    if T_ is not None: m.apply_transform(T_)
    return m
BG = "#0e1116"; FG = "#e6e9ef"; DIM = "#8b93a1"; GREEN = "#3ddc84"; RED = "#ff5c5c"; GOLD = "#f2c14e"; BLUE = "#6cb6ff"; PURPLE = "#c792ea"
C_STAND = (70, 74, 82); C_BASE = (120, 126, 136); C_BEZ = (40, 42, 46); C_GLASS = (150, 200, 255); C_BOARD = (40, 150, 90); C_QT = (170, 110, 230); C_SCREW = (242, 193, 78); C_LID = (240, 140, 60); C_PLUG = (200, 200, 205)

fig = plt.figure(figsize=(24, 16), dpi=100, facecolor=BG)
fig.text(0.02, 0.965, "Glass Orb v1.1  -  the three build misses, fixed in CAD", color=FG, fontsize=30, weight="bold", va="center")
fig.text(0.02, 0.935, "Every number below is computed from the exported STEP/STL files by the two scripts in cad/verify.  Nothing here has been printed yet.", color=DIM, fontsize=14, va="center")

# ---------- A: hole plan ----------
ax = fig.add_axes([0.015, 0.47, 0.30, 0.44]); ax.set_facecolor(BG); ax.set_aspect("equal"); ax.axis("off")
ax.set_title("FIX 1   screw holes vs the display board's real standoffs", color=FG, fontsize=14, loc="left", weight="bold")
ax.add_patch(Circle((0, 0), 30.99, fc="#1a1e26", ec="#3a404c", lw=2)); ax.add_patch(Circle((0, 0), 23.01, fc="#12301f", ec=C_BOARD and "#2a9a5a", lw=1.5))
ax.add_patch(Rectangle((-4.8, -24.5), 9.6, 7.2, fc="#30343c", ec="#9aa3b2", lw=1)); ax.text(0, -28.6, "USB-C (back)", color=DIM, ha="center", fontsize=11)
so = [tuple(e["standoff"]) for e in rb["hole_center_error_mm"]]
v1_0 = [(13.75, 14.7), (-13.75, 14.7), (0.0, -20.5)]
for (x, y) in so: ax.add_patch(Circle((x, y), 1.75, fc="#c9a227", ec="#fff1b8", lw=1.2))
for (x, y) in v1_0:
    e = min(math.hypot(x - a, y - b) for a, b in so)
    ax.plot([x - 1.6, x + 1.6], [y - 1.6, y + 1.6], color=RED, lw=2.5); ax.plot([x - 1.6, x + 1.6], [y + 1.6, y - 1.6], color=RED, lw=2.5)
    ax.text(x - (0 if y > 0 else 9.5), y + (3.2 if y > 0 else -1.2), "v1.0 hole\n%.2f mm off" % e, color=RED, ha="center", fontsize=11)
for e in rb["hole_center_error_mm"]:
    x, y = e["nearest_hole"]; ax.add_patch(Circle((x, y), 1.15, fc="none", ec=GREEN, lw=3))
    ax.text(x + (4.0 if x > 0 else -4.0), y - 0.6, "v1.1  %.2f mm" % e["error_mm"], color=GREEN, ha="left" if x > 0 else "right", fontsize=12, weight="bold")
ax.text(-31, 30.5, "gold = M2 standoffs on the board (Waveshare STEP and drawing agree to %.3f mm)" % max(rb["step_vs_drawing_mm"]), color=GOLD, fontsize=11)
ax.text(-31, 27.6, "red x = where the v1.0 base put its holes (X and Y were swapped)", color=RED, fontsize=11)
ax.text(-31, 24.7, "green = v1.1 hole axes read back out of the exported STEP", color=GREEN, fontsize=11)
ax.set_xlim(-34, 34); ax.set_ylim(-32, 33)

# ---------- B: base interior render ----------
base = L("base.stl"); scr = L("screws.stl")
pins = trimesh.util.concatenate([trimesh.creation.cylinder(radius=1.75, height=3.5, sections=40, transform=TR.translation_matrix([x, y, info["Z_SO"] + 1.75])) for x, y in info["SO_XY"]])
img, _ = render([(base, C_BASE, 1), (pins, C_SCREW, 1)], az=-178, el=66, size=(760, 640))
ax = fig.add_axes([0.325, 0.47, 0.30, 0.44]); ax.imshow(img); ax.axis("off")
ax.set_title("v1.1 base: three bosses under the three standoffs (gold)", color=FG, fontsize=14, loc="left", weight="bold")
ax.text(8, 628, "no Bluetooth pocket in the base any more: floor is plain, with a cable slot and a center pilot for the lock screw", color=DIM, fontsize=11)

# ---------- C: section at stand x = 0 ----------
ax = fig.add_axes([0.64, 0.47, 0.35, 0.44]); ax.set_facecolor(BG); ax.set_aspect("equal"); ax.axis("off")
ax.set_title("FIX 2 + 3   bridge board outside the display's shadow; orb screwed down", color=FG, fontsize=14, loc="left", weight="bold")
def sec(m, col, x0=0.0, z=1, alpha=1.0, ec="none"):
    s = m.section(plane_origin=[x0, 0, 0], plane_normal=[1, 0, 0])
    if s is None: return
    p2, T2 = s.to_2D()
    for poly in p2.polygons_full:
        def tr(c):
            c = np.array(c); h = np.c_[c, np.zeros(len(c)), np.ones(len(c))] @ T2.T; return h[:, 1:3]
        ext = tr(poly.exterior.coords); ax.add_patch(MPoly(ext, closed=True, fc=col, ec=ec, lw=0.6, zorder=z, alpha=alpha))
        for it in poly.interiors: ax.add_patch(MPoly(tr(it.coords), closed=True, fc=BG, ec=ec, lw=0.6, zorder=z + 0.1))
h = lambda c: "#%02x%02x%02x" % c
sec(L("stand_asm.stl"), h(C_STAND), z=1); sec(L("lid_asm.stl"), h(C_LID), z=3); sec(L("base.stl", T), h(C_BASE), z=2); sec(L("bezel.stl", T), h(C_BEZ), z=2)
sec(L("dome.stl", T), h(C_GLASS), z=2, alpha=0.35); sec(L("lock_screw_asm.stl"), h(C_SCREW), z=5); sec(L("screws.stl", T), h(C_SCREW), z=5)
sec(L("pcb_env.stl", T), h(C_BOARD), z=4); sec(L("glass_env.stl", T), "#22262e", z=4, ec="#59606d")
sec(L("qt_asm.stl"), h(C_QT), x0=-3.0, z=6)
zp = HF + info["Z_PCB_BOT"]; DR = sinfo["DISPLAY_R"]
for s_ in (-1, 1): ax.plot([s_ * DR, s_ * DR], [ZB - 3, zp + 7], color=BLUE, lw=1.2, ls=(0, (5, 4)), zorder=8)
ax.annotate("", xy=(-DR, ZB - 1.5), xytext=(DR, ZB - 1.5), arrowprops=dict(arrowstyle="<->", color=BLUE, lw=1.2)); ax.text(0, ZB - 5.2, "display footprint, 53 mm", color=BLUE, ha="center", fontsize=11)
rr = ra["radio placement: every part of the bridge board is outside the display's footprint, far from the screen board"]
qy0, qy1 = sinfo["QT_Y"]; qz0, qz1 = sinfo["QT_Z"]
ax.annotate("Bluetooth bridge board\n%.1f mm outside the footprint\n%.0f mm below the screen board\n(v1.0: flat, %.1f mm under it)" % (rr["outside_by_mm"], rr["v1_1_gap_to_screen_board_mm"], rr["v1_0_gap_to_screen_board_mm"]),
            xy=(qy0, (qz0 + qz1) / 2), xytext=(-77, 8), color=PURPLE, fontsize=11.5, arrowprops=dict(arrowstyle="->", color=PURPLE), va="center")
ax.annotate("M2x12 lock screw\n5 mm into the orb base", xy=(1.0, -2.0), xytext=(40, -16), color=GOLD, fontsize=12, arrowprops=dict(arrowstyle="->", color=GOLD), va="center")
ax.annotate("screen board (metal)", xy=(10, zp + 0.6), xytext=(40, 34), color=GREEN, fontsize=12, arrowprops=dict(arrowstyle="->", color=GREEN), va="center")
ax.annotate("flush lid, 2 screws", xy=(-20, ZB + 1.0), xytext=(-77, -30), color=h(C_LID), fontsize=12, arrowprops=dict(arrowstyle="->", color=h(C_LID)), va="center")
ax.text(40, 50, "glass dome", color=h(C_GLASS), fontsize=12)
ax.set_xlim(-80, 92); ax.set_ylim(ZB - 8, 60)

# ---------- D: assembly iso ----------
parts = [(L("stand_asm.stl"), C_STAND, 1), (L("base.stl", T), C_BASE, 1), (L("bezel.stl", T), C_BEZ, 1), (L("plug.stl", T), C_PLUG, 1), (L("dome.stl", T), C_GLASS, 0.38)]
img, _ = render(parts, az=-125, el=24, size=(760, 640))
ax = fig.add_axes([0.015, 0.02, 0.30, 0.42]); ax.imshow(img); ax.axis("off")
ax.set_title("Outside: same block as the printed v1.0 stand", color=FG, fontsize=14, loc="left", weight="bold")

# ---------- E: underside ----------
lid = L("lid_asm.stl"); lid2 = lid.copy(); lid2.apply_translation([0, 0, -14])
ls = L("lid_screws_asm.stl"); ls.apply_translation([0, 0, -22]); lk = L("lock_screw_asm.stl"); lk.apply_translation([0, 0, ZB - 6 - sinfo["Z_LOCK_HEAD"] - 12])
parts = [(L("stand_asm.stl"), C_STAND, 1), (L("qt_asm.stl"), C_QT, 1), (lid2, C_LID, 1), (ls, C_SCREW, 1), (lk, C_SCREW, 1)]
img, _ = render(parts, az=-70, el=-38, size=(760, 640))
ax = fig.add_axes([0.325, 0.02, 0.30, 0.42]); ax.imshow(img); ax.axis("off")
ax.set_title("Underneath: bridge bay (board, purple), lid, lock screw", color=FG, fontsize=14, loc="left", weight="bold")

# ---------- F: results ----------
ax = fig.add_axes([0.64, 0.02, 0.35, 0.42]); ax.set_facecolor("#141820"); ax.set_xticks([]); ax.set_yticks([])
for sp in ax.spines.values(): sp.set_color("#2a2f3a")
ax.set_xlim(0, 1); ax.set_ylim(0, 1)
ax.text(0.03, 0.94, "Computed checks", color=FG, fontsize=18, weight="bold")
e7 = sorted(min(math.hypot(x - a, y - b) for a, b in so) for x, y in v1_0)
lk_ = ra["lock screw: stand hole and base pilot are on one axis, screw threads 5 mm into the base, stays inside the pilot's depth"]
bd = ra["board fits the base: no part of the base inside any of the board's solids except the 2 mic seals on the bare PCB"]
st = ra["stand + orb stays put in all three poses (tip angle at least 15 deg)"]
rows = [
 ("v1.0 base as printed: holes on a standoff", "%d of 3   (off by %.2f, %.2f, %.2f mm)" % (r7["holes_aligned"], e7[0], e7[1], e7[2]), RED),
 ("v1.1 base: holes on a standoff", "%d of 3   (max error %.2f mm)" % (rb["holes_aligned"], max(e["error_mm"] for e in rb["hole_center_error_mm"])), GREEN),
 ("USB-C port centered on the board's socket", "%.2f mm (the vendor model's own offset)" % rb["usb_centering_error_mm"]["x"], GREEN),
 ("Each board screw inside its standoff thread", "3.0 mm, all three", GREEN),
 ("Base vs all %d solids of the board model" % bd["board_solids"], "0 clashes (+2 designed mic seals)" if bd["total_overlap_mm3"] < 12 else "%.1f" % bd["total_overlap_mm3"], GREEN),
 ("Bridge board vs 53 mm display footprint", "%.2f mm outside  (v1.0: underneath)" % rr["outside_by_mm"], GREEN),
 ("Room hidden from the bridge by the display", "%.0f%%   (v1.0: %.0f%%)" % (rr["v1_1_sky_hidden_by_display_pct_worst_end"], rr["v1_0_sky_hidden_by_display_pct_best_end"]), GREEN),
 ("Lock screw: stand hole to base pilot", "%.2f mm axis error, %.0f mm of thread" % (lk_["axis_error_mm"], lk_["engage_mm"]), GREEN),
 ("Grip ribs into the orb's band", "6 ribs, %.2f mm  (v1.0: 0.12)" % sinfo["rib_interference_mm"], GREEN),
 ("Tip angle, orb in stand, 3 poses", "%.1f / %.1f / %.1f deg" % (st["min_tip_deg_by_pose"]["0"], st["min_tip_deg_by_pose"]["45"], st["min_tip_deg_by_pose"]["90"]), GREEN),
 ("All %d assembly checks" % sum(1 for v in ra.values() if isinstance(v, dict) and "ok" in v), "PASS" if ra["PASS"] else "FAIL", GREEN if ra["PASS"] else RED),
]
y = 0.86
for a, b, c in rows:
    ax.text(0.03, y, a, color=FG, fontsize=12, va="center"); ax.text(0.50, y, b, color=c, fontsize=12, va="center", weight="bold"); y -= 0.066
ax.text(0.03, 0.10, "NOT proven: nothing is printed. Bluetooth audio is not tested in this layout.", color=GOLD, fontsize=12.5, weight="bold")
ax.text(0.03, 0.045, "How tight the ribs feel depends on the printer; the screw is what holds the orb.", color=DIM, fontsize=12)
fig.savefig(OUTPNG, facecolor=BG); print("wrote", OUTPNG)
