#!/usr/bin/env python3
"""Build an alpha-correct .blend from an extracted character OBJ + MTL.

Blender's default OBJ import plugs the texture image into Principled-BSDF
Base Color and leaves Alpha at 1.0 (blend mode Opaque). Palette index 0 is
stored as (0,0,0,0) per the TIM convention, so transparent atlas texels
render as black instead of see-through. This is a Blender-side default, not
an extractor bug -- the MTL/PNG are correct.

This tool drives the flatpak Blender headless to:
  * import the OBJ
  * for every textured material: Image.Alpha -> BSDF.Alpha, Alpha Clip blend,
    Closest filtering (no blurry transparent edges)
  * for composite `*_over_<rgb>` decals: mix underlay Kd with the texture by
    alpha (in-game a gouraud skin poly sits underneath the textured decal)
  * pack the PNGs so the .blend is self-contained
  * save next to the OBJ

Run standalone OR via tools/extract_character.py.

Usage:
    make_blend.py <out_dir> <stem>           # builds <out_dir>/<stem>.blend
    make_blend.py <char_dir> heat_body
"""
import shutil
import subprocess
import sys

# Inline Blender script template. {D} and {nm} are substituted before run so
# the script does not rely on Blender's fragile `--` argv parsing (which the flatpak
# wrapper mangles). Run as `-P <tempfile>` (Blender does NOT support `-P -`
# stdin under flatpak -- it launches the GUI instead).
_BLENDER_TEMPLATE = r"""
import bpy, os
D, nm = {D!r}, {nm!r}
bpy.ops.wm.read_factory_settings(use_empty=True)
# Import the .glb (preferred) or .obj (legacy fallback).
glb_path = f"{D}/{nm}.glb"
obj_path = f"{D}/{nm}.obj"
if os.path.exists(glb_path):
    bpy.ops.import_scene.gltf(filepath=glb_path)
elif os.path.exists(obj_path):
    bpy.ops.wm.obj_import(filepath=obj_path)
else:
    raise FileNotFoundError(f"no {nm}.glb or {nm}.obj in {D}")
# Fix every textured material: connect image Alpha -> BSDF Alpha, nearest
# filtering, clip-style alpha so palette index 0 is see-through instead of
# black.
for m in bpy.data.materials:
    if not m.use_nodes:
        continue
    nt = m.node_tree
    bsdf = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
    img  = next((n for n in nt.nodes if n.type == "TEX_IMAGE"), None)
    if bsdf and img:
        img.interpolation = "Closest"
        if "_over_" in m.name:
            # composite decal-over-poly: mix underlay Kd with texture by
            # alpha, surface stays opaque (in-game a gouraud skin poly sits
            # underneath). The glTF importer wires img.Alpha -> BSDF.Alpha
            # (alphaMode MASK) -- SEVER it, otherwise the decal's transparent
            # texels clip to holes instead of showing the underlay.
            for lk in [l for l in nt.links if l.to_node == bsdf
                       and l.to_socket.name == "Alpha"]:
                nt.links.remove(lk)
            bsdf.inputs["Alpha"].default_value = 1.0
            c = int(m.name.split("_over_")[1].split(".")[0], 16)
            kd = ((c & 0xff) / 255.0, ((c >> 8) & 0xff) / 255.0,
                  ((c >> 16) & 0xff) / 255.0, 1.0)
            mix = nt.nodes.new("ShaderNodeMix")
            mix.data_type = "RGBA"
            mix.inputs["A"].default_value = kd
            nt.links.new(img.outputs["Alpha"], mix.inputs["Factor"])
            nt.links.new(img.outputs["Color"], mix.inputs["B"])
            nt.links.new(mix.outputs["Result"], bsdf.inputs["Base Color"])
            # opaque surface -- the underlay fills where the decal is clear
            for attr, val in (("surface_render_method", "DITHERED"),
                             ("blend_method", "OPAQUE")):
                try: setattr(m, attr, val)
                except Exception: pass
            continue
        else:
            nt.links.new(img.outputs["Alpha"], bsdf.inputs["Alpha"])
    for attr, val in (("surface_render_method", "DITHERED"),
                     ("blend_method", "CLIP")):
        try: setattr(m, attr, val); break
        except Exception: pass
# Pack the PNGs so the .blend is self-contained.
try: bpy.ops.file.pack_all()
except Exception: pass
bpy.ops.wm.save_as_mainfile(filepath=f"{D}/{nm}.blend")
print("MAKEBLEND SAVED", f"{D}/{nm}.blend", "materials:", len(bpy.data.materials))
"""

BLENDER_FLATPAK = "org.blender.Blender"


def blender_available():
    """True if the flatpak Blender is installed."""
    try:
        out = subprocess.run(["flatpak", "info", BLENDER_FLATPAK],
            capture_output=True, text=True, timeout=10)
        return out.returncode == 0
    except Exception:
        return False


def build(out_dir, stem, verbose=False):
    """Drive flatpak Blender headless to build <out_dir>/<stem>.blend.

    Imports <stem>.glb (preferred) or <stem>.obj, fixes alpha wiring, saves
    the .blend. Returns the .blend path on success, raises on failure.
    """
    import os
    glb = os.path.join(out_dir, stem + ".glb")
    obj = os.path.join(out_dir, stem + ".obj")
    if not os.path.exists(glb) and not os.path.exists(obj):
        raise SystemExit("make_blend: no %s.glb or %s.obj in %s" %
            (stem, stem, out_dir))
    script_path = os.path.join(os.path.abspath(out_dir), ".makeblend_tmp.py")
    with open(script_path, "w") as f:
        f.write(_BLENDER_TEMPLATE.format(D=os.path.abspath(out_dir), nm=stem))
    abs_out = os.path.abspath(out_dir)
    cmd = ["flatpak", "run", "--filesystem=%s" % abs_out,
        BLENDER_FLATPAK, "-b", "-P", script_path]
    if verbose:
        print("+ " + " ".join(cmd))
    try:
        r = subprocess.run(cmd, input="",
            capture_output=True, text=True, timeout=240)
        if verbose or r.returncode:
            sys.stderr.write(r.stdout)
            sys.stderr.write(r.stderr)
        if r.returncode:
            raise SystemExit("make_blend: Blender exited %d" % r.returncode)
    finally:
        try: os.remove(script_path)
        except OSError: pass
    blend = os.path.join(out_dir, stem + ".blend")
    if not os.path.exists(blend):
        raise SystemExit("make_blend: no .blend produced at %s" % blend)
    return blend


def main():
    import argparse, os
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("out_dir", nargs="?",
        help="directory holding the .glb or .obj + PNGs")
    ap.add_argument("stem", nargs="?",
        help="file stem, e.g. heat_body -> heat_body.glb")
    ap.add_argument("-v", "--verbose", action="store_true",
        help="print Blender stdout/stderr")
    ap.add_argument("--check", action="store_true",
        help="just report whether flatpak Blender is available and exit")
    args = ap.parse_args()
    if args.check:
        sys.exit(0 if blender_available() else 1)
    if not args.out_dir or not args.stem:
        ap.error("out_dir and stem are required unless --check")
    if not blender_available():
        sys.exit("make_blend: flatpak Blender (%s) not found" % BLENDER_FLATPAK)
    blend = build(args.out_dir, args.stem, verbose=args.verbose)
    print("built: %s" % blend)


if __name__ == "__main__":
    main()