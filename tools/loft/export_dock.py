# SPDX-License-Identifier: GPL-3.0-or-later
"""Export just the two foreground props for the post-baseline mesh pass.

Run on the generated scene in a fresh Blender background session. The GLB
uses seat-relative coordinates in metres (Y up, looking down -Z). The floor
cable stays with the room. Keep its connector on the console.
"""
from pathlib import Path
import sys
import bpy

if not bpy.app.background:
    raise RuntimeError('Use a disposable Blender background session')
out = Path(sys.argv[sys.argv.index('--')+1]).resolve()
scene = bpy.context.scene
dock = scene.objects['PS5 • dock']
eye = scene.objects['01 • Player'].matrix_world.translation.copy()
dock.location -= eye
bpy.ops.object.select_all(action='DESELECT')
for ob in [dock, *dock.children_recursive]:
    if ob.type in ('MESH', 'CURVE', 'EMPTY'):
        ob.select_set(True)
bpy.context.view_layer.objects.active = dock
bpy.context.view_layer.update()
# Freeze the current look and evaluate all bevels and the light guides.
bpy.ops.object.convert(target='MESH')
bpy.ops.export_scene.gltf(filepath=str(out), export_format='GLB', use_selection=True,
                          export_yup=True, export_animations=False, export_apply=True,
                          export_extras=True, export_lights=False, export_cameras=False)
