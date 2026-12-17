"""Passprüfung gegen das offizielle Board-Modell + Vorschaubilder.

  cad/.venv/bin/python cad/check.py <pfad/zu/esp32-s3-matrix.stp>
"""
import sys
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from mpl_toolkits.mplot3d.art3d import Poly3DCollection
from build123d import Pos, Rot
import enclosure as enc

shell, diffuser, lid = enc.make_shell(), enc.make_diffuser(), enc.make_lid()
board = enc.board_model(sys.argv[1])

print("gültig:", shell.is_valid, diffuser.is_valid, lid.is_valid)
for name, part in [("Gehäuse", shell), ("Diffusor", diffuser), ("Deckel", lid)]:
    hits = [(s.bounding_box().center(), (part & s).volume) for s in board.solids()]
    hits = [(c, v) for c, v in hits if v > 1e-4]
    print(f"Kollision Board ↔ {name}: {len(hits)} Teile, {sum(v for _, v in hits):.4f} mm³")
    for c, v in hits[:6]:
        print(f"   bei ({c.X:.2f}, {c.Y:.2f}, {c.Z:.2f})  {v:.4f} mm³")
print("Diffusor ↔ Gehäuse:", round((shell & diffuser).volume, 4), "mm³")
bb = board.bounding_box(); print("Board Z", round(bb.min.Z, 2), "…", round(bb.max.Z, 2), "  X", round(bb.min.X, 2), "…", round(bb.max.X, 2))

def draw(ax, shape, color, alpha=1.0):
    verts, tris = shape.tessellate(0.05, 0.3)
    pts = [[(v.X, v.Y, v.Z) for v in (verts[a], verts[b], verts[c])] for a, b, c in tris]
    if not pts: return
    from matplotlib.colors import to_rgba
    ax.add_collection3d(Poly3DCollection(pts, facecolors=[to_rgba(color, alpha)] * len(pts), shade=True, lightsource=matplotlib.colors.LightSource(azdeg=225, altdeg=45)))

views = [("Front", 90, -90, [(shell, "#333"), (diffuser, "#cfe8ff")]),
         ("Hinten (Deckel)", -90, 90, [(shell, "#333"), (lid, "#555")]),
         ("Schräg vorne", 25, -60, [(shell, "#333"), (diffuser, "#cfe8ff")]),
         ("Seite rechts (USB)", 0, 0, [(shell, "#333"), (lid, "#555")]),
         ("Schnitt mit Board", 20, -30, [(shell - Pos(0, -50, 0) * __import__("build123d").Box(100, 100, 100), "#333"), (board, "#2a7")]),
         ("Deckel innen", -60, 60, [(lid, "#555")])]
fig = plt.figure(figsize=(15, 10))
for i, (title, elev, azim, parts) in enumerate(views):
    ax = fig.add_subplot(2, 3, i + 1, projection="3d")
    for p, c in parts: draw(ax, p, c)
    ax.set_xlim(-17, 17); ax.set_ylim(-19, 16); ax.set_zlim(-20, 14)
    ax.set_box_aspect((34, 35, 34)); ax.view_init(elev, azim); ax.set_title(title); ax.axis("off")
plt.tight_layout(); plt.savefig(enc.OUT / "vorschau.png", dpi=110)
print("Vorschau:", enc.OUT / "vorschau.png")
