"""Bake a saved mesh into the eight directional PBA sprite slots in Mod Studio."""
import json
import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector

folder = Path(sys.argv[sys.argv.index("--") + 1])


def load_meshes(path):
    if path.suffix.lower() == ".blend":
        bpy.ops.wm.open_mainfile(filepath=str(path), load_ui=False, use_scripts=False)
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        importer = {
            ".obj": bpy.ops.wm.obj_import,
            ".fbx": bpy.ops.import_scene.fbx,
            ".glb": bpy.ops.import_scene.gltf,
            ".gltf": bpy.ops.import_scene.gltf,
            ".ply": bpy.ops.wm.ply_import,
            ".stl": bpy.ops.wm.stl_import,
        }[path.suffix.lower()]
        importer(filepath=str(path))
    meshes = [obj for obj in bpy.context.view_layer.objects
              if obj.type == 'MESH' and obj.visible_get() and not obj.hide_render]
    if not meshes:
        raise ValueError("No visible mesh objects. Show the part in the active view layer and enable rendering.")
    return meshes


def bake(objects, job):
    if not objects:
        raise ValueError("Select a mesh or choose All visible meshes.")
    # Evaluate the saved pose and modifiers once. Leave source cameras, world,
    # lights and compositor out of the new, unsaved scene.
    graph = bpy.context.evaluated_depsgraph_get()
    scene = bpy.data.scenes.new("Kentavra part")
    points = []
    for obj in objects:
        evaluated = obj.evaluated_get(graph)
        mesh = bpy.data.meshes.new_from_object(evaluated, depsgraph=graph)
        if not mesh.polygons:
            continue
        part = bpy.data.objects.new("Part", mesh)
        scene.collection.objects.link(part)
        part.matrix_world = evaluated.matrix_world.copy()
        for i, slot in enumerate(evaluated.material_slots):
            if slot.material and i < len(mesh.materials):
                mesh.materials[i] = slot.material
        if not mesh.materials:
            mat = bpy.data.materials.new("Surface")
            mat.diffuse_color = obj.color
            mesh.materials.append(mat)
        points.extend(part.matrix_world @ Vector(corner) for corner in evaluated.bound_box)
    if not points:
        raise ValueError("The selected mesh has no faces.")
    bpy.context.window.scene = scene
    low = Vector(tuple(min(p[i] for p in points) for i in range(3)))
    high = Vector(tuple(max(p[i] for p in points) for i in range(3)))
    center = (low + high) * .5
    size = (high - low).length
    if size < 1e-7:
        raise ValueError("The model has no visible extent.")

    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 16
    scene.cycles.max_bounces = 2
    scene.cycles.use_denoising = False
    scene.render.use_persistent_data = True
    scene.render.resolution_x = scene.render.resolution_y = job["size"]
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA'
    scene.render.image_settings.color_depth = '8'
    scene.render.film_transparent = True
    scene.view_settings.view_transform = 'Standard'
    scene.world = bpy.data.worlds.new("Fill")
    scene.world.color = (.55, .55, .55)
    sun = bpy.data.objects.new("Key", bpy.data.lights.new("Key", 'SUN'))
    scene.collection.objects.link(sun)
    sun.data.energy = 2.3
    sun.data.angle = math.radians(12)
    camera = bpy.data.objects.new("Direction", bpy.data.cameras.new("Direction"))
    scene.collection.objects.link(camera)
    scene.camera = camera
    camera.data.type = 'ORTHO'
    camera.data.clip_start = size * .01
    camera.data.clip_end = size * 8
    # Default Blender front is -Y. Kentavra proceeds clockwise to the right.
    for i in range(8):
        angle = i * math.pi / 4
        eye = Vector((math.sin(angle), -math.cos(angle), 0))
        right = Vector((math.cos(angle), math.sin(angle), 0))
        camera.location = center + eye * (2 * size)
        camera.rotation_euler = (-eye).to_track_quat('-Z', 'Y').to_euler()
        width = 2 * max(abs((p - center).dot(right)) for p in points)
        camera.data.ortho_scale = max(width, high.z - low.z, size * .01) * 1.08
        sun.rotation_euler = (right * .55 - eye - Vector((0, 0, 1.2))).to_track_quat('-Z', 'Y').to_euler()
        scene.render.filepath = str(folder / f"{i}.png")
        bpy.ops.render.render(write_still=True)


def main():
    job = json.loads((folder / "job.json").read_text(encoding="utf-8-sig"))
    meshes = load_meshes(Path(job["path"]))
    if "names" not in job:
        data = {"objects": [o.name for o in meshes],
                "selected": [o.name for o in meshes if o.select_get()]}
        (folder / "objects.json").write_text(json.dumps(data), encoding="utf-8")
        return
    names = set(job["names"])
    selected = [o for o in meshes if o.name in names]
    if len(selected) != len(names):
        raise ValueError("The source has changed. Reopen the model and select the part again.")
    bake(selected, job)


try:
    main()
except Exception as exc:
    (folder / "error.txt").write_text(str(exc), encoding="utf-8")
    raise
