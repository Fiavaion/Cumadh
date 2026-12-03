"""Export starter models from Blender Studio's Human Base Meshes bundle (CC0) as OBJ files for
assets/starters (fix request C-003). Run inside Blender, with the bundle's .blend open:

    blender -b human_base_meshes_bundle.blend --python tools/export_blender_starters.py -- assets/starters

The bundle (v1.4.1) is https://download.blender.org/demo/asset-bundles/human-base-meshes/
human-base-meshes-bundle-v1.4.1.zip, listed on https://www.blender.org/download/demo-files/; every
asset in it carries license "CC0" in its asset metadata. Each mesh below is written as its base
cage (modifiers off: the multires detail above it is not taken), without the separate eye
objects, as Y-up OBJ facing +Z (Blender's -Y front), centred on x = 0, with its UVs. The OBJ's single object is
named after its file, which is the starter's menu name (assets/starters/index.json).
"""

import pathlib
import sys

import bpy

# Menu name (and file name) -> the bundle's object.
MODELS = {
    "Head": "GEO-head_sculpting_realistic",
    "Male Body": "GEO-body_male_realistic",
    "Female Body": "GEO-body_female_realistic",
    "Hand": "Hand  - Realistic",
    "Foot": "Foot - Realistic",
    "Skull": "Skull - Realistic",
    "Head (Stylized)": "GEO-head_stylized",
    "Male Body (Stylized)": "GEO-body_male_stylized",
    "Female Body (Stylized)": "GEO-body_female_stylized",
    "Hand (Stylized)": "Hand - Stylized ",
    "Foot (Stylized)": "Foot - Stylized ",
    "Planar Head": "Head - Planar",
    "Planar Skull": "Skull - Planar",
}


def export(name, object_name, folder):
    source = bpy.data.objects[object_name]
    # The licence is the asset's: the object's own, or that of the collection asset holding it.
    assets = [source] + list(source.users_collection)
    licences = {a.asset_data.license for a in assets if a.asset_data is not None}
    assert licences == {"CC0"}, f"{object_name}: asset licence {licences or 'missing'}, not CC0"
    for other in bpy.context.view_layer.objects:
        other.select_set(False)
    # A copy with its modifiers dropped and its transform applied, then moved along X so its
    # bounds are centred on x = 0: the bundle lays its models out side by side, and World X
    # symmetry mirrors across x = 0 (a head left at x = 1.8 mirrored its strokes into empty
    # space). Y and Z stay as the bundle has them (a body's feet on the floor).
    mesh = source.data.copy()
    mesh.transform(source.matrix_world)
    xs = [v.co.x for v in mesh.vertices]
    centre = (min(xs) + max(xs)) / 2
    for v in mesh.vertices:
        v.co.x -= centre
    copy = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(copy)
    copy.select_set(True)
    bpy.context.view_layer.objects.active = copy
    path = folder / f"{name}.obj"
    bpy.ops.wm.obj_export(filepath=str(path), export_selected_objects=True, apply_modifiers=False,
                          export_uv=True, export_normals=False, export_materials=False,
                          export_triangulated_mesh=False, forward_axis="NEGATIVE_Z", up_axis="Y")
    faces = len(mesh.polygons)
    quads = sum(1 for p in mesh.polygons if p.loop_total == 4)
    print(f"{path}: {len(mesh.vertices)} vertices, {faces} faces, {quads} quads, UVs {bool(mesh.uv_layers)}")
    bpy.data.objects.remove(copy)


def main():
    folder = pathlib.Path(sys.argv[sys.argv.index("--") + 1]).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    for name, object_name in MODELS.items():
        export(name, object_name, folder)


main()
