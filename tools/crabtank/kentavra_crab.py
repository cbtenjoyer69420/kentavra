"""File > Export > Kentavra Crab Tank. Run after importing Wsp_Chariot in Blender."""
import json
import math
from pathlib import Path
from struct import pack
import bpy
from bpy_extras.io_utils import ExportHelper
import numpy as np

bl_info = {"name": "Kentavra Crab Tank", "author": "Kentavra", "version": (1, 0, 0),
           "blender": (4, 4, 0), "category": "Import-Export"}

# Coordinates in shoulder spans, as in the KRG editor. Each KSP image carries
# its own pivot and signed depth relative to that pivot, in bake pixels.
DIRECTIONS = 16
SCALE = 1.25
AXES = np.array([-1., -1., 1.]) * SCALE


def texture(name):
    image = bpy.data.images["M_Body_" + name]
    w, h = image.size
    pixels = np.empty(w*h*4, np.float32)
    image.pixels.foreach_get(pixels)
    return pixels.reshape(h, w, 4)


def parts():
    arm = bpy.data.objects["Wsp_Chariot"]
    pivots = {b.name: np.array(arm.matrix_world @ b.head_local)*AXES for b in arm.data.bones}
    pivots["Cannon"] = pivots["Muzzle_Cannon"] - [0, .39, 0]
    chunks = {}
    for name in ("BodyCrab", "Scissors"):
        obj = bpy.data.objects[name + "__M_Body"]
        mesh = obj.data
        mesh.calc_loop_triangles()
        xyz = np.array([obj.matrix_world @ v.co for v in mesh.vertices])*AXES
        normal = obj.matrix_world.to_3x3().inverted().transposed()
        ns = np.array([(normal @ n.vector).normalized() for n in mesh.corner_normals])*AXES/SCALE
        uv = np.array([u.uv for u in mesh.uv_layers.active.data])
        groups = [obj.vertex_groups[max(v.groups, key=lambda g: g.weight).group].name
                  for v in mesh.vertices]
        # The short barrel is rigidly skinned to the shell. Split its connected
        # islands at the cannon socket, keeping the eye stalks on the chassis.
        parent = list(range(len(xyz)))

        def root(i):
            while parent[i] != i:
                parent[i] = parent[parent[i]]
                i = parent[i]
            return i

        for edge in mesh.edges:
            a, b = edge.vertices
            parent[root(a)] = root(b)
        islands = {}
        for i, group in enumerate(groups):
            if group == "ScaleJoint":
                islands.setdefault(root(i), []).append(i)
        for indices in islands.values():
            x, y, z = (xyz[indices]/SCALE).T
            if abs(x).max() < .24 and y.min() > .45 and z.max() < .48:
                for i in indices:
                    groups[i] = "Cannon"
        for t in mesh.loop_triangles:
            idx = list(t.vertices)
            g = [groups[i] for i in idx]
            key = g[1] if g[1] == g[2] else g[0]
            loops = list(t.loops)
            chunks.setdefault(key, []).append(np.column_stack(
                (xyz[idx]-pivots[key], ns[loops], uv[loops])))
    return pivots, {k: np.array(v) for k, v in chunks.items()}


def bake(tris, yaw, pitch, maps, team, ppu):
    """Orthographic triangle rasterization, including the hidden back of each limb."""
    s, c = math.sin(yaw), math.cos(yaw)
    t, u = math.sin(pitch), math.cos(pitch)
    axes = np.array([[-c, s, 0], [s*t, c*t, -u], [s*u, c*u, t]])
    coords = tris[:, :, :3] @ axes.T * ppu
    origin = np.floor(coords[:, :, :2].min(axis=(0, 1))).astype(int)
    coords[:, :, :2] -= origin
    width, height = np.ceil(coords[:, :, :2].max(axis=(0, 1))).astype(int)
    depth = np.full(width*height, -np.inf)
    pixels = np.zeros((height*width, 4), np.uint8)
    alb, mask, ao = maps
    for start in range(0, len(tris), 512):
        p = coords[start:start+512]
        a, b, d = p.transpose(1, 0, 2)
        b, d = b-a, d-a
        det = b[:, 0]*d[:, 1]-b[:, 1]*d[:, 0]
        lo = np.floor(p[:, :, :2].min(axis=1)).astype(int)
        size = np.ceil(p[:, :, :2].max(axis=1)).astype(int)-lo
        n = np.where(abs(det) > 1e-7, size[:, 0]*size[:, 1], 0)
        i = np.repeat(np.arange(len(n)), n)
        r = np.arange(len(i))-np.repeat(n.cumsum()-n, n)
        x = lo[i, 0]+r % size[i, 0]
        y = lo[i, 1]+r // size[i, 0]
        dx, dy = x+.5-a[i, 0], y+.5-a[i, 1]
        f = (dx*d[i, 1]-dy*d[i, 0])/det[i]
        g = (dy*b[i, 0]-dx*b[i, 1])/det[i]
        z = a[i, 2]+f*b[i, 2]+g*d[i, 2]
        pos = y*width+x
        inside = (f >= -1e-6) & (g >= -1e-6) & (f+g <= 1.000001)
        np.maximum.at(depth, pos[inside], z[inside])
        keep = inside & (z == depth[pos])
        pos = pos[keep]
        weights = np.stack((1-f-g, f, g), axis=1)[keep]
        data = np.einsum("ij,ijk->ik", weights, tris[start+i[keep], :, 3:])
        normal = data[:, :3] @ axes.T
        ix, iy = ((data[:, 3:] % 1)*alb.shape[0]).astype(int).T
        tint = mask[iy, ix, :1]
        base = np.maximum(alb[iy, ix, :3], 0)**(1/2.2)
        base = base*(1-tint) + team*tint
        shade = .53+.62*np.maximum(0, normal @ [-.42, -.72, .55])
        gloss = np.maximum(0, normal @ [-.24, -.42, .875])**22
        rgb = base*shade[:, None]*(.58+.55*ao[iy, ix, :1])+.4*gloss[:, None]
        pixels[pos, :3] = np.clip(rgb*255, 0, 255)
        pixels[pos, 3] = np.clip(np.rint(z[keep])+128, 1, 255)
    return pack("<HHhh", width, height, *origin)+pixels.tobytes()


def skeleton():
    # (name, parent, legacy art, flags)   1 = aim, 2 = steer gait with velocity
    tree = [("ScaleJoint", None, 9, 0), ("Tail0", "ScaleJoint", 9, 0),
            ("Cannon", "ScaleJoint", 10, 1)]
    for side in "LR":
        for leg in range(2):
            name = f"Leg{leg}_{side}_"
            tree.extend([(name+"0", "ScaleJoint", 6+leg, 2), (name+"1", name+"0", 4+leg, 2)])
        name = f"Claw_{side}_"
        for j in range(4):
            tree.append((name+str(j), name+str(j-1) if j else "ScaleJoint",
                         10+min(j, 1)*2+int(side == "R"), int(j > 0)))
    return tree


def gait_tracks(source, pivots, tree):
    """Sample the original FSKA curves. The Blender importer keys frame zero only."""
    from bisect import bisect_right
    from mathutils import Euler
    import sys
    from importlib import import_module
    package = next((name for name in sys.modules if name.endswith(".io_scene_bfres")),
                   "io_scene_bfres")
    module = import_module(package + ".bfrespy.res_file")
    with source.open("rb") as stream:
        model = module.ResFile(stream)
    bones = model.models["Wsp_Chariot"].skeleton.bones
    axes = np.array([[-1., 0, 0], [0, 0, 1], [0, 1, 0]])

    def matrix(values):
        return np.array(Euler(values[:3], "XYZ").to_matrix())

    def sample(bone, frame):
        angles = list(bone.base_data.rotate)
        for curve in bone.curves:
            if curve.anim_data_offset not in (32, 36, 40):
                continue
            i = max(0, bisect_right(curve.frames, frame) - 1)
            a, b, c, d = curve.keys[i]
            t = 0 if i+1 == len(curve.frames) else (
                (frame-curve.frames[i])/(curve.frames[i+1]-curve.frames[i]))
            angles[(curve.anim_data_offset-32)//4] = curve.offs + curve.scale*(a+t*(b+t*(c+t*d)))
        return matrix(angles)

    # Keep the gun sockets fixed to the player's aim. Include the root pitch in
    # both legs of the chain so the front and rear feet land on the same plane.
    legs = [(key, parent) for key, parent, _, flag in tree if flag == 2]
    tracks = []
    for name in ("Wait", "WalkF", "WalkB", "WalkL", "WalkR"):
        clip = model.skeletal_anims[name]
        anim = {bone.name: bone for bone in clip.bone_anims}
        count = 1 if name == "Wait" else 28
        frames = []
        for i in range(count):
            at = i*clip.frame_cnt/count
            current = {"ScaleJoint": sample(anim["Skl_Root"], at)}
            rest = {"ScaleJoint": np.eye(3)}
            frame = {}
            for key, parent in legs:
                rest[key] = rest[parent] @ matrix(bones[key].rotation)
                current[key] = current[parent] @ sample(anim[key], at)
                parent_rot = axes @ current[parent] @ rest[parent].T @ axes.T
                rotation = axes @ current[key] @ rest[key].T @ axes.T
                frame[key] = (parent_rot @ (pivots[key]-pivots[parent]), rotation)
            frames.append(frame)
        tracks.append(frames)
    return tracks


def surface(tris, maps, team, ppu):
    """Sample all faces, including the undersides exposed when a foot lifts."""
    points, colors = [], []
    alb, mask, ao = maps
    for triangle in tris:
        a, b, c = triangle
        edges = np.diff(triangle[[0, 1, 2, 0], :3], axis=0)
        n = max(1, math.ceil(np.linalg.norm(edges, axis=1).max()*ppu*1.35))
        i, j = np.triu_indices(n+1)
        v = a + (b-a)*(i[:, None]/n) + (c-a)*((n-j[:, None])/n)
        points.append(np.rint(v[:, :3]*ppu).astype(int))
        ix, iy = ((v[:, 6:] % 1)*alb.shape[0]).astype(int).T
        tint = mask[iy, ix, :1]
        base = np.maximum(alb[iy, ix, :3], 0)**(1/2.2)
        # One light across the whole surface avoids seams between sprite views.
        shade = .61+.55*np.maximum(0, v[:, 3:6] @ [-.32, .46, .83])
        rgb = (base*(1-tint)+team*tint)*shade[:, None]*(.58+.55*ao[iy, ix, :1])
        colors.append(np.clip(rgb*255, 0, 255))
    xyz, ids, counts = np.unique(np.vstack(points), axis=0, return_inverse=True, return_counts=True)
    rgb = np.column_stack([np.bincount(ids.ravel(), weights=v)/counts for v in np.vstack(colors).T])
    if len(xyz) > 65535 or np.max(np.abs(xyz)) > 127:
        raise ValueError("Joint surface exceeds KGA1 limits")
    return pack("<H", len(xyz)) + np.column_stack((xyz, np.rint(rgb))).astype(np.uint8).tobytes()


def gait_data(tree, tracks, surfaces):
    # KGA1 follows the depth images. Per moving joint: rest, then F/B/L/R.
    # Store local corrections relative to the editable forward track in KRG.
    data = bytearray(pack("<4sB", b"KGA1", len(tracks[1])))
    for key, _, _, flag in tree:
        if flag != 2:
            continue
        for track in tracks:
            for i, frame in enumerate(track):
                offset, rotation = frame[key]
                delta = offset - (offset if track is tracks[0] else tracks[1][i][key][0])
                data.extend(np.rint(np.r_[delta*100, rotation.ravel()*10000]).astype("<i2").tobytes())
        data.extend(surfaces[key])
    return data


def write_motion(pba, tree, pivots, tracks):
    anim = pba/"Animations"
    anim.mkdir(parents=True, exist_ok=True)
    (pba/"pose.krg").write_bytes(rig(tree, pivots, tracks[0]))
    for name, ms, count in (("idle", 160, 16), ("walk", 32, 28), ("run", 20, 28)):
        motion = tracks[0] if name == "idle" else tracks[1]
        (anim/(name+".krg")).write_bytes(rig(tree, pivots, motion, count, ms))


def rig(tree, pivots, motion, count=1, ms=1000):
    data = pack("<4sBB", b"KRG1", len(tree), count)
    ids = {None: 0}
    for i, (key, parent, art, flags) in enumerate(tree):
        data += pack("<BB24s", ids[parent], art, key.encode())
        ids[key] = i+1
    for frame in range(count):
        data += pack("<H", ms)
        phase = frame*math.tau/count
        positions = {None: np.zeros(3)}
        for key, parent, art, flags in tree:
            p = pivots[key].copy()
            p[2] += .025*math.sin(phase*(2 if len(motion)>1 else 1))
            if flags & 2:
                p = positions[parent] + motion[frame % len(motion)][key][0]
            if key.startswith("Claw"):
                p[0] += (-1 if "_L_" in key else 1)*(.18 if flags else .06)
                p[2] += .045*math.sin(phase + (math.pi if "_L_" in key else 0))
            positions[key] = p
            data += pack("<3h", *np.rint((p-positions[parent])*100).astype(int))
    return data


def export(folder, team=(1., .835, .025), low=False, source=None):
    ppu = 24 if low else 64
    pivots, meshes = parts()
    tree = skeleton()
    maps = [texture(name) for name in ("Alb", "Tcl", "Ao")]
    pba = folder/"PBA"
    tracks = gait_tracks(source or Path(bpy.path.abspath("//Wsp_Chariot.bfres")), pivots, tree)
    write_motion(pba, tree, pivots, tracks)
    manifest = folder / "mod.json"
    if not manifest.exists():
        manifest.write_text(json.dumps({
            "name": "CrabTank Low" if low else "CrabTank",
            "version": "1.0.0", "author": "",
            "description": ("Low-resolution" if low else "Standard-resolution") +
                           " four-legged suit with pilot-selected weapons."
        }, indent=2) + "\n", encoding="utf-8")
    (pba/"suit.txt").write_text("base=heavy\nmodel=1\nlegs=4\nloadout=pilot\n"
                               "speed=110\narmor=140\nenergy=135\n", encoding="ascii")
    (folder/"Resources").mkdir(exist_ok=True)
    with (pba/"parts.ksp").open("wb") as out:
        out.write(pack("<4sBBH", b"KSP1", len(tree), DIRECTIONS, ppu))
        surfaces = {}
        for key, parent, art, flags in tree:
            print("Baking", key, flush=True)
            out.write(pack("<B", flags))
            for elevation in range(3):
                for i in range(DIRECTIONS):
                    out.write(bake(meshes[key], i*math.tau/DIRECTIONS,
                                   elevation*math.pi/8, maps, np.array(team), ppu))
            if flags == 2:
                surfaces[key] = surface(meshes[key], maps, np.array(team), ppu)
        out.write(gait_data(tree, tracks, surfaces))


class ExportCrab(bpy.types.Operator, ExportHelper):
    bl_idname = "export_scene.kentavra_crab"
    bl_label = "Export Kentavra Crab Tank"
    filename_ext = ".ksp"
    source: bpy.props.StringProperty(name="Animation source", subtype="FILE_PATH",
                                     default="//Wsp_Chariot.bfres")
    low: bpy.props.BoolProperty(name="Terra Nova resolution", default=False)
    team: bpy.props.FloatVectorProperty(name="Paint", subtype="COLOR_GAMMA",
                                       min=0, max=1, default=(1., .835, .025))

    def execute(self, context):
        path = Path(self.filepath)
        folder = path.parent / path.stem
        if folder.exists() and (not folder.is_dir() or any(folder.iterdir())):
            self.report({"ERROR"}, "Choose a new mod name to keep existing edits")
            return {"CANCELLED"}
        source = Path(bpy.path.abspath(self.source))
        if not source.is_file():
            self.report({"ERROR"}, "Select Wsp_Chariot.bfres as the animation source")
            return {"CANCELLED"}
        export(folder, self.team, self.low, source)
        self.report({"INFO"}, f"Exported {folder}")
        return {"FINISHED"}


def menu(self, context):
    self.layout.operator(ExportCrab.bl_idname, text="Kentavra Crab Tank (mod folder)")


def register():
    bpy.utils.register_class(ExportCrab)
    bpy.types.TOPBAR_MT_file_export.append(menu)


def unregister():
    bpy.types.TOPBAR_MT_file_export.remove(menu)
    bpy.utils.unregister_class(ExportCrab)


if __name__ == "__main__":
    register()
