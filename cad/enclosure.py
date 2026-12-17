"""Gehäuse für Waveshare ESP32-S3-Matrix – parametrisch mit build123d.

Teile:
  gehaeuse  schwarz      Rahmen + LED-Raster + Platinentasche, Front nach unten drucken
  diffusor  transparent  Scheibe in der Front, gleicher Druck wie das Gehäuse (AMS)
  deckel    schwarz      Rückdeckel zum Einklicken, klemmt die Platine gegen das Raster

Gerätekoordinaten: X nach rechts, Y nach oben, Z aus der Front heraus.
Die Front liegt bei Z=0, das Gehäuse reicht nach hinten (negatives Z).
USB-C zeigt nach rechts (+X), das Gerät steht um TILT nach hinten geneigt.

Ausführen:  cad/.venv/bin/python cad/enclosure.py   → Dateien in cad/out/
"""

import math
from pathlib import Path

from build123d import (
    Align, Axis, Box, Compound, Cylinder, Mesher, Plane, Pos, RectangleRounded, Rot, chamfer,
    export_step, export_stl, extrude, import_step,
)

# ---------- Platine (aus dem offiziellen Waveshare-3D-Modell) ----------
BOARD = 25.0            # Kantenlänge
BOARD_R = 1.0           # Eckenradius
PCB_T = 1.6             # Platinendicke
BACK_PARTS = 3.3        # höchstes Bauteil hinten (USB-C)
LED_PITCH_X = 2.758     # Gerät-X  (= Platinen-Y)
LED_PITCH_Y = 2.648     # Gerät-Y  (= Platinen-X)
USB_Z_HEIGHT = 3.25     # USB-C-Buchse, hinter der Platine
BOOT_POS = (8.94, 7.8)  # BOOT-Taste (Gerätekoordinaten, Rückseite)

# ---------- Gestaltung ----------
CLEAR = 0.15            # Spiel Platine ↔ Tasche (pro Seite)
WALL = 1.85             # Seitenwand
DIFFUSER_T = 0.8        # transparente Scheibe (4 Lagen à 0.2)
GRID_H = 5.0            # Abstand Scheibe ↔ Platine (mehr = weichere Pixel)
WALL_X = 0.8            # Rasterstege zwischen Spalten (Lücke 1.26)
WALL_Y = 0.5            # Rasterstege zwischen Zeilen (Lücke 0.85)
BACK_GAP = 0.3          # Luft hinter dem höchsten Bauteil
LID_T = 1.6             # Deckelstärke
TILT = 15.0             # Neigung nach hinten (Grad)
MIN_BASE = 1.6          # minimale Bodenstärke nach dem Schrägschnitt
OUTER_R = 2.0           # Radius der Aussenkanten
USB_OPEN_W = 13.0       # Öffnung für den Stecker (Umspritzung), Breite
USB_OPEN_H = 7.5        # ... Höhe
BUMP_R = 0.3            # Rastnasen am Deckel
GROOVE_R = 0.35         # Rastrillen im Gehäuse
BOOT_HOLE_D = 2.2

# ---------- abgeleitete Masse ----------
POCKET = BOARD + 2 * CLEAR
Z_PCB_FRONT = -(DIFFUSER_T + GRID_H)
Z_PCB_BACK = Z_PCB_FRONT - PCB_T
Z_LID_IN = Z_PCB_BACK - BACK_PARTS - BACK_GAP
Z_BACK = Z_LID_IN - LID_T
DEPTH = -Z_BACK
HALF = POCKET / 2 + WALL
TOP = HALF
BOTTOM = -(POCKET / 2 + MIN_BASE + DEPTH * math.tan(math.radians(TILT)))
WIN_X = 4 * LED_PITCH_X - WALL_X / 2     # halbe Fensterbreite (Innenkante Rahmen)
WIN_Y = 4 * LED_PITCH_Y - WALL_Y / 2
USB_Z = Z_PCB_BACK - USB_Z_HEIGHT / 2

OUT = Path(__file__).parent / "out"


def rounded_block(w, h, z_top, z_bottom, r, cx=0.0, cy=0.0):
    """Abgerundetes Rechteck, von z_top nach z_bottom extrudiert."""
    sk = Plane.XY.offset(z_bottom) * Pos(cx, cy) * RectangleRounded(w, h, r)
    return extrude(sk, amount=z_top - z_bottom)


def table_cut():
    """Alles unterhalb der Tischebene (Gerät um TILT nach hinten geneigt, Vorderkante steht auf)."""
    a = math.radians(TILT)
    up = (0, math.cos(a), math.sin(a))
    plane = Plane(origin=(0, BOTTOM, 0), x_dir=(1, 0, 0), z_dir=up)
    return plane * Box(200, 200, 100, align=(Align.CENTER, Align.CENTER, Align.MAX))


def make_shell():
    outer_h = TOP - BOTTOM
    shell = rounded_block(2 * HALF, outer_h, 0, Z_BACK, OUTER_R, cy=(TOP + BOTTOM) / 2)
    shell = chamfer(shell.edges().group_by(Axis.Z)[-1], 0.6)  # Frontkante brechen

    # Fenster für den Diffusor
    shell -= Pos(0, 0, -DIFFUSER_T / 2) * Box(2 * WIN_X, 2 * WIN_Y, DIFFUSER_T)
    # Rasterzellen (Stege bleiben stehen)
    cell_w, cell_h = LED_PITCH_X - WALL_X, LED_PITCH_Y - WALL_Y
    cells = [
        Pos((i - 3.5) * LED_PITCH_X, (j - 3.5) * LED_PITCH_Y, -DIFFUSER_T - GRID_H / 2)
        * Box(cell_w, cell_h, GRID_H)
        for i in range(8) for j in range(8)
    ]
    shell -= cells
    # Platinentasche + Raum für Bauteile + Deckel
    shell -= rounded_block(POCKET, POCKET, Z_PCB_FRONT, Z_BACK - 1, BOARD_R + CLEAR)
    # USB-C: Öffnung in der rechten Wand, nach hinten offen
    shell -= Pos(HALF, 0, (USB_Z + USB_OPEN_H / 2 + Z_BACK - 1) / 2) * Box(
        4 * WALL, USB_OPEN_W, (USB_Z + USB_OPEN_H / 2) - (Z_BACK - 1))
    # Rastrillen für den Deckel (oben und unten)
    for s in (1, -1):
        shell -= Pos(0, s * POCKET / 2, Z_LID_IN - LID_T / 2) * Rot(0, 90, 0) * Cylinder(GROOVE_R, 16)
    # Griffmulde links zum Aufhebeln des Deckels
    shell -= Pos(-POCKET / 2, 0, Z_BACK) * Box(1.6, 6, 1.6)
    return shell - table_cut()


def make_diffuser():
    return Pos(0, 0, -DIFFUSER_T / 2) * Box(2 * WIN_X, 2 * WIN_Y, DIFFUSER_T)


def make_lid():
    half = POCKET / 2 - CLEAR  # Deckel = Tasche minus Spiel
    lid = rounded_block(2 * half, 2 * half, Z_LID_IN, Z_BACK, BOARD_R)
    # Rastnasen
    for s in (1, -1):
        lid += Pos(0, s * half, Z_LID_IN - LID_T / 2) * Rot(0, 90, 0) * Cylinder(BUMP_R, 12)
    # Klemmstifte in den Ecken (drücken die Platine gegen das Raster)
    post_len = Z_PCB_BACK - Z_LID_IN
    c = BOARD / 2 - 1.0
    for x in (c, -c):
        for y in (c, -c):
            lid += Pos(x, y, Z_LID_IN + post_len / 2) * Box(1.6, 1.6, post_len)
    # Loch für die BOOT-Taste
    lid -= Pos(*BOOT_POS, (Z_LID_IN + Z_BACK) / 2) * Cylinder(BOOT_HOLE_D / 2, LID_T + 1)
    # Lüftungsschlitze
    for x in (-6, -3, 0):
        lid -= Pos(x, -2, (Z_LID_IN + Z_BACK) / 2) * Box(1.2, 12, LID_T + 1)
    return lid - table_cut()


def board_model(step_path):
    """Offizielles Board-Modell in Gerätekoordinaten (zur Kollisionsprüfung)."""
    b = import_step(step_path)
    return Pos(0, 0, Z_PCB_FRONT - 0.8) * Rot(0, 0, -90) * Pos(12.7, -10.16, 0) * b


def main():
    OUT.mkdir(exist_ok=True)
    shell, diffuser, lid = make_shell(), make_diffuser(), make_lid()

    # Druckorientierung: Gehäuse + Diffusor mit der Front aufs Bett, Deckel mit der Aussenseite
    flip = Rot(180, 0, 0)
    shell_p, diffuser_p = flip * shell, flip * diffuser
    lid_p = Pos(0, 0, -Z_BACK) * lid  # Aussenseite auf Z=0, Stifte zeigen nach oben
    lid_p = Pos(0, 0, -lid_p.bounding_box().min.Z) * lid_p
    shell_p = Pos(0, 0, -shell_p.bounding_box().min.Z) * shell_p
    diffuser_p = Pos(0, 0, -diffuser_p.bounding_box().min.Z) * diffuser_p

    shell_p.label, diffuser_p.label, lid_p.label = "gehaeuse", "diffusor", "deckel"
    export_step(Compound([shell_p, diffuser_p], label="front"), OUT / "front_gehaeuse_diffusor.step")
    export_step(lid_p, OUT / "deckel.step")
    for part in (shell_p, diffuser_p, lid_p):
        export_stl(part, OUT / f"{part.label}.stl")
    mesher = Mesher()
    mesher.add_shape(shell_p, part_number="gehaeuse")
    mesher.add_shape(diffuser_p, part_number="diffusor")
    mesher.write(OUT / "front_gehaeuse_diffusor.3mf")

    bb = shell.bounding_box()
    print(f"Aussenmasse: {bb.size.X:.1f} × {bb.size.Y:.1f} × {bb.size.Z:.1f} mm (B × H × T)")
    print(f"Volumen: Gehäuse {shell.volume:.0f} mm³, Diffusor {diffuser.volume:.0f} mm³, Deckel {lid.volume:.0f} mm³")
    return shell, diffuser, lid


if __name__ == "__main__":
    main()
