# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional local PS VR and original PS4 source assets for the Blender bake."""
from pathlib import Path
import xml.etree.ElementTree as ET
import zipfile
import bpy
from mathutils import Matrix, Vector


def finish(name, albedo, emission, strength, normal=None, roughness=None, tint=None):
    material = bpy.data.materials.new(name)
    if bpy.app.version < (5, 0, 0):
        material.use_nodes = True
    nodes = material.node_tree.nodes
    link = material.node_tree.links.new
    surface = nodes.get('Principled BSDF')
    surface.inputs['Roughness'].default_value = .38

    def texture(path, data=False):
        image = bpy.data.images.load(str(path), check_existing=True)
        if data:
            image.colorspace_settings.name = 'Non-Color'
        if not image.packed_file:
            image.pack()
        node = nodes.new('ShaderNodeTexImage')
        node.image = image
        return node.outputs['Color']

    link(texture(albedo), surface.inputs['Base Color'])
    light = texture(emission)
    if tint:
        # Use the blue channel as a mask for the two different player colours.
        channels = nodes.new('ShaderNodeSeparateColor')
        link(light, channels.inputs[0])
        color = nodes.new('ShaderNodeVectorMath')
        color.operation = 'SCALE'
        color.inputs[0].default_value = tint
        link(channels.outputs[2], color.inputs['Scale'])
        light = color.outputs[0]
    link(light, surface.inputs['Emission Color'])
    surface.inputs['Emission Strength'].default_value = strength
    if normal:
        n = nodes.new('ShaderNodeNormalMap')
        n.inputs['Strength'].default_value = .54
        link(texture(normal, True), n.inputs['Color'])
        link(n.outputs[0], surface.inputs['Normal'])
    if roughness:
        link(texture(roughness, True), surface.inputs['Roughness'])
    return material


def headset(folder, obj):
    folder = Path(folder)
    tex = folder/'textures'
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=str(folder/'source/PlaystationVR.fbx'), use_image_search=False)
    imported = set(bpy.data.objects)-before
    parts = {o.name: o for o in imported}
    # Copy only the wearable and the two Move wands. No sensor bar.
    for i, x in enumerate([-.097, .155, .264]):
        part = 'SensorAndController' if i else 'HeadBand'
        source = parts['PlaystationVR_Controller' if i else 'PlaystationVR_Headband']
        mesh = source.data.copy()
        mesh.transform(source.matrix_world)
        low = Vector(tuple(map(min, zip(*(v.co for v in mesh.vertices)))))
        high = Vector(tuple(map(max, zip(*(v.co for v in mesh.vertices)))))
        centre = (low+high)*.5
        centre.z = low.z
        mesh.transform(Matrix.Scale(1.86 if i else 1.21, 4) @ Matrix.Translation(-centre))
        mesh.materials.clear()
        name = f'Move • player {i}' if i else 'PS VR • original'
        prefix = 'PlaystationVR_'+part+'_'
        mat = finish(name, tex/(prefix+('AlbedoTr.png' if i else 'AlbedoTransparency.png')),
                     tex/(prefix+'Emission.png'), 3.2, tex/(prefix+'Normal.png'),
                     tint=[None, (1, .07, .38), (.05, .6, 1)][i])
        mesh.materials.append(mat)
        mesh.name = name
        obj(name, mesh, (x, 0 if i else -.046, .516 if i else .494),
            (0, 0, [.16, -.09, .12][i]))
    for o in imported:
        data = o.data
        bpy.data.objects.remove(o, do_unlink=True)
        if isinstance(data, bpy.types.Mesh) and not data.users:
            bpy.data.meshes.remove(data)


def console(folder, mesh, rubber, silver, brass):
    # This Assimp export uses nested transforms, Y up, one shared index
    # per corner and one polylist per mesh. Read only the DAE in the ZIP.
    folder = Path(folder)
    with zipfile.ZipFile(folder/'source/model.zip') as archive:
        scene = ET.fromstring(archive.read('model/model.dae'))
    for el in scene.iter():
        el.tag = el.tag.split('}')[-1]
    shapes = {g.get('id'): g.find('mesh') for g in scene.findall('library_geometries/geometry')}
    tex = folder/'textures'
    shell = finish('PS4 • graphite', tex/'Shell_albedo.jpeg', tex/'Shell_emissive.jpeg',
                   4, tex/'Shell_normal.png', tex/'Shell_roughness.jpeg')
    materials = {'Shell': shell, 'Optical_Copper': brass, 'Silver': silver, 'Optical_Silver': silver}

    def visit(node, transform):
        for child in node.findall('node'):
            rows = list(map(float, child.findtext('matrix').split()))
            world = transform @ Matrix([rows[i:i+4] for i in range(0, 16, 4)])
            for ref in child.findall('instance_geometry'):
                kind = ref.find('.//instance_material').get('target')[1:]
                if kind == 'Invisible':
                    continue
                shape = shapes[ref.get('url')[1:]]
                data = {s.get('id'): list(map(float, s.findtext('float_array').split())) for s in shape.findall('source')}
                poly = shape.find('polylist')
                assert all(i.get('offset') == '0' for i in poly.findall('input'))
                assert all(n == '3' for n in poly.findtext('vcount').split())
                points = data[shape.find('vertices/input').get('source')[1:]]
                verts = []
                for p in zip(*[iter(points)]*3):
                    x, y, z = world @ Vector(p)
                    verts.append(((z+1.455)*.01, (x-1.87)*.01-.012, .105+(y-.17)*.01))
                faces = list(zip(*[iter(map(int, poly.findtext('p').split()))]*3))
                ob = mesh('PS4 • '+kind, verts, faces, materials.get(kind, rubber))
                if kind == 'Shell':
                    coords = data[poly.find("input[@semantic='TEXCOORD']").get('source')[1:]]
                    uv = ob.data.uv_layers.new()
                    for loop in ob.data.loops:
                        start = 2*loop.vertex_index
                        uv.data[loop.index].uv = coords[start:start+2]
            visit(child, world)
    visit(scene.find('library_visual_scenes/visual_scene'), Matrix.Identity(4))


def quest3(folder, obj, ink, z):
    """The MAX export has groups and UVs, with separate numbered colour maps."""
    from tempfile import TemporaryDirectory
    folder = Path(folder)
    before = set(bpy.data.objects)
    with TemporaryDirectory() as work:
        path = Path(work)/'visor.obj'
        with zipfile.ZipFile(folder/'source/oculus quest 3.zip') as archive:
            path.write_bytes(archive.read('oculus quest 3.obj').replace(b'mtllib ', b'# '))
        bpy.ops.wm.obj_import(filepath=str(path), use_split_groups=True)
    maps = {'Object004': '6.jpg', 'Object005': '5.jpg', 'Object006': '3.jpg',
            'Object009': '1.jpg', 'Object001': 'H710826f4db074d2a955f6f1de8a64775Z.jpg',
            'Object016': 'H710826f4db074d2a955f6f1de8a64775Z.jpg'}
    for part in set(bpy.data.objects)-before:
        data = part.data
        data.transform(part.matrix_world)
        data.materials.clear()
        if part.name in maps:
            mat = bpy.data.materials.new('Quest 3 • '+part.name)
            tex = mat.node_tree.nodes.new('ShaderNodeTexImage')
            tex.image = bpy.data.images.load(str(folder/'textures'/maps[part.name]), check_existing=True)
            if not tex.image.packed_file:
                tex.image.pack()
            shader = mat.node_tree.nodes.get('Principled BSDF')
            mat.node_tree.links.new(tex.outputs['Color'], shader.inputs['Base Color'])
            shader.inputs['Roughness'].default_value = .37
        else:
            mat = ink
        data.materials.append(mat)
        hand = part.name == 'Object009'
        # Lay the pair on their pad to the right of the headset.
        if hand:
            for v in data.vertices:
                v.co.x += -49 if v.co.x > 0 else 49
        data.transform(Matrix.Scale(.00165 if hand else .00148, 4))
        obj('Quest 3 • '+part.name, data, (.30, -.31, z+.026) if hand else (-.258, -.447, z+.022))
        bpy.data.objects.remove(part, do_unlink=True)


def quest3s(folder, obj, white, black, trim, z):
    """Keep the headset parts. Exclude unrelated meshes in the FBX scene."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.fbx(filepath=str(Path(folder)/'quest-3s-model.fbx'), use_image_search=False)
    parts = set(bpy.data.objects)-before
    materials = {8: black, 10: white, 12: black, 14: white, 28: white, 30: white,
                 32: black, 34: white, 54: trim}
    for key, material in materials.items():
        part = next(p for p in parts if p.name == f'Object_{key}')
        data = part.data.copy()
        data.transform(Matrix.Scale(.018, 4) @ part.matrix_world)
        data.materials.clear()
        data.materials.append(material)
        obj(f'Quest 3S • {key}', data, (-.245, -.434, z-.002))
    for part in parts:
        data = part.data
        bpy.data.objects.remove(part, do_unlink=True)
        if isinstance(data, bpy.types.Mesh) and not data.users:
            bpy.data.meshes.remove(data)


def touch_pair(folder, obj, white, z):
    """Stand the supplied right-hand scan on the charging rail, then mirror it."""
    from math import radians
    from tempfile import TemporaryDirectory
    name = 'Q3_controller_full_100k_right'
    with TemporaryDirectory() as work:
        path = Path(work)/'right.stl'
        with zipfile.ZipFile(Path(folder)/(name+'.zip')) as archive:
            path.write_bytes(archive.read(name+'.stl'))
        bpy.ops.wm.stl_import(filepath=str(path))
    source = bpy.context.object
    right = source.data
    basis = Matrix(((0,-1,0), (0,0,1), (-1,0,0)))
    right.transform(Matrix.Scale(.00172,4) @ Matrix.Rotation(radians(-54),4,'X') @ basis.to_4x4())
    low = Vector(tuple(map(min, zip(*(v.co for v in right.vertices)))))
    high = Vector(tuple(map(max, zip(*(v.co for v in right.vertices)))))
    centre = (low+high)*.5
    centre.z = low.z
    right.transform(Matrix.Translation(-centre))
    right.materials.clear()
    right.materials.append(white)
    for poly in right.polygons:
        poly.use_smooth = True
    right.name = 'Touch Plus • right'
    left = right.copy()
    left.name = 'Touch Plus • left'
    left.transform(Matrix.Diagonal((-1.,1.,1.,1.)))
    left.flip_normals()
    for sign, data in [(-1, left), (1, right)]:
        obj(data.name, data, (.30+sign*.106, -.505, z+.042), (0,0,sign*.23))
    bpy.data.objects.remove(source, do_unlink=True)
