"""Glass orb base v1.1 (2026-12-30). CadQuery, parametric, prints in PLA with no supports.

v1.1 = the as-printed v1.0 base with three fixes:
  1. the three M2 screw bosses sit under the display board's real standoffs (v1.0 had their X and Y swapped: one hole 1.3 mm off, two far off),
  2. the Bluetooth bridge board no longer lives in the base under the screen board; it moves to the stand (see orb_stand_v1_1.py),
     and its 3-wire lead leaves through a slot in the floor,
  3. a center pilot hole takes the stand's lock screw.

World frame: Z up, desk at z=0 (base underside), orb axis = Z axis, USB-C faces -Y (the back).
Waveshare STEP frame -> world: (x, y, z)_step -> (Y, Z, X)_world (rotation 120 deg about (1,1,1)), then +ZOFF in Z.

Parts (no glue): base (PLA), bezel ring (PLA, 3 sizes, one used), 60 mm K9 glass dome, Waveshare ESP32-S3-Touch-AMOLED-1.75,
3x M2x12 countersunk screws (base -> the board's own M2 standoffs), 3 rubber feet.
"""
import math, os, json, sys
import cadquery as cq

HERE = os.path.dirname(os.path.abspath(__file__))
DOME_MM = float(os.environ.get("ORB_DOME", "60"))
VTAG = "v1_1"   # v1.1: v1.0 + the three board screw bosses moved to the real standoff positions, Bluetooth bridge moved out of the base into the stand, lock-screw pilot, cable exit
OUT = os.path.join(HERE, "out_" + VTAG); os.makedirs(OUT, exist_ok=True)
STEP = os.environ.get("ORB_BOARD_STEP", os.path.join(HERE, "..", "vendor", "ESP32-S3-Touch-AMOLED-1_75.stp"))

# ---------------- primary-source numbers ----------------
if DOME_MM == 80:
    DOME_D = 80.0; DOME_H = 38.0          # LONGWIN 80 mm dome: 80 x 38, 307 g (listing)
elif DOME_MM == 100:
    DOME_D = 100.0; DOME_H = 50.0         # LONGWIN LS100HB0: 100 x 50, 586 g (listing; one reviewer measured 96 mm)
else:
    DOME_D = 60.0; DOME_H = 28.0
R_DOME = ((DOME_D / 2) ** 2 + DOME_H ** 2) / (2 * DOME_H)   # 30.07 / 40.05
ZC_OFF = -(R_DOME - DOME_H)   # -2.07: a 60 x 28 cap is slightly LESS than a hemisphere; the sphere center is 2.07 mm BELOW the flat face (v1 had the sign wrong)
# Waveshare STEP (measured): PCB top y=-2.93, bottom y=-4.13, r 23.01; glass r 24.52, top y=+2.77; USB mouth x=-23.8, axis y=-5.30,
# shell 9.58 wide x 4.16 tall; header socket bottom y=-9.93 at z 17.48..19.88; SMT M2 standoffs (3.53 tall) at step (x,z)=(+-13.75,14.7),(0,-20.5).
PCB_R = 23.01; GLASS_R = 24.52; GLASS_TOP_ABOVE_PCB = 5.70; PCB_T = 1.20
SO_H = 3.50                     # SMTSO-M2-3.5ET standoff height under the PCB (exact bottom face in the vendor STEP; v1.0 had 3.53)
SO_XY = [(14.7, 13.75), (14.7, -13.75), (-20.5, 0.0)]   # world (X, Y) of the three M2 standoffs. v1.0 had X and Y swapped here: (13.75, 14.7), (-13.75, 14.7), (0, -20.5).
# Source: Waveshare STEP SMTSO-M2-3_5ET solids at step (x, z) = (13.75, 14.70), (-13.75, 14.70), (0, -20.50) -> world (X, Y) = (step z, step x);
# and the Waveshare dimension drawing (20.50 / 14.70 / 13.75, USB-C 23.80 on the axis at 90 deg to the single standoff). verify/verify_orb_base.py re-derives both.
USB_MOUTH_Y = -23.8; USB_AXIS_BELOW_PCB_TOP = 2.37; USB_SHELL_W = 9.58; USB_SHELL_H = 4.16
HEADER_X = (17.48, 19.88); HEADER_Y = (-10.43, 10.42); HEADER_BELOW_PCB_TOP = 7.0   # socket bottom 7.0 below PCB top
MIC_XY = [(11.7, -17.5), (-10.9, -17.5)]  # MEMS mics, underside, 4 x 4.3 mm, 1.0 tall
# USB Type-C plug: overmold recommended max 12.35 x 6.5 (USB-IF Type-C spec), shell 8.34 x 2.56, exposed shell >= 6.5
PLUG_W = float(os.environ.get("ORB_BOOT_W", "12.35")); PLUG_H = float(os.environ.get("ORB_BOOT_H", "6.5")); PLUG_L = 24.0   # caliper readings of the real boot go in ORB_BOOT_W/H (default = USB-IF max)
SHELL_W, SHELL_H, SHELL_L = 8.34, 2.56, 6.65; CABLE_D = 4.0

# ---------------- stack (world Z) ----------------
DOME_MEASURED = 60.0
BEZEL_WALL = 0.84; BEZEL_CLR = 0.15; BEZEL_H = 4.0; BEZEL_SKIRT = 4.0; BEZEL_LIP_INTERF = 0.10   # wall = 2 perimeters
BEZEL_DOMES = (59.4, 60.0, 60.6)                 # one bezel per dome size on the plate; the one that locks with no play is used
TUCK = -(BEZEL_CLR + BEZEL_WALL)              # base top radius = nominal bezel outer = 30 + 0.15 + 0.84 = 30.99
FLAT_R_TARGET = float(os.environ.get("ORB_FLAT_R", "20.0"))           # radius of the flat bottom (40 mm flat): screw-head pockets stay on the flat edge, no tangent booleans
R_SKIN = DOME_MEASURED / 2 - TUCK + (R_DOME - DOME_D / 2) * 0   # printed sphere radius: the clamp below keeps r <= face radius - TUCK
_ZREB_OFF = (R_DOME - DOME_H) + BEZEL_SKIRT     # seam height below the sphere center... (face is 2.07 above the center; seam 4 mm under the face)
R_SKIN = math.sqrt((DOME_MEASURED / 2 - TUCK) ** 2 + (BEZEL_SKIRT - (R_DOME - DOME_H)) ** 2)   # 31.06: concentric sphere that passes through the bezel outer (30.99) at the seam
R_CLAMP = DOME_MEASURED / 2 - TUCK + 1.0   # no clamp needed: the base sphere never exceeds the bezel outer
_ZC = math.sqrt(R_SKIN ** 2 - FLAT_R_TARGET ** 2)   # sphere center height above the desk for the chosen flat
FLOOR = round(_ZC + (R_DOME - DOME_H) - 16.93, 2)   # cavity floor top above the flat bottom (solid below: low center of mass)
Z_SO = FLOOR + 6.13                          # boss tops = standoff bottoms. v1.0: FLOOR + 6.1 with SO_H 3.53; the PCB plane (Z_SO + SO_H) is unchanged
Z_PCB_BOT = Z_SO + SO_H                      # 12.03
Z_PCB_TOP = Z_PCB_BOT + PCB_T                # 13.23
ZOFF = Z_PCB_TOP + 2.93                      # STEP y -> world Z
Z_GLASS_TOP = Z_PCB_TOP + GLASS_TOP_ABOVE_PCB   # 18.93
PAD_T = 0.5; PAD_SQUEEZE = 0.1                 # optical coupling pad: LAIMES super-clear silicone sheet 0.5 mm, cut to a 48 mm disc, squeezed 0.1 by the lip
Z_SEAT = Z_GLASS_TOP + PAD_T - PAD_SQUEEZE     # rigid seat plane = dome face height with the pad compressed
SPRING_LIFT = 0.0; SPRING_PRELOAD = 0.0; LIP_INTERF = 0.15
# collar set: each collar grips domes from D-0.3 to D (lip wedge 0..0.15 mm radial), so the five tile 59.1..60.6 mm = +-0.75 on a 60 mm dome,
# 1.5x the worst published K9 dome tolerance (+-0.5) and 3x a typical one (+-0.2). Calipers on arrival pick the one to fit.
COLLAR_DOME_DIAS = (59.4, 59.7, 60.0, 60.3, 60.6)
Z_FACE = Z_SEAT + SPRING_PRELOAD             # dome flat face, nominal locked
ZC = Z_FACE + ZC_OFF                          # dome sphere center
R_OUT = DOME_D / 2                             # v5: the base IS the lower half of the same sphere; top edge meets the glass face edge
BORE_LO = 23.4; BORE_HI = 24.8; Z_BORE_STEP = Z_PCB_TOP + 2.8   # glass bottom is 2.9 above PCB top
R_LOCK = 27.4; Z_LOCK_BOT = Z_SEAT - 4.4   # collar seam sits 0.7 mm above the USB pocket top
R_FOOT = R_OUT; FOOT_CH = 0.0
Z_LIP_TOP = Z_FACE + 7.7
Z_USB_AXIS = Z_PCB_TOP - USB_AXIS_BELOW_PCB_TOP
POCKET_FLOOR_Y = USB_MOUTH_Y - 0.7
LUG_H = 2.2; CH_H = 2.4; SLOT_ANG = 16.0; LUG_ANG = 14.0; TWIST = 25.0
SLOTS = [90.0, 210.0, 330.0]
LOCK_ENTRY, LOCK_ANG = 145.0, 170.0
LOCK_R0, LOCK_R1 = 25.1, 27.1
SCREW_R = 26.1
SPRINGS = [42.0, 189.0, 282.0]  # center angles of the three leaf springs on the seat
SPRING_SPAN = 22.0
FOOT_ANGLES = (10.0, 130.0, 250.0)   # v1.0: 90/210/330. Moved off the new screw-head slots, the cable slot, and (in the stand) the cable duct
# v1.1: the Bluetooth bridge (QT Py) lives in the STAND, outside the display's footprint. Its 3-wire lead leaves the base through this slot.
EXIT_C = (9.5, -6.5); EXIT_W, EXIT_H = 6.4, 3.6      # JST SH 4-pin plug is 5.0 x 2.9: 0.7 / 0.35 clearance per side
LOCK_PILOT_R, LOCK_PILOT_DEPTH = 0.85, 6.5            # center pilot for the stand's M2 lock screw (same 1.7 mm self-tap size v1.0 used)


def _r_sphere(z): return math.sqrt(max(R_SKIN ** 2 - (ZC - z) ** 2, 0.0))
Z45 = ZC - R_SKIN * math.sin(math.radians(45.0))     # below this height the sphere is steeper than 45 deg: continue it as a 45 deg cone (printable, no supports)
R45 = _r_sphere(Z45) if Z45 > 0 else None
def r_off(z):
    r = _r_sphere(z)
    if R45 is not None and z < Z45: r = max(r, R45 - (Z45 - z))
    return min(r, R_CLAMP)   # true sphere, clamped to the glass face radius - TUCK (deviation <= 0.07 mm over a 4 mm band)
def r_dome(z): return math.sqrt(R_DOME ** 2 - (ZC - z) ** 2)
Z_M = 0.0
FLAT_R = r_off(0.0)                              # radius of the flat bottom (the sphere cut at the desk)


def revolve(pts):
    q = [pts[0]]
    for p in pts[1:]:
        if abs(p[0] - q[-1][0]) > 1e-6 or abs(p[1] - q[-1][1]) > 1e-6: q.append(p)
    if abs(q[0][0] - q[-1][0]) < 1e-6 and abs(q[0][1] - q[-1][1]) < 1e-6: q.pop()
    return cq.Workplane("XZ").polyline(q).close().revolve(360, (0, 0, 0), (0, 1, 0))


def sector(r0, r1, a0, a1, z0, z1, n=24):
    """Annular sector r0..r1, angles a0..a1 (deg, CCW from +X), z0..z1."""
    pts = [(r0 * math.cos(math.radians(a0 + (a1 - a0) * i / n)), r0 * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
    pts += [(r1 * math.cos(math.radians(a1 - (a1 - a0) * i / n)), r1 * math.sin(math.radians(a1 - (a1 - a0) * i / n))) for i in range(n + 1)]
    return cq.Workplane("XY").workplane(offset=z0).polyline(pts).close().extrude(z1 - z0)


def rbox(w, h, L, r):
    """Rounded-rectangle prism along +Y: width w (X), height h (Z), length L (Y), corner radius r; starts at y=0."""
    return cq.Workplane("XZ").rect(w, h).extrude(-L).edges("|Y").fillet(r)


def build():
    # ---------- base cup ----------
    ZREB = Z_SEAT - BEZEL_SKIRT
    RO_NOM = DOME_MEASURED / 2 + BEZEL_CLR + BEZEL_WALL   # 30.99 nominal bezel outer = base radius at the seam
    R_REB = RO_NOM - BEZEL_WALL - 0.45             # rebate radius: bezel skirt (0.84 + 0.45 lug root) sits in it, outer flush with the sphere
    zs = [ZREB * i / 60 for i in range(61)]
    pts = [(0, 0)] + [(r_off(z), z) for z in zs] + [(R_REB, ZREB), (R_REB, Z_SEAT), (BORE_HI, Z_SEAT), (BORE_HI, Z_BORE_STEP), (BORE_LO, Z_BORE_STEP), (BORE_LO, FLOOR), (0, FLOOR)]
    base = revolve(pts)
    # perimeter wire groove + header relief in the floor
    base = base.cut(cq.Workplane("XY").circle(23.0).circle(21.0).extrude(1.1).translate((0, 0, FLOOR - 1.0)))   # true annulus: a 0..360 sector left a zero-thickness seam face (slicer "floating regions")
    # floor relief for the bent pins + Dupont housings: X 3.4 .. the r 22.9 arc, |Y| <= 11, 1.4 deep (polygon, no boolean intersect)
    xa = math.sqrt(20.8 ** 2 - 11.0 ** 2); a0 = math.degrees(math.atan2(11.0, xa))   # arc at r 20.8: stays clear of the r 21..23 wire groove (overlapping cuts broke the boolean)
    rp = [(3.4, -11.0), (xa, -11.0)] + [(20.8 * math.cos(math.radians(-a0 + 2 * a0 * i / 12)), 20.8 * math.sin(math.radians(-a0 + 2 * a0 * i / 12))) for i in range(1, 12)] + [(xa, 11.0), (3.4, 11.0)]
    relief = cq.Workplane("XY").workplane(offset=FLOOR - 1.4).polyline(rp).close().extrude(1.5)
    base = base.cut(relief)
    # v2: no collar, no bayonet, no lock. The dome sits on the silicone pad + the 1.6 mm top ring (friction holds it; see plan 13).
    sx, sy = 0.0, 0.0
    # USB-C pocket (overmold max 12.35 x 6.5 + 0.4) and shell opening
    pocket = rbox(PLUG_W + 0.4, PLUG_H + 0.4, 20.0, 3.0).mirror("XZ").translate((0, POCKET_FLOOR_Y, Z_USB_AXIS))   # outward (-Y) through the 3 mm wall: 2 mm recess
    opening = rbox(SHELL_W + 1.0, SHELL_H + 1.0, 3.0, 1.3).mirror("XZ").translate((0, POCKET_FLOOR_Y + 2.9, Z_USB_AXIS))
    # receptacle recess: the S3's USB-C shell (9.58 x 4.16) sticks 0.39 mm past the PCB edge into the pocket-floor slab
    recess = cq.Workplane("XY").box(USB_SHELL_W + 0.4, 4.0, USB_SHELL_H + 0.4, centered=(True, False, True)).translate((0, USB_MOUTH_Y - 0.1, Z_USB_AXIS))
    base = base.cut(pocket).cut(opening).cut(recess)
    # spot-face: a flat facet perpendicular to the port axis so the plug boot passes through a plane with an even reveal
    FACET_M = 1.2                                   # flat margin around the boot opening
    FW, FH = PLUG_W + 0.4 + 2 * FACET_M, PLUG_H + 0.4 + 2 * FACET_M
    corners = [(sx_, Z_USB_AXIS + sz_) for sx_ in (-FW / 2, FW / 2) for sz_ in (-FH / 2, FH / 2)]
    FACET_Y = -(min(math.sqrt(max(r_off(z_) ** 2 - x_ ** 2, 0.0)) for x_, z_ in corners) - 0.45)   # 0.45 mm inside the shallowest corner
    facet = rbox(FW, FH, 20.0, 3.0 + FACET_M).mirror("XZ").translate((0, FACET_Y, Z_USB_AXIS))
    base = base.cut(facet)
    # mic vents: two 5 x 1.2 slots through the back wall either side of the port
    # mic ducts: a cup over each MEMS mic (sealed to the PCB underside by a 0.3 mm crush rib), a 2 x 3 mm channel down inside the wall,
    # a 3 x 1.2 exit slot low on the back curve. The mics then hear outside air, not the cavity.
    # Each cup also encloses the board parts that sit hard against the mic (from the STEP audit): right mic = the 3.5 x 3.5 x 4.5 solid at
    # (14.7, -13.75) whose bottom is 3.5 below the PCB (0.25 mm from the mic can); left mic = passives at x -7.9..-7.3, y -16.6..-15.4.
    MIC_EXTRA = {MIC_XY[0]: [(12.65, -15.8, 16.75, -11.7, Z_PCB_BOT - 3.8),      # 0.3 clearance round the part, floor 0.3 under it
                             (7.3, -18.95, 8.4, -17.25, Z_PCB_BOT - 2.5)],        # passives at x 7.6..8.1 on the tower's inner side
                 MIC_XY[1]: [(-8.15, -16.85, -7.05, -15.1, Z_PCB_BOT - 2.5)]}     # x max -7.05: outer face -6.45 clears the part at -6.36
    for (mx, my) in MIC_XY:
        ang = math.degrees(math.atan2(my, mx)); rr = math.hypot(mx, my)
        extras = MIC_EXTRA[(mx, my)]
        zfloor = min([Z_PCB_BOT - 2.5] + [e[4] for e in extras])          # interior floor
        ztop = Z_PCB_BOT + 0.5
        def shape(grow, z0, z1):
            sh = cq.Workplane("XY").circle(3.1 + grow).extrude(z1 - z0).translate((mx, my, z0))
            for (x0, y0, x1, y1, _zf) in extras:
                sh = sh.union(cq.Workplane("XY").box(x1 - x0 + 2 * grow, y1 - y0 + 2 * grow, z1 - z0, centered=(True, True, False)).translate(((x0 + x1) / 2, (y0 + y1) / 2, z0)))
            return sh
        interior = shape(0.0, zfloor, ztop)
        # the cup is a TOWER from the floor (printable with no support: nothing hangs in the cavity); it fills the wire groove locally
        cup = shape(0.6, FLOOR - 0.01, Z_PCB_BOT + 0.1)                   # 0.6 wall straight up to 0.1 proud of the PCB underside = the crush seal
        # (a separate 0.4 rib on top of the 0.6 wall sliced as a sharp tail in Orca; the plain wall top seals the same)
        bridge_blk = sector(rr, BORE_LO + 0.3, ang - math.degrees(3.7 / rr), ang + math.degrees(3.7 / rr), FLOOR - 0.01, Z_PCB_BOT - 0.3)
        base = base.union(cup).union(bridge_blk)
        base = base.cut(interior)
        # channel: from the cup, a 2 (radial) x 3 (tangential) passage out to r 24.4..26.4 then down inside the wall to the exit
        base = base.cut(sector(rr - 1.0, 26.4, ang - math.degrees(1.5 / rr), ang + math.degrees(1.5 / rr), Z_PCB_BOT - 2.5, Z_PCB_BOT - 1.3))
        base = base.cut(sector(24.4, 26.4, ang - math.degrees(1.5 / 25.4), ang + math.degrees(1.5 / 25.4), 10.0, Z_PCB_BOT - 1.3))
        base = base.cut(sector(24.4, 32.0, ang - math.degrees(1.5 / 25.4), ang + math.degrees(1.5 / 25.4), 10.0, 11.2))       # exit slot
    # the left tower's top edge would sit on two 0.3 mm passives at y -14.9..-14.6 (STEP audit): notch the wall top there (0.6 mm2 vent
    # into the sealed cavity, 1/10 of the duct; the retainer cross bar at y -14.1 leaves no room to grow the cup instead)
    base = base.cut(cq.Workplane("XY").box(1.05, 0.8, 0.7, centered=(False, False, False)).translate((-8.05, -15.2, Z_PCB_BOT - 0.47)))
    # breathing slots for heat: six 6 x 1.2 slots on the underside curve (hidden), away from the port, the mic exits and the screw pockets
    for a in (15.0, 70.0, 110.0, 150.0, 205.0, 340.0):
        base = base.cut(sector(22.0, 32.0, a - math.degrees(3.0 / 26), a + math.degrees(3.0 / 26), FLOOR + 0.2, FLOOR + 1.4))
    # S3 screw bosses (to the SMT standoffs), ribs to the wall, through-holes + CSK from below
    for (x, y) in SO_XY:
        ang = math.degrees(math.atan2(y, x)); r = math.hypot(x, y)
        base = base.union(cq.Workplane("XY").circle(2.6).extrude(Z_SO - FLOOR + 0.6).translate((x, y, FLOOR - 0.6)))
        base = base.union(sector(r, BORE_LO + 0.2, ang - math.degrees(1.0 / r), ang + math.degrees(1.0 / r), FLOOR - 0.6, Z_SO - 1.0))
        base = base.cut(cq.Workplane("XY").circle(1.15).extrude(Z_SO + 1).translate((x, y, -0.1)))
        cb = max(0.0, Z_SO - 12.0 + 3.0)   # head seat height so the 12 mm screw bites 3.0 mm into the 3.5 mm standoff
        # head pocket as a radial SLOT open to the outside (the pocket sits on the flat's edge): its roof is a 4.4 mm bridge, not a cantilever
        slot = cq.Workplane("XY").box(2.2 + 8.0, 4.4, cb + 0.01, centered=(False, True, False)).translate((-2.2, 0, -0.01)).rotate((0, 0, 0), (0, 0, 1), ang).translate((x, y, 0))
        base = base.cut(slot)
        base = base.cut(cq.Workplane("XY").circle(2.1).workplane(offset=2.1).circle(0.001).loft().translate((x, y, cb - 0.01)))
    # crush rib opposite the port (plug-in force bearing): 0.25 x 8 mm at the +Y bore
    base = base.union(sector(BORE_LO - 0.25, BORE_LO + 0.01, 90 - math.degrees(4 / 23.4), 90 + math.degrees(4 / 23.4), Z_PCB_BOT - 0.5, Z_PCB_TOP))
    # v1.1: no bridge pocket in the base (v1.0 put the QT Py here, under the screen board: choppy Bluetooth). Cable exit + lock pilot instead.
    ex = cq.Workplane("XY").rect(EXIT_W, EXIT_H).extrude(FLOOR + 1.0).edges("|Z").fillet(1.2).translate((EXIT_C[0], EXIT_C[1], -0.5))
    base = base.cut(ex)
    base = base.cut(cq.Workplane("XY").rect(EXIT_W + 2.0, EXIT_H + 2.0).workplane(offset=1.0).rect(EXIT_W, EXIT_H).loft().translate((EXIT_C[0], EXIT_C[1], -0.01)))   # 45 deg lead-in on the underside (printable, no sharp edge on the wires)
    base = base.cut(cq.Workplane("XY").circle(LOCK_PILOT_R).extrude(LOCK_PILOT_DEPTH + 0.1).translate((0, 0, -0.1)))
    ret = None; RET_SCREWS = []
    # foot recesses: 3x 1/4 in (6.4 mm) silicone bumpers, 0.6 deep, under the wall ring (clear of the floor relief and the screw heads)
    for a in FOOT_ANGLES:
        base = base.cut(cq.Workplane("XY").circle(3.3).extrude(0.6).translate((14.0 * math.cos(math.radians(a)), 14.0 * math.sin(math.radians(a)), -0.01)))

    collars = {}; lip_rs = {}; collar = None
    # bayonet for the bezel: 3 entry slots from the top of the rebate wall + 22 deg channels + detent, lugs 1.2 deep into the wall
    LUG_H = 1.6; CH_H = 1.9; SLOT_ANG = 14.0; LUG_ANG = 12.0; TWIST = 22.0
    for a in (90.0, 210.0, 330.0):
        # entry slot + channel fused into ONE cutter (they share the floor plane and a side face; two separate coplanar cuts + a bump
        # standing exactly on that floor produced duplicated shells at z = floor -> slicer "floating regions")
        bay = sector(R_REB - 1.3, R_REB + 1, a - SLOT_ANG / 2, a + SLOT_ANG / 2, ZREB + 0.8, Z_SEAT + 1).union(
              sector(R_REB - 1.3, R_REB + 1, a - SLOT_ANG / 2, a + TWIST + LUG_ANG / 2 + 1.0, ZREB + 0.8, ZREB + 0.8 + CH_H))
        base = base.cut(bay)
        # detent bump: 0.25 above the channel floor, rooted 0.3 into the floor and 0.2 into the channel's inner wall (no coincident faces)
        base = base.union(sector(R_REB - 1.5, R_REB - 0.2, a + TWIST - LUG_ANG / 2 - 2.5, a + TWIST - LUG_ANG / 2 - 0.5, ZREB + 0.5, ZREB + 0.8 + 0.25))
    def bezel_for(D):
        Rd = (D * D / 4 + DOME_H ** 2) / (2 * DOME_H); zc = Z_FACE - (Rd - DOME_H)     # that dome's sphere center
        def rg(h): return math.sqrt(Rd ** 2 - (Z_FACE + h - zc) ** 2)                   # glass radius h above the face
        ri_face = D / 2 + BEZEL_CLR                                                      # clearance around the face edge
        ri_top = rg(BEZEL_H) - BEZEL_LIP_INTERF                                          # lip wedged 0.1 onto the glass at the top
        ro_face = RO_NOM; ro_top = ri_top + BEZEL_WALL   # outer at the seam matches the base for every bezel size; the lip top follows that dome
        # lip inner follows the glass sphere: 0.15 clearance at the face edge easing to a 0.10 wedge at the top (no visible gap line);
        # outer: flush cylinder at the seam, cone to the top, 0.4 chamfer on the top outer edge
        def ri(h): t = (h - 0.3) / (BEZEL_H - 0.3); return rg(h) + BEZEL_CLR * (1 - t) - BEZEL_LIP_INTERF * t
        prof = [(R_REB + 0.15, ZREB + 0.1), (ro_face, ZREB + 0.1), (ro_face, Z_FACE + 0.8), (ro_top, Z_FACE + BEZEL_H - 0.4), (ro_top - 0.4, Z_FACE + BEZEL_H), (ri_top, Z_FACE + BEZEL_H)] + \
               [(ri(h), Z_FACE + h) for h in (3.0, 2.0, 1.0, 0.3)] + [(ri_face, Z_FACE - 0.2), (R_REB + 0.15, Z_FACE - 0.2)]
        bz = revolve(prof)
        for a in (90.0, 210.0, 330.0):
            la = a + TWIST
            z0 = ZREB + 0.8 + 0.15
            p2 = [(R_REB + 0.16, z0), (R_REB - 1.1, z0), (R_REB - 1.1, z0 + LUG_H - 1.0), (R_REB + 0.16, z0 + LUG_H)]
            lug = cq.Workplane("XZ").polyline(p2).close().revolve(LUG_ANG, (0, 0, 0), (0, 1, 0))
            bb = lug.val().BoundingBox(); amid = math.degrees(math.atan2((bb.ymin + bb.ymax) / 2, (bb.xmin + bb.xmax) / 2))
            bz = bz.union(lug.rotate((0, 0, 0), (0, 0, 1), la - amid))
        return bz, dict(ri_face=round(ri_face, 2), ri_top=round(ri_top, 2), ro_face=round(ro_face, 2), ro_top=round(ro_top, 2), lip_overlap_mm=round(D / 2 - rg(BEZEL_H), 2), top_ring_visible_mm=round(ro_top - rg(BEZEL_H), 2))
    bezels = {}; bezel_info = {}
    for D in BEZEL_DOMES:
        bezels[D], bezel_info[D] = bezel_for(D)
    bezel = bezels[60.0]
    # ---------- dome, boards, plug ----------
    dome = cq.Workplane("XY").sphere(R_DOME).translate((0, 0, ZC)).cut(cq.Workplane("XY").box(100, 100, 100, centered=(True, True, False)).translate((0, 0, Z_FACE - 100)))
    # render model of the optically bonded stack: dome + index-matched pad as one glass body reaching the cover glass
    # bonded render body = the dome + the pad volume inside the base ring (r < 24.6), so it never overlaps the base top ring
    dome_bonded = dome.union(cq.Workplane("XY").circle(24.6).extrude(Z_FACE - Z_GLASS_TOP + 0.02).translate((0, 0, Z_GLASS_TOP)))
    # QT Py model: bare PCB (full footprint) + component block inset 2.0 mm from the long (castellated) edges; the retainer bars ride the bare strips
    # optical pad: clear silicone disc on the cover glass (uncompressed 1.0; the lip squeezes it 0.2 -> expected 0.2 mm interference with the dome)
    pad = cq.Workplane("XY").circle(24.0).extrude(PAD_T).translate((0, 0, Z_GLASS_TOP))
    # zero-solder wiring under the S3 socket: 3 long pins bent 90 deg (body 2.5 under the socket) + 3 female Dupont housings lying flat
    z_sock = Z_PCB_TOP - HEADER_BELOW_PCB_TOP
    pinbody = cq.Workplane("XY").box(2.5, 7.8, 2.5, centered=(False, False, False)).translate((HEADER_X[0], 1.0, z_sock - 2.5))
    housings = cq.Workplane("XY").box(14.0, 10.2, 2.54, centered=(False, False, False)).translate((HEADER_X[0] - 14.0, 0.0, z_sock - 2.5 - 0.6 - 1.27))
    wiring = pinbody.union(housings)
    plug = rbox(PLUG_W, PLUG_H, PLUG_L, 2.8).translate((0, POCKET_FLOOR_Y - 0.3, Z_USB_AXIS)).rotate((0, 0, 0), (0, 0, 1), 0)
    plug = plug.translate((0, 0, 0))
    # plug body extends OUTWARD (-Y): rbox goes +Y from y=0, so mirror
    plug = rbox(PLUG_W, PLUG_H, PLUG_L, 2.8).mirror("XZ").translate((0, POCKET_FLOOR_Y - 0.3, Z_USB_AXIS))
    shell = cq.Workplane("XZ").rect(SHELL_W, SHELL_H).extrude(-SHELL_L).edges("|Y").fillet(1.0).translate((0, POCKET_FLOOR_Y - 0.3, Z_USB_AXIS))
    cable = cq.Workplane("XZ").circle(CABLE_D / 2).extrude(60).translate((0, POCKET_FLOOR_Y - 0.3 - PLUG_L, Z_USB_AXIS))
    plug_asm = plug.union(shell).union(cable)
    s3 = None
    if os.path.exists(STEP) and "--no-step" not in sys.argv:
        s3 = cq.importers.importStep(STEP).rotate((0, 0, 0), (1, 1, 1), 120).translate((0, 0, ZOFF))
        # mic-cup wall tops vs the board's underside parts: every STEP solid under the PCB within 9 mm of a mic gets a 0.25 mm clearance
        # notch cut out of the wall top (the wall is 0.1 proud and must land on bare PCB, never on a passive). Chasing them by hand
        # kept finding the next one; this is the rule. Each notch is a ~0.4 mm2 vent into the (closed) cavity.
        n_notch = 0
        for k in s3.val().Solids():
            bb = k.BoundingBox()
            if bb.zmax > Z_PCB_BOT + 0.05 or bb.zmin < Z_PCB_BOT - 1.2 or (bb.zmax - bb.zmin) > 1.1: continue
            cx, cy = (bb.xmin + bb.xmax) / 2, (bb.ymin + bb.ymax) / 2
            if min(math.hypot(cx - mx, cy - my) for (mx, my) in MIC_XY) > 9.0: continue
            if any(abs(cx - mx) < 2.3 and abs(cy - my) < 2.4 for (mx, my) in MIC_XY): continue   # the mic itself (inside the cup)
            base = base.cut(cq.Workplane("XY").box(bb.xmax - bb.xmin + 0.5, bb.ymax - bb.ymin + 0.5, (Z_PCB_BOT + 0.6) - (bb.zmin - 0.25), centered=(True, True, False)).translate((cx, cy, bb.zmin - 0.25)))
            n_notch += 1
        print("mic-cup wall notches for board parts:", n_notch)
    glass_env = cq.Workplane("XY").circle(GLASS_R).extrude(Z_GLASS_TOP - Z_PCB_TOP - 2.9).translate((0, 0, Z_PCB_TOP + 2.9))   # cover glass starts 2.93 above the PCB top (STEP)
    pcb_env = cq.Workplane("XY").circle(PCB_R).extrude(PCB_T).translate((0, 0, Z_PCB_BOT))
    # IMU (QMI8658, LGA 2.5 x 3.0 x 0.86): the STEP carries no designators; the only LGA of that size is EXTRUDED-479032 at the
    # board center, underside (STEP x -0.29..2.36, z -1.6..1.6, y -4.99..-4.23) -> world X -1.6..1.6, Y -0.3..2.4, 0.86 under the PCB.
    imu = cq.Workplane("XY").box(3.2, 2.65, 0.76, centered=(True, True, False)).translate((0.0, 1.05, Z_PCB_BOT - 0.76))
    screws = None
    cb = max(0.0, Z_SO - 12.0 + 3.0)   # head seat (same value the boss loop uses)
    for (x, y) in SO_XY:               # M2x12 countersunk, head on its seat, tip 3.0 mm up the standoff
        s = cq.Workplane("XY").circle(1.9).workplane(offset=0.9).circle(1.0).loft().translate((x, y, cb)).union(cq.Workplane("XY").circle(1.0).extrude(12.0 - 0.9).translate((x, y, cb + 0.9)))
        screws = s if screws is None else screws.union(s)
    # stability: glass cap centroid 3h/8 above the face, PLA at its volume centroid (40 % infill ~ 0.6 g/cm3 effective + walls -> 0.8), boards 25 g at the PCB
    m_glass = 1000 * (math.pi * DOME_H ** 2 * (3 * R_DOME - DOME_H) / 3) * 2.51 / 1e6
    zc_glass = Z_FACE + 3 * DOME_H / 8
    bvol = base.val().Volume(); bc = base.val().Center(); m_pla = bvol * 0.8 / 1000
    m_board = 25.0; z_board = Z_PCB_TOP
    m_tot = m_glass + m_pla + m_board
    z_com = (m_glass * zc_glass + m_pla * bc.z + m_board * z_board) / m_tot
    tip_deg = math.degrees(math.atan2(FLAT_R, z_com))
    z_port = Z_USB_AXIS
    tug_N = m_tot / 1000 * 9.81 * FLAT_R / z_port
    stab = dict(mass_g=round(m_tot), glass_g=round(m_glass), pla_g=round(m_pla), com_z_mm=round(z_com, 1), flat_r_mm=round(FLAT_R, 1), tip_deg=round(tip_deg, 1), cable_tug_to_tip_N=round(tug_N, 2))
    info = dict(Z_PCB_TOP=Z_PCB_TOP, Z_PCB_BOT=Z_PCB_BOT, Z_GLASS_TOP=Z_GLASS_TOP, Z_SEAT=Z_SEAT, Z_FACE=Z_FACE, ZC=ZC, Z_USB_AXIS=Z_USB_AXIS,
                POCKET_FLOOR_Y=POCKET_FLOOR_Y, R_FOOT=R_FOOT, Z_M=Z_M,
                orb_height=Z_FACE + DOME_H, base_height_to_face=Z_FACE, band_dia=2 * R_OUT, flat_dia=2 * FLAT_R, overhang_deg_at_flat=round(min(45.0, math.degrees(math.asin(min(1.0, (ZC - 0.0) / R_SKIN)))), 1), cone_band_mm=round(max(0.0, Z45), 2), flat_dia_printed=round(2 * r_off(0.0), 1), bezel=bezel_info, bezel_seam_z=ZREB, base_top_r=RO_NOM, black_ring_from_above_mm=round(RO_NOM - DOME_D / 2, 2), port_facet=dict(w=round(FW, 2), h=round(FH, 2), plane_y=round(FACET_Y, 2), boot_recess_mm=round(-FACET_Y - 24.4, 2), depth_top_center_mm=round(r_off(Z_USB_AXIS + FH / 2) + FACET_Y, 2), depth_min_corner_mm=0.45, reveal_nominal_mm=0.2), seam_step_glass_proud_mm=round(DOME_MEASURED / 2 - r_off(Z_SEAT - 0.3), 3), s3_screw_bite_mm=round(12.0 - (Z_SO - max(0.0, Z_SO - 9.0)), 2), floor_mm=FLOOR, stability=stab, base_rmax=round(max(math.hypot(v.X, v.Y) for v in base.val().Vertices()), 3), glass_face_r=DOME_D / 2, black_visible_from_above_mm=round(RO_NOM - DOME_D / 2, 2),
                lip_r=None, lip_rs=lip_rs, lip_interf=None, pad_t=PAD_T, pad_squeeze=PAD_SQUEEZE, housings_z=(z_sock - 2.5 - 0.6 - 1.27, z_sock - 2.5 - 0.6 + 1.27),  imu_world_xyz=(0.0, 1.05, Z_PCB_BOT - 0.38), imu_note='QMI8658 most likely EXTRUDED-479032 (board center, underside); confirm on the board', ZOFF=ZOFF, SO_XY=SO_XY, FOOT_ANGLES=FOOT_ANGLES, EXIT_C=EXIT_C, EXIT_WH=(EXIT_W, EXIT_H), FLOOR=FLOOR, Z_SO=Z_SO, LOCK_PILOT=(LOCK_PILOT_R, LOCK_PILOT_DEPTH))
    return dict(base=base, bezel=bezel, bezels=bezels, collar=collar, collars=collars, dome=dome, dome_bonded=dome_bonded, imu=imu, pad=pad, wiring=wiring, plug=plug_asm, s3=s3, glass_env=glass_env, pcb_env=pcb_env, screws=screws), info


if __name__ == "__main__":
    parts, info = build()
    json.dump(info, open(os.path.join(OUT, "info.json"), "w"), indent=1)
    print(json.dumps(info, indent=1))
    for n in ("base", "bezel", "dome", "plug", "glass_env", "pcb_env", "screws", "pad", "wiring"):
        cq.exporters.export(parts[n], os.path.join(OUT, f"{n}.stl"), tolerance=0.02, angularTolerance=0.1)
        print(n, "volume mm3", round(parts[n].val().Volume(), 1))
    if parts["s3"] is not None:
        cq.exporters.export(parts["s3"], os.path.join(OUT, "s3_board.stl"), tolerance=0.05, angularTolerance=0.2)
    cq.exporters.export(parts["base"], os.path.join(OUT, "orb_base_v1_1.stl"), tolerance=0.01, angularTolerance=0.05)
    cq.exporters.export(parts["base"], os.path.join(OUT, "orb_base_v1_1.step"))
    for D, bz in parts["bezels"].items():
        tag = "D%d" % round(D * 10)
        cq.exporters.export(bz.translate((0, 0, -(info["bezel_seam_z"] + 0.1))), os.path.join(OUT, "orb_bezel_%s_v1_1.stl" % tag), tolerance=0.01, angularTolerance=0.05)   # skirt down = print orientation
        cq.exporters.export(bz, os.path.join(OUT, "orb_bezel_%s_v1_1.step" % tag))
    asm = cq.Assembly()
    for n in ("base", "bezel", "dome", "plug", "screws"):
        asm.add(parts[n], name=n)
    asm.save(os.path.join(OUT, "orb_v1_1_assembly_no_board.step"))
    print("exported to", OUT)
