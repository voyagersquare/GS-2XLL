"""
Blender 4.0+ Procedural 3D Hardware Modeling & Photorealistic UI Asset Pipeline
for the GS-2XLL (Akai MPC500 Hardware Emulation).

Usage:
    blender --background --python blender/generate_gs2xll_ui.py
"""
import json
import math
import os
import sys
import bpy
import bmesh
from mathutils import Vector, Euler

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.path.dirname(SCRIPT_DIR)
ASSETS_DIR = os.path.join(REPO_DIR, "assets", "ui")
os.makedirs(ASSETS_DIR, exist_ok=True)

if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

import layout_spec as L
import generate_silkscreen

SILKSCREEN_PATH = os.path.join(SCRIPT_DIR, "silkscreen_overlay.png")
generate_silkscreen.generate_silkscreen(SILKSCREEN_PATH)

W_M = L.CHASSIS_W_M
H_M = L.CHASSIS_H_M
D_M = L.CHASSIS_D_M
RENDER_W = 1200
RENDER_H = 800

def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)

def ensure_collection(name, parent=None):
    if name in bpy.data.collections:
        return bpy.data.collections[name]
    col = bpy.data.collections.new(name)
    if parent is None:
        bpy.context.scene.collection.children.link(col)
    else:
        parent.children.link(col)
    return col

def link_obj(obj, col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)

# ---------------- MATERIALS ----------------

def make_principled_mat(name, color, roughness=0.45, metallic=0.0, coat=0.0, coat_rough=0.08,
                        specular=0.5, bump_scale=0.0, bump_strength=0.0):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = specular
    if "Coat Weight" in bsdf.inputs:
        bsdf.inputs["Coat Weight"].default_value = coat
        bsdf.inputs["Coat Roughness"].default_value = coat_rough
    if bump_scale > 0.0 and bump_strength > 0.0:
        tex_coord = nt.nodes.new("ShaderNodeTexCoord")
        noise = nt.nodes.new("ShaderNodeTexNoise")
        noise.inputs["Scale"].default_value = bump_scale
        noise.inputs["Detail"].default_value = 5.0
        bump = nt.nodes.new("ShaderNodeBump")
        bump.inputs["Strength"].default_value = bump_strength
        bump.inputs["Distance"].default_value = 0.00015
        nt.links.new(tex_coord.outputs["Object"], noise.inputs["Vector"])
        nt.links.new(noise.outputs["Fac"], bump.inputs["Height"])
        nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return mat

def make_silkscreen_mat(img_path):
    mat = bpy.data.materials.new(name="Silkscreen_Decal")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    mix = nt.nodes.new("ShaderNodeMixShader")
    transp = nt.nodes.new("ShaderNodeBsdfTransparent")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Roughness"].default_value = 0.42
    bsdf.inputs["Metallic"].default_value = 0.02
    if "Emission Strength" in bsdf.inputs:
        bsdf.inputs["Emission Strength"].default_value = 0.16

    tex = nt.nodes.new("ShaderNodeTexImage")
    img = bpy.data.images.load(img_path)
    img.pack()
    tex.image = img

    nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    if "Emission Color" in bsdf.inputs:
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Emission Color"])
    nt.links.new(tex.outputs["Alpha"], mix.inputs["Fac"])
    nt.links.new(transp.outputs["BSDF"], mix.inputs[1])
    nt.links.new(bsdf.outputs["BSDF"], mix.inputs[2])
    nt.links.new(mix.outputs["Shader"], out.inputs["Surface"])
    return mat

def make_lcd_glass_mat():
    mat = bpy.data.materials.new(name="LCD_Backlight")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    # Classic MPC500 blue-cyan backlit LCD color
    bsdf.inputs["Base Color"].default_value = (0.04, 0.24, 0.48, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.18
    if "Coat Weight" in bsdf.inputs:
        bsdf.inputs["Coat Weight"].default_value = 0.35
        bsdf.inputs["Coat Roughness"].default_value = 0.08
    if "Emission Color" in bsdf.inputs:
        bsdf.inputs["Emission Color"].default_value = (0.06, 0.32, 0.62, 1.0)
        bsdf.inputs["Emission Strength"].default_value = 0.42
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    return mat

# ---------------- EXACT ROUNDED-RECTANGLE MESH BUILDER ----------------

def _rounded_rect_pts(sx, sy, r, segs_per_corner=6):
    r = max(1e-6, min(r, sx * 0.48, sy * 0.48))
    hx = sx * 0.5 - r
    hy = sy * 0.5 - r
    pts = []
    corners = [
        ( hx,  hy, 0.0,            math.pi * 0.5),
        (-hx,  hy, math.pi * 0.5,  math.pi),
        (-hx, -hy, math.pi,        math.pi * 1.5),
        ( hx, -hy, math.pi * 1.5,  math.pi * 2.0),
    ]
    for cx, cy, a0, a1 in corners:
        for i in range(segs_per_corner + 1):
            a = a0 + (a1 - a0) * (i / segs_per_corner)
            pts.append((cx + math.cos(a) * r, cy + math.sin(a) * r))
    return pts

def create_rounded_box(name, size_x, size_y, size_z, corner_r=0.004, top_bevel=0.001,
                       loc=(0, 0, 0), mat=None, col=None, segs=6):
    """Creates a mathematically exact rounded rectangle prism with smooth chamfered top bevel
    and strictly flat top cap normals (zero shading distortion!)."""
    mesh = bpy.data.meshes.new(name)
    obj = bpy.data.objects.new(name, mesh)
    bm = bmesh.new()

    bev = max(0.0, min(top_bevel, size_z * 0.45, size_x * 0.22, size_y * 0.22))
    z_bot = -size_z * 0.5
    z_top =  size_z * 0.5

    # Build rings: bottom, shoulder (start of bevel), 2 bevel curve steps, top cap inset
    rings_spec = [(size_x, size_y, corner_r, z_bot)]
    if bev > 1e-6:
        rings_spec.append((size_x, size_y, corner_r, z_top - bev))
        for k in (1, 2):
            ang = (k / 3.0) * (math.pi * 0.5)
            inset = bev * (1.0 - math.cos(ang))
            dz    = bev * math.sin(ang)
            rings_spec.append((size_x - 2 * inset, size_y - 2 * inset, max(0.0, corner_r - inset), z_top - bev + dz))
        rings_spec.append((size_x - 2 * bev, size_y - 2 * bev, max(0.0, corner_r - bev), z_top))
    else:
        rings_spec.append((size_x, size_y, corner_r, z_top))

    rings_verts = []
    for rx, ry, rr, rz in rings_spec:
        pts = _rounded_rect_pts(rx, ry, rr, segs_per_corner=segs)
        rings_verts.append([bm.verts.new((x, y, rz)) for (x, y) in pts])

    n = len(rings_verts[0])
    # Side & bevel quads
    for ri in range(len(rings_verts) - 1):
        r0 = rings_verts[ri]
        r1 = rings_verts[ri + 1]
        for i in range(n):
            j = (i + 1) % n
            f = bm.faces.new((r0[i], r0[j], r1[j], r1[i]))
            f.smooth = True

    # Bottom cap (flat)
    f_bot = bm.faces.new(list(reversed(rings_verts[0])))
    f_bot.smooth = False
    # Top cap (strictly flat!)
    f_top = bm.faces.new(rings_verts[-1])
    f_top.smooth = False

    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()

    # Add sharp split between flat top cap and bevel ring
    mod = obj.modifiers.new("EdgeSplit", type='EDGE_SPLIT')
    mod.split_angle = math.radians(32.0)

    obj.location = loc
    if mat:
        obj.data.materials.append(mat)
    if col:
        link_obj(obj, col)
    return obj

def create_fluted_knob(name, radius, height, flutes=24, pointer_mat=None,
                       body_mat=None, skirt_mat=None, col=None, loc=(0, 0, 0)):
    """Builds a realistic 3D MPC500 silver knurled rotary knob with skirt & pointer line."""
    parent = bpy.data.objects.new(name, None)
    parent.location = loc
    link_obj(parent, col)

    # Dark base skirt ring
    bpy.ops.mesh.primitive_cylinder_add(vertices=64, radius=radius * 1.03, depth=height * 0.35,
                                        location=(0, 0, height * 0.175))
    skirt = bpy.context.active_object
    skirt.name = f"{name}_Skirt"
    skirt.data.materials.append(skirt_mat)
    skirt.parent = parent
    link_obj(skirt, col)

    # Fluted metallic body
    mesh = bpy.data.meshes.new(f"{name}_BodyMesh")
    body = bpy.data.objects.new(f"{name}_Body", mesh)
    bm = bmesh.new()
    segs = flutes * 4
    r_outer = radius * 0.96
    r_inner = radius * 0.85
    z0 = height * 0.22
    z1 = height * 0.92
    z_top = height * 1.00
    r_top = radius * 0.82

    ring_bot, ring_mid, ring_top = [], [], []
    for i in range(segs):
        ang = 2.0 * math.pi * i / segs
        wave = 0.5 + 0.5 * math.cos(flutes * ang)
        r = r_inner + (r_outer - r_inner) * (wave ** 0.75)
        ring_bot.append(bm.verts.new((math.cos(ang) * r, math.sin(ang) * r, z0)))
        ring_mid.append(bm.verts.new((math.cos(ang) * r * 0.97, math.sin(ang) * r * 0.97, z1)))
        ring_top.append(bm.verts.new((math.cos(ang) * r_top, math.sin(ang) * r_top, z_top)))

    v_center = bm.verts.new((0, 0, z_top + height * 0.01))
    for i in range(segs):
        j = (i + 1) % segs
        f1 = bm.faces.new((ring_bot[i], ring_bot[j], ring_mid[j], ring_mid[i]))
        f2 = bm.faces.new((ring_mid[i], ring_mid[j], ring_top[j], ring_top[i]))
        f3 = bm.faces.new((ring_top[i], ring_top[j], v_center))
        f1.smooth = True
        f2.smooth = True
        f3.smooth = False
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()

    mod = body.modifiers.new("EdgeSplit", type='EDGE_SPLIT')
    mod.split_angle = math.radians(35.0)
    body.data.materials.append(body_mat)
    body.parent = parent
    link_obj(body, col)

    # Pointer indicator bar pointing straight UP (+Y = 12 o'clock)
    ptr_len = radius * 0.68
    ptr_w   = radius * 0.115
    ptr = create_rounded_box(
        f"{name}_Pointer", ptr_w, ptr_len, height * 0.045,
        corner_r=ptr_w * 0.25, top_bevel=0.0001,
        loc=(0, radius * 0.42, z_top + height * 0.016),
        mat=pointer_mat, col=col, segs=3
    )
    ptr.parent = parent
    return parent

def create_data_wheel(name, radius, height, body_mat=None, groove_mat=None, col=None, loc=(0, 0, 0)):
    """Builds the iconic MPC500 ribbed brushed-aluminum DATA jog wheel with concave finger dimple."""
    parent = bpy.data.objects.new(name, None)
    parent.location = loc
    link_obj(parent, col)

    bpy.ops.mesh.primitive_cylinder_add(vertices=72, radius=radius * 1.03, depth=height * 0.45,
                                        location=(0, 0, height * 0.22))
    collar = bpy.context.active_object
    collar.name = f"{name}_Collar"
    collar.data.materials.append(groove_mat)
    collar.parent = parent
    link_obj(collar, col)

    mesh = bpy.data.meshes.new(f"{name}_Mesh")
    wheel = bpy.data.objects.new(f"{name}_Body", mesh)
    bm = bmesh.new()

    flutes = 36
    segs = flutes * 2
    r_max = radius * 0.99
    r_min = radius * 0.91
    z0 = height * 0.22
    z1 = height * 0.94

    bot_ring, top_ring = [], []
    for i in range(segs):
        ang = 2.0 * math.pi * i / segs
        r = r_max if (i % 2 == 0) else r_min
        bot_ring.append(bm.verts.new((math.cos(ang) * r, math.sin(ang) * r, z0)))
        top_ring.append(bm.verts.new((math.cos(ang) * r * 0.985, math.sin(ang) * r * 0.985, z1)))

    # Smooth concave finger dimple offset to upper-left (rotates cleanly with wheel!)
    dimple_cx = -radius * 0.34
    dimple_cy = radius * 0.22
    dimple_r  = radius * 0.32
    dimple_d  = height * 0.36

    rings = [top_ring]
    n_radial = 18
    for ri in range(1, n_radial + 1):
        frac = 1.0 - (ri / (n_radial + 0.5))
        rr = radius * 0.85 * frac
        ring = []
        for i in range(segs):
            ang = 2.0 * math.pi * i / segs
            vx = math.cos(ang) * rr
            vy = math.sin(ang) * rr
            vz = z1 + height * 0.04 * (1.0 - (rr / radius) ** 2)
            if ri == 1:
                vz = z1 + height * 0.055
            dist = math.hypot(vx - dimple_cx, vy - dimple_cy)
            if dist < dimple_r:
                t = dist / dimple_r
                vz -= dimple_d * (math.cos(t * math.pi * 0.5) ** 1.5)
            ring.append(bm.verts.new((vx, vy, vz)))
        rings.append(ring)

    vc_z = z1 + height * 0.04
    dist_c = math.hypot(-dimple_cx, -dimple_cy)
    if dist_c < dimple_r:
        vc_z -= dimple_d * (math.cos((dist_c / dimple_r) * math.pi * 0.5) ** 1.5)
    v_center = bm.verts.new((0, 0, vc_z))

    for i in range(segs):
        j = (i + 1) % segs
        f = bm.faces.new((bot_ring[i], bot_ring[j], top_ring[j], top_ring[i]))
        f.smooth = False
    for r_idx in range(len(rings) - 1):
        rA, rB = rings[r_idx], rings[r_idx + 1]
        for i in range(segs):
            j = (i + 1) % segs
            f = bm.faces.new((rA[i], rA[j], rB[j], rB[i]))
            f.smooth = (r_idx >= 1)
    for i in range(segs):
        j = (i + 1) % segs
        f = bm.faces.new((rings[-1][i], rings[-1][j], v_center))
        f.smooth = True

    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()

    mod = wheel.modifiers.new("EdgeSplit", type='EDGE_SPLIT')
    mod.split_angle = math.radians(32.0)
    wheel.data.materials.append(body_mat)
    wheel.parent = parent
    link_obj(wheel, col)
    return parent

def create_cursor_cluster(name, w_m, h_m, height, key_mat, dark_mat, col, loc=(0, 0, 0)):
    parent = bpy.data.objects.new(name, None)
    parent.location = loc
    link_obj(parent, col)

    bezel = create_rounded_box(f"{name}_Bezel", w_m * 1.04, h_m * 1.05, height * 0.45,
                               corner_r=0.0020, top_bevel=0.0004,
                               loc=(0, 0, height * 0.22), mat=dark_mat, col=col, segs=4)
    bezel.parent = parent

    gap = 0.0014
    side_w = w_m * 0.29
    mid_w  = w_m * 0.38
    half_h = (h_m - gap) * 0.5

    k_left = create_rounded_box(f"{name}_Left", side_w, h_m * 0.96, height,
                                corner_r=0.0014, top_bevel=0.0007,
                                loc=(-(mid_w * 0.5 + gap + side_w * 0.5), 0, height * 0.55),
                                mat=key_mat, col=col, segs=4)
    k_right = create_rounded_box(f"{name}_Right", side_w, h_m * 0.96, height,
                                 corner_r=0.0014, top_bevel=0.0007,
                                 loc=((mid_w * 0.5 + gap + side_w * 0.5), 0, height * 0.55),
                                 mat=key_mat, col=col, segs=4)
    k_up = create_rounded_box(f"{name}_Up", mid_w, half_h * 0.93, height,
                              corner_r=0.0012, top_bevel=0.0007,
                              loc=(0, (half_h * 0.5 + gap * 0.5), height * 0.55),
                              mat=key_mat, col=col, segs=4)
    k_down = create_rounded_box(f"{name}_Down", mid_w, half_h * 0.93, height,
                                corner_r=0.0012, top_bevel=0.0007,
                                loc=(0, -(half_h * 0.5 + gap * 0.5), height * 0.55),
                                mat=key_mat, col=col, segs=4)
    for k in (k_left, k_right, k_up, k_down):
        k.parent = parent

    def make_chevron(cname, pos, rot_z, scale_xy):
        c1 = create_rounded_box(f"{cname}_a", scale_xy, 0.00060, 0.0003,
                                corner_r=0.0, top_bevel=0, loc=(0, 0, 0), mat=dark_mat, col=col, segs=1)
        c2 = create_rounded_box(f"{cname}_b", scale_xy, 0.00060, 0.0003,
                                corner_r=0.0, top_bevel=0, loc=(0, 0, 0), mat=dark_mat, col=col, segs=1)
        grp = bpy.data.objects.new(cname, None)
        grp.location = pos
        grp.rotation_euler = Euler((0, 0, rot_z), 'XYZ')
        link_obj(grp, col)
        c1.location = (-scale_xy * 0.34, scale_xy * 0.20, 0)
        c1.rotation_euler = Euler((0, 0, math.radians(32)), 'XYZ')
        c2.location = (scale_xy * 0.34, scale_xy * 0.20, 0)
        c2.rotation_euler = Euler((0, 0, math.radians(-32)), 'XYZ')
        c1.parent = grp; c2.parent = grp
        grp.parent = parent

    z_arr = height * 1.07
    make_chevron(f"{name}_ArrUp",    (0,  half_h * 0.52, z_arr), 0.0, 0.0032)
    make_chevron(f"{name}_ArrDown",  (0, -half_h * 0.52, z_arr), math.pi, 0.0032)
    make_chevron(f"{name}_ArrLeft",  (-(mid_w * 0.5 + gap + side_w * 0.5), 0, z_arr), math.pi * 0.5, 0.0032)
    make_chevron(f"{name}_ArrRight", ( (mid_w * 0.5 + gap + side_w * 0.5), 0, z_arr), -math.pi * 0.5, 0.0032)
    return parent

def create_fader_cap(name, w_m, h_m, height, body_mat, ridge_mat, col, loc=(0, 0, 0)):
    parent = bpy.data.objects.new(name, None)
    parent.location = loc
    link_obj(parent, col)

    base = create_rounded_box(f"{name}_Base", w_m, h_m, height,
                              corner_r=0.0012, top_bevel=0.0008,
                              loc=(0, 0, height * 0.5), mat=body_mat, col=col, segs=4)
    base.parent = parent

    lip_h = h_m * 0.25
    lip_top = create_rounded_box(f"{name}_LipT", w_m * 0.90, lip_h, height * 0.28,
                                 corner_r=0.0008, top_bevel=0.0005,
                                 loc=(0, h_m * 0.30, height * 1.00), mat=body_mat, col=col, segs=3)
    lip_bot = create_rounded_box(f"{name}_LipB", w_m * 0.90, lip_h, height * 0.28,
                                 corner_r=0.0008, top_bevel=0.0005,
                                 loc=(0, -h_m * 0.30, height * 1.00), mat=body_mat, col=col, segs=3)
    center_line = create_rounded_box(f"{name}_CenterLine", w_m * 0.94, 0.0013, 0.0005,
                                     corner_r=0.0, top_bevel=0.0,
                                     loc=(0, 0, height * 1.01), mat=ridge_mat, col=col, segs=1)
    lip_top.parent = parent; lip_bot.parent = parent; center_line.parent = parent
    return parent

# ---------------- STUDIO LIGHTING & CAMERA ----------------

def setup_studio_lighting(col):
    world = bpy.data.worlds.new("StudioWorld")
    bpy.context.scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.012, 0.013, 0.015, 1.0)
        bg.inputs["Strength"].default_value = 0.40

    def add_area(name, loc, rot_deg, energy, size_x, size_y, color=(1, 1, 1)):
        ld = bpy.data.lights.new(name, type='AREA')
        ld.shape = 'RECTANGLE'
        ld.size = size_x
        ld.size_y = size_y
        ld.energy = energy
        ld.color = color
        lo = bpy.data.objects.new(name, ld)
        lo.location = loc
        lo.rotation_euler = Euler([math.radians(a) for a in rot_deg], 'XYZ')
        link_obj(lo, col)
        return lo

    # Balanced overhead studio softbox positioned off-axis so piano-black LCD visor stays deep jet-black!
    add_area("Key_TopSoftbox", (-0.16, 0.28, 0.46), (-32, -16, 0), energy=4.2,
             size_x=0.48, size_y=0.22, color=(1.0, 0.995, 0.985))
    # Subtle rim strip light behind top edge to catch the rounded chassis bevel & top LCD visor lip
    add_area("Rim_TopStrip", (0.0, 0.38, 0.20), (-64, 0, 0), energy=2.4,
             size_x=0.40, size_y=0.035, color=(0.94, 0.97, 1.0))
    # Soft right-side fill to sculpt metallic DATA wheel flutes & cursor chevrons
    add_area("Fill_Right", (0.38, -0.06, 0.36), (12, 44, 0), energy=1.8,
             size_x=0.28, size_y=0.28, color=(0.95, 0.97, 1.0))
    # Gentle lower front fill so pad bottoms & buttons have soft depth
    add_area("Bounce_Front", (-0.04, -0.34, 0.32), (45, 0, 0), energy=0.9,
             size_x=0.44, size_y=0.16, color=(0.98, 0.97, 0.96))

def setup_ortho_camera(name, col, loc_x, loc_y, ortho_scale):
    cd = bpy.data.cameras.new(name)
    cd.type = 'ORTHO'
    cd.ortho_scale = ortho_scale
    cd.clip_start = 0.01
    cd.clip_end = 5.0
    co = bpy.data.objects.new(name, cd)
    co.location = (loc_x, loc_y, 0.50)
    co.rotation_euler = Euler((0, 0, 0), 'XYZ')
    link_obj(co, col)
    return co

def configure_cycles(scene, res_x, res_y, samples=28, transparent=False):
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = samples
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = 0.025
    scene.cycles.use_denoising = False
    scene.cycles.max_bounces = 4
    scene.cycles.diffuse_bounces = 2
    scene.cycles.glossy_bounces = 2
    scene.cycles.sample_clamp_indirect = 3.0
    scene.render.resolution_x = res_x
    scene.render.resolution_y = res_y
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = transparent
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA' if transparent else 'RGB'
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    scene.view_settings.exposure = -0.10

# ---------------- BUILD FULL SCENE ----------------

def build_scene():
    clear_scene()
    scene = bpy.context.scene
    chassis_only = ("--chassis-only" in sys.argv)

    col_studio  = ensure_collection("Studio")
    col_chassis = ensure_collection("Chassis_Fixed")
    col_dynamic = ensure_collection("Controls_Dynamic")

    # Physically calibrated deep jet-black MPC500 materials
    mat_chassis  = make_principled_mat("Chassis_ABS",     (0.008, 0.0085, 0.0095), roughness=0.40, metallic=0.04, coat=0.08, coat_rough=0.25, specular=0.35, bump_scale=2800, bump_strength=0.03)
    mat_left_pnl = make_principled_mat("LeftPanel_Matte", (0.014, 0.015, 0.017),   roughness=0.44, metallic=0.03, specular=0.32, bump_scale=3000, bump_strength=0.04)
    mat_visor    = make_principled_mat("LCD_GlossyVisor", (0.003, 0.0035, 0.0045), roughness=0.07, metallic=0.02, coat=0.90, coat_rough=0.04, specular=0.45)
    mat_recess   = make_principled_mat("Recess_Dark",     (0.002, 0.002, 0.0025),  roughness=0.62, metallic=0.0, specular=0.15)
    mat_pad_idle = make_principled_mat("Pad_Rubber_Idle", (0.400, 0.405, 0.408),   roughness=0.60, metallic=0.0, specular=0.25, bump_scale=4200, bump_strength=0.035)
    mat_pad_down = make_principled_mat("Pad_Rubber_Down", (0.310, 0.318, 0.328),   roughness=0.58, metallic=0.0, specular=0.25, bump_scale=4200, bump_strength=0.035)
    mat_btn_gray = make_principled_mat("Btn_LightGray",   (0.510, 0.516, 0.524),   roughness=0.38, metallic=0.04, coat=0.08, specular=0.38)
    mat_btn_red  = make_principled_mat("Btn_AkaiRed",     (0.450, 0.022, 0.020),   roughness=0.34, metallic=0.02, coat=0.14, specular=0.38)
    mat_silver   = make_principled_mat("Brushed_Silver",  (0.500, 0.510, 0.525),   roughness=0.26, metallic=0.76, coat=0.08, specular=0.55)
    mat_cursor   = make_principled_mat("Cursor_Metallic", (0.440, 0.450, 0.465),   roughness=0.30, metallic=0.55, coat=0.08, specular=0.48)
    mat_fader    = make_principled_mat("Fader_Cap",       (0.460, 0.468, 0.478),   roughness=0.38, metallic=0.10, coat=0.10, specular=0.38)
    mat_ptr_blk  = make_principled_mat("Pointer_Black",   (0.020, 0.022, 0.025),   roughness=0.45)
    mat_ptr_red  = make_principled_mat("Pointer_Red",     (0.620, 0.026, 0.022),   roughness=0.30)
    mat_led_off  = make_principled_mat("LED_Lens_Off",    (0.025, 0.032, 0.028),   roughness=0.14, coat=0.8)
    mat_lcd      = make_lcd_glass_mat()
    mat_silk     = make_silkscreen_mat(SILKSCREEN_PATH)

    # ---- 1. CHASSIS BODY ----
    create_rounded_box("GS2XLL_Chassis", W_M * 0.992, H_M * 0.990, D_M,
                       corner_r=0.0085, top_bevel=0.0042,
                       loc=(0, 0, -D_M * 0.5), mat=mat_chassis, col=col_chassis, segs=8)

    # Inner recessed main faceplate (creates authentic MPC500 outer raised lip)
    create_rounded_box("Main_Faceplate", W_M * 0.946, H_M * 0.936, 0.0012,
                       corner_r=0.0050, top_bevel=0.0006,
                       loc=(0, 0.0005, 0.0001), mat=mat_chassis, col=col_chassis, segs=6)

    # Left Control Strip subtle raised charcoal sub-panel
    lx_cx, ly_cy = L.norm_to_world(0.102, 0.495)
    create_rounded_box("Left_Control_Panel", W_M * 0.136, H_M * 0.910, 0.0014,
                       corner_r=0.0032, top_bevel=0.0006,
                       loc=(lx_cx, ly_cy, 0.0003), mat=mat_left_pnl, col=col_chassis, segs=5)

    # Subtle vertical separator seams
    sx_w, _ = L.norm_to_world(0.1715, 0.5)
    create_rounded_box("Left_Seam_Groove", 0.0016, H_M * 0.930, 0.0010,
                       corner_r=0.0002, top_bevel=0.0002,
                       loc=(sx_w, 0, 0.0006), mat=mat_recess, col=col_chassis, segs=2)

    rx_w, _ = L.norm_to_world(0.610, 0.5)
    create_rounded_box("Right_Seam_Groove", 0.0014, H_M * 0.930, 0.0008,
                       corner_r=0.0002, top_bevel=0.0001,
                       loc=(rx_w, 0, 0.0005), mat=mat_recess, col=col_chassis, segs=2)

    # Upper Glossy Piano-Black LCD Visor Bezel
    vx, vy, vw, vh = L.VISOR_RECT
    vwx, vwy = L.norm_to_world(vx + vw * 0.5, vy + vh * 0.5)
    create_rounded_box("LCD_Visor_Bezel", vw * W_M, vh * H_M, 0.0016,
                       corner_r=0.0030, top_bevel=0.0007,
                       loc=(vwx, vwy, 0.0005), mat=mat_visor, col=col_chassis, segs=5)

    # Recessed LCD Frame + Backlit Blue LCD Surface
    lcd_x, lcd_y, lcd_w, lcd_h = L.LCD_RECT
    lwx, lwy = L.norm_to_world(lcd_x + lcd_w * 0.5, lcd_y + lcd_h * 0.5)
    create_rounded_box("LCD_Frame_Recess", lcd_w * W_M + 0.0040, lcd_h * H_M + 0.0036, 0.0015,
                       corner_r=0.0012, top_bevel=0.0004,
                       loc=(lwx, lwy, 0.0009), mat=mat_recess, col=col_chassis, segs=4)
    create_rounded_box("LCD_Screen_Glass", lcd_w * W_M, lcd_h * H_M, 0.0006,
                       corner_r=0.0006, top_bevel=0.0001,
                       loc=(lwx, lwy, 0.0015), mat=mat_lcd, col=col_chassis, segs=3)

    # 12 Pad Dark Recessed Wells
    for p in L.PADS:
        px_w, py_w = L.norm_to_world(p["cx"], p["cy"])
        create_rounded_box(f"PadWell_{p['number']:02d}",
                           p["w"] * W_M + 0.0036, p["h"] * H_M + 0.0034, 0.0014,
                           corner_r=0.0020, top_bevel=0.0005,
                           loc=(px_w, py_w, 0.0008), mat=mat_recess, col=col_chassis, segs=4)

    # Q-Link Fader Recessed Well & Track Slot
    ft = L.FADER_TRACK
    fwx, fwy = L.norm_to_world(ft["cx"], ft["cy"])
    create_rounded_box("Fader_Recess_Tray", ft["w"] * W_M * 1.18, ft["h"] * H_M * 1.06, 0.0012,
                       corner_r=0.0020, top_bevel=0.0004,
                       loc=(fwx, fwy, 0.0007), mat=mat_recess, col=col_chassis, segs=4)
    create_rounded_box("Fader_Center_Slot", 0.0024, ft["h"] * H_M * 0.90, 0.0008,
                       corner_r=0.0005, top_bevel=0.0001,
                       loc=(fwx, fwy, 0.0011), mat=mat_visor, col=col_chassis, segs=2)

    # Knob Dark Wells
    for kinfo in (L.KNOB_MAIN_VOL, L.KNOB_REC_GAIN, L.DATA_WHEEL):
        kx, ky = L.norm_to_world(kinfo["cx"], kinfo["cy"])
        rad = kinfo["d_w"] * W_M * 0.54
        bpy.ops.mesh.primitive_cylinder_add(vertices=64, radius=rad, depth=0.0012,
                                            location=(kx, ky, 0.0007))
        well = bpy.context.active_object
        well.name = f"Well_{kinfo['id']}"
        well.data.materials.append(mat_recess)
        link_obj(well, col_chassis)

    # Button Dark Housings
    all_buttons = [L.BTN_Q_AFTER] + L.BUTTONS
    for b in all_buttons:
        bx, by = L.norm_to_world(b["cx"], b["cy"])
        create_rounded_box(f"BtnWell_{b['id']}",
                           b["w"] * W_M + 0.0018, b["h"] * H_M + 0.0018, 0.0012,
                           corner_r=0.0010, top_bevel=0.0003,
                           loc=(bx, by, 0.0008), mat=mat_recess, col=col_chassis, segs=3)

    # Exact physical LED domes visible in reference photo (FULL LEVEL, 12 LEVELS, PLAY, Q-Link AFTER)
    for lid in ("full_level", "twelve_lvl", "play", "q_after"):
        lx_n, ly_n, lr_n = L.LEDS[lid]
        lx_w, ly_w = L.norm_to_world(lx_n, ly_n)
        bpy.ops.mesh.primitive_uv_sphere_add(segments=20, ring_count=12,
                                             radius=lr_n * W_M,
                                             location=(lx_w, ly_w, 0.0013))
        led = bpy.context.active_object
        led.name = f"LED_{lid}"
        led.scale = (1.0, 1.0, 0.55)
        led.data.materials.append(mat_led_off)
        for poly in led.data.polygons: poly.use_smooth = True
        link_obj(led, col_chassis)

    # ---- 2. SILKSCREEN DECAL PLANE ----
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(0, 0, 0.00155))
    silk_plane = bpy.context.active_object
    silk_plane.name = "Silkscreen_Layer"
    silk_plane.scale = (W_M, H_M, 1.0)
    bpy.ops.object.transform_apply(scale=True)
    silk_plane.data.materials.append(mat_silk)
    link_obj(silk_plane, col_chassis)

    # ---- 3. DYNAMIC 3D CONTROLS ----
    for p in L.PADS:
        px_w, py_w = L.norm_to_world(p["cx"], p["cy"])
        create_rounded_box(f"Pad_{p['number']:02d}",
                           p["w"] * W_M, p["h"] * H_M, 0.0040,
                           corner_r=0.0018, top_bevel=0.0008,
                           loc=(px_w, py_w, 0.0028), mat=mat_pad_idle, col=col_dynamic, segs=5)

    mv_x, mv_y = L.norm_to_world(L.KNOB_MAIN_VOL["cx"], L.KNOB_MAIN_VOL["cy"])
    knob_mv = create_fluted_knob("Knob_MainVol", L.KNOB_MAIN_VOL["d_w"] * W_M * 0.5, 0.0145,
                                 flutes=24, pointer_mat=mat_ptr_blk, body_mat=mat_silver,
                                 skirt_mat=mat_recess, col=col_dynamic, loc=(mv_x, mv_y, 0.0012))
    knob_mv.rotation_euler = Euler((0, 0, math.radians(-145)), 'XYZ')

    rg_x, rg_y = L.norm_to_world(L.KNOB_REC_GAIN["cx"], L.KNOB_REC_GAIN["cy"])
    knob_rg = create_fluted_knob("Knob_RecGain", L.KNOB_REC_GAIN["d_w"] * W_M * 0.5, 0.0145,
                                 flutes=24, pointer_mat=mat_ptr_red, body_mat=mat_silver,
                                 skirt_mat=mat_recess, col=col_dynamic, loc=(rg_x, rg_y, 0.0012))
    knob_rg.rotation_euler = Euler((0, 0, math.radians(72)), 'XYZ')

    dw_x, dw_y = L.norm_to_world(L.DATA_WHEEL["cx"], L.DATA_WHEEL["cy"])
    create_data_wheel("Data_Wheel", L.DATA_WHEEL["d_w"] * W_M * 0.5, 0.0110,
                      body_mat=mat_silver, groove_mat=mat_recess, col=col_dynamic,
                      loc=(dw_x, dw_y, 0.0012))

    cc = L.CURSOR_CLUSTER
    cc_x, cc_y = L.norm_to_world(cc["cx"], cc["cy"])
    create_cursor_cluster("Cursor_Cluster", cc["w"] * W_M, cc["h"] * H_M, 0.0046,
                          key_mat=mat_cursor, dark_mat=mat_recess, col=col_dynamic,
                          loc=(cc_x, cc_y, 0.0012))

    fc_x, fc_y = L.norm_to_world(ft["cx"], 0.835)
    create_fader_cap("Fader_Cap", ft["cap_w"] * W_M, ft["cap_h"] * H_M, 0.0085,
                     body_mat=mat_fader, ridge_mat=mat_recess, col=col_dynamic,
                     loc=(fc_x, fc_y, 0.0016))

    for b in all_buttons:
        bx, by = L.norm_to_world(b["cx"], b["cy"])
        mat = mat_btn_red if b["kind"] == "sq_red" else mat_btn_gray
        h_btn = 0.0046 if b["kind"].startswith("sq_") else 0.0034
        create_rounded_box(f"Btn_{b['id']}",
                           b["w"] * W_M, b["h"] * H_M, h_btn,
                           corner_r=0.0012 if b["kind"].startswith("sq_") else 0.0010,
                           top_bevel=0.0006,
                           loc=(bx, by, 0.0010 + h_btn * 0.5), mat=mat, col=col_dynamic, segs=4)

    setup_studio_lighting(col_studio)
    main_cam = setup_ortho_camera("Main_Camera", col_studio, 0.0, 0.0, W_M)
    scene.camera = main_cam

    blend_path = os.path.join(SCRIPT_DIR, "gs2xll_hardware.blend")
    bpy.ops.wm.save_as_mainfile(filepath=blend_path)
    print(f"Saved Blender 3D project: {blend_path}")

    # ---- RENDER 1: FULL ASSEMBLED PREVIEW ----
    configure_cycles(scene, RENDER_W, RENDER_H, samples=28, transparent=False)
    scene.render.filepath = os.path.join(ASSETS_DIR, "full_preview.png")
    bpy.ops.render.render(write_still=True)

    # ---- RENDER 2: CHASSIS BASE ----
    col_dynamic.hide_render = True
    configure_cycles(scene, RENDER_W, RENDER_H, samples=28, transparent=False)
    scene.render.filepath = os.path.join(ASSETS_DIR, "chassis_base.png")
    bpy.ops.render.render(write_still=True)
    col_dynamic.hide_render = False

    # ---- RENDER 3: TRANSPARENT 3D HARDWARE SPRITES ----
    if chassis_only:
        print("Chassis-only polish render complete!")
        return
    col_chassis.hide_render = True
    col_dynamic.hide_render = True
    col_sprite = ensure_collection("Sprite_Stage")

    def render_sprite(filename, res_x, res_y, ortho_scale, build_fn):
        for o in list(col_sprite.objects):
            bpy.data.objects.remove(o, do_unlink=True)
        build_fn(col_sprite)
        scam = setup_ortho_camera("Sprite_Cam", col_sprite, 0.0, 0.0, ortho_scale)
        scene.camera = scam
        configure_cycles(scene, res_x, res_y, samples=20, transparent=True)
        scene.render.filepath = os.path.join(ASSETS_DIR, filename)
        bpy.ops.render.render(write_still=True)

    mv_d = L.KNOB_MAIN_VOL["d_w"] * W_M
    render_sprite("knob_main_vol.png", 160, 160, mv_d * 1.18,
                  lambda c: create_fluted_knob("S_MV", mv_d * 0.5, 0.0145, 24,
                                               mat_ptr_blk, mat_silver, mat_recess, c, (0, 0, 0)))

    render_sprite("knob_rec_gain.png", 160, 160, mv_d * 1.18,
                  lambda c: create_fluted_knob("S_RG", mv_d * 0.5, 0.0145, 24,
                                               mat_ptr_red, mat_silver, mat_recess, c, (0, 0, 0)))

    dw_d = L.DATA_WHEEL["d_w"] * W_M
    render_sprite("data_wheel.png", 220, 220, dw_d * 1.14,
                  lambda c: create_data_wheel("S_DW", dw_d * 0.5, 0.0110,
                                              mat_silver, mat_recess, c, (0, 0, 0)))

    fc_w = ft["cap_w"] * W_M
    fc_h = ft["cap_h"] * H_M
    render_sprite("fader_cap.png", 80, 136, max(fc_w, fc_h) * 1.15,
                  lambda c: create_fader_cap("S_FC", fc_w, fc_h, 0.0085,
                                             mat_fader, mat_recess, c, (0, 0, 0)))

    pw_m = L.PAD_W * W_M
    ph_m = L.PAD_H * H_M
    render_sprite("pad_idle.png", 180, 132, pw_m * 1.08,
                  lambda c: create_rounded_box("S_PI", pw_m, ph_m, 0.0040, 0.0018, 0.0008,
                                               (0, 0, 0.0020), mat_pad_idle, c, segs=5))
    render_sprite("pad_pressed.png", 180, 132, pw_m * 1.08,
                  lambda c: create_rounded_box("S_PD", pw_m * 0.985, ph_m * 0.985, 0.0020, 0.0018, 0.0007,
                                               (0, 0, 0.0010), mat_pad_down, c, segs=5))

    bw_p = L.PILL_W * W_M
    bh_p = L.PILL_H * H_M
    render_sprite("btn_pill_idle.png", 76, 44, bw_p * 1.12,
                  lambda c: create_rounded_box("S_BPI", bw_p, bh_p, 0.0034, 0.0010, 0.0006,
                                               (0, 0, 0.0017), mat_btn_gray, c, segs=4))
    render_sprite("btn_pill_down.png", 76, 44, bw_p * 1.12,
                  lambda c: create_rounded_box("S_BPD", bw_p * 0.97, bh_p * 0.97, 0.0018, 0.0010, 0.0005,
                                               (0, 0, 0.0009), mat_pad_down, c, segs=4))

    bw_s = L.SQ_W * W_M
    bh_s = L.SQ_H * H_M
    render_sprite("btn_sq_white_idle.png", 88, 88, max(bw_s, bh_s) * 1.14,
                  lambda c: create_rounded_box("S_BSWI", bw_s, bh_s, 0.0046, 0.0012, 0.0006,
                                               (0, 0, 0.0023), mat_btn_gray, c, segs=4))
    render_sprite("btn_sq_white_down.png", 88, 88, max(bw_s, bh_s) * 1.14,
                  lambda c: create_rounded_box("S_BSWD", bw_s * 0.97, bh_s * 0.97, 0.0024, 0.0012, 0.0005,
                                               (0, 0, 0.0012), mat_pad_down, c, segs=4))

    render_sprite("btn_sq_red_idle.png", 88, 88, max(bw_s, bh_s) * 1.14,
                  lambda c: create_rounded_box("S_BSRI", bw_s, bh_s, 0.0046, 0.0012, 0.0006,
                                               (0, 0, 0.0023), mat_btn_red, c, segs=4))
    render_sprite("btn_sq_red_down.png", 88, 88, max(bw_s, bh_s) * 1.14,
                  lambda c: create_rounded_box("S_BSRD", bw_s * 0.97, bh_s * 0.97, 0.0024, 0.0012, 0.0005,
                                               (0, 0, 0.0012), mat_btn_red, c, segs=4))

    cc_w = cc["w"] * W_M
    cc_h = cc["h"] * H_M
    render_sprite("cursor_cluster.png", 200, 136, cc_w * 1.12,
                  lambda c: create_cursor_cluster("S_CC", cc_w, cc_h, 0.0046,
                                                  mat_cursor, mat_recess, c, (0, 0, 0)))

    for o in list(col_sprite.objects):
        bpy.data.objects.remove(o, do_unlink=True)
    bpy.data.collections.remove(col_sprite)
    col_chassis.hide_render = False
    col_dynamic.hide_render = False
    scene.camera = main_cam
    bpy.ops.wm.save_as_mainfile(filepath=blend_path)

    manifest = {
        "canvas": {"w": RENDER_W, "h": RENDER_H},
        "lcd": {"x": L.LCD_RECT[0], "y": L.LCD_RECT[1], "w": L.LCD_RECT[2], "h": L.LCD_RECT[3]},
        "knobs": {
            "main_volume": L.KNOB_MAIN_VOL,
            "rec_gain": L.KNOB_REC_GAIN,
            "data_wheel": L.DATA_WHEEL,
        },
        "fader": L.FADER_TRACK,
        "cursor": L.CURSOR_CLUSTER,
        "pads": L.PADS,
        "buttons": [L.BTN_Q_AFTER] + L.BUTTONS,
        "leds": L.LEDS,
    }
    manifest_path = os.path.join(ASSETS_DIR, "layout_manifest.json")
    with open(manifest_path, "w") as f:
        json.dump(manifest, f, indent=2)
    print(f"Exported layout manifest: {manifest_path}")
    print("ALL BLENDER UI ASSETS GENERATED SUCCESSFULLY!")

if __name__ == "__main__":
    build_scene()
