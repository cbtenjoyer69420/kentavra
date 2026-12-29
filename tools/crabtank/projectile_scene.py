"""blender -b --factory-startup --python-exit-code 1 -P projectile_scene.py -- <decoded folder>"""
import json
import sys
from pathlib import Path

import bpy
import numpy as np
from mathutils import Vector

root = Path(sys.argv[sys.argv.index('--')+1]).resolve()
manifest = json.loads((root/'Manifest.json').read_text(encoding='utf-8'))
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.render.resolution_x, scene.render.resolution_y = 1440, 960
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = 'PNG'
scene.display.shading.light = 'STUDIO'
scene.display.shading.studio_light = 'paint.sl'
scene.display.shading.color_type = 'OBJECT'
scene.display.shading.show_cavity = True
scene.display.shading.cavity_type = 'BOTH'
scene.display.shading.show_specular_highlight = True
scene.view_settings.view_transform = 'Standard'
scene.world = bpy.data.worlds.new('Studio')
scene.world.color = (.015, .023, .035)
scene.render.filepath = str(root/'Mesh-preview.png')
scene.render.film_transparent = False
cam = bpy.data.objects.new('Overview', bpy.data.cameras.new('Overview'))
scene.collection.objects.link(cam)
cam.data.type = 'ORTHO'
cam.data.ortho_scale = 12.6
cam.location = (6, -18, 8)
cam.rotation_euler = (-cam.location).to_track_quat('-Z', 'Y').to_euler()
scene.camera = cam
rot = cam.rotation_euler.to_quaternion()
groups = {}
for label in ['01  Projectiles', '02  Impact layers', '03  Muzzle layers', 'Labels']:
    groups[label] = bpy.data.collections.new(label)
    scene.collection.children.link(groups[label])


def label(body, x, y, size, color):
    data = bpy.data.curves.new(body, 'FONT')
    data.body, data.align_x, data.align_y = body, 'CENTER', 'CENTER'
    data.size = size
    obj = bpy.data.objects.new(body, data)
    groups['Labels'].objects.link(obj)
    obj.location = rot @ Vector((x, y, 1.5))
    obj.rotation_euler = cam.rotation_euler
    obj.color = (*color, 1)
    obj.hide_select = True


def swizzle(coords):
    return np.column_stack((coords[:, 0], -coords[:, 2], coords[:, 1])).astype('f')


names = ['BulletShtr', 'BulletWashTub00', 'BulletCmn', 'Splash01',
         'Sphere00', 'Circle01', 'Crown01pro', 'Ripple01',
         'Crown03Pro', 'Circle02', 'Spiral00Lite', 'Circle00']
label('CHARIOT    /    PROJECTILE MESHES', 0, 3.79, .29, (.95, .78, .30))
for i, name in enumerate(names):
    data = np.load(root/'Meshes'/(name+'.npz'))
    xyz = swizzle(data['_p0'])
    faces = data['faces'].astype(int)
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(xyz.tolist(), [], faces.tolist())
    mesh.update()
    assert len(mesh.polygons) == manifest['meshes'][name]['triangles']
    for attr in ['_u0', '_u1']:
        if attr in data:
            uv = mesh.uv_layers.new(name=attr)
            uv.data.foreach_set('uv', data[attr][faces].reshape(-1))
    if '_c0' in data:
        col = mesh.color_attributes.new(name='_c0', type='FLOAT_COLOR', domain='POINT')
        col.data.foreach_set('color', data['_c0'].reshape(-1))
    mesh.polygons.foreach_set('use_smooth', [True]*len(faces))
    if 'samples' not in data:
        mesh.normals_split_custom_set_from_vertices(swizzle(data['_n0']).tolist())
    obj = bpy.data.objects.new(name, mesh)
    list(groups.values())[0 if i < 3 else 1 if i < 8 else 2].objects.link(obj)
    obj.color = (.60, .69, .76, 1)
    obj['Source effects'] = ', '.join(k for k, e in manifest['effects'].items()
                                     if any(em['model'] == name for em in e['emitters']))
    if 'samples' in data:
        obj.shape_key_add(name='Basis')
        for column, coords in enumerate(data['samples']):
            key = obj.shape_key_add(name=f'Column {column:02}')
            key.data.foreach_set('co', swizzle(coords).reshape(-1))
        obj['Vertex texture'] = manifest['meshes'][name]['vertex_texture']
    x, y = 3.09*(i % 4 - 1.5), 2.40*(1-i//4)+.15
    # Move objects for presentation. Keep all vertex data at its original scale.
    obj.location = rot @ Vector((x, y, 0)) - Vector((xyz.min(0)+xyz.max(0))*.5)
    label(name, x, y-1.03, .173, (.87, .91, .97))

for path in sorted((root/'Textures').glob('*.png')):
    image = bpy.data.images.load(str(path))
    image.colorspace_settings.name = 'Non-Color'
    image.use_fake_user = True
    image.pack()
for area in bpy.context.screen.areas:
    if area.type == 'VIEW_3D':
        space = area.spaces.active
        space.region_3d.view_perspective = 'CAMERA'
        space.overlay.show_overlays = False
        space.shading.color_type = 'OBJECT'
bpy.context.view_layer.objects.active = bpy.data.objects['BulletShtr']
bpy.context.view_layer.objects.active.select_set(True)
bpy.ops.wm.save_as_mainfile(filepath=str(root/'Chariot-projectiles.blend'))
bpy.ops.render.render(write_still=True)
