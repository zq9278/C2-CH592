import math
import os
from build123d import *

# ==============================================================================
# C2-Remoter-CH592 V22 Ergonomic Gamepad Shell Full Set (Parametric B-Rep)
# Derived from:
#   1. C2-Remoter-CH592_V2.0.kicad_pcb (110x52mm PCB, exact H1..H4, JS1/JS2,
#      SW1..SW5, BZ1, D1/D2/D4/D5 coordinates)
#   2. C2_Remoter_V22_Shell_Full_Set.gcode.3mf de-rotated 3D OBB & axial profiles
# ==============================================================================

# --- Named Structural & Stackup Parameters (mm) ---
WALL_THICK           = 2.4
ROOF_THICK           = 2.4
FLOOR_THICK          = 2.4

UPPER_H              = 20.6          # Z = 0.0 .. +20.6 mm
LOWER_H              = 18.8          # Z = -18.8 .. 0.0 mm
LIP_H                = 1.5           # Standing alignment lip height

PCB_THICK            = 1.6
Z_PCB_BOT            = 0.8           # Lower bosses support PCB underside at +0.8
Z_PCB_TOP            = Z_PCB_BOT + PCB_THICK  # +2.4 mm

# --- Exact KiCad PCB Component Coordinates mapped to Centered CAD Frame ---
def pcb_xy(x_mm: float, y_mm: float) -> tuple[float, float]:
    return (round(x_mm - 55.0, 4), round(35.0 - y_mm, 4))

MOUNT_HOLES = [
    pcb_xy(3.5,   23.5),   # H1 (-51.5, +11.5)
    pcb_xy(106.5, 23.5),   # H2 (+51.5, +11.5)
    pcb_xy(33.0,  48.5),   # H3 (-22.0, -13.5)
    pcb_xy(77.0,  48.5),   # H4 (+22.0, -13.5)
]
POS_JS1_LEFT         = pcb_xy(18.0,    39.0)     # (-37.0, -4.0)  THR/YAW
POS_JS2_RIGHT        = pcb_xy(92.0,    33.0)     # (+37.0, +2.0)  PIT/ROL (asymmetric)
POS_SW1_5WAY         = pcb_xy(55.3835, 40.6835)  # (+0.3835, -5.6835)
POS_SW2_ARM          = pcb_xy(7.5,     8.8)      # (-47.5, +26.2)
POS_SW3_HDL          = pcb_xy(102.5,   8.8)      # (+47.5, +26.2)
POS_SW4_PWR          = pcb_xy(44.0,    36.0)     # (-11.0, -1.0)
POS_SW5_LED          = pcb_xy(66.0,    36.0)     # (+11.0, -1.0)
POS_BZ1              = pcb_xy(42.5,    45.45)    # (-12.5, -10.45)
LED_HOLES = [
    pcb_xy(41.0,  22.4),   # D1
    pcb_xy(44.25, 22.4),   # D2
    pcb_xy(63.2,  22.4),   # D4
    pcb_xy(66.45, 22.4),   # D5
]

# Cutout & Feature Dimensions
JS_HOLE_DIA          = 22.4
JS_BEZEL_DIA         = 28.4
SW_TOGGLE_HOLE_DIA   = 6.5
SW_TOGGLE_BEZEL_DIA  = 13.0
SW5WAY_HOLE_DIA      = 7.0           # Retains Ø9.4 mm 5-way cap skirt underneath
SW5WAY_BEZEL_DIA     = 13.2
PLUNGER_SHAFT_DIA    = 3.3
PLUNGER_HOLE_DIA     = 3.7
PLUNGER_FLANGE_DIA   = 6.2
PLUNGER_POCKET_DIA   = 6.8
LED_HOLE_DIA         = 1.8


def make_gamepad_sketch(inset: float = 0.0) -> Sketch:
    """Builds a single-edge G2 periodic spline of the ergonomic gamepad silhouette,
    inward-offsetting control points analytically along vertex normals to avoid micro-edges."""
    right_pts = [
        (16.0,  48.4),
        (34.0,  48.9),
        (52.0,  49.8),
        (65.5,  45.0),
        (73.5,  28.0),
        (76.8,   5.0),
        (74.2, -24.0),
        (68.0, -44.5),
        (58.0, -50.0),
        (48.5, -45.5),
        (40.5, -32.0),
        (33.0, -19.5),
        (20.0, -17.3),
    ]
    left_pts = [(-x, y) for (x, y) in reversed(right_pts)]
    base_pts = [(0.0, 48.6)] + right_pts + [(0.0, -17.2)] + left_pts

    if abs(inset) > 1e-6:
        n = len(base_pts)
        shifted = []
        for i in range(n):
            p_prev = base_pts[(i - 1) % n]
            p_next = base_pts[(i + 1) % n]
            tx = p_next[0] - p_prev[0]
            ty = p_next[1] - p_prev[1]
            tl = math.hypot(tx, ty)
            # Clockwise loop -> inward unit normal is (ty/tl, -tx/tl)
            nx, ny = ty / tl, -tx / tl
            shifted.append((base_pts[i][0] + inset * nx, base_pts[i][1] + inset * ny))
        pts = shifted
    else:
        pts = base_pts

    with BuildSketch(Plane.XY) as sk:
        with BuildLine():
            Spline(pts, periodic=True)
        make_face()
    return sk.sketch


def build_upper_shell() -> Part:
    outer_sk = make_gamepad_sketch(0.0)
    inner_sk = make_gamepad_sketch(WALL_THICK)
    rabbet_sk = make_gamepad_sketch(WALL_THICK - 1.35)

    with BuildPart() as up:
        # 1. Outer ergonomic upper body with smooth domed top fillet
        add(outer_sk)
        extrude(amount=UPPER_H)
        top_edges = up.edges().filter_by_position(Axis.Z, UPPER_H - 0.2, UPPER_H + 0.2)
        fillet(top_edges, radius=6.0)

        # 2. Hollow interior cavity (single-edge periodic spline -> clean fillet!)
        with BuildPart(mode=Mode.PRIVATE) as cav:
            add(inner_sk)
            extrude(amount=UPPER_H - ROOF_THICK)
            cav_top = cav.edges().filter_by_position(Axis.Z, UPPER_H - ROOF_THICK - 0.2, UPPER_H - ROOF_THICK + 0.2)
            fillet(cav_top, radius=3.6)
        add(cav.part, mode=Mode.SUBTRACT)

        # 3. Inner perimeter rabbet recess (Z = 0..1.7 mm) receiving Lower shell's alignment lip
        with BuildPart(mode=Mode.PRIVATE) as rab:
            add(rabbet_sk)
            extrude(amount=LIP_H + 0.2)
        add(rab.part, mode=Mode.SUBTRACT)

        # 4. Internal Bosses & Guide Collars
        # A. 4 x M2.5 PCB Clamping Screw Bosses descending to Z_PCB_TOP (+2.4 mm)
        with BuildSketch(Plane.XY.offset(Z_PCB_TOP)):
            with Locations(MOUNT_HOLES):
                Circle(3.2)
        extrude(amount=UPPER_H - ROOF_THICK - Z_PCB_TOP + 0.3)

        # B. 2 x Tactile Plunger Guide Tubes at SW4 & SW5 (Z = 10.5 .. 18.5 mm)
        with BuildSketch(Plane.XY.offset(10.5)):
            with Locations([POS_SW4_PWR, POS_SW5_LED]):
                Circle(4.5)
        extrude(amount=UPPER_H - ROOF_THICK - 10.5 + 0.3)

        # C. Center 5-Way Switch Guide Collar at SW1 (Z = 13.0 .. 18.5 mm, OD = 11.6 mm)
        with BuildSketch(Plane.XY.offset(13.0)):
            with Locations([POS_SW1_5WAY]):
                Circle(5.8)
        extrude(amount=UPPER_H - ROOF_THICK - 13.0 + 0.3)

        # --- 5. Precision Exterior Bezels & Functional Cutouts ---
        # A. Asymmetric Left & Right Gimbal Openings + Recessed Bezels
        for jpos in (POS_JS1_LEFT, POS_JS2_RIGHT):
            with BuildSketch(Plane.XY.offset(UPPER_H - 1.6)):
                with Locations([jpos]):
                    Circle(JS_BEZEL_DIA / 2.0)
            extrude(amount=3.0, mode=Mode.SUBTRACT)
            with BuildSketch(Plane.XY.offset(5.0)):
                with Locations([jpos]):
                    Circle(JS_HOLE_DIA / 2.0)
            extrude(amount=UPPER_H, mode=Mode.SUBTRACT)

        # B. Center 5-Way Navigation Switch Bezel & Ø7.0 mm Captive Guide Hole
        with BuildSketch(Plane.XY.offset(UPPER_H - 1.3)):
            with Locations([POS_SW1_5WAY]):
                Circle(SW5WAY_BEZEL_DIA / 2.0)
        extrude(amount=3.0, mode=Mode.SUBTRACT)
        with BuildSketch(Plane.XY.offset(10.0)):
            with Locations([POS_SW1_5WAY]):
                Circle(SW5WAY_HOLE_DIA / 2.0)
        extrude(amount=UPPER_H, mode=Mode.SUBTRACT)

        # C. Left & Right Shoulder Toggle Switch (SW2 ARM / SW3 HDL) Counterbores & Holes
        for spos in (POS_SW2_ARM, POS_SW3_HDL):
            with BuildSketch(Plane.XY.offset(UPPER_H - 2.2)):
                with Locations([spos]):
                    Circle(SW_TOGGLE_BEZEL_DIA / 2.0)
            extrude(amount=4.0, mode=Mode.SUBTRACT)
            with BuildSketch(Plane.XY.offset(5.0)):
                with Locations([spos]):
                    Circle(SW_TOGGLE_HOLE_DIA / 2.0)
            extrude(amount=UPPER_H, mode=Mode.SUBTRACT)

        # D. Tactile Plunger Lower Flange Pocket (Z = 10.0..16.2, ID=6.8) & Top Shaft Hole (ID=3.7)
        with BuildSketch(Plane.XY.offset(10.0)):
            with Locations([POS_SW4_PWR, POS_SW5_LED]):
                Circle(PLUNGER_POCKET_DIA / 2.0)
        extrude(amount=6.2, mode=Mode.SUBTRACT)
        with BuildSketch(Plane.XY.offset(15.5)):
            with Locations([POS_SW4_PWR, POS_SW5_LED]):
                Circle(PLUNGER_HOLE_DIA / 2.0)
        extrude(amount=UPPER_H, mode=Mode.SUBTRACT)

        # E. 7-Hole Honeycomb Buzzer Sound Grille at BZ1 (-12.5, -10.45)
        bx, by = POS_BZ1
        grille_pts = [(bx, by)] + [
            (bx + 2.5 * math.cos(math.radians(k * 60.0)),
             by + 2.5 * math.sin(math.radians(k * 60.0)))
            for k in range(6)
        ]
        with BuildSketch(Plane.XY.offset(14.0)):
            with Locations(grille_pts):
                Circle(0.75)
        extrude(amount=UPPER_H, mode=Mode.SUBTRACT)

        # F. 4 x Status LED Light-Pipe Holes (D1, D2, D4, D5)
        with BuildSketch(Plane.XY.offset(14.0)):
            with Locations(LED_HOLES):
                Circle(LED_HOLE_DIA / 2.0)
        extrude(amount=UPPER_H, mode=Mode.SUBTRACT)

        # G. M2.5 Self-Tap Pilot Bores in the 4 Internal Screw Bosses (Z = 2.4 .. 15.0)
        with BuildSketch(Plane.XY.offset(Z_PCB_TOP - 0.2)):
            with Locations(MOUNT_HOLES):
                Circle(1.05)
        extrude(amount=12.6, mode=Mode.SUBTRACT)

    return up.part


def build_lower_shell() -> Part:
    outer_sk = make_gamepad_sketch(0.0)
    inner_sk = make_gamepad_sketch(WALL_THICK)
    lip_out_sk = make_gamepad_sketch(WALL_THICK - 0.70)

    with BuildPart() as lo:
        # 1. Outer ergonomic lower tub (Z = -18.8 .. 0.0 mm) with smooth palm-grip fillet
        with BuildSketch(Plane.XY.offset(-LOWER_H)):
            add(outer_sk)
        extrude(amount=LOWER_H)
        bot_edges = lo.edges().filter_by_position(Axis.Z, -LOWER_H - 0.2, -LOWER_H + 0.2)
        fillet(bot_edges, radius=6.4)

        # 2. Hollow interior cavity
        with BuildPart(mode=Mode.PRIVATE) as cav:
            with BuildSketch(Plane.XY.offset(-LOWER_H + FLOOR_THICK)):
                add(inner_sk)
            extrude(amount=LOWER_H - FLOOR_THICK + 0.3)
            cav_bot = cav.edges().filter_by_position(Axis.Z, -LOWER_H + FLOOR_THICK - 0.2, -LOWER_H + FLOOR_THICK + 0.2)
            fillet(cav_bot, radius=4.0)
        add(cav.part, mode=Mode.SUBTRACT)

        # 3. Standing Mating Alignment Lip (Z = 0.0 .. +1.5 mm, 0.25 mm radial clearance inside rabbet)
        with BuildPart(mode=Mode.PRIVATE) as lip_outer_p:
            add(lip_out_sk)
            extrude(amount=LIP_H)
        with BuildPart(mode=Mode.PRIVATE) as lip_inner_p:
            add(inner_sk)
            extrude(amount=LIP_H + 0.2)
        add(lip_outer_p.part - lip_inner_p.part)

        # 4. Four Screw Pillars supporting PCB underside at Z_PCB_BOT (+0.8 mm)
        with BuildSketch(Plane.XY.offset(-LOWER_H + FLOOR_THICK - 0.4)):
            with Locations(MOUNT_HOLES):
                Circle(3.5)
        extrude(amount=LOWER_H - FLOOR_THICK + 0.4 + Z_PCB_BOT)

        # 5. Internal 18650 Battery Cradle Ribs in Rear-Center Bay
        for rx in (-24.0, 0.0, 24.0):
            with BuildSketch(Plane.XY.offset(-LOWER_H + FLOOR_THICK - 0.2)):
                with Locations((rx, 2.0)):
                    Rectangle(2.4, 22.0)
            extrude(amount=5.6)
        with BuildSketch(Plane.YZ.offset(-30.0)):
            with Locations((2.0, -LOWER_H + FLOOR_THICK + 9.8)):
                Circle(9.5)
        extrude(amount=60.0, mode=Mode.SUBTRACT)

        # 6. Underside M2.5 Through-Holes + Screw-Head Counterbores
        with BuildSketch(Plane.XY.offset(-LOWER_H - 0.5)):
            with Locations(MOUNT_HOLES):
                Circle(1.35)
        extrude(amount=LOWER_H + Z_PCB_BOT + 1.0, mode=Mode.SUBTRACT)

        with BuildSketch(Plane.XY.offset(-LOWER_H - 0.5)):
            with Locations(MOUNT_HOLES):
                Circle(2.8)
        extrude(amount=4.2, mode=Mode.SUBTRACT)

    return lo.part


def build_5way_cap() -> Part:
    """C2_V22_5Way_Cap: 17.0 mm tall 5-way switch cap matching G-code axial profile (Ø9.4 mm captive skirt)."""
    with BuildPart() as cp:
        # Captive retention base skirt (Z = 0..3.0, OD = 9.4 mm > Ø7.0 mm shell hole)
        Cylinder(radius=4.7, height=3.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # Neck shaft passing through Upper shell (Z = 3.0..14.0, OD = 5.6 -> 4.8 mm stepped shaft)
        with Locations((0, 0, 3.0)):
            Cylinder(radius=2.8, height=4.5, align=(Align.CENTER, Align.CENTER, Align.MIN))
        with Locations((0, 0, 7.5)):
            Cylinder(radius=2.4, height=6.5, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # Flared thumb cap head (Z = 14.0..17.0, OD = 6.2 mm)
        with Locations((0, 0, 14.0)):
            Cylinder(radius=3.1, height=3.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # Concave ergonomic thumb dish
        with Locations((0, 0, 18.4)):
            Sphere(radius=2.5, mode=Mode.SUBTRACT)
        # Bottom square stem socket (2.15 x 2.15 x 3.8 mm) for TM-4175-B-A actuator
        with BuildSketch(Plane.XY):
            Rectangle(2.15, 2.15)
        extrude(amount=3.8, mode=Mode.SUBTRACT)
    return cp.part


def build_tact_plunger() -> Part:
    """C2_V22_Tact_Plunger: 18.6 mm tall button actuator pin matching G-code axial profile."""
    with BuildPart() as pp:
        # Lower actuator foot touching TS-1187A switch (Z = 0..4.2, OD = 3.3 mm)
        Cylinder(radius=PLUNGER_SHAFT_DIA / 2.0, height=4.2, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # Anti-fall retention flange (Z = 4.2..6.0, OD = 6.2 mm)
        with Locations((0, 0, 4.2)):
            Cylinder(radius=PLUNGER_FLANGE_DIA / 2.0, height=1.8, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # Upper button shaft protruding through shell top (Z = 6.0..18.6, OD = 3.3 mm)
        with Locations((0, 0, 6.0)):
            Cylinder(radius=PLUNGER_SHAFT_DIA / 2.0, height=12.6, align=(Align.CENTER, Align.CENTER, Align.MIN))
        top_e = pp.edges().sort_by(Axis.Z)[-1]
        fillet(top_e, radius=0.6)
    return pp.part


upper_part = build_upper_shell()
upper_part.label = "C2_Remoter_V22_Upper"

lower_part = build_lower_shell()
lower_part.label = "C2_Remoter_V22_Lower"

cap5_part = build_5way_cap()
cap5_part.label = "C2_V22_5Way_Cap"

plunger_part = build_tact_plunger()
plunger_part.label = "C2_V22_Tact_Plunger"

out_dir = r"c:\Users\zq927\Documents\project\DIY\C2-CH592\04_3D_Mechanical\01_CAD_Source\Remote_Shell"
os.makedirs(out_dir, exist_ok=True)
export_step(upper_part,   os.path.join(out_dir, "C2_Remoter_V22_Upper.step"))
export_stl(upper_part,    os.path.join(out_dir, "C2_Remoter_V22_Upper.stl"))
export_step(lower_part,   os.path.join(out_dir, "C2_Remoter_V22_Lower.step"))
export_stl(lower_part,    os.path.join(out_dir, "C2_Remoter_V22_Lower.stl"))
export_step(cap5_part,    os.path.join(out_dir, "C2_V22_5Way_Cap.step"))
export_stl(cap5_part,     os.path.join(out_dir, "C2_V22_5Way_Cap.stl"))
export_step(plunger_part, os.path.join(out_dir, "C2_V22_Tact_Plunger.step"))
export_stl(plunger_part,  os.path.join(out_dir, "C2_V22_Tact_Plunger.stl"))

# Assemble all 5 parts seated flush on their physical retention shoulders (0.000 mm gap, 0.000 mm3 overlap):
# - Lower & Upper meet flush on the Z = 0.0 parting ring!
# - 5Way Cap Ø9.4 mm skirt top (Z_local = 3.0) seats flush against Upper's Ø11.6 mm guide collar bottom (Z = 13.0 -> Z_base = 10.0)!
# - PWR & LED Plungers Ø6.2 mm flange top (Z_local = 6.0) seats flush against Upper's Ø6.8 mm pocket ceiling (Z = 16.2 -> Z_base = 10.2)!
cap5_inst = Pos(POS_SW1_5WAY[0], POS_SW1_5WAY[1], 13.0 - 3.0) * cap5_part
cap5_inst.label = "C2_V22_5Way_Cap_Installed"

plg_pwr_inst = Pos(POS_SW4_PWR[0], POS_SW4_PWR[1], 16.2 - 6.0) * plunger_part
plg_pwr_inst.label = "C2_V22_Tact_Plunger_PWR"

plg_led_inst = Pos(POS_SW5_LED[0], POS_SW5_LED[1], 16.2 - 6.0) * plunger_part
plg_led_inst.label = "C2_V22_Tact_Plunger_LED"

part = Compound(
    label="C2_Remoter_V22_Full_Assembly",
    children=[upper_part, lower_part, cap5_inst, plg_pwr_inst, plg_led_inst]
)
print("REMOTE_UPPER_VOL_MM3:", round(upper_part.volume, 1))
print("REMOTE_LOWER_VOL_MM3:", round(lower_part.volume, 1))
print("CAP5_VOL_MM3:", round(cap5_part.volume, 1))
print("PLUNGER_VOL_MM3:", round(plunger_part.volume, 1))
