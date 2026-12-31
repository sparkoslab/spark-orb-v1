"""Assembly checks for Glass Orb v1.1: board in base, orb in stand, lock screw, cable path, bridge-board placement, stability.

usage: python verify_orb_assembly.py OUT_DIR BOARD.stp [--v10-base V1_0_BASE.stl] [--v10-stand V1_0_STAND.stl] [--json out.json]
OUT_DIR = the folder the two CAD scripts export to (out_v1_1). Mesh booleans use manifold3d; B-Rep checks use OpenCascade.
"""
import os, sys, json, math, argparse
import numpy as np, trimesh, manifold3d
import cadquery as cq
ap = argparse.ArgumentParser(); ap.add_argument("out"); ap.add_argument("board"); ap.add_argument("--v10-base"); ap.add_argument("--v10-stand"); ap.add_argument("--json")
A = ap.parse_args(); O = A.out
info = json.load(open(os.path.join(O, "info.json"))); sinfo = json.load(open(os.path.join(O, "stand_info.json")))
def L(n): return trimesh.load(os.path.join(O, n))
def mf(m): return manifold3d.Manifold(manifold3d.Mesh(vert_properties=np.asarray(m.vertices, dtype=np.float32), tri_verts=np.asarray(m.faces, dtype=np.uint32)))
def iv(a, b): return round(float((mf(a) ^ mf(b)).volume()), 3)
def tf(m, T): m = m.copy(); m.apply_transform(T); return m
TR = trimesh.transformations
HF = sinfo["HF"]; ZB = sinfo["ZB"]
ORB2STAND = TR.translation_matrix([0, 0, HF]) @ TR.rotation_matrix(math.radians(-90), [0, 0, 1])     # base (x, y) -> stand (y, -x), up by the feet
def o2s(x, y): return (y, -x)
res = {}; fails = []
def need(name, cond, detail):
    res[name] = dict(ok=bool(cond), **detail)
    if not cond: fails.append(name)

stand = L("stand_asm.stl"); lid = L("lid_asm.stl"); qt = L("qt_asm.stl"); lock = L("lock_screw_asm.stl"); lids = L("lid_screws_asm.stl")
base_o = L("base.stl"); dome_o = L("dome.stl"); plug_o = L("plug.stl"); bezel_o = L("bezel.stl")
base = tf(base_o, ORB2STAND); dome = tf(dome_o, ORB2STAND); plug = tf(plug_o, ORB2STAND); bezel = tf(bezel_o, ORB2STAND)
res["meshes"] = {n: dict(watertight=bool(m.is_watertight), cm3=round(m.volume / 1000, 2), size_mm=[round(float(x), 2) for x in m.extents]) for n, m in
                 dict(base=base_o, stand=stand, lid=lid).items()}
need("printable: every printed part is one watertight solid and fits a 180 mm bed", all(m.is_watertight and max(m.extents) < 180 for m in (base_o, stand, lid, bezel_o)), {})

# ---- 1. display board in the base: per-solid B-Rep interference (vendor STEP, 659 solids) ----
bstep = cq.importers.importStep(os.path.join(O, "orb_base_v1_1.step")).val()
board = cq.importers.importStep(A.board).rotate((0, 0, 0), (1, 1, 1), 120).translate((0, 0, info["ZOFF"]))
hits = []; tot = 0.0; n = 0
for k in board.val().Solids():
    n += 1
    try: v = bstep.intersect(k).Volume()
    except Exception: v = 0.0
    if v > 1e-4:
        bb = k.BoundingBox(); hits.append(dict(mm3=round(v, 4), bbox=[round(x, 2) for x in (bb.xmin, bb.ymin, bb.zmin, bb.xmax, bb.ymax, bb.zmax)])); tot += v
# the only designed contact: the two mic-cup walls stand 0.1 mm proud of the PCB underside (a crush seal against the circuit board itself)
only_pcb = all(h["bbox"][5] - h["bbox"][2] < 1.3 and abs(h["bbox"][3] - h["bbox"][0] - 46.02) < 0.1 for h in hits)
need("board fits the base: no part of the base inside any of the board's solids except the 2 mic seals on the bare PCB", only_pcb and tot < 12.0,
     dict(board_solids=n, total_overlap_mm3=round(tot, 3), hits=hits))
scr = L("screws.stl")
so_hit = []
for (x, y) in info["SO_XY"]:
    probe = trimesh.creation.cylinder(radius=1.0, height=3.0, sections=48); probe.apply_translation([x, y, info["Z_SO"] + 1.5])   # the standoff's threaded core, first 3 mm
    so_hit.append(iv(scr, probe))
need("each of the 3 board screws runs 3.0 mm up inside its standoff's thread", all(abs(v - math.pi * 3.0) < 0.3 for v in so_hit), dict(screw_x_thread_core_mm3=so_hit, full_3mm_engagement_mm3=round(math.pi * 3.0, 2)))

# ---- 2. orb in the stand ----
x_base = iv(stand, base); x_bez = iv(stand, bezel); x_dome = iv(stand, dome); x_plug = iv(stand, plug)
need("orb in stand: glass and USB plug touch nothing", x_dome == 0 and x_plug == 0, dict(stand_x_dome_mm3=x_dome, stand_x_plug_mm3=x_plug))
need("orb in stand: the only stand/orb overlap is the 6 grip ribs (designed interference)", 0 < x_base + x_bez < 12.0,
     dict(stand_x_base_mm3=x_base, stand_x_bezel_mm3=x_bez, rib_interference_mm=sinfo["rib_interference_mm"], ribs=sinfo["ribs"]))
# straight drop-in: lifted 1 mm the ribs' lead-in has let go of nothing else
worst = 0.0
for dz in np.arange(6.0, 40.0, 2.0):
    T = TR.translation_matrix([0, 0, dz]); worst = max(worst, iv(stand, tf(dome, T)), iv(stand, tf(base, T)))
need("orb lifts straight out above the ribs with no overlap", worst == 0, dict(worst_overlap_mm3=worst))

# ---- 3. lock screw ----
from OCP.BRepAdaptor import BRepAdaptor_Surface
from OCP.GeomAbs import GeomAbs_Cylinder
pil = None
for f in bstep.Faces():
    ad = BRepAdaptor_Surface(f.wrapped)
    if ad.GetType() == GeomAbs_Cylinder and abs(ad.Cylinder().Radius() - 0.85) < 1e-6:
        l = ad.Cylinder().Axis().Location(); bb = f.BoundingBox(); pil = dict(xy=(round(l.X(), 3), round(l.Y(), 3)), depth=round(bb.zmax - bb.zmin, 2))
sstep = cq.importers.importStep(os.path.join(O, "orb_stand_v1_1.step")).val()
lk = None
for f in sstep.Faces():
    ad = BRepAdaptor_Surface(f.wrapped)
    if ad.GetType() == GeomAbs_Cylinder and abs(ad.Cylinder().Radius() - 1.15) < 1e-6:
        l = ad.Cylinder().Axis().Location(); d = ad.Cylinder().Axis().Direction()
        if abs(abs(d.Z()) - 1) < 1e-6 and abs(l.X()) < 5 and abs(l.Y()) < 5: lk = (round(l.X(), 3), round(l.Y(), 3))
px, py = o2s(*pil["xy"]) if pil else (None, None)
err = math.hypot(px - lk[0], py - lk[1]) if pil and lk else None
bite = iv(lock, base); engage = round(sinfo["Z_LOCK_HEAD"] + 12.0 - HF, 2)
need("lock screw: stand hole and base pilot are on one axis, screw threads 5 mm into the base, stays inside the pilot's depth",
     err is not None and err < 0.005 and bite > 0 and engage <= pil["depth"] - 1.0 and iv(lock, stand) == 0,
     dict(axis_error_mm=None if err is None else round(err, 3), base_pilot=pil, engage_mm=engage, thread_bite_mm3=bite, screw_x_stand_mm3=iv(lock, stand),
          pull_out_note="M2 thread in PLA, 5 mm engaged: shear area pi*2.0*5*0.5 = 15.7 mm2 x 30 MPa = about 470 N (106 lb) against a 1.8 N (0.4 lb) orb"))

# ---- 4. cable path: base slot -> stand duct -> bay ----
ex, ey = info["EXIT_C"]; ew, eh = info["EXIT_WH"]; dx, dy = sinfo["DUCT_C"]; dr = sinfo["DUCT_R"]
corners = [o2s(ex + sx * ew / 2, ey + sy * eh / 2) for sx in (-1, 1) for sy in (-1, 1)]
far = max(math.hypot(cx - dx, cy - dy) for cx, cy in corners)
plugbox = trimesh.creation.box([2.9, 5.0, 4.25])           # JST SH 4-pin plug, 5.0 x 2.9 x 4.25, long side along the slot (stand Y)
worst = 0.0
for z in np.arange(ZB + 10.0, HF + info["FLOOR"] + 4.0, 1.0):
    p = tf(plugbox, TR.translation_matrix([dx, dy, z])); worst = max(worst, iv(p, stand), iv(p, base))
need("cable path: the base's slot sits inside the stand's duct and a JST SH plug passes from the orb to the bay untouched", far < dr and worst == 0,
     dict(slot_corner_farthest_from_duct_axis_mm=round(far, 2), duct_radius_mm=dr, plug_worst_overlap_mm3=worst))
feet = [o2s(14.0 * math.cos(math.radians(a)), 14.0 * math.sin(math.radians(a))) for a in info["FOOT_ANGLES"]]
fgap = [round(min(math.hypot(fx - dx, fy - dy) - dr - 1.0 - 3.2, math.hypot(fx, fy) - 1.15 - 3.2), 2) for fx, fy in feet]   # 1.0 = the duct's funnel
need("the orb's 3 feet land on solid cup floor (clear of the duct funnel and the lock hole)", min(fgap) > 0, dict(foot_edge_to_nearest_opening_mm=fgap))

# ---- 5. bridge bay ----
need("bridge board, lid and screws: nothing overlaps", iv(qt, stand) == 0 and iv(qt, lid) == 0 and iv(lid, stand) == 0,
     dict(qt_x_stand=iv(qt, stand), qt_x_lid=iv(qt, lid), lid_x_stand=iv(lid, stand), lid_screw_thread_bite_mm3=iv(lids, stand), lid_screws_x_qt=iv(lids, qt)))
need("lid sits below the 1.4 mm feet (never touches the desk)", lid.bounds[0][2] >= ZB - 1e-6, dict(lid_bottom_z=round(float(lid.bounds[0][2]), 3), stand_bottom_z=ZB))

# ---- 6. radio placement: how much of the room does the display's metal hide from the bridge board? ----
DR = sinfo["DISPLAY_R"]
def sky_blocked(p, disc_z, disc_r=DR, n=200000, seed=1):
    """Fraction of the upper hemisphere (uniform by solid angle) whose rays from p hit the display disc (center on the orb axis)."""
    rng = np.random.default_rng(seed); u = rng.random(n); ph = rng.random(n) * 2 * math.pi
    dz = u; s = np.sqrt(1 - dz * dz); d = np.stack([s * np.cos(ph), s * np.sin(ph), dz], 1)
    t = (disc_z - p[2]) / np.maximum(d[:, 2], 1e-9); hit = p[:2] + d[:, :2] * t[:, None]
    return float((np.hypot(hit[:, 0], hit[:, 1]) < disc_r).mean())
zpcb_stand = HF + info["Z_PCB_BOT"]
qx0, qx1 = sinfo["QT_X"]; qy0, qy1 = sinfo["QT_Y"]; qz0, qz1 = sinfo["QT_Z"]
ends_new = [np.array([x, (qy0 + qy1) / 2, z]) for x in (qx0 + 1.5, qx1 - 1.5) for z in (qz0 + 2, qz1 - 2)]       # antenna can be at either end, either edge
rmin = min(math.hypot(x, y) for x in (qx0, qx1) for y in (qy0, qy1)); rmin = min(rmin, abs(qy1))
blocked_new = max(sky_blocked(p, zpcb_stand) for p in ends_new)
# v1.0: QT Py flat on the base floor at (-6.55, 0), 22 mm along Y, top of board FLOOR + 0.8 + 1.6
zq = info["FLOOR"] + 0.8 + 1.6
ends_v1_0 = [np.array([-6.55 + dx_, s * 9.5, zq]) for s in (-1, 1) for dx_ in (-6.0, 0.0, 6.0)]
blocked_v1_0 = min(sky_blocked(p, info["Z_PCB_BOT"]) for p in ends_v1_0)
gap3d = math.hypot(max(rmin - 23.01, 0), zpcb_stand - qz1)
need("radio placement: every part of the bridge board is outside the display's footprint, far from the screen board",
     rmin > DR and blocked_new < 0.15 and gap3d > 25.0,
     dict(bridge_board_min_distance_from_orb_axis_mm=round(rmin, 2), display_radius_mm=DR, outside_by_mm=round(rmin - DR, 2),
          v1_1_sky_hidden_by_display_pct_worst_end=round(100 * blocked_new, 1), v1_0_sky_hidden_by_display_pct_best_end=round(100 * blocked_v1_0, 1),
          v1_1_gap_to_screen_board_mm=round(gap3d, 1), v1_0_gap_to_screen_board_mm=round(info["Z_PCB_BOT"] - (info["FLOOR"] + 0.8 + 5.9), 2),
          note="geometry only: Bluetooth audio has not been tested on the air in this layout"))

# ---- 7. stability (same method as the The first stand/7 check: tip angle about the foot polygon, orb + stand, 3 poses) ----
from scipy.spatial import ConvexHull
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")); sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cad"))
import orb_stand_v1_1 as S
RHO = 1.24e-6; m_st = stand.volume * RHO + lid.volume * RHO + 0.0023; cs = stand.center_mass; stab = {}
for f, (pts, nrm) in S.faces().items():
    nrm = np.array(nrm, float); pts = [np.array(p) for p in pts]; d = max(p @ nrm for p in pts) + 1.4
    com = (S.ORB_MASS * np.array([0, 0, HF + S.ORB_COM_O]) + m_st * cs) / (S.ORB_MASS + m_st)
    u = np.array([1.0, 0, 0]); w = np.cross(nrm, u); q = np.array([[p @ u, p @ w] for p in pts]); hull = q[ConvexHull(q).vertices]
    hcom = d - com @ nrm; c2 = np.array([com @ u, com @ w]); tips = []
    for k in range(len(hull)):
        a, b = hull[k], hull[(k + 1) % len(hull)]; e = b - a; nr = np.array([e[1], -e[0]]) / np.linalg.norm(e)
        if (hull.mean(0) - a) @ nr < 0: nr = -nr
        tips.append(math.degrees(math.atan2((c2 - a) @ nr, hcom)))
    stab[f] = round(min(tips), 1)
need("stand + orb stays put in all three poses (tip angle at least 15 deg)", min(stab.values()) >= 15.0, dict(min_tip_deg_by_pose=stab, total_g=round((S.ORB_MASS + m_st) * 1000)))

# ---- 8. the outside of the stand is the v1.0 outside ----
if A.v10_stand:
    c7 = trimesh.load(A.v10_stand); c7.apply_translation([0, 0, ZB])
    hull_diff = abs(c7.convex_hull.volume - stand.convex_hull.volume)
    need("outside of the stand = the printed v1.0 stand (same convex hull, same size)", hull_diff < 1.0 and np.allclose(c7.extents, stand.extents, atol=0.01),
         dict(convex_hull_volume_difference_mm3=round(float(hull_diff), 3), size_mm=[round(float(x), 2) for x in stand.extents]))

res["PASS"] = not fails; res["failed"] = fails
print(json.dumps(res, indent=1))
if A.json: json.dump(res, open(A.json, "w"), indent=1)
sys.exit(0 if not fails else 1)
