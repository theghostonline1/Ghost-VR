# SPDX-License-Identifier: GPL-3.0-or-later
"""Bake static radiance and eye-relative depth from the editable Twilight Loft."""
import bpy
import sys
import struct
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree
from pathlib import Path

scene = bpy.context.scene
out = Path(sys.argv[sys.argv.index('--') + 1])
out.mkdir(parents=True, exist_ok=True)
eye = scene.objects['01 • Player'].location.copy()
cam = scene.camera
cam.data.type = 'PERSP'
cam.data.sensor_fit = 'HORIZONTAL'
cam.data.lens = cam.data.sensor_width / 2
cam.location = eye
scene.render.resolution_x = scene.render.resolution_y = 2560
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = 'PNG'
scene.cycles.samples = 48
scene.cycles.adaptive_threshold = .012
scene.cycles.filter_width = 1.0
if sys.platform == 'darwin':
    prefs = bpy.context.preferences.addons['cycles'].preferences
    prefs.compute_device_type = 'METAL'
    prefs.get_devices()
    for d in prefs.devices:
        d.use = d.type == 'METAL'
    if any(d.use for d in prefs.devices):
        scene.cycles.device = 'GPU'

# The cable, lamps and fibres shouldn't pull an entire patch of floor forward.
# The shading still comes from the full model. Depth is axial, in millimetres.
deps = bpy.context.evaluated_depsgraph_get()
verts, faces = [], []
for ob in scene.objects:
    if ob.hide_render or ob.type != 'MESH' or ob.name.startswith('Tufted wool'):
        continue
    obj = ob.evaluated_get(deps)
    mesh = obj.to_mesh()
    start = len(verts)
    verts.extend(obj.matrix_world @ v.co for v in mesh.vertices)
    faces.extend(tuple(start + i for i in p.vertices) for p in mesh.polygons)
    obj.to_mesh_clear()
bvh = BVHTree.FromPolygons(verts, faces)
# +Y is the window in Blender and -Z in the headset. Keep all six orientations
# in sync with loft_project(). Up and down share the right axis of the front.
with (out/'depth').open('wb') as file:
    for side, (forward, up) in enumerate([
        ((0,1,0),(0,0,1)), ((1,0,0),(0,0,1)), ((0,-1,0),(0,0,1)),
        ((-1,0,0),(0,0,1)), ((0,0,1),(0,-1,0)), ((0,0,-1),(0,1,0))
    ]):
        f, u = Vector(forward), Vector(up)
        right = f.cross(u)
        cam.rotation_euler = Matrix((right, u, -f)).transposed().to_euler()
        for y in range(256):
            for x in range(256):
                direction = f + right*((x+.5)/128-1) + u*(1-(y+.5)/128)
                hit = bvh.ray_cast(eye, direction.normalized())[0]
                depth = (hit-eye).dot(f) if hit else 20
                file.write(struct.pack('<H', round(max(.65,min(20,depth))*1000)))
        scene.render.filepath = str(out/f'{side}.png')
        bpy.ops.render.render(write_still=True)
