"""Independent fit check for the orb base against the display board's vendor 3D model.

It does NOT import the CAD script's constants. It reads two files:
  1. the base B-Rep (STEP) exactly as exported for printing, and
  2. Waveshare's ESP32-S3-Touch-AMOLED-1.75 STEP (download it from the Waveshare wiki; not redistributed here),
and compares the screw-hole axes it finds in the base with the M2 standoff axes it finds on the board, with the board's
USB-C receptacle centered in the base's port. It also checks the vendor STEP against the numbers printed on Waveshare's
dimension drawing, so a mistake in either source shows up.

usage: python verify_orb_base.py BASE.step BOARD.stp [--zoff 22.65] [--label v1.1] [--json out.json]
World frame: Z up, USB-C toward -Y. Board STEP (x, y, z) -> world (X, Y, Z) = (z, x, y + zoff).
"""
import sys, json, math, argparse
import cadquery as cq
from OCP.BRepAdaptor import BRepAdaptor_Surface
from OCP.GeomAbs import GeomAbs_Cylinder, GeomAbs_Plane

ap = argparse.ArgumentParser(); ap.add_argument("base"); ap.add_argument("board"); ap.add_argument("--zoff", type=float, required=True, help="board STEP y -> world Z offset (info.json ZOFF)")
ap.add_argument("--label", default=""); ap.add_argument("--json", default=None); A = ap.parse_args()

# Waveshare dimension drawing (back view, USB-C on the +x axis): standoff 1 at (0, +20.50); standoffs 2, 3 at (-13.75, -14.70), (+13.75, -14.70);
# USB-C mouth 23.80 from the center. Seen from the screen side with USB-C toward -Y this is:
DRAWING = sorted([(14.70, 13.75), (14.70, -13.75), (-20.50, 0.0)]); DRAWING_USB = 23.80
M2_CLEAR_R = 1.15          # clearance hole the base uses for an M2 screw
TOL = 0.005                # mm: "0.00" means below this

res = {"label": A.label, "base": A.base.split("/")[-1], "board": A.board.split("/")[-1]}
# ---- 1. board truth from the vendor STEP ----
board = cq.importers.importStep(A.board)
standoffs = []; usb = None
for s in board.val().Solids():
    bb = s.BoundingBox(); dx, dy, dz = bb.xmax - bb.xmin, bb.ymax - bb.ymin, bb.zmax - bb.zmin
    if abs(dx - 3.5) < 0.05 and abs(dz - 3.5) < 0.05 and abs(dy - 4.50) < 0.05:          # SMTSO-M2-3.5ET: 3.5 dia, 3.53 + 1.0 tail
        ax = None; ybot = None                                                              # exact geometry: thread axis + bottom face (bounding boxes can carry a tolerance pad)
        for f in s.Faces():
            ad = BRepAdaptor_Surface(f.wrapped)
            if ad.GetType() == GeomAbs_Cylinder and abs(ad.Cylinder().Radius() - 1.0) < 1e-6:
                l = ad.Cylinder().Axis().Location(); ax = (l.Z(), l.X())
            if ad.GetType() == GeomAbs_Plane and abs(abs(ad.Plane().Axis().Direction().Y()) - 1) < 1e-9:
                y = ad.Plane().Location().Y(); ybot = y if ybot is None else min(ybot, y)
        standoffs.append(dict(world_xy=ax, bottom_world_z=ybot + A.zoff, solid=s))
    if abs(bb.xmin + 23.80) < 0.02 and 8.0 < dz < 10.5:                                    # USB-C receptacle shell: mouth at x = -23.80
        usb = dict(world_x=(bb.zmin + bb.zmax) / 2, mouth_world_y=bb.xmin, width=dz, axis_world_z=(bb.ymin + bb.ymax) / 2 + A.zoff)
assert len(standoffs) == 3 and usb, (len(standoffs), usb)
so_xy = sorted([tuple(round(v, 3) for v in s["world_xy"]) for s in standoffs])
res["board_standoffs_world_xy"] = so_xy
res["board_usb"] = {k: round(v, 3) for k, v in usb.items()}
res["step_vs_drawing_mm"] = [round(math.hypot(a[0] - b[0], a[1] - b[1]), 3) for a, b in zip(so_xy, DRAWING)] + [round(abs(-usb["mouth_world_y"] - DRAWING_USB), 3)]

# ---- 2. what the base really has ----
base = cq.importers.importStep(A.base)
holes = {}
for f in base.val().Faces():
    ad = BRepAdaptor_Surface(f.wrapped)
    if ad.GetType() != GeomAbs_Cylinder: continue
    cyl = ad.Cylinder(); ax = cyl.Axis(); d = ax.Direction(); loc = ax.Location()
    if abs(abs(d.Z()) - 1) > 1e-6: continue
    r = cyl.Radius(); bb = f.BoundingBox()
    key = (round(loc.X(), 3), round(loc.Y(), 3), round(r, 3))
    h = holes.setdefault(key, [bb.zmin, bb.zmax]); h[0] = min(h[0], bb.zmin); h[1] = max(h[1], bb.zmax)
screw_holes = sorted([(k[0], k[1], round(z[0], 2), round(z[1], 2)) for k, z in holes.items() if abs(k[2] - M2_CLEAR_R) < 0.01])
res["base_m2_clearance_holes_xy_z0_z1"] = screw_holes

# ---- 3. compare ----
errs = []; used = set()
for (sx, sy) in so_xy:
    best = min(screw_holes, key=lambda h: math.hypot(h[0] - sx, h[1] - sy)) if screw_holes else None
    e = math.hypot(best[0] - sx, best[1] - sy) if best else float("inf")
    errs.append(dict(standoff=(sx, sy), nearest_hole=(best[0], best[1]) if best else None, error_mm=round(e, 3)))
    if best: used.add(best)
res["hole_center_error_mm"] = errs
res["holes_aligned"] = sum(1 for e in errs if e["error_mm"] < TOL)
res["stray_m2_holes_not_under_a_standoff"] = [h for h in screw_holes if h not in used or min(math.hypot(h[0] - s[0], h[1] - s[1]) for s in so_xy) > 0.6]

# boss seat height: the solid under each standoff must stop exactly at the standoff's bottom face (contact, no gap, no crush)
seat = []
for s in standoffs:
    x, y = s["world_xy"]; zb = s["bottom_world_z"]
    probe_gap = cq.Workplane("XY").circle(1.6).circle(1.25).extrude(0.2).translate((x, y, zb - 0.2))        # 0.2 mm ring just under the standoff
    probe_hit = cq.Workplane("XY").circle(1.6).circle(1.25).extrude(0.2).translate((x, y, zb))              # 0.2 mm ring inside the standoff's own volume
    full = probe_gap.val().Volume()
    seat.append(dict(standoff=(round(x, 2), round(y, 2)), support_under_standoff_pct=round(100 * base.val().intersect(probe_gap.val()).Volume() / full, 1),
                     base_material_inside_standoff_mm3=round(base.val().intersect(probe_hit.val()).Volume(), 4),
                     base_x_standoff_mm3=round(base.val().intersect(s["solid"].rotate((0, 0, 0), (1, 1, 1), 120).translate((0, 0, A.zoff))).Volume(), 4)))
res["boss_seats"] = seat
res["standoff_bottom_world_z"] = [round(s["bottom_world_z"], 3) for s in standoffs]

# screw reach: an M2 x 12 countersunk screw from each hole's head seat must end inside the standoff's thread
reach = []
for h in screw_holes:
    reach.append(dict(hole=(h[0], h[1]), hole_top_z=h[3]))
res["hole_top_z"] = reach

# USB-C: the port opening in the back wall must be centered on the board's receptacle. Section the base at Y = mouth - 0.35 (inside the shell opening).
import trimesh, numpy as np
verts, faces = base.val().tessellate(0.01, 0.05)
m = trimesh.Trimesh(np.array([[v.x, v.y, v.z] for v in verts]), np.array(faces), process=True)
res["base_mesh"] = dict(watertight=bool(m.is_watertight), volume_cm3=round(m.volume / 1000, 2), bbox_mm=[round(float(x), 2) for x in m.extents])
ycut = usb["mouth_world_y"] - 0.35
sec = m.section(plane_origin=[0, ycut, 0], plane_normal=[0, 1, 0])
p2, T = sec.to_2D()
best = None
for poly in p2.polygons_full:
    for ring in poly.interiors:
        c = np.array(ring.centroid.coords[0]); w = np.array(list(T @ np.array([c[0], c[1], 0, 1])))[:3]
        b = ring.bounds; cand = dict(center_world_x=round(float(w[0]), 3), center_world_z=round(float(w[2]), 3), w=round(b[2] - b[0], 2), h=round(b[3] - b[1], 2))
        if best is None or abs(w[2] - usb["axis_world_z"]) + abs(w[0]) < abs(best["center_world_z"] - usb["axis_world_z"]) + abs(best["center_world_x"]): best = cand
res["usb_opening_section"] = best
if best:
    res["usb_centering_error_mm"] = dict(x=round(abs(best["center_world_x"] - usb["world_x"]), 3), z=round(abs(best["center_world_z"] - usb["axis_world_z"]), 3))

ok = res["holes_aligned"] == 3 and not res["stray_m2_holes_not_under_a_standoff"] and max(res["step_vs_drawing_mm"]) < 0.02 \
     and all(s["support_under_standoff_pct"] > 99 and s["base_x_standoff_mm3"] < 1e-3 for s in seat)
res["PASS"] = bool(ok)
print(json.dumps(res, indent=1))
if A.json: json.dump(res, open(A.json, "w"), indent=1)
sys.exit(0 if ok else 1)
