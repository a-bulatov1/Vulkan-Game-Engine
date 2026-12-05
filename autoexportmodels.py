import bpy
from pathlib import Path

src = Path("blend")
out = Path("models")

for blend in src.glob("*.blend"):
    bpy.ops.wm.open_mainfile(filepath=str(blend))
    bpy.ops.export_scene.gltf(filepath=str(out / (blend.stem + ".glb")))