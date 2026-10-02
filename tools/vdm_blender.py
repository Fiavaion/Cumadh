"""Blender side of tools/vdm_validate.py (PRD M4 must: vector displacement and normal map
validation). Runs inside Blender:

    blender -b --factory-startup --python tools/vdm_blender.py -- --assets DIR --mode MODE

Modes:
  cycles   convert vdm.pfm to vdm.exr; displace low.obj (Subdivision Surface modifier,
           Catmull-Clark, the asset's levels, "Keep Corners" UVs, limit surface off) with
           Cycles true displacement through the Vector Displacement node (space Tangent,
           midlevel 0, scale 1); render the Position pass from 14 orthographic views and
           measure every rendered point's distance to high.obj, in % of high.obj's
           bounding-box diagonal. A control render at scale 0 shows the undisplaced error.
  normal   bake a tangent space normal map of high.obj onto the subdivided low.obj with
           Cycles (selected to active, cage extrusion = the asset's cage), and compare it
           with normal.pfm in 8-bit steps (LSB).
  measure  measure Arnold's renders (arnold_view*.exr, P and Z AOVs) the same way.
Each mode writes <mode>_result.json into the assets folder.
"""

import json
import math
import os
import sys

import bpy
import numpy as np
import OpenImageIO as oiio
from mathutils import Vector
from mathutils.bvhtree import BVHTree

VIEWS = [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)] + [
    (x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)
]
RESOLUTION = 384
ORTHO_SCALE = 2.8


def arguments():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    options = {"--assets": None, "--mode": "cycles"}
    for i in range(0, len(argv) - 1, 2):
        options[argv[i]] = argv[i + 1]
    return os.path.abspath(options["--assets"]), options["--mode"]


def read_pfm(path):
    with open(path, "rb") as f:
        kind = f.readline().strip()
        width, height = (int(v) for v in f.readline().split())
        scale = float(f.readline())
        channels = 3 if kind == b"PF" else 1
        data = np.frombuffer(f.read(), dtype="<f4" if scale < 0 else ">f4")
    # PFM rows run bottom to top: flip so row 0 is the top, as in EXR.
    return data.reshape(height, width, channels)[::-1].copy()


def write_exr(path, pixels):
    height, width, channels = pixels.shape
    out = oiio.ImageOutput.create(path)
    out.open(path, oiio.ImageSpec(width, height, channels, oiio.FLOAT))
    out.write_image(np.ascontiguousarray(pixels, dtype=np.float32))
    out.close()


def read_exr_channels(path):
    """Every channel of every part (Blender writes one part per pass)."""
    image = oiio.ImageInput.open(path)
    channels = {}
    part = 0
    while image.seek_subimage(part, 0):
        pixels = image.read_image(oiio.FLOAT)
        for i, name in enumerate(image.spec().channelnames):
            channels[name] = pixels[:, :, i]
        part += 1
    image.close()
    return channels


def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_obj(path, name):
    bpy.ops.wm.obj_import(filepath=path, forward_axis="Y", up_axis="Z")
    obj = bpy.context.selected_objects[0]
    obj.name = name
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.shade_smooth()
    return obj


def subdivide(obj, levels):
    mod = obj.modifiers.new("Subdivision", "SUBSURF")
    mod.subdivision_type = "CATMULL_CLARK"
    mod.levels = levels
    mod.render_levels = levels
    mod.uv_smooth = "PRESERVE_CORNERS"
    mod.boundary_smooth = "PRESERVE_CORNERS"
    mod.use_limit_surface = False
    mod.use_creases = False
    mod.use_custom_normals = False
    return mod


def reference_tree(high):
    mesh = high.data
    vertices = [v.co.copy() for v in mesh.vertices]
    polygons = [list(p.vertices) for p in mesh.polygons]
    lows = np.min(np.array([tuple(v) for v in vertices]), axis=0)
    highs = np.max(np.array([tuple(v) for v in vertices]), axis=0)
    diagonal = float(np.linalg.norm(highs - lows))
    return BVHTree.FromPolygons(vertices, polygons), diagonal


def distances(tree, points):
    out = np.empty(len(points))
    for i, p in enumerate(points):
        nearest = tree.find_nearest(Vector(p))
        out[i] = nearest[3] if nearest[0] is not None else math.inf
    return out


def summary(d, diagonal):
    return {
        "points": int(len(d)),
        "max_percent": float(100.0 * d.max() / diagonal),
        "rms_percent": float(100.0 * math.sqrt(float(np.mean(d * d))) / diagonal),
        "p99_percent": float(100.0 * np.percentile(d, 99) / diagonal),
    }


def setup_cycles(scene):
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = 1
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.use_denoising = False
    scene.cycles.filter_width = 0.01
    scene.cycles.max_bounces = 0
    scene.render.film_transparent = True
    scene.render.resolution_x = RESOLUTION
    scene.render.resolution_y = RESOLUTION
    scene.render.resolution_percentage = 100


def vdm_material(image_path):
    mat = bpy.data.materials.new("vdm")
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    output = nodes["Material Output"]
    texture = nodes.new("ShaderNodeTexImage")
    texture.image = bpy.data.images.load(image_path)
    texture.image.colorspace_settings.name = "Non-Color"
    texture.interpolation = "Linear"
    texture.extension = "EXTEND"
    displacement = nodes.new("ShaderNodeVectorDisplacement")
    displacement.space = "TANGENT"
    displacement.inputs["Midlevel"].default_value = 0.0
    displacement.inputs["Scale"].default_value = 1.0
    links = mat.node_tree.links
    links.new(texture.outputs["Color"], displacement.inputs["Vector"])
    links.new(displacement.outputs["Displacement"], output.inputs["Displacement"])
    mat.displacement_method = "DISPLACEMENT"
    return mat, displacement


def render_positions(scene, folder, tag):
    """Renders the Position pass from every view; returns the hit points (N x 3)."""
    camera_data = bpy.data.cameras.new("camera")
    camera_data.type = "ORTHO"
    camera_data.ortho_scale = ORTHO_SCALE
    camera = bpy.data.objects.new("camera", camera_data)
    scene.collection.objects.link(camera)
    scene.camera = camera
    scene.view_layers[0].use_pass_position = True
    settings = scene.render.image_settings
    if hasattr(settings, "media_type"):  # Blender 5
        settings.media_type = "MULTI_LAYER_IMAGE"
    settings.file_format = "OPEN_EXR_MULTILAYER"
    settings.color_depth = "32"
    points = []
    for index, view in enumerate(VIEWS):
        direction = Vector(view).normalized()
        camera.location = direction * 6.0
        camera.rotation_euler = (-direction).to_track_quat("-Z", "Y").to_euler()
        path = os.path.join(folder, f"{tag}_view{index}.exr")
        scene.render.filepath = path
        bpy.ops.render.render(write_still=True)
        channels = read_exr_channels(path)
        position = [channels[n] for n in sorted(channels) if ".Position." in n]
        alpha = next(channels[n] for n in channels if n.endswith("Combined.A"))
        mask = alpha > 0.999
        points.append(np.stack([p[mask] for p in position], axis=1))
    bpy.data.objects.remove(camera)
    return np.concatenate(points)


def mode_cycles(folder, assets):
    clear_scene()
    scene = bpy.context.scene
    write_exr(os.path.join(folder, "vdm.exr"), read_pfm(os.path.join(folder, "vdm.pfm")))
    high = import_obj(os.path.join(folder, "high.obj"), "high")
    tree, diagonal = reference_tree(high)
    high.hide_render = True
    low = import_obj(os.path.join(folder, "low.obj"), "low")
    subdivide(low, assets["levels"])
    material, displacement = vdm_material(os.path.join(folder, "vdm.exr"))
    low.data.materials.clear()
    low.data.materials.append(material)
    setup_cycles(scene)
    result = {"blender": bpy.app.version_string, "diagonal": diagonal}
    result["displaced"] = summary(distances(tree, render_positions(scene, folder, "cycles")), diagonal)
    displacement.inputs["Scale"].default_value = 0.0
    result["undisplaced"] = summary(distances(tree, render_positions(scene, folder, "cycles_bare")), diagonal)
    return result


def mode_normal(folder, assets):
    clear_scene()
    scene = bpy.context.scene
    setup_cycles(scene)
    high = import_obj(os.path.join(folder, "high.obj"), "high")
    low = import_obj(os.path.join(folder, "low.obj"), "low")
    subdivide(low, assets["levels"])
    size = assets["size"]
    image = bpy.data.images.new("reference", size, size, alpha=True, float_buffer=True)
    image.colorspace_settings.name = "Non-Color"
    image.generated_color = (0.0, 0.0, 0.0, 0.0)
    material = bpy.data.materials.new("bake")
    material.use_nodes = True
    node = material.node_tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    material.node_tree.nodes.active = node
    low.data.materials.clear()
    low.data.materials.append(material)
    bpy.ops.object.select_all(action="DESELECT")
    high.select_set(True)
    low.select_set(True)
    bpy.context.view_layer.objects.active = low
    bake = scene.render.bake
    bake.use_selected_to_active = True
    bake.cage_extrusion = assets["cage"]
    bake.max_ray_distance = 2.0 * assets["cage"]
    bake.normal_space = "TANGENT"
    bake.normal_r, bake.normal_g, bake.normal_b = "POS_X", "POS_Y", "POS_Z"
    bake.margin = 0
    bake.target = "IMAGE_TEXTURES"
    bpy.ops.object.bake(type="NORMAL")
    reference = np.array(image.pixels[:], dtype=np.float32).reshape(size, size, 4)[::-1]
    ours = read_pfm(os.path.join(folder, "normal.pfm"))
    coverage = read_pfm(os.path.join(folder, "normal_coverage.pfm"))[:, :, 0]
    both = (coverage == 1.0) & (reference[:, :, 3] > 0.5)
    # Interior: the texel and its 8 neighbours are surface in both (no island rims).
    interior = both.copy()
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            interior[1:-1, 1:-1] &= both[1 + dy:size - 1 + dy, 1 + dx:size - 1 + dx]
    interior[0, :] = interior[-1, :] = interior[:, 0] = interior[:, -1] = False
    steps = np.abs(np.round(ours * 255.0) - np.round(reference[:, :, :3] * 255.0)).max(axis=2)
    result = {"blender": bpy.app.version_string}
    for name, mask in (("all", both), ("interior", interior)):
        s = steps[mask]
        result[name] = {
            "texels": int(mask.sum()),
            "max_lsb": float(s.max()),
            "p99_lsb": float(np.percentile(s, 99)),
            "within_1_lsb_percent": float(100.0 * np.mean(s <= 1.0)),
            "mean_lsb": float(s.mean()),
        }
    # Where the interior differs by more than one step (x, y from the top left, steps).
    ys, xs = np.nonzero(interior & (steps > 1.0))
    result["interior"]["over_1_lsb"] = [[int(x), int(y), float(steps[y, x])] for x, y in zip(xs, ys)][:40]
    return result


def mode_measure(folder, assets):
    clear_scene()
    high = import_obj(os.path.join(folder, "high.obj"), "high")
    tree, diagonal = reference_tree(high)
    result = {"diagonal": diagonal}
    for tag in ("arnold", "arnold_bare"):
        points = []
        index = 0
        while os.path.exists(os.path.join(folder, f"{tag}_view{index}.exr")):
            channels = read_exr_channels(os.path.join(folder, f"{tag}_view{index}.exr"))
            p = [channels[n] for n in sorted(channels) if n.startswith("P.") or n in ("P.X", "P.Y", "P.Z")]
            depth = next(channels[n] for n in channels if n in ("Z", "Z.Z", "Z.R", "Z.X"))
            # Background is 1e30. An unlicensed Arnold's watermark writes -inf into Z
            # where its letters are and blends P around them: leave out every row from
            # the first to the last such row, with a margin (vdm_validate.py renders
            # each view shifted so those rows are seen in another render).
            mask = np.isfinite(depth) & (depth < 1e9)
            rows = np.nonzero(np.isneginf(depth).any(axis=1))[0]
            if len(rows):
                mask[max(rows.min() - 8, 0):rows.max() + 9, :] = False
            points.append(np.stack([c[mask] for c in p[:3]], axis=1))
            index += 1
        if points:
            key = "displaced" if tag == "arnold" else "undisplaced"
            result[key] = summary(distances(tree, np.concatenate(points)), diagonal)
            result["channels"] = sorted(channels)
    return result


def main():
    folder, mode = arguments()
    with open(os.path.join(folder, "assets.json")) as f:
        assets = json.load(f)
    result = {"cycles": mode_cycles, "normal": mode_normal, "measure": mode_measure}[mode](folder, assets)
    with open(os.path.join(folder, f"{mode}_result.json"), "w") as f:
        json.dump(result, f, indent=2)
    print("RESULT", json.dumps(result))


main()
