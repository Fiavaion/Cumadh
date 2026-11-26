"""Imports Cumadh's FBX export in Blender and compares it with what the exporter wrote.

Run by tests/io/blender_fbx_check.cmake as
    blender --background --factory-startup --python blender_fbx_check.py -- <expected.json>
where expected.json comes from cumadh_fbx_export_sample (ADR-021). Exits 0 when the import
matches: one mesh object of the expected name, its vertex and polygon counts, its vertex
positions and per-corner UVs (within 1e-6), its material, and every texture file reaching
the Principled BSDF (on the expected input where one is given). Prints what it found.
"""

import json
import os
import sys

import bpy

TOLERANCE = 1e-6


def fail(message):
    print("FAIL: " + message)
    sys.stdout.flush()
    os._exit(1)


def bsdf_inputs(node, seen=None):
    """The Principled BSDF inputs `node`'s outputs reach, through any nodes between."""
    seen = seen if seen is not None else set()
    found = set()
    for output in node.outputs:
        for link in output.links:
            target = link.to_node
            if target.type == "BSDF_PRINCIPLED":
                found.add(link.to_socket.name)
            elif target.name not in seen:
                seen.add(target.name)
                found |= bsdf_inputs(target, seen)
    return found


def main():
    expected_path = sys.argv[sys.argv.index("--") + 1]
    with open(expected_path, encoding="utf-8") as f:
        expected = json.load(f)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=expected["fbx"])
    meshes = [o for o in bpy.context.scene.objects if o.type == "MESH"]
    print("objects:", [o.name for o in meshes])
    if len(meshes) != 1 or meshes[0].name != expected["object"]:
        fail("expected one mesh object called %r" % expected["object"])
    mesh = meshes[0].data
    print("vertices:", len(mesh.vertices), "polygons:", len(mesh.polygons))
    if len(mesh.vertices) != expected["vertices"] or len(mesh.polygons) != expected["polygons"]:
        fail("vertex or polygon count differs")
    for v, p in zip(mesh.vertices, expected["positions"]):
        if max(abs(a - b) for a, b in zip(v.co, p)) > TOLERANCE:
            fail("vertex %d is at %r, expected %r" % (v.index, tuple(v.co), p))
    if len(mesh.uv_layers) != 1:
        fail("expected one UV layer, found %d" % len(mesh.uv_layers))
    uvs = mesh.uv_layers[0].data
    if len(uvs) != len(expected["uvs"]):
        fail("UV count differs")
    for loop, uv in enumerate(expected["uvs"]):
        if max(abs(a - b) for a, b in zip(uvs[loop].uv, uv)) > TOLERANCE:
            fail("UV of corner %d is %r, expected %r" % (loop, tuple(uvs[loop].uv), uv))
    print("positions and UVs match")

    materials = [m.name for m in mesh.materials if m is not None]
    print("materials:", materials)
    if materials != [expected["material"]]:
        fail("expected the material %r" % expected["material"])
    tree = mesh.materials[0].node_tree
    found = {}
    for node in tree.nodes:
        if node.type == "TEX_IMAGE" and node.image is not None:
            # One image may feed several nodes (colour and alpha of an RGBA map).
            name = os.path.basename(bpy.path.abspath(node.image.filepath))
            found[name] = sorted(set(found.get(name, [])) | bsdf_inputs(node))
    print("textures:", found)
    for name, socket in expected["textures"].items():
        if name not in found or not found[name]:
            fail("the texture %s does not reach the material" % name)
        if socket and socket not in found[name]:
            fail("the texture %s reaches %r, not %r" % (name, found[name], socket))
    print("PASS")
    sys.stdout.flush()
    os._exit(0)


try:
    main()
except SystemExit:
    raise
except BaseException as error:  # anything Blender raises is a failure of the check
    fail(repr(error))
