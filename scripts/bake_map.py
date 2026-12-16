#!/usr/bin/env python3
"""Bakes a small textured 3D model of one map (a town, an area or a dungeon floor) for the lower screen's map page.

Reads the converted game data (the data.zip made from the user's own disc, never committed), puts the map's pieces where
its scene file places them, shrinks their textures into one small atlas and writes
    <out>/<map>.map3d       the baked model (see Format below)
    <out>/<map>.png         a preview picture of it, rendered from above at a tilt (needs Pillow and numpy)

Format (little endian):
    "M3D1"  u32 triangle_count  u32 atlas_size  u32 spinner_count  u32 mark_count
    f32 min[3] max[3]
    triangles: per triangle three vertices of f32 x y z u v, then u8 piece_index (0 = fixed, 1.. = spinner), u8 flags, u16 pad
    spinners: f32 pivot[3] axis[3] speed (radians per game tick)
    marks: u8 kind (0 door/exit 1 ladder/stairs 2 other), 3 pad, f32 x y z, char name[24]
    atlas: RGBA8, atlas_size * atlas_size
Usage: bake_map.py <data.zip or extracted dir> <map name, e.g. d01e01> <out dir>
"""
import io
import json
import math
import struct
import sys
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image


class Source:
    """Reads files from the extracted data tree or the zip."""

    def __init__(self, path):
        path = Path(path)
        self.zip = zipfile.ZipFile(path) if path.is_file() else None
        self.root = None if self.zip else path
        self.names = set(self.zip.namelist()) if self.zip else None

    def read(self, name):
        name = str(name).lstrip("/")
        if self.zip:
            return self.zip.read(name)
        return (self.root / name).read_bytes()

    def exists(self, name):
        name = str(name).lstrip("/")
        return name in self.names if self.zip else (self.root / name).exists()

    def find(self, suffix):
        if self.zip:
            return [n for n in self.names if n.endswith(suffix)]
        return [str(p.relative_to(self.root)) for p in self.root.rglob("*" + suffix)]


def normpath(base, rel):
    parts = []
    for part in (str(Path(base).parent) + "/" + rel).split("/"):
        if part in ("", "."):
            continue
        if part == "..":
            parts.pop()
        else:
            parts.append(part)
    return "/".join(parts)


def quat_matrix(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 0],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), 0],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), 0],
                     [0, 0, 0, 1]], dtype=np.float64)


def node_matrix(node):
    if "matrix" in node:
        return np.array(node["matrix"], dtype=np.float64).reshape(4, 4).T  # glTF is column-major
    m = np.eye(4)
    s = node.get("scale", [1, 1, 1])
    m = np.diag([s[0], s[1], s[2], 1.0])
    m = quat_matrix(node.get("rotation", [0, 0, 0, 1])) @ m
    t = node.get("translation", [0, 0, 0])
    m[:3, 3] = t
    return m


def euler_matrix(rot, scale, pos):
    rx, ry, rz = rot
    cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
    Rx = np.array([[1, 0, 0, 0], [0, cx, -sx, 0], [0, sx, cx, 0], [0, 0, 0, 1]])
    Ry = np.array([[cy, 0, sy, 0], [0, 1, 0, 0], [-sy, 0, cy, 0], [0, 0, 0, 1]])
    Rz = np.array([[cz, -sz, 0, 0], [sz, cz, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]])
    S = np.diag([scale[0], scale[1], scale[2], 1.0])
    m = Rz @ Ry @ Rx @ S
    m[:3, 3] = pos
    return m


COMPONENT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


class Gltf:
    def __init__(self, src, path):
        self.path = path
        self.doc = json.loads(src.read(path))
        uri = self.doc["buffers"][0]["uri"]
        self.bin = src.read(normpath(path, uri))
        self.src = src

    def accessor(self, index):
        a = self.doc["accessors"][index]
        view = self.doc["bufferViews"][a["bufferView"]]
        dtype = COMPONENT[a["componentType"]]
        width = WIDTH[a["type"]]
        offset = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = view.get("byteStride", 0)
        item = np.dtype(dtype).itemsize * width
        if stride and stride != item:
            raw = np.frombuffer(self.bin, dtype=np.uint8, count=stride * a["count"], offset=offset).reshape(a["count"], stride)
            data = raw[:, :item].copy().view(dtype).reshape(a["count"], width)
        else:
            data = np.frombuffer(self.bin, dtype=dtype, count=a["count"] * width, offset=offset).reshape(a["count"], width)
        return data.astype(np.float64) if dtype == np.float32 else data

    def texture_path(self, material_index):
        mat = self.doc["materials"][material_index]
        tex = mat.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        if tex is None:
            return None, mat
        t = self.doc["textures"][tex["index"]]
        image = self.doc["images"][t["source"]]
        return normpath(self.path, image["uri"]), mat

    def triangles(self):
        """Yields (world matrix, node name, [(positions Nx3, uvs Nx2, texture path or None, alpha), ...]) per node."""
        out = []
        scene = self.doc["scenes"][self.doc.get("scene", 0)]

        def walk(index, parent):
            node = self.doc["nodes"][index]
            world = parent @ node_matrix(node)
            if "mesh" in node:
                prims = []
                for prim in self.doc["meshes"][node["mesh"]]["primitives"]:
                    mode = prim.get("mode", 4)
                    pos = self.accessor(prim["attributes"]["POSITION"])[:, :3]
                    uv = self.accessor(prim["attributes"]["TEXCOORD_0"]) if "TEXCOORD_0" in prim["attributes"] else np.zeros((len(pos), 2))
                    idx = self.accessor(prim["indices"])[:, 0].astype(np.int64) if "indices" in prim else np.arange(len(pos))
                    if mode == 4:
                        tris = idx[: len(idx) // 3 * 3].reshape(-1, 3)
                    elif mode == 5:
                        tris = np.array([[idx[i], idx[i + 1], idx[i + 2]] if i % 2 == 0 else [idx[i + 1], idx[i], idx[i + 2]]
                                         for i in range(len(idx) - 2)], dtype=np.int64).reshape(-1, 3)
                    elif mode == 6:
                        tris = np.array([[idx[0], idx[i], idx[i + 1]] for i in range(1, len(idx) - 1)], dtype=np.int64).reshape(-1, 3)
                    else:
                        continue
                    tex, mat = (None, {}) if "material" not in prim else self.texture_path(prim["material"])
                    alpha = mat.get("pbrMetallicRoughness", {}).get("baseColorFactor", [1, 1, 1, 1])[3]
                    prims.append((pos[tris], uv[tris], tex, alpha))
                out.append((world, node.get("name", ""), prims))
            for child in node.get("children", []):
                walk(child, world)

        for root in scene["nodes"]:
            walk(root, np.eye(4))
        return out


class Atlas:
    """Packs shrunk copies of the textures into one square picture."""

    def __init__(self, src, tile=64, tiles_per_row=8):
        self.src = src
        self.tile = tile
        self.row = tiles_per_row
        self.size = tile * tiles_per_row
        self.pixels = np.zeros((self.size, self.size, 4), dtype=np.uint8)
        self.slots = {}

    def slot(self, path):
        if path in self.slots:
            return self.slots[path]
        index = len(self.slots)
        if index >= self.row * self.row or path is None or not self.src.exists(path):
            self.slots[path] = None if path is None or not self.src.exists(path) else self.slots.get(path)
            return self.slots[path]
        image = Image.open(io.BytesIO(self.src.read(path))).convert("RGBA").resize((self.tile, self.tile), Image.BILINEAR)
        x, y = (index % self.row) * self.tile, (index // self.row) * self.tile
        self.pixels[y:y + self.tile, x:x + self.tile] = np.asarray(image)
        self.slots[path] = index
        return index

    def remap(self, uv, slot):
        """Maps repeating texture coordinates into the tile, wrapped, with a half-texel inset."""
        if slot is None:
            return np.zeros_like(uv)
        # The game clamps these (the picture's edge pixel carries on); a window of a shared sheet stays inside its tile.
        u = np.clip(uv[..., 0], 0.0, 1.0) * 0.96 + 0.02
        v = np.clip(uv[..., 1], 0.0, 1.0) * 0.96 + 0.02
        ox, oy = (slot % self.row) * self.tile, (slot // self.row) * self.tile
        return np.stack([(ox + u * self.tile) / self.size, (oy + v * self.tile) / self.size], axis=-1)


def pick_atlas(count):
    """The tile size and tiles per row that hold `count` textures."""
    for tile, row in ((64, 8), (32, 16), (16, 32)):
        if count <= row * row:
            return tile, row
    return 16, 32


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 1
    src = Source(sys.argv[1])
    name = sys.argv[2]
    out_dir = Path(sys.argv[3])
    out_dir.mkdir(parents=True, exist_ok=True)

    candidates = src.find(f"{name}.map.json")
    if not candidates:
        print("no scene file for", name)
        return 1
    scene_path = candidates[0]
    scene = json.loads(src.read(scene_path))
    map_dir = scene_path.replace("gameplay/", "", 1).rsplit("/", 1)[0]  # map/d/d01/e01
    pcp_dirs = [map_dir + "/" + name + ".mpk/" + p for p in scene["info"].get("model_packs", [])]
    parts = {p["name"]: p for p in scene.get("parts", [])}
    placements = [p for p in scene.get("placements", []) if p.get("show", 1)]
    # A fixed map names the parts it places; a dungeon floor's parts are placed by the game as it makes the floor.
    wanted = [p["name"] for p in parts.values() if p.get("pieces")] if not placements else sorted({p["definition"] for p in placements})

    def find_model(model):
        for pcp in pcp_dirs:
            if src.exists(pcp + "/" + model):
                return pcp + "/" + model
        return None

    # What the scene turns: anime points name a part and one of its pieces.
    spin_by_piece = {}
    for point in scene.get("func_points", []):
        if point.get("type") == "anime" and point["anime"].get("kind") == 2:
            a = point["anime"]
            spin_by_piece[(a["parts_name"], a["piece_name"])] = a
    for part in parts.values():
        for point in part.get("func_points", []) if isinstance(part.get("func_points"), list) else []:
            if point.get("type") == "anime" and point["anime"].get("kind") == 2:
                a = point["anime"]
                spin_by_piece[(part["name"], a["piece_name"])] = a

    # Gather the models, parts and instances; textures are listed first so the atlas can be sized.
    model_paths = []  # path -> model index
    model_index = {}
    part_list = []  # (name, [(model, spin or None, matrix)])
    spinners = []
    floors = sorted(p for p in src.find(f"/{name}.gltf") if p.startswith("map/") and "mpk" not in p)
    if floors:
        model_index[floors[0]] = 0
        model_paths.append(floors[0])
        part_list.append(("__floor__", [(0, -1, np.eye(4))]))
    for pname in wanted:
        part = parts.get(pname)
        if part is None:
            continue
        instances = []
        for piece in part.get("pieces", []):
            if not piece.get("show", 1):
                continue
            model = find_model(piece["model"]) if piece.get("model") else None
            if model is None:
                continue
            if model not in model_index:
                model_index[model] = len(model_paths)
                model_paths.append(model)
            local = euler_matrix(piece["rotation"], piece["scale"], piece["position"])
            spin = spin_by_piece.get((pname, piece["name"]))
            spin_id = -1
            if spin is not None:
                spinners.append(([spin["param_x"], spin["param_y"], spin["param_z"]], spin["speed_z"]))
                spin_id = len(spinners) - 1
            instances.append((model_index[model], spin_id, local))
        if instances:
            part_list.append((pname, instances))

    gltfs = [Gltf(src, path) for path in model_paths]
    textures = []
    for g in gltfs:
        for _w, _n, prims in g.triangles():
            for _pos, _uv, tex, alpha in prims:
                if tex is not None and alpha >= 0.3 and tex not in textures and src.exists(tex):
                    textures.append(tex)
    tile, row = pick_atlas(len(textures))
    atlas = Atlas(src, tile, row)
    for tex in textures:
        atlas.slot(tex)

    models = []  # per model: (positions Nx3x3, uvs Nx3x2)
    for g in gltfs:
        pos_all, uv_all = [], []
        for world, _node, prims in g.triangles():
            for pos, uv, tex, alpha in prims:
                if alpha < 0.3:
                    continue
                homo = np.concatenate([pos.reshape(-1, 3), np.ones((pos.shape[0] * 3, 1))], axis=1)
                moved = (homo @ world.T)[:, :3].reshape(-1, 3, 3)
                mapped = atlas.remap(uv, atlas.slots.get(tex))
                area = np.linalg.norm(np.cross(moved[:, 1] - moved[:, 0], moved[:, 2] - moved[:, 0]), axis=1) / 2
                keep = area >= 0.5
                pos_all.append(moved[keep])
                uv_all.append(mapped[keep])
        if pos_all:
            models.append((np.concatenate(pos_all), np.concatenate(uv_all)))
        else:
            models.append((np.zeros((0, 3, 3)), np.zeros((0, 3, 2))))

    part_index = {n: i for i, (n, _) in enumerate(part_list)}
    placed = [(part_index["__floor__"], np.eye(4))] if "__floor__" in part_index else []
    for p in placements:
        if p["definition"] in part_index:
            placed.append((part_index[p["definition"]], euler_matrix(p["rotation"], p["scale"], p["position"])))

    marks = []
    for point in scene.get("func_points", []):
        if point.get("type") == "event":
            n = point["name"]
            kind = 0 if any(k in n for k in ("dungeon", "street", "goto", "door", "exit")) else (1 if ("ladder" in n or "kaidan" in n) else 2)
            marks.append((kind, point["transform"]["position"], n))

    # The bounds of what is placed (a dungeon kit has none: the parts' own bounds).
    def part_tris(index):
        out_pos = []
        for model, _spin, local in part_list[index][1]:
            pos = models[model][0]
            if len(pos):
                homo = np.concatenate([pos.reshape(-1, 3), np.ones((len(pos) * 3, 1))], axis=1)
                out_pos.append((homo @ local.T)[:, :3].reshape(-1, 3, 3))
        return np.concatenate(out_pos) if out_pos else np.zeros((0, 3, 3))

    blob = bytearray()
    blob += b"M3D2" + struct.pack("<8I", len(models), len(part_list), len(placed), len(spinners), len(marks), atlas.size, 0, 0)
    for pos, uv in models:
        blob += struct.pack("<I", len(pos))
        for t in range(len(pos)):
            for k in range(3):
                blob += struct.pack("<3f2H", *pos[t][k], *np.clip(uv[t][k] * 65535, 0, 65535).astype(np.uint16))
    for pname, instances in part_list:
        blob += struct.pack("<32sI", pname.encode()[:31], len(instances))
        for model, spin_id, local in instances:
            blob += struct.pack("<ii12f", model, spin_id, *local[:3, :].flatten())
    for index, matrix in placed:
        blob += struct.pack("<I12f", index, *matrix[:3, :].flatten())
    for axis, speed in spinners:
        blob += struct.pack("<4f", *axis, speed)
    for kind, pos, n in marks:
        blob += struct.pack("<B3x3f24s", kind, *pos, n.encode()[:23])
    blob += atlas.pixels.tobytes()
    (out_dir / f"{name}.map3d").write_bytes(bytes(blob))
    triangles = sum(len(m[0]) for m in models)
    print(f"{name}: {len(models)} models ({triangles} triangles), {len(part_list)} parts, {len(placed)} placed, {len(textures)} textures "
          f"({atlas.tile}px tiles), {len(spinners)} spinners, {len(marks)} marks, {len(blob) / 1024:.0f} KiB")

    # A preview: the placed map, or for a dungeon kit a sheet of its parts laid in a grid.
    tris = []
    if placed:
        for index, matrix in placed:
            for pos in part_tris(index):
                tris.append(((np.concatenate([pos, np.ones((3, 1))], axis=1) @ matrix.T)[:, :3], None))
    else:
        columns = 12
        for i, (pname, _) in enumerate(part_list[:96]):
            for pos in part_tris(i):
                tris.append((pos + np.array([(i % columns) * 520.0, 0.0, (i // columns) * 520.0]), None))
    # The uv per triangle for the preview, in the same order.
    uvs = []
    if placed:
        for index, _m in placed:
            for model, _spin, _local in part_list[index][1]:
                uvs.extend(models[model][1])
    else:
        for i, (pname, instances) in enumerate(part_list[:96]):
            for model, _spin, _local in instances:
                uvs.extend(models[model][1])
    shaped = [(t[0], uvs[i]) for i, t in enumerate(tris) if i < len(uvs)]
    if shaped:
        allv = np.array([t[0] for t in shaped]).reshape(-1, 3)
        preview(out_dir / f"{name}.png", [(p, u, 0) for p, u in shaped], atlas, allv.min(axis=0), allv.max(axis=0), marks)
    return 0


def preview(path, tris, atlas, lo, hi, marks, size=(1100, 900), yaw=0.6, pitch=0.9):
    """A software render from above at a tilt, painter-sorted, texture-sampled per triangle."""
    centre = (lo + hi) / 2
    radius = float(np.linalg.norm(hi - lo)) / 2 or 1.0
    cy, sy, cp, sp = math.cos(yaw), math.sin(yaw), math.cos(pitch), math.sin(pitch)
    width, height = size
    scale = min(width, height) / (radius * 2.0) * 1.1
    image = np.zeros((height, width, 3), dtype=np.float32)
    zbuf = np.full((height, width), -1e9, dtype=np.float32)
    image[:] = (14, 10, 8)
    for pos, uv, _piece in tris:
        p = pos - centre
        x = p[:, 0] * cy - p[:, 2] * sy
        z = p[:, 0] * sy + p[:, 2] * cy
        y = p[:, 1] * cp - z * sp
        depth = p[:, 1] * sp + z * cp  # larger is nearer the viewer above
        sx = width / 2 + x * scale
        sy_ = height / 2 - y * scale
        x0, x1 = int(max(0, math.floor(sx.min()))), int(min(width - 1, math.ceil(sx.max())))
        y0, y1 = int(max(0, math.floor(sy_.min()))), int(min(height - 1, math.ceil(sy_.max())))
        if x0 > x1 or y0 > y1:
            continue
        d = (sx[1] - sx[0]) * (sy_[2] - sy_[0]) - (sx[2] - sx[0]) * (sy_[1] - sy_[0])
        if abs(d) < 1e-6:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        w1 = ((gx - sx[0]) * (sy_[2] - sy_[0]) - (sx[2] - sx[0]) * (gy - sy_[0])) / d
        w2 = ((sx[1] - sx[0]) * (gy - sy_[0]) - (gx - sx[0]) * (sy_[1] - sy_[0])) / d
        w0 = 1 - w1 - w2
        inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
        if not inside.any():
            continue
        z_here = w0 * depth[0] + w1 * depth[1] + w2 * depth[2]
        u = (w0 * uv[0][0] + w1 * uv[1][0] + w2 * uv[2][0]) * atlas.size
        v = (w0 * uv[0][1] + w1 * uv[1][1] + w2 * uv[2][1]) * atlas.size
        ui = np.clip(u.astype(np.int32), 0, atlas.size - 1)
        vi = np.clip(v.astype(np.int32), 0, atlas.size - 1)
        texel = atlas.pixels[vi, ui]
        # Shade by the face's tilt so the shape reads without lights.
        n = np.cross(pos[1] - pos[0], pos[2] - pos[0])
        length = np.linalg.norm(n)
        shade = 0.55 + 0.45 * abs(n[1] / length) if length > 1e-9 else 0.8
        region_z = zbuf[y0:y1 + 1, x0:x1 + 1]
        take = inside & (z_here > region_z) & (texel[..., 3] > 20)
        region_z[take] = z_here[take]
        image[y0:y1 + 1, x0:x1 + 1][take] = texel[..., :3][take] * shade
    picture = Image.fromarray(np.clip(image, 0, 255).astype(np.uint8))
    picture.save(path)
    print("preview", path)


if __name__ == "__main__":
    sys.exit(main())
