# Exports the AK-47 from Blender into Ember's mesh format (Content/Weapons/AK47.emesh).
#
#   Blender -b ~/Desktop/Blender/"AK-47 Blender"/ak47.blend --python Tools/ExportWeapon.py -- Content/Weapons/AK47.emesh
#
# Ember has no textures yet, so the texture's colour, roughness and metalness are sampled
# under every face and the faces are grouped into a handful of flat materials. Each part
# that the gun's rig moves on its own (body, bolt, magazine) is kept separate so the game
# can animate it.
#
# Output space: metres, Y up, barrel along -Z, the gun's right along +X, origin at the top
# of the pistol grip.
#
# File layout (little-endian):
#   "EMSH" u32 version
#   u32 sections; each: str part, f32[3] colour, f32 roughness, f32 metallic,
#                        u32 vertexCount, u32 indexCount, f32[6] per vertex, u32 per index
#   u32 sockets;  each: str name, f32[3] position
#   str = u8 length + bytes

import bpy
import numpy as np
import struct
import sys

OUT = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else "AK47.emesh"
SCALE = 0.01                      # the model is in centimetres
ORIGIN = np.array([0.0, 0.0, 3.0])  # Blender space: top of the pistol grip
MATERIALS = 7                     # flat materials the texture is reduced to
PART_OF_BONE = {"gun_root": "body", "gun_slider": "bolt", "gun_magazine": "magazine"}


def to_ember(p):
    """Blender (barrel along -Y, right along -X, Z up) to Ember (barrel along -Z, right +X, Y up)."""
    p = np.asarray(p, dtype=np.float64)
    q = p - ORIGIN
    return np.array([-q[0], q[2], q[1]]) * SCALE


def to_ember_dir(n):
    v = np.array([-n[0], n[2], n[1]])
    return v / max(np.linalg.norm(v), 1e-12)


def image_array(name):
    image = bpy.data.images[name]
    w, h = image.size
    pixels = np.empty(w * h * 4, dtype=np.float32)
    image.pixels.foreach_get(pixels)
    return pixels.reshape(h, w, 4), w, h


base, W, H = image_array("ak47_mat_baseColor.jpg")
mr, _, _ = image_array("ak47_mat_metallicRoughness.png")  # glTF: G roughness, B metallic


def sample(uv):
    x = int((uv[0] % 1.0) * (W - 1))
    y = int((uv[1] % 1.0) * (H - 1))
    c = base[y, x]
    m = mr[y, x]
    return np.array([c[0], c[1], c[2], m[1], m[2]])


# ---- gather triangles with per-corner data ------------------------------------------------
depsgraph = bpy.context.evaluated_depsgraph_get()
triangles = []     # one row per polygon: (part, polygon index, texture feature, area, object)
corner_data = {}   # object -> [(polygon index, 3 x (position, normal))] per triangle
for obj in bpy.data.objects:
    if obj.type != "MESH" or not obj.vertex_groups:
        continue  # the cube_shape/sphere_shape helpers have no rig weights
    part = PART_OF_BONE[obj.vertex_groups[0].name]
    evaluated = obj.evaluated_get(depsgraph)
    mesh = evaluated.to_mesh()
    mesh.calc_loop_triangles()
    world = evaluated.matrix_world
    normal_matrix = world.to_3x3().inverted().transposed()
    uv = mesh.uv_layers.active.data
    corner_normals = mesh.corner_normals
    for poly in mesh.polygons:
        feats = [sample(uv[li].uv) for li in poly.loop_indices]
        centre = (sum(uv[li].uv[0] for li in poly.loop_indices) / poly.loop_total,
                  sum(uv[li].uv[1] for li in poly.loop_indices) / poly.loop_total)
        feats.append(sample(centre))
        triangles.append((part, poly.index, np.mean(feats, axis=0), poly.area, obj.name))
    rows = []
    for tri in mesh.loop_triangles:
        corners = []
        for li in tri.loops:
            p = world @ mesh.vertices[mesh.loops[li].vertex_index].co
            n = normal_matrix @ corner_normals[li].vector
            corners.append((to_ember(p), to_ember_dir(n)))
        rows.append((tri.polygon_index, corners))
    corner_data[obj.name] = rows
    evaluated.to_mesh_clear()

# ---- reduce the texture to a few flat materials (area-weighted k-means) -------------------
features = np.array([t[2] for t in triangles])
weights = np.array([t[3] for t in triangles])
# Colour matters more than the exact roughness or metalness.
scale = np.array([1.0, 1.0, 1.0, 0.35, 0.35])
x = features * scale
rng = np.random.default_rng(7)
centres = [x[rng.choice(len(x), p=weights / weights.sum())]]
while len(centres) < MATERIALS:  # k-means++ seeding, deterministic
    d = np.min(((x[:, None, :] - np.array(centres)[None]) ** 2).sum(-1), axis=1) * weights
    centres.append(x[rng.choice(len(x), p=d / d.sum())])
centres = np.array(centres)
for _ in range(40):
    label = np.argmin(((x[:, None, :] - centres[None]) ** 2).sum(-1), axis=1)
    for k in range(MATERIALS):
        w = weights[label == k]
        if w.sum() > 0:
            centres[k] = (x[label == k] * w[:, None]).sum(0) / w.sum()
materials = centres / scale

# ---- build one section per (part, material) -----------------------------------------------
label_of = {(t[4], t[1]): label[i] for i, t in enumerate(triangles)}
part_of = {t[4]: t[0] for t in triangles}
sections = {}
for obj_name, rows in corner_data.items():
    part = part_of[obj_name]
    for poly_index, corners in rows:
        key = (part, int(label_of[(obj_name, poly_index)]))
        verts, index, lookup = sections.setdefault(key, ([], [], {}))
        for p, n in corners:
            k = (tuple(np.round(p, 6)), tuple(np.round(n, 4)))
            if k not in lookup:
                lookup[k] = len(verts)
                verts.append((p, n))
            index.append(lookup[k])

# ---- sockets: points the game attaches things to ------------------------------------------
body = []
for obj_name, rows in corner_data.items():
    if part_of[obj_name] == "body":
        for _, corners in rows:
            body.extend(p for p, _ in corners)
body = np.array(body)
front = body[:, 2].min()
muzzle_ring = body[(body[:, 2] < front + 0.01) & (body[:, 1] < to_ember((0, 0, 10.5))[1])]
muzzle = np.array([0.0, muzzle_ring[:, 1].mean(), front])
post = body[(body[:, 2] < to_ember((0, -55, 0))[2]) & (np.abs(body[:, 0]) < 0.006)]
sight_front = post[np.argmax(post[:, 1])]
leaf = body[(body[:, 2] > to_ember((0, -24, 0))[2]) & (body[:, 2] < to_ember((0, -16, 0))[2]) & (np.abs(body[:, 0]) < 0.0025)]
sight_rear = leaf[np.argmax(leaf[:, 1])]
sockets = {
    "muzzle": muzzle,
    "sight_front": np.array([0.0, sight_front[1], sight_front[2]]),
    "sight_rear": np.array([0.0, sight_rear[1], sight_rear[2]]),
    "ejection_port": to_ember((-2.3, -16.5, 10.4)),
    "magazine_pivot": to_ember((0.0, -25.4, 7.6)),  # front lug the magazine rocks around
    "grip": to_ember((0.0, 0.0, 0.0)),
    "handguard": to_ember((0.0, -38.0, 8.0)),
}

# ---- write ---------------------------------------------------------------------------------
def string(s):
    b = s.encode()
    return struct.pack("<B", len(b)) + b

blob = bytearray(b"EMSH" + struct.pack("<I", 1))
order = sorted(sections.keys(), key=lambda k: (["body", "bolt", "magazine"].index(k[0]), k[1]))
blob += struct.pack("<I", len(order))
for part, k in order:
    verts, index, _ = sections[(part, k)]
    color = np.clip(materials[k][:3], 0, 1)
    rough = float(np.clip(materials[k][3], 0.05, 1))
    metal = float(np.clip(materials[k][4], 0, 1))
    blob += string(part) + struct.pack("<5f", *color, rough, metal)
    blob += struct.pack("<II", len(verts), len(index))
    for p, n in verts:
        blob += struct.pack("<6f", *p, *n)
    blob += struct.pack(f"<{len(index)}I", *index)
    print(f"section {part:9s} mat {k}: colour {np.round(color, 3)} rough {rough:.2f} metal {metal:.2f}  {len(verts)} verts {len(index) // 3} tris")
blob += struct.pack("<I", len(sockets))
for name, p in sockets.items():
    blob += string(name) + struct.pack("<3f", *p)
    print(f"socket {name:15s} {np.round(p, 4)}")
lo, hi = body.min(0), body.max(0)
print("body bounds", np.round(lo, 3), np.round(hi, 3))
with open(OUT, "wb") as f:
    f.write(blob)
print(f"wrote {OUT} ({len(blob)} bytes)")
