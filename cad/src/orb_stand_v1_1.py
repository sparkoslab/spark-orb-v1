"""Glass orb stand v1.1 (2026-12-30). CadQuery, parametric, prints in PLA with no supports, flat bottom down.

Outside: the same solid rounded block as the v1.0 stand (84 x 84 x 65.6 mm, three resting faces: upright / 45 deg / on its side).
v1.1 changes, all hidden inside or underneath:
  1. LOCK: one M2x12 countersunk screw comes up through the middle of the cup floor into a pilot hole in the orb base.
     The first stand held the orb by gravity alone (0.35 mm slop, center of mass above the rim): on its side the orb slid out.
     v1.0 added 0.12 mm crush ribs: still no real hold. A screw does not depend on how tight a printer prints.
  2. GRIP: the six bore ribs are pointed and stand 0.20 mm into the orb's band (v1.0: flat, 0.12 mm), so the orb pushes in snug and centered.
  3. BRIDGE BAY: the Bluetooth bridge board (Adafruit QT Py ESP32 Pico, 22.0 x 17.9 x 5.9 mm) stands on edge in a slot under the stand,
     30 mm off the orb's axis, so no part of it is under the 53 mm display or its circuit board (in the v1.0 orb it lay flat 3 mm under that board).
     Its 3-wire lead drops from the orb through a duct in the cup floor. A flush lid with two M2x12 screws closes the bay.

Frame: cup floor (orb feet) at Z 0, orb flat bottom at HF, orb axis = Z, +Y = front (goes down when tilted), USB-C port toward -X.
The orb sits turned -90 deg about Z relative to the base script's frame: base (x, y) -> stand (y, -x)."""
import os, math, json
import numpy as np
import cadquery as cq
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out_v1_1"); os.makedirs(OUT, exist_ok=True)
P = json.loads(os.environ.get("STAND_PARAMS", "{}"))
# ---- the orb, from the base script's info.json (orb frame) ----
HF = 1.4                                       # 2.0 mm rubber feet in 0.6 mm pockets
ZC_O = 23.748571428571424; R_SKIN = 31.05; R_BAND = 30.99; Z_SEAM_O = 21.82; Z_FACE_O = 25.82
ORB_MASS = 0.179; ORB_COM_O = 30.4; Z_USB_O = 17.35; BOOT_W, BOOT_H = 12.36, 6.5
G_SPH, G_BAND = 0.40, 0.35
R_IN = R_SKIN + G_SPH; R_BORE = R_BAND + G_BAND
ZC = HF + ZC_O
H = 42.0; Z_TOP = HF + 26.2; ZB = -38.0; C45 = 25.0; R_V = 6.0; R_E = 3.0          # v1.0 outside, unchanged
FOOT_R, FOOT_D, FOOT_IN, FOOT_IN_LOW = 3.3, 0.6, 6.0, 4.5
TUN_W, TUN_H = BOOT_W + 0.6, BOOT_H + 1.2
N_RIB = 8; RIB_INT = P.get("rib_int", 0.20); RIB_W = 1.6                           # 8 positions, 2 skipped at the USB tunnel -> 6 ribs
# ---- v1.1: lock screw (M2 x 12 countersunk, head down) ----
SCREW_L = 12.0; LOCK_ENGAGE = 5.0                                                    # thread length inside the orb base (its pilot is 6.5 deep)
Z_LOCK_HEAD = HF + LOCK_ENGAGE - SCREW_L                                             # -5.6: flat of the screw head
LOCK_CBORE_R = 2.75                                                                  # driver access from the bottom face (head is 3.8 across)
# ---- v1.1: bridge bay (all in the bottom face) ----
QT_L, QT_W, QT_T = 22.0, 17.9, 5.9                                                   # Adafruit 5395 (product page): 22.0 x 17.9 x 5.9 mm
LID_T = 2.0; SLOT_X = (-22.5, 14.5); SLOT_Y = (-36.6, -30.0)                         # board stands on its long edge: 6.6 wide slot (0.35 per side)
SLOT_Z1 = ZB + LID_T + 0.3 + QT_W + 0.4                                              # roof 0.4 over the board
QT_X = (-22.0, 0.0)                                                                  # board; connector end at x = 0, plug + wires go right then forward into the bay
BAY_X = (-11.0, 6.0); BAY_Y = (-30.0, -5.5); BAY_Z1 = ZB + 12.0                      # spare lead (about 110 mm of a 200 mm cable) coils here
DUCT_C = (-6.5, -9.5); DUCT_R = 4.0                                                  # under the base's cable slot: base (9.5, -6.5) -> stand (-6.5, -9.5)
LID_RECTS = [(-30.8, -38.8, 23.0, -27.8), (-13.2, -38.8, 8.2, -4.0)]                 # T-shaped lid = two rectangles (x0, y0, x1, y1); the bar's two ends carry the screws
# (each screw ear is a 6 mm flat between three walls: a short bridge when printed bottom-down; everywhere else the bevel runs straight into a cavity)
LID_SCREWS = [(17.6, -33.3), (-25.6, -33.3)]; LID_CLR = 0.15
DISPLAY_R = 26.5                                                                     # display module radius (vendor STEP: 53.0 mm glass)


def faces():
    a = np.array([0, H - C45, ZB]); b = np.array([0, H, ZB + C45]); u = (b - a) / np.linalg.norm(b - a)
    L = np.linalg.norm(b - a)
    return {"0": ([(x, y, ZB) for x in (-H + FOOT_IN, H - FOOT_IN) for y in (-H + FOOT_IN, H - C45 - FOOT_IN_LOW)], (0, 0, -1)),
            "90": ([(x, H, z) for x in (-H + FOOT_IN, H - FOOT_IN) for z in (ZB + C45 + FOOT_IN_LOW, Z_TOP - FOOT_IN)], (0, 1, 0)),
            "45": ([tuple(a + u * s + np.array([x, 0, 0])) for x in (-H + FOOT_IN, H - FOOT_IN) for s in (FOOT_IN_LOW, L - FOOT_IN_LOW)],
                   (0, math.sqrt(.5), -math.sqrt(.5)))}


def lid_solid(clr, t=LID_T):
    """Lid / lid recess: 45 deg bevel all round (big face on the outside). clr shrinks the outline for the lid itself.
    The recess is cut 0.3 deeper than the lid is thick, so the lid seats on its bevel and never bottoms out.
    Built as two bevelled rectangles (a bevel swept round an inside corner in one go meshes with a crack)."""
    out = None
    for (x0, y0, x1, y1) in LID_RECTS:
        r = cq.Workplane("XY").rect(x1 - x0 - 2 * clr, y1 - y0 - 2 * clr).extrude(t, taper=45).translate(((x0 + x1) / 2, (y0 + y1) / 2, ZB))
        out = r if out is None else out.union(r)
    return out


def build():
    prof = [(-H, ZB), (H - C45, ZB), (H, ZB + C45), (H, Z_TOP), (-H, Z_TOP)]
    b = cq.Workplane("YZ").polyline(prof).close().extrude(H, both=True)
    b = b.edges("|Z").fillet(R_V)
    b = b.edges("not |Z").fillet(R_E)
    cav = cq.Workplane("XY").sphere(R_IN).translate((0, 0, ZC))
    cav = cav.union(cq.Workplane("XY").circle(R_BORE).extrude(40).translate((0, 0, HF + Z_SEAM_O - 1.0)))
    cav = cav.union(cq.Workplane("XY").circle(20.8).extrude(6).translate((0, 0, 0)))
    cav = cav.union(cq.Workplane("XY").circle(R_BORE).workplane(offset=1.2).circle(R_BORE + 1.2).loft().translate((0, 0, Z_TOP - 1.2)))  # soft mouth
    cav = cav.intersect(cq.Workplane("XY").box(300, 300, 200, centered=(True, True, False)))
    b = b.cut(cav)
    # grip ribs: pointed (triangular) so they give instead of jamming; tip RIB_INT inside the orb's 30.99 band
    r_in = R_BAND - RIB_INT; z0 = HF + Z_SEAM_O - 0.6; z1 = Z_TOP - 1.2; n = 0
    for i in range(N_RIB):
        a = 360.0 * (i + 0.5) / N_RIB
        if abs(((a - 180) + 180) % 360 - 180) < 25: continue          # keep clear of the USB tunnel side (-X)
        rib = cq.Workplane("XY").polyline([(r_in, 0), (R_BORE + 0.6, RIB_W / 2), (R_BORE + 0.6, -RIB_W / 2)]).close().extrude(z1 - z0).translate((0, 0, z0))
        b = b.union(rib.rotate((0, 0, 0), (0, 0, 1), a)); n += 1
    lead = cq.Workplane("XY").circle(r_in).workplane(offset=1.4).circle(R_BORE + 0.05).loft().translate((0, 0, z1 - 1.4))
    b = b.cut(lead)
    # USB tunnel to the left face, chamfered mouth
    zt = HF + Z_USB_O + 0.3
    tun = cq.Workplane("YZ").rect(TUN_W, TUN_H).extrude(H + 2).translate((-H - 1, 0, zt))
    mouth = cq.Workplane("YZ").rect(TUN_W + 4, TUN_H + 4).workplane(offset=2.0).rect(TUN_W, TUN_H).loft().translate((-H - 0.01, 0, zt))
    b = b.cut(tun).cut(mouth)
    for f, (pts, nrm) in faces().items():
        for p in pts:
            c = cq.Workplane("XY").circle(FOOT_R).extrude(FOOT_D + 0.01)
            if f == "0": c = c.translate((p[0], p[1], p[2] - 0.01))
            elif f == "90": c = c.rotate((0, 0, 0), (1, 0, 0), 90).translate((p[0], p[1] + 0.01, p[2]))
            else: c = c.rotate((0, 0, 0), (1, 0, 0), 45).translate((p[0], p[1] + 0.007, p[2] - 0.007))
            b = b.cut(c)
    # ---- v1.1: lock screw ----
    b = b.cut(cq.Workplane("XY").circle(1.15).extrude(0.02 - Z_LOCK_HEAD).translate((0, 0, Z_LOCK_HEAD)))                       # clearance to the cup floor
    b = b.cut(cq.Workplane("XY").circle(2.1).workplane(offset=2.1).circle(0.001).loft().translate((0, 0, Z_LOCK_HEAD - 0.01)))  # countersink
    b = b.cut(cq.Workplane("XY").circle(LOCK_CBORE_R).extrude(Z_LOCK_HEAD - ZB + 0.01).translate((0, 0, ZB - 0.01)))            # driver access
    # ---- v1.1: bridge bay ----
    def box(xr, yr, z0_, z1_): return cq.Workplane("XY").box(xr[1] - xr[0], yr[1] - yr[0], z1_ - z0_, centered=False).translate((xr[0], yr[0], z0_))
    b = b.cut(box(SLOT_X, SLOT_Y, ZB - 0.01, SLOT_Z1))
    b = b.cut(box(BAY_X, BAY_Y, ZB - 0.01, BAY_Z1))
    b = b.cut(cq.Workplane("XY").circle(DUCT_R).extrude(0.02 - BAY_Z1 + 0.1).translate((DUCT_C[0], DUCT_C[1], BAY_Z1 - 0.1)))
    b = b.cut(cq.Workplane("XY").circle(DUCT_R).workplane(offset=1.0).circle(DUCT_R + 1.0).loft().translate((DUCT_C[0], DUCT_C[1], -1.0 + 0.01)))   # funnel at the cup floor
    b = b.cut(lid_solid(0, LID_T + 0.3))
    for (x, y) in LID_SCREWS:
        b = b.cut(cq.Workplane("XY").circle(0.85).extrude(SCREW_L - LID_T + 1.0).translate((x, y, ZB + LID_T - 0.01)))            # 1.7 mm pilots, screw goes 10 mm in
    lid = lid_solid(LID_CLR)
    for (x, y) in LID_SCREWS:
        lid = lid.cut(cq.Workplane("XY").circle(1.15).extrude(LID_T + 1).translate((x, y, ZB - 0.5)))
        lid = lid.cut(cq.Workplane("XY").circle(2.1).workplane(offset=2.1).circle(0.001).loft().translate((x, y, ZB - 0.01)))
    lid = lid.cut(cq.Workplane("XY").circle(4.0).extrude(0.8).translate((8.2, -16.0, ZB - 0.01)))                                   # fingernail notch on the lid edge
    # ---- models for checks / pictures ----
    qt = box(QT_X, (SLOT_Y[0] + 0.35, SLOT_Y[1] - 0.35), ZB + LID_T + 0.3, ZB + LID_T + 0.3 + QT_W)
    def csk(x, y, zhead, L):   # M2 countersunk screw, head down at zhead, pointing +Z
        return cq.Workplane("XY").circle(1.9).workplane(offset=0.9).circle(1.0).loft().translate((x, y, zhead)).union(cq.Workplane("XY").circle(1.0).extrude(L - 0.9).translate((x, y, zhead + 0.9)))
    lock = csk(0, 0, Z_LOCK_HEAD, SCREW_L)
    lids = None
    for (x, y) in LID_SCREWS:
        s_ = csk(x, y, ZB, SCREW_L); lids = s_ if lids is None else lids.union(s_)
    info = dict(size_mm=[2 * H, 2 * H, Z_TOP - ZB], ribs=n, rib_interference_mm=RIB_INT, Z_LOCK_HEAD=Z_LOCK_HEAD, lock_engage_mm=LOCK_ENGAGE, lock_cbore_depth_mm=round(Z_LOCK_HEAD - ZB, 2),
                HF=HF, ZB=ZB, Z_TOP=Z_TOP, DUCT_C=DUCT_C, DUCT_R=DUCT_R, QT_X=QT_X, QT_Y=(SLOT_Y[0] + 0.35, SLOT_Y[1] - 0.35), QT_Z=(ZB + LID_T + 0.3, ZB + LID_T + 0.3 + QT_W),
                LID_SCREWS=LID_SCREWS, DISPLAY_R=DISPLAY_R, cm3=round(b.val().Volume() / 1000, 1), lid_cm3=round(lid.val().Volume() / 1000, 2))
    return dict(stand=b, lid=lid, qt=qt, lock_screw=lock, lid_screws=lids), info


if __name__ == "__main__":
    parts, info = build()
    s = parts["stand"]; lid = parts["lid"]
    cq.exporters.export(s, os.path.join(OUT, "orb_stand_v1_1.step"))
    cq.exporters.export(s, os.path.join(OUT, "stand_asm.stl"), tolerance=0.02, angularTolerance=0.1)                      # in the assembly frame (for checks)
    cq.exporters.export(s.translate((0, 0, -ZB)), os.path.join(OUT, "orb_stand_v1_1.stl"), tolerance=0.02, angularTolerance=0.1)   # print: flat bottom on the bed
    cq.exporters.export(lid, os.path.join(OUT, "orb_stand_lid_v1_1.step"))
    cq.exporters.export(lid, os.path.join(OUT, "lid_asm.stl"), tolerance=0.01, angularTolerance=0.1)
    cq.exporters.export(lid.translate((0, 0, -ZB)), os.path.join(OUT, "orb_stand_lid_v1_1.stl"), tolerance=0.01, angularTolerance=0.1)   # print: big face down
    import trimesh                                   # OpenCascade leaves one zero-area triangle at each of two fillet corners: drop them so every STL is watertight
    for fn in ("stand_asm.stl", "orb_stand_v1_1.stl", "lid_asm.stl", "orb_stand_lid_v1_1.stl"):
        m = trimesh.load(os.path.join(OUT, fn)); m.update_faces(m.nondegenerate_faces()); m.remove_unreferenced_vertices(); m.merge_vertices()
        assert m.is_watertight, fn
        m.export(os.path.join(OUT, fn))
    for n in ("qt", "lock_screw", "lid_screws"):
        cq.exporters.export(parts[n], os.path.join(OUT, f"{n}_asm.stl"), tolerance=0.02, angularTolerance=0.1)
    json.dump(info, open(os.path.join(OUT, "stand_info.json"), "w"), indent=1); print(json.dumps(info))
